/*
 * frank-sdk example: diag — every driver the board has, checked from the console.
 *
 *   ~C sd~ / ~C sd bench~       the card: size, free, root; SDIO speed
 *   ~C sdtest WRITE~            create, read back and compare a 1 MiB file
 *   ~C aswitch i2s|pwm|hdmi~    switch output without reboot (RP2040)
 *   ~C diagstat~                resource use, audio/video/input counters (RP2040)
 *   ~C audio i2s|pwm|hdmi~      switch the tone's output (reboots into it)
 *   ~C tone HZ~                 the test tone (0: silence)
 *   ~C astat~                   audio frames played (the real rate)
 *   ~C keys~                    input events seen (keyboard, mouse, pads)
 *   ~C rtc [set ...]~           the wall clock (DS3231 or RV-3032)
 * plus the platform's (help, clocks, mem, psram, bootinfo...).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico.h"   /* the board header first: the FRANK_HAS_* below come from it */
#include "frank/audio.h"
#include "frank/platform.h"
#include "frank/rtc.h"
#ifdef FRANK_HAS_SD
#include "frank/storage.h"
#endif
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#if PICO_RP2040
#include "hardware/dma.h"
#include "hardware/pio.h"
#endif
#include "pico/stdlib.h"
#if __has_include("frank/video.h") && defined(FRANK_HAS_VIDEO)
#include "frank/video.h"
#define DIAG_VIDEO 1
#endif
#if __has_include("frank/input.h")
#include "frank/input.h"
#define DIAG_INPUT 1
#endif

/* ---- the tone ---- */
static volatile unsigned tone_hz = 440;
static uint32_t phase;
static uint32_t last_n, last_t;
#if PICO_RP2040
static void service(void);
#endif

static void feed_audio(void) {
    uint32_t buf[64];
    while (frank_audio_free() >= 64) {
        const uint32_t step = (uint32_t)(((uint64_t)tone_hz << 32) / 44100u);
        for (int i = 0; i < 64; i++) {
            int32_t tri = (int32_t)(phase >> 16);
            int16_t s = tone_hz ? (int16_t)((tri < 32768 ? tri : 65535 - tri) - 16384) : 0;
            buf[i] = (uint16_t)s | (uint32_t)(uint16_t)s << 16;
            phase += step;
        }
        frank_audio_write(buf, 64);
    }
}

static void cmd_tone(const char *a) { tone_hz = (unsigned)strtoul(a, NULL, 0); }

static void cmd_astat(const char *a) {
    (void)a;
    uint32_t n = frank_audio_consumed(), t = time_us_32();
    printf("audio %s: %lu frames played", frank_audio_name(), (unsigned long)n);
    if (last_t) printf(", %lu a second since the last astat", (unsigned long)((uint64_t)(n - last_n) * 1000000u / (t - last_t)));
    printf("\n");
    last_n = n;
    last_t = t;
}

/* the output survives the reboot in watchdog scratch 2 (4-7 are the boot ROM's: watchdog_reboot clears 4) */
#define AUDIO_TAG 0xA0D10000u
static void cmd_audio(const char *a) {
    int o = !strncmp(a, "i2s", 3) ? FRANK_AUDIO_I2S : !strncmp(a, "pwm", 3) ? FRANK_AUDIO_PWM
          : !strncmp(a, "hdmi", 4) ? FRANK_AUDIO_HDMI : FRANK_AUDIO_AUTO;
    watchdog_hw->scratch[2] = AUDIO_TAG | (uint32_t)o;
    printf("audio: rebooting into %s\n", a);
    frank_reboot_clean(false);
}

#if PICO_RP2040
static void cmd_aswitch(const char *a) {
    frank_audio_out_t out;
    if (!strcmp(a, "i2s")) out = FRANK_AUDIO_I2S;
    else if (!strcmp(a, "pwm")) out = FRANK_AUDIO_PWM;
    else if (!strcmp(a, "hdmi")) out = FRANK_AUDIO_HDMI;
    else { printf("aswitch: expected i2s, pwm or hdmi\n"); return; }
    if (!frank_audio_available(out)) {
        printf("aswitch: %s unavailable; current output unchanged\n", a);
        return;
    }
    int result = frank_audio_switch(out, 44100);
    last_t = 0;  /* each output has its own consumed counter */
    feed_audio();
    printf("aswitch: %s (%s)\n", result < 0 ? "FAIL" : "OK", frank_audio_name());
}
#endif

#ifdef FRANK_HAS_SD
/* ---- RP2040 integration: keep audio/input/animation serviced during SD I/O ---- */
#if PICO_RP2040
#define TEST_PATH "0:/frank_diag.bin"
#define TEST_BYTES (1024u * 1024u)
#define TEST_SEED 0x6d75726du
static uint32_t blk[1024];
static FRESULT mount_result;
static uint32_t service_at, service_gap;
extern volatile uint32_t sd_crc_errors, sd_token_errors, sd_retries;

static uint32_t next_word(uint32_t *state) {
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *state = x;
}

static void sd_service(void) {
    uint32_t now = time_us_32(), gap = now - service_at;
    if (gap > service_gap) service_gap = gap;
    service_at = now;
    service();
}

static unsigned long kib_per_second(uint32_t bytes, uint64_t us) {
    return us ? (unsigned long)((uint64_t)bytes * 1000000u / us / 1024u) : 0;
}

static void cmd_sdtest(const char *a) {
    if (strcmp(a, "WRITE")) {
        printf("sdtest: use sdtest WRITE to create, verify and remove " TEST_PATH "\n");
        return;
    }
    if (mount_result != FR_OK) {
        printf("sdtest: mount failed (%d); insert the card and reboot\n", (int)mount_result);
        return;
    }
    service();
    service_at = time_us_32();
    service_gap = 0;
    uint32_t crc0 = sd_crc_errors, token0 = sd_token_errors, retry0 = sd_retries;
    uint32_t audio0 = frank_audio_consumed();
#ifdef DIAG_VIDEO
    uint32_t video0 = frank_video_frame_count();
#endif
    uint64_t t0 = time_us_64();
    FIL f;
    FRESULT r = f_open(&f, TEST_PATH, FA_CREATE_NEW | FA_WRITE);
    sd_service();
    if (r != FR_OK) {
        printf("sdtest: cannot create " TEST_PATH " (%d); no existing file overwritten\n", (int)r);
        return;
    }
    uint32_t state = TEST_SEED, written = 0, read = 0, bad = 0;
    const char *failure = NULL;
    while (written < TEST_BYTES) {
        frank_crumb(2, written);
        for (unsigned i = 0; i < sizeof blk / sizeof blk[0]; ++i) blk[i] = next_word(&state);
        UINT n = 0;
        r = f_write(&f, blk, sizeof blk, &n);
        written += n;
        sd_service();
        if (r != FR_OK || n != sizeof blk) { failure = "write"; break; }
    }
    FRESULT close_result = f_close(&f);
    sd_service();
    uint64_t write_us = time_us_64() - t0;
    if (!failure && close_result != FR_OK) { failure = "write close"; r = close_result; }

    uint64_t read_us = 0;
    if (!failure) {
        uint64_t t = time_us_64();
        r = f_open(&f, TEST_PATH, FA_READ);
        sd_service();
        if (r != FR_OK) failure = "read open";
        else {
            if (f_size(&f) != TEST_BYTES) failure = "size";
            state = TEST_SEED;
            while (!failure && read < TEST_BYTES) {
                frank_crumb(3, read);
                UINT n = 0;
                r = f_read(&f, blk, sizeof blk, &n);
                read += n;
                if (r != FR_OK || n != sizeof blk) failure = "read";
                else for (unsigned i = 0; i < sizeof blk / sizeof blk[0]; ++i)
                    if (blk[i] != next_word(&state)) ++bad;
                sd_service();
            }
            close_result = f_close(&f);
            sd_service();
            if (!failure && close_result != FR_OK) { failure = "read close"; r = close_result; }
            if (!failure && bad) failure = "data mismatch";
        }
        read_us = time_us_64() - t;
    }
    if (!failure) {
        r = f_unlink(TEST_PATH);
        sd_service();
        if (r != FR_OK) failure = "cleanup";
    }
    uint64_t elapsed = time_us_64() - t0;
    printf("sdtest: %s, written %lu, read %lu, bad words %lu; write %lu KiB/s, read %lu KiB/s\n",
           failure ? "FAIL" : "PASS", (unsigned long)written, (unsigned long)read,
           (unsigned long)bad, kib_per_second(written, write_us), kib_per_second(read, read_us));
    printf("sdtest load: %llu us, max service gap %lu us, audio frames taken %lu",
           (unsigned long long)elapsed, (unsigned long)service_gap,
           (unsigned long)(frank_audio_consumed() - audio0));
#ifdef DIAG_VIDEO
    printf(", video frames %lu", (unsigned long)(frank_video_frame_count() - video0));
#endif
    printf("\n");
    printf("sdtest SPI delta: crc %lu, token %lu, retries %lu\n",
           (unsigned long)(sd_crc_errors - crc0), (unsigned long)(sd_token_errors - token0),
           (unsigned long)(sd_retries - retry0));
    if (failure) printf("sdtest: %s (FatFs %d, close %d); inspect " TEST_PATH "\n",
                        failure, (int)r, (int)close_result);
}
#else
/* ---- the card: a 1 MB file written, read back, compared ---- */
static void cmd_sdtest(const char *a) {
    (void)a;
    static uint32_t blk[1024];
    FIL f;
    uint32_t t0 = time_us_32();
    FRESULT r = f_open(&f, "/frank_diag.bin", FA_CREATE_ALWAYS | FA_WRITE);
    UINT n;
    for (uint32_t k = 0; r == FR_OK && k < 256; k++) {
        for (int i = 0; i < 1024; i++) blk[i] = k * 1024 + i * 2654435761u;
        r = f_write(&f, blk, sizeof(blk), &n);
        frank_watchdog_feed();
    }
    if (r == FR_OK) r = f_close(&f);
    uint32_t t1 = time_us_32();
    uint32_t bad = 0;
    if (r == FR_OK) r = f_open(&f, "/frank_diag.bin", FA_READ);
    for (uint32_t k = 0; r == FR_OK && k < 256; k++) {
        r = f_read(&f, blk, sizeof(blk), &n);
        for (int i = 0; i < 1024; i++) bad += blk[i] != k * 1024 + i * 2654435761u;
        frank_watchdog_feed();
    }
    if (r == FR_OK) f_close(&f);
    uint32_t t2 = time_us_32();
    f_unlink("/frank_diag.bin");
    printf("sdtest: %s (FatFs %d, %lu bad words); write %lu KB/s, read %lu KB/s\n",
           r == FR_OK && !bad ? "ok" : "FAILED", r, (unsigned long)bad,
           (unsigned long)(1024ull * 1000000 / (t1 - t0 + 1)), (unsigned long)(1024ull * 1000000 / (t2 - t1 + 1)));
}
#endif
#endif

#ifdef DIAG_VIDEO
static uint8_t fb[FRANK_VIDEO_H][FRANK_VIDEO_W];
static const uint8_t *__not_in_flash_func(row)(uint32_t y) { return fb[y]; }
static void core1_main(void) {
    frank_video_start();
    while (1) __wfi();
}
#endif

/* ---- the wall clock ---- */
static frank_rtc_t rtc;

static void cmd_rtc(const char *a) {
#if PICO_RP2040 && defined(FRANK_I2C_SDA) && defined(FRANK_NESPAD_DATA2) && \
    ((!FRANK_NO_NESPAD && FRANK_I2C_SDA == FRANK_NESPAD_DATA && FRANK_I2C_SCL == FRANK_NESPAD_DATA2) || \
     (FRANK_USB_HOST == 2 && defined(FRANK_USB_PIO_USB_DP) && FRANK_I2C_SDA == FRANK_USB_PIO_USB_DP))
    printf("rtc: I2C pins are in use by input in this build\n");
    return;
#endif
    if (rtc.chip == FRANK_RTC_NONE && frank_rtc_init_board(&rtc) == FRANK_RTC_NONE) {
        printf("rtc: none answers on this board's I2C\n");
        return;
    }
    frank_rtc_time_t t;
    unsigned y, mo, d, h, mi, s;
    if (!strncmp(a, "set ", 4)) {
        if (sscanf(a + 4, "%u-%u-%u %u:%u:%u", &y, &mo, &d, &h, &mi, &s) != 6) {
            printf("rtc set YYYY-MM-DD hh:mm:ss\n");
            return;
        }
        t = (frank_rtc_time_t){(uint16_t)y, (uint8_t)mo, (uint8_t)d, (uint8_t)h, (uint8_t)mi, (uint8_t)s};
        printf("rtc set: %s\n", frank_rtc_set(&rtc, &t) ? "ok" : "FAILED (a real date, 2000..2099?)");
    }
    bool lost;
    if (!frank_rtc_read(&rtc, &t, &lost)) {
        printf("rtc: %s does not answer\n", frank_rtc_chip_name(rtc.chip));
        return;
    }
    printf("rtc: %s %04u-%02u-%02u %02u:%02u:%02u%s\n", frank_rtc_chip_name(rtc.chip), t.year, t.mon, t.day,
           t.hour, t.min, t.sec, lost ? " (lost: the battery ran out or was never fitted; rtc set)" : "");
}

#ifdef DIAG_INPUT
static void cmd_keys(const char *a) {
    (void)a;
    frank_input_report();
}
#endif


#if PICO_RP2040 && defined(DIAG_INPUT)
static uint32_t mouse_events;
static int64_t mouse_x, mouse_y, mouse_w;
static uint8_t mouse_buttons;
#endif

#if PICO_RP2040
static void service(void) {
#ifdef DIAG_VIDEO
    static uint32_t seen, bar;
    uint32_t frame = frank_video_frame_count();
    if (frame != seen) {
        seen = frame;
        for (int x = 0; x < FRANK_VIDEO_W; x++) fb[bar][x] = (uint8_t)((x / 40) + 8 * (bar / 30));
        bar = (bar + 1) % FRANK_VIDEO_H;
        for (int x = 0; x < FRANK_VIDEO_W; x++) fb[bar][x] = 63;
    }
#endif
    frank_crumb_tick();
    frank_watchdog_feed();
    feed_audio();
#ifdef DIAG_INPUT
    frank_input_poll();
#if PICO_RP2040
    frank_key_t key;
    while (frank_input_key(&key)) {} /* updates the SDK's event counter/last key */
    int dx, dy, wheel;
    uint8_t buttons;
    if (frank_input_mouse(&dx, &dy, &wheel, &buttons)) {
        ++mouse_events;
        mouse_x += dx; mouse_y += dy; mouse_w += wheel;
    }
    mouse_buttons = buttons;
#endif
#endif
}

static void cmd_diagstat(const char *a) {
    (void)a;
    uint32_t dma = 0, sms[2] = {0};
    for (unsigned i = 0; i < NUM_DMA_CHANNELS; ++i)
        if (dma_channel_is_claimed(i)) dma |= 1u << i;
    for (unsigned i = 0; i < 2; ++i)
        for (unsigned sm = 0; sm < 4; ++sm)
            if (pio_sm_is_claimed(pio_get_instance(i), sm)) sms[i] |= 1u << sm;
    printf("diagstat: DMA mask %03lx, PIO0 SM mask %lx, PIO1 SM mask %lx\n",
           (unsigned long)dma, (unsigned long)sms[0], (unsigned long)sms[1]);
    printf("diagstat: SRAM free %lu bytes, audio %s, frames taken %lu, ring free %u\n",
           (unsigned long)frank_sram_free(), frank_audio_name(),
           (unsigned long)frank_audio_consumed(), frank_audio_free());
#ifdef DIAG_VIDEO
    printf("diagstat: video %s, frames %lu, core1 stack used %u bytes\n",
           frank_video_backend(), (unsigned long)frank_video_frame_count(), frank_core1_stack_used());
#endif
#ifdef DIAG_INPUT
    frank_input_report();
    printf("diagstat: mouse events %lu, x %lld y %lld wheel %lld buttons %02x; NES1 %05lx NES2 %05lx USB %05lx\n",
           (unsigned long)mouse_events, (long long)mouse_x, (long long)mouse_y,
           (long long)mouse_w, (unsigned)mouse_buttons, (unsigned long)frank_input_pad_nes(0),
           (unsigned long)frank_input_pad_nes(1), (unsigned long)frank_input_pad_usb());
#endif
#ifdef FRANK_HAS_SD
    printf("diagstat: SD mount %d, CRC %lu, token %lu, retries %lu\n",
           (int)mount_result, (unsigned long)sd_crc_errors, (unsigned long)sd_token_errors, (unsigned long)sd_retries);
#endif
}
#endif

int main(void) {
    frank_init("diag", FRANK_SDK_VERSION);
    frank_console_add("tone", cmd_tone, "HZ: the test tone (0: silence)");
    frank_console_add("astat", cmd_astat, "audio frames played and their rate");
    frank_console_add("audio", cmd_audio, "i2s|pwm|hdmi|auto: reboot into that output");
    frank_console_add("rtc", cmd_rtc, "[set YYYY-MM-DD hh:mm:ss]: the wall clock (DS3231, RV-3032)");
#if PICO_RP2040
    frank_console_add("aswitch", cmd_aswitch, "i2s|pwm|hdmi: switch output without reboot");
    frank_console_add("diagstat", cmd_diagstat, "resource masks, memory, video, audio, input, SD counters");
#endif
#ifdef FRANK_HAS_SD
#if PICO_RP2040
    frank_console_add("sdtest", cmd_sdtest, "WRITE: create, check and remove a 1 MiB file under load");
#else
    frank_console_add("sdtest", cmd_sdtest, "write, read back and check a 1 MB file");
#endif
#endif
#ifdef DIAG_INPUT
    frank_console_add("keys", cmd_keys, "input devices and the last events");
    frank_input_init();
#endif

#ifdef DIAG_VIDEO
    for (int y = 0; y < FRANK_VIDEO_H; y++)
        for (int x = 0; x < FRANK_VIDEO_W; x++) fb[y][x] = (uint8_t)((x / 40) + 8 * (y / 30));
    static uint8_t pal[256][3];
    for (int i = 0; i < 64; i++) {
        pal[i][0] = (uint8_t)((i & 7) * 36);
        pal[i][1] = (uint8_t)((i >> 3) * 36);
        pal[i][2] = (uint8_t)(255 - (i & 7) * 36);
    }
    frank_video_init();
    frank_video_set_palette(&pal[0][0], 3);
    frank_video_set_row_callback(row);
    frank_launch_core1(core1_main);
#endif

#ifdef FRANK_HAS_SD
#if PICO_RP2040
    mount_result = frank_sd_mount();
#else
    frank_sd_mount();
#endif
#endif
    int out = FRANK_AUDIO_AUTO;
#if PICO_RP2040
    if (frank_audio_available(FRANK_AUDIO_HDMI)) out = FRANK_AUDIO_HDMI;
#endif
    if ((watchdog_hw->scratch[2] & 0xFFFF0000u) == AUDIO_TAG) out = (int)(watchdog_hw->scratch[2] & 0xFF);
    frank_audio_init((frank_audio_out_t)out, 44100);

#if PICO_RP2040
    frank_watchdog_start(8000);
#else
    frank_watchdog_start(3000);
#endif
    frank_boot_ok();
#if PICO_RP2040
    for (uint32_t n = 0;; n++) {
        frank_crumb(1, n);
        frank_console_poll(NULL, NULL);
        service();
    }
#else
#ifdef DIAG_VIDEO
    uint32_t seen = frank_video_frame_count(), bar = 0;
#endif
    for (uint32_t n = 0;; n++) {
#ifdef DIAG_VIDEO
        /* a bar sweeping down, a line a frame: a capture that does not change is a hang */
        if (frank_video_frame_count() != seen) {
            seen = frank_video_frame_count();
            for (int x = 0; x < FRANK_VIDEO_W; x++) fb[bar][x] = (uint8_t)((x / 40) + 8 * (bar / 30));
            bar = (bar + 1) % FRANK_VIDEO_H;
            for (int x = 0; x < FRANK_VIDEO_W; x++) fb[bar][x] = 63;
        }
#endif
        frank_crumb(1, n);
        frank_crumb_tick();
        frank_watchdog_feed();
        frank_console_poll(NULL, NULL);
        feed_audio();
#ifdef DIAG_INPUT
        frank_input_poll();
#endif
    }
#endif
}
