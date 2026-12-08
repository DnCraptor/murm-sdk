/*
 * frank-sdk — launching a UF2 firmware (see frank/launch.h).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: MIT
 *
 * From frank-kickstart's fw_boot_redirect.c and flash_uf2.c (themselves after
 * pico-launcher's m1p2-uf2 branch). Every flash operation runs from RAM with
 * core 0's interrupts off and puts the QMI timings back afterwards (the boot
 * ROM's routines leave slow ones); the XIP cache is cleaned first, as the ROM
 * drops it and PSRAM writes still in it would be lost.
 */
#include "frank/launch.h"

#include <string.h>

#include "ff.h"
#include "frank/platform.h"

#if FRANK_LAUNCHER_KB

#include "hardware/flash.h"
#include "hardware/regs/intctrl.h"
#include "hardware/structs/qmi.h"
#include "hardware/structs/scb.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "hardware/xip_cache.h"
#include "pico/runtime_init.h"

#ifdef PICO_FLASH_SIZE_BYTES
#define FLASH_TOTAL       ((uint32_t)(PICO_FLASH_SIZE_BYTES))   /* the board's (4 MB on M1) */
#else
#define FLASH_TOTAL       (16u << 20)
#endif
#define LAUNCHER_OFFSET   (FLASH_TOTAL - (uint32_t)FRANK_LAUNCHER_KB * 1024u)
#define ZERO_BLOCK_OFFSET (LAUNCHER_OFFSET - 4096u)
#define ZERO_BLOCK        ((const uint32_t *)(XIP_BASE + ZERO_BLOCK_OFFSET))
#define SECTOR0           ((const uint32_t *)XIP_BASE)
#define LAUNCH_MAGIC      0x3836d91au   /* ZERO_BLOCK's last word: an image is there (frank-kickstart's) */
#define SCRATCH           2             /* frank-sdk keeps 0, 5 and 6; the boot ROM 4..7 */
#define GO                0x4C41554Eu   /* "LAUN": the next start is the image's */

/* ZERO_BLOCK as this firmware's image has it: empty, so writing the launcher
 * (picotool, BOOTSEL) forgets whatever was launched */
const uint8_t frank_zero_block[4096] __attribute__((aligned(4096), section(".frank_zero_block"), used)) = {0};

/* ZERO_BLOCK holds an image, and the flash's sector 0 is still its (all but
 * the stack pointer, the reset vector and the last word) */
static bool installed(void) {
    if (ZERO_BLOCK[1023] != LAUNCH_MAGIC) return false;
    for (int i = 2; i < 1023; i++)
        if (SECTOR0[i] != ZERO_BLOCK[i]) return false;
    return true;
}

/* The first thing at a start, before the clocks, the voltage, the PSRAM: the
 * image's stack and reset from ZERO_BLOCK, as the boot ROM would give them */
static void frank_launch_redirect(void) {
    if (watchdog_hw->scratch[SCRATCH] != GO) return;
    watchdog_hw->scratch[SCRATCH] = 0;
    if (!installed()) return;
    __asm volatile("ldr r0, =%[zb]\n"
                   "ldmia r0, {r0, r1}\n"
                   "msr msp, r0\n"
                   "bx r1\n" ::[zb] "X"(XIP_BASE + ZERO_BLOCK_OFFSET));
    __builtin_unreachable();
}
PICO_RUNTIME_INIT_FUNC_HW(frank_launch_redirect, "00000");

/* The RAM vector table was copied from 0x10000000: with an image installed,
 * the image's. Its handlers go back to the launcher's (with nothing launched
 * they are the launcher's already, and stay as they are). */
extern void isr_nmi(void), isr_hardfault(void), isr_memmanage(void), isr_busfault(void), isr_usagefault(void),
    isr_securefault(void), isr_svcall(void), isr_debugmonitor(void), isr_pendsv(void), isr_systick(void),
    isr_invalid(void), __unhandled_user_irq(void);

static void frank_launch_own_vectors(void) {
    void (*const sys[16])(void) = {
        0, 0, isr_nmi, isr_hardfault, isr_memmanage, isr_busfault, isr_usagefault, isr_securefault,
        isr_invalid, isr_invalid, isr_invalid, isr_svcall, isr_debugmonitor, isr_invalid, isr_pendsv, isr_systick,
    };
    uint32_t *vt = (uint32_t *)scb_hw->vtor;
    if ((uint32_t)vt == XIP_BASE) return;           /* no RAM table: nothing copied */
    for (int i = 2; i < 16 + NUM_IRQS; i++)
        if (vt[i] == SECTOR0[i]) vt[i] = (uint32_t)(i < 16 ? sys[i] : __unhandled_user_irq);
}
PICO_RUNTIME_INIT_FUNC_HW(frank_launch_own_vectors, "10081");   /* after the SDK's copy (10080) */

bool frank_launch_available(void) { return true; }
bool frank_launch_installed(void) { return installed(); }

/* ---- the UF2 ---- */

typedef struct {
    uint32_t magic0, magic1, flags, addr, size, block, blocks, family;
    uint8_t data[476];
    uint32_t magic_end;
} uf2_block_t;

#define UF2_MAGIC0         0x0A324655u
#define UF2_MAGIC1         0x9E5D5157u
#define UF2_NOT_MAIN_FLASH 0x00000001u
#define UF2_HAS_FAMILY     0x00002000u
#define FAMILY_RP2040      0xE48BFF56u
#define FAMILY_ABSOLUTE    0xE48BFF57u   /* the RP2350-E10 workaround block */
#define FAMILY_RP2350_RISCV 0xE48BFF5Au

static uf2_block_t blk;

frank_uf2_status_t frank_uf2_check(const char *path, frank_uf2_info_t *info) {
    frank_uf2_info_t i = {FRANK_UF2_UNREADABLE, 0, 0, XIP_BASE + ZERO_BLOCK_OFFSET};
    FIL f;
    if (f_open(&f, path, FA_READ) == FR_OK) {
        UINT br;
        /* the first two blocks: the first may be the E10 one */
        for (int k = 0; k < 2; k++) {
            if (f_read(&f, &blk, sizeof blk, &br) != FR_OK || br != sizeof blk) break;
            if (blk.magic0 != UF2_MAGIC0 || blk.magic1 != UF2_MAGIC1) break;
            const uint32_t family = (blk.flags & UF2_HAS_FAMILY) ? blk.family : 0;
            if (family == FAMILY_ABSOLUTE) continue;
            i.bytes = blk.blocks * 256u;
            i.end = blk.addr + i.bytes;
            i.status = family == FAMILY_RP2040         ? FRANK_UF2_RP2040
                       : family == FAMILY_RP2350_RISCV ? FRANK_UF2_RISCV
                       : i.end > i.limit               ? FRANK_UF2_TOO_BIG
                                                       : FRANK_UF2_OK;
            break;
        }
        f_close(&f);
    }
    if (info) *info = i;
    return i.status;
}

static uint8_t sector[4096] __attribute__((aligned(4)));

static void __no_inline_not_in_flash_func(flash_op)(uint32_t offs, const uint8_t *data, uint32_t size) {
    const uint32_t t0 = qmi_hw->m[0].timing, c0 = qmi_hw->m[0].rcmd, f0 = qmi_hw->m[0].rfmt;
    const uint32_t t1 = qmi_hw->m[1].timing, c1 = qmi_hw->m[1].rcmd, f1 = qmi_hw->m[1].rfmt;
    const uint32_t s = save_and_disable_interrupts();
    if (data) flash_range_program(offs, data, size);
    else flash_range_erase(offs, size);
    qmi_hw->m[0].timing = t0, qmi_hw->m[0].rcmd = c0, qmi_hw->m[0].rfmt = f0;
    qmi_hw->m[1].timing = t1, qmi_hw->m[1].rcmd = c1, qmi_hw->m[1].rfmt = f1;
    __dsb();
    __isb();
    restore_interrupts(s);
}

static uint32_t written;     /* sectors written by this frank_uf2_flash */

static void write_sector(uint32_t offs, const uint8_t *data) {
    if (!memcmp(data, (const void *)(XIP_BASE + offs), sizeof sector)) return;
    xip_cache_clean_all();
    flash_op(offs, NULL, sizeof sector);
    flash_op(offs, data, sizeof sector);
    written++;
}

static void flush_sector(uint32_t base) {
    if (base == 0) {
        /* sector 0: the image's own into ZERO_BLOCK, then the flash's copy
         * starting the launcher (its stack: with the image's, a launcher with
         * a bigger stack ran into the next region) */
        uint32_t *v = (uint32_t *)sector;
        const uint32_t last = v[1023];
        v[1023] = LAUNCH_MAGIC;
        write_sector(ZERO_BLOCK_OFFSET, sector);
        extern uint32_t __StackTop;
        v[0] = (uint32_t)&__StackTop;
        v[1] = SECTOR0[1];                          /* the launcher's reset, as the flash has it now */
        v[1023] = last;
    }
    write_sector(base, sector);
}

bool frank_uf2_flash(const char *path, void (*progress)(uint32_t, uint32_t, uint32_t, void *), void *ctx) {
    FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) return false;
    written = 0;
    const uint32_t total = (uint32_t)(f_size(&f) / sizeof blk);
    uint32_t done = 0;
    int32_t base = -1;
    UINT br;
    while (f_read(&f, &blk, sizeof blk, &br) == FR_OK && br == sizeof blk) {
        done++;
        if (blk.magic0 != UF2_MAGIC0 || blk.magic1 != UF2_MAGIC1 || (blk.flags & UF2_NOT_MAIN_FLASH)) continue;
        const uint32_t off = blk.addr - XIP_BASE;
        /* nothing in the launcher's part (the E10 block lands at the very top) */
        if (blk.addr < XIP_BASE || off + blk.size > ZERO_BLOCK_OFFSET) continue;
        if (blk.size > 256 || (off & 255)) continue;
        const uint32_t sbase = off & ~(uint32_t)(sizeof sector - 1);
        if ((int32_t)sbase != base) {
            if (base >= 0) {
                flush_sector((uint32_t)base);
                frank_watchdog_feed();
                if (progress) progress(done, total, written, ctx);
            }
            base = (int32_t)sbase;
            memset(sector, 0xFF, sizeof sector);
        }
        memcpy(sector + (off - sbase), blk.data, blk.size);
    }
    if (base >= 0) flush_sector((uint32_t)base);
    f_close(&f);
    if (progress) progress(total, total, written, ctx);
    return base >= 0;
}

bool frank_uf2_is_installed(const char *path) {
    if (!installed()) return false;
    FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) return false;
    memset(sector, 0xFF, sizeof sector);
    UINT br;
    bool any = false;
    /* the blocks of sector 0 come first in a UF2 (after the E10 block, if any) */
    for (int k = 0; k < 64 && f_read(&f, &blk, sizeof blk, &br) == FR_OK && br == sizeof blk; k++) {
        if (blk.magic0 != UF2_MAGIC0 || blk.magic1 != UF2_MAGIC1 || (blk.flags & UF2_NOT_MAIN_FLASH)) continue;
        if (blk.addr >= XIP_BASE + sizeof sector) {
            if (any) break;
            continue;
        }
        if (blk.addr < XIP_BASE || blk.size > 256 || blk.addr + blk.size > XIP_BASE + sizeof sector) continue;
        memcpy(sector + (blk.addr - XIP_BASE), blk.data, blk.size);
        any = true;
    }
    f_close(&f);
    /* all of it but the last word, which ZERO_BLOCK keeps its mark in */
    return any && !memcmp(sector, ZERO_BLOCK, sizeof sector - 4);
}

void frank_launch_boot(void) {
    watchdog_hw->scratch[SCRATCH] = GO;
    frank_reboot_clean(false);
}

#else /* not a launcher */

bool frank_launch_available(void) { return false; }
bool frank_launch_installed(void) { return false; }
frank_uf2_status_t frank_uf2_check(const char *path, frank_uf2_info_t *info) {
    (void)path;
    if (info) memset(info, 0, sizeof *info), info->status = FRANK_UF2_NO_LAUNCHER;
    return FRANK_UF2_NO_LAUNCHER;
}
bool frank_uf2_flash(const char *path, void (*progress)(uint32_t, uint32_t, uint32_t, void *), void *ctx) {
    (void)path, (void)progress, (void)ctx;
    return false;
}
bool frank_uf2_is_installed(const char *path) {
    (void)path;
    return false;
}
void frank_launch_boot(void) { frank_reboot_clean(false); }

#endif

const char *frank_uf2_status_text(frank_uf2_status_t s) {
    switch (s) {
        case FRANK_UF2_OK: return "OK";
        case FRANK_UF2_UNREADABLE: return "not a UF2 file";
        case FRANK_UF2_RP2040: return "built for the RP2040";
        case FRANK_UF2_RISCV: return "a RISC-V image (only ARM images can be launched)";
        case FRANK_UF2_TOO_BIG: return "too big: it reaches the launcher's part of the flash";
        case FRANK_UF2_NO_LAUNCHER: return "this firmware cannot launch others";
    }
    return "?";
}
