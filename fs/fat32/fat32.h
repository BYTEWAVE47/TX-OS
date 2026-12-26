/*
 * TX/OS - fs/fat32/fat32.h
 * FAT12/FAT16/FAT32 read/write support, short 8.3 names only.
 *
 * The historical "fat32" prefix is kept for source stability.  The volume
 * type is detected from the cluster count at mount time.  VFAT long names
 * are intentionally absent.  The filesystem sees only a
 * hal_block_device_t and a partition start LBA; it knows nothing about ATA,
 * floppy controllers, or any other hardware.
 */
#ifndef TXOS_FS_FAT32_H
#define TXOS_FS_FAT32_H

#include "types.h"
#include "error.h"
#include "hal/block/block.h"

#define FAT32_NAME_LEN 11u
#define FAT32_NAME_MAX 13u
#define FAT32_PATH_MAX 260u
#define FAT32_SECTOR_SIZE 512u

#define FAT32_ATTR_READ_ONLY 0x01u
#define FAT32_ATTR_HIDDEN    0x02u
#define FAT32_ATTR_SYSTEM    0x04u
#define FAT32_ATTR_VOLUME    0x08u
#define FAT32_ATTR_DIRECTORY 0x10u
#define FAT32_ATTR_ARCHIVE   0x20u

#define FAT32_OPEN_READ      0x01u
#define FAT32_OPEN_WRITE     0x02u
#define FAT32_OPEN_CREATE    0x04u
#define FAT32_OPEN_TRUNCATE  0x08u

#define FAT32_SEEK_SET 0
#define FAT32_SEEK_CUR 1
#define FAT32_SEEK_END 2

#define FAT12_EOC_MIN 0x0FF8u
#define FAT12_EOC     0x0FFFu
#define FAT16_EOC_MIN 0xFFF8u
#define FAT16_EOC     0xFFFFu
#define FAT32_EOC_MIN 0x0FFFFFF8u
#define FAT32_EOC     0x0FFFFFFFu

typedef struct fat32 {
    hal_block_device_t *device;
    uint32_t partition_lba;

    uint16_t bytes_per_sector;
    uint8_t  sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t  fat_count;
    uint32_t fat_size_sectors;
    uint32_t total_sectors;
    uint32_t root_cluster;         /* FAT32 only; 0 on FAT12/16 */
    uint32_t fsinfo_sector;
    uint16_t backup_boot_sector;
    uint8_t  fat_bits;             /* 12, 16 or 32 */

    uint32_t fat_start_sector;     /* relative to partition */
    uint32_t root_dir_start_sector;/* FAT12/16 fixed root; 0 on FAT32 */
    uint32_t root_dir_sectors;
    uint16_t root_entries;
    uint32_t data_start_sector;    /* relative to partition */
    uint32_t cluster_count;
    uint32_t max_cluster;          /* highest valid cluster number */

    uint32_t free_count;           /* 0xFFFFFFFF if unknown */
    uint32_t next_free;
    bool     fsinfo_valid;
    bool     mounted;
} fat32_t;

typedef struct fat32_file {
    fat32_t *fs;
    bool     open;
    bool     writable;
    uint8_t  attr;
    uint32_t first_cluster;
    uint32_t size;
    uint32_t position;
    uint32_t dirent_lba;
    uint8_t  dirent_slot;
    uint32_t current_cluster;
    uint32_t current_index;
    bool     chain_valid;
} fat32_file_t;

typedef struct fat32_dir_entry {
    char     name[FAT32_NAME_MAX];
    uint8_t  attr;
    uint32_t size;
    uint32_t first_cluster;
    uint16_t date;
    uint16_t time;
} fat32_dir_entry_t;

typedef struct fat32_dir {
    fat32_t *fs;
    bool     open;
    bool     ended;
    bool     root;             /* directory is the fixed FAT12/16 root */
    uint32_t start_cluster;
    uint32_t current_cluster;
    uint32_t offset_in_cluster;
    uint8_t  sector_data[FAT32_SECTOR_SIZE];
    uint32_t sector_lba;
    bool     sector_valid;
} fat32_dir_t;

typedef struct fat32_stat {
    uint8_t  attr;
    bool     is_dir;
    uint32_t size;
    uint32_t first_cluster;
    uint16_t date;
    uint16_t time;
} fat32_stat_t;

int  fat32_mount(fat32_t *fs, hal_block_device_t *device,
                 uint32_t partition_lba);
int  fat32_unmount(fat32_t *fs);
uint32_t fat32_free_bytes(fat32_t *fs, bool *known);

int  fat32_stat(fat32_t *fs, const char *path, fat32_stat_t *out);
int  fat32_open(fat32_t *fs, const char *path, uint8_t flags,
                fat32_file_t *file);
int  fat32_read(fat32_file_t *file, void *buffer, uint32_t count);
int  fat32_write(fat32_file_t *file, const void *buffer, uint32_t count);
int  fat32_seek(fat32_file_t *file, int32_t offset, int whence);
int  fat32_close(fat32_file_t *file);
int  fat32_truncate(fat32_t *fs, const char *path);
int  fat32_mkdir(fat32_t *fs, const char *path);
int  fat32_delete(fat32_t *fs, const char *path);
int  fat32_rename(fat32_t *fs, const char *path, const char *new_name);

int  fat32_opendir(fat32_t *fs, const char *path, fat32_dir_t *dir);
int  fat32_readdir(fat32_dir_t *dir, fat32_dir_entry_t *entry);
int  fat32_closedir(fat32_dir_t *dir);

/* Utilities shared with the drive-letter layer. */
bool fat32_validate_83_name(const char *name);
bool fat32_name_to_83(const char *name, uint8_t out[FAT32_NAME_LEN]);
void fat32_83_to_name(const uint8_t raw[FAT32_NAME_LEN], char out[FAT32_NAME_MAX]);

#endif /* TXOS_FS_FAT32_H */
