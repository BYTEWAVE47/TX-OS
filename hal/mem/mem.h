/*
 * TX/OS - hal/mem/mem.h
 * Physical memory map consumption and a small kernel bump allocator.
 *
 * v1 does not enable paging.  The kernel image is identity-addressed at
 * 1 MiB.  The allocator carves a bounded heap from the first usable
 * region after the kernel.  It is deliberately simple: kfree() only
 * reclaims the most recent allocation, which is sufficient for transient
 * buffers in a single-tasking OS.
 */
#ifndef TXOS_HAL_MEM_H
#define TXOS_HAL_MEM_H

#include "types.h"
#include "boot/bootinfo.h"

typedef struct hal_mem_stats {
    uint32_t total_usable_bytes;
    uint32_t kernel_start;
    uint32_t kernel_end;
    uint32_t heap_start;
    uint32_t heap_limit;
    uint32_t heap_used;
    uint32_t heap_free;
    uint32_t region_count;
} hal_mem_stats_t;

int  hal_mem_init(const boot_info_t *boot, uint32_t kernel_start,
                  uint32_t kernel_end);
const hal_mem_stats_t *hal_mem_stats(void);

void *kmalloc(size_t size);
void *kzalloc(size_t size);
void  kfree(void *ptr);
size_t kheap_free_bytes(void);
size_t kheap_used_bytes(void);

bool hal_mem_range_is_usable(uint32_t address, uint32_t length);

#endif /* TXOS_HAL_MEM_H */
