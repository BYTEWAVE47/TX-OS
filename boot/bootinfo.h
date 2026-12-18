/*
 * TX/OS - boot/bootinfo.h
 * Bootloader-independent snapshot handed from the Multiboot glue to the
 * HAL and the rest of the kernel.  Everything in here is copied out of the
 * bootloader's structures before firmware-owned memory is reused.
 */
#ifndef TXOS_BOOT_BOOTINFO_H
#define TXOS_BOOT_BOOTINFO_H

#include "types.h"
#include "error.h"

#define BOOT_MAX_MEMORY_REGIONS 48u
#define BOOT_MAX_MODULES        8u

typedef struct boot_memory_region {
    uint32_t base;       /* physical address; regions above 4 GiB are clipped */
    uint32_t length;
    uint32_t type;       /* MB_MEMORY_* */
} boot_memory_region_t;

typedef struct boot_module {
    uint32_t start;
    uint32_t end;
    char     name[64];
} boot_module_t;

typedef struct boot_info {
    bool     valid;
    bool     have_memory_map;
    uint32_t memory_lower_kb;
    uint32_t memory_upper_kb;
    uint32_t total_usable_bytes;
    uint32_t boot_device;

    boot_memory_region_t regions[BOOT_MAX_MEMORY_REGIONS];
    uint32_t region_count;

    boot_module_t modules[BOOT_MAX_MODULES];
    uint32_t module_count;

    char     cmdline[128];
    char     loader_name[64];

    /* Copy of the Multiboot info structure itself, kept for diagnostics.
     * Pointers inside it are only valid during early boot. */
    uint32_t mbi_phys;
    uint32_t mb_info_flags;
} boot_info_t;

extern boot_info_t g_boot_info;

/* Validate the Multiboot hand-off and make a private copy.  Returns
 * TX_ERR_INVAL if the magic or pointer is unusable. */
tx_status_t boot_info_init(uint32_t magic, uint32_t mbi_phys);

/* Returns true when [addr, addr+len) intersects a Multiboot module. */
bool boot_address_in_module(uint32_t addr, uint32_t len);

#endif /* TXOS_BOOT_BOOTINFO_H */
