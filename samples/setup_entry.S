/*
 * TX/OS - samples/setup_entry.S
 * Minimal flat 32-bit entry shim for SETUP.TXE.  The loader enters at
 * _start with EDX pointing at the command tail; save it for C code and
 * jump into setup_main().
 */
    .section .text
    .code32
    .global _start
_start:
    movl %edx, setup_args
    jmp setup_main
