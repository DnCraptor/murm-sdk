/* RP2040 boot diagnostic: stock Pico SDK, without frank_platform.
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"

int main(void) {
#ifdef PICO_DEFAULT_LED_PIN
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
    gpio_put(PICO_DEFAULT_LED_PIN, 1);
#endif
    stdio_init_all();
    for (;;) {
        printf("sdk-only alive %lu s, clk_sys %lu Hz\n",
               (unsigned long)(to_ms_since_boot(get_absolute_time()) / 1000u),
               (unsigned long)clock_get_hz(clk_sys));
#ifdef PICO_DEFAULT_LED_PIN
        gpio_xor_mask(1u << PICO_DEFAULT_LED_PIN);
#endif
        sleep_ms(1000);
    }
}
