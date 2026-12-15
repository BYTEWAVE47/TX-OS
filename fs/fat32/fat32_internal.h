/*
 * TX/OS - fs/fat32/fat32_internal.h
 * Private on-disk structures and helpers for the FAT32 implementation.
 */
#ifndef TXOS_FS_FAT32_INTERNAL_H
#define TXOS_FS_FAT32_INTERNAL_H

#include "fs/fat32/fat32.h"

#define FAT32_DIRENT_SIZE 32u
#define FAT32_DIRENT_PER_SECTOR (512u / FAT32_DIRENT_SIZE)
#define FAT32_FSINFO_LEAD   0x41615252u
#define FAT32_FSINFO_MID    0x61417272u
#define FAT32_FSINFO_TRAIL  0xAA550000u

/* A fixed DOS timestamp for newly created entries.  A CMOS RTC-backed
 * timestamp service is a later enhancement; a valid fixed date is better
 * than zero (which many DOS tools render incorrectly).  Date: 2026-12-12,
 * time 00:00:00. */
#define FAT32_DEFAULT_TIME 0x0000u
#define FAT32_DEFAULT_DATE 0x5D8Cu

typedef struct TX_PACKED fat32_raw_entry {
    uint8_t  name[FAT32_NAME_LEN];
    uint8_t  attr;
    uint8_t  nt_reserved;
    uint8_t  create_tenths;
    uint16_t create_time;
    uint16_t create_date;
    uint16_t access_date;
    uint16_t cluster_high;
    uint16_t write_time;
    uint16_t write_date;
    uint16_t cluster_low;
    uint32_t size;
} fat32_raw_entry_t;

typedef struct fat32_dirent_loc {
    uint32_t lba;
    uint8_t  slot;             /* 0..15 within the sector */
    uint8_t  reserved[3];
} fat32_dirent_loc_t;

typedef struct fat32_resolution {
    bool     found;
    bool     is_root;
    uint32_t parent_cluster;
    uint8_t  name83[FAT32_NAME_LEN];
    fat32_dirent_loc_t loc;
    fat32_raw_entry_t entry;
} fat32_resolution_t;

typedef struct fat32_timestamp {
    uint16_t date;
    uint16_t time;
} fat32_timestamp_t;

uint16_t fat32_get_u16(const uint8_t *p);
uint32_t fat32_get_u32(const uint8_t *p);
void fat32_put_u16(uint8_t *p, uint16_t v);
void fat32_put_u32(uint8_t *p, uint32_t v);

bool fat32_is_fat32(const fat32_t *fs);
bool fat32_is_fixed_root(const fat32_t *fs, uint32_t cluster);
uint32_t fat32_eoc_value(const fat32_t *fs);
bool fat32_value_is_eoc(const fat32_t *fs, uint32_t value);
uint32_t fat32_fat_value_mask(const fat32_t *fs);

uint32_t fat32_dirent_first_cluster(const fat32_raw_entry_t *e);
void fat32_dirent_set_first_cluster(fat32_raw_entry_t *e, uint32_t cluster);
bool fat32_dirent_is_lfn(const fat32_raw_entry_t *e);
bool fat32_dirent_is_end(const fat32_raw_entry_t *e);

tx_status_t fat32_read_sector(fat32_t *fs, uint32_t lba, void *buffer);
tx_status_t fat32_write_sector(fat32_t *fs, uint32_t lba, const void *buffer);

uint32_t fat32_cluster_size(const fat32_t *fs);
uint32_t fat32_cluster_lba(const fat32_t *fs, uint32_t cluster);
tx_status_t fat32_fat_get(fat32_t *fs, uint32_t cluster, uint32_t *value);
tx_status_t fat32_fat_set(fat32_t *fs, uint32_t cluster, uint32_t value);
tx_status_t fat32_next_cluster(fat32_t *fs, uint32_t cluster,
                               uint32_t *next);
tx_status_t fat32_alloc_cluster(fat32_t *fs, uint32_t *out_cluster);
tx_status_t fat32_free_chain(fat32_t *fs, uint32_t start_cluster);
tx_status_t fat32_zero_cluster(fat32_t *fs, uint32_t cluster);
tx_status_t fat32_chain_walk(fat32_t *fs, uint32_t start, uint32_t index,
                             uint32_t *out_cluster);

tx_status_t fat32_scan_dir(fat32_t *fs, uint32_t dir_cluster,
                           const uint8_t name83[FAT32_NAME_LEN],
                           fat32_raw_entry_t *out_entry,
                           fat32_dirent_loc_t *out_loc, bool *found);
tx_status_t fat32_find_free_slot(fat32_t *fs, uint32_t dir_cluster,
                                 fat32_dirent_loc_t *out_loc);
tx_status_t fat32_write_dirent(fat32_t *fs, const fat32_dirent_loc_t *loc,
                               const fat32_raw_entry_t *entry);
tx_status_t fat32_read_dirent(fat32_t *fs, const fat32_dirent_loc_t *loc,
                              fat32_raw_entry_t *entry);
tx_status_t fat32_lookup_path(fat32_t *fs, const char *path,
                              fat32_resolution_t *res);
tx_status_t fat32_update_fsinfo(fat32_t *fs);
tx_status_t fat32_update_file_dirent(fat32_file_t *file);

void fat32_raw_to_entry(const fat32_raw_entry_t *raw,
                        fat32_dir_entry_t *out);

#endif /* TXOS_FS_FAT32_INTERNAL_H */
