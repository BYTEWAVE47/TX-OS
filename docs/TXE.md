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
Both paths return to the shell.  An image is limited to roughly 500 KiB and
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
| `0x0F` | `TXE_SYS_VERSION` | none | TXE ABI version (`1` for 0.5) |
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
`SETUP.TXE`.
