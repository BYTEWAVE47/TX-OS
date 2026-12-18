/*
 * TX/OS - hal/power/power.h
 * ACPI table discovery and machine power control.
 */
#ifndef TXOS_HAL_POWER_H
#define TXOS_HAL_POWER_H

#include "types.h"
#include "error.h"

int  power_init(void);
bool power_shutdown(void);      /* returns false when no ACPI S5 is usable */
void power_reboot(void);        /* does not return */

bool power_acpi_available(void);

#endif /* TXOS_HAL_POWER_H */
