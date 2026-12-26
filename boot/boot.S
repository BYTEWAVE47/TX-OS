/*
 * TX/OS - boot/boot.S
 * Multiboot entry stub, flat GDT, BSS clear, and call into C.
 *
 * GRUB enters here in 32-bit protected mode with paging disabled,
 * interrupts disabled, EAX = 0x2BADB002 and EBX = Multiboot information
 * address.  We install our own flat GDT, clear BSS.  The bootloader is
 * required by the Multiboot spec to have A20 enabled and flat segments.
 */
    .set MB_MAGIC,  0x1BADB002
    .set MB_FLAGS,  0x00000003      /* page-align modules, provide mem info */
    .set MB_CHECK,  -(MB_MAGIC + MB_FLAGS)

    .section .rodata
    .align 8
gdt:
    .quad 0x0000000000000000        /* null */
    .quad 0x00CF9A000000FFFF        /* 0x08: 4 GiB flat 32-bit code */
    .quad 0x00CF92000000FFFF        /* 0x10: 4 GiB flat 32-bit data */
gdt_end:
gdt_descriptor:
    .word (gdt_end - gdt - 1)
    .long gdt

    .section .text
    .global _start
_start:
    /* The custom stage 2 jumps straight to the image base, and Multiboot
     * loaders use this ELF entry point too.  Start with a jump over the
     * header so both arrive at real code. */
    jmp 1f
    .align 4
    .long MB_MAGIC
    .long MB_FLAGS
    .long MB_CHECK
1:
    cli
    cld

    /* Keep bootloader arguments while we set up the kernel. */
    movl %eax, %esi                 /* Multiboot magic */
    movl %ebx, %ebp                 /* Multiboot info pointer */

    lgdt gdt_descriptor
    ljmp $0x08, $1f
1:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss

    movl $stack_top, %esp
    /* ESI (magic) and EBP (mbi) survive the rep stos instructions below. */

    /* Clear BSS.  Multiboot loaders normally do this, but relying on it is
     * an unnecessary assumption across firmware and loader versions. */
    movl $__bss_start, %edi
    movl $__bss_end, %ecx
    subl %edi, %ecx
    xorl %eax, %eax
    movl %ecx, %edx
    shrl $2, %ecx
    rep stosl
    movl %edx, %ecx
    andl $3, %ecx
    rep stosb

    /* The BSS clear included the stack pages; re-establish the top.  Pad by
     * 8 bytes so the two argument pushes leave the stack 16-byte aligned at
     * the call site (esp % 16 == 0 before CALL). */
    movl $stack_top, %esp
    subl $8, %esp
    pushl %ebp                      /* arg 2: mbi */
    pushl %esi                      /* arg 1: magic */
    call kmain

2:  cli
    hlt
    jmp 2b

    .section .bss
    .align 16
stack_bottom:
    .skip 16384
stack_top:
