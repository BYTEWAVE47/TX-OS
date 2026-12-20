/*
 * TX/OS - drivers/com/com.h
 * Legacy 16550-compatible COM-port driver (polled).
 */
#ifndef TXOS_DRIVERS_COM_H
#define TXOS_DRIVERS_COM_H

#include "types.h"

#define COM_DEFAULT_BAUD 115200u

/* Registers the four legacy COM ports with the HAL serial layer and the
 * serial console fallback.  Actual hardware initialization happens in
 * hal_serial_init(). */
int com_init(void);

#endif /* TXOS_DRIVERS_COM_H */
