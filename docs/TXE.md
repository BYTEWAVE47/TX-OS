# TX/OS `.TXE` program interface

A `.TXE` file is a raw 32-bit flat binary, in the spirit of a DOS `.COM`
program.  There are no relocations, headers or shared libraries.  The loader
copies the file to `0x00020000`, sets a fresh 16 KiB stack just below
`0x9E000`, and jumps to the first byte of the image.

## Entry state

| Register | Value |
| --- | --- |
| `EAX` | `0x54584531` (`"TXE1"`) |
| `EDX` | far pointer to the NUL-terminated command tail (may be `""`) |
| `CS`, `DS`, `ES`, `FS`, `GS` | flat 4 GiB ring-0 descriptors |
| `ESP` | top of the program stack, growing down |

A program can return with `RET` or call `INT 0x30` with `AH = TXE_SYS_EXIT`.
Both paths return to the shell.  If the program switched the adapter to a
VESA graphics mode, the kernel switches back to the saved text mode and
repaints the console on exit.  An image is limited to roughly 500 KiB and
its `.bss` is **not** zeroed by the loader; initialize static state explicitly.

This is a trusted, single-address-space model: `.TXE` programs run in ring 0
and can touch kernel memory and I/O ports.  It is an operating-system API,
not a sandbox.

## Calling convention

System calls use `INT 0x30`.  `AH` selects the function; `BL`, `ECX`, `EDX`
and `ESI` carry arguments as listed below.  All other registers are preserved
by the interrupt gate.  `EAX` returns either a non-negative count/value or a
negative `TX_ERR_*` value from `include/error.h`.

```c
static int32_t txe_call(uint8_t fn, uint32_t ebx, uint32_t ecx,
                        uint32_t edx, uint32_t esi)
{
    uint32_t eax = ((uint32_t)fn) << 8;
    __asm__ __volatile__("int $0x30"
                         : "+a"(eax)
                         : "b"(ebx), "c"(ecx), "d"(edx), "S"(esi)
                         : "memory");
    return (int32_t)eax;
}
```

The public constants and structures live in `include/txe.h`.

## System calls

| `AH` | Name | Arguments | Returns |
| --- | --- | --- | --- |
| `0x00` | `TXE_SYS_EXIT` | `BL` = exit code | does not return |
| `0x01` | `TXE_SYS_PUTC` | `BL` = CP437 byte | `0` |
| `0x02` | `TXE_SYS_WRITE` | `EDX` = string, `ECX` = max count | bytes written (stops at NUL) |
| `0x03` | `TXE_SYS_READLINE` | `EDX` = buffer, `ECX` = capacity | line length, or negative on Esc/Ctrl+C |
| `0x04` | `TXE_SYS_OPEN` | `EDX` = path, `EBX` = flags | file handle or negative error |
| `0x05` | `TXE_SYS_READ` | `EBX` = handle, `EDX` = buffer, `ECX` = count | bytes read or negative error |
| `0x06` | `TXE_SYS_WRITE_FILE` | `EBX` = handle, `EDX` = buffer, `ECX` = count | bytes written or negative error |
| `0x07` | `TXE_SYS_CLOSE` | `EBX` = handle | `0` or negative error |
| `0x08` | `TXE_SYS_SEEK` | `EBX` = handle, `ECX` = offset, `EDX` = whence | `0` or negative error |
| `0x09` | `TXE_SYS_ARGS` | none | pointer to command tail |
| `0x0A` | `TXE_SYS_GETCWD` | `EDX` = buffer, `ECX` = size (>= 4) | `0` or negative error |
| `0x0B` | `TXE_SYS_CHDIR` | `EDX` = path | `0` or negative error |
| `0x0C` | `TXE_SYS_STAT` | `EDX` = path, `ECX` = `txe_stat_t *` | `0` or negative error |
| `0x0D` | `TXE_SYS_ALLOC` | `ECX` = bytes | pointer, or `0` (NULL) |
| `0x0E` | `TXE_SYS_FREE` | `EDX` = pointer | `0` |
| `0x0F` | `TXE_SYS_VERSION` | none | TXE ABI version (`2` for 0.7) |
| `0x10` | `TXE_SYS_TICKS` | none | milliseconds since boot |
| `0x11` | `TXE_SYS_SLEEP` | `ECX` = milliseconds | `0` |
| `0x12` | `TXE_SYS_DELETE` | `EDX` = path | `0` or negative error |
| `0x13` | `TXE_SYS_RENAME` | `EDX` = path, `ECX` = new 8.3 name | `0` or negative error |
| `0x14` | `TXE_SYS_SET_DRIVE` | `BL` = drive letter (`'C'`) | `0` or negative error |
| `0x15` | `TXE_SYS_CLEAR` | none | `0` |
| `0x16` | `TXE_SYS_MKDIR` | `EDX` = path | `0` or negative error |
| `0x17` | `TXE_SYS_OPENDIR` | `EDX` = path | directory handle (0-3) or negative error |
| `0x18` | `TXE_SYS_READDIR` | `EBX` = dir handle, `EDX` = `txe_dirent_t *` | `1` = entry, `0` = end, negative error |
| `0x19` | `TXE_SYS_CLOSEDIR` | `EBX` = dir handle | `0` or negative error |
| `0x1A` | `TXE_SYS_DISKINFO` | `BL` = drive letter, `EDX` = `txe_disk_info_t *` | `0` or negative error |
| `0x1B` | `TXE_SYS_READ_SECTORS` | `BL` = drive letter, `ECX` = LBA, `EDX` = buffer, `ESI` = count | `0` or negative error |
| `0x1C` | `TXE_SYS_WRITE_SECTORS` | `BL` = drive letter, `ECX` = LBA, `EDX` = buffer, `ESI` = count | `0` or negative error |
| `0x1D` | `TXE_SYS_INPUT_POLL` | `EDX` = `txe_input_event_t *` | `1` = event dequeued, `0` = queue empty, negative error |
| `0x1E` | `TXE_SYS_VESA_INFO` | `EDX` = `txe_vesa_info_t *` | `TX_OK` (with `available`) or `TX_ERR_UNSUPPORTED` |
| `0x1F` | `TXE_SYS_VESA_MODE_ENUM` | `EBX` = index, `EDX` = `txe_vesa_mode_t *` | `1` = entry filled, `0` = end, negative error |
| `0x20` | `TXE_SYS_VESA_MODE_INFO` | `EBX` = VBE mode number, `EDX` = `txe_vesa_mode_t *` | `TX_OK` or negative error |
| `0x21` | `TXE_SYS_VESA_SET_MODE` | `EBX` = mode number from enumeration | `TX_OK` or negative error |
| `0x22` | `TXE_SYS_VESA_RESTORE_TEXT` | none | `TX_OK` or negative error |

Open flags for `TXE_SYS_OPEN`: `TXE_OPEN_READ = 0x01`,
`TXE_OPEN_WRITE = 0x02`, `TXE_OPEN_CREATE = 0x04`,
`TXE_OPEN_TRUNCATE = 0x08`.  Seek origins: `TXE_SEEK_SET = 0`,
`TXE_SEEK_CUR = 1`, `TXE_SEEK_END = 2`.

`TXE_SYS_WRITE` outputs at most `ECX` bytes and stops at a NUL terminator;
`TXE_SYS_WRITE_FILE` writes exactly the requested count (up to available
space).  File and directory handles are released automatically when the
program exits.  There are 4 directory handles and `TXE_IO_HANDLES` file
handles.

`TXE_SYS_READ_SECTORS` and `TXE_SYS_WRITE_SECTORS` do raw 512-byte sector I/O
on the block device backing a mounted drive.  LBAs are absolute on that
device (not relative to the partition), `ESI` must be 1..1024, and writes
fail on read-only devices or out-of-range LBAs.  Writes bypass the filesystem
cache; do not overwrite a mounted FAT volume's own metadata with them.  This
is what `SETUP.TXE` uses to copy the loader and kernel into the pre-partition
area of a target disk.

## Non-blocking input

`TXE_SYS_READLINE` remains a blocking line reader that waits for Enter.  For
games and interactive tools, `TXE_SYS_INPUT_POLL` dequeues one queued input
event without blocking and fills a 12-byte `txe_input_event_t` (the same
layout as the kernel HAL event):

```c
typedef struct txe_input_event { /* 12 bytes */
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
```

- `TXE_SYS_INPUT_POLL` returns `1` when an event was dequeued, `0` when the
  queue is empty, and a negative `TX_ERR_*` value if `EDX` is NULL.
- Key events arrive in press/release pairs: a press has `pressed == 1` and
  the matching release has `pressed == 0` with the same `key`/`ch`.  Games
  can use the pair to track held keys; line/character consumers should ignore
  releases.
- `key` is `TXE_KEY_NONE` for ordinary character keys (with the CP437 byte
  in `ch`), or one of `TXE_KEY_ESCAPE = 0x100`, `TXE_KEY_UP`, `TXE_KEY_DOWN`,
  `TXE_KEY_LEFT`, `TXE_KEY_RIGHT`, `TXE_KEY_HOME`, `TXE_KEY_END`,
  `TXE_KEY_PAGEUP`, `TXE_KEY_PAGEDOWN`, `TXE_KEY_INSERT`, `TXE_KEY_DELETE`,
  and `TXE_KEY_F1`..`TXE_KEY_F12`.
- `modifiers` holds `TXE_MOD_SHIFT` (`0x01`), `TXE_MOD_CTRL` (`0x02`),
  `TXE_MOD_ALT` (`0x04`), `TXE_MOD_CAPS` (`0x08`) and `TXE_MOD_EXT` (`0x10`).
- Pointer events have `type == TXE_INPUT_POINTER`, relative motion in
  `pointer_x`/`pointer_y` (positive right/down) and `buttons` bits
  `TXE_BUTTON_LEFT` (`0x01`), `TXE_BUTTON_RIGHT` (`0x02`),
  `TXE_BUTTON_MIDDLE` (`0x04`).
- Events come from PS/2 and from USB HID boot keyboards/mice when present.

## VESA graphics

The VGA text console remains the kernel console.  Applications and games can
switch the adapter to a VESA linear-framebuffer mode through these calls,
draw directly to physical memory at `framebuffer`, and restore text mode.
The calls are backed by a real-mode VBE BIOS trampoline; the kernel caches
usable modes (attributes `SUPPORTED|GRAPHICS|LINEAR`, 8/16/24/32 bpp,
packed-pixel or direct-colour) at boot.

```c
typedef struct txe_vesa_info {  /* 24 bytes */
    uint16_t version;       /* VBE version in BCD, e.g. 0x0300 */
    uint16_t mode_count;    /* entries available through MODE_ENUM */
    uint16_t current_mode;  /* active VBE mode, or 0xFFFF in text mode */
    uint16_t width;         /* active graphics width, 0 in text mode */
    uint16_t height;
    uint16_t bpp;
    uint16_t pitch;         /* bytes per scanline */
    uint16_t reserved0;
    uint32_t framebuffer;   /* linear framebuffer physical address */
    uint8_t  available;     /* 1 when VBE is usable */
    uint8_t  linear;        /* 1 when the active mode is linear */
    uint8_t  graphics;      /* 1 while a graphics mode is active */
    uint8_t  reserved1;
} txe_vesa_info_t;

typedef struct txe_vesa_mode {  /* 32 bytes */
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
} txe_vesa_mode_t;
```

- `TXE_SYS_VESA_INFO` zeroes the structure, returns `TX_OK` and sets
  `available = 1` when VBE responded; otherwise it returns
  `TX_ERR_UNSUPPORTED`.  `current_mode` is `0xFFFF` in text mode.
- `TXE_SYS_VESA_MODE_ENUM` fills one cached mode entry (`EBX` = index) and
  returns `1`, or `0` past the end.  `TXE_SYS_VESA_MODE_INFO` looks up a
  specific VBE mode number and returns `TX_OK` or `TX_ERR_UNSUPPORTED` if
  that mode is not a usable cached linear graphics mode.
- `TXE_SYS_VESA_SET_MODE` switches to a mode from the cached list with the
  linear-framebuffer flag.  `EBX` must be a 16-bit mode number; unknown modes
  return `TX_ERR_UNSUPPORTED` and leave the adapter unchanged.
- `TXE_SYS_VESA_RESTORE_TEXT` switches back to the VGA text mode that was
  active at boot and repaints the console; calling it in text mode is a
  harmless no-op returning `TX_OK`.  Exiting the `.TXE` program while in
  graphics mode performs the same restore and console repaint automatically.
- While a graphics mode is active the kernel console is not updated; the
  program owns the framebuffer.  Set `TXE_SYS_VESA_RESTORE_TEXT` before
  printing text if the program wants to continue on the text console.

## Directory entries

`TXE_SYS_READDIR` fills a `txe_dirent_t` and returns `1`; it skips `.`/`..`,
volume labels and LFN entries, and returns `0` at the end.  `attr` is the raw
FAT attribute byte, `is_dir` is 1 for directories, and `name` is a
NUL-terminated 8.3 display name (`NAME.EXT`).

```c
typedef struct txe_stat {       /* 16 bytes */
    uint8_t  attr;
    uint8_t  is_dir;
    uint16_t reserved;
    uint32_t size;
    uint32_t first_cluster;
    uint16_t date;
    uint16_t time;
} txe_stat_t;

typedef struct txe_dirent {     /* 32 bytes */
    char     name[16];
    uint8_t  attr;
    uint8_t  is_dir;
    uint16_t reserved;
    uint32_t size;
    uint32_t first_cluster;
    uint16_t date;
    uint16_t time;
} txe_dirent_t;
```

## Disk information

`TXE_SYS_DISKINFO` works only for mounted drives.  `BL` is the drive letter
(`'A'`..`'Z'`, either case).  `device_index` is the index in the block-device
registry (`0xFFFFFFFF` if not found), `sector_count` is the whole device size
in sectors, and `partition_lba` is 0 for a superfloppy or the partition start
LBA for an MBR partition.  `free_bytes` is valid only when `free_known` is
non-zero.

```c
typedef struct txe_disk_info {  /* 40 bytes */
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
```

## Error values

Errors are negative and defined in `include/error.h`:

| Value | Name | Typical text |
| --- | --- | --- |
| `0` | `TX_OK` | Success |
| `-1` | `TX_ERR_IO` | General I/O error |
| `-2` | `TX_ERR_NOMEM` | Out of memory |
| `-3` | `TX_ERR_INVAL` | Invalid parameter |
| `-4` | `TX_ERR_NOENT` | File not found |
| `-5` | `TX_ERR_EXIST` | File already exists |
| `-6` | `TX_ERR_NOTDIR` | Path is not a directory |
| `-7` | `TX_ERR_ISDIR` | Access denied - is a directory |
| `-8` | `TX_ERR_FULL` | Insufficient disk space or table full |
| `-9` | `TX_ERR_NOTEMPTY` | Directory not empty |
| `-10` | `TX_ERR_UNSUPPORTED` | Not supported |
| `-11` | `TX_ERR_BUSY` | Device or file busy |
| `-12` | `TX_ERR_PERM` | Access denied |
| `-13` | `TX_ERR_NODEV` | Device not present |
| `-14` | `TX_ERR_NOFS` | No filesystem on drive |
| `-15` | `TX_ERR_BADFS` | Invalid filesystem |
| `-16` | `TX_ERR_RANGE` | Value out of range |
| `-17` | `TX_ERR_TIMEOUT` | Device timeout |
| `-18` | `TX_ERR_CANCEL` | Cancelled by user |
| `-19` | `TX_ERR_NAMETOOLONG` | Path is too long |
| `-20` | `TX_ERR_BADNAME` | Invalid file name |
| `-21` | `TX_ERR_EOF` | End of file |
| `-22` | `TX_ERR_UNKNOWN` | Unknown error |

## Building a `.TXE`

`.TXE` programs in this tree are compiled as 32-bit freestanding C or
assembly and linked as a PE image, then flattened with `objcopy`:

```
gcc -m32 -march=i386 -std=c99 -O2 -ffreestanding -fno-builtin -fno-pic \
    -fno-pie -fno-stack-protector -mno-sse -mno-sse2 -mno-80387 -msoft-float \
    -fno-leading-underscore -I include -c samples/setup.c -o build/sample/setup.o
gcc ... -c samples/setup_entry.S -o build/sample/setup_entry.o
ld -m i386pe --image-base 0x1000 --disable-reloc-section \
   -T samples/txe-pe.ld -o build/sample/setup.exe \
   build/sample/setup_entry.o build/sample/setup.o
objcopy -O binary build/sample/setup.exe build/sample/SETUP.TXE
```

`samples/txe-pe.ld` places the flat image at `0x20000`.  The PE image base is
kept at `0x1000` so `objcopy` emits a compact raw binary without a large
leading gap.  `tools/build.ps1` performs these steps for `HELLO.TXE` and
`SETUP.TXE`.  `games/build.ps1` builds `SNAKE.TXE` (`games/snake.c` +
`games/snake_entry.S`) as a standalone example using `TXE_SYS_INPUT_POLL`
and the VESA calls, and packs it into a standard 1.44 MiB FAT12 floppy
image `dist/GAMES.IMG` without modifying the system images.
