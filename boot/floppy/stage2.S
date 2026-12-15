/*
 * TX/OS - boot/floppy/stage2.S
 * Second-stage loader for the DOSBox-X image.
 *
 * Fixed image layout (512-byte sectors):
 *   0        stage 1
 *   1..8     this loader
 *   9        TXK1 header: "TXK1", u32 little-endian byte length
 *   10..     flat kernel image (linked at 1 MiB)
 *
 * The loader copies the kernel to 0x10000..0x7FFFF, builds a minimal
 * Multiboot 1 information block at 0x80000, enables A20, enters flat
 * protected mode, copies the image to 1 MiB, and enters the kernel with
 * EAX = 0x2BADB002 and EBX = 0x80000.
 */
    .section .text
    .code16
    .global _start
_start:
    cli
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw $0x9000, %ax
    movw %ax, %ss
    movw $0xF000, %sp               /* 0x9F000, below the EBDA */
    sti
    movb %dl, drive
    call init_geo

    /* Read the TXK1 header into 0x0500. */
    movw $0x0050, %ax
    movw %ax, %es
    xorw %bx, %bx
    movw $9, %ax
    call read_sector
    jc fatal
    xorw %ax, %ax
    movw %ax, %es
    cmpl $0x314B5854, 0x0500        /* "TXK1" little-endian */
    jne fatal
    movl 0x0504, %eax
    testl %eax, %eax
    jz fatal
    movl %eax, kernel_len
    addl $511, %eax
    shrl $9, %eax
    testl %eax, %eax
    jz fatal
    cmpl $896, %eax                 /* 0x10000..0x7FFFF */
    ja fatal
    movw %ax, sectors

    /* Load the kernel image into 0x10000 upward, one sector at a time. */
    movw $0x1000, %ax
    movw %ax, dest_seg
    movw $10, %ax
    movw %ax, next_lba
    movw sectors, %cx
load_loop:
    movw next_lba, %ax
    movw dest_seg, %es
    xorw %bx, %bx
    call read_sector
    jc fatal
    addw $0x20, dest_seg            /* 512 bytes = 32 paragraphs */
    incw next_lba
    loop load_loop

    xorw %ax, %ax
    movw %ax, %es

    /* Ask the BIOS for memory above 1 MiB, in KiB. */
    movw $0x8800, %ax
    int $0x15
    jc 1f
    testw %ax, %ax
    jz 1f
    movw %ax, mem_upper
    jmp 2f
1:
    movw $8192, mem_upper           /* harmless DOSBox-X fallback */
2:

    /* Minimal Multiboot info at 0x80000: flags, mem_lower, mem_upper. */
    movw $0x8000, %ax
    movw %ax, %es
    xorw %di, %di
    movl $1, %es:0(%di)
    movl $640, %es:4(%di)
    xorl %eax, %eax
    movw mem_upper, %ax
    movl %eax, %es:8(%di)
    xorw %ax, %ax
    movw %ax, %es

    call enable_a20_fast
    call a20_test
    cmpb $1, %al
    je a20_ok
    call enable_a20_kbc
    call a20_test
    cmpb $1, %al
    je a20_ok
    jmp fatal

a20_ok:
    cli
    lgdt gdt_desc
    movl %cr0, %eax
    orl $1, %eax
    movl %eax, %cr0
    ljmp $0x08, $pm_entry

    .code32
pm_entry:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movl $0x8FF00, %esp
    cld

    movl $0x10000, %esi
    movl $0x100000, %edi
    movl kernel_len, %ecx
    rep movsb

    movl $0x2BADB002, %eax
    movl $0x80000, %ebx
    movl $0x100000, %ecx
    jmp *%ecx

    .code16
fatal:
    movw $msg_error, %si
    call puts16
    cli
    hlt
    jmp fatal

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

/* Fast A20 through port 92h. */
enable_a20_fast:
    pushw %ax
    inb $0x92, %al
    testb $0x02, %al
    jnz 1f
    orb $0x02, %al
    andb $0xFE, %al
    outb %al, $0x92
1:
    popw %ax
    ret

/* Keyboard-controller A20 fallback. */
enable_a20_kbc:
    pushw %ax
    pushw %cx
    call kbc_wait_write
    movb $0xAD, %al
    outb %al, $0x64
    call kbc_wait_write
    movb $0xD1, %al
    outb %al, $0x64
    call kbc_wait_write
    movb $0xDF, %al
    outb %al, $0x60
    call kbc_wait_write
    movb $0xAE, %al
    outb %al, $0x64
    popw %cx
    popw %ax
    ret

kbc_wait_write:
    pushw %ax
    pushw %cx
    movw $0xFFFF, %cx
1:
    inb $0x64, %al
    testb $0x02, %al
    jz 2f
    loop 1b
2:
    popw %cx
    popw %ax
    ret

/* Return AL = 1 if A20 is enabled, AL = 0 otherwise. */
a20_test:
    pushw %ds
    pushw %si
    pushw %bx
    xorw %ax, %ax
    movw %ax, %ds
    movw $0x0510, %si
    movb $0x5A, (%si)
    movw $0xFFFF, %ax
    movw %ax, %ds
    movb $0xA5, (%si)               /* 0xFFFF:0510 = 0x100500 */
    xorw %ax, %ax
    movw %ax, %ds
    movb (%si), %al
    cmpb $0x5A, %al
    movb $0, %al
    jne 1f
    movb $1, %al
1:
    popw %bx
    popw %si
    popw %ds
    ret

    .align 8
gdt:
    .quad 0x0000000000000000
    .quad 0x00CF9A000000FFFF        /* 0x08: flat 32-bit code */
    .quad 0x00CF92000000FFFF        /* 0x10: flat 32-bit data */
gdt_end:
gdt_desc:
    .word gdt_end - gdt - 1
    .long gdt

    .align 4
drive:      .byte 0
lba_ok:     .byte 0
temp:       .byte 0
sectors:    .word 0
dest_seg:   .word 0
next_lba:   .word 0
mem_upper:  .word 0
io_lba:     .word 0
spt:        .word 18
heads:      .word 2
kernel_len: .long 0

msg_error:
    .asciz "TX/OS kernel load error\r\n"
