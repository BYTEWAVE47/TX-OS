/*
 * TX/OS - drivers/usb/usb.c
 * PCI enumeration for USB host controllers.
 *
 * Full USB transfer scheduling, hub enumeration, HID report parsing and
 * mass-storage support are intentionally deferred.  This module proves the
 * hardware is present, records the controller type, and exposes a stable
 * interface that a future UHCI/OHCI/EHCI implementation can satisfy without
 * changing the kernel's input or block layers.  PS/2 remains the guaranteed
 * keyboard path and ATA the guaranteed disk path.
 */
#include "drivers/usb/usb.h"
#include "hal/bus/bus.h"
#include "error.h"
#include "kstring.h"
#include "kprintf.h"

typedef struct usb_controller_record {
    usb_controller_kind_t kind;
    uint8_t bus;
    uint8_t slot;
    uint8_t function;
    uint16_t vendor;
    uint16_t device;
} usb_controller_record_t;

static usb_controller_record_t controllers[USB_MAX_CONTROLLERS];
static uint32_t controller_count;

static usb_controller_kind_t classify(uint8_t prog_if)
{
    switch (prog_if) {
    case 0x00: return USB_CONTROLLER_UHCI;
    case 0x10: return USB_CONTROLLER_OHCI;
    case 0x20: return USB_CONTROLLER_EHCI;
    case 0x30: return USB_CONTROLLER_XHCI;
    default:   return USB_CONTROLLER_NONE;
    }
}

static bool visit_pci(const hal_pci_device_t *dev, void *ctx)
{
    TX_UNUSED_VAR(ctx);
    if (!dev)
        return false;
    if (dev->class_code != 0x0C || dev->subclass != 0x03)
        return true;
    if (controller_count >= USB_MAX_CONTROLLERS)
        return false;
    controllers[controller_count].kind = classify(dev->prog_if);
    controllers[controller_count].bus = dev->bus;
    controllers[controller_count].slot = dev->slot;
    controllers[controller_count].function = dev->function;
    controllers[controller_count].vendor = dev->vendor_id;
    controllers[controller_count].device = dev->device_id;
    ++controller_count;
    return true;
}

int usb_init(void)
{
    controller_count = 0;
    kmemset(controllers, 0, sizeof(controllers));
    (void)hal_pci_enumerate(visit_pci, NULL);
    if (controller_count == 0) {
        klog("usb", "No PCI USB host controller found");
        return TX_ERR_NODEV;
    }
    klog("usb", "%u host controller(s) found; HID stack not implemented",
         controller_count);
    return TX_OK;
}

uint32_t usb_controller_count(void) { return controller_count; }

usb_controller_kind_t usb_controller_kind(uint32_t index)
{
    return index < controller_count ? controllers[index].kind
                                    : USB_CONTROLLER_NONE;
}

bool usb_hid_available(void)
{
    /* Deliberately false until an actual transfer driver exists. */
    return false;
}
