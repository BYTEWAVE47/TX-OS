/*
 * TX/OS - boot/multiboot.h
 * Minimal Multiboot 1 definitions used by the TX/OS boot path.
 *
 * Multiboot 1 is used deliberately: it is understood by GRUB Legacy,
 * GRUB 2, and most small custom loaders.  The kernel entry is ordinary
 * 32-bit protected-mode code, so a future custom stage-1 can use the same
 * contract.
 */
#ifndef TXOS_BOOT_MULTIBOOT_H
#define TXOS_BOOT_MULTIBOOT_H

#include "types.h"

#define MULTIBOOT_BOOTLOADER_MAGIC  0x2BADB002u
#define MULTIBOOT_HEADER_MAGIC      0x1BADB002u
#define MULTIBOOT_HEADER_FLAGS      0x00000003u
#define MULTIBOOT_HEADER_CHECKSUM   (-(MULTIBOOT_HEADER_MAGIC + MULTIBOOT_HEADER_FLAGS))

/* multiboot_info_t flags we care about. */
#define MB_INFO_MEMORY      0x00000001u
#define MB_INFO_BOOTDEV     0x00000002u
#define MB_INFO_CMDLINE     0x00000004u
#define MB_INFO_MODS        0x00000008u
#define MB_INFO_AOUT_SYMS   0x00000010u
#define MB_INFO_ELF_SHDR    0x00000020u
#define MB_INFO_MMAP        0x00000040u
#define MB_INFO_DRIVES      0x00000080u
#define MB_INFO_CONFIG      0x00000100u
#define MB_INFO_LOADER      0x00000200u
#define MB_INFO_APM         0x00000400u
#define MB_INFO_VBE         0x00000800u
#define MB_INFO_FRAMEBUFFER 0x00001000u

#define MB_MEMORY_AVAILABLE 1u
#define MB_MEMORY_RESERVED  2u
#define MB_MEMORY_ACPI      3u
#define MB_MEMORY_NVS       4u
#define MB_MEMORY_BADRAM    5u

/* Only the leading, architecture-independent part of the structure is
 * declared.  Later fields belong to the Multiboot video extensions and are
 * deliberately left to the VESA work item. */
typedef struct TX_PACKED multiboot_info {
    uint32_t flags;
    uint32_t mem_lower;
    uint32_t mem_upper;
    uint32_t boot_device;
    uint32_t cmdline;
    uint32_t mods_count;
    uint32_t mods_addr;
    uint32_t syms[4];
    uint32_t mmap_length;
    uint32_t mmap_addr;
    uint32_t drives_length;
    uint32_t drives_addr;
    uint32_t config_table;
    uint32_t boot_loader_name;
    uint32_t apm_table;
} multiboot_info_t;

typedef struct TX_PACKED multiboot_mmap_entry {
    uint32_t size;
    uint64_t addr;
    uint64_t len;
    uint32_t type;
} multiboot_mmap_entry_t;

typedef struct TX_PACKED multiboot_module {
    uint32_t mod_start;
    uint32_t mod_end;
    uint32_t cmdline;
    uint32_t pad;
} multiboot_module_t;

#endif /* TXOS_BOOT_MULTIBOOT_H */
