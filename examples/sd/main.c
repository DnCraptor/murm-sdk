/*
 * frank-sdk example: standalone SPI microSD / FatFs UAT.
 * No video, audio or input. Never overwrite an existing file.
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>

#include "frank/platform.h"
#include "frank/storage.h"
#include "pico/stdlib.h"

#define TEST_BYTES (1024u * 1024u)
#define TEST_PATH "0:/frank-sdk-uat.bin"
#define TEST_SEED 0x6d75726du
static uint32_t block[1024];
static FRESULT mount_result;

/* Counters from the SPI driver (not the SDIO driver). */
extern volatile uint32_t sd_crc_errors, sd_token_errors, sd_retries;

static void cmd_sdstat(const char *args) {
    (void)args;
    printf("sdstat: mount %d, crc errors %lu, token errors %lu, retries %lu\n",
           (int)mount_result, (unsigned long)sd_crc_errors,
           (unsigned long)sd_token_errors, (unsigned long)sd_retries);
}

/* A continuous deterministic stream, different in every sector. */
static uint32_t next_word(uint32_t *state) {
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *state = x;
}

static unsigned long kib_per_second(uint32_t bytes, uint64_t elapsed) {
    return elapsed ? (unsigned long)((uint64_t)bytes * 1000000u / elapsed / 1024u) : 0;
}

static void cmd_sdtest(const char *args) {
    if (strcmp(args, "WRITE")) {
        printf("sdtest: use sdtest WRITE to create, verify and remove " TEST_PATH "\n");
        return;
    }
    if (mount_result != FR_OK) {
        printf("sdtest: mount failed (%d); insert the card and reboot\n", (int)mount_result);
        return;
    }

    FIL f;
    FRESULT r = f_open(&f, TEST_PATH, FA_CREATE_NEW | FA_WRITE);
    if (r != FR_OK) {
        printf("sdtest: cannot create " TEST_PATH " (%d); no existing file overwritten\n", (int)r);
        return;
    }

    uint32_t state = TEST_SEED, written = 0, read = 0;
    uint32_t bad = 0;
    const char *failure = NULL;
    uint64_t t = time_us_64();
    while (written < TEST_BYTES) {
        frank_crumb(2, written);
        frank_watchdog_feed();
        for (unsigned i = 0; i < sizeof block / sizeof block[0]; ++i)
            block[i] = next_word(&state);
        UINT n = 0;
        r = f_write(&f, block, sizeof block, &n);
        written += n;
        if (r != FR_OK || n != sizeof block) {
            failure = "write";
            break;
        }
    }
    frank_watchdog_feed();
    FRESULT close_result = f_close(&f);  /* flush data and metadata before reading */
    uint64_t write_us = time_us_64() - t;
    if (!failure && close_result != FR_OK) {
        failure = "write close";
        r = close_result;
    }

    uint64_t read_us = 0;
    if (!failure) {
        frank_watchdog_feed();
        r = f_open(&f, TEST_PATH, FA_READ);
        if (r != FR_OK) {
            failure = "read open";
        } else {
            if (f_size(&f) != TEST_BYTES) failure = "size";
            state = TEST_SEED;
            t = time_us_64();
            while (!failure && read < TEST_BYTES) {
                frank_crumb(3, read);
                frank_watchdog_feed();
                UINT n = 0;
                r = f_read(&f, block, sizeof block, &n);
                read += n;
                if (r != FR_OK || n != sizeof block) {
                    failure = "read";
                    break;
                }
                for (unsigned i = 0; i < sizeof block / sizeof block[0]; ++i)
                    if (block[i] != next_word(&state)) ++bad;
            }
            frank_watchdog_feed();
            close_result = f_close(&f);
            read_us = time_us_64() - t;
            if (!failure && close_result != FR_OK) {
                failure = "read close";
                r = close_result;
            }
            if (!failure && bad) failure = "data mismatch";
        }
    }

    /* Preserve a failed test file for diagnosis. Never remove one that was
     * already present: FA_CREATE_NEW above must have succeeded first. */
    if (!failure) {
        frank_crumb(4, 0);
        frank_watchdog_feed();
        r = f_unlink(TEST_PATH);
        if (r != FR_OK) failure = "cleanup";
    }
    frank_crumb(1, 0);
    printf("sdtest: %s, written %lu, read %lu, bad words %lu; write %lu KiB/s, read %lu KiB/s\n",
           failure ? "FAIL" : "PASS", (unsigned long)written, (unsigned long)read,
           (unsigned long)bad, kib_per_second(written, write_us), kib_per_second(read, read_us));
    if (failure)
        printf("sdtest: %s (FatFs %d, close %d); inspect " TEST_PATH " before repeating\n",
               failure, (int)r, (int)close_result);
    cmd_sdstat("");
}

int main(void) {
    frank_init("sd", FRANK_SDK_VERSION);
    frank_watchdog_start(8000);
    frank_console_add("sdtest", cmd_sdtest, "WRITE: create, verify and remove a 1 MiB test file");
    frank_console_add("sdstat", cmd_sdstat, "mount status and SPI error/retry counters");
    frank_crumb(1, 0);
    mount_result = frank_sd_mount();
    frank_boot_ok();
    cmd_sdstat("");
    for (;;) {
        frank_crumb_tick();
        frank_watchdog_feed();
        frank_console_poll(NULL, NULL);
        tight_loop_contents();
    }
}
