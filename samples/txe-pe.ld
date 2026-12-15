/*
 * TX/OS - samples/txe-pe.ld
 * Flat executable linked at TXE_LOAD_BASE (0x00020000).
 */
OUTPUT_FORMAT(pei-i386)
OUTPUT_ARCH(i386)
ENTRY(_start)

SECTIONS
{
    . = 0x20000;

    .text : ALIGN(16)
    {
        *(.text)
        *(.text.*)
    }

    .rdata : ALIGN(16)
    {
        *(.rdata)
        *(.rodata)
        *(.rodata.*)
    }

    .data : ALIGN(16)
    {
        *(.data)
    }

    .bss : ALIGN(16)
    {
        *(.bss)
        *(COMMON)
    }

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.debug*)
    }
}
