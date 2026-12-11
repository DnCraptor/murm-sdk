/*
 * frank-sdk — plain DVI over PIO: murm386's HDMI driver (see hdmi_murm.c).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * Copyright (c) 2026 DnCraptor
 * SPDX-License-Identifier: MIT
 */

#ifndef HDMI_MURM_H
#define HDMI_MURM_H

#include <stdbool.h>
#include <stdint.h>

/* source row 0..239 for the next pair of output lines, NULL: black. Runs in
 * the DMA IRQ: it and what it returns must be in SRAM. */
typedef const uint8_t *(*hdmi_murm_row_cb_t)(uint32_t row);

/* after the final clk_sys (a multiple of 252 MHz); claims DMA channels 0..3,
 * two state machines of the board's video PIO, SCRATCH_X (or 8 KB of SRAM on
 * a board with its own pair order) */
void hdmi_murm_init(void);
void hdmi_murm_set_row_callback(hdmi_murm_row_cb_t cb);
/* at the vertical blank, after a palette set before it is in */
void hdmi_murm_set_vsync_callback(void (*cb)(void));
/* 256 RGB triplets, stride bytes apart; shown from the next vertical blank.
 * Waits for one still pending. */
void hdmi_murm_set_palette(const uint8_t *rgb, int stride);
/* starts the output, its DMA IRQ (DMA_IRQ_0) bound to the calling core */
void hdmi_murm_start(void);

extern volatile uint32_t hdmi_murm_frame_count;
#if PICO_RP2040
extern volatile uint32_t hdmi_murm_fifo_stalls, hdmi_murm_irq_max_us;
#endif

#endif /* HDMI_MURM_H */
