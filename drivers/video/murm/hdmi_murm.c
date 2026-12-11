/*
 * frank-sdk — plain DVI over PIO, for the monitors the HDMI back-ends lose.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * Copyright (c) 2026 DnCraptor
 * SPDX-License-Identifier: MIT
 *
 * murm386's driver (github.com/DnCraptor/murm386, branch jit32,
 * drivers/hdmi/hdmi.c), the Murmulator's classic HDMI, with the emulator's
 * renderers taken out: frank_video's rows in, the same signal out.
 *
 * What it sends is DVI 1.0 and nothing more: control symbols in the blanking,
 * pixels in the picture. No data islands, no preambles, no guard bands (the
 * other back-ends frame the picture as HDMI, even with frank_video_set_dvi),
 * so no sound and no info frames either. Some older DVI monitors show
 * nothing, or lose the picture, with those, and take this one.
 *
 * 640x480@60, 800 x 525 pixels at 25.2 MHz. A line is 400 bytes, each byte
 * two output pixels: hsync (96 pixels), back porch (48), the 320 source
 * pixels doubled (640), front porch (16). DMA "line" sends a line's bytes to
 * the address machine, which makes each one table | byte << 4; "conv ctrl"
 * loads that into "conv", which sends the entry's 16 bytes (two pixels of 10
 * bit times) to the output machine: 6 data pins a bit time, the clock pair
 * by side-set (5 high, 5 low). "ctrl" loads "line" with the next line's
 * buffer; its IRQ, as a line starts, makes the line after the next.
 *
 * Bytes 252..255 are the control symbols (blank, hsync, vsync, both): a
 * picture's 252..255 are shown as the nearest of the other colours. A doubled
 * pixel is its symbol, then the symbol with bits 0..7 inverted: DC balanced
 * by the pair, each decodes to the colour or one step off in its lowest bit
 * (murm386's table, kept as it is: it is what those monitors take).
 *
 * A board with its own pair order (video.hdmi.pairs: OL) has no six data pins
 * in a row: there the output machine drives all eight pins, the clock pair in
 * the data, an entry 20 bytes in 32 (an 8 KB table in SRAM).
 */

#include "hdmi_murm.h"

#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "pico.h"
#include "../pio_video_compat.h"
#include "../hdmi_lane_order.h"

#ifndef FRANK_PIO_VIDEO
#error "hdmi_murm: the board names no PIO for video (boards/<id>.yaml pio.video)"
#endif
/* a bit time is clk_sys / 252 MHz: a whole number of cycles at 252 and 504;
 * at 378 the divider's 1.5 alternates 1 and 2 cycles, which DVI monitors
 * take too (the UKTailwind's top clock, reported working) */
#if defined(FRANK_CPU_MHZ) && FRANK_CPU_MHZ % 126
#error "hdmi_murm: clk_sys must be a multiple of 126 MHz (a bit time is clk_sys / 252 MHz)"
#endif

/* the IRQ's loops must stay loops: no memset/memcpy calls into flash */
#define IRQ_FN(name) __attribute__((optimize("no-tree-loop-distribute-patterns"))) __not_in_flash_func(name)

#define PIO_VIDEO PIO_INSTANCE(FRANK_PIO_VIDEO)
#define DMA_CTRL 0
#define DMA_LINE 1
#define DMA_CONV_CTRL 2
#define DMA_CONV 3

#define LINE_BYTES 400
#define HSYNC_BYTES 48
#define PIC_FIRST 72
#define PIC_BYTES 320
#define PIC_END (PIC_FIRST + PIC_BYTES)
#define ACTIVE_LINES 480
#define VSYNC_FIRST 490 /* 490, 491 */
#define TOTAL_LINES 525

/* the control symbols' bytes: C0 hsync, C1 vsync on the blue lane, low active */
#define CTRL_BLANK 252
#define CTRL_HSYNC 253
#define CTRL_VSYNC 254
#define CTRL_BOTH 255
#define CTRL_FIRST CTRL_BLANK
/* the control symbols, C1C0, bit 0 sent first */
#define CTL_00 0x354 /* 0b1101010100 */
#define CTL_01 0x0AB /* 0b0010101011 */
#define CTL_10 0x154 /* 0b0101010100 */
#define CTL_11 0x2AB /* 0b1010101011 */

#if !FRANK_TMDS_SIDESET
#define PINS8 1
#define ENTRY_WORDS 5
#define ENTRY_SHIFT 5
#else
#define PINS8 0
#define ENTRY_WORDS 4
#define ENTRY_SHIFT 4
#endif
#define TABLE_BYTES (256u << ENTRY_SHIFT)
#define ENTRY(i) (table + ((uint32_t)(i) << (ENTRY_SHIFT - 2)))

#if PINS8
static uint32_t table[TABLE_BYTES / 4] __attribute__((aligned(TABLE_BYTES)));
#else
/* SCRATCH_X's 4 KB, as PIO HDMI's palette (the linker puts it at the start) */
static uint32_t table[TABLE_BYTES / 4] __attribute__((section(".scratch_x.hdmi_pal"), aligned(TABLE_BYTES)));
#endif

/* the palette staged by core 0, copied in at the next vertical blank */
static uint32_t stage[CTRL_FIRST][ENTRY_WORDS];
static uint8_t stage_remap[4], stage_black;
static volatile bool stage_pending;
static bool started;

static uint8_t remap[4]; /* what a picture's 252..255 are shown as */
static uint8_t black;    /* the black index, for a NULL row */

static uint32_t lines[4][LINE_BYTES / 4];
static uint32_t *line_ptr[4]; /* what "ctrl" loads into "line" */
static uint32_t isr_line = TOTAL_LINES - 1; /* the line "line" has just started */
static uint32_t isr_seq = (uint32_t)-1;     /* lines started: & 3 is its buffer */

static uint16_t tmds[256];
static uint sm_video, sm_conv;
static hdmi_murm_row_cb_t row_cb;
static void (*vsync_cb)(void);

volatile uint32_t hdmi_murm_frame_count;
#if PICO_RP2040
volatile uint32_t hdmi_murm_fifo_stalls, hdmi_murm_irq_max_us;
#endif

/* murm386's TMDS encoder: the 8 bits, XOR or XNOR in bit 8, bit 9 the XNOR's */
static uint tmds_encoder(const uint8_t d8) {
    int s1 = 0;
    for (int i = 0; i < 8; i++) s1 += (d8 & (1 << i)) ? 1 : 0;
    bool is_xnor = false;
    if ((s1 > 4) || ((s1 == 4) && ((d8 & 1) == 0))) is_xnor = true;
    uint16_t d_out = d8 & 1;
    uint16_t qi = d_out;
    for (int i = 1; i < 8; i++) {
        d_out |= ((qi << 1) ^ (d8 & (1 << i))) ^ (is_xnor << i);
        qi = d_out & (1 << i);
    }
    if (is_xnor) d_out |= 1 << 9;
    else d_out |= 1 << 8;
    return d_out;
}

#if PINS8
/* the board's order (video.hdmi.pairs): per GPIO pair from the base, its lane
 * (D0..D2, 3 the clock) and whether its + pin comes first */
static const uint8_t pair_lane[4] = {FRANK_VIDEO_HDMI_PAIR0_LANE, FRANK_VIDEO_HDMI_PAIR1_LANE,
                                     FRANK_VIDEO_HDMI_PAIR2_LANE, FRANK_VIDEO_HDMI_PAIR3_LANE};
static const uint8_t pair_pfirst[4] = {FRANK_VIDEO_HDMI_PAIR0_PFIRST, FRANK_VIDEO_HDMI_PAIR1_PFIRST,
                                       FRANK_VIDEO_HDMI_PAIR2_PFIRST, FRANK_VIDEO_HDMI_PAIR3_PFIRST};

/* a pixel's 10 bit times on the 8 pins, a byte each; the clock high (+) for
 * the first five, as the side-set's on the FRANK layout */
static void ser8(uint8_t *out, const uint16_t sym[3]) {
    for (int t = 0; t < 10; t++) {
        uint8_t v = 0;
        for (int p = 0; p < 4; p++) {
            const unsigned bit = pair_lane[p] == 3 ? t < 5 : (sym[pair_lane[p]] >> t) & 1u;
            v |= (pair_pfirst[p] ? bit | (bit ^ 1u) << 1 : (bit ^ 1u) | bit << 1) << (2 * p);
        }
        out[t] = v;
    }
}
#else
/* murm386's get_ser_diff_data: a pixel's 10 bit times on the 6 data pins, 5
 * to a word (30 bits, the output machine's autopull) */
static uint64_t ser6(const uint16_t dataR, const uint16_t dataG, const uint16_t dataB) {
#if FRANK_VIDEO_HDMI_HAS_PAIRS
    return frank_tmds_ser_lane(dataB, 0) | frank_tmds_ser_lane(dataG, 1) | frank_tmds_ser_lane(dataR, 2);
#else
    uint64_t out64 = 0;
    for (int i = 0; i < 10; i++) {
        out64 <<= 6;
        if (i == 5) out64 <<= 2;
        uint8_t bR = (dataR >> (9 - i)) & 1;
        uint8_t bG = (dataG >> (9 - i)) & 1;
        uint8_t bB = (dataB >> (9 - i)) & 1;
        bR |= (bR ^ 1) << 1;
        bG |= (bG ^ 1) << 1;
        bB |= (bB ^ 1) << 1;
        if (FRANK_VIDEO_HDMI_INVERT_PAIRS) {
            bR ^= 0b11;
            bG ^= 0b11;
            bB ^= 0b11;
        }
        uint8_t d6;
        if (FRANK_VIDEO_HDMI_RGB_NOT_BGR) d6 = (bR << 4) | (bG << 2) | (bB << 0);
        else d6 = (bB << 4) | (bG << 2) | (bR << 0);
        out64 |= d6;
    }
    return out64;
#endif
}
#endif

/* an entry: pixel a, then pixel b, each its lanes' symbols {D0 blue, D1
 * green, D2 red} */
static void make_entry(uint32_t *e, const uint16_t a[3], const uint16_t b[3]) {
#if PINS8
    uint8_t bytes[20];
    ser8(bytes, a);
    ser8(bytes + 10, b);
    for (int k = 0; k < 5; k++)
        e[k] = bytes[4 * k] | (uint32_t)bytes[4 * k + 1] << 8 | (uint32_t)bytes[4 * k + 2] << 16 |
               (uint32_t)bytes[4 * k + 3] << 24;
#else
    const uint64_t sa = ser6(a[2], a[1], a[0]), sb = ser6(b[2], b[1], b[0]);
    e[0] = (uint32_t)sa;
    e[1] = (uint32_t)(sa >> 32);
    e[2] = (uint32_t)sb;
    e[3] = (uint32_t)(sb >> 32);
#endif
}

/* a colour doubled: its symbols, then bits 0..7 inverted (murm386's
 * HDMI_DC_BAL_XOR on the serialized pair) */
static void colour_entry(uint32_t *e, const uint8_t *rgb) {
    const uint16_t a[3] = {tmds[rgb[2]], tmds[rgb[1]], tmds[rgb[0]]};
    const uint16_t b[3] = {a[0] ^ 0xffu, a[1] ^ 0xffu, a[2] ^ 0xffu};
    make_entry(e, a, b);
}

/* a control symbol on the blue lane (the syncs), C = 00 on the others */
static void ctrl_entry(uint32_t *e, uint16_t blue) {
    const uint16_t s[3] = {blue, CTL_00, CTL_00};
    make_entry(e, s, s);
}

/* the entry nearest to r, g, b of 0..251 (murm386's hdmi_update_vga256_remap) */
static uint8_t nearest(const uint8_t *rgb, int stride, int r, int g, int b) {
    unsigned best = 0;
    int best_error = 0x7fffffff;
    for (unsigned j = 0; j < CTRL_FIRST; j++) {
        const uint8_t *c = rgb + j * stride;
        const int dr = r - c[0], dg = g - c[1], db = b - c[2];
        const int error = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
        if (error < best_error) {
            best_error = error;
            best = j;
            if (!error) break;
        }
    }
    return (uint8_t)best;
}

/* the staged palette into the table: at the vertical blank (a blank line on
 * the wire reads only the control entries), or before the start */
static void IRQ_FN(take_stage)(void) {
    for (int i = 0; i < CTRL_FIRST; i++) {
        uint32_t *e = ENTRY(i);
        for (int k = 0; k < ENTRY_WORDS; k++) e[k] = stage[i][k];
    }
    for (int k = 0; k < 4; k++) remap[k] = stage_remap[k];
    black = stage_black;
    __dmb();
    stage_pending = false;
}

static inline void fill(uint32_t *p, uint32_t byte, int words) {
    const uint32_t v = byte * 0x01010101u;
    for (int i = 0; i < words; i++) p[i] = v;
}

static uint32_t __not_in_flash_func(fix_word)(uint32_t w) {
    uint32_t o = 0;
    for (int k = 0; k < 32; k += 8) {
        uint32_t c = (w >> k) & 0xffu;
        if (c >= CTRL_FIRST) c = remap[c - CTRL_FIRST];
        o |= c << k;
    }
    return o;
}

/* 320 source pixels into the line, 252..255 to their nearest colours */
static void IRQ_FN(copy_row)(uint32_t *d, const uint8_t *src) {
    if (((uintptr_t)src & 3) == 0) {
        const uint32_t *s = (const uint32_t *)src;
        for (int i = 0; i < PIC_BYTES / 4; i++) {
            uint32_t w = s[i];
            /* a byte is 252..255 when its bits 7..2 are all set */
            if (w & (w << 1) & (w << 2) & (w << 3) & (w << 4) & (w << 5) & 0x80808080u) w = fix_word(w);
            d[i] = w;
        }
    } else {
        uint8_t *b = (uint8_t *)d;
        for (int i = 0; i < PIC_BYTES; i++) {
            const uint8_t c = src[i];
            b[i] = c >= CTRL_FIRST ? remap[c - CTRL_FIRST] : c;
        }
    }
}

/* line 0..524 into buffer slot; the picture's odd line repeats the even one
 * made just before it, in the slot before */
static void IRQ_FN(make_line)(uint32_t line, uint32_t slot) {
    uint32_t *d = lines[slot];
    if (line < ACTIVE_LINES) {
        fill(d, CTRL_HSYNC, HSYNC_BYTES / 4);
        fill(d + HSYNC_BYTES / 4, CTRL_BLANK, (PIC_FIRST - HSYNC_BYTES) / 4);
        fill(d + PIC_END / 4, CTRL_BLANK, (LINE_BYTES - PIC_END) / 4);
        uint32_t *pic = d + PIC_FIRST / 4;
        if (line & 1) {
            const uint32_t *s = lines[(slot - 1) & 3] + PIC_FIRST / 4;
            for (int i = 0; i < PIC_BYTES / 4; i++) pic[i] = s[i];
            return;
        }
        const uint8_t *src = row_cb ? row_cb(line >> 1) : NULL;
        if (src) copy_row(pic, src);
        else fill(pic, black, PIC_BYTES / 4);
    } else if (line == VSYNC_FIRST || line == VSYNC_FIRST + 1) {
        fill(d, CTRL_BOTH, HSYNC_BYTES / 4);
        fill(d + HSYNC_BYTES / 4, CTRL_VSYNC, (LINE_BYTES - HSYNC_BYTES) / 4);
    } else {
        fill(d, CTRL_HSYNC, HSYNC_BYTES / 4);
        fill(d + HSYNC_BYTES / 4, CTRL_BLANK, (LINE_BYTES - HSYNC_BYTES) / 4);
    }
}

/* "ctrl" has loaded "line": a line starts. The next one is ready (made two
 * IRQs ago); this makes the one after it. */
static void IRQ_FN(dma_irq)(void) {
#if PICO_RP2040
    const uint32_t t0 = timer_hw->timerawl;
#endif
    dma_hw->ints0 = 1u << DMA_CTRL;
#if PICO_RP2040
    const uint32_t stall = 1u << (PIO_FDEBUG_TXSTALL_LSB + sm_video);
    if (PIO_VIDEO->fdebug & stall) {
        PIO_VIDEO->fdebug = stall;
        if (hdmi_murm_frame_count) hdmi_murm_fifo_stalls++;
    }
#endif
    const uint32_t line = isr_line + 1 == TOTAL_LINES ? 0 : isr_line + 1;
    const uint32_t seq = isr_seq + 1;
    isr_line = line;
    isr_seq = seq;
    dma_channel_set_read_addr(DMA_CTRL, &line_ptr[(seq + 1) & 3], false);
    if (line == ACTIVE_LINES) {
        /* the picture is out (its last bytes in the FIFOs are front porch) */
        hdmi_murm_frame_count++;
        if (stage_pending) take_stage();
        if (vsync_cb) vsync_cb();
    }
    const uint32_t next = line + 2 >= TOTAL_LINES ? line + 2 - TOTAL_LINES : line + 2;
    make_line(next, (seq + 2) & 3);
#if PICO_RP2040
    const uint32_t dt = timer_hw->timerawl - t0;
    if (dt > hdmi_murm_irq_max_us) hdmi_murm_irq_max_us = dt;
#endif
}

void hdmi_murm_set_row_callback(hdmi_murm_row_cb_t cb) { row_cb = cb; }
void hdmi_murm_set_vsync_callback(void (*cb)(void)) { vsync_cb = cb; }

void hdmi_murm_set_palette(const uint8_t *rgb, int stride) {
    while (stage_pending) tight_loop_contents();
    for (int i = 0; i < CTRL_FIRST; i++) colour_entry(stage[i], rgb + i * stride);
    for (int k = 0; k < 4; k++) {
        const uint8_t *c = rgb + (CTRL_FIRST + k) * stride;
        stage_remap[k] = nearest(rgb, stride, c[0], c[1], c[2]);
    }
    stage_black = nearest(rgb, stride, 0, 0, 0);
    __dmb();
    stage_pending = true;
    if (!started) take_stage();
}

static void pio_set_x(PIO pio, uint sm, uint32_t v) {
    for (int i = 0; i < 8; i++) { /* right shifts: the low nibble first */
        pio_sm_exec(pio, sm, pio_encode_set(pio_x, (v >> (i * 4)) & 0xf));
        pio_sm_exec(pio, sm, pio_encode_in(pio_x, 4));
    }
    pio_sm_exec(pio, sm, pio_encode_mov(pio_x, pio_isr));
    pio_sm_exec(pio, sm, pio_encode_mov(pio_isr, pio_null)); /* the first address whole */
}

static void pin_init(uint pin) {
    pio_gpio_init(PIO_VIDEO, pin);
    gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_slew_rate(pin, GPIO_SLEW_RATE_FAST);
}

void hdmi_murm_init(void) {
    frank_pio_video_check_tmds();
    for (int i = 0; i < 256; i++) tmds[i] = (uint16_t)tmds_encoder((uint8_t)i);
    /* black until a palette comes; the control symbols for good */
    static const uint8_t zero[3];
    for (int i = 0; i < CTRL_FIRST; i++) colour_entry(ENTRY(i), zero);
    ctrl_entry(ENTRY(CTRL_BLANK), CTL_11);
    ctrl_entry(ENTRY(CTRL_HSYNC), CTL_10);
    ctrl_entry(ENTRY(CTRL_VSYNC), CTL_01);
    ctrl_entry(ENTRY(CTRL_BOTH), CTL_00);
    for (int k = 0; k < 4; k++) line_ptr[k] = lines[k];

    for (int i = 0; i < 4; i++) dma_channel_claim(i);
#if FRANK_PIO_VIDEO == 0 && FRANK_PIO0_GPIO_BASE || FRANK_PIO_VIDEO == 1 && FRANK_PIO1_GPIO_BASE || \
    FRANK_PIO_VIDEO == 2 && FRANK_PIO2_GPIO_BASE
    pio_set_gpio_base(PIO_VIDEO, 16); /* 0 or 16 only: GPIO 16..47 */
#endif
    sm_conv = (uint)pio_claim_unused_sm(PIO_VIDEO, true);
    sm_video = (uint)pio_claim_unused_sm(PIO_VIDEO, true);

    /* the address machine: table | byte << ENTRY_SHIFT */
    static uint16_t conv_instr[4];
    conv_instr[0] = pio_encode_pull(false, true);
    conv_instr[1] = pio_encode_in(pio_osr, 8);
    conv_instr[2] = pio_encode_in(pio_x, 32 - 8 - ENTRY_SHIFT);
    conv_instr[3] = pio_encode_push(false, true);
    static const struct pio_program conv_program = {.instructions = conv_instr, .length = 4, .origin = -1};
#if PINS8
    /* the output: a bit time on all 8 pins, the clock among them */
    static const uint16_t video_instr[] = {0x6008}; /* out pins, 8 */
    static const struct pio_program video_program = {.instructions = video_instr, .length = 1, .origin = -1};
#else
    /* the output: a pixel in 10 bit times on the 3 data pairs, the clock by side-set */
    static const uint16_t video_instr[] = {
        FRANK_TMDS_CLK_HIGH, FRANK_TMDS_CLK_HIGH, FRANK_TMDS_CLK_HIGH, FRANK_TMDS_CLK_HIGH, FRANK_TMDS_CLK_HIGH,
        FRANK_TMDS_CLK_LOW, FRANK_TMDS_CLK_LOW, FRANK_TMDS_CLK_LOW, FRANK_TMDS_CLK_LOW, FRANK_TMDS_CLK_LOW,
    };
    static const struct pio_program video_program = {.instructions = video_instr, .length = 10, .origin = -1};
#endif
    const uint off_conv = pio_add_program(PIO_VIDEO, &conv_program);
    const uint off_video = pio_add_program(PIO_VIDEO, &video_program);

    pio_sm_config cc = pio_get_default_sm_config();
    sm_config_set_wrap(&cc, off_conv, off_conv + conv_program.length - 1);
    sm_config_set_in_shift(&cc, true, false, 32);
    pio_sm_init(PIO_VIDEO, sm_conv, off_conv, &cc);
    pio_set_x(PIO_VIDEO, sm_conv, (uint32_t)table >> (8 + ENTRY_SHIFT));

    cc = pio_get_default_sm_config();
    sm_config_set_wrap(&cc, off_video, off_video + video_program.length - 1);
#if PINS8
    for (int i = 0; i < 8; i++) pin_init(FRANK_VIDEO_HDMI_BASE + i);
    pio_sm_set_consecutive_pindirs(PIO_VIDEO, sm_video, FRANK_VIDEO_HDMI_BASE, 8, true);
    sm_config_set_out_pins(&cc, FRANK_VIDEO_HDMI_BASE, 8);
    sm_config_set_out_shift(&cc, true, true, 32);
#else
    sm_config_set_sideset_pins(&cc, FRANK_VIDEO_HDMI_CLK);
    sm_config_set_sideset(&cc, 2, false, false);
    for (int i = 0; i < 2; i++) pin_init(FRANK_VIDEO_HDMI_CLK + i);
    for (int i = 0; i < 6; i++) pin_init(FRANK_VIDEO_HDMI_DATA + i);
    frank_pio_video_clock_pins(PIO_VIDEO, sm_video, FRANK_VIDEO_HDMI_CLK);
    pio_sm_set_consecutive_pindirs(PIO_VIDEO, sm_video, FRANK_VIDEO_HDMI_DATA, 6, true);
    sm_config_set_out_pins(&cc, FRANK_VIDEO_HDMI_DATA, 6);
    sm_config_set_out_shift(&cc, true, true, 30);
#endif
    sm_config_set_fifo_join(&cc, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv(&cc, (float)clock_get_hz(clk_sys) / 252000000.0f);
    pio_sm_init(PIO_VIDEO, sm_video, off_video, &cc);

    /* "line": a line's bytes to the address machine, then "ctrl" */
    dma_channel_config d = dma_channel_get_default_config(DMA_LINE);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_8);
    channel_config_set_chain_to(&d, DMA_CTRL);
    channel_config_set_high_priority(&d, true);
    channel_config_set_read_increment(&d, true);
    channel_config_set_write_increment(&d, false);
    channel_config_set_dreq(&d, pio_get_dreq(PIO_VIDEO, sm_conv, true));
    dma_channel_configure(DMA_LINE, &d, &PIO_VIDEO->txf[sm_conv], lines[0], LINE_BYTES, false);

    /* "ctrl": the next line's buffer into "line", which it starts */
    d = dma_channel_get_default_config(DMA_CTRL);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_32);
    channel_config_set_chain_to(&d, DMA_LINE);
    channel_config_set_high_priority(&d, true);
    channel_config_set_read_increment(&d, false);
    channel_config_set_write_increment(&d, false);
    dma_channel_configure(DMA_CTRL, &d, &dma_hw->ch[DMA_LINE].read_addr, &line_ptr[0], 1, false);

    /* "conv": an entry to the output machine */
    d = dma_channel_get_default_config(DMA_CONV);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_32);
    channel_config_set_chain_to(&d, DMA_CONV_CTRL);
    channel_config_set_high_priority(&d, true);
    channel_config_set_read_increment(&d, true);
    channel_config_set_write_increment(&d, false);
    channel_config_set_dreq(&d, pio_get_dreq(PIO_VIDEO, sm_video, true));
    dma_channel_configure(DMA_CONV, &d, &PIO_VIDEO->txf[sm_video], table, ENTRY_WORDS, false);

    /* "conv ctrl": the address machine's output into "conv", which it starts */
    d = dma_channel_get_default_config(DMA_CONV_CTRL);
    frank_pio_video_dma_priority(&d);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_32);
    channel_config_set_chain_to(&d, DMA_CONV);
    channel_config_set_read_increment(&d, false);
    channel_config_set_write_increment(&d, false);
    channel_config_set_dreq(&d, pio_get_dreq(PIO_VIDEO, sm_conv, false));
    dma_channel_configure(DMA_CONV_CTRL, &d, &dma_hw->ch[DMA_CONV].read_addr, &PIO_VIDEO->rxf[sm_conv], 1, false);

    make_line(0, 0);
    make_line(1, 1);
}

void hdmi_murm_start(void) {
    frank_pio_video_bus_priority();
    irq_set_exclusive_handler(DMA_IRQ_0, dma_irq);
    irq_set_priority(DMA_IRQ_0, 0);
    dma_channel_acknowledge_irq0(DMA_CTRL);
    dma_channel_set_irq0_enabled(DMA_CTRL, true);
    irq_set_enabled(DMA_IRQ_0, true);
    started = true;
    pio_sm_set_enabled(PIO_VIDEO, sm_conv, true);
    pio_sm_set_enabled(PIO_VIDEO, sm_video, true);
    dma_channel_start(DMA_CONV_CTRL);
    dma_channel_start(DMA_CTRL);
}
