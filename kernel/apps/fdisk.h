/*
 * TX/OS - kernel/apps/fdisk.h
 * Interactive fixed-disk partition editor.
 */
#ifndef TXOS_KERNEL_APPS_FDISK_H
#define TXOS_KERNEL_APPS_FDISK_H

#include "types.h"

/* initial_disk: index into the HAL block-device list, or 0xFFFFFFFF to
 * choose the first fixed disk automatically. */
int fdisk_run(uint32_t initial_disk);
void fdisk_print_help(void);

#endif /* TXOS_KERNEL_APPS_FDISK_H */
