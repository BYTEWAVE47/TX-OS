/*
 * TX/OS - drivers/usb/usb_hcd.h
 * Host-controller interface shared by the USB core and the UHCI/OHCI
 * transport drivers.  Controller drivers own their DMA descriptors and
 * schedules; the core performs USB enumeration and HID report decoding.
 *
 * All buffers and descriptors live in identity-mapped physical memory, so
 * a kernel pointer is also the physical DMA address the controller sees.
 */
#ifndef TXOS_DRIVERS_USB_HCD_H
#define TXOS_DRIVERS_USB_HCD_H

#include "types.h"
#include "hal/bus/bus.h"

typedef struct TX_PACKED usb_setup_packet {
    uint8_t  bmRequestType;
    uint8_t  bRequest;
    uint16_t wValue;
    uint16_t wIndex;
    uint16_t wLength;
} usb_setup_t;

/*
 * Per-controller operations.  `priv` is the opaque controller instance
 * returned by init().
 *
 *   control()     synchronous control transfer on endpoint 0; data is the
 *                 data-stage buffer (may be NULL when wLength is 0).
 *                 On input, *actual is ignored; on success it receives the
 *                 number of bytes received in an IN data stage.
 *   intr_open()   arm a periodic IN endpoint of at most 8 bytes per report.
 *                 The returned handle is local to the controller.
 *   intr_poll()   returns 1 with *len set when a report has been received
 *                 and automatically re-arms the endpoint; 0 when the
 *                 endpoint is still waiting (for example NAK); a negative
 *                 TX_ERR_* on a failed transfer (also re-armed).
 */
typedef struct usb_hcd_ops {
    const char *name;
    int  (*init)(void **priv, const hal_pci_device_t *pci);
    uint8_t (*port_count)(void *priv);
    int  (*port_connect)(void *priv, uint8_t port, bool *connected,
                         bool *low_speed);
    int  (*port_reset)(void *priv, uint8_t port, bool *connected,
                       bool *low_speed);
    int  (*control)(void *priv, uint8_t addr, bool low_speed,
                    uint8_t ep0_max, const usb_setup_t *setup, void *data,
                    uint32_t *actual);
    int  (*intr_open)(void *priv, uint8_t addr, bool low_speed, uint8_t ep,
                      uint16_t mps, uint8_t *buffer, uint8_t *xfer_len,
                      int *handle);
    int  (*intr_poll)(void *priv, int handle, uint32_t *len);
} usb_hcd_ops_t;

extern const usb_hcd_ops_t usb_uhci_ops;
extern const usb_hcd_ops_t usb_ohci_ops;

/* PIT-channel-2 busy-wait; works with interrupts disabled, as needed
 * during boot enumeration. */
void usb_bus_delay_us(uint32_t us);

#endif /* TXOS_DRIVERS_USB_HCD_H */
