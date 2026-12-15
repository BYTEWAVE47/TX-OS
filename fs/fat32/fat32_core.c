/*
 * TX/OS - fs/fat32/fat32_core.c
 * Mount, FAT chain management, path resolution, and file I/O.
 * Directory traversal helpers live in fat32_dir.c.
 */
#include "fs/fat32/fat32_internal.h"
#include "kstring.h"

uint16_t fat32_get_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

uint32_t fat32_get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

void fat32_put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)(v >> 8);
}

void fat32_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

bool fat32_is_fat32(const fat32_t *fs)
{
    return fs && fs->fat_bits == 32;
}

bool fat32_is_fixed_root(const fat32_t *fs, uint32_t cluster)
{
    return fs && fs->fat_bits != 32 && cluster == 0;
}

uint32_t fat32_fat_value_mask(const fat32_t *fs)
{
    if (!fs)
        return 0;
    if (fs->fat_bits == 12)
        return 0x0FFFu;
    if (fs->fat_bits == 16)
        return 0xFFFFu;
    return 0x0FFFFFFFu;
}

uint32_t fat32_eoc_value(const fat32_t *fs)
{
    if (!fs)
        return 0;
    if (fs->fat_bits == 12)
        return FAT12_EOC;
    if (fs->fat_bits == 16)
        return FAT16_EOC;
    return FAT32_EOC;
}

bool fat32_value_is_eoc(const fat32_t *fs, uint32_t value)
{
    if (!fs)
        return false;
    if (fs->fat_bits == 12)
        return value >= FAT12_EOC_MIN;
    if (fs->fat_bits == 16)
        return value >= FAT16_EOC_MIN;
    return value >= FAT32_EOC_MIN;
}

uint32_t fat32_dirent_first_cluster(const fat32_raw_entry_t *e)
{
    return ((uint32_t)e->cluster_high << 16) | e->cluster_low;
}

void fat32_dirent_set_first_cluster(fat32_raw_entry_t *e, uint32_t cluster)
{
    e->cluster_high = (uint16_t)((cluster >> 16) & 0xFFFFu);
    e->cluster_low = (uint16_t)(cluster & 0xFFFFu);
}

bool fat32_dirent_is_lfn(const fat32_raw_entry_t *e)
{
    return (e->attr & 0x3Fu) == 0x0Fu;
}

bool fat32_dirent_is_end(const fat32_raw_entry_t *e)
{
    return e->name[0] == 0x00;
}

static bool valid_83_char(uint8_t c)
{
    if (c >= 'A' && c <= 'Z') return true;
    if (c >= '0' && c <= '9') return true;
    switch (c) {
    case '$': case '%': case '\'': case '-': case '_': case '@':
    case '~': case '!': case '(': case ')': case '{': case '}':
    case '^': case '#': case '&': case '`':
        return true;
    default:
        return false;
    }
}

bool fat32_name_to_83(const char *name, uint8_t out[FAT32_NAME_LEN])
{
    uint32_t i;
    uint32_t base_len = 0;
    uint32_t ext_len = 0;
    bool in_ext = false;
    bool seen_dot = false;

    if (!name || !out || !*name)
        return false;
    kmemset(out, ' ', FAT32_NAME_LEN);

    for (i = 0; name[i]; ++i) {
        uint8_t c = (uint8_t)name[i];
        if (c == '.') {
            if (seen_dot || base_len == 0)
                return false;
            seen_dot = true;
            in_ext = true;
            continue;
        }
        if (c >= 'a' && c <= 'z')
            c = (uint8_t)(c - 'a' + 'A');
        if (!valid_83_char(c))
            return false;
        if (!in_ext) {
            if (base_len >= 8)
                return false;
            out[base_len++] = c;
        } else {
            if (ext_len >= 3)
                return false;
            out[8 + ext_len++] = c;
        }
    }

    if (base_len == 0)
        return false;
    if (seen_dot && ext_len == 0)
        return false;
    return true;
}

bool fat32_validate_83_name(const char *name)
{
    uint8_t tmp[FAT32_NAME_LEN];
    return fat32_name_to_83(name, tmp);
}

void fat32_83_to_name(const uint8_t raw[FAT32_NAME_LEN], char out[FAT32_NAME_MAX])
{
    uint32_t pos = 0;
    uint32_t i;

    if (!raw || !out)
        return;
    if (raw[0] == 0x05)
        out[pos++] = (char)0xE5;
    for (i = (raw[0] == 0x05) ? 1 : 0; i < 8 && raw[i] != ' '; ++i)
        out[pos++] = (char)raw[i];
    for (i = 8; i < 11 && raw[i] != ' '; ++i) {
        if (i == 8)
            out[pos++] = '.';
        out[pos++] = (char)raw[i];
    }
    out[pos] = 0;
}

static bool is_root_path(const char *path)
{
    if (!path)
        return true;
    while (*path == '\\' || *path == '/')
        ++path;
    return *path == 0;
}

uint32_t fat32_cluster_size(const fat32_t *fs)
{
    return (uint32_t)fs->sectors_per_cluster * FAT32_SECTOR_SIZE;
}

uint32_t fat32_cluster_lba(const fat32_t *fs, uint32_t cluster)
{
    /* Volume-relative LBA; fat32_read_sector() adds partition_lba. */
    return fs->data_start_sector +
           (cluster - 2u) * fs->sectors_per_cluster;
}

tx_status_t fat32_read_sector(fat32_t *fs, uint32_t lba, void *buffer)
{
    uint32_t absolute;
    if (!fs || !fs->mounted || !fs->device || !buffer)
        return TX_ERR_INVAL;
    if (lba > 0xFFFFFFFFu - fs->partition_lba)
        return TX_ERR_RANGE;
    absolute = fs->partition_lba + lba;
    return hal_block_read(fs->device, absolute, 1, buffer);
}

tx_status_t fat32_write_sector(fat32_t *fs, uint32_t lba, const void *buffer)
{
    uint32_t absolute;
    if (!fs || !fs->mounted || !fs->device || !buffer)
        return TX_ERR_INVAL;
    if (fs->device->read_only)
        return TX_ERR_PERM;
    if (lba > 0xFFFFFFFFu - fs->partition_lba)
        return TX_ERR_RANGE;
    absolute = fs->partition_lba + lba;
    return hal_block_write(fs->device, absolute, 1, buffer);
}

static tx_status_t fat32_scan_free(fat32_t *fs)
{
    uint32_t sector;
    uint32_t free_count = 0;

    if (!fs || !fs->mounted)
        return TX_ERR_INVAL;
    for (sector = 0; sector < fs->fat_size_sectors; ++sector) {
        uint8_t data[FAT32_SECTOR_SIZE];
        uint8_t next[FAT32_SECTOR_SIZE];
        uint32_t base = sector * FAT32_SECTOR_SIZE;
        tx_status_t rc = fat32_read_sector(fs, fs->fat_start_sector + sector,
                                           data);
        if (rc != TX_OK)
            return rc;

        if (fs->fat_bits == 12) {
            uint32_t entry = (base * 2u) / 3u;
            bool next_loaded = false;

            while ((entry * 3u) / 2u < base)
                ++entry;
            for (;;) {
                uint32_t off = (entry * 3u) / 2u;
                uint32_t word;

                if (off >= base + FAT32_SECTOR_SIZE ||
                    entry > fs->max_cluster)
                    break;
                if (off == base + FAT32_SECTOR_SIZE - 1u) {
                    if (!next_loaded) {
                        uint32_t next_sector = sector + 1u;
                        if (next_sector < fs->fat_size_sectors) {
                            rc = fat32_read_sector(fs,
                                fs->fat_start_sector + next_sector, next);
                            if (rc != TX_OK)
                                return rc;
                        } else {
                            kmemset(next, 0, sizeof(next));
                        }
                        next_loaded = true;
                    }
                    word = (uint32_t)data[FAT32_SECTOR_SIZE - 1u] |
                           ((uint32_t)next[0] << 8);
                } else {
                    uint32_t local = off - base;
                    word = (uint32_t)data[local] |
                           ((uint32_t)data[local + 1u] << 8);
                }
                if (entry >= 2u) {
                    if (entry & 1u)
                        word >>= 4;
                    else
                        word &= 0x0FFFu;
                    if (word == 0)
                        ++free_count;
                }
                ++entry;
            }
        } else if (fs->fat_bits == 16) {
            uint32_t i;
            for (i = 0; i < FAT32_SECTOR_SIZE / 2u; ++i) {
                uint32_t entry = base / 2u + i;
                if (entry > fs->max_cluster)
                    break;
                if (entry < 2u)
                    continue;
                if (fat32_get_u16(data + i * 2u) == 0)
                    ++free_count;
            }
        }
    }
    fs->free_count = free_count;
    return TX_OK;
}

int fat32_mount(fat32_t *fs, hal_block_device_t *device, uint32_t partition_lba)
{
    uint8_t boot[FAT32_SECTOR_SIZE];
    uint32_t bps;
    uint32_t spc;
    uint32_t total;
    uint32_t fat_size;
    uint32_t root_entries;
    uint32_t root_dir_sectors;
    uint32_t fat_total;
    uint32_t pre_data;
    uint32_t data_start;
    uint32_t data_sectors;
    uint32_t cluster_count;
    uint32_t fat_entries;
    uint32_t root = 0;
    uint32_t fsinfo = 0;
    uint16_t backup = 0;
    uint8_t fat_bits;
    tx_status_t rc;

    if (!fs || !device)
        return TX_ERR_INVAL;
    kmemset(fs, 0, sizeof(*fs));
    fs->device = device;
    fs->partition_lba = partition_lba;

    if (partition_lba >= device->sector_count)
        return TX_ERR_RANGE;
    rc = hal_block_read(device, partition_lba, 1, boot);
    if (rc != TX_OK)
        return rc;

    if (!(boot[0] == 0xEB || boot[0] == 0xE9))
        return TX_ERR_BADFS;

    bps = fat32_get_u16(boot + 11);
    spc = boot[13];
    if (bps != FAT32_SECTOR_SIZE || spc == 0 || (spc & (spc - 1u)) != 0 ||
        spc > 128)
        return TX_ERR_BADFS;

    fs->bytes_per_sector = (uint16_t)bps;
    fs->sectors_per_cluster = (uint8_t)spc;
    fs->reserved_sectors = fat32_get_u16(boot + 14);
    fs->fat_count = boot[16];
    root_entries = fat32_get_u16(boot + 17);
    total = fat32_get_u16(boot + 19);
    if (total == 0)
        total = fat32_get_u32(boot + 32);
    fat_size = fat32_get_u16(boot + 22);
    if (fat_size == 0)
        fat_size = fat32_get_u32(boot + 36);

    if (fs->reserved_sectors == 0 || fs->fat_count == 0 ||
        fs->fat_count > 4 || fat_size == 0 || total == 0)
        return TX_ERR_BADFS;
    if (total > device->sector_count - partition_lba)
        return TX_ERR_BADFS;
    if (root_entries > 0xFFFFu / 32u)
        return TX_ERR_BADFS;
    root_dir_sectors = (root_entries * 32u + FAT32_SECTOR_SIZE - 1u) /
                       FAT32_SECTOR_SIZE;

    if (fs->fat_count > 0xFFFFFFFFu / fat_size)
        return TX_ERR_BADFS;
    fat_total = fs->fat_count * fat_size;
    if (fs->reserved_sectors > 0xFFFFFFFFu - fat_total)
        return TX_ERR_BADFS;
    pre_data = fs->reserved_sectors + fat_total;
    if (pre_data > 0xFFFFFFFFu - root_dir_sectors)
        return TX_ERR_BADFS;
    data_start = pre_data + root_dir_sectors;
    if (data_start >= total)
        return TX_ERR_BADFS;

    data_sectors = total - data_start;
    cluster_count = data_sectors / spc;
    if (cluster_count < 1)
        return TX_ERR_BADFS;

    if (cluster_count < 4085u)
        fat_bits = 12;
    else if (cluster_count < 65525u)
        fat_bits = 16;
    else
        fat_bits = 32;

    if (fat_bits == 32) {
        if (root_entries != 0)
            return TX_ERR_BADFS;
        if (cluster_count > 0x0FFFFFF5u)
            return TX_ERR_BADFS;
        root = fat32_get_u32(boot + 44);
        fsinfo = fat32_get_u16(boot + 48);
        backup = fat32_get_u16(boot + 50);
        fat_entries = fat_size * (FAT32_SECTOR_SIZE / 4u);
    } else {
        if (root_entries == 0)
            return TX_ERR_BADFS;
        if (fat_bits == 12) {
            if (fat_size > 0xFFFFFFFFu / (FAT32_SECTOR_SIZE * 2u))
                return TX_ERR_BADFS;
            fat_entries = (fat_size * (FAT32_SECTOR_SIZE * 2u)) / 3u;
        } else {
            if (fat_size > 0xFFFFFFFFu / (FAT32_SECTOR_SIZE / 2u))
                return TX_ERR_BADFS;
            fat_entries = fat_size * (FAT32_SECTOR_SIZE / 2u);
        }
    }
    if (fat_entries < cluster_count + 2u)
        return TX_ERR_BADFS;

    fs->fat_bits = fat_bits;
    fs->fat_size_sectors = fat_size;
    fs->total_sectors = total;
    fs->fat_start_sector = fs->reserved_sectors;
    fs->root_entries = (uint16_t)root_entries;
    fs->root_dir_start_sector = (fat_bits == 32) ? 0 : pre_data;
    fs->root_dir_sectors = (fat_bits == 32) ? 0 : root_dir_sectors;
    fs->data_start_sector = data_start;
    fs->cluster_count = cluster_count;
    fs->max_cluster = cluster_count + 1u;
    fs->root_cluster = root;
    fs->fsinfo_sector = fsinfo;
    fs->backup_boot_sector = backup;
    fs->free_count = 0xFFFFFFFFu;
    fs->next_free = 2;
    fs->fsinfo_valid = false;
    fs->mounted = true;

    if (fat_bits == 32) {
        if (root < 2 || root > fs->max_cluster) {
            fs->mounted = false;
            return TX_ERR_BADFS;
        }
        if (fsinfo >= 1 && fsinfo < fs->reserved_sectors) {
            uint8_t info[FAT32_SECTOR_SIZE];
            rc = fat32_read_sector(fs, fs->fsinfo_sector, info);
            if (rc == TX_OK &&
                fat32_get_u32(info + 0) == FAT32_FSINFO_LEAD &&
                fat32_get_u32(info + 484) == FAT32_FSINFO_MID &&
                fat32_get_u32(info + 508) == FAT32_FSINFO_TRAIL) {
                uint32_t free_count = fat32_get_u32(info + 488);
                uint32_t next_free = fat32_get_u32(info + 492);
                fs->free_count = (free_count <= fs->cluster_count) ?
                                 free_count : 0xFFFFFFFFu;
                fs->next_free = (next_free >= 2 &&
                                 next_free <= fs->max_cluster) ?
                                next_free : 2u;
                fs->fsinfo_valid = true;
            }
        }
    } else {
        rc = fat32_scan_free(fs);
        if (rc != TX_OK) {
            fs->mounted = false;
            return rc;
        }
    }

    fs->mounted = true;
    return TX_OK;
}

int fat32_unmount(fat32_t *fs)
{
    if (!fs)
        return TX_ERR_INVAL;
    fs->mounted = false;
    return TX_OK;
}

uint32_t fat32_free_bytes(fat32_t *fs, bool *known)
{
    uint64_t bytes;
    if (!fs || !fs->mounted) {
        if (known) *known = false;
        return 0;
    }
    if (known)
        *known = fs->free_count != 0xFFFFFFFFu;
    if (fs->free_count == 0xFFFFFFFFu)
        return 0;
    bytes = (uint64_t)fs->free_count * fat32_cluster_size(fs);
    if (bytes > 0xFFFFFFFFu)
        return 0xFFFFFFFFu;
    return (uint32_t)bytes;
}

tx_status_t fat32_fat_get(fat32_t *fs, uint32_t cluster, uint32_t *value)
{
    uint8_t sector[FAT32_SECTOR_SIZE];
    uint8_t next_sector_data[FAT32_SECTOR_SIZE];
    uint32_t byte_offset;
    uint32_t fat_sector;
    uint32_t entry_offset;
    tx_status_t rc;

    if (!fs || !fs->mounted || !value || cluster > fs->max_cluster)
        return TX_ERR_INVAL;

    if (fs->fat_bits == 32) {
        byte_offset = cluster * 4u;
    } else if (fs->fat_bits == 16) {
        byte_offset = cluster * 2u;
    } else {
        byte_offset = cluster + (cluster >> 1);
    }
    fat_sector = byte_offset / FAT32_SECTOR_SIZE;
    entry_offset = byte_offset % FAT32_SECTOR_SIZE;
    if (fat_sector >= fs->fat_size_sectors ||
        fat_sector > 0xFFFFFFFFu - fs->fat_start_sector)
        return TX_ERR_BADFS;
    rc = fat32_read_sector(fs, fs->fat_start_sector + fat_sector, sector);
    if (rc != TX_OK)
        return rc;

    if (fs->fat_bits == 32) {
        *value = fat32_get_u32(sector + entry_offset) & 0x0FFFFFFFu;
    } else if (fs->fat_bits == 16) {
        *value = fat32_get_u16(sector + entry_offset);
    } else {
        uint32_t word;
        if (entry_offset == FAT32_SECTOR_SIZE - 1u) {
            if (fat_sector + 1u >= fs->fat_size_sectors)
                return TX_ERR_BADFS;
            rc = fat32_read_sector(fs, fs->fat_start_sector + fat_sector + 1u,
                                   next_sector_data);
            if (rc != TX_OK)
                return rc;
            word = (uint32_t)sector[FAT32_SECTOR_SIZE - 1u] |
                   ((uint32_t)next_sector_data[0] << 8);
        } else {
            word = (uint32_t)sector[entry_offset] |
                   ((uint32_t)sector[entry_offset + 1u] << 8);
        }
        *value = (cluster & 1u) ? (word >> 4) : (word & 0x0FFFu);
    }
    return TX_OK;
}

tx_status_t fat32_fat_set(fat32_t *fs, uint32_t cluster, uint32_t value)
{
    uint8_t sector[FAT32_SECTOR_SIZE];
    uint8_t next_sector_data[FAT32_SECTOR_SIZE];
    uint32_t byte_offset;
    uint32_t fat_sector;
    uint32_t entry_offset;
    uint32_t copy;
    tx_status_t rc;

    if (!fs || !fs->mounted || cluster > fs->max_cluster)
        return TX_ERR_INVAL;
    value &= fat32_fat_value_mask(fs);
    if (fs->fat_bits == 32)
        byte_offset = cluster * 4u;
    else if (fs->fat_bits == 16)
        byte_offset = cluster * 2u;
    else
        byte_offset = cluster + (cluster >> 1);
    fat_sector = byte_offset / FAT32_SECTOR_SIZE;
    entry_offset = byte_offset % FAT32_SECTOR_SIZE;
    if (fat_sector >= fs->fat_size_sectors)
        return TX_ERR_BADFS;

    for (copy = 0; copy < fs->fat_count; ++copy) {
        uint32_t base = fs->fat_start_sector + copy * fs->fat_size_sectors;
        if (base < fs->fat_start_sector)
            return TX_ERR_BADFS;
        rc = fat32_read_sector(fs, base + fat_sector, sector);
        if (rc != TX_OK)
            return rc;

        if (fs->fat_bits == 32) {
            uint32_t old_value = fat32_get_u32(sector + entry_offset);
            fat32_put_u32(sector + entry_offset,
                          (old_value & 0xF0000000u) |
                          (value & 0x0FFFFFFFu));
            rc = fat32_write_sector(fs, base + fat_sector, sector);
            if (rc != TX_OK)
                return rc;
        } else if (fs->fat_bits == 16) {
            fat32_put_u16(sector + entry_offset, (uint16_t)value);
            rc = fat32_write_sector(fs, base + fat_sector, sector);
            if (rc != TX_OK)
                return rc;
        } else {
            uint32_t word;
            bool crosses = (entry_offset == FAT32_SECTOR_SIZE - 1u);

            if (crosses) {
                if (fat_sector + 1u >= fs->fat_size_sectors)
                    return TX_ERR_BADFS;
                rc = fat32_read_sector(fs, base + fat_sector + 1u,
                                       next_sector_data);
                if (rc != TX_OK)
                    return rc;
                word = (uint32_t)sector[FAT32_SECTOR_SIZE - 1u] |
                       ((uint32_t)next_sector_data[0] << 8);
            } else {
                word = (uint32_t)sector[entry_offset] |
                       ((uint32_t)sector[entry_offset + 1u] << 8);
            }
            if (cluster & 1u)
                word = (word & 0x000Fu) | ((value & 0x0FFFu) << 4);
            else
                word = (word & 0xF000u) | (value & 0x0FFFu);

            if (crosses) {
                sector[FAT32_SECTOR_SIZE - 1u] = (uint8_t)(word & 0xFF);
                next_sector_data[0] = (uint8_t)(word >> 8);
                rc = fat32_write_sector(fs, base + fat_sector, sector);
                if (rc == TX_OK)
                    rc = fat32_write_sector(fs, base + fat_sector + 1u,
                                            next_sector_data);
                if (rc != TX_OK)
                    return rc;
            } else {
                sector[entry_offset] = (uint8_t)(word & 0xFF);
                sector[entry_offset + 1u] = (uint8_t)(word >> 8);
                rc = fat32_write_sector(fs, base + fat_sector, sector);
                if (rc != TX_OK)
                    return rc;
            }
        }
    }
    return TX_OK;
}

tx_status_t fat32_next_cluster(fat32_t *fs, uint32_t cluster,
                               uint32_t *next)
{
    uint32_t value;
    tx_status_t rc = fat32_fat_get(fs, cluster, &value);
    if (rc != TX_OK)
        return rc;
    if (fat32_value_is_eoc(fs, value)) {
        *next = 0;
        return TX_OK;
    }
    if (value < 2 || value > fs->max_cluster)
        return TX_ERR_BADFS;
    *next = value;
    return TX_OK;
}

tx_status_t fat32_update_fsinfo(fat32_t *fs)
{
    uint8_t info[FAT32_SECTOR_SIZE];
    tx_status_t rc;
    if (!fs || !fs->mounted)
        return TX_ERR_INVAL;
    if (!fat32_is_fat32(fs) || !fs->fsinfo_valid)
        return TX_OK;
    if (fs->fsinfo_sector < 1 || fs->fsinfo_sector >= fs->reserved_sectors)
        return TX_ERR_BADFS;
    rc = fat32_read_sector(fs, fs->fsinfo_sector, info);
    if (rc != TX_OK)
        return rc;
    if (fat32_get_u32(info + 0) != FAT32_FSINFO_LEAD ||
        fat32_get_u32(info + 484) != FAT32_FSINFO_MID ||
        fat32_get_u32(info + 508) != FAT32_FSINFO_TRAIL)
        return TX_ERR_BADFS;
    fat32_put_u32(info + 488, fs->free_count);
    fat32_put_u32(info + 492, fs->next_free);
    return fat32_write_sector(fs, fs->fsinfo_sector, info);
}

tx_status_t fat32_alloc_cluster(fat32_t *fs, uint32_t *out_cluster)
{
    uint32_t scan_start;
    uint32_t cluster;
    uint32_t pass;
    tx_status_t rc;

    if (!fs || !fs->mounted || !out_cluster)
        return TX_ERR_INVAL;
    scan_start = fs->next_free;
    if (scan_start < 2 || scan_start > fs->max_cluster)
        scan_start = 2;

    for (pass = 0; pass < 2; ++pass) {
        uint32_t begin = (pass == 0) ? scan_start : 2u;
        uint32_t end = (pass == 0) ? fs->max_cluster : scan_start - 1u;
        for (cluster = begin; cluster <= end; ++cluster) {
            uint32_t value;
            rc = fat32_fat_get(fs, cluster, &value);
            if (rc != TX_OK)
                return rc;
            if (value == 0) {
                rc = fat32_fat_set(fs, cluster, fat32_eoc_value(fs));
                if (rc != TX_OK)
                    return rc;
                if (fs->free_count != 0xFFFFFFFFu && fs->free_count > 0)
                    --fs->free_count;
                fs->next_free = (cluster >= fs->max_cluster) ? 2u
                                                             : cluster + 1u;
                (void)fat32_update_fsinfo(fs);
                *out_cluster = cluster;
                return TX_OK;
            }
        }
        if (scan_start == 2)
            break;
    }
    return TX_ERR_FULL;
}

tx_status_t fat32_free_chain(fat32_t *fs, uint32_t start_cluster)
{
    uint32_t cluster = start_cluster;
    uint32_t guard = 0;
    tx_status_t rc;

    if (!fs || !fs->mounted)
        return TX_ERR_INVAL;
    if (start_cluster == 0)
        return TX_OK;
    if (start_cluster < 2 || start_cluster > fs->max_cluster)
        return TX_ERR_BADFS;

    while (cluster != 0) {
        uint32_t next;
        if (++guard > fs->cluster_count + 1u)
            return TX_ERR_BADFS;
        rc = fat32_next_cluster(fs, cluster, &next);
        if (rc != TX_OK)
            return rc;
        rc = fat32_fat_set(fs, cluster, 0);
        if (rc != TX_OK)
            return rc;
        if (fs->free_count != 0xFFFFFFFFu)
            ++fs->free_count;
        cluster = next;
    }
    if (start_cluster < fs->next_free)
        fs->next_free = start_cluster;
    return fat32_update_fsinfo(fs);
}

tx_status_t fat32_zero_cluster(fat32_t *fs, uint32_t cluster)
{
    uint8_t zeros[FAT32_SECTOR_SIZE];
    uint32_t sector;
    uint32_t lba;
    tx_status_t rc;
    if (!fs || cluster < 2 || cluster > fs->max_cluster)
        return TX_ERR_INVAL;
    kmemset(zeros, 0, sizeof(zeros));
    lba = fat32_cluster_lba(fs, cluster);
    for (sector = 0; sector < fs->sectors_per_cluster; ++sector) {
        rc = fat32_write_sector(fs, lba + sector, zeros);
        if (rc != TX_OK)
            return rc;
    }
    return TX_OK;
}

tx_status_t fat32_chain_walk(fat32_t *fs, uint32_t start, uint32_t index,
                             uint32_t *out_cluster)
{
    uint32_t cluster = start;
    uint32_t i;
    if (!fs || !out_cluster || start == 0 ||
        start < 2 || start > fs->max_cluster)
        return TX_ERR_INVAL;
    for (i = 0; i < index; ++i) {
        uint32_t next;
        tx_status_t rc = fat32_next_cluster(fs, cluster, &next);
        if (rc != TX_OK)
            return rc;
        if (next == 0)
            return TX_ERR_RANGE;
        cluster = next;
    }
    *out_cluster = cluster;
    return TX_OK;
}

/* Cached chain lookup for an open file.  Sequential reads and writes move
 * forward one cluster at a time; restarting at the first cluster for every
 * chunk would make a large transfer quadratic in the cluster count.  The
 * cache is invalidated by fat32_seek(). */
static tx_status_t file_chain_cluster(fat32_file_t *file, uint32_t index,
                                      uint32_t *out_cluster)
{
    fat32_t *fs = file->fs;
    uint32_t cluster;
    uint32_t i;

    if (file->first_cluster < 2 || file->first_cluster > fs->max_cluster)
        return TX_ERR_BADFS;
    if (file->chain_valid && file->current_cluster >= 2 &&
        index >= file->current_index) {
        cluster = file->current_cluster;
        i = file->current_index;
    } else {
        tx_status_t rc = fat32_chain_walk(fs, file->first_cluster, index,
                                          &cluster);
        if (rc != TX_OK)
            return rc;
        i = index;
    }
    while (i < index) {
        uint32_t next;
        tx_status_t rc = fat32_next_cluster(fs, cluster, &next);
        if (rc != TX_OK)
            return rc;
        if (next == 0)
            return TX_ERR_RANGE;
        cluster = next;
        ++i;
    }
    file->current_cluster = cluster;
    file->current_index = index;
    file->chain_valid = true;
    *out_cluster = cluster;
    return TX_OK;
}

tx_status_t fat32_lookup_path(fat32_t *fs, const char *path,
                              fat32_resolution_t *res)
{
    char work[FAT32_PATH_MAX];
    char component[FAT32_NAME_MAX];
    uint32_t len;
    uint32_t last_sep;
    uint32_t p;
    uint32_t parent_cluster;
    uint8_t name83[FAT32_NAME_LEN];
    tx_status_t rc;

    if (!fs || !fs->mounted || !path || !res)
        return TX_ERR_INVAL;
    kmemset(res, 0, sizeof(*res));
    res->parent_cluster = fs->root_cluster;

    if (is_root_path(path)) {
        res->found = true;
        res->is_root = true;
        return TX_OK;
    }

    len = kstrlen(path);
    if (len >= FAT32_PATH_MAX)
        return TX_ERR_NAMETOOLONG;
    kstrcpy(work, path);
    while (*work == '\\' || *work == '/')
        kmemmove(work, work + 1, kstrlen(work));
    len = kstrlen(work);
    while (len > 0 && (work[len - 1] == '\\' || work[len - 1] == '/'))
        work[--len] = 0;
    if (len == 0) {
        res->found = true;
        res->is_root = true;
        return TX_OK;
    }

    last_sep = 0xFFFFFFFFu;
    for (p = 0; p < len; ++p) {
        if (work[p] == '\\' || work[p] == '/')
            last_sep = p;
    }

    if (last_sep == 0xFFFFFFFFu) {
        last_sep = (uint32_t)-1;
        p = 0;
    } else {
        p = last_sep + 1;
    }

    /* Walk the parent directory components. */
    parent_cluster = fs->root_cluster;
    {
        uint32_t pos = 0;
        uint32_t parent_len = (last_sep == 0xFFFFFFFFu) ? 0 : last_sep;
        while (pos < parent_len) {
            uint32_t start;
            uint32_t clen;
            fat32_raw_entry_t raw;
            fat32_dirent_loc_t loc;
            bool found;

            while (pos < parent_len &&
                   (work[pos] == '\\' || work[pos] == '/'))
                ++pos;
            start = pos;
            while (pos < parent_len && work[pos] != '\\' && work[pos] != '/')
                ++pos;
            clen = pos - start;
            if (clen == 0)
                continue;
            if (clen >= sizeof(component))
                return TX_ERR_BADNAME;
            kmemcpy(component, work + start, clen);
            component[clen] = 0;
            if ((clen == 1 && component[0] == '.') ||
                (clen == 2 && component[0] == '.' && component[1] == '.'))
                return TX_ERR_UNSUPPORTED;
            if (!fat32_name_to_83(component, name83))
                return TX_ERR_BADNAME;

            rc = fat32_scan_dir(fs, parent_cluster, name83, &raw, &loc,
                                &found);
            if (rc != TX_OK)
                return rc;
            if (!found)
                return TX_ERR_NOENT;
            if ((raw.attr & FAT32_ATTR_DIRECTORY) == 0)
                return TX_ERR_NOTDIR;
            parent_cluster = fat32_dirent_first_cluster(&raw);
            if (parent_cluster < 2 || parent_cluster > fs->max_cluster)
                return TX_ERR_BADFS;
        }
    }

    /* Extract and validate the final component. */
    {
        uint32_t clen = 0;
        p = (last_sep == 0xFFFFFFFFu) ? 0 : last_sep + 1;
        while (p < len) {
            if (work[p] == '\\' || work[p] == '/')
                return TX_ERR_BADNAME;
            if (clen + 1 >= sizeof(component))
                return TX_ERR_BADNAME;
            component[clen++] = work[p++];
        }
        component[clen] = 0;
        if (clen == 0)
            return TX_ERR_BADNAME;
        if ((clen == 1 && component[0] == '.') ||
            (clen == 2 && component[0] == '.' && component[1] == '.'))
            return TX_ERR_UNSUPPORTED;
        if (!fat32_name_to_83(component, name83))
            return TX_ERR_BADNAME;
    }

    res->parent_cluster = parent_cluster;
    kmemcpy(res->name83, name83, FAT32_NAME_LEN);
    rc = fat32_scan_dir(fs, parent_cluster, name83, &res->entry, &res->loc,
                        &res->found);
    return rc;
}

tx_status_t fat32_update_file_dirent(fat32_file_t *file)
{
    fat32_raw_entry_t raw;
    fat32_dirent_loc_t loc;
    tx_status_t rc;

    if (!file || !file->open || !file->fs)
        return TX_ERR_INVAL;
    loc.lba = file->dirent_lba;
    loc.slot = file->dirent_slot;
    rc = fat32_read_dirent(file->fs, &loc, &raw);
    if (rc != TX_OK)
        return rc;
    fat32_dirent_set_first_cluster(&raw, file->first_cluster);
    raw.size = file->size;
    return fat32_write_dirent(file->fs, &loc, &raw);
}

int fat32_stat(fat32_t *fs, const char *path, fat32_stat_t *out)
{
    fat32_resolution_t res;
    tx_status_t rc;

    if (!fs || !out)
        return TX_ERR_INVAL;
    rc = fat32_lookup_path(fs, path, &res);
    if (rc != TX_OK)
        return rc;
    kmemset(out, 0, sizeof(*out));
    if (!res.found)
        return TX_ERR_NOENT;
    if (res.is_root) {
        out->attr = FAT32_ATTR_DIRECTORY;
        out->is_dir = true;
        out->first_cluster = fs->root_cluster;
        return TX_OK;
    }
    out->attr = res.entry.attr;
    out->is_dir = (res.entry.attr & FAT32_ATTR_DIRECTORY) != 0;
    out->size = res.entry.size;
    out->first_cluster = fat32_dirent_first_cluster(&res.entry);
    out->date = res.entry.write_date;
    out->time = res.entry.write_time;
    return TX_OK;
}

static tx_status_t create_file_entry(fat32_t *fs, const char *path,
                                     fat32_resolution_t *res)
{
    fat32_raw_entry_t raw;
    tx_status_t rc;
    bool found;

    rc = fat32_scan_dir(fs, res->parent_cluster, res->name83, &raw,
                        &res->loc, &found);
    if (rc != TX_OK)
        return rc;
    if (found)
        return TX_ERR_EXIST;

    rc = fat32_find_free_slot(fs, res->parent_cluster, &res->loc);
    if (rc != TX_OK)
        return rc;

    kmemset(&raw, 0, sizeof(raw));
    kmemcpy(raw.name, res->name83, FAT32_NAME_LEN);
    raw.attr = FAT32_ATTR_ARCHIVE;
    raw.create_tenths = 0;
    raw.create_time = FAT32_DEFAULT_TIME;
    raw.create_date = FAT32_DEFAULT_DATE;
    raw.access_date = FAT32_DEFAULT_DATE;
    raw.write_time = FAT32_DEFAULT_TIME;
    raw.write_date = FAT32_DEFAULT_DATE;
    fat32_dirent_set_first_cluster(&raw, 0);
    raw.size = 0;

    rc = fat32_write_dirent(fs, &res->loc, &raw);
    if (rc != TX_OK)
        return rc;
    res->entry = raw;
    res->found = true;
    TX_UNUSED_VAR(path);
    return TX_OK;
}

static void init_directory_entry(fat32_raw_entry_t *raw,
                                 const uint8_t name[FAT32_NAME_LEN],
                                 uint32_t cluster)
{
    kmemset(raw, 0, sizeof(*raw));
    kmemcpy(raw->name, name, FAT32_NAME_LEN);
    raw->attr = FAT32_ATTR_DIRECTORY;
    raw->create_tenths = 0;
    raw->create_time = FAT32_DEFAULT_TIME;
    raw->create_date = FAT32_DEFAULT_DATE;
    raw->access_date = FAT32_DEFAULT_DATE;
    raw->write_time = FAT32_DEFAULT_TIME;
    raw->write_date = FAT32_DEFAULT_DATE;
    fat32_dirent_set_first_cluster(raw, cluster);
    raw->size = 0;
}

int fat32_mkdir(fat32_t *fs, const char *path)
{
    static const uint8_t dot_name[FAT32_NAME_LEN] =
        { '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };
    static const uint8_t dotdot_name[FAT32_NAME_LEN] =
        { '.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };
    fat32_resolution_t res;
    fat32_raw_entry_t raw;
    uint32_t new_cluster = 0;
    uint8_t sector[FAT32_SECTOR_SIZE];
    tx_status_t rc;

    if (!fs || !fs->device || !fs->mounted || !path)
        return TX_ERR_INVAL;
    if (fs->device->read_only)
        return TX_ERR_PERM;

    rc = fat32_lookup_path(fs, path, &res);
    if (rc != TX_OK)
        return rc;
    if (res.is_root || res.found)
        return TX_ERR_EXIST;

    rc = fat32_alloc_cluster(fs, &new_cluster);
    if (rc != TX_OK)
        return rc;

    /* FAT12/16 directories are defined by their leading "." and ".."
     * entries.  Writing them on FAT32 too is harmless and keeps one code
     * path for all three volume types. */
    rc = fat32_zero_cluster(fs, new_cluster);
    if (rc == TX_OK) {
        kmemset(sector, 0, sizeof(sector));
        init_directory_entry(&raw, dot_name, new_cluster);
        kmemcpy(sector, &raw, sizeof(raw));
        init_directory_entry(&raw, dotdot_name, res.parent_cluster);
        kmemcpy(sector + FAT32_DIRENT_SIZE, &raw, sizeof(raw));
        rc = fat32_write_sector(fs, fat32_cluster_lba(fs, new_cluster),
                                sector);
    }
    if (rc == TX_OK) {
        rc = fat32_find_free_slot(fs, res.parent_cluster, &res.loc);
        if (rc == TX_OK) {
            init_directory_entry(&raw, res.name83, new_cluster);
            rc = fat32_write_dirent(fs, &res.loc, &raw);
        }
    }
    if (rc != TX_OK && new_cluster >= 2)
        (void)fat32_free_chain(fs, new_cluster);
    return rc;
}

int fat32_open(fat32_t *fs, const char *path, uint8_t flags,
               fat32_file_t *file)
{
    fat32_resolution_t res;
    tx_status_t rc;
    bool writable;

    if (!fs || !fs->device || !file || !path)
        return TX_ERR_INVAL;
    kmemset(file, 0, sizeof(*file));
    writable = (flags & (FAT32_OPEN_WRITE | FAT32_OPEN_CREATE |
                         FAT32_OPEN_TRUNCATE)) != 0;
    if (writable && fs->device->read_only)
        return TX_ERR_PERM;

    rc = fat32_lookup_path(fs, path, &res);
    if (rc != TX_OK)
        return rc;

    if (res.is_root)
        return TX_ERR_ISDIR;

    if (!res.found) {
        if (!(flags & FAT32_OPEN_CREATE))
            return TX_ERR_NOENT;
        rc = create_file_entry(fs, path, &res);
        if (rc != TX_OK)
            return rc;
    }

    if (res.is_root || (res.entry.attr & FAT32_ATTR_DIRECTORY) != 0)
        return TX_ERR_ISDIR;
    if (writable && (res.entry.attr & FAT32_ATTR_READ_ONLY) != 0)
        return TX_ERR_PERM;

    if (flags & FAT32_OPEN_TRUNCATE) {
        uint32_t first = fat32_dirent_first_cluster(&res.entry);
        fat32_dirent_set_first_cluster(&res.entry, 0);
        res.entry.size = 0;
        rc = fat32_write_dirent(fs, &res.loc, &res.entry);
        if (rc != TX_OK)
            return rc;
        if (first != 0) {
            rc = fat32_free_chain(fs, first);
            if (rc != TX_OK)
                return rc;
        }
    }

    file->fs = fs;
    file->open = true;
    file->writable = writable;
    file->attr = res.entry.attr;
    file->first_cluster = fat32_dirent_first_cluster(&res.entry);
    file->size = res.entry.size;
    file->position = 0;
    file->dirent_lba = res.loc.lba;
    file->dirent_slot = res.loc.slot;
    file->current_cluster = file->first_cluster;
    file->current_index = 0;
    file->chain_valid = file->first_cluster >= 2;
    return TX_OK;
}

int fat32_read(fat32_file_t *file, void *buffer, uint32_t count)
{
    uint8_t *dst = (uint8_t *)buffer;
    uint32_t total = 0;
    uint32_t cs;
    tx_status_t last_error = TX_OK;

    if (!file || !file->open || !buffer)
        return TX_ERR_INVAL;
    if (count > 0x7FFFFFFFu)
        return TX_ERR_INVAL;
    if (file->position >= file->size)
        return 0;

    cs = fat32_cluster_size(file->fs);
    while (count > 0 && file->position < file->size) {
        uint32_t cluster_index = file->position / cs;
        uint32_t cluster_offset = file->position % cs;
        uint32_t cluster;
        uint32_t chunk;
        tx_status_t rc;

        rc = file_chain_cluster(file, cluster_index, &cluster);
        if (rc != TX_OK) {
            last_error = rc;
            break;
        }
        chunk = count;
        if (chunk > file->size - file->position)
            chunk = file->size - file->position;
        if (chunk > cs - cluster_offset)
            chunk = cs - cluster_offset;

        while (chunk > 0) {
            uint32_t sector_index = cluster_offset / FAT32_SECTOR_SIZE;
            uint32_t sector_offset = cluster_offset % FAT32_SECTOR_SIZE;
            uint32_t n = chunk;
            uint32_t lba = fat32_cluster_lba(file->fs, cluster) + sector_index;

            if (n > FAT32_SECTOR_SIZE - sector_offset)
                n = FAT32_SECTOR_SIZE - sector_offset;

            if (sector_offset == 0 && n == FAT32_SECTOR_SIZE) {
                rc = fat32_read_sector(file->fs, lba, dst);
            } else {
                uint8_t temp[FAT32_SECTOR_SIZE];
                rc = fat32_read_sector(file->fs, lba, temp);
                if (rc == TX_OK)
                    kmemcpy(dst, temp + sector_offset, n);
            }
            if (rc != TX_OK) {
                last_error = rc;
                break;
            }
            dst += n;
            file->position += n;
            total += n;
            count -= n;
            chunk -= n;
            cluster_offset += n;
        }

        if (last_error != TX_OK)
            break;
    }

    if (total == 0 && last_error != TX_OK)
        return last_error;
    return (int)total;
}

static tx_status_t ensure_file_chain(fat32_file_t *file, uint32_t needed)
{
    fat32_t *fs = file->fs;
    uint32_t i;
    uint32_t cluster;
    tx_status_t rc;

    if (needed == 0)
        return TX_OK;
    if (file->first_cluster == 0) {
        rc = fat32_alloc_cluster(fs, &file->first_cluster);
        if (rc != TX_OK)
            return rc;
    }

    cluster = file->first_cluster;
    if (cluster < 2 || cluster > fs->max_cluster)
        return TX_ERR_BADFS;

    for (i = 0; i + 1 < needed; ++i) {
        uint32_t next;
        rc = fat32_next_cluster(fs, cluster, &next);
        if (rc != TX_OK)
            return rc;
        if (next == 0) {
            rc = fat32_alloc_cluster(fs, &next);
            if (rc != TX_OK)
                return rc;
            rc = fat32_fat_set(fs, cluster, next);
            if (rc != TX_OK)
                return rc;
        }
        cluster = next;
    }
    return TX_OK;
}

int fat32_write(fat32_file_t *file, const void *buffer, uint32_t count)
{
    const uint8_t *src = (const uint8_t *)buffer;
    uint32_t total = 0;
    uint32_t cs;
    uint32_t target_size;
    tx_status_t rc = TX_OK;
    tx_status_t update_rc;

    if (!file || !file->open || !file->writable || !buffer)
        return TX_ERR_INVAL;
    if (count > 0x7FFFFFFFu)
        return TX_ERR_INVAL;
    if (count == 0)
        return 0;
    if (file->position > file->size)
        return TX_ERR_INVAL;
    if (count > 0xFFFFFFFFu - file->position)
        return TX_ERR_RANGE;

    target_size = file->position + count;
    cs = fat32_cluster_size(file->fs);
    rc = ensure_file_chain(file, target_size / cs +
                                 ((target_size % cs) ? 1u : 0u));
    if (rc != TX_OK)
        return rc;

    while (total < count) {
        uint32_t cluster_index = file->position / cs;
        uint32_t cluster_offset = file->position % cs;
        uint32_t cluster;
        uint32_t chunk = count - total;

        rc = file_chain_cluster(file, cluster_index, &cluster);
        if (rc != TX_OK)
            break;
        if (chunk > cs - cluster_offset)
            chunk = cs - cluster_offset;

        while (chunk > 0) {
            uint32_t sector_index = cluster_offset / FAT32_SECTOR_SIZE;
            uint32_t sector_offset = cluster_offset % FAT32_SECTOR_SIZE;
            uint32_t n = chunk;
            uint32_t lba = fat32_cluster_lba(file->fs, cluster) + sector_index;

            if (n > FAT32_SECTOR_SIZE - sector_offset)
                n = FAT32_SECTOR_SIZE - sector_offset;

            if (sector_offset == 0 && n == FAT32_SECTOR_SIZE) {
                rc = fat32_write_sector(file->fs, lba, src);
            } else {
                uint8_t temp[FAT32_SECTOR_SIZE];
                rc = fat32_read_sector(file->fs, lba, temp);
                if (rc == TX_OK) {
                    kmemcpy(temp + sector_offset, src, n);
                    rc = fat32_write_sector(file->fs, lba, temp);
                }
            }
            if (rc != TX_OK)
                break;
            src += n;
            file->position += n;
            total += n;
            chunk -= n;
            cluster_offset += n;
        }

        if (rc != TX_OK)
            break;
    }

    if (file->position > file->size)
        file->size = file->position;
    if (!file->chain_valid)
        file->chain_valid = file->first_cluster >= 2;
    update_rc = fat32_update_file_dirent(file);

    if (rc != TX_OK)
        return rc;
    if (update_rc != TX_OK)
        return update_rc;
    return (int)total;
}

int fat32_seek(fat32_file_t *file, int32_t offset, int whence)
{
    int64_t base;
    int64_t target;

    if (!file || !file->open)
        return TX_ERR_INVAL;
    switch (whence) {
    case FAT32_SEEK_SET: base = 0; break;
    case FAT32_SEEK_CUR: base = file->position; break;
    case FAT32_SEEK_END: base = file->size; break;
    default: return TX_ERR_INVAL;
    }
    target = base + (int64_t)offset;
    if (target < 0 || target > 0xFFFFFFFFLL)
        return TX_ERR_RANGE;
    file->position = (uint32_t)target;
    file->chain_valid = false;
    return TX_OK;
}

int fat32_close(fat32_file_t *file)
{
    tx_status_t rc = TX_OK;
    if (!file || !file->open)
        return TX_ERR_INVAL;
    if (file->writable)
        rc = fat32_update_file_dirent(file);
    file->open = false;
    return rc;
}

int fat32_truncate(fat32_t *fs, const char *path)
{
    fat32_resolution_t res;
    fat32_raw_entry_t raw;
    uint32_t first;
    tx_status_t rc;

    rc = fat32_lookup_path(fs, path, &res);
    if (rc != TX_OK)
        return rc;
    if (!res.found)
        return TX_ERR_NOENT;
    if (res.is_root || (res.entry.attr & FAT32_ATTR_DIRECTORY) != 0)
        return TX_ERR_ISDIR;
    if (fs->device && fs->device->read_only)
        return TX_ERR_PERM;
    if (res.entry.attr & FAT32_ATTR_READ_ONLY)
        return TX_ERR_PERM;
    raw = res.entry;
    first = fat32_dirent_first_cluster(&raw);
    fat32_dirent_set_first_cluster(&raw, 0);
    raw.size = 0;
    rc = fat32_write_dirent(fs, &res.loc, &raw);
    if (rc != TX_OK)
        return rc;

    /* Detach the entry before releasing the chain.  A failure while freeing
     * can then only leak clusters; it can never leave a live directory
     * entry pointing at a partially freed chain. */
    if (first != 0)
        return fat32_free_chain(fs, first);
    return TX_OK;
}

int fat32_delete(fat32_t *fs, const char *path)
{
    fat32_resolution_t res;
    fat32_raw_entry_t raw;
    uint32_t first;
    tx_status_t rc;

    rc = fat32_lookup_path(fs, path, &res);
    if (rc != TX_OK)
        return rc;
    if (!res.found)
        return TX_ERR_NOENT;
    if (res.is_root || (res.entry.attr & FAT32_ATTR_DIRECTORY) != 0)
        return TX_ERR_ISDIR;
    if (fs->device && fs->device->read_only)
        return TX_ERR_PERM;
    if (res.entry.attr & FAT32_ATTR_READ_ONLY)
        return TX_ERR_PERM;

    raw = res.entry;
    first = fat32_dirent_first_cluster(&raw);
    raw.name[0] = 0xE5;
    rc = fat32_write_dirent(fs, &res.loc, &raw);
    if (rc != TX_OK)
        return rc;

    /* As with truncate: remove the reference first, then free the chain. */
    if (first != 0)
        return fat32_free_chain(fs, first);
    return TX_OK;
}

int fat32_rename(fat32_t *fs, const char *path, const char *new_name)
{
    fat32_resolution_t res;
    fat32_raw_entry_t raw;
    uint8_t new83[FAT32_NAME_LEN];
    fat32_raw_entry_t existing;
    fat32_dirent_loc_t existing_loc;
    bool found;
    tx_status_t rc;

    if (!path || !new_name)
        return TX_ERR_INVAL;
    if (!fat32_name_to_83(new_name, new83))
        return TX_ERR_BADNAME;
    rc = fat32_lookup_path(fs, path, &res);
    if (rc != TX_OK)
        return rc;
    if (!res.found)
        return TX_ERR_NOENT;
    if (res.is_root)
        return TX_ERR_INVAL;
    if (fs->device && fs->device->read_only)
        return TX_ERR_PERM;
    if (res.entry.attr & FAT32_ATTR_READ_ONLY)
        return TX_ERR_PERM;

    rc = fat32_scan_dir(fs, res.parent_cluster, new83, &existing,
                        &existing_loc, &found);
    if (rc != TX_OK)
        return rc;
    if (found)
        return (kmemcmp(existing.name, res.entry.name,
                        FAT32_NAME_LEN) == 0) ? TX_OK : TX_ERR_EXIST;

    raw = res.entry;
    kmemcpy(raw.name, new83, FAT32_NAME_LEN);
    return fat32_write_dirent(fs, &res.loc, &raw);
}

