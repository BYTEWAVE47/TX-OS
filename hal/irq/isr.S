/*
 * TX/OS - hal/irq/isr.S
 * Exception and hardware-IRQ stubs.  Every stub normalizes to:
 *   vector, error_code, eip, cs, eflags ...
 * then enters the common C dispatcher with a complete register snapshot.
 */
    .section .text

    .macro ISR_NOERR num
    .global isr\num
    .type isr\num, @function
isr\num:
    cli
    pushl $0
    pushl $\num
    jmp isr_common
    .size isr\num, . - isr\num
    .endm

    .macro ISR_ERR num
    .global isr\num
    .type isr\num, @function
isr\num:
    cli
    pushl $\num
    jmp isr_common
    .size isr\num, . - isr\num
    .endm

    .macro IRQ_STUB irq, vec
    .global irq\irq
    .type irq\irq, @function
irq\irq:
    cli
    pushl $0
    pushl $\vec
    jmp isr_common
    .size irq\irq, . - irq\irq
    .endm

    ISR_NOERR 0
    ISR_NOERR 1
    ISR_NOERR 2
    ISR_NOERR 3
    ISR_NOERR 4
    ISR_NOERR 5
    ISR_NOERR 6
    ISR_NOERR 7
    ISR_ERR   8
    ISR_NOERR 9
    ISR_ERR   10
    ISR_ERR   11
    ISR_ERR   12
    ISR_ERR   13
    ISR_ERR   14
    ISR_NOERR 15
    ISR_NOERR 16
    ISR_ERR   17
    ISR_NOERR 18
    ISR_NOERR 19
    ISR_NOERR 20
    ISR_ERR   21
    ISR_NOERR 22
    ISR_NOERR 23
    ISR_NOERR 24
    ISR_NOERR 25
    ISR_NOERR 26
    ISR_NOERR 27
    ISR_NOERR 28
    ISR_ERR   29
    ISR_ERR   30
    ISR_NOERR 31

    IRQ_STUB 0,  32
    IRQ_STUB 1,  33
    IRQ_STUB 2,  34
    IRQ_STUB 3,  35
    IRQ_STUB 4,  36
    IRQ_STUB 5,  37
    IRQ_STUB 6,  38
    IRQ_STUB 7,  39
    IRQ_STUB 8,  40
    IRQ_STUB 9,  41
    IRQ_STUB 10, 42
    IRQ_STUB 11, 43
    IRQ_STUB 12, 44
    IRQ_STUB 13, 45
    IRQ_STUB 14, 46
    IRQ_STUB 15, 47

    /* Software service gate used by TX/OS flat executables (INT 30h).
     * It is outside the PIC vector window and has no hardware EOI. */
    .global isr_service
    .type isr_service, @function
isr_service:
    cli
    pushl $0
    pushl $0x30
    jmp isr_common
    .size isr_service, . - isr_service

    .type isr_common, @function
isr_common:
    cld
    /* Save the segment registers first so that, after PUSHA, the frame
     * begins at EDI and ends at GS.  The stack grows downwards, so they are
     * pushed in reverse order (GS first) to make the in-memory layout match
     * irq_regs_t: EDI ... EAX, DS, ES, FS, GS, vector, error, ... */
    push %gs
    push %fs
    push %es
    push %ds
    pusha

    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs

    pushl %esp
    call hal_irq_dispatch
    addl $4, %esp

    popa
    pop %ds
    pop %es
    pop %fs
    pop %gs
    addl $8, %esp
    iret
    .size isr_common, . - isr_common

    .section .rodata
    .align 4
    .global isr_stub_table
isr_stub_table:
    .long isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7
    .long isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15
    .long isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23
    .long isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31

    .global irq_stub_table
irq_stub_table:
    .long irq0,  irq1,  irq2,  irq3,  irq4,  irq5,  irq6,  irq7
    .long irq8,  irq9,  irq10, irq11, irq12, irq13, irq14, irq15
