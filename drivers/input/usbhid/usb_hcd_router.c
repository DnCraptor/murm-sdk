/*
 * Both USB ports as hosts (FRANK_USB_HOST=both): the native controller is
 * rhport 0, PIO-USB rhport 1. From pico-speccy (usb_hcd_router.c, ZERO2).
 *
 * TinyUSB calls hcd_*() directly, so a build holds one host driver. Each
 * is compiled once more with its entry points renamed (usb_hcd_native_wrap.c,
 * usb_hcd_pio_wrap.c) and these are the real hcd_*, forwarding by rhport.
 * Events already carry their rhport (hcd_pio_usb.c reports root + 1) and each
 * device keeps its bus, so the stack needs only the active-controller mask
 * of the vendored usbh.c. The native driver has its own USBCTRL_IRQ handler
 * and PIO-USB runs off its 1 ms SOF timer: no shared vector to route.
 *
 * SPDX-License-Identifier: MIT
 */
#if FRANK_USB_HOST == 3

#include "tusb.h"
#include "host/hcd.h"

#define HCD_DECL(prefix)                                                                                   \
    bool prefix##_init(uint8_t rhport, const tusb_rhport_init_t *rh_init);                                \
    bool prefix##_configure(uint8_t rhport, uint32_t cfg_id, const void *cfg_param);                      \
    void prefix##_int_handler(uint8_t rhport, bool in_isr);                                               \
    void prefix##_int_enable(uint8_t rhport);                                                             \
    void prefix##_int_disable(uint8_t rhport);                                                            \
    uint32_t prefix##_frame_number(uint8_t rhport);                                                       \
    bool prefix##_port_connect_status(uint8_t rhport);                                                    \
    void prefix##_port_reset(uint8_t rhport);                                                             \
    void prefix##_port_reset_end(uint8_t rhport);                                                         \
    tusb_speed_t prefix##_port_speed_get(uint8_t rhport);                                                 \
    void prefix##_device_close(uint8_t rhport, uint8_t dev_addr);                                         \
    bool prefix##_edpt_open(uint8_t rhport, uint8_t daddr, tusb_desc_endpoint_t const *ep_desc);          \
    bool prefix##_edpt_close(uint8_t rhport, uint8_t daddr, uint8_t ep_addr);                             \
    bool prefix##_edpt_xfer(uint8_t rhport, uint8_t daddr, uint8_t ep_addr, uint8_t *buffer, uint16_t buflen); \
    bool prefix##_edpt_abort_xfer(uint8_t rhport, uint8_t dev_addr, uint8_t ep_addr);                     \
    bool prefix##_setup_send(uint8_t rhport, uint8_t daddr, uint8_t const setup_packet[8]);               \
    bool prefix##_edpt_clear_stall(uint8_t rhport, uint8_t dev_addr, uint8_t ep_addr);

HCD_DECL(hcd_native)
HCD_DECL(hcd_pio)

#define PIO(rhport) ((rhport) != 0)

bool hcd_init(uint8_t rhport, const tusb_rhport_init_t *rh_init) {
    return PIO(rhport) ? hcd_pio_init(rhport, rh_init) : hcd_native_init(rhport, rh_init);
}

/* neither driver can be taken down: usbh.c's weak default says so too */
bool hcd_deinit(uint8_t rhport) {
    (void)rhport;
    return false;
}

/* only PIO-USB takes a configuration (TUH_CFGID_RPI_PIO_USB_CONFIGURATION) */
bool hcd_configure(uint8_t rhport, uint32_t cfg_id, const void *cfg_param) {
    return PIO(rhport) && hcd_pio_configure(rhport, cfg_id, cfg_param);
}

void hcd_int_handler(uint8_t rhport, bool in_isr) {
    if (!PIO(rhport)) hcd_native_int_handler(rhport, in_isr);
}

void hcd_int_enable(uint8_t rhport) {
    if (PIO(rhport)) hcd_pio_int_enable(rhport);
    else hcd_native_int_enable(rhport);
}

void hcd_int_disable(uint8_t rhport) {
    if (PIO(rhport)) hcd_pio_int_disable(rhport);
    else hcd_native_int_disable(rhport);
}

uint32_t hcd_frame_number(uint8_t rhport) {
    return PIO(rhport) ? hcd_pio_frame_number(rhport) : hcd_native_frame_number(rhport);
}

bool hcd_port_connect_status(uint8_t rhport) {
    return PIO(rhport) ? hcd_pio_port_connect_status(rhport) : hcd_native_port_connect_status(rhport);
}

void hcd_port_reset(uint8_t rhport) {
    if (PIO(rhport)) hcd_pio_port_reset(rhport);
    else hcd_native_port_reset(rhport);
}

void hcd_port_reset_end(uint8_t rhport) {
    if (PIO(rhport)) hcd_pio_port_reset_end(rhport);
    else hcd_native_port_reset_end(rhport);
}

tusb_speed_t hcd_port_speed_get(uint8_t rhport) {
    return PIO(rhport) ? hcd_pio_port_speed_get(rhport) : hcd_native_port_speed_get(rhport);
}

void hcd_device_close(uint8_t rhport, uint8_t dev_addr) {
    if (PIO(rhport)) hcd_pio_device_close(rhport, dev_addr);
    else hcd_native_device_close(rhport, dev_addr);
}

bool hcd_edpt_open(uint8_t rhport, uint8_t daddr, tusb_desc_endpoint_t const *ep_desc) {
    return PIO(rhport) ? hcd_pio_edpt_open(rhport, daddr, ep_desc) : hcd_native_edpt_open(rhport, daddr, ep_desc);
}

bool hcd_edpt_close(uint8_t rhport, uint8_t daddr, uint8_t ep_addr) {
    return PIO(rhport) ? hcd_pio_edpt_close(rhport, daddr, ep_addr) : hcd_native_edpt_close(rhport, daddr, ep_addr);
}

bool hcd_edpt_xfer(uint8_t rhport, uint8_t daddr, uint8_t ep_addr, uint8_t *buffer, uint16_t buflen) {
    return PIO(rhport) ? hcd_pio_edpt_xfer(rhport, daddr, ep_addr, buffer, buflen)
                       : hcd_native_edpt_xfer(rhport, daddr, ep_addr, buffer, buflen);
}

bool hcd_edpt_abort_xfer(uint8_t rhport, uint8_t dev_addr, uint8_t ep_addr) {
    return PIO(rhport) ? hcd_pio_edpt_abort_xfer(rhport, dev_addr, ep_addr)
                       : hcd_native_edpt_abort_xfer(rhport, dev_addr, ep_addr);
}

bool hcd_setup_send(uint8_t rhport, uint8_t daddr, uint8_t const setup_packet[8]) {
    return PIO(rhport) ? hcd_pio_setup_send(rhport, daddr, setup_packet)
                       : hcd_native_setup_send(rhport, daddr, setup_packet);
}

bool hcd_edpt_clear_stall(uint8_t rhport, uint8_t dev_addr, uint8_t ep_addr) {
    return PIO(rhport) ? hcd_pio_edpt_clear_stall(rhport, dev_addr, ep_addr)
                       : hcd_native_edpt_clear_stall(rhport, dev_addr, ep_addr);
}

#endif
