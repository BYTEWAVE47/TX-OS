/*
 * TX/OS - hal/serial/serial.h
 * Abstract polled serial-character devices.
 *
 * The HAL owns the registry and byte-stream API.  A hardware driver (for
 * example drivers/com) supplies the callbacks.  COM1/debug is index 0.
 * Interrupt-driven serial is left for a later revision; polling is enough
 * for boot diagnostics and keeps early bring-up simple.
 */
#ifndef TXOS_HAL_SERIAL_H
#define TXOS_HAL_SERIAL_H

#include "types.h"

#define HAL_SERIAL_MAX_PORTS 4u

typedef struct hal_serial_driver {
    const char *name;
    bool (*init)(void *ctx);
    void (*putc)(void *ctx, char c);
    int  (*getc)(void *ctx);       /* -1 if no byte */
    bool (*rx_ready)(void *ctx);
    bool (*tx_ready)(void *ctx);
} hal_serial_driver_t;

int  hal_serial_init(void);
int  hal_serial_register(uint32_t index, const hal_serial_driver_t *driver,
                         void *ctx);

bool hal_serial_ready(uint32_t index);
const char *hal_serial_name(uint32_t index);

void hal_serial_putc(uint32_t index, char c);
void hal_serial_write(uint32_t index, const char *text);
void hal_serial_write_buffer(uint32_t index, const void *data, size_t length);
int  hal_serial_getc(uint32_t index);
bool hal_serial_rx_ready(uint32_t index);

/* COM1 debug convenience. */
static inline void hal_debug_putc(char c) { hal_serial_putc(0, c); }
static inline void hal_debug_write(const char *s) { hal_serial_write(0, s); }

#endif /* TXOS_HAL_SERIAL_H */
