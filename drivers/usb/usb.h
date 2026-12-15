/*
 * TX/OS - drivers/usb/usb.h
 * USB host-controller discovery.  The USB stack itself is a documented
 * stub for v1; keyboard and mass-storage support remain on PS/2 and ATA.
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
