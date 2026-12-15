/*
 * Temporary DOSBox-X INT 13h diagnostic boot sector.
 * Prints 16 result bytes from 0x0600:
 *   0 drive, 1 geom AH, 2 CH, 3 CL, 4 DH, 5 DL,
 *   6 CHS AH, 7 CHS CF, 8 CHS data,
 *   9 ext AH, 10 ext BX low, 11 ext BX high,
 *   12 LBA AH, 13 LBA CF, 14 LBA data, 15 unused.
 */
    .section .text
    .code16
    .global _start
_start:
    cli
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $0x7C00, %sp
    sti
    movw $0x0600, %di
    movb %dl, 0(%di)

    /* Geometry. */
    movb $0x08, %ah
    movb %dl, %dl
    int $0x13
    movb %ah, 1(%di)
    movb %ch, 2(%di)
    movb %cl, 3(%di)
    movb %dh, 4(%di)
    movb %dl, 5(%di)

    /* CHS read of LBA 1. */
    movb $0x02, %ah
    movb $1, %al
    movb $0, %ch
    movb $2, %cl
    movb $0, %dh
    movb 0(%di), %dl
    movw $0x7E00, %bx
    int $0x13
    movb %ah, 6(%di)
    pushfw
    popw %ax
    andb $1, %al
    movb %al, 7(%di)
    movb 0x7E00, %al
    movb %al, 8(%di)

    /* Extensions check. */
    movb $0x41, %ah
    movw $0x55AA, %bx
    movb 0(%di), %dl
    int $0x13
    movb %ah, 9(%di)
    movw %bx, %ax
    movb %al, 10(%di)
    movb %ah, 11(%di)

    /* LBA read of sector 1. */
    movw $0x0010, 0x0500
    movw $1, 0x0502
    movw $0x7E00, 0x0504
    movw $0, 0x0506
    movl $1, 0x0508
    movl $0, 0x050C
    movb $0x42, %ah
    movb 0(%di), %dl
    movw $0x0500, %si
    int $0x13
    movb %ah, 12(%di)
    pushfw
    popw %ax
    andb $1, %al
    movb %al, 13(%di)
    movb 0x7E00, %al
    movb %al, 14(%di)

    movw $0x0600, %si
    movw $16, %cx
1:
    lodsb
    call puthex8
    movb $' ', %al
    call putchar
    loop 1b
    movw $msg_crlf, %si
    call puts16

halt:
    cli
    hlt
    jmp halt

puts16:
    pushw %si
1:
    lodsb
    testb %al, %al
    jz 2f
    call putchar
    jmp 1b
2:
    popw %si
    ret

putchar:
    pushw %ax
    pushw %bx
    movb $0x0E, %ah
    movw $0x0007, %bx
    int $0x10
    popw %bx
    popw %ax
    ret

puthex8:
    pushw %ax
    pushw %bx
    movb %al, %bl
    shrb $4, %al
    call putnib
    movb %bl, %al
    andb $0x0F, %al
    call putnib
    popw %bx
    popw %ax
    ret

putnib:
    addb $'0', %al
    cmpb $'9', %al
    jbe 1f
    addb $7, %al
1:
    call putchar
    ret

msg_crlf: .asciz "\r\n"

    .org 510
    .word 0xAA55
