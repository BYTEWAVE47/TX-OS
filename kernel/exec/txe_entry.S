/*
 * TX/OS - kernel/exec/txe_entry.S
 * Stack switch into a flat executable and return trampoline.
 *
 * txe_call_flat(uint32_t entry, uint32_t args, uint32_t stack_top)
 *
 * The C ABI callee-saved registers are preserved.  The kernel stack pointer
 * is remembered in txe_return_esp so the INT 0x30 exit service can abandon
 * the program stack and resume here safely.
 */
    .section .text

    .global txe_call_flat
    .type txe_call_flat, @function
txe_call_flat:
    pushl %ebp
    movl %esp, %ebp
    pushl %ebx
    pushl %esi
    pushl %edi

    movl %esp, txe_return_esp
    movl 8(%ebp), %ecx              /* entry point */
    movl 12(%ebp), %edx             /* command tail */
    movl 16(%ebp), %esp             /* program stack top */
    movl $0x54584531, %eax          /* TXE_ENTRY_MAGIC */
    cld
    call *%ecx

    .global txe_program_return
    .type txe_program_return, @function
txe_program_return:
    movl txe_return_esp, %esp
    cld
    /* A flat program is trusted with the machine, but it can still leave
     * stray selectors in the segment registers.  Restore the kernel's flat
     * data segments before resuming C code. */
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret
    .size txe_call_flat, . - txe_call_flat

    /* INT 0x30 EXIT rewrites the saved EIP to this label.  Interrupts are
     * enabled around the switch so the kernel resumes in its normal state. */
    .global txe_exit_trampoline
    .type txe_exit_trampoline, @function
txe_exit_trampoline:
    cli
    movl txe_return_esp, %esp
    sti
    jmp txe_program_return
    .size txe_exit_trampoline, . - txe_exit_trampoline

    .section .bss
    .align 4
txe_return_esp:
    .long 0
