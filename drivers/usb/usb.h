/*
 * TX/OS - drivers/usb/usb.h
 * USB 1.1 host-controller discovery and HID input.  UHCI and OHCI
 * controllers are driven; EHCI and xHCI controllers are recorded but not
 * used yet.  USB boot-protocol keyboards and mice feed the shared HAL
 * input queue alongside PS/2, which remains the fallback path.
 */
#ifndef TXOS_DRIVERS_USB_H
#define TXOS_DRIVERS_USB_H

#include "types.h"

#define USB_MAX_CONTROLLERS 4u

typedef enum usb_controller_kind {
    USB_CONTROLLER_NONE = 0,
    USB_CONTROLLER_UHCI,
    USB_CONTROLLER_OHCI,
    USB_CONTROLLER_EHCI,
    USB_CONTROLLER_XHCI
} usb_controller_kind_t;

int  usb_init(void);
uint32_t usb_controller_count(void);
usb_controller_kind_t usb_controller_kind(uint32_t index);
bool usb_hid_available(void);

#endif /* TXOS_DRIVERS_USB_H */
