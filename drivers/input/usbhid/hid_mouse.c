/*
 * frank-sdk — a USB mouse's report layout from its HID report descriptor
 * (hid_mouse.h).
 *
 * The descriptor is walked item by item, keeping the global state (usage
 * page, logical minimum, report size, count and ID, with push and pop) and
 * the local usages; each Input main item advances its report's bit offset,
 * and its variable fields take the usages in turn. The first report with
 * X and Y (generic desktop) is the mouse's; its buttons (button page) and
 * wheel are taken from the same report.
 *
 * SPDX-License-Identifier: MIT
 */
#include "hid_mouse.h"

#include <string.h>

#define MAX_USAGES 16
#define MAX_IDS 16
#define STACK 4

typedef struct {
    uint16_t page;
    int32_t logical_min;
    uint8_t size, id;
    uint16_t count;
} globals_t;

static int32_t sign_extend(uint32_t v, uint8_t bytes)
{
    if (bytes == 1)
        return (int8_t)v;
    if (bytes == 2)
        return (int16_t)v;
    return (int32_t)v;
}

bool hid_mouse_parse(hid_mouse_layout_t *m, const uint8_t *desc, uint16_t len)
{
    memset(m, 0, sizeof(*m));
    if (!desc)
        return false;
    globals_t g = {0}, stack[STACK];
    int sp = 0;
    uint32_t usages[MAX_USAGES]; /* page << 16 | usage, or a bare usage */
    int nusage = 0;
    uint32_t umin = 0, umax = 0;
    bool have_range = false;
    uint8_t ids[MAX_IDS];
    uint16_t offs[MAX_IDS];
    int nids = 0;
    bool uses_ids = false;
    int mouse_id = -1; /* the report the X and Y are in */

    for (uint16_t i = 0; i < len;) {
        uint8_t b = desc[i++];
        if (b == 0xFE) { /* a long item: skipped */
            if (i + 1 >= len)
                break;
            i += 2 + desc[i];
            continue;
        }
        uint8_t bytes = (b & 3) == 3 ? 4 : (b & 3);
        if (i + bytes > len)
            break;
        uint32_t v = 0;
        for (uint8_t k = 0; k < bytes; k++)
            v |= (uint32_t)desc[i + k] << (8 * k);
        i += bytes;
        uint8_t type = (b >> 2) & 3, tag = b >> 4;

        if (type == 1) { /* global */
            switch (tag) {
            case 0: g.page = (uint16_t)v; break;
            case 1: g.logical_min = sign_extend(v, bytes); break;
            case 7: g.size = (uint8_t)v; break;
            case 8: g.id = (uint8_t)v; uses_ids = true; break;
            case 9: g.count = (uint16_t)v; break;
            case 10: if (sp < STACK) stack[sp++] = g; break;
            case 11: if (sp > 0) g = stack[--sp]; break;
            default: break;
            }
        } else if (type == 2) { /* local */
            switch (tag) {
            case 0:
                if (nusage < MAX_USAGES)
                    usages[nusage++] = bytes == 4 ? v : ((uint32_t)g.page << 16 | v);
                break;
            case 1: umin = bytes == 4 ? v : ((uint32_t)g.page << 16 | v); have_range = true; break;
            case 2: umax = bytes == 4 ? v : ((uint32_t)g.page << 16 | v); have_range = true; break;
            default: break;
            }
        } else if (type == 0) { /* main */
            if (tag == 8) { /* Input */
                /* this report's bit offset so far */
                int slot = -1;
                for (int k = 0; k < nids; k++)
                    if (ids[k] == g.id)
                        slot = k;
                if (slot < 0 && nids < MAX_IDS) {
                    slot = nids++;
                    ids[slot] = g.id;
                    offs[slot] = 0;
                }
                if (slot < 0)
                    break;
                uint16_t bit = offs[slot];
                bool constant = v & 1, variable = v & 2;
                if (!constant && variable) {
                    for (uint16_t f = 0; f < g.count; f++) {
                        uint32_t u;
                        if (f < nusage)
                            u = usages[f];
                        else if (have_range && umin + f <= umax)
                            u = umin + f;
                        else if (nusage)
                            u = usages[nusage - 1];
                        else
                            u = 0;
                        uint16_t page = (uint16_t)(u >> 16), usage = (uint16_t)u;
                        uint16_t at = (uint16_t)(bit + f * g.size);
                        hid_mouse_field_t fld = {at, g.size, g.logical_min < 0};
                        bool mine = mouse_id < 0 || mouse_id == g.id;
                        if (page == 0x01 && usage == 0x30 && mine && !m->x.size) {
                            m->x = fld;
                            mouse_id = g.id;
                        } else if (page == 0x01 && usage == 0x31 && mine && !m->y.size) {
                            m->y = fld;
                            mouse_id = g.id;
                        } else if (page == 0x01 && usage == 0x38 && mine && !m->wheel.size) {
                            m->wheel = fld;
                        } else if (page == 0x09 && usage == 1 && g.size == 1 && mine && !m->buttons) {
                            m->buttons_bit = at;
                            m->buttons = (uint8_t)(g.count - f > 8 ? 8 : g.count - f);
                        }
                    }
                }
                offs[slot] = (uint16_t)(bit + g.size * g.count);
            }
            /* any main item ends the local usages */
            nusage = 0;
            have_range = false;
            umin = umax = 0;
        }
    }
    if (m->x.size && m->y.size) {
        m->valid = true;
        m->report_id = uses_ids ? (uint8_t)mouse_id : 0;
        for (int k = 0; k < nids; k++)
            if (ids[k] == (uint8_t)mouse_id)
                m->bytes = (uint8_t)((offs[k] + 7) / 8);
    }
    return m->valid;
}

static int32_t field(const uint8_t *d, uint16_t len, const hid_mouse_field_t *f)
{
    if (!f->size || (f->bit + f->size + 7) / 8 > len)
        return 0;
    uint32_t v = 0;
    for (uint8_t k = 0; k < f->size; k++) {
        uint16_t bit = (uint16_t)(f->bit + k);
        v |= (uint32_t)((d[bit >> 3] >> (bit & 7)) & 1) << k;
    }
    if (f->is_signed && f->size < 32 && (v >> (f->size - 1)) & 1)
        v |= ~0u << f->size; /* negative */
    return (int32_t)v;
}

bool hid_mouse_decode(const hid_mouse_layout_t *m, const uint8_t *r, uint16_t len, int *dx, int *dy, int *wheel,
                      uint8_t *buttons)
{
    if (!m->valid || !r)
        return false;
    if (m->report_id) {
        if (len < 1 || r[0] != m->report_id)
            return false;
        r++;
        len--;
    }
    if ((m->y.bit + m->y.size + 7) / 8 > len || (m->x.bit + m->x.size + 7) / 8 > len)
        return false;
    *dx = field(r, len, &m->x);
    *dy = field(r, len, &m->y);
    *wheel = field(r, len, &m->wheel);
    uint8_t bt = 0;
    for (uint8_t k = 0; k < m->buttons && k < 8; k++) {
        uint16_t bit = (uint16_t)(m->buttons_bit + k);
        if ((bit >> 3) < len && ((r[bit >> 3] >> (bit & 7)) & 1))
            bt |= (uint8_t)(1u << k);
    }
    *buttons = bt;
    return true;
}

bool hid_mouse_decode_report(const hid_mouse_layout_t *m, bool report_protocol, const uint8_t *r, uint16_t len,
                             int *dx, int *dy, int *wheel, uint8_t *buttons)
{
    if (!r || !len)
        return false;
    if (m->valid) {
        if (report_protocol)
            return hid_mouse_decode(m, r, len, dx, dy, wheel, buttons);
        /* the boot protocol asked for: what came, by its length */
        if (m->report_id && len == m->bytes + 1 && r[0] == m->report_id)
            return hid_mouse_decode(m, r, len, dx, dy, wheel, buttons);
        if (m->bytes > 4 && len == m->bytes) {
            hid_mouse_layout_t no_id = *m;
            no_id.report_id = 0;
            return hid_mouse_decode(&no_id, r, len, dx, dy, wheel, buttons);
        }
    }
    if (len < 3)
        return false;
    *buttons = r[0] & 0x1F;
    *dx = (int8_t)r[1];
    *dy = (int8_t)r[2];
    *wheel = len >= 4 ? (int8_t)r[3] : 0;
    return true;
}
