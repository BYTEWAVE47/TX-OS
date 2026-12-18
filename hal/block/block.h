/*
 * TX/OS - hal/block/block.h
 * Abstract sector block devices.  Filesystems see only this interface and
 * never touch ATA/IDE registers.
 */
#ifndef TXOS_HAL_BLOCK_H
#define TXOS_HAL_BLOCK_H

#include "types.h"
#include "error.h"

#define HAL_BLOCK_MAX_DEVICES 8u
#define HAL_BLOCK_MAX_NAME    16u
#define HAL_BLOCK_SECTOR_SIZE 512u

typedef struct hal_block_device hal_block_device_t;

typedef tx_status_t (*hal_block_read_fn)(hal_block_device_t *dev,
                                         uint32_t lba, uint32_t count,
                                         void *buffer);
typedef tx_status_t (*hal_block_write_fn)(hal_block_device_t *dev,
                                          uint32_t lba, uint32_t count,
                                          const void *buffer);

struct hal_block_device {
    char     name[HAL_BLOCK_MAX_NAME];
    uint32_t sector_count;
    uint16_t sector_size;
    bool     read_only;
    bool     removable;
    uint8_t  reserved[2];
    hal_block_read_fn  read_sectors;
    hal_block_write_fn write_sectors;
    void    *private_data;
};

int hal_block_init(void);
int hal_block_register(hal_block_device_t *device);
uint32_t hal_block_count(void);
hal_block_device_t *hal_block_get(uint32_t index);
hal_block_device_t *hal_block_find(const char *name);

tx_status_t hal_block_read(hal_block_device_t *device, uint32_t lba,
                           uint32_t count, void *buffer);
tx_status_t hal_block_write(hal_block_device_t *device, uint32_t lba,
                            uint32_t count, const void *buffer);

#endif /* TXOS_HAL_BLOCK_H */
