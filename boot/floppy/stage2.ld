/*
 * TX/OS - boot/floppy/stage2.ld
 * Stage 2 is loaded immediately after the boot sector at 0000:7E00.
 */
OUTPUT_FORMAT(elf32-i386)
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
    }
}
