/*
 * TX/OS - hal/cpu/cpu.c
 * 386-safe CPU detection plus centralized port I/O.  No libgcc intrinsics
 * or hosted headers are required.
 */
#include "hal/cpu/cpu.h"
#include "kstring.h"
#include "kprintf.h"

static hal_cpu_info_t cpu_info;

static uint32_t cpuid_leaf(uint32_t leaf, uint32_t subleaf,
                           uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    __asm__ __volatile__("cpuid"
                         : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d)
                         : "a"(leaf), "c"(subleaf));
    return *a;
}

static bool test_cpuid(void)
{
    uint32_t original;
    uint32_t changed;
    uint32_t restored;

    __asm__ __volatile__("pushfl; popl %0" : "=r"(original));
    changed = original ^ 0x00200000u;   /* ID flag */
    __asm__ __volatile__("pushl %0; popfl" :: "r"(changed) : "cc", "memory");
    __asm__ __volatile__("pushfl; popl %0" : "=r"(restored));
    __asm__ __volatile__("pushl %0; popfl" :: "r"(original) : "cc", "memory");
    return (restored & 0x00200000u) != 0;
}

static void copy_brand_trimmed(char *dst, const char *src, size_t max)
{
    size_t n = max - 1;
    while (n && (*src == ' ' || *src == 0)) {
        ++src;
        --n;
    }
    kmemcpy(dst, src, n);
    dst[n] = 0;
    /* Remove trailing NUL padding / spaces. */
    while (n && (dst[n - 1] == ' ' || dst[n - 1] == 0))
        dst[--n] = 0;
}

void hal_cpu_init(void)
{
    uint32_t a, b, c, d;
    uint32_t max_basic = 0;
    uint32_t max_ext = 0;

    kmemset(&cpu_info, 0, sizeof(cpu_info));
    kstrcpy(cpu_info.vendor, "unknown");

    cpu_info.cpuid_supported = test_cpuid();
    if (!cpu_info.cpuid_supported) {
        kstrcpy(cpu_info.vendor, "i386/486 (no CPUID)");
        kstrcpy(cpu_info.brand, "Unidentified 386-class processor");
        return;
    }

    cpuid_leaf(0, 0, &max_basic, &b, &c, &d);
    kmemcpy(&cpu_info.vendor[0], &b, 4);
    kmemcpy(&cpu_info.vendor[4], &d, 4);
    kmemcpy(&cpu_info.vendor[8], &c, 4);
    cpu_info.vendor[12] = 0;

    if (max_basic >= 1) {
        uint32_t base_family;
        cpuid_leaf(1, 0, &a, &b, &c, &d);
        cpu_info.signature = a;
        cpu_info.stepping = a & 0x0F;
        cpu_info.model = (a >> 4) & 0x0F;
        base_family = (a >> 8) & 0x0F;
        cpu_info.family = base_family;
        if (base_family == 0x0F)
            cpu_info.family += (a >> 20) & 0xFF;
        if (base_family == 0x06 || base_family == 0x0F)
            cpu_info.model += ((a >> 16) & 0x0F) << 4;
        cpu_info.features_edx = d;
        cpu_info.features_ecx = c;
        cpu_info.has_fpu = (d & TX_BIT(0)) != 0;
        cpu_info.has_tsc = (d & TX_BIT(4)) != 0;
        cpu_info.has_msr = (d & TX_BIT(5)) != 0;
        cpu_info.has_pae = (d & TX_BIT(6)) != 0;
        cpu_info.has_apic = (d & TX_BIT(9)) != 0;
        cpu_info.has_sse = (d & TX_BIT(25)) != 0;
        cpu_info.has_sse2 = (d & TX_BIT(26)) != 0;
    }

    cpuid_leaf(0x80000000u, 0, &max_ext, &b, &c, &d);
    if (max_ext >= 0x80000001u) {
        cpuid_leaf(0x80000001u, 0, &a, &b, &c, &d);
        cpu_info.ext_features_edx = d;
    }
    if (max_ext >= 0x80000004u) {
        char brand_raw[49];
        cpuid_leaf(0x80000002u, 0, &a, &b, &c, &d);
        kmemcpy(&brand_raw[0], &a, 4);
        kmemcpy(&brand_raw[4], &b, 4);
        kmemcpy(&brand_raw[8], &c, 4);
        kmemcpy(&brand_raw[12], &d, 4);
        cpuid_leaf(0x80000003u, 0, &a, &b, &c, &d);
        kmemcpy(&brand_raw[16], &a, 4);
        kmemcpy(&brand_raw[20], &b, 4);
        kmemcpy(&brand_raw[24], &c, 4);
        kmemcpy(&brand_raw[28], &d, 4);
        cpuid_leaf(0x80000004u, 0, &a, &b, &c, &d);
        kmemcpy(&brand_raw[32], &a, 4);
        kmemcpy(&brand_raw[36], &b, 4);
        kmemcpy(&brand_raw[40], &c, 4);
        kmemcpy(&brand_raw[44], &d, 4);
        brand_raw[48] = 0;
        copy_brand_trimmed(cpu_info.brand, brand_raw,
                           sizeof(cpu_info.brand));
    }
    if (cpu_info.brand[0] == 0) {
        ksnprintf(cpu_info.brand, sizeof(cpu_info.brand),
                  "80186-compatible family %u model %u stepping %u",
                  cpu_info.family, cpu_info.model, cpu_info.stepping);
    }
}

const hal_cpu_info_t *hal_cpu_info(void)
{
    return &cpu_info;
}

uint64_t hal_cpu_rdtsc(void)
{
    uint32_t low, high;
    if (!cpu_info.has_tsc)
        return 0;
    __asm__ __volatile__("rdtsc" : "=a"(low), "=d"(high));
    return ((uint64_t)high << 32) | low;
}

bool hal_cpu_read_msr(uint32_t msr, uint32_t *low, uint32_t *high)
{
    uint32_t lo, hi;
    if (!cpu_info.has_msr || !low || !high)
        return false;
    __asm__ __volatile__("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    *low = lo;
    *high = hi;
    return true;
}

bool hal_cpu_write_msr(uint32_t msr, uint32_t low, uint32_t high)
{
    if (!cpu_info.has_msr)
        return false;
    __asm__ __volatile__("wrmsr" :: "c"(msr), "a"(low), "d"(high));
    return true;
}

TX_NORETURN void hal_cpu_halt_forever(void)
{
    for (;;)
        __asm__ __volatile__("cli; hlt");
}

void hal_cpu_halt_once(void)
{
    __asm__ __volatile__("hlt");
}

TX_NORETURN void hal_cpu_reset(void)
{
    uint32_t i;

    /* Pulse the keyboard controller reset line first. */
    for (i = 0; i < 65536u; ++i) {
        if ((hal_io_inb(0x64) & 0x02u) == 0)
            break;
    }
    hal_io_outb(0x64, 0xFE);

    /* If that did not work, force a triple fault with an empty IDT. */
    {
        struct { uint16_t limit; uint32_t base; } TX_PACKED null_idt;
        null_idt.limit = 0;
        null_idt.base = 0;
        __asm__ __volatile__("cli; lidt %0; int3" :: "m"(null_idt));
    }
    hal_cpu_halt_forever();
}

uint8_t hal_io_inb(uint16_t port)
{
    uint8_t v;
    __asm__ __volatile__("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

void hal_io_outb(uint16_t port, uint8_t value)
{
    __asm__ __volatile__("outb %0, %1" :: "a"(value), "Nd"(port));
}

uint16_t hal_io_inw(uint16_t port)
{
    uint16_t v;
    __asm__ __volatile__("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

void hal_io_outw(uint16_t port, uint16_t value)
{
    __asm__ __volatile__("outw %0, %1" :: "a"(value), "Nd"(port));
}

uint32_t hal_io_inl(uint16_t port)
{
    uint32_t v;
    __asm__ __volatile__("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

void hal_io_outl(uint16_t port, uint32_t value)
{
    __asm__ __volatile__("outl %0, %1" :: "a"(value), "Nd"(port));
}

void hal_io_insw(uint16_t port, void *buffer, uint32_t words)
{
    __asm__ __volatile__("cld; rep insw"
                         : "+D"(buffer), "+c"(words)
                         : "d"(port)
                         : "memory");
}

void hal_io_outsw(uint16_t port, const void *buffer, uint32_t words)
{
    __asm__ __volatile__("cld; rep outsw"
                         : "+S"(buffer), "+c"(words)
                         : "d"(port)
                         : "memory");
}

void hal_io_wait(void)
{
    hal_io_outb(0x80, 0);
}
