/*
 * TX/OS - hal/power/power.c
 * Minimal ACPI 1.0/2.0+ support: locate the RSDP/RSDT, read the FADT, and
 * perform S5 soft-off or the platform reset register.  There is no AML
 * interpreter and no ACPI event handling; that is intentionally out of
 * scope for a text OS whose thermal/power policy needs are this small.
 *
 * If ACPI is missing or malformed, shutdown reports failure so the shell
 * can print the traditional "safe to turn off" message, and reboot falls
 * back to the keyboard controller / triple-fault path.
 */
#include "hal/power/power.h"
#include "hal/cpu/cpu.h"
#include "hal/timer/timer.h"
#include "kstring.h"
#include "kprintf.h"

#define ACPI_SLP_TYP_SHIFT 10
#define ACPI_SLP_EN        (1u << 13)
#define ACPI_S5_TYP        5u

typedef struct acpi_power_state {
    bool     ready;
    uint32_t pm1a_cnt;
    uint32_t pm1b_cnt;
    uint8_t  pm1_cnt_len;
    uint32_t smi_cmd;
    uint8_t  acpi_enable;
    uint32_t reset_reg;
    uint8_t  reset_space;
    uint8_t  reset_size;
    uint8_t  reset_value;
    bool     have_reset;
} acpi_power_state_t;

static acpi_power_state_t acpi;

static uint32_t mem_read32(uint32_t address)
{
    return *(const volatile uint32_t *)(uintptr_t)address;
}

static uint16_t mem_read16(uint32_t address)
{
    return *(const volatile uint16_t *)(uintptr_t)address;
}

static uint8_t acpi_checksum(const uint8_t *data, uint32_t length)
{
    uint8_t sum = 0;
    uint32_t i;
    for (i = 0; i < length; ++i)
        sum = (uint8_t)(sum + data[i]);
    return sum;
}

static bool rsdp_is_valid(uint32_t address)
{
    const uint8_t *p = (const uint8_t *)(uintptr_t)address;
    if (kmemcmp(p, "RSD PTR ", 8) != 0)
        return false;
    return acpi_checksum(p, 20) == 0;
}

static uint32_t find_rsdp(void)
{
    uint32_t ebda_seg = (uint32_t)mem_read16(0x40Eu);
    uint32_t ebda = ebda_seg << 4;
    uint32_t address;

    if (ebda >= 0x80000u && ebda < 0xA0000u) {
        for (address = ebda; address < ebda + 1024u; address += 16u) {
            if (rsdp_is_valid(address))
                return address;
        }
    }
    for (address = 0xE0000u; address < 0x100000u; address += 16u) {
        if (rsdp_is_valid(address))
            return address;
    }
    return 0;
}

static uint32_t find_fadt(uint32_t rsdp)
{
    uint32_t rsdt = mem_read32(rsdp + 16u);
    uint32_t length;
    uint32_t count;
    uint32_t i;

    if (!rsdt)
        return 0;
    if (kmemcmp((const void *)(uintptr_t)rsdt, "RSDT", 4) != 0)
        return 0;
    length = mem_read32(rsdt + 4u);
    if (length < 36u || length > 0x100000u)
        return 0;
    if (acpi_checksum((const uint8_t *)(uintptr_t)rsdt, length) != 0)
        return 0;

    count = (length - 36u) / 4u;
    for (i = 0; i < count; ++i) {
        uint32_t table = mem_read32(rsdt + 36u + i * 4u);
        if (table && kmemcmp((const void *)(uintptr_t)table, "FACP", 4) == 0)
            return table;
    }
    return 0;
}

static void parse_fadt(uint32_t fadt)
{
    uint32_t length = mem_read32(fadt + 4u);

    if (length < 0x40u || length > 0x10000u)
        return;
    if (acpi_checksum((const uint8_t *)(uintptr_t)fadt, length) != 0)
        return;

    acpi.pm1a_cnt = mem_read32(fadt + 0x40u);
    acpi.pm1b_cnt = mem_read32(fadt + 0x44u);
    acpi.pm1_cnt_len = *(const uint8_t *)(uintptr_t)(fadt + 0x59u);
    acpi.smi_cmd = mem_read32(fadt + 0x30u);
    acpi.acpi_enable = *(const uint8_t *)(uintptr_t)(fadt + 0x34u);

    if (length >= 0x81u) {
        const uint8_t *gas = (const uint8_t *)(uintptr_t)(fadt + 0x74u);
        uint32_t address_low = mem_read32(fadt + 0x74u + 4u);
        uint32_t address_high = mem_read32(fadt + 0x74u + 8u);
        acpi.reset_space = gas[0];
        acpi.reset_size = gas[3];
        acpi.reset_value = *(const uint8_t *)(uintptr_t)(fadt + 0x80u);
        if (address_high == 0 && address_low != 0 &&
            (acpi.reset_space == 0 || acpi.reset_space == 1) &&
            acpi.reset_size >= 1 && acpi.reset_size <= 4) {
            acpi.reset_reg = address_low;
            acpi.have_reset = true;
        }
    }

    if (acpi.pm1a_cnt != 0 && acpi.pm1_cnt_len >= 1 &&
        acpi.pm1_cnt_len <= 4)
        acpi.ready = true;
}

int power_init(void)
{
    uint32_t rsdp = find_rsdp();
    uint32_t fadt;

    kmemset(&acpi, 0, sizeof(acpi));
    if (!rsdp) {
        klog("acpi", "RSDP not found; ACPI power control unavailable");
        return TX_ERR_NODEV;
    }
    fadt = find_fadt(rsdp);
    if (!fadt) {
        klog("acpi", "FADT not found; ACPI power control unavailable");
        return TX_ERR_UNSUPPORTED;
    }
    parse_fadt(fadt);
    if (!acpi.ready) {
        klog("acpi", "FADT has no usable PM1 control block");
        return TX_ERR_UNSUPPORTED;
    }
    klog("acpi", "PM1a=%08X PM1b=%08X width=%u%s",
         acpi.pm1a_cnt, acpi.pm1b_cnt, acpi.pm1_cnt_len,
         acpi.have_reset ? ", reset register present" : "");
    return TX_OK;
}

bool power_acpi_available(void) { return acpi.ready; }

static void acpi_enable_mode(void)
{
    uint32_t spins;
    if (!acpi.smi_cmd || !acpi.acpi_enable)
        return;
    if (acpi.pm1_cnt_len == 4 && (hal_io_inl((uint16_t)acpi.pm1a_cnt) & 1u))
        return;
    if (acpi.pm1_cnt_len < 4 &&
        (hal_io_inw((uint16_t)acpi.pm1a_cnt) & 1u))
        return;
    hal_io_outb((uint16_t)acpi.smi_cmd, acpi.acpi_enable);
    for (spins = 0; spins < 100000u; ++spins) {
        if (acpi.pm1_cnt_len == 4) {
            if (hal_io_inl((uint16_t)acpi.pm1a_cnt) & 1u)
                return;
        } else if (hal_io_inw((uint16_t)acpi.pm1a_cnt) & 1u) {
            return;
        }
        hal_io_wait();
    }
}

static void pm1_write(uint32_t port, uint8_t width, uint16_t value)
{
    if (width >= 4)
        hal_io_outl((uint16_t)port, value);
    else if (width == 2)
        hal_io_outw((uint16_t)port, value);
    else if (width == 1)
        hal_io_outb((uint16_t)port, (uint8_t)value);
}

bool power_shutdown(void)
{
    uint16_t value;

    if (!acpi.ready || !acpi.pm1a_cnt)
        return false;

    acpi_enable_mode();
    value = (uint16_t)((ACPI_S5_TYP << ACPI_SLP_TYP_SHIFT) | ACPI_SLP_EN);
    pm1_write(acpi.pm1a_cnt, acpi.pm1_cnt_len, value);
    if (acpi.pm1b_cnt)
        pm1_write(acpi.pm1b_cnt, acpi.pm1_cnt_len, value);

    /* A real machine removes power almost instantly.  Emulators and boards
     * that advertise S5 but do not actually cut the rail end up here; give
     * the firmware a moment, then report failure so the shell can print the
     * traditional "safe to turn off" message and halt. */
    hal_timer_sleep_ms(2000);
    return false;
}

void power_reboot(void)
{
    if (acpi.have_reset) {
        if (acpi.reset_space == 1) {
            if (acpi.reset_size == 1)
                hal_io_outb((uint16_t)acpi.reset_reg, acpi.reset_value);
            else if (acpi.reset_size == 2)
                hal_io_outw((uint16_t)acpi.reset_reg,
                            (uint16_t)acpi.reset_value);
            else if (acpi.reset_size == 4)
                hal_io_outl((uint16_t)acpi.reset_reg,
                            (uint32_t)acpi.reset_value);
        } else if (acpi.reset_space == 0) {
            volatile uint8_t *p =
                (volatile uint8_t *)(uintptr_t)acpi.reset_reg;
            if (acpi.reset_size == 1)
                *p = acpi.reset_value;
            else if (acpi.reset_size == 2)
                *(volatile uint16_t *)(uintptr_t)acpi.reset_reg =
                    acpi.reset_value;
            else if (acpi.reset_size == 4)
                *(volatile uint32_t *)(uintptr_t)acpi.reset_reg =
                    acpi.reset_value;
        }
        hal_timer_sleep_ms(1000);
    }
    hal_cpu_reset();
}
