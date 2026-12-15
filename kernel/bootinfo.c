/*
 * TX/OS - kernel/bootinfo.c
 * Multiboot 1 hand-off validation and private boot snapshot.
 */
#include "boot/bootinfo.h"
#include "boot/multiboot.h"
#include "error.h"
#include "kstring.h"

boot_info_t g_boot_info;

static void copy_physical_string(char *dst, size_t capacity, uint32_t addr)
{
    const char *src = (const char *)addr;
    size_t n = 0;

    if (!addr || !capacity)
        return;
    while (n + 1 < capacity && src[n]) {
        dst[n] = src[n];
        ++n;
    }
    dst[n] = 0;
}

static void copy_module_name(char *dst, size_t capacity, uint32_t cmdline)
{
    size_t n;
    if (!cmdline) {
        kstrcpy(dst, "(unnamed)");
        return;
    }
    copy_physical_string(dst, capacity, cmdline);
    n = kstrlen(dst);
    /* Use only the final path component as a display name. */
    {
        size_t i;
        const char *base = dst;
        for (i = 0; i < n; ++i) {
            if (dst[i] == '/' || dst[i] == '\\')
                base = &dst[i + 1];
        }
        if (base != dst)
            kmemmove(dst, base, kstrlen(base) + 1);
    }
}

static void add_memory_region(uint32_t base, uint32_t length, uint32_t type)
{
    boot_memory_region_t *r;
    uint32_t end;

    if (length == 0 || g_boot_info.region_count >= BOOT_MAX_MEMORY_REGIONS)
        return;
    end = base + length;
    if (end < base)                       /* overflow: clip at 4 GiB */
        length = 0xFFFFFFFFu - base;
    if (length == 0)
        return;

    r = &g_boot_info.regions[g_boot_info.region_count++];
    r->base = base;
    r->length = length;
    r->type = type;

    if (type == MB_MEMORY_AVAILABLE) {
        uint32_t old = g_boot_info.total_usable_bytes;
        if (g_boot_info.total_usable_bytes + length < old)
            g_boot_info.total_usable_bytes = 0xFFFFFFFFu;
        else
            g_boot_info.total_usable_bytes += length;
    }
}

static void parse_mmap(const multiboot_info_t *mbi)
{
    uint32_t cursor = mbi->mmap_addr;
    uint32_t end = mbi->mmap_addr + mbi->mmap_length;
    uint32_t guard = 0;

    if (!mbi->mmap_addr || !mbi->mmap_length)
        return;
    if (end < mbi->mmap_addr)
        end = 0xFFFFFFFFu;

    while (cursor < end && guard++ < 512u) {
        const multiboot_mmap_entry_t *entry =
            (const multiboot_mmap_entry_t *)cursor;
        uint32_t step;
        uint64_t addr64 = entry->addr;
        uint64_t len64 = entry->len;
        uint32_t base = (uint32_t)addr64;
        uint32_t length = (uint32_t)len64;
        uint32_t high_addr = (uint32_t)(addr64 >> 32);
        uint32_t high_len = (uint32_t)(len64 >> 32);

        step = entry->size + sizeof(entry->size);
        if (step < sizeof(*entry) || step > 0x10000u)
            break;

        if (high_addr == 0 && length != 0) {
            if (high_len != 0)
                length = 0xFFFFFFFFu - base;
            add_memory_region(base, length, entry->type);
        }
        cursor += step;
    }
    g_boot_info.have_memory_map = g_boot_info.region_count != 0;
}

tx_status_t boot_info_init(uint32_t magic, uint32_t mbi_phys)
{
    const multiboot_info_t *mbi;
    uint32_t i;

    kmemset(&g_boot_info, 0, sizeof(g_boot_info));
    g_boot_info.mbi_phys = mbi_phys;
    g_boot_info.boot_device = 0xFFFFFFFFu;

    if (magic != MULTIBOOT_BOOTLOADER_MAGIC) {
        return TX_ERR_INVAL;
    }
    if (mbi_phys == 0) {
        g_boot_info.valid = false;
        return TX_ERR_INVAL;
    }

    mbi = (const multiboot_info_t *)mbi_phys;
    g_boot_info.mb_info_flags = mbi->flags;
    g_boot_info.memory_lower_kb = mbi->mem_lower;
    g_boot_info.memory_upper_kb = mbi->mem_upper;

    if (mbi->flags & MB_INFO_CMDLINE)
        copy_physical_string(g_boot_info.cmdline,
                             sizeof(g_boot_info.cmdline), mbi->cmdline);
    if (mbi->flags & MB_INFO_LOADER)
        copy_physical_string(g_boot_info.loader_name,
                             sizeof(g_boot_info.loader_name),
                             mbi->boot_loader_name);
    if (mbi->flags & MB_INFO_BOOTDEV)
        g_boot_info.boot_device = mbi->boot_device;

    if (mbi->flags & MB_INFO_MMAP) {
        parse_mmap(mbi);
    }

    if (!g_boot_info.have_memory_map && (mbi->flags & MB_INFO_MEMORY)) {
        /* Conservative fallback: conventional memory and upper memory. */
        add_memory_region(0, mbi->mem_lower * 1024u, MB_MEMORY_AVAILABLE);
        if (mbi->mem_upper)
            add_memory_region(0x100000u, mbi->mem_upper * 1024u,
                              MB_MEMORY_AVAILABLE);
        g_boot_info.have_memory_map = true;
    }

    if (mbi->flags & MB_INFO_MODS) {
        const multiboot_module_t *mods =
            (const multiboot_module_t *)mbi->mods_addr;
        uint32_t count = mbi->mods_count;
        if (count > BOOT_MAX_MODULES)
            count = BOOT_MAX_MODULES;
        for (i = 0; i < count; ++i) {
            boot_module_t *m = &g_boot_info.modules[i];
            if (mods[i].mod_end <= mods[i].mod_start)
                continue;
            m->start = mods[i].mod_start;
            m->end = mods[i].mod_end;
            copy_module_name(m->name, sizeof(m->name), mods[i].cmdline);
            ++g_boot_info.module_count;
        }
    }

    g_boot_info.valid = true;
    return TX_OK;
}

bool boot_address_in_module(uint32_t addr, uint32_t len)
{
    uint32_t i;
    uint32_t end = addr + len;
    if (end < addr)
        end = 0xFFFFFFFFu;
    for (i = 0; i < g_boot_info.module_count; ++i) {
        const boot_module_t *m = &g_boot_info.modules[i];
        if (addr < m->end && end > m->start)
            return true;
    }
    return false;
}
