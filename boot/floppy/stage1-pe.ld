/*
 * TX/OS - boot/floppy/stage1-pe.ld
 * PE/COFF variant of stage1.ld for the MinGW build path.
 */
OUTPUT_FORMAT(pei-i386)
OUTPUT_ARCH(i386)
ENTRY(_start)

SECTIONS
{
    . = 0x7C00;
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
