/*
 * TX/OS - kernel/main.c
 * Kernel entry point and subsystem bring-up order.
 *
 * The firmware has already switched to 32-bit protected mode; boot.S has
 * installed a flat GDT, cleared BSS, and set up the kernel stack.  All
 * addresses are physical and paging is off.  Bring-up is deliberately
 * serial from the bottom up: CPU and debug port first, then interrupt
 * control, memory, buses and block devices, then the display and input
 * path, and finally the filesystem and shell.
 */
#include "boot/bootinfo.h"
#include "kernel/shell/shell.h"
#include "kernel/exec/txe_loader.h"
#include "kernel/fs/fs.h"
#include "hal/cpu/cpu.h"
#include "hal/serial/serial.h"
#include "hal/irq/irq.h"
#include "hal/mem/mem.h"
#include "hal/block/block.h"
#include "hal/bus/bus.h"
#include "hal/timer/timer.h"
#include "hal/input/input.h"
#include "hal/console/console.h"
#include "hal/audio/audio.h"
#include "hal/power/power.h"
#include "drivers/com/com.h"
#include "drivers/vga/vga.h"
#include "drivers/vesa/vesa.h"
#include "drivers/ps2/ps2.h"
#include "drivers/ata/ata.h"
#include "drivers/fdc/fdc.h"
#include "drivers/usb/usb.h"
#include "drivers/audio/opl.h"
#include "drivers/audio/mpu401.h"
#include "config.h"
#include "error.h"
#include "kprintf.h"

/*
 * Optional bring-up trace for debugging early hangs.  It writes progress
 * letters directly to the bottom VGA text row, so it works before the
 * console, memory manager, or interrupt path is ready.  Enable at compile
 * time with -DTXOS_BOOT_TRACE.
 */
#ifdef TXOS_BOOT_TRACE
static void boot_trace(char c)
{
    static uint32_t trace_pos;
    volatile uint16_t *vga = (volatile uint16_t *)0xB8000;

    if (trace_pos < 80u)
        vga[24u * 80u + trace_pos] = (uint16_t)(0x4F00u | (uint8_t)c);
    ++trace_pos;
}
#define TRACE(c) boot_trace(c)
#else
#define TRACE(c) ((void)0)
#endif

/* Provided by boot/linker.ld. */
extern uint8_t __kernel_start[];
extern uint8_t __kernel_end[];

static void boot_banner(void)
{
    kprintf("\r\n");
    kprintf("  %s\r\n", TXOS_BANNER);
    kprintf("  %s\r\n", TXOS_VERSION_LINE);
    kprintf("\r\n");
}

static void boot_report(void)
{
    const hal_cpu_info_t *cpu = hal_cpu_info();
    const hal_mem_stats_t *mem = hal_mem_stats();
    uint32_t i;
    uint32_t blocks = hal_block_count();

    if (cpu) {
        kprintf("CPU: %s", cpu->vendor);
        if (cpu->brand[0])
            kprintf(" - %s", cpu->brand);
        kprintf("\r\n");
    }
    if (mem)
        kprintf("RAM: %u KiB usable, heap %u KiB\r\n",
                mem->total_usable_bytes / 1024u,
                (mem->heap_limit - mem->heap_start) / 1024u);
    kprintf("BLK: %u disk%s", blocks, blocks == 1u ? "" : "s");
    for (i = 0; i < blocks; ++i) {
        const hal_block_device_t *dev = hal_block_get(i);
        if (dev)
            kprintf(" %s %uMB", dev->name,
                    dev->sector_count / 2048u);
    }
    kprintf("\r\n");
    kprintf("CON: %s %ux%u%s\r\n", hal_console_backend_name(),
            hal_console_cols(), hal_console_rows(),
            hal_console_is_text() ? "" : " (serial TTY)");
}

void kmain(uint32_t magic, uint32_t mbi_phys)
{
    tx_status_t boot_status;
    uint32_t i;

    TRACE('K');

    /* The CPU probe only needs FLAGS and, when available, CPUID.  It is
     * first so every later message can describe the machine correctly. */
    hal_cpu_init();
    TRACE('C');

    /* COM ports are registered and initialised before anything can fail:
     * they provide the only diagnostics on a machine without a usable text
     * adapter.  The serial console backend is registered here too. */
    (void)com_init();
    TRACE('S');
    (void)hal_serial_init();
    TRACE('s');

    boot_status = boot_info_init(magic, mbi_phys);
    if (boot_status != TX_OK) {
        kprintf("TX/OS: invalid Multiboot hand-off (%s), magic=%08X\r\n",
                tx_strerror(boot_status), magic);
        hal_cpu_halt_forever();
    }
    TRACE('B');

    /* Interrupt infrastructure before any device driver. */
    hal_irq_init();
    TRACE('I');
    (void)hal_mem_init(&g_boot_info, (uint32_t)__kernel_start,
                       (uint32_t)__kernel_end);
    TRACE('M');

    /* Bus and storage discovery.  ATA registers block devices with the HAL;
     * the FAT32 layer never sees controller registers. */
    (void)hal_block_init();
    TRACE('L');
    (void)hal_pci_init();
    TRACE('P');
    (void)ata_init();
    TRACE('A');

    /* Input before PS/2 so the driver can post events immediately. */
    (void)hal_input_init();
    TRACE('N');

    /* Video comes after PCI so a future VBE path can see the adapter.  VGA
     * text mode registers the preferred backend; VESA registers a
     * lower-priority placeholder.  The COM1 backend remains available as a
     * last resort. */
    (void)vesa_init();
    TRACE('V');
    (void)vga_init();
    TRACE('G');
    if (hal_console_init(TX_CONSOLE_COLS, TX_CONSOLE_ROWS) != TX_OK) {
        /* No backend at all.  Speak directly to COM1 if it exists. */
        hal_debug_write("\r\nTX/OS: no console backend available.\r\n");
        hal_cpu_halt_forever();
    }
    TRACE('O');

    /* The PIT needs the IDT and PIC in place; the PS/2 controller needs a
     * working IRQ path for its keyboard and mouse. */
    (void)hal_timer_init(HAL_TIMER_DEFAULT_HZ);
    TRACE('T');
    (void)ps2_init();
    TRACE('2');

    /* USB sits on top of the input queue and the timer hook; enumeration
     * runs synchronously while interrupts are still disabled. */
    (void)usb_init();
    TRACE('U');

    /* A: is optional.  The floppy controller registers a removable block
     * device before the filesystem scans the bus, so a boot floppy can be
     * mounted as A: as well as a hard disk partition as C:. */
    (void)fdc_init();
    TRACE('f');

    /* Filesystems after all block devices.  Failure is not fatal: the
     * shell still starts and reports "no drives" when asked to use one. */
    (void)fs_init();
    TRACE('F');

    /* INT 30h service gate for .TXE executables. */
    (void)txe_init();
    TRACE('X');

    /* Power and audio are optional. */
    (void)power_init();
    TRACE('W');
    (void)opl_init();
    TRACE('o');
    (void)mpu401_init();
    TRACE('m');
    (void)hal_audio_init();
    TRACE('D');

    boot_banner();
    TRACE('b');
    boot_report();
    TRACE('R');

    if (fs_has_drives()) {
        kprintf("Drives:");
        for (i = 0; i < FS_MAX_DRIVES; ++i) {
            if (fs_drive_mounted((uint8_t)i))
                kprintf(" %c:", (char)('A' + i));
        }
        kprintf("  Current: %c:\r\n", fs_current_drive_letter());
    } else {
        kprintf("No FAT volumes found.  Use a FAT12/FAT16/FAT32 disk or "
                "partition.\r\n");
    }
    kprintf("\r\nType HELP for the command list.\r\n\r\n");

    /* From here on the shell is interrupt-driven: the timer provides
     * timeouts and sleeps, and the keyboard IRQ feeds the input queue. */
    hal_irq_enable();
    (void)shell_init();
    shell_run();

    /* shell_run() never returns, but keep a well-defined halt path. */
    hal_cpu_halt_forever();
}
