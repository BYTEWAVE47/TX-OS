/*
 * TX/OS - kernel/fs/fs.c
 * Drive table, DOS path normalization, wildcard directory iteration, and
 * thin wrappers around the shared FAT12/FAT16/FAT32 driver.
 */
#include "kernel/fs/fs.h"
#include "hal/block/block.h"
#include "boot/multiboot.h"
#include "kstring.h"
#include "kprintf.h"

typedef struct fs_drive_state {
    bool     mounted;
    uint8_t  letter_index;       /* 0='A' ... 25='Z' */
    hal_block_device_t *device;
    uint32_t partition_lba;
    fat32_t  fat;
    char     cwd[FS_CWD_MAX];
} fs_drive_state_t;

static fs_drive_state_t drives[FS_MAX_DRIVES];
static uint8_t current_drive = 2;   /* C: */
static uint32_t mounted_drives;

static uint16_t read_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static bool is_drive_letter(char c)
{
    if (c >= 'a' && c <= 'z')
        return true;
    return c >= 'A' && c <= 'Z';
}

static uint8_t letter_to_index(char c)
{
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    return (uint8_t)(c - 'A');
}

char fs_current_drive_letter(void)
{
    return (char)('A' + current_drive);
}

bool fs_drive_mounted(uint8_t drive_index)
{
    return drive_index < FS_MAX_DRIVES && drives[drive_index].mounted;
}

static int mount_at(uint32_t letter_index, hal_block_device_t *device,
                    uint32_t partition_lba)
{
    fs_drive_state_t *d;
    tx_status_t rc;

    if (letter_index >= FS_MAX_DRIVES || !device)
        return TX_ERR_INVAL;
    if (drives[letter_index].mounted)
        return TX_ERR_EXIST;

    d = &drives[letter_index];
    kmemset(d, 0, sizeof(*d));
    d->letter_index = (uint8_t)letter_index;
    d->device = device;
    d->partition_lba = partition_lba;
    d->cwd[0] = '\\';
    d->cwd[1] = 0;

    rc = fat32_mount(&d->fat, device, partition_lba);
    if (rc != TX_OK) {
        d->fat.mounted = false;
        return rc;
    }
    d->mounted = true;
    ++mounted_drives;
    klog("fs", "%c: mounted on %s, partition LBA %u, FAT%u, %u clusters",
         (char)('A' + letter_index), device->name, partition_lba,
         d->fat.fat_bits, d->fat.cluster_count);
    return TX_OK;
}

static int assign_next_drive(hal_block_device_t *device,
                             uint32_t partition_lba, bool floppy_class)
{
    uint32_t i;
    uint32_t first = floppy_class ? 0u : 2u;

    for (i = first; i < FS_MAX_DRIVES; ++i) {
        if (!drives[i].mounted) {
            int rc = mount_at(i, device, partition_lba);
            if (rc == TX_OK) {
                if (mounted_drives == 1)
                    current_drive = (uint8_t)i;
                return rc;
            }
            return rc;
        }
    }
    return TX_ERR_FULL;
}

static bool has_fat_type(uint8_t type)
{
    switch (type) {
    case 0x01:                 /* FAT12 */
    case 0x04: case 0x06: case 0x0E:             /* FAT16 */
    case 0x11: case 0x14: case 0x16: case 0x1E:  /* hidden FAT12/16 */
    case 0x0B: case 0x0C: case 0x1B: case 0x1C:  /* FAT32 */
        return true;
    default:
        return false;
    }
}

static int scan_block_device(hal_block_device_t *device)
{
    uint8_t sector[FAT32_SECTOR_SIZE];
    tx_status_t rc;
    bool tried = false;
    uint32_t i;
    bool sig55aa;
    bool looks_superfloppy;
    bool partitioned = false;

    rc = hal_block_read(device, 0, 1, sector);
    if (rc != TX_OK) {
        klog("fs", "%s: sector 0 read failed (%d)", device->name, (int)rc);
        return rc;
    }
    klog("fs", "%s: %u sectors, signature %02X%02X",
         device->name, device->sector_count, sector[510], sector[511]);

    looks_superfloppy = (sector[0] == 0xEB || sector[0] == 0xE9) &&
                        read_le16(sector + 11) == 512u &&
                        sector[13] != 0 && (sector[13] & (sector[13] - 1u)) == 0;
    if (looks_superfloppy) {
        int mrc = assign_next_drive(device, 0, device->removable);
        if (mrc == TX_OK)
            return TX_OK;
        klog("fs", "%s: superfloppy mount failed (%d)", device->name, mrc);
        tried = true;
    }

    sig55aa = sector[510] == 0x55 && sector[511] == 0xAA;
    if (sig55aa) {
        for (i = 0; i < 4; ++i) {
            const uint8_t *entry = sector + 446 + i * 16;
            uint8_t type = entry[4];
            uint32_t lba = read_le32(entry + 8);
            uint32_t count = read_le32(entry + 12);
            if (type != 0 || count != 0)
                partitioned = true;
            if (!has_fat_type(type) || count == 0)
                continue;
            klog("fs", "%s: partition %u type %02X LBA %u count %u",
                 device->name, i, type, lba, count);
            tried = true;
            if (lba >= device->sector_count)
                continue;
            {
                int mrc = assign_next_drive(device, lba, false);
                if (mrc == TX_OK)
                    return TX_OK;
                klog("fs", "%s: mount at LBA %u failed (%d)",
                     device->name, lba, mrc);
            }
        }
    }

    if (!tried && (!partitioned || looks_superfloppy)) {
        if (assign_next_drive(device, 0, device->removable) == TX_OK)
            return TX_OK;
    }
    return TX_ERR_NOFS;
}

int fs_init(void)
{
    uint32_t i;
    uint32_t count;

    kmemset(drives, 0, sizeof(drives));
    mounted_drives = 0;
    current_drive = 2;
    for (i = 0; i < FS_MAX_DRIVES; ++i) {
        drives[i].cwd[0] = '\\';
        drives[i].cwd[1] = 0;
    }

    count = hal_block_count();
    for (i = 0; i < count; ++i) {
        hal_block_device_t *dev = hal_block_get(i);
        if (!dev)
            continue;
        (void)scan_block_device(dev);
    }

    if (mounted_drives == 0) {
        klog("fs", "No FAT volume found (A:/B: reserved for removable media)");
        return TX_ERR_NOFS;
    }
    return TX_OK;
}

uint32_t fs_drive_count(void) { return mounted_drives; }
bool fs_has_drives(void) { return mounted_drives != 0; }
uint8_t fs_current_drive(void) { return current_drive; }

int fs_set_drive(char letter)
{
    uint8_t idx;
    if (!is_drive_letter(letter))
        return TX_ERR_INVAL;
    idx = letter_to_index(letter);
    if (!drives[idx].mounted)
        return TX_ERR_NODEV;
    current_drive = idx;
    return TX_OK;
}

static tx_status_t normalize_path(const char *input, char *out, size_t out_size)
{
    uint32_t out_len = 1;
    const char *p;

    if (!input || !out || out_size < 3)
        return TX_ERR_INVAL;
    out[0] = '\\';
    out[1] = 0;
    p = input;

    while (*p) {
        char comp[FAT32_NAME_MAX];
        uint32_t comp_len = 0;
        uint8_t raw83[FAT32_NAME_LEN];

        while (*p == '\\' || *p == '/')
            ++p;
        if (!*p)
            break;
        while (*p && *p != '\\' && *p != '/') {
            if (comp_len + 1 >= sizeof(comp))
                return TX_ERR_NAMETOOLONG;
            comp[comp_len++] = *p++;
        }
        comp[comp_len] = 0;

        if (comp_len == 1 && comp[0] == '.')
            continue;
        if (comp_len == 2 && comp[0] == '.' && comp[1] == '.') {
            if (out_len > 1) {
                uint32_t i = out_len;
                while (i > 0 && out[i - 1] != '\\')
                    --i;
                out_len = (i > 1) ? i - 1 : 1;
                out[out_len] = 0;
            }
            continue;
        }

        kstrupr(comp);
        if (!fat32_name_to_83(comp, raw83))
            return TX_ERR_BADNAME;

        {
            uint32_t needed = comp_len + (out_len > 1 ? 1u : 0u);
            if (out_len + needed >= out_size)
                return TX_ERR_NAMETOOLONG;
        }
        if (out_len > 1)
            out[out_len++] = '\\';
        kmemcpy(out + out_len, comp, comp_len + 1);
        out_len += comp_len;
    }
    if (out_len == 0) {
        out[0] = '\\';
        out[1] = 0;
    }
    return TX_OK;
}

static tx_status_t resolve_on_drive(uint8_t drive_index, const char *path,
                                    char *absolute, size_t absolute_size)
{
    char combined[FS_CWD_MAX];
    tx_status_t rc;

    if (drive_index >= FS_MAX_DRIVES || !drives[drive_index].mounted)
        return TX_ERR_NODEV;
    if (!path)
        path = "";
    if (*path == '\\' || *path == '/') {
        rc = normalize_path(path, absolute, absolute_size);
    } else if (*path == 0) {
        rc = normalize_path(drives[drive_index].cwd, absolute, absolute_size);
    } else {
        const char *cwd = drives[drive_index].cwd;
        size_t cwd_len = kstrlen(cwd);
        size_t path_len = kstrlen(path);
        if (cwd_len + path_len + 2 >= sizeof(combined))
            return TX_ERR_NAMETOOLONG;
        if (cwd_len == 1 && cwd[0] == '\\') {
            combined[0] = '\\';
            kstrcpy(combined + 1, path);
        } else {
            kstrcpy(combined, cwd);
            combined[cwd_len] = '\\';
            kstrcpy(combined + cwd_len + 1, path);
        }
        rc = normalize_path(combined, absolute, absolute_size);
    }
    return rc;
}

int fs_resolve_path(const char *path, uint8_t *drive_out,
                    char *absolute_out, size_t absolute_size)
{
    uint8_t drive = current_drive;
    const char *rest;
    tx_status_t rc;

    if (!path || !drive_out || !absolute_out)
        return TX_ERR_INVAL;
    rest = path;
    if (path[0] && path[1] == ':' && is_drive_letter(path[0])) {
        drive = letter_to_index(path[0]);
        rest = path + 2;
    }
    if (!drives[drive].mounted)
        return TX_ERR_NODEV;
    rc = resolve_on_drive(drive, rest, absolute_out, absolute_size);
    if (rc == TX_OK)
        *drive_out = drive;
    return rc;
}

int fs_chdir(const char *path)
{
    uint8_t drive;
    char absolute[FS_CWD_MAX];
    fat32_stat_t st;
    int rc;

    if (!path)
        return TX_ERR_INVAL;
    if (path[0] && path[1] == ':' && is_drive_letter(path[0]) &&
        path[2] == 0) {
        return fs_set_drive(path[0]);
    }

    rc = fs_resolve_path(path, &drive, absolute, sizeof(absolute));
    if (rc != TX_OK)
        return rc;
    rc = fat32_stat(&drives[drive].fat, absolute, &st);
    if (rc != TX_OK)
        return rc;
    if (!st.is_dir)
        return TX_ERR_NOTDIR;
    kstrncpy(drives[drive].cwd, absolute, sizeof(drives[drive].cwd) - 1);
    drives[drive].cwd[sizeof(drives[drive].cwd) - 1] = 0;
    current_drive = drive;
    return TX_OK;
}

int fs_getcwd(char *buffer, size_t size)
{
    return fs_getcwd_for(current_drive, buffer, size);
}

int fs_getcwd_for(uint8_t drive_index, char *buffer, size_t size)
{
    if (!buffer || size < 4)
        return TX_ERR_INVAL;
    if (drive_index >= FS_MAX_DRIVES || !drives[drive_index].mounted)
        return TX_ERR_NODEV;
    ksnprintf(buffer, size, "%c:%s", (char)('A' + drive_index),
              drives[drive_index].cwd);
    return TX_OK;
}

static uint8_t map_open_flags(uint8_t flags)
{
    uint8_t fat_flags = 0;
    if (flags & FS_OPEN_WRITE)
        fat_flags |= FAT32_OPEN_WRITE;
    if (flags & FS_OPEN_CREATE)
        fat_flags |= FAT32_OPEN_CREATE;
    if (flags & FS_OPEN_TRUNCATE)
        fat_flags |= FAT32_OPEN_TRUNCATE;
    return fat_flags;
}

int fs_open(const char *path, uint8_t flags, fs_file_t *file)
{
    uint8_t drive;
    char absolute[FS_CWD_MAX];
    int rc;

    if (!path || !file)
        return TX_ERR_INVAL;
    rc = fs_resolve_path(path, &drive, absolute, sizeof(absolute));
    if (rc != TX_OK)
        return rc;
    kmemset(file, 0, sizeof(*file));
    rc = fat32_open(&drives[drive].fat, absolute, map_open_flags(flags),
                    &file->fat);
    if (rc != TX_OK)
        return rc;
    file->drive = drive;
    file->open = true;
    return TX_OK;
}

int fs_read(fs_file_t *file, void *buffer, uint32_t count)
{
    if (!file || !file->open)
        return TX_ERR_INVAL;
    return fat32_read(&file->fat, buffer, count);
}

int fs_write(fs_file_t *file, const void *buffer, uint32_t count)
{
    if (!file || !file->open)
        return TX_ERR_INVAL;
    return fat32_write(&file->fat, buffer, count);
}

int fs_seek(fs_file_t *file, int32_t offset, int whence)
{
    if (!file || !file->open)
        return TX_ERR_INVAL;
    return fat32_seek(&file->fat, offset, whence);
}

int fs_close(fs_file_t *file)
{
    int rc;
    if (!file || !file->open)
        return TX_ERR_INVAL;
    rc = fat32_close(&file->fat);
    file->open = false;
    return rc;
}

int fs_stat(const char *path, fs_stat_t *out)
{
    uint8_t drive;
    char absolute[FS_CWD_MAX];
    fat32_stat_t st;
    int rc;

    if (!path || !out)
        return TX_ERR_INVAL;
    rc = fs_resolve_path(path, &drive, absolute, sizeof(absolute));
    if (rc != TX_OK)
        return rc;
    rc = fat32_stat(&drives[drive].fat, absolute, &st);
    if (rc != TX_OK)
        return rc;
    kmemset(out, 0, sizeof(*out));
    out->attr = st.attr;
    out->is_dir = st.is_dir;
    out->size = st.size;
    out->first_cluster = st.first_cluster;
    out->date = st.date;
    out->time = st.time;
    {
        const char *base = kstrrchr(absolute, '\\');
        base = base ? base + 1 : absolute;
        kstrncpy(out->name, base, sizeof(out->name) - 1);
        out->name[sizeof(out->name) - 1] = 0;
    }
    return TX_OK;
}

int fs_delete(const char *path)
{
    uint8_t drive;
    char absolute[FS_CWD_MAX];
    int rc = fs_resolve_path(path, &drive, absolute, sizeof(absolute));
    if (rc != TX_OK)
        return rc;
    return fat32_delete(&drives[drive].fat, absolute);
}

int fs_mkdir(const char *path)
{
    uint8_t drive;
    char absolute[FS_CWD_MAX];
    int rc = fs_resolve_path(path, &drive, absolute, sizeof(absolute));
    if (rc != TX_OK)
        return rc;
    return fat32_mkdir(&drives[drive].fat, absolute);
}

int fs_rename(const char *path, const char *newname)
{
    uint8_t drive;
    char absolute[FS_CWD_MAX];
    int rc;

    if (!newname || !*newname)
        return TX_ERR_INVAL;
    if (kstrchr(newname, '\\') || kstrchr(newname, '/') ||
        kstrchr(newname, ':'))
        return TX_ERR_BADNAME;
    rc = fs_resolve_path(path, &drive, absolute, sizeof(absolute));
    if (rc != TX_OK)
        return rc;
    return fat32_rename(&drives[drive].fat, absolute, newname);
}

/* DOS-style wildcard matching, including the common "*.*" all-files form
 * and short name display without a dot. */
static bool dos_pattern_match(const char *pattern, const char *name)
{
    char pat[FAT32_NAME_MAX];
    char upper_name[FAT32_NAME_MAX];
    size_t plen;

    if (!pattern || !name)
        return false;
    kstrncpy(pat, pattern, sizeof(pat) - 1);
    pat[sizeof(pat) - 1] = 0;
    kstrupr(pat);
    if (kstrcmp(pat, "*.*") == 0)
        return true;

    kstrncpy(upper_name, name, sizeof(upper_name) - 1);
    upper_name[sizeof(upper_name) - 1] = 0;
    kstrupr(upper_name);

    if (kwildmatch(pat, upper_name))
        return true;

    plen = kstrlen(pat);
    if (plen > 2 && pat[plen - 2] == '.' && pat[plen - 1] == '*') {
        pat[plen - 2] = 0;
        if (kwildmatch(pat, upper_name))
            return true;
        {
            char base[FAT32_NAME_MAX];
            const char *dot = kstrchr(upper_name, '.');
            size_t n = dot ? (size_t)(dot - upper_name) : kstrlen(upper_name);
            if (n >= sizeof(base))
                n = sizeof(base) - 1;
            kmemcpy(base, upper_name, n);
            base[n] = 0;
            return kwildmatch(pat, base);
        }
    }
    return false;
}

static bool valid_pattern(const char *pattern)
{
    uint32_t len;
    bool seen_dot = false;
    uint32_t base = 0, ext = 0;

    if (!pattern)
        return false;
    len = kstrlen(pattern);
    if (len == 0 || len > 12)
        return false;
    while (*pattern) {
        uint8_t c = (uint8_t)*pattern++;
        if (c == '.') {
            if (seen_dot || base == 0)
                return false;
            seen_dot = true;
            continue;
        }
        if (c >= 'a' && c <= 'z')
            c = (uint8_t)(c - 'a' + 'A');
        if (c != '*' && c != '?' &&
            !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '$' || c == '%' || c == '\'' || c == '-' ||
              c == '_' || c == '@' || c == '~' || c == '!' ||
              c == '(' || c == ')' || c == '{' || c == '}' ||
              c == '^' || c == '#' || c == '&' || c == '`'))
            return false;
        if (!seen_dot) {
            if (++base > 8)
                return false;
        } else {
            if (++ext > 3)
                return false;
        }
    }
    return true;
}

static int open_wildcard(uint8_t drive, const char *parent_path,
                         bool parent_is_cwd, const char *pattern,
                         fs_dir_iter_t *iter)
{
    char absolute[FS_CWD_MAX];
    tx_status_t rc;

    if (!valid_pattern(pattern))
        return TX_ERR_BADNAME;
    if (parent_is_cwd) {
        kstrncpy(absolute, drives[drive].cwd, sizeof(absolute) - 1);
        absolute[sizeof(absolute) - 1] = 0;
        rc = TX_OK;
    } else {
        rc = resolve_on_drive(drive, parent_path, absolute, sizeof(absolute));
    }
    if (rc != TX_OK)
        return rc;

    rc = fat32_opendir(&drives[drive].fat, absolute, &iter->fat);
    if (rc != TX_OK)
        return rc;
    iter->open = true;
    iter->drive = drive;
    iter->filter = true;
    kstrncpy(iter->pattern, pattern, sizeof(iter->pattern) - 1);
    iter->pattern[sizeof(iter->pattern) - 1] = 0;
    kstrupr(iter->pattern);
    return TX_OK;
}

int fs_opendir(const char *spec, fs_dir_iter_t *iter)
{
    uint8_t drive = current_drive;
    const char *rest;
    const char *last_sep;
    const char *pat;
    bool has_wildcard = false;
    tx_status_t rc;

    if (!spec || !iter)
        return TX_ERR_INVAL;
    kmemset(iter, 0, sizeof(*iter));
    rest = spec;
    if (spec[0] && spec[1] == ':' && is_drive_letter(spec[0])) {
        drive = letter_to_index(spec[0]);
        rest = spec + 2;
    }
    if (!drives[drive].mounted)
        return TX_ERR_NODEV;

    last_sep = NULL;
    {
        const char *p;
        for (p = rest; *p; ++p) {
            if (*p == '\\' || *p == '/')
                last_sep = p;
            else if (*p == '*' || *p == '?')
                has_wildcard = true;
        }
    }
    pat = last_sep ? last_sep + 1 : rest;
    if (*pat && (kstrchr(pat, '*') || kstrchr(pat, '?')))
        has_wildcard = true;

    if (has_wildcard) {
        char parent[FS_CWD_MAX];
        bool parent_is_cwd = false;
        if (!*pat)
            return TX_ERR_BADNAME;
        if (!last_sep) {
            parent_is_cwd = true;
            parent[0] = 0;
        } else {
            size_t plen = (size_t)(last_sep - rest);
            if (plen >= sizeof(parent))
                return TX_ERR_NAMETOOLONG;
            if (plen == 0) {
                if (*rest == '\\' || *rest == '/') {
                    parent[0] = '\\';
                    parent[1] = 0;
                } else {
                    parent_is_cwd = true;
                    parent[0] = 0;
                }
            } else {
                kmemcpy(parent, rest, plen);
                parent[plen] = 0;
            }
        }
        rc = open_wildcard(drive, parent, parent_is_cwd, pat, iter);
        return rc;
    }

    {
        char absolute[FS_CWD_MAX];
        fat32_stat_t st;
        rc = resolve_on_drive(drive, rest, absolute, sizeof(absolute));
        if (rc != TX_OK)
            return rc;
        rc = fat32_stat(&drives[drive].fat, absolute, &st);
        if (rc != TX_OK)
            return rc;
        if (!st.is_dir)
            return TX_ERR_NOTDIR;
        rc = fat32_opendir(&drives[drive].fat, absolute, &iter->fat);
        if (rc != TX_OK)
            return rc;
    }
    iter->open = true;
    iter->drive = drive;
    iter->filter = false;
    return TX_OK;
}

int fs_readdir(fs_dir_iter_t *iter, fs_stat_t *entry)
{
    if (!iter || !iter->open || !entry)
        return TX_ERR_INVAL;
    for (;;) {
        fat32_dir_entry_t fat_entry;
        int rc = fat32_readdir(&iter->fat, &fat_entry);
        if (rc <= 0)
            return rc;
        if (iter->filter && !dos_pattern_match(iter->pattern, fat_entry.name))
            continue;
        kmemset(entry, 0, sizeof(*entry));
        kstrncpy(entry->name, fat_entry.name, sizeof(entry->name) - 1);
        entry->name[sizeof(entry->name) - 1] = 0;
        entry->attr = fat_entry.attr;
        entry->is_dir = (fat_entry.attr & FAT32_ATTR_DIRECTORY) != 0;
        entry->size = fat_entry.size;
        entry->first_cluster = fat_entry.first_cluster;
        entry->date = fat_entry.date;
        entry->time = fat_entry.time;
        return 1;
    }
}

int fs_closedir(fs_dir_iter_t *iter)
{
    int rc;
    if (!iter || !iter->open)
        return TX_ERR_INVAL;
    rc = fat32_closedir(&iter->fat);
    iter->open = false;
    return rc;
}

uint32_t fs_free_bytes(uint8_t drive_index, bool *known)
{
    if (drive_index >= FS_MAX_DRIVES || !drives[drive_index].mounted) {
        if (known) *known = false;
        return 0;
    }
    return fat32_free_bytes(&drives[drive_index].fat, known);
}

int fs_drive_device(uint8_t drive_index, hal_block_device_t **device_out,
                    uint32_t *partition_lba_out)
{
    if (drive_index >= FS_MAX_DRIVES || !drives[drive_index].mounted)
        return TX_ERR_NODEV;
    if (device_out)
        *device_out = drives[drive_index].device;
    if (partition_lba_out)
        *partition_lba_out = drives[drive_index].partition_lba;
    return TX_OK;
}
