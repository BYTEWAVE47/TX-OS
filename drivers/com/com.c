/*
 * TX/OS - drivers/com/com.c
 * Polled 8250/16450/16550 UART support at the standard PC I/O bases.
 */
#include "drivers/com/com.h"
#include "hal/serial/serial.h"
#include "hal/console/console.h"
#include "hal/cpu/cpu.h"
#include "error.h"
#include "kprintf.h"

#define UART_RBR 0u
#define UART_THR 0u
#define UART_IER 1u
#define UART_FCR 2u
#define UART_LCR 3u
#define UART_MCR 4u
#define UART_LSR 5u
#define UART_MSR 6u
#define UART_SCR 7u

typedef struct com_port {
    uint16_t base;
    uint32_t baud;
    bool present;
    bool ready;
} com_port_t;

static const uint16_t legacy_bases[4] = { 0x3F8, 0x2F8, 0x3E8, 0x2E8 };
static com_port_t ports[4];

static void uart_set_baud(uint16_t base, uint32_t baud)
{
    uint16_t divisor;
    if (baud == 0)
        baud = COM_DEFAULT_BAUD;
    divisor = (uint16_t)(115200u / baud);
    if (divisor == 0)
        divisor = 1;

    hal_io_outb(base + UART_LCR, 0x80);    /* DLAB */
    hal_io_outb(base + UART_RBR, (uint8_t)(divisor & 0xFF));
    hal_io_outb(base + UART_IER, (uint8_t)(divisor >> 8));
    hal_io_outb(base + UART_LCR, 0x03);    /* 8 data, no parity, 1 stop */
}

static bool uart_wait_tx_empty(uint16_t base)
{
    uint32_t spins;
    for (spins = 0; spins < 100000u; ++spins) {
        if ((hal_io_inb(base + UART_LSR) & 0x60u) == 0x60u)
            return true;
    }
    return false;
}

static bool uart_wait_rx_ready(uint16_t base)
{
    uint32_t spins;
    for (spins = 0; spins < 100000u; ++spins) {
        if (hal_io_inb(base + UART_LSR) & 0x01u)
            return true;
    }
    return false;
}

static bool uart_loopback_test(uint16_t base)
{
    uint8_t old_mcr;
    uint8_t old_ier;
    uint8_t old_lcr;
    bool ok;

    if (hal_io_inb(base + UART_LSR) == 0xFFu)
        return false;

    old_mcr = hal_io_inb(base + UART_MCR);
    old_ier = hal_io_inb(base + UART_IER);
    old_lcr = hal_io_inb(base + UART_LCR);

    hal_io_outb(base + UART_IER, 0x00);
    uart_set_baud(base, COM_DEFAULT_BAUD);
    hal_io_outb(base + UART_FCR, 0xC7);    /* enable/clear FIFOs */
    hal_io_outb(base + UART_MCR, 0x10);    /* loopback */
    hal_io_outb(base + UART_THR, 0xA5);

    ok = uart_wait_rx_ready(base) && hal_io_inb(base + UART_RBR) == 0xA5;

    hal_io_outb(base + UART_MCR, old_mcr);
    hal_io_outb(base + UART_LCR, 0x80);
    hal_io_outb(base + UART_RBR, 1);
    hal_io_outb(base + UART_IER, 0);
    hal_io_outb(base + UART_LCR, old_lcr);
    hal_io_outb(base + UART_IER, old_ier);
    return ok;
}

static bool com_driver_init(void *ctx)
{
    com_port_t *p = (com_port_t *)ctx;
    uint8_t mcr;

    if (!p)
        return false;
    p->present = uart_loopback_test(p->base);
    if (!p->present)
        return false;

    hal_io_outb(p->base + UART_IER, 0x00);     /* polled operation */
    uart_set_baud(p->base, p->baud);
    hal_io_outb(p->base + UART_FCR, 0xC7);
    mcr = 0x03;                                /* DTR + RTS */
    if (p->base == 0x3F8 || p->base == 0x2F8)
        mcr |= 0x08;                           /* OUT2, harmless */
    hal_io_outb(p->base + UART_MCR, mcr);
    p->ready = true;
    return true;
}

static void com_driver_putc(void *ctx, char c)
{
    com_port_t *p = (com_port_t *)ctx;
    if (!p || !p->ready)
        return;
    if (uart_wait_tx_empty(p->base))
        hal_io_outb(p->base + UART_THR, (uint8_t)c);
}

static int com_driver_getc(void *ctx)
{
    com_port_t *p = (com_port_t *)ctx;
    if (!p || !p->ready)
        return -1;
    if ((hal_io_inb(p->base + UART_LSR) & 0x01u) == 0)
        return -1;
    return (int)hal_io_inb(p->base + UART_RBR);
}

static bool com_driver_rx_ready(void *ctx)
{
    com_port_t *p = (com_port_t *)ctx;
    return p && p->ready &&
           (hal_io_inb(p->base + UART_LSR) & 0x01u) != 0;
}

static bool com_driver_tx_ready(void *ctx)
{
    com_port_t *p = (com_port_t *)ctx;
    return p && p->ready &&
           (hal_io_inb(p->base + UART_LSR) & 0x60u) == 0x60u;
}

static const hal_serial_driver_t com_driver = {
    .name = "16550 UART",
    .init = com_driver_init,
    .putc = com_driver_putc,
    .getc = com_driver_getc,
    .rx_ready = com_driver_rx_ready,
    .tx_ready = com_driver_tx_ready
};

static int com_console_probe(void)
{
    return hal_serial_ready(0) ? TX_OK : TX_ERR_NODEV;
}

static int com_console_init(uint32_t cols, uint32_t rows)
{
    TX_UNUSED_VAR(cols);
    TX_UNUSED_VAR(rows);
    return hal_serial_ready(0) ? TX_OK : TX_ERR_NODEV;
}

static void com_console_put_cell(uint32_t x, uint32_t y, uint8_t ch,
                                 uint8_t attr)
{
    TX_UNUSED_VAR(x);
    TX_UNUSED_VAR(y);
    TX_UNUSED_VAR(ch);
    TX_UNUSED_VAR(attr);
}

static void com_console_clear(uint8_t attr)
{
    TX_UNUSED_VAR(attr);
}

static void com_console_cursor(uint32_t x, uint32_t y)
{
    TX_UNUSED_VAR(x);
    TX_UNUSED_VAR(y);
}

static void com_console_show_cursor(bool visible)
{
    TX_UNUSED_VAR(visible);
}

static void com_console_write_char(char c)
{
    hal_serial_putc(0, c);
}

static const hal_console_backend_t com_console_backend = {
    .name = "COM1",
    .priority = 10,
    .text_mode = false,
    .probe = com_console_probe,
    .init = com_console_init,
    .put_cell = com_console_put_cell,
    .clear = com_console_clear,
    .set_cursor = com_console_cursor,
    .show_cursor = com_console_show_cursor,
    .write_char = com_console_write_char
};

int com_init(void)
{
    uint32_t i;
    int last = TX_ERR_NODEV;

    for (i = 0; i < 4; ++i) {
        ports[i].base = legacy_bases[i];
        ports[i].baud = COM_DEFAULT_BAUD;
        ports[i].present = false;
        ports[i].ready = false;
        last = hal_serial_register(i, &com_driver, &ports[i]);
        if (last != TX_OK)
            return last;
    }

    return hal_console_register_backend(&com_console_backend);
}
