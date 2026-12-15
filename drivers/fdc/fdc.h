/*
 * TX/OS - drivers/fdc/fdc.h
 * Standard 82077AA-compatible floppy controller.  Supports one 1.44 MiB
 * drive as a removable block device; the FAT layer sees only hal/block.
 */
#ifndef TXOS_DRIVERS_FDC_H
#define TXOS_DRIVERS_FDC_H

#include "types.h"

int fdc_init(void);
uint32_t fdc_device_count(void);

#endif /* TXOS_DRIVERS_FDC_H */
