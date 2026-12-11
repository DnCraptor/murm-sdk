/* frank-sdk — primary flash storage (RP2040 and RP2350).
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FRANK_FLASH_PAGE_SIZE   256u
#define FRANK_FLASH_SECTOR_SIZE 4096u

/* Core 0, thread context only. No DMA or other bus master may read XIP or
 * QMI PSRAM during an operation. The caller must stop such transfers first.
 * LOCKOUT parks core 1 via the SDK FIFO protocol (requires core1_init below).
 * IDLE explicitly promises core 1 is in boot ROM, stopped, or otherwise
 * guaranteed not to access XIP/PSRAM for the entire call. Never use IDLE
 * merely because the other core's application is not currently busy.
 * RP2350: ROM-managed CS1 (FLASH_DEVINFO) is not supported; frank-sdk
 * manages its own QPI PSRAM without registering CS1 in FLASH_DEVINFO. */
typedef enum {
    FRANK_FLASH_CORE1_LOCKOUT = 0,
    FRANK_FLASH_CORE1_IDLE = 1,
} frank_flash_mode_t;

typedef enum {
    FRANK_FLASH_OK = 0,
    FRANK_FLASH_UNCHANGED = 1,
    FRANK_FLASH_ERR_ARGUMENT = -1,
    FRANK_FLASH_ERR_RANGE = -2,
    FRANK_FLASH_ERR_UNSAFE = -3,
    FRANK_FLASH_ERR_TIMEOUT = -4,
    FRANK_FLASH_ERR_VERIFY = -5,
    FRANK_FLASH_ERR_NEEDS_ERASE = -6,
    FRANK_FLASH_ERR_JEDEC = -7,
} frank_flash_result_t;

/* Call on core 1 before enabling any flash storage calls on core 0. Uses
 * the SDK's exclusive SIO FIFO IRQ: do not use with another FIFO protocol.
 * Applications already using multicore_lockout_victim_init need not call it. */
bool frank_flash_core1_init(void);

typedef struct {
    uint8_t manufacturer, type, density;
    uint32_t bytes;  /* physical capacity from a standard JEDEC density code */
} frank_flash_info_t;

/* Read JEDEC ID (9Fh) using the same lockout/timing restoration as writes.
 * A recognized density also caps future storage accesses to the detected size.
 * ERR_JEDEC: unknown/invalid density, bytes = 0; no new cap is installed. */
frank_flash_result_t frank_flash_probe(frank_flash_mode_t mode, frank_flash_info_t *info);

/* Usable size: the build's PICO_FLASH_SIZE_BYTES (at most 16 MiB), limited
 * further by a successful probe. A larger chip needs a larger build setting.
 * The writable area is whole sectors after __flash_binary_end, ending before
 * __frank_flash_reserve. Launcher builds have no writable storage area here.
 * All offsets are relative to XIP_BASE, not memory addresses.
 * free_offset returns 0 when there is no writable sector. */
uint32_t frank_flash_size(void);
uint32_t frank_flash_free_offset(void);
uint32_t frank_flash_free_size(void);
uint32_t frank_flash_frequency(void); /* Hz, current SSI/QMI divider */

/* Erase whole sectors, program whole pages (no 0 -> 1 bit changes), or write
 * one whole sector (compare, erase and program if needed). Input must be in
 * ordinary internal SRAM and remain unchanged throughout the call.
 * No XIP or PSRAM input buffers.
 * All writes verify the result. Multiple sectors/pages are not transactional:
 * an error may leave a partial update; TIMEOUT may occur after a write.
 * No automatic power-loss recovery. Keep the watchdog period long enough for
 * one sector operation; it is fed between chunks, not during ROM calls. */
frank_flash_result_t frank_flash_erase(uint32_t offset, size_t bytes, frank_flash_mode_t mode);
frank_flash_result_t frank_flash_program(uint32_t offset, const void *data, size_t bytes, frank_flash_mode_t mode);
frank_flash_result_t frank_flash_write_sector(uint32_t offset, const void *data, frank_flash_mode_t mode);
const char *frank_flash_result_text(frank_flash_result_t result);

#ifdef __cplusplus
}
#endif
