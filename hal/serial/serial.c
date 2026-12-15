/*
 * TX/OS - hal/serial/serial.c
 * Registry and byte-stream glue for polled serial devices.
 */
#include "hal/serial/serial.h"
#include "error.h"
#include "kstring.h"

typedef struct serial_slot {
    const hal_serial_driver_t *driver;
    void *ctx;
    bool ready;
    bool initialized;
} serial_slot_t;

static serial_slot_t slots[HAL_SERIAL_MAX_PORTS];

int hal_serial_register(uint32_t index, const hal_serial_driver_t *driver,
                        void *ctx)
{
    if (index >= HAL_SERIAL_MAX_PORTS || !driver)
        return TX_ERR_INVAL;
    if (slots[index].driver)
        return TX_ERR_BUSY;
    slots[index].driver = driver;
    slots[index].ctx = ctx;
    slots[index].ready = false;
    slots[index].initialized = false;
    return TX_OK;
}

int hal_serial_init(void)
{
    uint32_t i;
    int result = TX_ERR_NODEV;
    for (i = 0; i < HAL_SERIAL_MAX_PORTS; ++i) {
        serial_slot_t *s = &slots[i];
        if (!s->driver || s->initialized)
            continue;
        s->initialized = true;
        s->ready = s->driver->init ? s->driver->init(s->ctx) : true;
        if (s->ready)
            result = TX_OK;
    }
    return result;
}

bool hal_serial_ready(uint32_t index)
{
    return index < HAL_SERIAL_MAX_PORTS && slots[index].ready;
}

const char *hal_serial_name(uint32_t index)
{
    if (index >= HAL_SERIAL_MAX_PORTS || !slots[index].driver ||
        !slots[index].driver->name)
        return "none";
    return slots[index].driver->name;
}

void hal_serial_putc(uint32_t index, char c)
{
    if (index >= HAL_SERIAL_MAX_PORTS || !slots[index].ready)
        return;
    if (slots[index].driver->tx_ready &&
        !slots[index].driver->tx_ready(slots[index].ctx))
        return;
    if (slots[index].driver->putc)
        slots[index].driver->putc(slots[index].ctx, c);
}

void hal_serial_write(uint32_t index, const char *text)
{
    if (!text)
        return;
    while (*text)
        hal_serial_putc(index, *text++);
}

void hal_serial_write_buffer(uint32_t index, const void *data, size_t length)
{
    const char *p = (const char *)data;
    size_t i;
    if (!data)
        return;
    for (i = 0; i < length; ++i)
        hal_serial_putc(index, p[i]);
}

int hal_serial_getc(uint32_t index)
{
    if (index >= HAL_SERIAL_MAX_PORTS || !slots[index].ready ||
        !slots[index].driver->getc)
        return -1;
    return slots[index].driver->getc(slots[index].ctx);
}

bool hal_serial_rx_ready(uint32_t index)
{
    if (index >= HAL_SERIAL_MAX_PORTS || !slots[index].ready)
        return false;
    if (slots[index].driver->rx_ready)
        return slots[index].driver->rx_ready(slots[index].ctx);
    return slots[index].driver->getc != NULL;
}
