/*
 * frank-sdk — launching a UF2 firmware from the card: written into the flash
 * under the firmware that launches it, which keeps the top of the flash
 * (frank_linker_script LAUNCHER_KB). frank-kickstart's scheme, after
 * pico-launcher's (xrip, DnCraptor):
 *
 *   0x10000000          the launched image's sector 0, its stack pointer and
 *                       reset vector the launcher's: every start begins in the
 *                       launcher (and with nothing launched, the launcher's own)
 *   0x10001000 ...      the rest of the launched image
 *   ZERO_BLOCK          4 KB: the image's own sector 0, marked FRANK_LAUNCH_MAGIC
 *   the top n KB        the launcher
 *
 * A start with FRANK_LAUNCH_SCRATCH set to FRANK_LAUNCH_GO (frank_launch_boot)
 * jumps into the image before anything is set up (its stack and reset from
 * ZERO_BLOCK); any other start runs the launcher, which may count down and
 * launch (the firmware's business). Without LAUNCHER_KB all of this compiles
 * to "not available".
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    FRANK_UF2_OK = 0,
    FRANK_UF2_UNREADABLE,   /* not a UF2 file */
    FRANK_UF2_RP2040,       /* built for the RP2040 */
    FRANK_UF2_RISCV,        /* an RP2350 RISC-V image: the redirect is ARM code */
    FRANK_UF2_TOO_BIG,      /* reaches the launcher's part of the flash */
    FRANK_UF2_NO_LAUNCHER,  /* this firmware was not built as a launcher */
} frank_uf2_status_t;

typedef struct {
    frank_uf2_status_t status;
    uint32_t bytes;         /* the image, in the flash */
    uint32_t end;           /* its last address + 1 */
    uint32_t limit;         /* where the launcher's part begins (ZERO_BLOCK) */
} frank_uf2_info_t;

/* The firmware was linked as a launcher (LAUNCHER_KB). */
bool frank_launch_available(void);
/* An image is installed and the flash's sector 0 is still its (a firmware
 * written over it with picotool clears ZERO_BLOCK, and its own sector 0 is no
 * longer the image's). */
bool frank_launch_installed(void);
/* What a UF2 file is, from its first blocks. */
frank_uf2_status_t frank_uf2_check(const char *path, frank_uf2_info_t *info);
const char *frank_uf2_status_text(frank_uf2_status_t s);
/* Writes the UF2 into the flash, a 4 KB sector at a time (an unchanged one is
 * not written again), with the video still running: core 1 must run from RAM
 * meanwhile. progress(done, total, written, ctx) after each sector, the
 * watchdog fed: blocks of the file read and in all, sectors written so far
 * (0 while the flash holds the same); false: the file could not be read, or
 * it has no part for the flash. */
bool frank_uf2_flash(const char *path, void (*progress)(uint32_t done, uint32_t total, uint32_t written, void *ctx),
                     void *ctx);
/* The installed image's sector 0 is this UF2's (ZERO_BLOCK against the
 * file's first 4 KB): with the same file's size and date, it is the image
 * in the flash, and can be started without writing (frank_launch_boot). */
bool frank_uf2_is_installed(const char *path);
/* Restarts into the installed image. */
void __attribute__((noreturn)) frank_launch_boot(void);

#ifdef __cplusplus
}
#endif
