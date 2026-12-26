/*
 * TX/OS - drivers/ata/ata.h
 * Legacy ATA PIO block driver.  Provides the boot/hard-disk devices used
 * by the FAT32 mount layer; it is entirely behind hal/block.
 */
#ifndef TXOS_DRIVERS_ATA_H
#define TXOS_DRIVERS_ATA_H

#include "types.h"

/* Probes primary and secondary ATA channels (master/slave), registering
 * usable LBA drives with the HAL block layer. */
int  ata_init(void);
uint32_t ata_device_count(void);

#endif /* TXOS_DRIVERS_ATA_H */
