/*
 * TX/OS - hal/bus/pci.c
 * PCI mechanism #1 access and a small enumerator.
 *
 * PCI is optional on a 386; absence is not an error.  USB and modern audio
 * drivers rely on it, while VGA text/keyboard/ATA still work without it.
 */
#include "hal/bus/bus.h"
#include "hal/cpu/cpu.h"
#include "kstring.h"

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC

static hal_pci_device_t devices[HAL_PCI_MAX_DEVICES];
static uint32_t device_count;

static uint32_t pci_address(uint8_t bus, uint8_t slot, uint8_t function,
                            uint8_t offset)
{
    return 0x80000000u |
           ((uint32_t)bus << 16) |
           ((uint32_t)slot << 11) |
           ((uint32_t)function << 8) |
           ((uint32_t)offset & 0xFCu);
}

uint32_t hal_pci_read32(uint8_t bus, uint8_t slot, uint8_t function,
                        uint8_t offset)
{
    hal_io_outl(PCI_CONFIG_ADDRESS,
                pci_address(bus, slot, function, offset));
    return hal_io_inl(PCI_CONFIG_DATA);
}

uint16_t hal_pci_read16(uint8_t bus, uint8_t slot, uint8_t function,
                        uint8_t offset)
{
    uint32_t v = hal_pci_read32(bus, slot, function, offset);
    return (uint16_t)(v >> ((offset & 2u) * 8u));
}

uint8_t hal_pci_read8(uint8_t bus, uint8_t slot, uint8_t function,
                      uint8_t offset)
{
    uint32_t v = hal_pci_read32(bus, slot, function, offset);
    return (uint8_t)(v >> ((offset & 3u) * 8u));
}

void hal_pci_write32(uint8_t bus, uint8_t slot, uint8_t function,
                     uint8_t offset, uint32_t value)
{
    hal_io_outl(PCI_CONFIG_ADDRESS,
                pci_address(bus, slot, function, offset));
    hal_io_outl(PCI_CONFIG_DATA, value);
}

void hal_pci_write16(uint8_t bus, uint8_t slot, uint8_t function,
                     uint8_t offset, uint16_t value)
{
    uint32_t shift = (uint32_t)(offset & 2u) * 8u;
    uint32_t old = hal_pci_read32(bus, slot, function, offset);
    old &= ~(0xFFFFu << shift);
    old |= (uint32_t)value << shift;
    hal_pci_write32(bus, slot, function, offset, old);
}

static void store_device(const hal_pci_device_t *dev)
{
    if (device_count < HAL_PCI_MAX_DEVICES)
        devices[device_count++] = *dev;
}

static void probe_function(uint8_t bus, uint8_t slot, uint8_t function,
                           hal_pci_device_t *out)
{
    uint32_t id = hal_pci_read32(bus, slot, function, 0x00);
    uint32_t class_rev;
    uint32_t header;

    if ((uint16_t)id == HAL_PCI_VENDOR_NONE) {
        out->vendor_id = HAL_PCI_VENDOR_NONE;
        return;
    }
    out->bus = bus;
    out->slot = slot;
    out->function = function;
    out->vendor_id = (uint16_t)(id & 0xFFFFu);
    out->device_id = (uint16_t)(id >> 16);

    class_rev = hal_pci_read32(bus, slot, function, 0x08);
    out->revision = (uint8_t)(class_rev & 0xFFu);
    out->prog_if = (uint8_t)((class_rev >> 8) & 0xFFu);
    out->subclass = (uint8_t)((class_rev >> 16) & 0xFFu);
    out->class_code = (uint8_t)((class_rev >> 24) & 0xFFu);

    header = hal_pci_read32(bus, slot, function, 0x0C);
    out->header_type = (uint8_t)((header >> 16) & 0xFFu);
}

int hal_pci_init(void)
{
    uint32_t bus;
    uint32_t slot;

    device_count = 0;
    kmemset(devices, 0, sizeof(devices));

    bus = 0;
    while (bus < 256u) {
        slot = 0;
        while (slot < 32u) {
            hal_pci_device_t dev;
            uint8_t function;
            uint8_t functions = 1;

            kmemset(&dev, 0, sizeof(dev));
            probe_function((uint8_t)bus, (uint8_t)slot, 0, &dev);
            if (dev.vendor_id != HAL_PCI_VENDOR_NONE) {
                if (dev.header_type & 0x80u)
                    functions = 8;
                store_device(&dev);
                for (function = 1; function < functions; ++function) {
                    hal_pci_device_t fn_dev;
                    kmemset(&fn_dev, 0, sizeof(fn_dev));
                    probe_function((uint8_t)bus, (uint8_t)slot, function,
                                   &fn_dev);
                    if (fn_dev.vendor_id != HAL_PCI_VENDOR_NONE)
                        store_device(&fn_dev);
                }
            }
            ++slot;
        }
        ++bus;
    }
    return device_count ? TX_OK : TX_ERR_NODEV;
}

uint32_t hal_pci_count(void) { return device_count; }

const hal_pci_device_t *hal_pci_get(uint32_t index)
{
    return index < device_count ? &devices[index] : NULL;
}

int hal_pci_find_class(uint8_t class_code, uint8_t subclass,
                       hal_pci_device_t *out)
{
    uint32_t i;
    if (!out)
        return TX_ERR_INVAL;
    for (i = 0; i < device_count; ++i) {
        if (devices[i].class_code == class_code &&
            devices[i].subclass == subclass) {
            *out = devices[i];
            return TX_OK;
        }
    }
    return TX_ERR_NOENT;
}

int hal_pci_find_device(uint16_t vendor, uint16_t device,
                        hal_pci_device_t *out)
{
    uint32_t i;
    if (!out)
        return TX_ERR_INVAL;
    for (i = 0; i < device_count; ++i) {
        if (devices[i].vendor_id == vendor && devices[i].device_id == device) {
            *out = devices[i];
            return TX_OK;
        }
    }
    return TX_ERR_NOENT;
}

int hal_pci_enumerate(hal_pci_visit_fn visitor, void *ctx)
{
    uint32_t i;
    if (!visitor)
        return TX_ERR_INVAL;
    for (i = 0; i < device_count; ++i) {
        if (!visitor(&devices[i], ctx))
            break;
    }
    return TX_OK;
}

int hal_pci_enable_bus_master(const hal_pci_device_t *dev)
{
    uint16_t command;
    if (!dev)
        return TX_ERR_INVAL;
    command = hal_pci_read16(dev->bus, dev->slot, dev->function, 0x04);
    command |= 0x0007u;           /* I/O, memory, bus master */
    hal_pci_write16(dev->bus, dev->slot, dev->function, 0x04, command);
    return TX_OK;
}

int hal_pci_bar(const hal_pci_device_t *dev, uint8_t bar_index,
                uint32_t *address, uint32_t *size, bool *is_io)
{
    uint8_t offset;
    uint32_t original;
    uint32_t masked;
    uint32_t io;

    if (!dev || !address || bar_index > 5)
        return TX_ERR_INVAL;
    offset = (uint8_t)(0x10u + bar_index * 4u);
    original = hal_pci_read32(dev->bus, dev->slot, dev->function, offset);
    io = original & 0x01u;

    hal_pci_write32(dev->bus, dev->slot, dev->function, offset,
                    0xFFFFFFFFu);
    masked = hal_pci_read32(dev->bus, dev->slot, dev->function, offset);
    hal_pci_write32(dev->bus, dev->slot, dev->function, offset, original);

    if (masked == 0 || masked == 0xFFFFFFFFu)
        return TX_ERR_UNSUPPORTED;

    if (io) {
        *address = original & 0xFFFFFFFCu;
        *size = (~(masked & 0xFFFFFFFCu)) + 1u;
    } else {
        *address = original & 0xFFFFFFF0u;
        *size = (~(masked & 0xFFFFFFF0u)) + 1u;
    }
    if (is_io)
        *is_io = io != 0;
    return TX_OK;
}
