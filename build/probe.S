/*
 * Temporary DOSBox-X INT 13h diagnostic boot sector.
 * Prints drive, geometry, and read status codes.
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
    movb %dl, drive

    movw $msg_drive, %si
    call puts16
    movb drive, %al
    call puthex8
    movw $msg_crlf, %si
    call puts16

    /* INT 13h AH=08: get drive parameters. */
    movb $0x08, %ah
    movb drive, %dl
    int $0x13
    movb %ah, stat
    pushfw
    popw %ax
    movw %ax, flags
    movb %ch, geom_ch
    movb %cl, geom_cl
    movb %dh, geom_dh
    movb %dl, geom_dl

    movw $msg_geom, %si
    call puts16
    movw $msg_ah, %si
    call puts16
    movb stat, %al
    call puthex8
    movw $msg_ch, %si
    call puts16
    movb geom_ch, %al
    call puthex8
    movw $msg_cl, %si
    call puts16
    movb geom_cl, %al
    call puthex8
    movw $msg_dh, %si
    call puts16
    movb geom_dh, %al
    call puthex8
    movw $msg_dl, %si
    call puts16
    movb geom_dl, %al
    call puthex8
    movw $msg_cf, %si
    call puts16
    movw flags, %ax
    andw $1, %ax
    call puthex8
    movw $msg_crlf, %si
    call puts16

    /* CHS read of LBA 1 = track 0, head 0, sector 2. */
    movb $0x02, %ah
    movb $1, %al
    movb $0, %ch
    movb $2, %cl
    movb $0, %dh
    movb drive, %dl
    movw $0x7E00, %bx
    int $0x13
    movb %ah, stat
    pushfw
    popw %ax
    movw %ax, flags
    movw $msg_chs, %si
    call puts16
    movw $msg_ah, %si
    call puts16
    movb stat, %al
    call puthex8
    movw $msg_cf, %si
    call puts16
    movw flags, %ax
    andw $1, %ax
    call puthex8
    movw $msg_data, %si
    call puts16
    movb 0x7E00, %al
    call puthex8
    movw $msg_crlf, %si
    call puts16

    /* INT 13h extensions check. */
    movb $0x41, %ah
    movw $0x55AA, %bx
    movb drive, %dl
    int $0x13
    movb %ah, stat
    pushfw
    popw %ax
    movw %ax, flags
    movw %bx, ext_bx
    movw $msg_ext, %si
    call puts16
    movw $msg_ah, %si
    call puts16
    movb stat, %al
    call puthex8
    movw $msg_bx, %si
    call puts16
    movw ext_bx, %ax
    xchgb %ah, %al
    call puthex8
    movw ext_bx, %ax
    call puthex8
    movw $msg_cf, %si
    call puts16
    movw flags, %ax
    andw $1, %ax
    call puthex8
    movw $msg_crlf, %si
    call puts16

    /* LBA read through AH=42h at 0x0500. */
    movw $0x0010, 0x0500
    movw $1, 0x0502
    movw $0x7E00, 0x0504
    movw $0, 0x0506
    movl $1, 0x0508
    movl $0, 0x050C
    movb $0x42, %ah
    movb drive, %dl
    movw $0x0500, %si
    int $0x13
    movb %ah, stat
    pushfw
    popw %ax
    movw %ax, flags
    movw $msg_lba, %si
    call puts16
    movw $msg_ah, %si
    call puts16
    movb stat, %al
    call puthex8
    movw $msg_cf, %si
    call puts16
    movw flags, %ax
    andw $1, %ax
    call puthex8
    movw $msg_data, %si
    call puts16
    movb 0x7E00, %al
    call puthex8
    movw $msg_crlf, %si
    call puts16

halt:
    cli
    hlt
    jmp halt

puts16:
    pushw %ax
    pushw %bx
    pushw %si
1:
    lodsb
    testb %al, %al
    jz 2f
    movb $0x0E, %ah
    movw $0x0007, %bx
    int $0x10
    jmp 1b
2:
    popw %si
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
    movb $0x0E, %ah
    movw $0x0007, %bx
    int $0x10
    ret

    .align 2
drive:      .byte 0
stat:       .byte 0
flags:      .word 0
geom_ch:    .byte 0
geom_cl:    .byte 0
geom_dh:    .byte 0
geom_dl:    .byte 0
ext_bx:     .word 0

msg_drive:  .asciz "drive="
msg_geom:   .asciz "geom "
msg_chs:    .asciz "chs "
msg_ext:    .asciz "ext "
msg_lba:    .asciz "lba "
msg_ah:     .asciz "ah="
msg_ch:     .asciz " ch="
msg_cl:     .asciz " cl="
msg_dh:     .asciz " dh="
msg_dl:     .asciz " dl="
msg_bx:     .asciz " bx="
msg_cf:     .asciz " cf="
msg_data:   .asciz " data="
msg_crlf:   .asciz "\r\n"

    .org 510
    .word 0xAA55
