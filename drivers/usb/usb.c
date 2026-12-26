/*
 * TX/OS - drivers/usb/usb.c
 * USB 1.1 core: PCI discovery, enumeration, HID boot keyboard/mouse.
 *
 * The UHCI and OHCI transports own the controller schedules and expose a
 * small synchronous control-transfer API plus periodic interrupt-IN
 * endpoints (see usb_hcd.h).  This file walks the standard descriptors,
 * configures one boot HID interface per device, and decodes the 8-byte
 * keyboard / 3-byte mouse reports into the HAL input queue.
 *
 * Enumeration runs with interrupts disabled during boot, so delays use the
 * PIT channel-2 busy loop instead of hal_timer_sleep_ms().  Completed
 * interrupt transfers are harvested from a 100 Hz timer hook once the
 * kernel enables interrupts.
 */
#include "drivers/usb/usb.h"
#include "drivers/usb/usb_hcd.h"
#include "hal/bus/bus.h"
#include "hal/cpu/cpu.h"
#include "hal/input/input.h"
#include "hal/timer/timer.h"
#include "kstring.h"
#include "kprintf.h"
#include "error.h"

#define USB_HID_MAX_ENDPOINTS 4u
#define USB_CONFIG_MAX        176u
#define USB_EP0_MAX           64u

#define USB_REQ_GET_STATUS        0x00u
#define USB_REQ_SET_ADDRESS       0x05u
#define USB_REQ_GET_DESCRIPTOR    0x06u
#define USB_REQ_SET_CONFIGURATION 0x09u
#define USB_REQ_SET_IDLE          0x0Au
#define USB_REQ_SET_PROTOCOL      0x0Bu

#define USB_DESC_DEVICE    1u
#define USB_DESC_CONFIG    2u
#define USB_DESC_INTERFACE 4u
#define USB_DESC_ENDPOINT  5u

#define USB_HID_CLASS          3u
#define USB_HID_BOOT_SUBCLASS  1u
#define USB_HID_PROTOCOL_KB    1u
#define USB_HID_PROTOCOL_MOUSE 2u

#define USB_EP_IN          0x80u
#define USB_EP_TYPE_MASK   0x03u
#define USB_EP_TYPE_INTR   0x03u

#define USB_HID_MOD_LCTRL  0x01u
#define USB_HID_MOD_LSHIFT 0x02u
#define USB_HID_MOD_LALT   0x04u
#define USB_HID_MOD_RCTRL  0x10u
#define USB_HID_MOD_RSHIFT 0x20u
#define USB_HID_MOD_RALT   0x40u

#define USB_HID_USAGE_CAPS 0x39u
#define USB_HID_USAGE_NUM  0x53u
#define USB_HID_ROLLOVER   0x01u

#define USB_HID_KEY_SLOTS 6u

typedef struct usb_controller_record {
    usb_controller_kind_t kind;
    const usb_hcd_ops_t *ops;
    void *priv;
    hal_pci_device_t pci;
    uint8_t next_addr;
    uint8_t port_count;
    uint8_t started;
} usb_controller_record_t;

typedef struct usb_hid_key {
    uint8_t  usage;
    uint16_t key;
    uint8_t  ch;
    uint8_t  used;
} usb_hid_key_t;

typedef struct usb_hid_endpoint {
    usb_controller_record_t *ctrl;
    int handle;
    uint8_t addr;
    uint8_t ep;
    uint8_t protocol;
    uint8_t len;
    uint8_t low_speed;
    uint8_t used;
    uint8_t buffer[8];
    /* Keyboard state. */
    uint8_t modifiers;
    uint8_t shift_down;
    uint8_t ctrl_down;
    uint8_t alt_down;
    uint8_t caps_lock;
    uint8_t num_lock;
    usb_hid_key_t keys[USB_HID_KEY_SLOTS];
    /* Mouse state. */
    uint8_t buttons;
} usb_hid_endpoint_t;

typedef struct TX_PACKED usb_device_desc {
    uint8_t  bLength;
    uint8_t  bDescriptorType;
    uint16_t bcdUSB;
    uint8_t  bDeviceClass;
    uint8_t  bDeviceSubClass;
    uint8_t  bDeviceProtocol;
    uint8_t  bMaxPacketSize0;
    uint16_t idVendor;
    uint16_t idProduct;
    uint16_t bcdDevice;
    uint8_t  iManufacturer;
    uint8_t  iProduct;
    uint8_t  iSerialNumber;
    uint8_t  bNumConfigurations;
} usb_device_desc_t;

typedef struct TX_PACKED usb_config_desc {
    uint8_t  bLength;
    uint8_t  bDescriptorType;
    uint16_t wTotalLength;
    uint8_t  bNumInterfaces;
    uint8_t  bConfigurationValue;
    uint8_t  iConfiguration;
    uint8_t  bmAttributes;
    uint8_t  bMaxPower;
} usb_config_desc_t;

typedef struct TX_PACKED usb_interface_desc {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint8_t bInterfaceNumber;
    uint8_t bAlternateSetting;
    uint8_t bNumEndpoints;
    uint8_t bInterfaceClass;
    uint8_t bInterfaceSubClass;
    uint8_t bInterfaceProtocol;
    uint8_t iInterface;
} usb_interface_desc_t;

typedef struct TX_PACKED usb_endpoint_desc {
    uint8_t  bLength;
    uint8_t  bDescriptorType;
    uint8_t  bEndpointAddress;
    uint8_t  bmAttributes;
    uint16_t wMaxPacketSize;
    uint8_t  bInterval;
} usb_endpoint_desc_t;

static usb_controller_record_t controllers[USB_MAX_CONTROLLERS];
static uint32_t controller_count;

static usb_hid_endpoint_t hid_endpoints[USB_HID_MAX_ENDPOINTS];
static uint32_t hid_count;
static bool hid_hook_added;

/* Enumeration is serial; one set of DMA-visible buffers is enough. */
static usb_device_desc_t usb_dev_desc __attribute__((aligned(16)));
static uint8_t usb_cfg_hdr[16] __attribute__((aligned(16)));
static uint8_t usb_cfg_buf[USB_CONFIG_MAX] __attribute__((aligned(16)));
static uint8_t usb_ep0_buf[8] __attribute__((aligned(16)));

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

/*
 * Busy-wait using PIT channel 2 in one-shot mode.  Channel 2 is not used by
 * the system tick (channel 0) or the PC speaker path in this kernel, and
 * the OUT2 status bit lets us observe completion without interrupts.
 */
void usb_bus_delay_us(uint32_t us)
{
    while (us > 0u) {
        uint32_t chunk = us > 50000u ? 50000u : us;
        uint32_t count = (chunk * 1193u) / 1000u;
        uint32_t guard;
        uint8_t port61;

        us -= chunk;
        if (count == 0u)
            count = 1u;
        if (count > 0xFFFFu)
            count = 0xFFFFu;

        port61 = hal_io_inb(0x61);
        /* Speaker off, timer-2 gate low while the count is programmed. */
        hal_io_outb(0x61, (uint8_t)((port61 & 0xFCu)));
        hal_io_outb(0x43, 0xB0u);          /* channel 2, mode 0, binary */
        hal_io_outb(0x42, (uint8_t)(count & 0xFFu));
        hal_io_outb(0x42, (uint8_t)((count >> 8) & 0xFFu));
        hal_io_outb(0x61, (uint8_t)((port61 & 0xFCu) | 0x01u));

        /* Wait for OUT2 to go high (count reached zero).  The guard only
         * protects against a machine without a working channel 2. */
        for (guard = 0; guard < 2000000u; ++guard) {
            if (hal_io_inb(0x61) & 0x20u)
                break;
        }
        hal_io_outb(0x61, port61);
    }
}

static int usb_control(usb_controller_record_t *ctrl, uint8_t addr,
                       bool low_speed, uint8_t ep0_max, uint8_t request_type,
                       uint8_t request, uint16_t value, uint16_t index,
                       void *data, uint16_t length, uint32_t *actual)
{
    usb_setup_t setup;
    uint32_t done = 0;
    int rc;

    if (!ctrl || !ctrl->ops || !ctrl->ops->control)
        return TX_ERR_NODEV;
    setup.bmRequestType = request_type;
    setup.bRequest = request;
    setup.wValue = value;
    setup.wIndex = index;
    setup.wLength = length;
    rc = ctrl->ops->control(ctrl->priv, addr, low_speed, ep0_max, &setup,
                            data, &done);
    if (actual)
        *actual = done;
    return rc;
}

static int usb_get_descriptor(usb_controller_record_t *ctrl, uint8_t addr,
                              bool low_speed, uint8_t ep0_max, uint8_t type,
                              uint8_t index, void *data, uint16_t length,
                              uint32_t *actual)
{
    return usb_control(ctrl, addr, low_speed, ep0_max, 0x80u,
                       USB_REQ_GET_DESCRIPTOR,
                       (uint16_t)(((uint16_t)type << 8) | index),
                       0u, data, length, actual);
}

static int usb_set_address(usb_controller_record_t *ctrl, uint8_t addr,
                           uint8_t ep0_max)
{
    return usb_control(ctrl, 0u, false, ep0_max, 0x00u,
                       USB_REQ_SET_ADDRESS, addr, 0u, NULL, 0u, NULL);
}

static int usb_set_configuration(usb_controller_record_t *ctrl, uint8_t addr,
                                 bool low_speed, uint8_t ep0_max,
                                 uint8_t value)
{
    return usb_control(ctrl, addr, low_speed, ep0_max, 0x00u,
                       USB_REQ_SET_CONFIGURATION, value, 0u, NULL, 0u, NULL);
}

static uint8_t usb_modifier_bits(const usb_hid_endpoint_t *hid)
{
    uint8_t bits = 0;
    if (hid->shift_down)
        bits |= HAL_MOD_SHIFT;
    if (hid->ctrl_down)
        bits |= HAL_MOD_CTRL;
    if (hid->alt_down)
        bits |= HAL_MOD_ALT;
    if (hid->caps_lock)
        bits |= HAL_MOD_CAPS;
    return bits;
}

static void usb_update_modifiers(usb_hid_endpoint_t *hid, uint8_t mods)
{
    hid->modifiers = mods;
    hid->shift_down = (mods & (USB_HID_MOD_LSHIFT | USB_HID_MOD_RSHIFT)) != 0u;
    hid->ctrl_down = (mods & (USB_HID_MOD_LCTRL | USB_HID_MOD_RCTRL)) != 0u;
    hid->alt_down = (mods & (USB_HID_MOD_LALT | USB_HID_MOD_RALT)) != 0u;
}

/* Unshifted and shifted characters for usages 0x04..0x38. */
static const char usb_char_normal[] = {
    'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm',
    'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z',
    '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
    '\r', 0x1B, '\b', '\t', ' ', '-', '=', '[', ']', '\\', '#', ';',
    '\'', '`', ',', '.', '/'
};

static const char usb_char_shifted[] = {
    'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M',
    'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z',
    '!', '@', '#', '$', '%', '^', '&', '*', '(', ')',
    '\r', 0x1B, '\b', '\t', ' ', '_', '+', '{', '}', '|', '~', ':',
    '"', '~', '<', '>', '?'
};

static int usb_hid_find_key(const usb_hid_endpoint_t *hid, uint8_t usage)
{
    uint32_t i;
    for (i = 0; i < USB_HID_KEY_SLOTS; ++i) {
        if (hid->keys[i].used && hid->keys[i].usage == usage)
            return (int)i;
    }
    return -1;
}

static void usb_map_key(usb_hid_endpoint_t *hid, uint8_t usage,
                        uint16_t *key, uint8_t *ch)
{
    bool shift = hid->shift_down != 0u;
    bool ctrl = hid->ctrl_down != 0u;
    bool caps = hid->caps_lock != 0u;

    *key = HAL_KEY_NONE;
    *ch = 0;

    if (usage >= 0x04u && usage <= 0x38u) {
        uint8_t base = (uint8_t)usb_char_normal[usage - 0x04u];
        if (usage <= 0x1Du) {
            if (ctrl)
                *ch = (uint8_t)(base - 'a' + 1);
            else if (shift != caps)
                *ch = (uint8_t)(base - 'a' + 'A');
            else
                *ch = base;
        } else {
            *ch = (uint8_t)(shift ? usb_char_shifted[usage - 0x04u] : base);
        }
        return;
    }

    if (usage >= 0x3Au && usage <= 0x45u) {
        *key = (uint16_t)(HAL_KEY_F1 + (usage - 0x3Au));
        return;
    }

    switch (usage) {
    case 0x49u: *key = HAL_KEY_INSERT;   return;
    case 0x4Au: *key = HAL_KEY_HOME;     return;
    case 0x4Bu: *key = HAL_KEY_PAGEUP;   return;
    case 0x4Cu: *key = HAL_KEY_DELETE;   return;
    case 0x4Du: *key = HAL_KEY_END;      return;
    case 0x4Eu: *key = HAL_KEY_PAGEDOWN; return;
    case 0x4Fu: *key = HAL_KEY_RIGHT;    return;
    case 0x50u: *key = HAL_KEY_LEFT;     return;
    case 0x51u: *key = HAL_KEY_DOWN;     return;
    case 0x52u: *key = HAL_KEY_UP;       return;
    case 0x64u: *ch = (uint8_t)(shift ? '|' : '\\'); return;
    default: break;
    }

    /* Keypad: numbers when Num Lock is on, navigation when it is off. */
    if (usage >= 0x54u && usage <= 0x63u) {
        if (usage == 0x54u) { *ch = '/'; return; }
        if (usage == 0x55u) { *ch = '*'; return; }
        if (usage == 0x56u) { *ch = '-'; return; }
        if (usage == 0x57u) { *ch = '+'; return; }
        if (usage == 0x58u) { *ch = '\r'; return; }
        if (hid->num_lock && !shift) {
            if (usage >= 0x59u && usage <= 0x61u) {
                *ch = (uint8_t)('1' + (usage - 0x59u));
                return;
            }
            if (usage == 0x62u) { *ch = '0'; return; }
            if (usage == 0x63u) { *ch = '.'; return; }
        } else {
            switch (usage) {
            case 0x59u: *key = HAL_KEY_END;      return;
            case 0x5Au: *key = HAL_KEY_DOWN;     return;
            case 0x5Bu: *key = HAL_KEY_PAGEDOWN; return;
            case 0x5Cu: *key = HAL_KEY_LEFT;     return;
            case 0x5Du: *ch = '5';               return;
            case 0x5Eu: *key = HAL_KEY_RIGHT;    return;
            case 0x5Fu: *key = HAL_KEY_HOME;     return;
            case 0x60u: *key = HAL_KEY_UP;       return;
            case 0x61u: *key = HAL_KEY_PAGEUP;   return;
            case 0x62u: *key = HAL_KEY_INSERT;   return;
            case 0x63u: *key = HAL_KEY_DELETE;   return;
            default: break;
            }
        }
    }
}

static void usb_keyboard_report(usb_hid_endpoint_t *hid, const uint8_t *report,
                                uint32_t length)
{
    uint8_t keys[USB_HID_KEY_SLOTS];
    uint32_t i;
    uint32_t j;
    bool rollover = false;

    if (length < 1u)
        return;
    usb_update_modifiers(hid, report[0]);
    if (length < 8u)
        return;

    for (i = 0; i < USB_HID_KEY_SLOTS; ++i) {
        keys[i] = report[2u + i];
        if (keys[i] == USB_HID_ROLLOVER)
            rollover = true;
    }
    if (rollover)
        return;                            /* keep the previous key state */

    /* Toggle locks on the press edge only; a held key stays in the slot. */
    for (i = 0; i < USB_HID_KEY_SLOTS; ++i) {
        uint8_t usage = keys[i];
        if (usage == 0u || usage >= 0xE0u)
            continue;
        if (usb_hid_find_key(hid, usage) >= 0)
            continue;
        if (usage == USB_HID_USAGE_CAPS)
            hid->caps_lock = (uint8_t)!hid->caps_lock;
        else if (usage == USB_HID_USAGE_NUM)
            hid->num_lock = (uint8_t)!hid->num_lock;
    }

    /* Release keys that disappeared from the report. */
    for (i = 0; i < USB_HID_KEY_SLOTS; ++i) {
        bool present = false;
        if (!hid->keys[i].used)
            continue;
        for (j = 0; j < USB_HID_KEY_SLOTS; ++j) {
            if (keys[j] == hid->keys[i].usage) {
                present = true;
                break;
            }
        }
        if (present)
            continue;
        if (hid->keys[i].key != HAL_KEY_NONE || hid->keys[i].ch != 0u)
            hal_input_push_key_ex(hid->keys[i].key, hid->keys[i].ch,
                                  usb_modifier_bits(hid), false);
        hid->keys[i].used = 0u;
    }

    /* Add newly pressed keys. */
    for (j = 0; j < USB_HID_KEY_SLOTS; ++j) {
        uint8_t usage = keys[j];
        uint16_t key;
        uint8_t ch;
        int slot = -1;

        if (usage == 0u || usage >= 0xE0u)
            continue;
        if (usb_hid_find_key(hid, usage) >= 0)
            continue;
        for (i = 0; i < USB_HID_KEY_SLOTS; ++i) {
            if (!hid->keys[i].used) {
                slot = (int)i;
                break;
            }
        }
        if (slot < 0)
            continue;
        usb_map_key(hid, usage, &key, &ch);
        hid->keys[slot].usage = usage;
        hid->keys[slot].key = key;
        hid->keys[slot].ch = ch;
        hid->keys[slot].used = 1u;
        if (key != HAL_KEY_NONE || ch != 0u)
            hal_input_push_key_ex(key, ch, usb_modifier_bits(hid), true);
    }
}

static void usb_mouse_report(usb_hid_endpoint_t *hid, const uint8_t *report,
                             uint32_t length)
{
    uint8_t buttons;
    int16_t dx;
    int16_t dy;

    if (length < 3u)
        return;
    buttons = (uint8_t)(report[0] & 0x07u);
    dx = (int16_t)(int8_t)report[1];
    dy = (int16_t)(int8_t)report[2];
    if (dx == 0 && dy == 0 && buttons == hid->buttons)
        return;
    hid->buttons = buttons;
    /* HID Y is already positive-down, matching the HAL pointer convention. */
    hal_input_push_pointer(dx, dy, buttons);
}

static void usb_hid_poll(void *ctx)
{
    uint32_t i;

    TX_UNUSED_VAR(ctx);
    for (i = 0; i < hid_count; ++i) {
        usb_hid_endpoint_t *hid = &hid_endpoints[i];
        uint32_t length = 0;
        int rc;

        if (!hid->used || !hid->ctrl || !hid->ctrl->ops)
            continue;
        rc = hid->ctrl->ops->intr_poll(hid->ctrl->priv, hid->handle, &length);
        if (rc != 1)
            continue;
        if (hid->protocol == USB_HID_PROTOCOL_KB)
            usb_keyboard_report(hid, hid->buffer, length);
        else
            usb_mouse_report(hid, hid->buffer, length);
    }
}

static int usb_hid_add(usb_controller_record_t *ctrl, uint8_t addr,
                       bool low_speed, uint8_t ep, uint16_t mps,
                       uint8_t protocol)
{
    usb_hid_endpoint_t *hid;
    uint8_t xfer_len = 0;
    int handle = -1;
    int rc;

    if (!ctrl || !ctrl->ops || hid_count >= USB_HID_MAX_ENDPOINTS)
        return TX_ERR_FULL;
    if (mps == 0u || mps > 8u)
        mps = 8u;                    /* boot reports are at most 8 bytes */
    hid = &hid_endpoints[hid_count];
    kmemset(hid, 0, sizeof(*hid));
    hid->ctrl = ctrl;
    hid->addr = addr;
    hid->ep = ep;
    hid->protocol = protocol;
    hid->low_speed = low_speed ? 1u : 0u;
    rc = ctrl->ops->intr_open(ctrl->priv, addr, low_speed, ep, mps,
                              hid->buffer, &xfer_len, &handle);
    if (rc != TX_OK)
        return rc;
    hid->handle = handle;
    hid->len = xfer_len;
    hid->used = 1u;
    ++hid_count;
    return TX_OK;
}

static void usb_hid_configure_interface(usb_controller_record_t *ctrl,
                                        uint8_t addr, bool low_speed,
                                        uint8_t ep0_max,
                                        const usb_interface_desc_t *iface,
                                        uint8_t ep, uint16_t mps)
{
    int rc;

    /* Best effort: some devices accept only one of these, and a few are
     * already in boot protocol. */
    rc = usb_control(ctrl, addr, low_speed, ep0_max, 0x21u,
                     USB_REQ_SET_PROTOCOL, 0u, iface->bInterfaceNumber,
                     NULL, 0u, NULL);
    if (rc != TX_OK)
        klog("usb", "SET_PROTOCOL failed (%s)", tx_strerror(rc));
    rc = usb_control(ctrl, addr, low_speed, ep0_max, 0x21u,
                     USB_REQ_SET_IDLE, 0u, iface->bInterfaceNumber,
                     NULL, 0u, NULL);
    if (rc != TX_OK)
        klog("usb", "SET_IDLE failed (%s)", tx_strerror(rc));

    rc = usb_hid_add(ctrl, addr, low_speed, ep, mps, iface->bInterfaceProtocol);
    if (rc != TX_OK) {
        klog("usb", "HID endpoint %02X open failed (%s)", ep,
             tx_strerror(rc));
        return;
    }
    klog("usb", "HID %s on address %u endpoint %02X",
         iface->bInterfaceProtocol == USB_HID_PROTOCOL_KB ? "keyboard"
                                                         : "mouse",
         addr, ep);
}

static int usb_enumerate_port(usb_controller_record_t *ctrl, uint8_t port)
{
    bool connected = false;
    bool low_speed = false;
    uint8_t addr;
    uint8_t ep0_max = 8u;
    uint8_t config_value;
    uint32_t total;
    uint32_t actual = 0u;
    uint32_t offset;
    usb_interface_desc_t current;
    bool have_interface = false;
    bool interface_done = false;
    int rc;

    rc = ctrl->ops->port_reset(ctrl->priv, port, &connected, &low_speed);
    if (rc != TX_OK || !connected)
        return rc != TX_OK ? rc : TX_ERR_NODEV;

    addr = ctrl->next_addr;
    if (addr == 0u || addr > 0x7Fu)
        return TX_ERR_FULL;

    /* First 8 bytes of the device descriptor give bMaxPacketSize0. */
    kmemset(usb_ep0_buf, 0, sizeof(usb_ep0_buf));
    rc = usb_get_descriptor(ctrl, 0u, low_speed, 8u, USB_DESC_DEVICE, 0u,
                            usb_ep0_buf, 8u, &actual);
    if (rc != TX_OK || actual < 8u)
        return rc != TX_OK ? rc : TX_ERR_IO;
    ep0_max = usb_ep0_buf[7];
    if (ep0_max != 8u && ep0_max != 16u && ep0_max != 32u &&
        ep0_max != 64u)
        ep0_max = 8u;

    ctrl->next_addr = (uint8_t)(addr + 1u);
    rc = usb_set_address(ctrl, addr, ep0_max);
    if (rc != TX_OK)
        return rc;
    usb_bus_delay_us(2000u);

    /* Full device descriptor at the new address. */
    kmemset(&usb_dev_desc, 0, sizeof(usb_dev_desc));
    rc = usb_get_descriptor(ctrl, addr, low_speed, ep0_max, USB_DESC_DEVICE,
                            0u, &usb_dev_desc, sizeof(usb_dev_desc), &actual);
    if (rc != TX_OK || actual < 8u)
        return rc != TX_OK ? rc : TX_ERR_IO;

    /* Configuration descriptor header gives wTotalLength. */
    kmemset(usb_cfg_hdr, 0, sizeof(usb_cfg_hdr));
    rc = usb_get_descriptor(ctrl, addr, low_speed, ep0_max, USB_DESC_CONFIG,
                            0u, usb_cfg_hdr, 9u, &actual);
    if (rc != TX_OK || actual < 9u)
        return rc != TX_OK ? rc : TX_ERR_IO;
    total = (uint32_t)usb_cfg_hdr[2] | ((uint32_t)usb_cfg_hdr[3] << 8);
    if (total < 9u)
        return TX_ERR_IO;
    if (total > USB_CONFIG_MAX)
        total = USB_CONFIG_MAX;

    kmemset(usb_cfg_buf, 0, sizeof(usb_cfg_buf));
    rc = usb_get_descriptor(ctrl, addr, low_speed, ep0_max, USB_DESC_CONFIG,
                            0u, usb_cfg_buf, (uint16_t)total, &actual);
    if (rc != TX_OK || actual < 9u)
        return rc != TX_OK ? rc : TX_ERR_IO;
    if (actual < total)
        total = actual;

    config_value = usb_cfg_buf[5];
    if (config_value == 0u)
        config_value = 1u;
    rc = usb_set_configuration(ctrl, addr, low_speed, ep0_max, config_value);
    if (rc != TX_OK)
        return rc;
    usb_bus_delay_us(2000u);

    /* Walk the configuration descriptors and configure every boot HID
     * interface that has an interrupt IN endpoint. */
    offset = 0u;
    while (offset + 2u <= total) {
        const uint8_t *desc = &usb_cfg_buf[offset];
        uint8_t length = desc[0];
        uint8_t type = desc[1];

        if (length < 2u || offset + length > total)
            break;
        if (type == USB_DESC_INTERFACE && length >= 9u) {
            kmemset(&current, 0, sizeof(current));
            kmemcpy(&current, desc, sizeof(current));
            have_interface = (current.bInterfaceClass == USB_HID_CLASS &&
                              current.bInterfaceSubClass ==
                                  USB_HID_BOOT_SUBCLASS &&
                              (current.bInterfaceProtocol ==
                                   USB_HID_PROTOCOL_KB ||
                               current.bInterfaceProtocol ==
                                   USB_HID_PROTOCOL_MOUSE));
            interface_done = false;
        } else if (type == USB_DESC_ENDPOINT && length >= 7u &&
                   have_interface && !interface_done) {
            uint8_t ep_addr = desc[2];
            uint8_t attributes = desc[3];
            uint16_t mps = (uint16_t)(desc[4] | ((uint16_t)desc[5] << 8));

            if ((ep_addr & USB_EP_IN) != 0u &&
                (attributes & USB_EP_TYPE_MASK) == USB_EP_TYPE_INTR) {
                usb_hid_configure_interface(ctrl, addr, low_speed, ep0_max,
                                            &current, ep_addr,
                                            (uint16_t)(mps & 0x07FFu));
                interface_done = true;
            }
        }
        offset += length;
    }

    return TX_OK;
}

static void usb_start_controller(usb_controller_record_t *ctrl)
{
    uint8_t ports;
    uint8_t port;
    int rc;

    if (!ctrl || !ctrl->ops)
        return;
    rc = ctrl->ops->init(&ctrl->priv, &ctrl->pci);
    if (rc != TX_OK) {
        klog("usb", "%s init failed (%s)", ctrl->ops->name,
             tx_strerror(rc));
        return;
    }
    ctrl->started = 1u;
    ctrl->next_addr = 1u;
    ports = ctrl->ops->port_count(ctrl->priv);
    ctrl->port_count = ports;
    klog("usb", "%s ready, %u port(s)", ctrl->ops->name, ports);
    for (port = 0u; port < ports; ++port) {
        bool connected = false;
        bool low_speed = false;

        if (ctrl->ops->port_connect(ctrl->priv, port, &connected,
                                    &low_speed) != TX_OK || !connected)
            continue;
        rc = usb_enumerate_port(ctrl, port);
        if (rc != TX_OK)
            klog("usb", "%s port %u: %s", ctrl->ops->name, port,
                 tx_strerror(rc));
    }
}

static bool visit_pci(const hal_pci_device_t *dev, void *ctx)
{
    usb_controller_record_t *record;

    TX_UNUSED_VAR(ctx);
    if (!dev)
        return false;
    if (dev->class_code != 0x0Cu || dev->subclass != 0x03u)
        return true;
    if (controller_count >= USB_MAX_CONTROLLERS)
        return false;

    record = &controllers[controller_count];
    kmemset(record, 0, sizeof(*record));
    record->kind = classify(dev->prog_if);
    record->pci = *dev;
    ++controller_count;

    switch (record->kind) {
    case USB_CONTROLLER_UHCI:
        record->ops = &usb_uhci_ops;
        break;
    case USB_CONTROLLER_OHCI:
        record->ops = &usb_ohci_ops;
        break;
    default:
        record->ops = NULL;
        break;
    }
    return true;
}

int usb_init(void)
{
    uint32_t i;
    int rc;

    controller_count = 0u;
    hid_count = 0u;
    hid_hook_added = false;
    kmemset(controllers, 0, sizeof(controllers));
    kmemset(hid_endpoints, 0, sizeof(hid_endpoints));

    (void)hal_pci_enumerate(visit_pci, NULL);
    if (controller_count == 0u) {
        klog("usb", "No PCI USB host controller found");
        return TX_ERR_NODEV;
    }

    for (i = 0; i < controller_count; ++i) {
        usb_controller_record_t *ctrl = &controllers[i];
        if (!ctrl->ops) {
            klog("usb", "%s controller not driven",
                 ctrl->kind == USB_CONTROLLER_EHCI ? "EHCI" :
                 ctrl->kind == USB_CONTROLLER_XHCI ? "xHCI" : "unknown");
            continue;
        }
        usb_start_controller(ctrl);
    }

    if (hid_count == 0u) {
        klog("usb", "%u controller(s), no boot HID device", controller_count);
        return TX_OK;
    }

    rc = hal_timer_add_hook(usb_hid_poll, NULL);
    if (rc == TX_OK) {
        hid_hook_added = true;
        klog("usb", "%u HID endpoint(s) active", hid_count);
    } else {
        klog("usb", "timer hook registration failed (%s)", tx_strerror(rc));
    }
    return TX_OK;
}

uint32_t usb_controller_count(void)
{
    return controller_count;
}

usb_controller_kind_t usb_controller_kind(uint32_t index)
{
    return index < controller_count ? controllers[index].kind
                                    : USB_CONTROLLER_NONE;
}

bool usb_hid_available(void)
{
    return hid_count > 0u && hid_hook_added;
}
