/*
 * TX/OS - kernel/fs/fs.h
 * DOS-style drive-letter layer over one or more FAT32 volumes.
 *
 * A: and B: are reserved for floppy-class media.  The first mounted FAT32
 * volume becomes C:.  Paths use backslashes, are case-insensitive, and are
 * always 8.3.  Each drive keeps its own current directory, like DOS.
 */
#ifndef TXOS_KERNEL_FS_H
#define TXOS_KERNEL_FS_H

#include "types.h"
#include "error.h"
#include "hal/block/block.h"
#include "fs/fat32/fat32.h"

#define FS_MAX_DRIVES 26u
#define FS_CWD_MAX    FAT32_PATH_MAX

#define FS_OPEN_READ     0x01u
#define FS_OPEN_WRITE    0x02u
#define FS_OPEN_CREATE   0x04u
#define FS_OPEN_TRUNCATE 0x08u

typedef struct fs_file {
    fat32_file_t fat;
    uint8_t drive;
    bool open;
} fs_file_t;

typedef struct fs_stat {
    char     name[FAT32_NAME_MAX];
    uint8_t  attr;
    bool     is_dir;
    uint32_t size;
    uint32_t first_cluster;
    uint16_t date;
    uint16_t time;
} fs_stat_t;

typedef struct fs_dir_iter {
    fat32_dir_t fat;
    uint8_t drive;
    bool open;
    bool filter;
    char pattern[FAT32_NAME_MAX];
} fs_dir_iter_t;

int  fs_init(void);
uint32_t fs_drive_count(void);
bool fs_has_drives(void);
uint8_t fs_current_drive(void);
char fs_current_drive_letter(void);
bool fs_drive_mounted(uint8_t drive_index);
int  fs_set_drive(char letter);

int  fs_chdir(const char *path);
int  fs_getcwd(char *buffer, size_t size);
int  fs_getcwd_for(uint8_t drive_index, char *buffer, size_t size);

int  fs_open(const char *path, uint8_t flags, fs_file_t *file);
int  fs_read(fs_file_t *file, void *buffer, uint32_t count);
int  fs_write(fs_file_t *file, const void *buffer, uint32_t count);
int  fs_seek(fs_file_t *file, int32_t offset, int whence);
int  fs_close(fs_file_t *file);

int  fs_stat(const char *path, fs_stat_t *out);
int  fs_mkdir(const char *path);
int  fs_delete(const char *path);
int  fs_rename(const char *path, const char *newname);

/* Opens a directory or a wildcard file group.  "DIR *.TXT" style specs are
 * accepted: the last component may contain DOS '*'/'?' wildcards. */
int  fs_opendir(const char *spec, fs_dir_iter_t *iter);
int  fs_readdir(fs_dir_iter_t *iter, fs_stat_t *entry);
int  fs_closedir(fs_dir_iter_t *iter);

uint32_t fs_free_bytes(uint8_t drive_index, bool *known);

/* Physical disk behind a mounted drive, for disk utilities such as FDISK.
 * Returns TX_ERR_NODEV when the drive is not mounted. */
int  fs_drive_device(uint8_t drive_index, hal_block_device_t **device_out,
                     uint32_t *partition_lba_out);

/* Convert an arbitrary user path to the canonical drive-relative path.
 * Mostly useful for diagnostics and for the executable API. */
int  fs_resolve_path(const char *path, uint8_t *drive_out,
                     char *absolute_out, size_t absolute_size);

#endif /* TXOS_KERNEL_FS_H */
