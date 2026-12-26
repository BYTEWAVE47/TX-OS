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
#define TXE_MAX_DIR_HANDLES 4u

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
    TXE_SYS_CLEAR      = 0x15,  /* clear the screen */
    TXE_SYS_MKDIR      = 0x16,  /* EDX = path */
    TXE_SYS_OPENDIR    = 0x17,  /* EDX = path; EAX = dir handle */
    TXE_SYS_READDIR    = 0x18,  /* EBX = handle, EDX = txe_dirent_t *;
                                 * EAX = 1 entry, 0 end, or negative error */
    TXE_SYS_CLOSEDIR   = 0x19,  /* EBX = dir handle */
    TXE_SYS_DISKINFO   = 0x1A,  /* BL = drive letter, EDX = txe_disk_info_t * */
    TXE_SYS_READ_SECTORS  = 0x1B, /* BL = drive letter, ECX = LBA,
                                   * EDX = buffer, ESI = sector count */
    TXE_SYS_WRITE_SECTORS = 0x1C, /* BL = drive letter, ECX = LBA,
                                   * EDX = buffer, ESI = sector count */
    TXE_SYS_INPUT_POLL    = 0x1D, /* EDX = txe_input_event_t *;
                                   * EAX = 1 event, 0 none, negative error */
    TXE_SYS_VESA_INFO     = 0x1E, /* EDX = txe_vesa_info_t * */
    TXE_SYS_VESA_MODE_ENUM = 0x1F,/* EBX = index, EDX = txe_vesa_mode_t *;
                                   * EAX = 1 entry, 0 end, negative error */
    TXE_SYS_VESA_MODE_INFO = 0x20,/* EBX = mode, EDX = txe_vesa_mode_t * */
    TXE_SYS_VESA_SET_MODE  = 0x21,/* EBX = mode number from enumeration */
    TXE_SYS_VESA_RESTORE_TEXT = 0x22 /* no arguments; back to text console */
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

typedef struct txe_dirent {
    char     name[16];
    uint8_t  attr;
    uint8_t  is_dir;
    uint16_t reserved;
    uint32_t size;
    uint32_t first_cluster;
    uint16_t date;
    uint16_t time;
} txe_dirent_t;

typedef struct txe_disk_info {
    uint32_t device_index;
    uint32_t sector_count;
    uint32_t partition_lba;
    uint32_t sector_size;
    uint32_t free_bytes;
    char     device[16];
    uint8_t  read_only;
    uint8_t  removable;
    uint8_t  free_known;
    uint8_t  reserved;
} txe_disk_info_t;

/*
 * Non-blocking input event (12 bytes, layout matches the kernel HAL event).
 *
 * TXE_SYS_INPUT_POLL dequeues at most one event.  A key press is followed
 * later by a matching release (pressed == 0) carrying the same key/ch;
 * games use the pair for held-key state, while line/character consumers
 * should ignore releases.  Pointer events are relative motion with the
 * button state at the time of the event and have pressed == 0.
 */
typedef struct txe_input_event {
    uint8_t  type;        /* TXE_INPUT_KEY or TXE_INPUT_POINTER */
    uint8_t  modifiers;   /* TXE_MOD_* bits */
    uint16_t key;         /* TXE_KEY_* or TXE_KEY_NONE for a character */
    uint8_t  ch;          /* CP437 byte for ordinary keys, else 0 */
    uint8_t  pressed;     /* 1 = key press, 0 = key release / pointer */
    int16_t  pointer_x;   /* relative pointer X motion (right positive) */
    int16_t  pointer_y;   /* relative pointer Y motion (down positive) */
    uint8_t  buttons;     /* TXE_BUTTON_* bits */
    uint8_t  reserved;
} txe_input_event_t;

#define TXE_INPUT_KEY     1u
#define TXE_INPUT_POINTER 2u

#define TXE_MOD_SHIFT 0x01u
#define TXE_MOD_CTRL  0x02u
#define TXE_MOD_ALT   0x04u
#define TXE_MOD_CAPS  0x08u
#define TXE_MOD_EXT   0x10u

#define TXE_BUTTON_LEFT   0x01u
#define TXE_BUTTON_RIGHT  0x02u
#define TXE_BUTTON_MIDDLE 0x04u

/* key values match the HAL special-key codes */
enum txe_key_code {
    TXE_KEY_NONE = 0,
    TXE_KEY_ESCAPE = 0x100,
    TXE_KEY_UP,
    TXE_KEY_DOWN,
    TXE_KEY_LEFT,
    TXE_KEY_RIGHT,
    TXE_KEY_HOME,
    TXE_KEY_END,
    TXE_KEY_PAGEUP,
    TXE_KEY_PAGEDOWN,
    TXE_KEY_INSERT,
    TXE_KEY_DELETE,
    TXE_KEY_F1,
    TXE_KEY_F2,
    TXE_KEY_F3,
    TXE_KEY_F4,
    TXE_KEY_F5,
    TXE_KEY_F6,
    TXE_KEY_F7,
    TXE_KEY_F8,
    TXE_KEY_F9,
    TXE_KEY_F10,
    TXE_KEY_F11,
    TXE_KEY_F12
};

/*
 * VESA graphics access for applications and games.
 *
 * TXE_SYS_VESA_INFO fills the summary below (returns TX_ERR_UNSUPPORTED
 * when the BIOS has no usable VBE).  The kernel console stays in VGA text
 * mode; TXE_SYS_VESA_SET_MODE switches the adapter to one of the linear
 * framebuffer modes reported by TXE_SYS_VESA_MODE_ENUM.  While a graphics
 * mode is active the program may draw directly into the physical
 * framebuffer at `framebuffer` (identity-mapped, ring 0).  The console is
 * not updated during graphics mode; exiting the program (or calling
 * TXE_SYS_VESA_RESTORE_TEXT) switches back to the saved VGA text mode and
 * repaints the kernel console.
 */
typedef struct txe_vesa_info {
    uint16_t version;       /* VBE version in BCD, e.g. 0x0300 */
    uint16_t mode_count;    /* entries available through MODE_ENUM */
    uint16_t current_mode;  /* active VBE mode, or 0xFFFF in text mode */
    uint16_t width;         /* active graphics width, 0 in text mode */
    uint16_t height;        /* active graphics height */
    uint16_t bpp;           /* active bits per pixel */
    uint16_t pitch;         /* active bytes per scanline */
    uint16_t reserved0;
    uint32_t framebuffer;   /* linear framebuffer physical address */
    uint8_t  available;     /* 1 when VBE is usable */
    uint8_t  linear;        /* 1 when the active mode is linear */
    uint8_t  graphics;      /* 1 while a graphics mode is active */
    uint8_t  reserved1;
} txe_vesa_info_t;          /* 24 bytes */

typedef struct txe_vesa_mode {
    uint16_t mode;          /* mode number for TXE_SYS_VESA_SET_MODE */
    uint16_t width;
    uint16_t height;
    uint16_t bpp;
    uint16_t pitch;         /* bytes per scanline */
    uint8_t  memory_model;  /* 4 = packed pixel, 6 = direct colour */
    uint8_t  red_position;
    uint8_t  red_mask;
    uint8_t  green_position;
    uint8_t  green_mask;
    uint8_t  blue_position;
    uint8_t  blue_mask;
    uint8_t  reserved[3];
    uint32_t framebuffer;   /* linear framebuffer physical address */
    uint32_t reserved2;
    uint32_t reserved3;
} txe_vesa_mode_t;          /* 32 bytes */

#endif /* TXOS_TXE_H */
