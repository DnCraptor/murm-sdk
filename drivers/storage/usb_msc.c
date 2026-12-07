/*
 * frank-sdk — a USB stick on the host port as FatFs volume 1 ("1:").
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: MIT
 *
 * frank-linux's usbmsc.c, brought to FatFs: the board's TinyUSB host (frank_input)
 * enumerates a mass-storage device beside the keyboard whether or not anything
 * asks; with FRANK_USB_MSC the MSC class is on (CFG_TUH_MSC 1) and the device
 * is served to FatFs as physical drive 1, the card staying drive 0. Without
 * FRANK_USB_MSC (no USB host, or a firmware that did not ask) everything here
 * says "no device".
 *
 * Two things about it are not obvious:
 *
 * **Reads and writes block, pumping the host stack while they wait.** TinyUSB's
 * host API is asynchronous (tuh_msc_read10 queues a transfer and calls back
 * from inside tuh_task); FatFs's disk_read is synchronous. Waiting here is safe
 * because FatFs is only ever called from core 0's main loop, where tuh_task
 * runs anyway (frank_input_poll), and never from an interrupt or from core 1.
 * The pump is frank_usb_poll, the platform's bounded one.
 *
 * **The stick can go away at any moment**, so every wait has a deadline, and
 * the mount and the unmount happen from frank_usb_disk_poll() in the main loop,
 * never inside TinyUSB's callbacks: tuh_msc_mount_cb runs inside tuh_task,
 * which may be running between two FatFs calls of another volume, and FatFs
 * (FF_USE_LFN 1, one static name buffer) is not re-entrant.
 */
#include "frank/storage.h"

#include <stdio.h>
#include <string.h>

#include "diskio.h"
#include "frank/platform.h"
#include "usb_disk.h"

#if FRANK_USB_MSC

#include "pico/time.h"
#include "tusb.h"

/* Long enough for a slow stick to finish a chunk, short enough that pulling
 * one out does not look like a hang: cheap sticks stop for tens of
 * milliseconds to erase, and the watchdog is fed while we wait. */
#define READ_TIMEOUT_US  3000000u
#define WRITE_TIMEOUT_US 5000000u
/* sectors per SCSI command: FatFs asks for whole clusters (64 sectors and
 * more); 16 KB chunks keep each bulk transfer short between HID polls */
#define CHUNK 32
/* one LUN: a stick has one, a card reader's extra slots are usually empty */
#define LUN 0

static volatile uint8_t dev_addr;      /* 0: nothing enumerated */
static volatile uint32_t sectors;
static volatile bool busy, ok;
static bool mounted;                   /* FatFs volume 1 is this device */
static bool ejected;                   /* unmounted on request: left alone until replugged */
static bool nofs;                      /* the mount failed: not tried again until replugged */
static FATFS fs;

/* enumerated: TinyUSB has read the capacity already. A device whose sectors
 * are not 512 bytes is refused (FatFs here is built for 512, FF_MAX_SS). */
void tuh_msc_mount_cb(uint8_t addr) {
    const uint32_t size = tuh_msc_get_block_size(addr, LUN), count = tuh_msc_get_block_count(addr, LUN);
    if (size != 512 || !count) {
        printf("usb disk: device %u ignored: %lu sectors of %lu bytes\n", addr, (unsigned long)count, (unsigned long)size);
        return;
    }
    if (dev_addr) {
        printf("usb disk: device %u ignored: device %u is the disk\n", addr, dev_addr);
        return;
    }
    sectors = count;
    dev_addr = addr;
    printf("usb disk: device %u, %lu sectors (%lu MB)\n", addr, (unsigned long)count, (unsigned long)(count / 2048));
}

void tuh_msc_umount_cb(uint8_t addr) {
    if (addr != dev_addr) return;
    dev_addr = 0;
    sectors = 0;
    busy = false;
    ejected = nofs = false;            /* the next plug starts afresh */
    printf("usb disk: device %u removed\n", addr);
}

static bool done_cb(uint8_t addr, tuh_msc_complete_data_t const *cb) {
    (void)addr;
    ok = cb->csw->status == 0;
    busy = false;
    return true;
}

/* wait for the transfer queued by the caller, pumping the host stack (tuh_task
 * is what runs done_cb, so not calling it would wait for what cannot happen) */
static DRESULT wait(uint32_t timeout_us) {
    const absolute_time_t deadline = make_timeout_time_us(timeout_us);
    while (busy) {
        frank_usb_poll(tuh_task);
        frank_watchdog_feed();
        if (!dev_addr) return RES_NOTRDY;                   /* pulled out under us */
        if (frank_usb_dead() || absolute_time_diff_us(get_absolute_time(), deadline) < 0) {
            busy = false;
            return RES_ERROR;
        }
    }
    return ok ? RES_OK : RES_ERROR;
}

DSTATUS usb_disk_initialize(void) { return dev_addr ? 0 : STA_NOINIT | STA_NODISK; }
DSTATUS usb_disk_status(void) { return dev_addr ? 0 : STA_NOINIT | STA_NODISK; }

DRESULT usb_disk_read(BYTE *buff, LBA_t sector, UINT count) {
    if (!count) return RES_PARERR;
    while (count) {
        if (!dev_addr) return RES_NOTRDY;
        if (sector + count > sectors) return RES_PARERR;
        const UINT n = count > CHUNK ? CHUNK : count;
        busy = true, ok = false;
        if (!tuh_msc_read10(dev_addr, LUN, buff, (uint32_t)sector, (uint16_t)n, done_cb, 0)) {
            busy = false;
            return RES_ERROR;
        }
        const DRESULT r = wait(READ_TIMEOUT_US);
        if (r != RES_OK) return r;
        buff += n * 512, sector += n, count -= n;
    }
    return RES_OK;
}

DRESULT usb_disk_write(const BYTE *buff, LBA_t sector, UINT count) {
    if (!count) return RES_PARERR;
    while (count) {
        if (!dev_addr) return RES_NOTRDY;
        if (sector + count > sectors) return RES_PARERR;
        const UINT n = count > CHUNK ? CHUNK : count;
        busy = true, ok = false;
        if (!tuh_msc_write10(dev_addr, LUN, buff, (uint32_t)sector, (uint16_t)n, done_cb, 0)) {
            busy = false;
            return RES_ERROR;
        }
        const DRESULT r = wait(WRITE_TIMEOUT_US);
        if (r != RES_OK) return r;
        buff += n * 512, sector += n, count -= n;
    }
    return RES_OK;
}

DRESULT usb_disk_ioctl(BYTE cmd, void *buff) {
    if (!dev_addr) return RES_NOTRDY;
    switch (cmd) {
        case CTRL_SYNC: return RES_OK;      /* every write is complete when its CSW came */
        case GET_SECTOR_COUNT: *(LBA_t *)buff = sectors; return RES_OK;
        case GET_SECTOR_SIZE: *(WORD *)buff = 512; return RES_OK;
        case GET_BLOCK_SIZE: *(DWORD *)buff = 1; return RES_OK;
        default: return RES_PARERR;
    }
}

static const char *fs_name(void) {
    return fs.fs_type == FS_EXFAT ? "exFAT" : fs.fs_type == FS_FAT32 ? "FAT32" : fs.fs_type ? "FAT" : "?";
}

int frank_usb_disk_poll(void) {
    if (mounted && !dev_addr) {              /* pulled out */
        f_mount(NULL, "1:", 0);
        mounted = false;
        printf("usb disk: 1: gone\n");
        return -1;
    }
    if (!mounted && dev_addr && !ejected && !nofs) {
        const FRESULT r = f_mount(&fs, "1:", 1);
        if (r != FR_OK) {
            nofs = true;
            printf("usb disk: no file system on device %u (%d)\n", dev_addr, r);
            return 0;
        }
        mounted = true;
        printf("usb disk: 1: mounted, %s, %lu MB\n", fs_name(), (unsigned long)(sectors / 2048));
        return 1;
    }
    return 0;
}

bool frank_usb_disk_mounted(void) { return mounted; }
bool frank_usb_disk_present(void) { return dev_addr != 0; }
uint32_t frank_usb_disk_sectors(void) { return dev_addr ? sectors : 0; }

void frank_usb_disk_eject(void) {
    if (mounted) f_mount(NULL, "1:", 0);
    mounted = false;
    if (dev_addr) ejected = true;
    printf("usb disk: 1: unmounted%s\n", dev_addr ? ", the stick can be pulled" : "");
}

static void cmd_usb(const char *args) {
    if (args[0] == 'e' || args[0] == 'u') {    /* eject, unmount */
        frank_usb_disk_eject();
        return;
    }
    if (!dev_addr) {
        printf("usb disk: none\n");
        return;
    }
    printf("usb disk: device %u, %lu MB, %s\n", dev_addr, (unsigned long)(sectors / 2048),
           mounted ? fs_name() : ejected ? "unmounted (eject)" : nofs ? "no file system" : "not mounted yet");
    if (!mounted) return;
    DWORD free_clusters;
    FATFS *f;
    if (f_getfree("1:", &free_clusters, &f) == FR_OK)
        printf("  %llu MB free\n", (unsigned long long)free_clusters * f->csize * 512 >> 20);
    FFDIR d;
    FILINFO fi;
    if (f_opendir(&d, "1:/") == FR_OK) {
        int n = 0;
        while (f_readdir(&d, &fi) == FR_OK && fi.fname[0] && n++ < 20)
            printf("  %s%s %lu\n", fi.fname, (fi.fattrib & AM_DIR) ? "/" : "", (unsigned long)fi.fsize);
        f_closedir(&d);
    }
}

void frank_usb_disk_init(void) {
    frank_console_add("usb", cmd_usb, "the USB stick (drive 1:): state, free space, the root; 'usb eject' unmounts it");
}

#else /* no USB mass storage in this build: drive 1 is never there */

DSTATUS usb_disk_initialize(void) { return STA_NOINIT | STA_NODISK; }
DSTATUS usb_disk_status(void) { return STA_NOINIT | STA_NODISK; }
DRESULT usb_disk_read(BYTE *buff, LBA_t sector, UINT count) {
    (void)buff, (void)sector, (void)count;
    return RES_NOTRDY;
}
DRESULT usb_disk_write(const BYTE *buff, LBA_t sector, UINT count) {
    (void)buff, (void)sector, (void)count;
    return RES_NOTRDY;
}
DRESULT usb_disk_ioctl(BYTE cmd, void *buff) {
    (void)cmd, (void)buff;
    return RES_NOTRDY;
}
int frank_usb_disk_poll(void) { return 0; }
bool frank_usb_disk_mounted(void) { return false; }
bool frank_usb_disk_present(void) { return false; }
uint32_t frank_usb_disk_sectors(void) { return 0; }
void frank_usb_disk_eject(void) {}
void frank_usb_disk_init(void) {}

#endif
