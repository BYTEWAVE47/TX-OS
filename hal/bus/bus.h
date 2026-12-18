/*
 * TX/OS - hal/bus/bus.h / pci.h
 * PCI configuration-space access and bus enumeration.
 */
#ifndef TXOS_HAL_BUS_PCI_H
#define TXOS_HAL_BUS_PCI_H

#include "types.h"
#include "error.h"

#define HAL_PCI_MAX_DEVICES 32u
#define HAL_PCI_VENDOR_NONE 0xFFFFu

typedef struct hal_pci_device {
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  function;
    uint8_t  header_type;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t  class_code;
    uint8_t  subclass;
    uint8_t  prog_if;
    uint8_t  revision;
} hal_pci_device_t;

typedef bool (*hal_pci_visit_fn)(const hal_pci_device_t *dev, void *ctx);

int  hal_pci_init(void);
uint32_t hal_pci_count(void);
const hal_pci_device_t *hal_pci_get(uint32_t index);

uint32_t hal_pci_read32(uint8_t bus, uint8_t slot, uint8_t function,
                        uint8_t offset);
uint16_t hal_pci_read16(uint8_t bus, uint8_t slot, uint8_t function,
                        uint8_t offset);
uint8_t  hal_pci_read8(uint8_t bus, uint8_t slot, uint8_t function,
                       uint8_t offset);
void     hal_pci_write32(uint8_t bus, uint8_t slot, uint8_t function,
                         uint8_t offset, uint32_t value);
void     hal_pci_write16(uint8_t bus, uint8_t slot, uint8_t function,
                         uint8_t offset, uint16_t value);

int  hal_pci_find_class(uint8_t class_code, uint8_t subclass,
                        hal_pci_device_t *out);
int  hal_pci_find_device(uint16_t vendor, uint16_t device,
                         hal_pci_device_t *out);
int  hal_pci_enumerate(hal_pci_visit_fn visitor, void *ctx);

int  hal_pci_enable_bus_master(const hal_pci_device_t *dev);
int  hal_pci_bar(const hal_pci_device_t *dev, uint8_t bar_index,
                 uint32_t *address, uint32_t *size, bool *is_io);

#endif /* TXOS_HAL_BUS_PCI_H */
