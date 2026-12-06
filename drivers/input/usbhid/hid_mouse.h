/*
 * frank-sdk — a USB mouse's report layout from its HID report descriptor.
 *
 * The boot protocol's report (buttons, X, Y, wheel: a byte each) is what
 * every mouse should send once asked, but many do not: they keep their own
 * report, with a report ID first, 12- or 16-bit X and Y, more buttons. Read
 * as a boot report, such a mouse moved one way only and never clicked.
 * The descriptor says where each field is; the mouse is then put in the
 * report protocol and read by it (hid_app.c).
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t bit;     /* offset in the report, after the report ID */
    uint8_t size;     /* bits (1..32); 0: not in the report */
    bool is_signed;   /* logical minimum below zero */
} hid_mouse_field_t;

typedef struct {
    bool valid;               /* X and Y found */
    uint8_t report_id;        /* 0: the device uses no report IDs */
    hid_mouse_field_t x, y, wheel;
    uint16_t buttons_bit;     /* the first button's bit */
    uint8_t buttons;          /* how many (1-bit fields, button 1 first) */
    uint8_t bytes;            /* the report's length, the report ID not counted */
} hid_mouse_layout_t;

/* The layout of the descriptor's first report with X and Y of the
 * generic desktop page; false (layout->valid false) if it has none. */
bool hid_mouse_parse(hid_mouse_layout_t *layout, const uint8_t *desc, uint16_t len);

/* One report as it comes, in the protocol the mouse is in (REPORT_PROTOCOL
 * true: the report protocol). In the report protocol: by the layout. In the
 * boot protocol, by its length: the layout with its report ID (the mouse
 * ignores the boot protocol), the layout without it (cheap receivers' boot
 * report: their own, the ID left out), else the boot report (buttons, X, Y,
 * wheel: a byte each). False if it is not a mouse report (another report ID,
 * too short). */
bool hid_mouse_decode_report(const hid_mouse_layout_t *layout, bool report_protocol, const uint8_t *report,
                             uint16_t len, int *dx, int *dy, int *wheel, uint8_t *buttons);

/* One report decoded by the layout: false if it is not the mouse's report
 * (another report ID) or too short. Buttons: bit 0 left, 1 right, 2 middle. */
bool hid_mouse_decode(const hid_mouse_layout_t *layout, const uint8_t *report, uint16_t len, int *dx, int *dy,
                      int *wheel, uint8_t *buttons);
