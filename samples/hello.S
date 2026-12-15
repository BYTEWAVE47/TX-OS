/*
 * TX/OS - samples/hello.S
 * Minimal flat 32-bit .TXE program: prints a banner and its command tail,
 * reads one line from the console, echoes it, and exits.
 *
 * Build (flat image, loaded at TXE_LOAD_BASE = 0x00020000):
 *   gcc -m32 -march=i386 -ffreestanding -fno-builtin -fno-pic -fno-pie \
 *       -fno-leading-underscore -c hello.S -o hello.o
 *   ld -m i386pe --image-base 0x20000 --disable-reloc-section \
 *       -T txe-pe.ld -o hello.exe hello.o
 *   objcopy -O binary hello.exe HELLO.TXE
 */
    .section .text
    .code32
    .global _start
_start:
    /* Save the command-tail pointer before using EDX for system calls. */
    movl %edx, %esi

    movl $msg_banner, %edx
    movl $(msg_banner_end - msg_banner), %ecx
    movb $0x02, %ah                 /* TXE_SYS_WRITE */
    int $0x30

    cmpl $0, %esi
    je 1f
    cmpb $0, (%esi)
    je 1f
    movl $msg_args, %edx
    movl $(msg_args_end - msg_args), %ecx
    movb $0x02, %ah
    int $0x30
    movl %esi, %edx
    movl $512, %ecx
    movb $0x02, %ah
    int $0x30
    movl $msg_crlf, %edx
    movl $2, %ecx
    movb $0x02, %ah
    int $0x30
1:
    movl $msg_prompt, %edx
    movl $(msg_prompt_end - msg_prompt), %ecx
    movb $0x02, %ah
    int $0x30

    movl $linebuf, %edx
    movl $127, %ecx
    movb $0x03, %ah                 /* TXE_SYS_READLINE */
    int $0x30
    testl %eax, %eax
    js 2f

    movl $msg_echo, %edx
    movl $(msg_echo_end - msg_echo), %ecx
    movb $0x02, %ah
    int $0x30
    movl $linebuf, %edx
    movb $0x02, %ah
    int $0x30
    movl $msg_crlf, %edx
    movl $2, %ecx
    movb $0x02, %ah
    int $0x30
    jmp 3f

2:
    movl $msg_cancel, %edx
    movl $(msg_cancel_end - msg_cancel), %ecx
    movb $0x02, %ah
    int $0x30

3:
    xorl %ebx, %ebx                 /* exit code 0 */
    movb $0x00, %ah                 /* TXE_SYS_EXIT */
    int $0x30
    ret

    .section .rdata
msg_banner:
    .ascii "HELLO.TXE - flat TX/OS executable\r\n"
msg_banner_end:
msg_args:
    .ascii "Args: "
msg_args_end:
msg_prompt:
    .ascii "Type something: "
msg_prompt_end:
msg_echo:
    .ascii "You typed: "
msg_echo_end:
msg_cancel:
    .ascii "(cancelled)\r\n"
msg_cancel_end:
msg_crlf:
    .ascii "\r\n"

    .section .bss
    .align 16
linebuf:
    .space 128
