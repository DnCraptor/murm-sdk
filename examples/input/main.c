/* frank-sdk: standalone input UAT; no video, audio or SD.
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>
#include "frank/platform.h"
#include "frank/input.h"
#include "pico/stdlib.h"

static uint32_t key_events, mouse_events, pad_events;
static uint32_t pads[3];
static int8_t axes[4];
static uint8_t mouse_buttons;
static int64_t mouse_x, mouse_y, mouse_wheel;
static bool events = true;

static void cmd_stat(const char *args) {
    (void)args;
    frank_input_report();
    printf("inputstat: keys %lu, mouse %lu, pad %lu; mouse x %lld y %lld wheel %lld buttons %02x\n",
           (unsigned long)key_events, (unsigned long)mouse_events,
           (unsigned long)pad_events, (long long)mouse_x, (long long)mouse_y,
           (long long)mouse_wheel, (unsigned)mouse_buttons);
    printf("NES1 %05lx NES2 %05lx USB %05lx; axes %d %d %d %d\n",
           (unsigned long)pads[0], (unsigned long)pads[1], (unsigned long)pads[2],
           axes[0], axes[1], axes[2], axes[3]);
}

static void cmd_events(const char *args) {
    if (!strcmp(args, "on")) events = true;
    else if (!strcmp(args, "off")) events = false;
    else { printf("events: expected on or off\n"); return; }
    printf("events %s\n", events ? "on" : "off");
}

static void poll_events(void) {
    frank_input_poll();
    frank_key_t key;
    while (frank_input_key(&key)) {
        ++key_events;
        if (events) printf("key %02x %s mods %02x\n", (unsigned)key.key,
                           key.down ? "down" : "up", (unsigned)key.modifiers);
    }
    int dx, dy, wheel;
    uint8_t buttons;
    static int64_t pending_x, pending_y, pending_w;
    static uint32_t last_motion;
    if (frank_input_mouse(&dx, &dy, &wheel, &buttons)) {
        ++mouse_events;
        mouse_x += dx; mouse_y += dy; mouse_wheel += wheel;
        pending_x += dx; pending_y += dy; pending_w += wheel;
    }
    const uint32_t now = time_us_32();
    if (buttons != mouse_buttons || now - last_motion >= 50000u) {
        if (events && (buttons != mouse_buttons || pending_x || pending_y || pending_w))
            printf("mouse dx %lld dy %lld wheel %lld buttons %02x\n",
                   (long long)pending_x, (long long)pending_y, (long long)pending_w, (unsigned)buttons);
        pending_x = pending_y = pending_w = 0;
        last_motion = now;
    }
    mouse_buttons = buttons;
    const uint32_t next[] = {frank_input_pad_nes(0), frank_input_pad_nes(1), frank_input_pad_usb()};
    const char *names[] = {"NES1", "NES2", "USB"};
    for (unsigned i = 0; i < 3; ++i) {
        const uint32_t previous = pads[i];
        const uint32_t current = next[i];
        if (current == previous) continue;
        pads[i] = current;
        ++pad_events;
        if (events) printf("pad %s %05lx -> %05lx down %05lx up %05lx\n", names[i],
                           (unsigned long)previous, (unsigned long)current,
                           (unsigned long)(current & ~previous),
                           (unsigned long)(previous & ~current));
    }
    frank_input_pad_axes(0, axes);
}

int main(void) {
    frank_init("input", FRANK_SDK_VERSION);
    frank_console_add("stat", cmd_stat, "input event counters and states");
    frank_console_add("events", cmd_events, "on|off: live event logging");
    frank_input_init();
    frank_watchdog_start(2000);
    frank_boot_ok();
    for (;;) {
        frank_crumb_tick();
        frank_watchdog_feed();
        frank_console_poll(NULL, NULL);
        poll_events();
        tight_loop_contents();
    }
}
