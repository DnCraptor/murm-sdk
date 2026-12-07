/*
 * frank-sdk — FatFs physical drive 1: the USB stick (usb_msc.c), as the card
 * drivers (sd_spi/sdcard.c, sdio/sd_sdio.c) dispatch it from their disk_*.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "ff.h"
#include "diskio.h"

DSTATUS usb_disk_initialize(void);
DSTATUS usb_disk_status(void);
DRESULT usb_disk_read(BYTE *buff, LBA_t sector, UINT count);
DRESULT usb_disk_write(const BYTE *buff, LBA_t sector, UINT count);
DRESULT usb_disk_ioctl(BYTE cmd, void *buff);
