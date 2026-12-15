/*
 * TX/OS - txe.h
 * Public interface for TX/OS flat executables (.TXE).
 *
 * A .TXE file is a raw 32-bit flat binary, in the spirit of a DOS .COM
 * program.  The loader copies it to TXE_LOAD_BASE, sets a fresh stack at the
 * top of the conventional-memory window, and enters it at the first byte.
 *
 * At entry:
 *   EAX = TXE_ENTRY_MAGIC ("TXE1")
 *   EDX = pointer to the NUL-terminated command tail (may be empty)
 *   CS, DS, ES, FS, GS = flat 4 GiB descriptors, ring 0
 *   ESP = TXE stack, growing down
 *
 * A program may return with RET, or call INT 0x30 with AH = TXE_SYS_EXIT.
 * Both paths return control to the command interpreter.
 *
 * System calls use INT 0x30.  AH selects the function; other registers
 * carry arguments as documented next to each TXE_SYS_* constant.  EAX is
 * the return value: a non-negative count/pointer success value, or one of
 * the negative TX_ERR_* values from error.h.
 *
 * This is a trusted, single-address-space execution model.  A program can
 * access the entire machine, including kernel memory and I/O ports.  It is
 * an operating-system API, not a sandbox.
 */
#ifndef TXOS_TXE_H
#define TXOS_TXE_H

#include "types.h"
#include "error.h"
#include "config.h"

#define TXE_ENTRY_MAGIC 0x54584531u     /* 'T','X','E','1' */
#define TXE_ENTRY_ADDR  TXE_LOAD_BASE
#define TXE_MAX_HANDLES TXE_IO_HANDLES

/* Open flags (match the kernel FS flags). */
#define TXE_OPEN_READ     0x01u
#define TXE_OPEN_WRITE    0x02u
#define TXE_OPEN_CREATE   0x04u
#define TXE_OPEN_TRUNCATE 0x08u

/* Seek origins. */
#define TXE_SEEK_SET 0
#define TXE_SEEK_CUR 1
#define TXE_SEEK_END 2

/* INT 0x30 system-call numbers, passed in AH. */
enum txe_syscall {
    TXE_SYS_EXIT       = 0x00,  /* BL = exit code; does not return */
    TXE_SYS_PUTC       = 0x01,  /* BL = CP437 byte */
    TXE_SYS_WRITE      = 0x02,  /* EDX = buffer, ECX = count */
    TXE_SYS_READLINE   = 0x03,  /* EDX = buffer, ECX = capacity; EAX = len */
    TXE_SYS_OPEN       = 0x04,  /* EDX = path, EBX = flags; EAX = handle */
    TXE_SYS_READ       = 0x05,  /* EBX = handle, EDX = buf, ECX = count */
    TXE_SYS_WRITE_FILE = 0x06,  /* EBX = handle, EDX = buf, ECX = count */
    TXE_SYS_CLOSE      = 0x07,  /* EBX = handle */
    TXE_SYS_SEEK       = 0x08,  /* EBX = handle, ECX = offset, EDX = whence */
    TXE_SYS_ARGS       = 0x09,  /* EAX = pointer to command tail */
    TXE_SYS_GETCWD     = 0x0A,  /* EDX = buffer, ECX = size */
    TXE_SYS_CHDIR      = 0x0B,  /* EDX = path */
    TXE_SYS_STAT       = 0x0C,  /* EDX = path, ECX = txe_stat_t * */
    TXE_SYS_ALLOC      = 0x0D,  /* ECX = bytes; EAX = pointer or NULL */
    TXE_SYS_FREE       = 0x0E,  /* EDX = pointer */
    TXE_SYS_VERSION    = 0x0F,  /* EAX = 0xMMmm (major << 16 | minor) */
    TXE_SYS_TICKS      = 0x10,  /* EAX = milliseconds since boot */
    TXE_SYS_SLEEP      = 0x11,  /* ECX = milliseconds */
    TXE_SYS_DELETE     = 0x12,  /* EDX = path */
    TXE_SYS_RENAME     = 0x13,  /* EDX = path, ECX = new 8.3 name */
    TXE_SYS_SET_DRIVE  = 0x14,  /* BL = drive letter ('C') */
    TXE_SYS_CLEAR      = 0x15   /* clear the screen */
};

typedef struct txe_stat {
    uint8_t  attr;
    uint8_t  is_dir;
    uint16_t reserved;
    uint32_t size;
    uint32_t first_cluster;
    uint16_t date;
    uint16_t time;
} txe_stat_t;

#endif /* TXOS_TXE_H */
