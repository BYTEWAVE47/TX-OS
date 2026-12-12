/*
 * TX/OS - hal/block/block.c
 * Block-device registry and range checking.
 */
#include "hal/block/block.h"
#include "kstring.h"

static hal_block_device_t *devices[HAL_BLOCK_MAX_DEVICES];
static uint32_t device_count;
static bool block_ready;

int hal_block_init(void)
{
    kmemset(devices, 0, sizeof(devices));
    device_count = 0;
    block_ready = true;
    return TX_OK;
}

int hal_block_register(hal_block_device_t *device)
{
    uint32_t i;
    if (!block_ready || !device || !device->read_sectors)
        return TX_ERR_INVAL;
    if (device->sector_size == 0)
        device->sector_size = HAL_BLOCK_SECTOR_SIZE;
    if (device->sector_size != HAL_BLOCK_SECTOR_SIZE)
        return TX_ERR_UNSUPPORTED;
    if (device_count >= HAL_BLOCK_MAX_DEVICES)
        return TX_ERR_FULL;
    for (i = 0; i < device_count; ++i) {
        if (kstricmp(devices[i]->name, device->name) == 0)
            return TX_ERR_EXIST;
    }
    devices[device_count++] = device;
    return TX_OK;
}

uint32_t hal_block_count(void) { return device_count; }

hal_block_device_t *hal_block_get(uint32_t index)
{
    return index < device_count ? devices[index] : NULL;
}

hal_block_device_t *hal_block_find(const char *name)
{
    uint32_t i;
    if (!name)
        return NULL;
    for (i = 0; i < device_count; ++i) {
        if (kstricmp(devices[i]->name, name) == 0)
            return devices[i];
    }
    return NULL;
}

tx_status_t hal_block_read(hal_block_device_t *device, uint32_t lba,
                           uint32_t count, void *buffer)
{
    if (!device || !buffer || !device->read_sectors)
        return TX_ERR_INVAL;
    if (count == 0)
        return TX_OK;
    if (lba >= device->sector_count ||
        count > device->sector_count - lba)
        return TX_ERR_RANGE;
    return device->read_sectors(device, lba, count, buffer);
}

tx_status_t hal_block_write(hal_block_device_t *device, uint32_t lba,
                            uint32_t count, const void *buffer)
{
    if (!device || !buffer || !device->write_sectors)
        return TX_ERR_INVAL;
    if (device->read_only)
        return TX_ERR_PERM;
    if (count == 0)
        return TX_OK;
    if (lba >= device->sector_count ||
        count > device->sector_count - lba)
        return TX_ERR_RANGE;
    return device->write_sectors(device, lba, count, buffer);
}
