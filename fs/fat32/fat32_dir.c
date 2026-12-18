/*
 * TX/OS - fs/fat32/fat32_dir.c
 * Short-name directory scanning, creation slots, and enumeration.
 *
 * Long File Name (VFAT) entries are skipped on read.  New names are always
 * written as plain 11-byte 8.3 entries.  FAT32 has no "."/".." on disk;
 * directory enumeration still skips them if a foreign tool stored them.
 */
#include "fs/fat32/fat32_internal.h"
#include "kstring.h"

tx_status_t fat32_read_dirent(fat32_t *fs, const fat32_dirent_loc_t *loc,
                              fat32_raw_entry_t *entry)
{
    uint8_t sector[FAT32_SECTOR_SIZE];
    tx_status_t rc;
    if (!fs || !loc || !entry || loc->slot >= FAT32_DIRENT_PER_SECTOR)
        return TX_ERR_INVAL;
    rc = fat32_read_sector(fs, loc->lba, sector);
    if (rc != TX_OK)
        return rc;
    kmemcpy(entry, sector + (uint32_t)loc->slot * FAT32_DIRENT_SIZE,
            sizeof(*entry));
    return TX_OK;
}

tx_status_t fat32_write_dirent(fat32_t *fs, const fat32_dirent_loc_t *loc,
                               const fat32_raw_entry_t *entry)
{
    uint8_t sector[FAT32_SECTOR_SIZE];
    tx_status_t rc;
    if (!fs || !loc || !entry || loc->slot >= FAT32_DIRENT_PER_SECTOR)
        return TX_ERR_INVAL;
    rc = fat32_read_sector(fs, loc->lba, sector);
    if (rc != TX_OK)
        return rc;
    kmemcpy(sector + (uint32_t)loc->slot * FAT32_DIRENT_SIZE,
            entry, sizeof(*entry));
    return fat32_write_sector(fs, loc->lba, sector);
}

tx_status_t fat32_scan_dir(fat32_t *fs, uint32_t dir_cluster,
                           const uint8_t name83[FAT32_NAME_LEN],
                           fat32_raw_entry_t *out_entry,
                           fat32_dirent_loc_t *out_loc, bool *found)
{
    uint32_t cluster;
    uint32_t guard = 0;

    if (!fs || !fs->mounted || !name83 || !out_entry || !out_loc || !found)
        return TX_ERR_INVAL;
    *found = false;

    if (fat32_is_fixed_root(fs, dir_cluster)) {
        uint32_t sector_index;
        for (sector_index = 0; sector_index < fs->root_dir_sectors;
             ++sector_index) {
            uint8_t sector[FAT32_SECTOR_SIZE];
            uint32_t lba = fs->root_dir_start_sector + sector_index;
            uint32_t slot;
            tx_status_t rc = fat32_read_sector(fs, lba, sector);
            if (rc != TX_OK)
                return rc;
            for (slot = 0; slot < FAT32_DIRENT_PER_SECTOR; ++slot) {
                const fat32_raw_entry_t *raw =
                    (const fat32_raw_entry_t *)(sector +
                        slot * FAT32_DIRENT_SIZE);
                if (raw->name[0] == 0x00)
                    return TX_OK;
                if (raw->name[0] == 0xE5)
                    continue;
                if (raw->attr == 0x0F)
                    continue;
                if (raw->attr & FAT32_ATTR_VOLUME)
                    continue;
                if (kmemcmp(raw->name, name83, FAT32_NAME_LEN) == 0) {
                    kmemcpy(out_entry, raw, sizeof(*out_entry));
                    out_loc->lba = lba;
                    out_loc->slot = (uint8_t)slot;
                    *found = true;
                    return TX_OK;
                }
            }
        }
        return TX_OK;
    }

    if (dir_cluster < 2 || dir_cluster > fs->max_cluster)
        return TX_ERR_BADFS;

    cluster = dir_cluster;
    while (cluster != 0) {
        uint32_t sector_index;
        uint32_t base_lba = fat32_cluster_lba(fs, cluster);
        if (++guard > fs->cluster_count + 1u)
            return TX_ERR_BADFS;

        for (sector_index = 0; sector_index < fs->sectors_per_cluster;
             ++sector_index) {
            uint8_t sector[FAT32_SECTOR_SIZE];
            uint32_t lba = base_lba + sector_index;
            uint32_t slot;
            tx_status_t rc = fat32_read_sector(fs, lba, sector);
            if (rc != TX_OK)
                return rc;
            for (slot = 0; slot < FAT32_DIRENT_PER_SECTOR; ++slot) {
                const fat32_raw_entry_t *raw =
                    (const fat32_raw_entry_t *)(sector +
                        slot * FAT32_DIRENT_SIZE);
                if (raw->name[0] == 0x00) {
                    return TX_OK;
                }
                if (raw->name[0] == 0xE5)
                    continue;
                if (raw->attr == 0x0F)
                    continue;
                if (raw->attr & FAT32_ATTR_VOLUME)
                    continue;
                if (kmemcmp(raw->name, name83, FAT32_NAME_LEN) == 0) {
                    kmemcpy(out_entry, raw, sizeof(*out_entry));
                    out_loc->lba = lba;
                    out_loc->slot = (uint8_t)slot;
                    *found = true;
                    return TX_OK;
                }
            }
        }

        {
            tx_status_t rc = fat32_next_cluster(fs, cluster, &cluster);
            if (rc != TX_OK)
                return rc;
        }
    }
    return TX_OK;
}

tx_status_t fat32_find_free_slot(fat32_t *fs, uint32_t dir_cluster,
                                 fat32_dirent_loc_t *out_loc)
{
    uint32_t cluster;
    uint32_t guard = 0;
    uint32_t last_cluster;

    if (!fs || !fs->mounted || !out_loc)
        return TX_ERR_INVAL;

    if (fat32_is_fixed_root(fs, dir_cluster)) {
        uint32_t sector_index;
        for (sector_index = 0; sector_index < fs->root_dir_sectors;
             ++sector_index) {
            uint8_t sector[FAT32_SECTOR_SIZE];
            uint32_t lba = fs->root_dir_start_sector + sector_index;
            uint32_t slot;
            tx_status_t rc = fat32_read_sector(fs, lba, sector);
            if (rc != TX_OK)
                return rc;
            for (slot = 0; slot < FAT32_DIRENT_PER_SECTOR; ++slot) {
                const fat32_raw_entry_t *raw =
                    (const fat32_raw_entry_t *)(sector +
                        slot * FAT32_DIRENT_SIZE);
                if (raw->name[0] == 0x00) {
                    out_loc->lba = lba;
                    out_loc->slot = (uint8_t)slot;
                    return TX_OK;
                }
                if (raw->name[0] == 0xE5 && raw->attr != 0x0F) {
                    out_loc->lba = lba;
                    out_loc->slot = (uint8_t)slot;
                    return TX_OK;
                }
            }
        }
        return TX_ERR_FULL;
    }

    if (dir_cluster < 2 || dir_cluster > fs->max_cluster)
        return TX_ERR_BADFS;

    cluster = dir_cluster;
    last_cluster = dir_cluster;
    while (cluster != 0) {
        uint32_t sector_index;
        uint32_t base_lba = fat32_cluster_lba(fs, cluster);
        if (++guard > fs->cluster_count + 1u)
            return TX_ERR_BADFS;
        last_cluster = cluster;

        for (sector_index = 0; sector_index < fs->sectors_per_cluster;
             ++sector_index) {
            uint8_t sector[FAT32_SECTOR_SIZE];
            uint32_t lba = base_lba + sector_index;
            uint32_t slot;
            tx_status_t rc = fat32_read_sector(fs, lba, sector);
            if (rc != TX_OK)
                return rc;
            for (slot = 0; slot < FAT32_DIRENT_PER_SECTOR; ++slot) {
                const fat32_raw_entry_t *raw =
                    (const fat32_raw_entry_t *)(sector +
                        slot * FAT32_DIRENT_SIZE);
                if (raw->name[0] == 0x00) {
                    out_loc->lba = lba;
                    out_loc->slot = (uint8_t)slot;
                    return TX_OK;
                }
                if (raw->name[0] == 0xE5 && raw->attr != 0x0F) {
                    out_loc->lba = lba;
                    out_loc->slot = (uint8_t)slot;
                    return TX_OK;
                }
            }
        }

        {
            uint32_t next;
            tx_status_t rc = fat32_next_cluster(fs, cluster, &next);
            if (rc != TX_OK)
                return rc;
            cluster = next;
        }
    }

    /* Directory is full: append a zeroed cluster. */
    {
        uint32_t new_cluster;
        tx_status_t rc = fat32_alloc_cluster(fs, &new_cluster);
        if (rc != TX_OK)
            return rc;
        rc = fat32_zero_cluster(fs, new_cluster);
        if (rc != TX_OK)
            return rc;
        rc = fat32_fat_set(fs, last_cluster, new_cluster);
        if (rc != TX_OK)
            return rc;
        out_loc->lba = fat32_cluster_lba(fs, new_cluster);
        out_loc->slot = 0;
        return TX_OK;
    }
}

void fat32_raw_to_entry(const fat32_raw_entry_t *raw,
                        fat32_dir_entry_t *out)
{
    if (!raw || !out)
        return;
    fat32_83_to_name(raw->name, out->name);
    out->attr = raw->attr;
    out->size = raw->size;
    out->first_cluster = fat32_dirent_first_cluster(raw);
    out->date = raw->write_date;
    out->time = raw->write_time;
}

int fat32_opendir(fat32_t *fs, const char *path, fat32_dir_t *dir)
{
    fat32_resolution_t res;
    uint32_t start;
    bool root = false;
    tx_status_t rc;

    if (!fs || !dir || !path)
        return TX_ERR_INVAL;
    kmemset(dir, 0, sizeof(*dir));
    rc = fat32_lookup_path(fs, path, &res);
    if (rc != TX_OK)
        return rc;
    if (!res.found)
        return TX_ERR_NOENT;
    if (res.is_root) {
        root = !fat32_is_fat32(fs);
        start = root ? 0 : fs->root_cluster;
    } else {
        if ((res.entry.attr & FAT32_ATTR_DIRECTORY) == 0)
            return TX_ERR_NOTDIR;
        start = fat32_dirent_first_cluster(&res.entry);
    }
    if (root) {
        if (fs->root_dir_sectors == 0)
            return TX_ERR_BADFS;
    } else if (start < 2 || start > fs->max_cluster) {
        return TX_ERR_BADFS;
    }

    dir->fs = fs;
    dir->open = true;
    dir->ended = false;
    dir->root = root;
    dir->start_cluster = start;
    dir->current_cluster = start;
    dir->offset_in_cluster = 0;
    dir->sector_valid = false;
    return TX_OK;
}

int fat32_readdir(fat32_dir_t *dir, fat32_dir_entry_t *entry)
{
    if (!dir || !entry || !dir->open)
        return TX_ERR_INVAL;
    if (dir->ended)
        return 0;

    if (dir->root && !fat32_is_fat32(dir->fs)) {
        uint32_t total_bytes = dir->fs->root_dir_sectors * FAT32_SECTOR_SIZE;

        for (;;) {
            uint32_t sector_index;
            uint32_t sector_offset;
            uint32_t lba;
            const fat32_raw_entry_t *raw;
            tx_status_t rc;

            if (dir->offset_in_cluster >= total_bytes) {
                dir->ended = true;
                return 0;
            }
            sector_index = dir->offset_in_cluster / FAT32_SECTOR_SIZE;
            sector_offset = dir->offset_in_cluster % FAT32_SECTOR_SIZE;
            lba = dir->fs->root_dir_start_sector + sector_index;

            if (!dir->sector_valid || dir->sector_lba != lba) {
                rc = fat32_read_sector(dir->fs, lba, dir->sector_data);
                if (rc != TX_OK)
                    return rc;
                dir->sector_lba = lba;
                dir->sector_valid = true;
            }

            raw = (const fat32_raw_entry_t *)(dir->sector_data + sector_offset);
            dir->offset_in_cluster += FAT32_DIRENT_SIZE;

            if (raw->name[0] == 0x00) {
                dir->ended = true;
                return 0;
            }
            if (raw->name[0] == 0xE5)
                continue;
            if (raw->attr == 0x0F)
                continue;
            if (raw->attr & FAT32_ATTR_VOLUME)
                continue;
            {
                static const uint8_t dot_name[FAT32_NAME_LEN] = {
                    '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '
                };
                static const uint8_t dotdot_name[FAT32_NAME_LEN] = {
                    '.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '
                };
                if (kmemcmp(raw->name, dot_name, FAT32_NAME_LEN) == 0 ||
                    kmemcmp(raw->name, dotdot_name, FAT32_NAME_LEN) == 0)
                    continue;
            }
            kmemset(entry, 0, sizeof(*entry));
            fat32_raw_to_entry(raw, entry);
            return 1;
        }
    }

    for (;;) {
        uint32_t cluster_size;
        uint32_t sector_index;
        uint32_t sector_offset;
        uint32_t lba;
        const fat32_raw_entry_t *raw;
        tx_status_t rc;

        if (dir->current_cluster < 2) {
            dir->ended = true;
            return 0;
        }
        cluster_size = fat32_cluster_size(dir->fs);
        if (dir->offset_in_cluster >= cluster_size) {
            uint32_t next;
            rc = fat32_next_cluster(dir->fs, dir->current_cluster, &next);
            if (rc != TX_OK)
                return rc;
            if (next == 0) {
                dir->ended = true;
                return 0;
            }
            dir->current_cluster = next;
            dir->offset_in_cluster = 0;
            dir->sector_valid = false;
        }

        sector_index = dir->offset_in_cluster / FAT32_SECTOR_SIZE;
        sector_offset = dir->offset_in_cluster % FAT32_SECTOR_SIZE;
        lba = fat32_cluster_lba(dir->fs, dir->current_cluster) + sector_index;

        if (!dir->sector_valid || dir->sector_lba != lba) {
            rc = fat32_read_sector(dir->fs, lba, dir->sector_data);
            if (rc != TX_OK)
                return rc;
            dir->sector_lba = lba;
            dir->sector_valid = true;
        }

        raw = (const fat32_raw_entry_t *)(dir->sector_data + sector_offset);
        dir->offset_in_cluster += FAT32_DIRENT_SIZE;

        if (raw->name[0] == 0x00) {
            dir->ended = true;
            return 0;
        }
        if (raw->name[0] == 0xE5)
            continue;
        if (raw->attr == 0x0F)
            continue;
        if (raw->attr & FAT32_ATTR_VOLUME)
            continue;

        {
            static const uint8_t dot_name[FAT32_NAME_LEN] = {
                '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '
            };
            static const uint8_t dotdot_name[FAT32_NAME_LEN] = {
                '.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '
            };
            if (kmemcmp(raw->name, dot_name, FAT32_NAME_LEN) == 0 ||
                kmemcmp(raw->name, dotdot_name, FAT32_NAME_LEN) == 0)
                continue;
        }

        kmemset(entry, 0, sizeof(*entry));
        fat32_raw_to_entry(raw, entry);
        return 1;
    }
}

int fat32_closedir(fat32_dir_t *dir)
{
    if (!dir || !dir->open)
        return TX_ERR_INVAL;
    dir->open = false;
    return TX_OK;
}
