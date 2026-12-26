/*
 * TX/OS - hal/cpu/cpu.h
 * CPU feature detection and the kernel's only port-I/O primitives.
 *
 * The mandatory baseline is an i386 with no CPUID and no TSC.  All CPUID
 * paths are guarded by a runtime ID-bit test.  Higher features are reported
 * but are not required by the kernel.
 */
#ifndef TXOS_HAL_CPU_H
#define TXOS_HAL_CPU_H

#include "types.h"

typedef struct hal_cpu_info {
    bool     cpuid_supported;
    char     vendor[13];
    char     brand[49];
    uint32_t signature;
    uint32_t family;
    uint32_t model;
    uint32_t stepping;
    uint32_t features_edx;      /* CPUID.1:EDX */
    uint32_t features_ecx;      /* CPUID.1:ECX */
    uint32_t ext_features_edx;  /* CPUID.0x80000001:EDX */
    bool     has_fpu;
    bool     has_tsc;
    bool     has_msr;
    bool     has_apic;
    bool     has_sse;
    bool     has_sse2;
    bool     has_pae;
} hal_cpu_info_t;

void hal_cpu_init(void);
const hal_cpu_info_t *hal_cpu_info(void);

uint64_t hal_cpu_rdtsc(void);
bool hal_cpu_read_msr(uint32_t msr, uint32_t *low, uint32_t *high);
bool hal_cpu_write_msr(uint32_t msr, uint32_t low, uint32_t high);

TX_NORETURN void hal_cpu_halt_forever(void);
TX_NORETURN void hal_cpu_reset(void);
void hal_cpu_halt_once(void);

/* Raw I/O is implemented here and nowhere else.  Device drivers are the
 * intended callers; upper layers use the HAL subsystem APIs. */
uint8_t  hal_io_inb(uint16_t port);
void     hal_io_outb(uint16_t port, uint8_t value);
uint16_t hal_io_inw(uint16_t port);
void     hal_io_outw(uint16_t port, uint16_t value);
uint32_t hal_io_inl(uint16_t port);
void     hal_io_outl(uint16_t port, uint32_t value);
void     hal_io_insw(uint16_t port, void *buffer, uint32_t words);
void     hal_io_outsw(uint16_t port, const void *buffer, uint32_t words);
void     hal_io_wait(void);

static inline void hal_cpu_memory_barrier(void)
{
    __asm__ __volatile__("" ::: "memory");
}

#endif /* TXOS_HAL_CPU_H */
