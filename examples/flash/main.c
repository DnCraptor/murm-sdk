/* frank-sdk example: flash storage. Nothing is erased automatically.
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>

#include "frank/flash.h"
#include "frank/platform.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"

static uint8_t sector[FRANK_FLASH_SECTOR_SIZE] __attribute__((aligned(4)));
static volatile bool core1_ready;
static volatile uint32_t core1_ticks;

static void core1_main(void) {
    if (!frank_flash_core1_init()) return;
    __dmb();
    core1_ready = true;
    for (;;) {
        ++core1_ticks;
        tight_loop_contents();
    }
}

static void print_info(frank_flash_mode_t mode) {
    frank_flash_info_t info;
    frank_flash_result_t rc = frank_flash_probe(mode, &info);
    printf("JEDEC %02x %02x %02x: %s, %lu bytes\n", (unsigned)info.manufacturer,
           (unsigned)info.type, (unsigned)info.density, frank_flash_result_text(rc), (unsigned long)info.bytes);
    printf("usable %lu bytes, storage offset 0x%08lx, size %lu, flash %lu Hz\n",
           (unsigned long)frank_flash_size(), (unsigned long)frank_flash_free_offset(),
           (unsigned long)frank_flash_free_size(), (unsigned long)frank_flash_frequency());
}

static void cmd_info(const char *args) {
    (void)args;
    print_info(FRANK_FLASH_CORE1_LOCKOUT);
}

static bool expect(const char *what, frank_flash_result_t rc, frank_flash_result_t wanted) {
    printf("%s: %s%s\n", what, frank_flash_result_text(rc), rc == wanted ? "" : " (unexpected)");
    return rc == wanted;
}

static void cmd_test(const char *args) {
    const frank_flash_mode_t mode = FRANK_FLASH_CORE1_LOCKOUT;
    if (strcmp(args, "ERASE")) {
        printf("WARNING: destroys the last writable flash sector. Use ~C flash-test ERASE~ to run.\n");
        return;
    }
    frank_flash_info_t info;
    if (!expect("JEDEC probe", frank_flash_probe(mode, &info), FRANK_FLASH_OK)) return;
    uint32_t free = frank_flash_free_size();
    if (free < sizeof sector) {
        printf("no writable sector\n");
        return;
    }
    uint32_t off = frank_flash_free_offset() + free - sizeof sector;
    uint32_t hz = frank_flash_frequency(), ticks = core1_ticks;
    printf("DESTRUCTIVE test at flash offset 0x%08lx\n", (unsigned long)off);
    if (!expect("protect firmware", frank_flash_erase(0, sizeof sector, mode), FRANK_FLASH_ERR_RANGE)) return;
    frank_flash_result_t rc = frank_flash_erase(off, sizeof sector, mode);
    if (rc != FRANK_FLASH_OK && rc != FRANK_FLASH_UNCHANGED) {
        printf("initial erase: %s\n", frank_flash_result_text(rc));
        return;
    }
    if (!expect("erase again", frank_flash_erase(off, sizeof sector, mode), FRANK_FLASH_UNCHANGED)) return;
    memset(sector, 0xa5, sizeof sector);
    if (!expect("program page", frank_flash_program(off, sector, FRANK_FLASH_PAGE_SIZE, mode), FRANK_FLASH_OK)) return;
    if (!expect("same page", frank_flash_program(off, sector, FRANK_FLASH_PAGE_SIZE, mode), FRANK_FLASH_UNCHANGED)) return;
    memset(sector, 0x5a, sizeof sector);
    if (!expect("reject 0->1", frank_flash_program(off, sector, FRANK_FLASH_PAGE_SIZE, mode), FRANK_FLASH_ERR_NEEDS_ERASE)) return;
    if (!expect("write sector", frank_flash_write_sector(off, sector, mode), FRANK_FLASH_OK)) return;
    if (!expect("same sector", frank_flash_write_sector(off, sector, mode), FRANK_FLASH_UNCHANGED)) return;
    if (!expect("final erase", frank_flash_erase(off, sizeof sector, mode), FRANK_FLASH_OK)) return;
    sleep_ms(10);
    bool timing_ok = hz == frank_flash_frequency();
    bool core1_ok = ticks != core1_ticks;
    printf("flash timing %s (%lu Hz), core1 %s\n", timing_ok ? "OK" : "FAILED",
           (unsigned long)frank_flash_frequency(), core1_ok ? "running" : "FAILED");
    printf("flash test %s\n", timing_ok && core1_ok ? "PASS" : "FAIL");
}

int main(void) {
    frank_init("flash", FRANK_SDK_VERSION);
    print_info(FRANK_FLASH_CORE1_IDLE);
    frank_launch_core1(core1_main);
    absolute_time_t deadline = make_timeout_time_ms(1000);
    while (!core1_ready && !time_reached(deadline)) {
        frank_watchdog_feed();
        sleep_ms(1);
    }
    if (core1_ready) {
        __dmb();
        frank_console_add("flash-info", cmd_info, "JEDEC and writable flash range");
        frank_console_add("flash-test", cmd_test, "ERASE: DESTRUCTIVE test of last writable sector");
    } else {
        printf("core1 lockout initialization FAILED; flash commands disabled\n");
    }
    frank_boot_ok();
    frank_watchdog_start(8000);
    for (;;) {
        frank_watchdog_feed();
        frank_crumb_tick();
        frank_console_poll(NULL, NULL);
        sleep_ms(1);
    }
}
