/*
 * TX/OS - hal/mem/mem.c
 * Bounded bump heap over the boot memory map.
 */
#include "hal/mem/mem.h"
#include "boot/multiboot.h"
#include "error.h"
#include "kstring.h"

#define ALLOC_MAGIC 0x54584D45u
#define HEAP_MAX_BYTES (4u * 1024u * 1024u)

typedef struct allocation_header {
    uint32_t magic;
    uint32_t size;
} allocation_header_t;

static hal_mem_stats_t stats;
static uint32_t heap_current;
static bool heap_ready;

static bool ranges_overlap(uint32_t a, uint32_t alen,
                           uint32_t b, uint32_t blen)
{
    uint32_t aend = a + alen;
    uint32_t bend = b + blen;
    if (aend < a) aend = 0xFFFFFFFFu;
    if (bend < b) bend = 0xFFFFFFFFu;
    return a < bend && b < aend;
}

static uint32_t first_reserved_after(const boot_info_t *boot, uint32_t addr,
                                     uint32_t limit)
{
    uint32_t i;
    uint32_t result = limit;

    if (boot->mbi_phys >= addr && boot->mbi_phys < result)
        result = boot->mbi_phys;
    for (i = 0; i < boot->module_count; ++i) {
        uint32_t start = boot->modules[i].start;
        if (start >= addr && start < result)
            result = start;
    }
    return result;
}

int hal_mem_init(const boot_info_t *boot, uint32_t kernel_start,
                 uint32_t kernel_end)
{
    uint32_t i;
    uint32_t heap_start;
    uint32_t region_end = 0;
    uint32_t reserved_end;
    bool found = false;

    kmemset(&stats, 0, sizeof(stats));
    heap_ready = false;
    heap_current = 0;
    stats.kernel_start = kernel_start;
    stats.kernel_end = kernel_end;

    if (!boot || !boot->valid)
        return TX_ERR_INVAL;

    for (i = 0; i < boot->region_count; ++i) {
        const boot_memory_region_t *r = &boot->regions[i];
        if (r->type != MB_MEMORY_AVAILABLE)
            continue;
        ++stats.region_count;
        if (r->length > 0xFFFFFFFFu - r->base)
            stats.total_usable_bytes = 0xFFFFFFFFu;
        else if (stats.total_usable_bytes <= 0xFFFFFFFFu - r->length)
            stats.total_usable_bytes += r->length;

        if (!found && kernel_end >= r->base &&
            kernel_end < r->base + r->length) {
            region_end = r->base + r->length;
            found = true;
        }
    }

    if (!found)
        return TX_ERR_NOMEM;

    heap_start = TX_ALIGN_UP(kernel_end, 16u);
    if (heap_start < kernel_end)
        return TX_ERR_NOMEM;

    /* Avoid firmware/Multiboot modules, then cap the heap so a buggy
     * allocation loop cannot consume all physical memory. */
    reserved_end = first_reserved_after(boot, heap_start, region_end);
    stats.heap_start = heap_start;
    stats.heap_limit = TX_MIN(reserved_end, heap_start + HEAP_MAX_BYTES);
    if (stats.heap_limit <= heap_start) {
        stats.heap_limit = heap_start;
        return TX_ERR_NOMEM;
    }

    /* Make sure the kernel image itself does not intersect the heap window.
     * It should not; this is a cheap sanity check. */
    if (ranges_overlap(kernel_start, kernel_end - kernel_start,
                       stats.heap_start, stats.heap_limit - stats.heap_start))
        return TX_ERR_NOMEM;

    heap_current = stats.heap_start;
    stats.heap_used = 0;
    stats.heap_free = stats.heap_limit - stats.heap_start;
    heap_ready = true;
    return TX_OK;
}

const hal_mem_stats_t *hal_mem_stats(void)
{
    return &stats;
}

void *kmalloc(size_t size)
{
    uint32_t total;
    uint32_t aligned;
    allocation_header_t *header;

    if (!heap_ready || size == 0)
        return NULL;
    if (size > 0xFFFFFFFFu - sizeof(allocation_header_t) - 16u)
        return NULL;

    aligned = TX_ALIGN_UP((uint32_t)size, 8u);
    total = (uint32_t)sizeof(allocation_header_t) + aligned;
    if (heap_current > stats.heap_limit ||
        total > stats.heap_limit - heap_current)
        return NULL;

    header = (allocation_header_t *)heap_current;
    header->magic = ALLOC_MAGIC;
    header->size = aligned;
    heap_current += total;
    stats.heap_used += total;
    stats.heap_free = stats.heap_limit - heap_current;
    return (void *)(header + 1);
}

void *kzalloc(size_t size)
{
    void *p = kmalloc(size);
    if (p)
        kmemset(p, 0, size);
    return p;
}

void kfree(void *ptr)
{
    allocation_header_t *header;
    if (!ptr || !heap_ready)
        return;
    header = ((allocation_header_t *)ptr) - 1;
    if (header->magic != ALLOC_MAGIC)
        return;
    if ((uint8_t *)ptr + header->size == (uint8_t *)heap_current) {
        heap_current = (uint32_t)header;
        stats.heap_used -= (uint32_t)sizeof(allocation_header_t) +
                           header->size;
        stats.heap_free = stats.heap_limit - heap_current;
        header->magic = 0;
    }
}

size_t kheap_free_bytes(void) { return stats.heap_free; }
size_t kheap_used_bytes(void) { return stats.heap_used; }

bool hal_mem_range_is_usable(uint32_t address, uint32_t length)
{
    uint32_t i;
    uint32_t end;
    if (length == 0)
        return false;
    end = address + length;
    if (end < address || address < 0x100000u)
        return false;
    for (i = 0; i < g_boot_info.region_count; ++i) {
        const boot_memory_region_t *r = &g_boot_info.regions[i];
        if (r->type != MB_MEMORY_AVAILABLE)
            continue;
        if (address >= r->base && end <= r->base + r->length)
            return !ranges_overlap(address, length, stats.kernel_start,
                                   stats.kernel_end - stats.kernel_start);
    }
    return false;
}
