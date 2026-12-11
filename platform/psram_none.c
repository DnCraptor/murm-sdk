/* frank-sdk — compatibility API for MCUs without memory-mapped PSRAM.
 * SPDX-License-Identifier: MIT
 */
#include "frank/psram.h"
#include <limits.h>

unsigned frank_psram_cs(void) { return UINT_MAX; }
size_t frank_psram_init(void) { return 0; }
size_t frank_psram_init_cs(unsigned cs, unsigned max_mhz) {
    (void)cs;
    (void)max_mhz;
    return 0;
}
void frank_psram_retime(unsigned max_mhz) { (void)max_mhz; }
void frank_psram_reset_to_spi(void) {}
size_t frank_psram_size(void) { return 0; }
unsigned frank_psram_mhz_cap(void) { return 0; }
void frank_psram_id(uint8_t *mfid, uint8_t *kgd) {
    if (mfid) *mfid = 0;
    if (kgd) *kgd = 0;
}
bool frank_psram_test(void) { return false; }
