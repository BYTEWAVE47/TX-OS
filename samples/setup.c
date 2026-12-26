/*
 * TX/OS - samples/setup.c
 * SETUP.TXE - install TX/OS onto a partitioned FAT hard disk from an
 * install disk (normally the 1.44 MiB boot floppy, A:).
 *
 * What it does:
 *   - copies every file and folder from the install source root to the
 *     target drive root (creating missing directories, overwriting files);
 *   - copies stage 2 (LBA 1..8), the TXK1 header (LBA 9) and the kernel
 *     (LBA 10..) from the source disk to the target disk;
 *   - writes the hard-disk MBR boot code (bytes 0..445) from the code
 *     embedded at build time, preserving the target partition table and
 *     boot signature in bytes 446..511.
 *
 * The target must be an already partitioned and FAT-formatted mounted drive
 * (normally C: on an ATA disk) whose partition starts after the loader area.
 * Raw writes go through INT 30h TXE_SYS_READ_SECTORS / WRITE_SECTORS.
 *
 * Usage: SETUP [/Y] [target [source]]
 *        SETUP /?
 */
#include "txe.h"
#include "setup_stage1.h"

/* Filled by setup_entry.S from EDX at program entry. */
const char *setup_args;

/* Provide the small compiler-support routines GCC may emit calls to. */
void *memcpy(void *dst, const void *src, size_t count)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (count--)
        *d++ = *s++;
    return dst;
}

void *memset(void *dst, int value, size_t count)
{
    uint8_t *d = (uint8_t *)dst;
    while (count--)
        *d++ = (uint8_t)value;
    return dst;
}

void *memmove(void *dst, const void *src, size_t count)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d < s) {
        while (count--)
            *d++ = *s++;
    } else if (d > s) {
        d += count;
        s += count;
        while (count--)
            *--d = *--s;
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t count)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    while (count--) {
        if (*pa != *pb)
            return (int)*pa - (int)*pb;
        ++pa;
        ++pb;
    }
    return 0;
}

static uint32_t s_len(const char *s)
{
    uint32_t n = 0;
    while (s[n])
        ++n;
    return n;
}

static void s_copy(char *dst, const char *src)
{
    while ((*dst++ = *src++) != 0) {
    }
}

static void m_copy(void *dst, const void *src, uint32_t count)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (count--)
        *d++ = *s++;
}

static char upper_char(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

/* ------------------------------------------------------------------------
 * INT 30h wrappers
 * ------------------------------------------------------------------------ */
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

static void txe_exit(uint32_t code)
{
    (void)txe_call(TXE_SYS_EXIT, code & 0xFFu, 0, 0, 0);
    for (;;) {
    }
}

static void con_putc(char c)
{
    (void)txe_call(TXE_SYS_PUTC, (uint8_t)c, 0, 0, 0);
}

static void con_puts(const char *s)
{
    uint32_t n = s_len(s);
    if (n)
        (void)txe_call(TXE_SYS_WRITE, 0, n, (uint32_t)s, 0);
}

static void con_uint(uint32_t value)
{
    char buf[11];
    int i = 0;
    if (value == 0) {
        con_putc('0');
        return;
    }
    while (value > 0) {
        buf[i++] = (char)('0' + (value % 10u));
        value /= 10u;
    }
    while (i > 0)
        con_putc(buf[--i]);
}

static void con_kib(uint32_t bytes)
{
    con_uint(bytes / 1024u);
    con_puts(" KiB");
}

static void con_field(const char *s, uint32_t width)
{
    uint32_t n = s_len(s);
    con_puts(s);
    while (n < width) {
        con_putc(' ');
        ++n;
    }
}

static const char *error_text(int32_t err)
{
    switch (err) {
    case TX_OK:              return "Success";
    case TX_ERR_IO:          return "General I/O error";
    case TX_ERR_NOMEM:       return "Out of memory";
    case TX_ERR_INVAL:       return "Invalid parameter";
    case TX_ERR_NOENT:       return "File not found";
    case TX_ERR_EXIST:       return "File already exists";
    case TX_ERR_NOTDIR:      return "Path is not a directory";
    case TX_ERR_ISDIR:       return "Access denied - is a directory";
    case TX_ERR_FULL:        return "Insufficient disk space or table full";
    case TX_ERR_NOTEMPTY:    return "Directory not empty";
    case TX_ERR_UNSUPPORTED: return "Not supported";
    case TX_ERR_BUSY:        return "Device or file busy";
    case TX_ERR_PERM:        return "Access denied";
    case TX_ERR_NODEV:       return "Device not present";
    case TX_ERR_NOFS:        return "No filesystem on drive";
    case TX_ERR_BADFS:       return "Invalid filesystem";
    case TX_ERR_RANGE:       return "Value out of range";
    case TX_ERR_TIMEOUT:     return "Device timeout";
    case TX_ERR_CANCEL:      return "Cancelled by user";
    case TX_ERR_NAMETOOLONG: return "Path is too long";
    case TX_ERR_BADNAME:     return "Invalid file name";
    case TX_ERR_EOF:         return "End of file";
    default:                 return "Unknown error";
    }
}

static int32_t raw_read_sector(char drive, uint32_t lba, void *buffer)
{
    return txe_call(TXE_SYS_READ_SECTORS, (uint8_t)drive, lba,
                    (uint32_t)buffer, 1);
}

static int32_t raw_write_sector(char drive, uint32_t lba, const void *buffer)
{
    return txe_call(TXE_SYS_WRITE_SECTORS, (uint8_t)drive, lba,
                    (uint32_t)buffer, 1);
}

static int32_t disk_info(char drive, txe_disk_info_t *info)
{
    memset(info, 0, sizeof(*info));
    return txe_call(TXE_SYS_DISKINFO, (uint8_t)drive, 0, (uint32_t)info, 0);
}

static bool file_exists(const char *path)
{
    txe_stat_t st;
    int32_t rc = txe_call(TXE_SYS_STAT, 0, (uint32_t)&st, (uint32_t)path, 0);
    return rc == TX_OK && !st.is_dir;
}

static void setup_file_path(char drive, char *out)
{
    out[0] = drive;
    out[1] = ':';
    out[2] = '\\';
    s_copy(out + 3, "SETUP.TXE");
}

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void print_usage(void)
{
    con_puts("Usage: SETUP [/Y] [target [source]]\r\n");
    con_puts("  target   drive to install to, e.g. C:  (asked if omitted)\r\n");
    con_puts("  source   install disk to copy from, e.g. A: (auto-detected)\r\n");
    con_puts("  /Y       do not ask for confirmation\r\n");
    con_puts("The target must be a partitioned FAT disk whose partition\r\n");
    con_puts("starts after the TX/OS loader area (well past LBA 202 for\r\n");
    con_puts("the current kernel; LBA 2048 is standard).\r\n");
}

/* ------------------------------------------------------------------------
 * Drive listing / path helpers
 * ------------------------------------------------------------------------ */
static uint32_t list_drives(void)
{
    uint32_t count = 0;
    char letter;
    for (letter = 'A'; letter <= 'Z'; ++letter) {
        txe_disk_info_t info;
        if (disk_info(letter, &info) != TX_OK)
            continue;
        ++count;
        con_puts("  ");
        con_putc(letter);
        con_puts(":  ");
        con_field(info.device, 8);
        con_uint(info.sector_count / 2048u);
        con_puts(" MB  ");
        if (info.partition_lba == 0) {
            con_field("superfloppy", 16);
        } else {
            char pbuf[24];
            uint32_t i = 0;
            uint32_t v = info.partition_lba;
            char digits[11];
            int d = 0;
            s_copy(pbuf, "part LBA ");
            i = s_len(pbuf);
            if (v == 0)
                digits[d++] = '0';
            while (v > 0) {
                digits[d++] = (char)('0' + (v % 10u));
                v /= 10u;
            }
            while (d > 0)
                pbuf[i++] = digits[--d];
            pbuf[i] = 0;
            con_field(pbuf, 16);
        }
        if (info.free_known) {
            con_puts("  ");
            con_puts("free ");
            con_kib(info.free_bytes);
        }
        if (info.read_only)
            con_puts("  [RO]");
        con_puts("\r\n");
    }
    if (count == 0)
        con_puts("  (no mounted drives)\r\n");
    return count;
}

static bool parse_drive(const char *text, uint32_t length, char *out)
{
    char c;
    while (length > 0 && (*text == ' ' || *text == '\t')) {
        ++text;
        --length;
    }
    while (length > 0 && (text[length - 1] == ' ' || text[length - 1] == '\t'))
        --length;
    if (length == 0)
        return false;
    c = upper_char(text[0]);
    if (c < 'A' || c > 'Z')
        return false;
    if (length == 2 && text[1] == ':') {
        *out = c;
        return true;
    }
    if (length == 1) {
        *out = c;
        return true;
    }
    return false;
}

static bool find_source_drive(char target, char *source_out)
{
    char path[16];
    char letter;
    char current = 0;
    char cwd[260];
    txe_disk_info_t info;

    /* The install floppy (A:, then B:) wins when it holds SETUP.TXE. */
    for (letter = 'A'; letter <= 'B'; ++letter) {
        if (letter == target)
            continue;
        setup_file_path(letter, path);
        if (disk_info(letter, &info) == TX_OK && file_exists(path)) {
            *source_out = letter;
            return true;
        }
    }

    /* Otherwise prefer the current drive if it holds SETUP.TXE. */
    if (txe_call(TXE_SYS_GETCWD, 0, sizeof(cwd), (uint32_t)cwd, 0) == TX_OK &&
        cwd[0] >= 'A' && cwd[0] <= 'Z') {
        current = cwd[0];
        if (current != target) {
            setup_file_path(current, path);
            if (file_exists(path)) {
                *source_out = current;
                return true;
            }
        }
    }

    for (letter = 'A'; letter <= 'Z'; ++letter) {
        if (letter == target)
            continue;
        setup_file_path(letter, path);
        if (disk_info(letter, &info) == TX_OK && file_exists(path)) {
            *source_out = letter;
            return true;
        }
    }
    return false;
}

static bool path_join(char *out, uint32_t cap, const char *base,
                      const char *name)
{
    uint32_t bl = s_len(base);
    uint32_t nl = s_len(name);
    if (bl + nl + 1u > cap)
        return false;
    m_copy(out, base, bl);
    m_copy(out + bl, name, nl + 1u);
    return true;
}

static bool path_join_dir(char *out, uint32_t cap, const char *base,
                          const char *name)
{
    uint32_t bl = s_len(base);
    uint32_t nl = s_len(name);
    if (bl + nl + 2u > cap)
        return false;
    m_copy(out, base, bl);
    m_copy(out + bl, name, nl);
    out[bl + nl] = '\\';
    out[bl + nl + 1u] = 0;
    return true;
}

/* ------------------------------------------------------------------------
 * File tree copy
 * ------------------------------------------------------------------------ */
static uint8_t file_buffer[2048];

static int32_t copy_file(const char *src_path, const char *dst_path,
                         uint32_t size)
{
    int32_t src_handle;
    int32_t dst_handle;
    int32_t rc;

    src_handle = txe_call(TXE_SYS_OPEN, TXE_OPEN_READ, 0,
                          (uint32_t)src_path, 0);
    if (src_handle < 0)
        return src_handle;

    dst_handle = txe_call(TXE_SYS_OPEN,
                          TXE_OPEN_WRITE | TXE_OPEN_CREATE | TXE_OPEN_TRUNCATE,
                          0, (uint32_t)dst_path, 0);
    if (dst_handle < 0) {
        (void)txe_call(TXE_SYS_CLOSE, (uint32_t)src_handle, 0, 0, 0);
        return dst_handle;
    }

    for (;;) {
        int32_t got = txe_call(TXE_SYS_READ, (uint32_t)src_handle,
                               sizeof(file_buffer),
                               (uint32_t)file_buffer, 0);
        uint32_t offset = 0;
        if (got < 0) {
            (void)txe_call(TXE_SYS_CLOSE, (uint32_t)dst_handle, 0, 0, 0);
            (void)txe_call(TXE_SYS_CLOSE, (uint32_t)src_handle, 0, 0, 0);
            return got;
        }
        if (got == 0)
            break;
        while (offset < (uint32_t)got) {
            int32_t wrote = txe_call(TXE_SYS_WRITE_FILE,
                                     (uint32_t)dst_handle,
                                     (uint32_t)got - offset,
                                     (uint32_t)(file_buffer + offset), 0);
            if (wrote < 0) {
                (void)txe_call(TXE_SYS_CLOSE, (uint32_t)dst_handle, 0, 0, 0);
                (void)txe_call(TXE_SYS_CLOSE, (uint32_t)src_handle, 0, 0, 0);
                return wrote;
            }
            if (wrote == 0) {
                (void)txe_call(TXE_SYS_CLOSE, (uint32_t)dst_handle, 0, 0, 0);
                (void)txe_call(TXE_SYS_CLOSE, (uint32_t)src_handle, 0, 0, 0);
                return TX_ERR_IO;
            }
            offset += (uint32_t)wrote;
        }
    }

    rc = txe_call(TXE_SYS_CLOSE, (uint32_t)dst_handle, 0, 0, 0);
    if (rc == TX_OK)
        rc = txe_call(TXE_SYS_CLOSE, (uint32_t)src_handle, 0, 0, 0);
    if (rc < 0)
        return rc;

    con_puts("  ");
    con_puts(dst_path);
    con_puts(" (");
    con_uint(size);
    con_puts(" bytes)\r\n");
    return TX_OK;
}

static int32_t copy_tree(const char *src_dir, const char *dst_dir,
                         uint32_t depth, uint32_t *file_count,
                         uint32_t *dir_count)
{
    int32_t dir_handle;
    int32_t rc;

    if (depth > 8u)
        return TX_ERR_RANGE;
    dir_handle = txe_call(TXE_SYS_OPENDIR, 0, 0, (uint32_t)src_dir, 0);
    if (dir_handle < 0)
        return dir_handle;

    for (;;) {
        txe_dirent_t entry;
        char src_path[260];
        char dst_path[260];

        rc = txe_call(TXE_SYS_READDIR, (uint32_t)dir_handle, 0,
                      (uint32_t)&entry, 0);
        if (rc == 0)
            break;
        if (rc < 0) {
            (void)txe_call(TXE_SYS_CLOSEDIR, (uint32_t)dir_handle, 0, 0, 0);
            return rc;
        }
        if (entry.attr & 0x08u)             /* volume label */
            continue;
        if (!path_join(src_path, sizeof(src_path), src_dir, entry.name) ||
            !path_join(dst_path, sizeof(dst_path), dst_dir, entry.name)) {
            (void)txe_call(TXE_SYS_CLOSEDIR, (uint32_t)dir_handle, 0, 0, 0);
            return TX_ERR_NAMETOOLONG;
        }

        if (entry.is_dir) {
            char src_child[260];
            char dst_child[260];
            int32_t mk;

            mk = txe_call(TXE_SYS_MKDIR, 0, 0, (uint32_t)dst_path, 0);
            if (mk != TX_OK && mk != TX_ERR_EXIST) {
                (void)txe_call(TXE_SYS_CLOSEDIR, (uint32_t)dir_handle, 0, 0, 0);
                return mk;
            }
            if (!path_join_dir(src_child, sizeof(src_child), src_dir,
                               entry.name) ||
                !path_join_dir(dst_child, sizeof(dst_child), dst_dir,
                               entry.name)) {
                (void)txe_call(TXE_SYS_CLOSEDIR, (uint32_t)dir_handle, 0, 0, 0);
                return TX_ERR_NAMETOOLONG;
            }
            if (mk == TX_OK) {
                con_puts("  ");
                con_puts(dst_path);
                con_puts("\\\r\n");
                ++(*dir_count);
            }
            rc = copy_tree(src_child, dst_child, depth + 1u, file_count,
                           dir_count);
            if (rc < 0) {
                (void)txe_call(TXE_SYS_CLOSEDIR, (uint32_t)dir_handle, 0, 0, 0);
                return rc;
            }
        } else {
            rc = copy_file(src_path, dst_path, entry.size);
            if (rc < 0) {
                (void)txe_call(TXE_SYS_CLOSEDIR, (uint32_t)dir_handle, 0, 0, 0);
                return rc;
            }
            ++(*file_count);
        }
    }

    (void)txe_call(TXE_SYS_CLOSEDIR, (uint32_t)dir_handle, 0, 0, 0);
    return TX_OK;
}

/* ------------------------------------------------------------------------
 * Boot-area install
 * ------------------------------------------------------------------------ */
static uint8_t sector_buffer[512];

static int32_t copy_sector(char src, char dst, uint32_t lba)
{
    int32_t rc = raw_read_sector(src, lba, sector_buffer);
    if (rc != TX_OK) {
        con_puts("Read error at LBA ");
        con_uint(lba);
        con_puts(" on ");
        con_putc(src);
        con_puts(":: ");
        con_puts(error_text(rc));
        con_puts("\r\n");
        return rc;
    }
    rc = raw_write_sector(dst, lba, sector_buffer);
    if (rc != TX_OK) {
        con_puts("Write error at LBA ");
        con_uint(lba);
        con_puts(" on ");
        con_putc(dst);
        con_puts(":: ");
        con_puts(error_text(rc));
        con_puts("\r\n");
        return rc;
    }
    return TX_OK;
}

static bool mbr_has_partition(const uint8_t *mbr, uint32_t partition_lba)
{
    uint32_t i;
    if (mbr[510] != 0x55 || mbr[511] != 0xAA)
        return false;
    for (i = 0; i < 4u; ++i) {
        const uint8_t *entry = mbr + 446u + i * 16u;
        uint8_t type = entry[4];
        uint32_t lba = read_le32(entry + 8);
        uint32_t count = read_le32(entry + 12);
        if (type != 0 && count != 0 && lba == partition_lba)
            return true;
    }
    return false;
}

/* ------------------------------------------------------------------------
 * Entry point (called from setup_entry.S)
 * ------------------------------------------------------------------------ */
void setup_main(void)
{
    const char *args = setup_args ? setup_args : "";
    char target = 0;
    char source = 0;
    bool source_given = false;
    bool assume_yes = false;
    char token[16];
    uint32_t tlen = 0;
    const char *p = args;
    uint32_t arg_index = 0;
    txe_disk_info_t target_info;
    txe_disk_info_t source_info;
    uint8_t header[512];
    uint32_t kernel_len;
    uint32_t kernel_sectors;
    uint32_t loader_end;
    uint32_t lba;
    int32_t rc;

    con_puts("\r\nTX/OS SETUP 0.7 - install TX/OS to a hard disk\r\n\r\n");

    /* Parse the space-separated command tail. */
    while (*p) {
        while (*p == ' ' || *p == '\t')
            ++p;
        if (!*p)
            break;
        tlen = 0;
        while (*p && *p != ' ' && *p != '\t' && tlen + 1u < sizeof(token))
            token[tlen++] = *p++;
        token[tlen] = 0;
        while (*p && *p != ' ' && *p != '\t')
            ++p;                            /* discard overlong token tail */

        ++arg_index;
        if (arg_index == 1 && token[0] == '/' && token[1] == '?') {
            print_usage();
            txe_exit(0);
        }
        if ((token[0] == '/' || token[0] == '-') &&
            (token[1] == 'Y' || token[1] == 'y') && token[2] == 0) {
            assume_yes = true;
            continue;
        }
        if (!target) {
            if (!parse_drive(token, s_len(token), &target)) {
                con_puts("SETUP: invalid target drive '");
                con_puts(token);
                con_puts("'.\r\n");
                print_usage();
                txe_exit(1);
            }
        } else if (!source_given) {
            if (!parse_drive(token, s_len(token), &source)) {
                con_puts("SETUP: invalid source drive '");
                con_puts(token);
                con_puts("'.\r\n");
                print_usage();
                txe_exit(1);
            }
            source_given = true;
        } else {
            con_puts("SETUP: too many arguments.\r\n");
            print_usage();
            txe_exit(1);
        }
    }

    if (!target) {
        con_puts("Mounted drives:\r\n");
        (void)list_drives();
        con_puts("\r\nInstall TX/OS to which drive? ");
        {
            char line[64];
            int32_t n = txe_call(TXE_SYS_READLINE, 0, sizeof(line),
                                 (uint32_t)line, 0);
            if (n < 0) {
                con_puts("\r\nCancelled.\r\n");
                txe_exit(0);
            }
            if (!parse_drive(line, (uint32_t)n, &target)) {
                con_puts("SETUP: no valid drive entered; nothing done.\r\n");
                txe_exit(1);
            }
        }
        con_puts("\r\n");
    }

    /* Validate target. */
    rc = disk_info(target, &target_info);
    if (rc != TX_OK) {
        con_puts("SETUP: drive ");
        con_putc(target);
        con_puts(": is not available: ");
        con_puts(error_text(rc));
        con_puts("\r\n");
        txe_exit(1);
    }
    if (target_info.read_only) {
        con_puts("SETUP: drive ");
        con_putc(target);
        con_puts(": is read-only.\r\n");
        txe_exit(1);
    }
    if (target_info.sector_size != 512u) {
        con_puts("SETUP: drive ");
        con_putc(target);
        con_puts(": does not use 512-byte sectors.\r\n");
        txe_exit(1);
    }
    if (target_info.partition_lba == 0) {
        con_puts("SETUP: drive ");
        con_putc(target);
        con_puts(": is a superfloppy (no partition table).\r\n");
        con_puts("Install to a partitioned FAT hard disk such as C:.\r\n");
        txe_exit(1);
    }

    /* Find and validate source. */
    if (!source_given) {
        if (!find_source_drive(target, &source)) {
            con_puts("SETUP: cannot find SETUP.TXE on any other mounted "
                     "drive.\r\n");
            con_puts("Specify the source drive, e.g. SETUP C: A:\r\n");
            txe_exit(1);
        }
    }
    rc = disk_info(source, &source_info);
    if (rc != TX_OK) {
        con_puts("SETUP: source drive ");
        con_putc(source);
        con_puts(": is not available: ");
        con_puts(error_text(rc));
        con_puts("\r\n");
        txe_exit(1);
    }
    if (source_info.sector_size != 512u) {
        con_puts("SETUP: source drive uses an unsupported sector size.\r\n");
        txe_exit(1);
    }
    if (source_info.device_index == target_info.device_index) {
        con_puts("SETUP: source ");
        con_putc(source);
        con_puts(": and target ");
        con_putc(target);
        con_puts(": are on the same disk.\r\n");
        con_puts("Choose a different target or supply another source drive.\r\n");
        txe_exit(1);
    }

    /* Read and validate TXK1 header at LBA 9 of the source. */
    rc = raw_read_sector(source, 9, header);
    if (rc != TX_OK) {
        con_puts("SETUP: cannot read TXK1 header from source: ");
        con_puts(error_text(rc));
        con_puts("\r\n");
        txe_exit(1);
    }
    if (header[0] != 'T' || header[1] != 'X' || header[2] != 'K' ||
        header[3] != '1') {
        con_puts("SETUP: source disk has no TXK1 kernel header at LBA 9.\r\n");
        txe_exit(1);
    }
    kernel_len = read_le32(header + 4);
    if (kernel_len == 0) {
        con_puts("SETUP: source TXK1 header has a zero kernel length.\r\n");
        txe_exit(1);
    }
    kernel_sectors = (kernel_len + 511u) / 512u;
    if (kernel_sectors == 0 || kernel_sectors > 896u) {
        con_puts("SETUP: source kernel length is out of range.\r\n");
        txe_exit(1);
    }
    loader_end = 10u + kernel_sectors;
    if (loader_end > target_info.partition_lba) {
        con_puts("SETUP: target partition at LBA ");
        con_uint(target_info.partition_lba);
        con_puts(" is too close to the start of the disk.\r\n");
        con_puts("TX/OS needs LBAs 0-");
        con_uint(loader_end - 1u);
        con_puts(" for its loader and kernel; the target partition must\r\n");
        con_puts("start at LBA ");
        con_uint(loader_end);
        con_puts(" or later (2048 is standard).\r\n");
        txe_exit(1);
    }
    if (loader_end > target_info.sector_count) {
        con_puts("SETUP: target disk is too small for the kernel.\r\n");
        txe_exit(1);
    }

    /* Check the target MBR partition table describes the mounted drive. */
    rc = raw_read_sector(target, 0, sector_buffer);
    if (rc != TX_OK) {
        con_puts("SETUP: cannot read target MBR: ");
        con_puts(error_text(rc));
        con_puts("\r\n");
        txe_exit(1);
    }
    if (!mbr_has_partition(sector_buffer, target_info.partition_lba)) {
        con_puts("SETUP: target MBR has no partition entry at LBA ");
        con_uint(target_info.partition_lba);
        con_puts(" for drive ");
        con_putc(target);
        con_puts(":.\r\n");
        txe_exit(1);
    }

    /* Print the plan and confirm. */
    con_puts("Source : ");
    con_putc(source);
    con_puts(":  ");
    con_field(source_info.device, 8);
    con_uint(source_info.sector_count / 2048u);
    con_puts(" MB\r\n");
    con_puts("Target : ");
    con_putc(target);
    con_puts(":  ");
    con_field(target_info.device, 8);
    con_uint(target_info.sector_count / 2048u);
    con_puts(" MB, partition LBA ");
    con_uint(target_info.partition_lba);
    con_puts("\r\n");
    con_puts("Files  : copy all files and folders from ");
    con_putc(source);
    con_puts(":\\ to ");
    con_putc(target);
    con_puts(":\\\r\n");
    con_puts("Boot   : write MBR code, stage2 (LBA 1-8), TXK1 (LBA 9), "
             "kernel (LBA 10-");
    con_uint(loader_end - 1u);
    con_puts(")\r\n");

    if (!assume_yes) {
        char answer[16];
        int32_t n;
        con_puts("\r\nProceed with installation? (Y/N) ");
        n = txe_call(TXE_SYS_READLINE, 0, sizeof(answer),
                     (uint32_t)answer, 0);
        if (n <= 0 || upper_char(answer[0]) != 'Y') {
            con_puts("\r\nCancelled.\r\n");
            txe_exit(0);
        }
        con_puts("\r\n");
    }

    /* Copy files first so the boot area is written only after the tree works. */
    con_puts("Copying files...\r\n");
    {
        char src_root[4];
        char dst_root[4];
        uint32_t files = 0;
        uint32_t dirs = 0;

        src_root[0] = source;
        src_root[1] = ':';
        src_root[2] = '\\';
        src_root[3] = 0;
        dst_root[0] = target;
        dst_root[1] = ':';
        dst_root[2] = '\\';
        dst_root[3] = 0;

        rc = copy_tree(src_root, dst_root, 0, &files, &dirs);
        if (rc != TX_OK) {
            con_puts("SETUP: file copy failed: ");
            con_puts(error_text(rc));
            con_puts("\r\n");
            txe_exit(1);
        }
        con_puts("  copied ");
        con_uint(files);
        con_puts(" file(s) and ");
        con_uint(dirs);
        con_puts(" new folder(s).\r\n");
    }

    /* Copy stage 2, TXK1 header, and kernel sectors. */
    con_puts("Installing boot loader and kernel...\r\n");
    for (lba = 1; lba <= 8u; ++lba) {
        rc = copy_sector(source, target, lba);
        if (rc != TX_OK) {
            con_puts("SETUP: stage2 copy failed.\r\n");
            txe_exit(1);
        }
    }
    rc = copy_sector(source, target, 9);
    if (rc != TX_OK) {
        con_puts("SETUP: TXK1 header copy failed.\r\n");
        txe_exit(1);
    }
    for (lba = 10u; lba < loader_end; ++lba) {
        rc = copy_sector(source, target, lba);
        if (rc != TX_OK) {
            con_puts("SETUP: kernel copy failed.\r\n");
            txe_exit(1);
        }
    }

    /* Write the MBR code last, preserving the target partition table. */
    rc = raw_read_sector(target, 0, sector_buffer);
    if (rc != TX_OK) {
        con_puts("SETUP: cannot re-read target MBR: ");
        con_puts(error_text(rc));
        con_puts("\r\n");
        txe_exit(1);
    }
    m_copy(sector_buffer, setup_mbr_code, sizeof(setup_mbr_code));
    rc = raw_write_sector(target, 0, sector_buffer);
    if (rc != TX_OK) {
        con_puts("SETUP: cannot write target MBR: ");
        con_puts(error_text(rc));
        con_puts("\r\n");
        txe_exit(1);
    }

    /* Quick read-back sanity check of the boot area. */
    rc = raw_read_sector(target, 0, header);
    if (rc != TX_OK || memcmp(header, setup_mbr_code, sizeof(setup_mbr_code)) != 0 ||
        header[510] != 0x55 || header[511] != 0xAA) {
        con_puts("SETUP: MBR verification failed.\r\n");
        txe_exit(1);
    }
    rc = raw_read_sector(target, 9, header);
    if (rc != TX_OK || header[0] != 'T' || header[1] != 'X' ||
        header[2] != 'K' || header[3] != '1') {
        con_puts("SETUP: kernel header verification failed.\r\n");
        txe_exit(1);
    }

    con_puts("\r\nDone. TX/OS is installed on ");
    con_putc(target);
    con_puts(":.\r\n");
    con_puts("Reboot, then boot from the hard disk (BOOT-HDD.BAT or 'boot C:').\r\n");
    txe_exit(0);
}
