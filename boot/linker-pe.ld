/*
 * TX/OS - boot/linker-pe.ld
 * Linker script for the MinGW PE/COFF build path.  It produces the same
 * flat 32-bit image at 1 MiB as boot/linker.ld; objcopy -O binary strips
 * the PE headers and leaves a raw kernel image that boot/floppy/stage2.S
 * can copy into place.
 */
OUTPUT_FORMAT(pei-i386)
OUTPUT_ARCH(i386)
ENTRY(_start)

SECTIONS
{
    . = 0x100000;
    __kernel_start = .;

    .text : ALIGN(16)
    {
        *(.text)
        *(.text.*)
        *(.text$*)
    }

    .rdata : ALIGN(16)
    {
        *(.rdata)
        *(.rdata$*)
        *(.rodata)
        *(.rodata.*)
    }

    .data : ALIGN(16)
    {
        *(.data)
        *(.data.*)
        *(.data$*)
    }

    .bss : ALIGN(16)
    {
        __bss_start = .;
        *(.bss)
        *(.bss.*)
        *(.bss$*)
        *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    }

    __kernel_end = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.debug*)
    }
}
