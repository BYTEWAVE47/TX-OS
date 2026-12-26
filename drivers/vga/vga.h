/*
 * TX/OS - drivers/vga/vga.h
 * Direct VGA/MDA text-mode console backend.  This is the baseline video
 * path and uses the adapter's hardware CP437 font.
 */
#ifndef TXOS_DRIVERS_VGA_H
#define TXOS_DRIVERS_VGA_H

#include "types.h"

/* Detects text-capable hardware and registers a console backend.  Returns
 * TX_ERR_NODEV when no text adapter is usable. */
int  vga_init(void);
bool vga_text_present(void);

#endif /* TXOS_DRIVERS_VGA_H */
