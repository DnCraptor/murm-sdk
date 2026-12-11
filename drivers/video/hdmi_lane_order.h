/* frank-sdk: TMDS pair order for the six-data-pin PIO serializers.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <stdint.h>

/* The side-set clock must be outside the six contiguous data pins.
 * Boards without an explicit pair list retain the legacy serializer.
 * A clock in the middle (Olimex RP2350pc, OL) needs the eight-pin path. */
#if FRANK_VIDEO_HDMI_HAS_PAIRS
#if FRANK_VIDEO_HDMI_CLK == FRANK_VIDEO_HDMI_BASE && \
    FRANK_VIDEO_HDMI_DATA == FRANK_VIDEO_HDMI_BASE + 2 && FRANK_VIDEO_HDMI_PAIR0_LANE == 3
#define FRANK_TMDS_SIDESET 1
#define FRANK_TMDS_FIRST_DATA_PAIR 1
#define FRANK_TMDS_CLOCK_PFIRST FRANK_VIDEO_HDMI_PAIR0_PFIRST
#elif FRANK_VIDEO_HDMI_CLK == FRANK_VIDEO_HDMI_BASE + 6 && \
      FRANK_VIDEO_HDMI_DATA == FRANK_VIDEO_HDMI_BASE && FRANK_VIDEO_HDMI_PAIR3_LANE == 3
#define FRANK_TMDS_SIDESET 1
#define FRANK_TMDS_FIRST_DATA_PAIR 0
#define FRANK_TMDS_CLOCK_PFIRST FRANK_VIDEO_HDMI_PAIR3_PFIRST
#else
#define FRANK_TMDS_SIDESET 0
#endif
#else
#define FRANK_TMDS_SIDESET 1
#define FRANK_TMDS_CLOCK_PFIRST 0
#endif

/* The legacy PIO program clocks the N-first pair with side 2 then side 1.
 * Swap only for an explicit P-first clock pair. */
#if FRANK_TMDS_SIDESET
#if FRANK_TMDS_CLOCK_PFIRST
#define FRANK_TMDS_CLK_HIGH 0x6806u
#define FRANK_TMDS_CLK_LOW  0x7006u
#else
#define FRANK_TMDS_CLK_HIGH 0x7006u
#define FRANK_TMDS_CLK_LOW  0x6806u
#endif
#endif

#if FRANK_VIDEO_HDMI_HAS_PAIRS && FRANK_TMDS_SIDESET
/* Encode one logical lane in its physical two-pin slot. Called only when
 * constructing the colour, control, guard-band and TERC4 lookup tables. */
static inline uint64_t frank_tmds_ser_lane(uint16_t sym, unsigned lane) {
    static const uint8_t lanes[4] = {FRANK_VIDEO_HDMI_PAIR0_LANE, FRANK_VIDEO_HDMI_PAIR1_LANE,
                                    FRANK_VIDEO_HDMI_PAIR2_LANE, FRANK_VIDEO_HDMI_PAIR3_LANE};
    static const uint8_t pfirst[4] = {FRANK_VIDEO_HDMI_PAIR0_PFIRST, FRANK_VIDEO_HDMI_PAIR1_PFIRST,
                                     FRANK_VIDEO_HDMI_PAIR2_PFIRST, FRANK_VIDEO_HDMI_PAIR3_PFIRST};
    unsigned pair = FRANK_TMDS_FIRST_DATA_PAIR;
    for (unsigned slot = 0; slot < 3; ++slot, ++pair) {
        if (lanes[pair] != lane) continue;
        uint64_t out = 0;
        for (int i = 0; i < 10; ++i) {
            out <<= 6;
            if (i == 5) out <<= 2;
            uint32_t bit = (sym >> (9 - i)) & 1u;
            uint32_t b = bit | ((bit ^ 1u) << 1);
            if (!pfirst[pair]) b ^= 3u;
            out |= (uint64_t)b << (2 * slot);
        }
        return out;
    }
    return 0; /* the generator guarantees that all three data lanes exist */
}
#endif
