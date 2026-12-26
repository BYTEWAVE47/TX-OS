/*
 * TX/OS - drivers/vesa/vesa_bios.S
 * Low-memory real-mode trampoline for VBE BIOS calls (INT 10h).
 *
 * vesa_bios_entry() is called from 32-bit flat ring-0 C code.  It:
 *   1. saves the caller's EFLAGS, GDTR, IDTR, stack pointer and PIC masks,
 *   2. masks both PICs (their vectors are remapped, so real-mode IRQs
 *      must not reach the BIOS IVT),
 *   3. copies the position-independent 16-bit stub to 0x9000 and the
 *      transition GDT to 0x9C00,
 *   4. switches to 16-bit protected mode, clears CR0.PE, far-jumps to the
 *      real-mode copy at segment 0x0900 (physical 0x9000) with a real
 *      stack at SS=0, SP=0x8F00, loads the real-mode IVT and executes
 *      the requested INT 10h service,
 *   5. re-enters protected mode via the low GDT and far-jumps back to
 *      vesa_bios_reenter in the kernel, restores the saved machine state
 *      and returns.
 *
 * Fixed low-memory layout (conventional memory, below TXE_LOAD_BASE):
 *   0x8F00            real-mode stack top (grows down)
 *   0x9000..          copied 16-bit stub
 *   0x9800..0x98FF    VBE mode info buffer (256 bytes)
 *   0x9900..0x9AFF    VBE info buffer (512 bytes)
 *   0x9B00..0x9B4F    parameter block (see offsets below)
 *   0x9C00..0x9C27    transition GDT (null, 16-bit code/data, 32-bit data/code)
 *   0x9C40            GDTR (limit 31, base 0x9C00)
 *   0x9C50            real-mode IDTR (limit 0x3FF, base 0)
 *   0x9C60            far pointer to vesa_bios_reenter (offset dword, selector word)
 *
 * Parameter block fields at 0x9B00 (all little-endian):
 *   +0x00 cmd      1=VBE info, 2=mode info, 3=set mode, 4=get mode,
 *                  5=restore text mode (BL = saved BDA mode)
 *   +0x04 eax_in
 *   +0x08 ebx_in   (mode for command 3; text mode for command 5)
 *   +0x0C ecx_in   (mode for command 2)
 *   +0x10 edx_in
 *   +0x14 es_in    (always 0: buffers are below 64 KiB)
 *   +0x18 edi_in   (buffer offset for commands 1/2)
 *   +0x1C eax_out  (low 16 bits written by BIOS)
 *   +0x20 ebx_out
 *   +0x24 ecx_out
 *   +0x28 edx_out
 *   +0x2C saved_esp
 *   +0x30 saved_flags (unused; EFLAGS is kept on the kernel stack)
 *   +0x34 saved_gdtr (6 bytes)
 *   +0x3A saved_idtr (6 bytes)
 *   +0x40 saved_pic1
 *   +0x41 saved_pic2
 */

    .set VESA_PARAMS,  0x9B00
    .set P_CMD,        0x00
    .set P_EBX,        0x08
    .set P_ECX,        0x0C
    .set P_EDI,        0x18
    .set P_EAX_OUT,    0x1C
    .set P_EBX_OUT,    0x20
    .set P_ECX_OUT,    0x24
    .set P_EDX_OUT,    0x28
    .set P_ESP,        0x2C
    .set P_GDTR,       0x34
    .set P_IDTR,       0x3A
    .set P_PIC1,       0x40
    .set P_PIC2,       0x41

    .set VESA_GDT,     0x9C00
    .set VESA_GDTR,    0x9C40
    .set VESA_RIDTR,   0x9C50
    .set VESA_FARPTR,  0x9C60

    .section .text
    .code32
    .global vesa_bios_entry
vesa_bios_entry:
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    pushfl
    cli
    cld

    /* Remember the machine state the kernel expects back. */
    sgdtl (VESA_PARAMS + P_GDTR)
    sidtl (VESA_PARAMS + P_IDTR)
    movl %esp, (VESA_PARAMS + P_ESP)

    /* Mask all PIC interrupts while the CPU runs real-mode BIOS code. */
    inb $0x21, %al
    movb %al, (VESA_PARAMS + P_PIC1)
    inb $0xA1, %al
    movb %al, (VESA_PARAMS + P_PIC2)
    movb $0xFF, %al
    outb %al, $0x21
    outb %al, $0xA1

    /* Build the transition GDT and descriptors in low memory. */
    movl $vesa_low_gdt, %esi
    movl $VESA_GDT, %edi
    movl $(vesa_low_gdt_end - vesa_low_gdt), %ecx
    rep movsb

    movw $(vesa_low_gdt_end - vesa_low_gdt - 1), (VESA_GDTR)
    movl $VESA_GDT, (VESA_GDTR + 2)
    movw $0x3FF, (VESA_RIDTR)
    movl $0, (VESA_RIDTR + 2)

    /* 32-bit protected-mode landing point after the BIOS call. */
    movl $vesa_bios_reenter, (VESA_FARPTR)
    movw $0x20, (VESA_FARPTR + 4)

    /* Copy the position-independent 16-bit/real-mode stub to 0x9000. */
    movl $vesa_blob_start, %esi
    movl $0x9000, %edi
    movl $(vesa_blob_end - vesa_blob_start), %ecx
    rep movsb

    lgdtl VESA_GDTR
    ljmpl $0x08, $(0x9000 + (vesa_low16 - vesa_blob_start))

    .code32
vesa_bios_reenter:
    /* We arrive here with the low GDT loaded and CS = 0x20 (its 32-bit
     * code descriptor).  Switch data/stack to the low GDT's flat 32-bit
     * data selector 0x18 before touching the saved kernel stack. */
    movw $0x18, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movl (VESA_PARAMS + P_ESP), %esp

    /* Restore the kernel GDT, then reload CS from it so the kernel's own
     * code selector is active before any interrupt can be taken. */
    lgdtl (VESA_PARAMS + P_GDTR)
    ljmpl $0x08, $vesa_bios_reenter_kernel

vesa_bios_reenter_kernel:
    /* Running on the kernel's flat code descriptor again.  Restore the
     * kernel data selectors, the IDT and the saved PIC masks. */
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    lidtl (VESA_PARAMS + P_IDTR)

    movb (VESA_PARAMS + P_PIC1), %al
    outb %al, $0x21
    movb (VESA_PARAMS + P_PIC2), %al
    outb %al, $0xA1

    popfl
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret

/*
 * The copied blob.  It is stored in .rodata and must not contain any
 * absolute symbol relocations: all references are either to low-memory
 * constants or to blob-relative label offsets.
 */
    .section .rodata
    .align 16
    .code16
vesa_blob_start:
vesa_low16:
    /* 16-bit protected mode, CS = 0x08 (base 0, 64 KiB limit),
     * executing at physical 0x9000 + offset. */
    movw $0x18, %ax                 /* 32-bit flat data selector */
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movl $0x8F00, %esp

    movl %cr0, %eax
    andl $0xFFFFFFFE, %eax          /* clear CR0.PE */
    movl %eax, %cr0

    /* Reload CS in real mode: segment 0x0900 -> physical 0x9000. */
    ljmp $0x0900, $(vesa_real16 - vesa_blob_start)

vesa_real16:
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movw $0x8F00, %sp
    lidtl VESA_RIDTR
    sti

    movw (VESA_PARAMS + P_CMD), %ax
    cmpw $1, %ax
    je .Lcmd_info
    cmpw $2, %ax
    je .Lcmd_mode_info
    cmpw $3, %ax
    je .Lcmd_set_mode
    cmpw $4, %ax
    je .Lcmd_get_mode
    cmpw $5, %ax
    je .Lcmd_text_mode
    jmp .Ldone

.Lcmd_info:
    movw $0x4F00, %ax               /* VBE controller information */
    movw (VESA_PARAMS + P_EDI), %di
    int $0x10
    jmp .Lsave_out

.Lcmd_mode_info:
    movw $0x4F01, %ax               /* VBE mode information */
    movw (VESA_PARAMS + P_ECX), %cx
    movw (VESA_PARAMS + P_EDI), %di
    int $0x10
    jmp .Lsave_out

.Lcmd_set_mode:
    movw $0x4F02, %ax               /* set VBE mode */
    movw (VESA_PARAMS + P_EBX), %bx
    int $0x10
    jmp .Lsave_out

.Lcmd_get_mode:
    movw $0x4F03, %ax               /* get current VBE mode */
    int $0x10
    jmp .Lsave_out

.Lcmd_text_mode:
    movw (VESA_PARAMS + P_EBX), %ax
    andl $0xFF, %eax                /* AL = saved BDA text mode */
    movb $0, %ah                    /* set video mode */
    int $0x10

.Lsave_out:
    pushw %ax
    xorw %ax, %ax                   /* BIOS should keep DS=0; be certain */
    movw %ax, %ds
    popw %ax
    movw %ax, (VESA_PARAMS + P_EAX_OUT)
    movw %bx, (VESA_PARAMS + P_EBX_OUT)
    movw %cx, (VESA_PARAMS + P_ECX_OUT)
    movw %dx, (VESA_PARAMS + P_EDX_OUT)

.Ldone:
    cli
    xorw %ax, %ax
    movw %ax, %ds
    lgdtl VESA_GDTR
    movl %cr0, %eax
    orl $1, %eax                    /* set CR0.PE */
    movl %eax, %cr0
    ljmp $0x08, $(0x9000 + (vesa_low16_reentry - vesa_blob_start))
vesa_low16_reentry:
    movw $0x18, %ax
    movw %ax, %ds
    ljmpl *VESA_FARPTR              /* to vesa_bios_reenter, CS = 0x20 */
vesa_blob_end:

/*
 * Transition GDT copied to 0x9C00.
 *   0x08: 16-bit code, base 0, limit 64 KiB
 *   0x10: 16-bit data, base 0, limit 64 KiB
 *   0x18: 32-bit data, base 0, limit 4 GiB
 *   0x20: 32-bit code, base 0, limit 4 GiB
 */
    .section .rodata
    .align 16
vesa_low_gdt:
    .quad 0x0000000000000000
    .quad 0x00009A000000FFFF
    .quad 0x000092000000FFFF
    .quad 0x00CF92000000FFFF
    .quad 0x00CF9A000000FFFF
vesa_low_gdt_end:
