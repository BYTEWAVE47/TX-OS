/*
 * TX/OS - boot/floppy/stage1-fat.S
 * 512-byte first-stage loader for a FAT12 floppy boot sector.
 *
 * A floppy boot sector must contain a BPB in bytes 3..61, so this variant
 * reserves that area and starts its code at offset 0x3E.  make_disk.py
 * patches the real BPB (including the EB 3C 90 jump) over bytes 0..61.
 *
 * The loader copies the stage-2 loader (eight sectors, LBA 1..8) to
 * 0000:7E00 and jumps there.  Sector reads prefer the INT 13h LBA packet
 * interface and fall back to CHS using the geometry reported by the BIOS.
 */
    .section .text
    .code16
    .org 62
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
    call init_geo

    movw $1, %si                    /* first stage-2 sector (LBA) */
    movw $8, %di                    /* eight sectors */
    movw $0x7E00, %bx               /* destination, ES = 0 */
1:
    movw %si, %ax
    call read_sector
    jc 2f
    addw $512, %bx
    incw %si
    decw %di
    jnz 1b

    movb drive, %dl
    ljmp $0x0000, $0x7E00

2:
    movw $msg_error, %si
    call puts16
    cli
    hlt
    jmp 2b

/*
 * init_geo - detect LBA packet support and the CHS geometry.
 * All registers are preserved.  Defaults (18 sectors/track, 2 heads)
 * match a 1.44 MiB floppy if the BIOS cannot report geometry.
 */
init_geo:
    pushw %ax
    pushw %bx
    pushw %cx
    pushw %dx

    movb $0x41, %ah
    movw $0x55AA, %bx
    movb drive, %dl
    int $0x13
    jc 1f
    cmpw $0xAA55, %bx
    jne 1f
    testb $0x01, %cl                /* bit 0: packet interface */
    jz 1f
    movb $1, lba_ok
1:
    movb $0x08, %ah
    movb drive, %dl
    int $0x13
    jc 2f
    andb $0x3F, %cl
    jz 2f
    movb %cl, spt
    incb %dh
    jz 2f
    movb %dh, heads
2:
    popw %dx
    popw %cx
    popw %bx
    popw %ax
    ret

/*
 * read_sector - read one 512-byte sector.
 * In:  AX = LBA, ES:BX = buffer, DS = 0
 * Out: CF set on failure.  All registers are preserved.
 */
read_sector:
    pushw %ax
    pushw %bx
    pushw %cx
    pushw %dx
    pushw %si
    pushw %di
    pushw %bp
    pushw %ds
    movw %ax, io_lba
    movw $3, %bp                    /* three attempts */

1:
    cmpb $0, lba_ok
    je 3f
    movw $0x0010, 0x0500            /* packet size */
    movw $0x0001, 0x0502            /* one sector */
    movw %bx, 0x0504
    movw %es, 0x0506
    movw io_lba, %ax
    movw %ax, 0x0508
    movw $0, 0x050A
    movw $0, 0x050C
    movw $0, 0x050E
    movb $0x42, %ah
    movb drive, %dl
    movw $0x0500, %si
    int $0x13
    jnc 5f
    jmp 4f

3:  /* CHS fallback: sector = LBA % spt + 1, head/cylinder from track. */
    movw io_lba, %ax
    xorw %dx, %dx
    divw spt
    incb %dl
    movb %dl, temp                  /* sector number */
    xorw %dx, %dx
    divw heads                      /* AX = cylinder, DX = head */
    movb %al, %ch                   /* cylinder low */
    movb %ah, %al                   /* cylinder high bits -> CL 7..6 */
    andb $0x03, %al
    shlb $6, %al
    orb temp, %al
    movb %al, %cl
    movb drive, %dl
    movw $0x0201, %ax
    int $0x13
    jnc 5f

4:  xorw %ax, %ax                   /* reset the drive, then retry */
    movb drive, %dl
    int $0x13
    decw %bp
    jnz 1b
    stc
    jmp 6f
5:  clc
6:
    popw %ds
    popw %bp
    popw %di
    popw %si
    popw %dx
    popw %cx
    popw %bx
    popw %ax
    ret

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

    .align 2
io_lba:     .word 0
spt:        .word 18
heads:      .word 2
drive:      .byte 0
lba_ok:     .byte 0
temp:       .byte 0
msg_error:
    .asciz "TX/OS boot error\r\n"

    .org 510
    .word 0xAA55
