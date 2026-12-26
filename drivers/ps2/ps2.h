/*
 * TX/OS - drivers/ps2/ps2.h
 * Legacy PS/2 controller keyboard and mouse.
 */
#ifndef TXOS_DRIVERS_PS2_H
#define TXOS_DRIVERS_PS2_H

#include "types.h"

int  ps2_init(void);
bool ps2_keyboard_ok(void);
bool ps2_mouse_ok(void);

#endif /* TXOS_DRIVERS_PS2_H */
