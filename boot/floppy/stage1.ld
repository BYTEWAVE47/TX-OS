/*
 * TX/OS - boot/floppy/stage1.ld
 * The 512-byte boot sector is linked and loaded at 0000:7C00.
 */
OUTPUT_FORMAT(elf32-i386)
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
    }
}
