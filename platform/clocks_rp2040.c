/* frank-sdk — RP2040 clocks, core voltage and XIP SSI timing.
 * The board's boot2 configures the flash's read mode. Only BAUDR is changed
 * at run time, as in pico-gameboy/src/clocks.c; no QMI, POWMAN or HSTX.
 * SPDX-License-Identifier: MIT
 */
#include "frank/clocks.h"

#include <stdio.h>
#include "hardware/clocks.h"
#include "hardware/structs/clocks.h"
#include "hardware/structs/ssi.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "hardware/vreg.h"
#include "pico/stdlib.h"

#ifndef FRANK_CPU_MHZ
#define FRANK_CPU_MHZ 252
#endif
#ifndef FRANK_VREG
#define FRANK_VREG VREG_VOLTAGE_1_30
#endif
#ifndef FRANK_FLASH_MHZ
#define FRANK_FLASH_MHZ 66
#endif

/* Same public MHz limit as RP2350; SSI needs an even divider >= 2. */
static uint32_t __not_in_flash_func(flash_divider)(uint32_t sys_hz, unsigned max_mhz) {
    if (!max_mhz) max_mhz = FRANK_FLASH_MHZ;
    if (!max_mhz) max_mhz = 66;
    if (max_mhz > 1000u) max_mhz = 1000u;
    uint32_t limit = max_mhz * 1000000u;
    uint32_t d = sys_hz / limit + (sys_hz % limit != 0);
    d += d & 1u;
    if (d < 2u) d = 2u;
    if (d > 254u) d = 254u;
    return d;
}

/* BAUDR may be written only with the SSI disabled. No flash access in this
 * window. As for the RP2350 timing API, callers must quiesce core 1 and any
 * DMA reading XIP before changing clocks/timing at run time. */
static void __no_inline_not_in_flash_func(flash_write_divider)(uint32_t d) {
    ssi_hw->ssienr = 0;
    ssi_hw->baudr = d;
    ssi_hw->ssienr = 1;
    __asm volatile("dsb; isb" ::: "memory");
}

void __no_inline_not_in_flash_func(frank_flash_set_timing)(uint32_t sys_hz, unsigned max_mhz, int rxdelay) {
    (void)rxdelay;  /* QMI-only parameter */
    uint32_t d = flash_divider(sys_hz, max_mhz);
    uint32_t irq = save_and_disable_interrupts();
    flash_write_divider(d);
    restore_interrupts(irq);
}

int frank_flash_ensure_qe(uint8_t *jedec_mfr) {
    /* boot2 has already selected the flash read mode on RP2040. */
    if (jedec_mfr) *jedec_mfr = 0;
    return -1;
}

static void set_voltage(unsigned vreg) {
    if (vreg < VREG_VOLTAGE_MIN) vreg = VREG_VOLTAGE_MIN;
    if (vreg > VREG_VOLTAGE_1_30) vreg = VREG_VOLTAGE_1_30;
    vreg_set_voltage((enum vreg_voltage)vreg);
    busy_wait_ms(10);
}

bool frank_clocks_init(void) {
    return frank_clocks_apply(FRANK_CPU_MHZ, FRANK_VREG, FRANK_FLASH_MHZ, -1);
}

bool frank_clocks_apply(unsigned cpu_mhz, unsigned vreg, unsigned flash_mhz, int flash_rxdelay) {
    (void)flash_rxdelay;
    uint vco, pd1, pd2;
    bool ok = cpu_mhz && cpu_mhz <= 1000u && check_sys_clock_khz(cpu_mhz * 1000u, &vco, &pd1, &pd2);
    if (!ok) {
        cpu_mhz = 252;
        if (!check_sys_clock_khz(cpu_mhz * 1000u, &vco, &pd1, &pd2)) return false;
    }
    uint32_t old_hz = clock_get_hz(clk_sys), new_hz = cpu_mhz * 1000000u;
    /* Never lower voltage before a slower clock, or raise the clock before
     * voltage has settled. The higher clock's divider is safe for both. */
    if (new_hz >= old_hz) set_voltage(vreg);
    uint32_t hi = new_hz > old_hz ? new_hz : old_hz;
    uint32_t d_hi = flash_divider(hi, flash_mhz);
    uint32_t d_new = flash_divider(new_hz, flash_mhz);
    uint32_t irq = save_and_disable_interrupts();
    flash_write_divider(d_hi);
    if (new_hz != old_hz) set_sys_clock_pll(vco, pd1, pd2);
    flash_write_divider(d_new);
    restore_interrupts(irq);
    if (new_hz < old_hz) set_voltage(vreg);
    /* RP2040 clk_peri has no divider. Keep it on PLL_USB (48 MHz) rather
     * than overclocking the UART/SPI clock along with clk_sys. */
    clock_configure_undivided(clk_peri, 0, CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLKSRC_PLL_USB, 48000000u);
    frank_console_reclock();
    return ok;
}

void frank_console_reclock(void) {
#if defined(LIB_PICO_STDIO_UART) && defined(PICO_DEFAULT_UART)
    uart_set_baudrate(PICO_DEFAULT_UART ? uart1 : uart0, PICO_DEFAULT_UART_BAUD_RATE);
#endif
}

bool frank_clocks_set_tmds(uint32_t bit_khz) {
    (void)bit_khz;
    return false;  /* no clk_hstx */
}

void __no_inline_not_in_flash_func(frank_clocks_for_reboot)(void) {
    /* clk_sys back to clk_ref before lowering the core voltage. boot2 will
     * reconfigure XIP at the next boot. The caller has stopped the other core. */
    hw_clear_bits(&clocks_hw->clk[clk_sys].ctrl, CLOCKS_CLK_SYS_CTRL_SRC_BITS);
    while (!(clocks_hw->clk[clk_sys].selected & 1u)) __asm volatile("nop");
    flash_write_divider(PICO_FLASH_SPI_CLKDIV);
    vreg_set_voltage(VREG_VOLTAGE_DEFAULT);
    busy_wait_ms(10);
}

void frank_clocks_report(void) {
    uint32_t sys_hz = clock_get_hz(clk_sys), d = ssi_hw->baudr;
    unsigned vreg = (unsigned)vreg_get_voltage();
    if (vreg < VREG_VOLTAGE_MIN) vreg = VREG_VOLTAGE_MIN;
    printf("clk_sys %lu kHz (measured %lu), clk_peri %lu kHz\n",
           (unsigned long)(sys_hz / 1000u),
           (unsigned long)frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS),
           (unsigned long)(clock_get_hz(clk_peri) / 1000u));
    printf("flash /%lu (%lu kHz), vreg %u mV; no HSTX or PSRAM\n",
           (unsigned long)d, (unsigned long)(d ? sys_hz / d / 1000u : 0), 550u + 50u * vreg);
}
