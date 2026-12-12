/*
 * frank-sdk example: standalone PWM/I2S audio UAT.
 * No video, storage or input drivers. The audio DMA IRQ runs on core 0.
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frank/platform.h"
#include "frank/audio.h"
#include "pico/stdlib.h"

#define RATE 44100u
#define BLOCK 64u
static unsigned tone_hz = 440;
static uint32_t phase, step;
static unsigned channels = 3;  /* bit 0: left; bit 1: right */

static void set_tone(unsigned hz) {
    tone_hz = hz;
    step = (uint32_t)(((uint64_t)hz << 32) / RATE);
}

static void cmd_tone(const char *args) {
    char *end;
    unsigned long hz = strtoul(args, &end, 10);
    if (end == args || *end || hz > 10000) {
        printf("tone: expected 0..10000 Hz\n");
        return;
    }
    set_tone((unsigned)hz);
    printf("tone %u Hz\n", tone_hz);
}

static void cmd_channel(const char *args) {
    if (!strcmp(args, "left")) channels = 1;
    else if (!strcmp(args, "right")) channels = 2;
    else if (!strcmp(args, "both")) channels = 3;
    else {
        printf("channel: expected left, right or both\n");
        return;
    }
    printf("channel %s\n", args);
}

static void cmd_stat(const char *args) {
    (void)args;
    printf("audio: %s, %lu frames taken, %u free, at %lu us\n",
           frank_audio_name(), (unsigned long)frank_audio_consumed(),
           frank_audio_free(), (unsigned long)time_us_32());
}

/* Keep the ring full without blocking the console or watchdog. */
static void feed_audio(void) {
    if (frank_audio_free() < BLOCK) return;
    uint32_t buf[BLOCK];
    for (unsigned i = 0; i < BLOCK; ++i) {
        int32_t tri = (int32_t)(phase >> 16);
        int16_t s = tone_hz ? (int16_t)(((tri < 32768 ? tri : 65535 - tri) - 16384) / 2) : 0;
        uint16_t l = channels & 1 ? (uint16_t)s : 0;
        uint16_t r = channels & 2 ? (uint16_t)s : 0;
        buf[i] = (uint32_t)l | (uint32_t)r << 16;
        phase += step;
    }
    frank_audio_write(buf, BLOCK);
}

int main(void) {
    frank_init("audio", FRANK_SDK_VERSION);
    frank_console_add("tone", cmd_tone, "HZ: 0..10000 (0: silence)");
    frank_console_add("channel", cmd_channel, "left|right|both");
    frank_console_add("stat", cmd_stat, "audio frames taken and free ring space");
    set_tone(tone_hz);
    int out = frank_audio_init(FRANK_TEST_AUDIO_OUT, RATE);
    if (out < 0) printf("audio test: output unavailable\n");
    frank_watchdog_start(2000);
    frank_boot_ok();
    for (;;) {
        frank_crumb_tick();
        frank_watchdog_feed();
        frank_console_poll(NULL, NULL);
        if (out >= 0) feed_audio();
        tight_loop_contents();
    }
}
