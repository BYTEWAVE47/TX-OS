/*
 * TX/OS - kernel/shell/shell_sys.c
 * CLS, VER, MEM, REBOOT and SHUTDOWN built-ins.
 */
#include "kernel/shell/shell_internal.h"
#include "kernel/fs/fs.h"
#include "hal/console/console.h"
#include "hal/cpu/cpu.h"
#include "hal/mem/mem.h"
#include "hal/power/power.h"
#include "hal/timer/timer.h"
#include "config.h"
#include "kstring.h"
#include "kprintf.h"

int shell_cmd_cls(int argc, char **argv)
{
    TX_UNUSED_VAR(argc);
    TX_UNUSED_VAR(argv);
    hal_console_clear();
    return TX_OK;
}

int shell_cmd_ver(int argc, char **argv)
{
    const hal_cpu_info_t *cpu;
    TX_UNUSED_VAR(argc);
    TX_UNUSED_VAR(argv);

    kprintf("%s\r\n", TXOS_BANNER);
    kprintf("%s\r\n", TXOS_VERSION_LINE);
    kprintf("Built for i386 and later, Multiboot 1, FAT12/FAT16/FAT32 8.3,");
    kprintf(" ATA and 1.44M floppy\r\n");
    cpu = hal_cpu_info();
    if (cpu) {
        kprintf("CPU: %s", cpu->vendor);
        if (cpu->brand[0])
            kprintf(" - %s", cpu->brand);
        kprintf("\r\n");
    }
    kprintf("Console: %s (%ux%u)%s\r\n",
            hal_console_backend_name(), hal_console_cols(),
            hal_console_rows(),
            hal_console_is_text() ? ", cell mode" : ", TTY mode");
    return TX_OK;
}

int shell_cmd_mem(int argc, char **argv)
{
    const hal_mem_stats_t *mem;
    const hal_cpu_info_t *cpu;
    uint32_t i;

    TX_UNUSED_VAR(argc);
    TX_UNUSED_VAR(argv);
    mem = hal_mem_stats();
    cpu = hal_cpu_info();

    kprintf("Memory report\r\n");
    if (!mem) {
        kprintf("  Allocator not initialised.\r\n");
        return TX_ERR_NODEV;
    }
    kprintf("  Usable RAM      : %u bytes (%u KiB)\r\n",
            mem->total_usable_bytes, mem->total_usable_bytes / 1024u);
    kprintf("  Kernel image    : %08X - %08X (%u bytes)\r\n",
            mem->kernel_start, mem->kernel_end,
            mem->kernel_end - mem->kernel_start);
    kprintf("  Kernel heap     : %08X - %08X\r\n",
            mem->heap_start, mem->heap_limit);
    kprintf("  Heap used/free  : %u / %u bytes\r\n",
            mem->heap_used, mem->heap_free);
    kprintf("  Usable regions  : %u\r\n", mem->region_count);
    kprintf("  Uptime          : %u.%02u seconds\r\n",
            hal_timer_seconds(), (hal_timer_ms() % 1000u) / 10u);
    if (cpu) {
        kprintf("  CPU FPU/TSC     : %s / %s\r\n",
                cpu->has_fpu ? "yes" : "no",
                cpu->has_tsc ? "yes" : "no");
    }
    kprintf("  ACPI S5         : %s\r\n",
            power_acpi_available() ? "available" : "unavailable");

    if (fs_has_drives()) {
        kprintf("  Drives:\r\n");
        for (i = 0; i < 26u; ++i) {
            if (!fs_drive_mounted((uint8_t)i))
                continue;
            {
                bool known = false;
                uint32_t free_bytes = fs_free_bytes((uint8_t)i, &known);
                kprintf("    %c:", (char)('A' + i));
                if (known)
                    kprintf(" %u bytes free", free_bytes);
                else
                    kprintf(" free space unknown");
                kprintf("\r\n");
            }
        }
    }
    return TX_OK;
}

int shell_cmd_reboot(int argc, char **argv)
{
    TX_UNUSED_VAR(argc);
    TX_UNUSED_VAR(argv);
    kprintf("Restarting...\r\n");
    hal_timer_sleep_ms(250);
    power_reboot();
    return TX_OK;
}

int shell_cmd_shutdown(int argc, char **argv)
{
    TX_UNUSED_VAR(argc);
    TX_UNUSED_VAR(argv);
    kprintf("Shutting down...\r\n");
    if (power_shutdown())
        return TX_OK;
    kprintf("ACPI S5 is not available on this machine.\r\n");
    kprintf("It is now safe to turn off your computer.\r\n");
    for (;;)
        __asm__ __volatile__("cli; hlt");
}
