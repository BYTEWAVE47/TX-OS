/*
 * TX/OS - boot/floppy/stage2-pe.ld
 * PE/COFF variant of stage2.ld for the MinGW build path.
 */
OUTPUT_FORMAT(pei-i386)
OUTPUT_ARCH(i386)
ENTRY(_start)

SECTIONS
{
    . = 0x7E00;
    .text : {
        *(.text)
        *(.data)
        *(.rodata*)
    }
    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.debug*)
    }
}
