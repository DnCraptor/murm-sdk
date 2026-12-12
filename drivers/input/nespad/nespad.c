/*
 * NES/SNES gamepad driver via PIO
 * Based on pico-infonesPlus by shuichitakano and fhoedemakers
 * https://github.com/fhoedemakers/pico-infonesPlus
 * SPDX-License-Identifier: MIT
 *
 * Fork maintained as part of FRANK NES by Mikhail Matveev.
 * https://rh1.tech | https://github.com/rh1tech/frank-nes
 */

#include "nespad.h"
#include "hardware/pio.h"
#include "hardware/gpio.h"

/*
 * TX-triggered reader, using pico-bk's NES clock/latch sequence. CLK stays
 * low while idle and during the latch pulse. The first sample is taken
 * before the first rising clock edge, and both data pins are sampled together.
 * Each request produces exactly one RX word; no free-running polls.
 */
/* Sideset = CLK, SET = LATCH, IN = DATA1 (and DATA2 where present). */
#ifdef FRANK_NESPAD_DATA2
#if FRANK_NESPAD_DATA2 != FRANK_NESPAD_DATA + 1
#error "NES: DATA2 must be DATA + 1"
#endif
#define NESPAD_INPUTS 2
#else
#define NESPAD_INPUTS 1
#endif

static const uint16_t nespad_program_instructions[] = {
    0x80a0, /* 0: pull block          side 0       */
    0xea01, /* 1: set pins, 1         side 0 [10]  */
    0xe027, /* 2: set x, 7            side 0       */
    0xe000, /* 3: set pins, 0         side 0       */
    0x4400 | NESPAD_INPUTS, /* 4: in pins, NESPAD_INPUTS side 0 [4] */
    0xf500, /* 5: set pins, 0         side 1 [5]   */
    0x0044, /* 6: jmp x--, 4          side 0       */
};

#define NESPAD_WRAP_TARGET 0
#define NESPAD_WRAP        6

static const struct pio_program nespad_program = {
    .instructions = nespad_program_instructions,
    .length = 7,
    .origin = -1,
};

static PIO pio = PIO_INSTANCE(FRANK_PIO_NESPAD);   /* frank-sdk: the board's pio.nespad */
static int8_t sm = -1;
static bool pad_initialized = false;
static bool read_pending;
static uint32_t decode_buttons(uint8_t buttons);

uint32_t nespad_state = 0;
uint32_t nespad_state2 = 0;

bool nespad_begin(uint32_t cpu_khz, uint8_t clkPin, uint8_t dataPin,
                  uint8_t latPin)
{
#if NESPAD_INPUTS == 2
    if (dataPin + 1 != FRANK_NESPAD_DATA2) return false;
#endif
    sm = pio_claim_unused_sm(pio, false);
    if (sm < 0)
        return false;
    if (!pio_can_add_program(pio, &nespad_program)) {
        pio_sm_unclaim(pio, sm);
        sm = -1;
        return false;
    }

    uint offset = pio_add_program(pio, &nespad_program);
    pio_sm_config c = pio_get_default_sm_config();
    sm_config_set_wrap(&c, offset + NESPAD_WRAP_TARGET, offset + NESPAD_WRAP);
    sm_config_set_sideset(&c, 1, false, false);

    sm_config_set_sideset_pins(&c, clkPin);
    sm_config_set_in_pins(&c, dataPin);
    sm_config_set_set_pins(&c, latPin, 1);

    pio_gpio_init(pio, clkPin);
    pio_gpio_init(pio, dataPin);
    pio_gpio_init(pio, latPin);

    gpio_set_pulls(dataPin, true, false);
#if NESPAD_INPUTS == 2
    pio_gpio_init(pio, dataPin + 1);
    gpio_set_pulls(dataPin + 1, true, false);
#endif
    pio_sm_set_consecutive_pindirs(pio, sm, dataPin, NESPAD_INPUTS, false);
    pio_sm_set_consecutive_pindirs(pio, sm, clkPin, 1, true);
    pio_sm_set_consecutive_pindirs(pio, sm, latPin, 1, true);

    /* Eight clocks; each IN samples both ports on two-controller boards. */
    sm_config_set_in_shift(&c, true, true, 8 * NESPAD_INPUTS);
    sm_config_set_clkdiv_int_frac(&c, cpu_khz / 1000, 0); /* 1 MHz */

    pio_sm_clear_fifos(pio, sm);
    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_enabled(pio, sm, true);

    read_pending = false;
    pad_initialized = true;
    return true;
}

/* Trigger PIO read (non-blocking). Result ready in ~100µs via nespad_read_finish(). */
void nespad_read_start(void)
{
    if (!pad_initialized || sm < 0 || read_pending)
        return;
    /* Only one outstanding request, including after a caller's timeout. */
    if (pio_sm_is_tx_fifo_full(pio, sm)) return;
    read_pending = true;
    pio_sm_put(pio, sm, 0);
}

/* Wait for PIO read to complete and update nespad_state.
 * Call ~100µs+ after nespad_read_start(). If called later, returns instantly.
 * Uses timeout to avoid deadlock if PIO fails. */
void nespad_read_finish(void)
{
    if (!pad_initialized || sm < 0 || !read_pending)
        return;

    /* Wait up to ~500µs for PIO to push result (read takes ~100µs) */
    for (int i = 0; i < 5000 && pio_sm_is_rx_fifo_empty(pio, sm); i++)
        tight_loop_contents();
    if (pio_sm_is_rx_fifo_empty(pio, sm))
        return; /* timeout — keep previous state */

    uint32_t raw = pio_sm_get(pio, sm);
    read_pending = false;

    /* 8-bit result in upper byte (right-shift autopush at 8 bits).
     * Bit order: 0x01=A, 0x02=B, 0x04=Sel, 0x08=Start,
     * 0x10=Up, 0x20=Down, 0x40=Left, 0x80=Right. */
    uint8_t buttons = (raw >> 24) ^ 0xFF;
#if NESPAD_INPUTS == 2
    uint16_t pairs = (uint16_t)(raw >> 16) ^ 0xFFFFu;
    buttons = 0;
    uint8_t buttons2 = 0;
    for (unsigned i = 0; i < 8; ++i) {
        buttons |= ((pairs >> (2 * i)) & 1u) << i;
        buttons2 |= ((pairs >> (2 * i + 1)) & 1u) << i;
    }
#endif
    nespad_state = decode_buttons(buttons);
#if NESPAD_INPUTS == 2
    nespad_state2 = decode_buttons(buttons2);
#else
    nespad_state2 = 0;
#endif
}

static uint32_t decode_buttons(uint8_t buttons) {
    uint32_t state = 0;
    if (buttons & 0x01) state |= DPAD_A;
    if (buttons & 0x02) state |= DPAD_B;
    if (buttons & 0x04) state |= DPAD_SELECT;
    if (buttons & 0x08) state |= DPAD_START;
    if (buttons & 0x10) state |= DPAD_UP;
    if (buttons & 0x20) state |= DPAD_DOWN;
    if (buttons & 0x40) state |= DPAD_LEFT;
    if (buttons & 0x80) state |= DPAD_RIGHT;

    return state;
}

/* Convenience: trigger + block. Use start/finish for overlapped reads. */
/* The PIO has the result of the read nespad_read_start() began: then
 * nespad_read_finish() returns at once. */
bool nespad_read_ready(void)
{
    return pad_initialized && sm >= 0 && read_pending && !pio_sm_is_rx_fifo_empty(pio, sm);
}

void nespad_read(void)
{
    nespad_read_start();
    nespad_read_finish();
}
