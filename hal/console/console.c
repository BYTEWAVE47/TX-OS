/*
 * TX/OS - hal/console/console.c
 * Backend-independent cell console, cursor, scrolling, and CP437 output.
 */
#include "hal/console/console.h"
#include "hal/serial/serial.h"
#include "config.h"
#include "error.h"
#include "cp437.h"
#include "kstring.h"

typedef struct console_state {
    uint16_t cells[TX_CONSOLE_MAX_ROWS][TX_CONSOLE_MAX_COLS];
    uint32_t cols;
    uint32_t rows;
    uint32_t cursor_x;
    uint32_t cursor_y;
    uint32_t tty_column;      /* column estimate for line-oriented backends */
    uint8_t attr;
    bool ready;
    bool cursor_visible;
    const hal_console_backend_t *backend;
} console_state_t;

static console_state_t con;
static const hal_console_backend_t *backends[HAL_CONSOLE_MAX_BACKENDS];
static uint32_t backend_count;

static bool console_bounds(uint32_t x, uint32_t y)
{
    return x < con.cols && y < con.rows;
}

static void backend_put_cell(uint32_t x, uint32_t y, uint8_t ch, uint8_t attr)
{
    if (con.backend && con.backend->text_mode && con.backend->put_cell)
        con.backend->put_cell(x, y, ch, attr);
}

static void backend_cursor(void)
{
    if (con.backend && con.backend->text_mode && con.backend->set_cursor)
        con.backend->set_cursor(con.cursor_x, con.cursor_y);
}

static void redraw_all(void)
{
    uint32_t y, x;
    if (!con.backend || !con.backend->text_mode)
        return;
    if (con.backend->clear)
        con.backend->clear(con.attr);
    for (y = 0; y < con.rows; ++y) {
        for (x = 0; x < con.cols; ++x) {
            uint16_t cell = con.cells[y][x];
            backend_put_cell(x, y, (uint8_t)(cell & 0xFF),
                             (uint8_t)(cell >> 8));
        }
    }
    backend_cursor();
}

static void console_scroll(void)
{
    uint32_t y, x;
    uint16_t blank = (uint16_t)(' ' | ((uint16_t)con.attr << 8));

    if (con.rows <= 1)
        return;

    /* Move the shadow buffer up one row; copying forward keeps the source
     * row intact until it has been consumed. */
    for (y = 1; y < con.rows; ++y)
        kmemcpy(&con.cells[y - 1][0], &con.cells[y][0],
                con.cols * sizeof(uint16_t));
    for (x = 0; x < con.cols; ++x)
        con.cells[con.rows - 1][x] = blank;

    if (con.backend && con.backend->text_mode) {
        /* Video-memory scroll is a single row copy on VGA instead of a
         * clear plus a 2,000-cell repaint, which is what caused the visible
         * flash in DOSBox-X. */
        if (con.backend->scroll_up)
            con.backend->scroll_up(1, con.attr);
        else
            redraw_all();
    }
}

static void console_newline(void)
{
    con.cursor_x = 0;
    if (con.cursor_y + 1 >= con.rows)
        console_scroll();
    else
        ++con.cursor_y;
}

static void console_put_raw(uint8_t ch)
{
    if (!con.ready)
        return;

    if (!con.backend || !con.backend->text_mode) {
        if (con.backend && con.backend->write_char)
            con.backend->write_char((char)ch);
        return;
    }

    if (con.cursor_x >= con.cols)
        console_newline();

    {
        uint16_t cell = (uint16_t)ch | ((uint16_t)con.attr << 8);
        con.cells[con.cursor_y][con.cursor_x] = cell;
        backend_put_cell(con.cursor_x, con.cursor_y, ch, con.attr);
    }
    ++con.cursor_x;
    if (con.cursor_x >= con.cols)
        console_newline();
}

int hal_console_register_backend(const hal_console_backend_t *backend)
{
    if (!backend || backend_count >= HAL_CONSOLE_MAX_BACKENDS)
        return TX_ERR_FULL;
    backends[backend_count++] = backend;
    return TX_OK;
}

int hal_console_init(uint32_t cols, uint32_t rows)
{
    const hal_console_backend_t *best = NULL;
    bool tried[HAL_CONSOLE_MAX_BACKENDS];
    uint32_t i;

    if (cols == 0 || rows == 0) {
        cols = 80;
        rows = 25;
    }
    if (cols > TX_CONSOLE_MAX_COLS)
        cols = TX_CONSOLE_MAX_COLS;
    if (rows > TX_CONSOLE_MAX_ROWS)
        rows = TX_CONSOLE_MAX_ROWS;

    kmemset(&con, 0, sizeof(con));
    kmemset(tried, 0, sizeof(tried));
    con.cols = cols;
    con.rows = rows;
    con.attr = HAL_ATTR_DEFAULT;
    con.cursor_visible = true;

    /* Try backends from highest to lowest priority.  A backend that probes
     * successfully but fails to initialise must not prevent the serial TTY
     * fallback from taking over. */
    for (;;) {
        const hal_console_backend_t *candidate = NULL;
        uint32_t candidate_index = 0;

        for (i = 0; i < backend_count; ++i) {
            const hal_console_backend_t *b = backends[i];
            if (tried[i])
                continue;
            if (b->probe && b->probe() != TX_OK)
                continue;
            if (!candidate || b->priority > candidate->priority) {
                candidate = b;
                candidate_index = i;
            }
        }
        if (!candidate)
            break;

        tried[candidate_index] = true;
        if (candidate->init && candidate->init(cols, rows) != TX_OK)
            continue;
        best = candidate;
        break;
    }

    if (!best)
        return TX_ERR_NODEV;

    con.backend = best;
    con.ready = true;
    con.cursor_x = 0;
    con.cursor_y = 0;
    con.cursor_visible = true;
    hal_console_clear();
    if (best->text_mode && con.backend->show_cursor)
        con.backend->show_cursor(true);
    return TX_OK;
}

bool hal_console_ready(void) { return con.ready; }
bool hal_console_is_text(void) {
    return con.ready && con.backend && con.backend->text_mode;
}
const char *hal_console_backend_name(void) {
    return (con.backend && con.backend->name) ? con.backend->name : "none";
}
uint32_t hal_console_cols(void) { return con.cols; }
uint32_t hal_console_rows(void) { return con.rows; }
void hal_console_set_attr(uint8_t attr) { con.attr = attr; }
uint8_t hal_console_get_attr(void) { return con.attr; }
uint32_t hal_console_cursor_x(void) { return con.cursor_x; }
uint32_t hal_console_cursor_y(void) { return con.cursor_y; }

void hal_console_set_cursor(uint32_t x, uint32_t y)
{
    if (x >= con.cols)
        x = con.cols - 1;
    if (y >= con.rows)
        y = con.rows - 1;
    con.cursor_x = x;
    con.cursor_y = y;
    backend_cursor();
}

void hal_console_show_cursor(bool visible)
{
    con.cursor_visible = visible;
    if (con.backend && con.backend->text_mode && con.backend->show_cursor)
        con.backend->show_cursor(visible);
}

void hal_console_clear(void)
{
    uint32_t y, x;
    uint16_t blank = (uint16_t)(' ' | ((uint16_t)con.attr << 8));
    for (y = 0; y < con.rows; ++y) {
        for (x = 0; x < con.cols; ++x)
            con.cells[y][x] = blank;
    }
    con.cursor_x = 0;
    con.cursor_y = 0;
    if (con.backend && con.backend->text_mode && con.backend->clear)
        con.backend->clear(con.attr);
    backend_cursor();
}

void hal_console_redraw(void)
{
    if (!con.ready)
        return;
    redraw_all();
    if (con.backend && con.backend->text_mode && con.backend->show_cursor)
        con.backend->show_cursor(con.cursor_visible);
}

static void tty_put_raw(uint8_t ch)
{
    if (con.backend && con.backend->write_char)
        con.backend->write_char((char)ch);
}

static void tty_advance(void)
{
    if (con.tty_column + 1 >= con.cols)
        con.tty_column = 0;
    else
        ++con.tty_column;
}

static void console_putc_core(char ch, bool flush_cursor)
{
    uint8_t c = (uint8_t)ch;
    bool text;

    if (!con.ready)
        return;
    text = con.backend && con.backend->text_mode;

    switch (c) {
    case '\r':
        con.cursor_x = 0;
        con.tty_column = 0;
        if (text) {
            if (flush_cursor)
                backend_cursor();
        } else {
            tty_put_raw('\r');
        }
        return;
    case '\n':
        if (text)
            console_newline();
        else {
            tty_put_raw('\n');
            con.cursor_x = 0;
            con.tty_column = 0;
        }
        if (text && flush_cursor)
            backend_cursor();
        return;
    case '\b':
        if (text) {
            if (con.cursor_x > 0)
                --con.cursor_x;
            else if (con.cursor_y > 0) {
                --con.cursor_y;
                con.cursor_x = con.cols - 1;
            }
            if (flush_cursor)
                backend_cursor();
        } else {
            tty_put_raw('\b');
            if (con.tty_column > 0)
                --con.tty_column;
            con.cursor_x = con.tty_column;
        }
        return;
    case '\t':
        if (text) {
            do {
                console_put_raw(' ');
            } while (con.cursor_x != 0 && (con.cursor_x % 8) != 0);
            if (flush_cursor)
                backend_cursor();
        } else {
            uint32_t spaces = 8u - (con.tty_column & 7u);
            while (spaces--)
                tty_put_raw(' ');
            con.tty_column += 8u - (con.tty_column & 7u);
            con.tty_column %= con.cols;
            con.cursor_x = con.tty_column;
        }
        return;
    case '\f':
        if (text)
            hal_console_clear();
        else {
            tty_put_raw('\f');
            con.cursor_x = 0;
            con.cursor_y = 0;
            con.tty_column = 0;
        }
        return;
    case '\a':
        hal_console_bell();
        return;
    default:
        break;
    }

    if (!text) {
        tty_put_raw(cp437_to_ascii(c));
        con.cursor_x = (con.tty_column + 1) % con.cols;
        tty_advance();
        return;
    }
    console_put_raw(c);
    if (flush_cursor)
        backend_cursor();
}

void hal_console_putc(char ch)
{
    console_putc_core(ch, true);
}

void hal_console_write(const char *text)
{
    if (!text)
        return;
    /* Batch output: one CRTC cursor update per string instead of per
     * character.  kprintf() routes every formatted fragment through here,
     * and cursor I/O was a measurable part of full-screen redraws. */
    while (*text)
        console_putc_core(*text++, false);
    if (con.ready && con.backend && con.backend->text_mode)
        backend_cursor();
}

void hal_console_put_cell(uint32_t x, uint32_t y, uint8_t ch, uint8_t attr)
{
    uint16_t cell;
    if (!con.ready || !hal_console_is_text() || !console_bounds(x, y))
        return;
    cell = (uint16_t)ch | ((uint16_t)attr << 8);
    if (con.cells[y][x] == cell)
        return;                    /* skip untouched cells: no video write */
    con.cells[y][x] = cell;
    backend_put_cell(x, y, ch, attr);
}

uint8_t hal_console_get_cell(uint32_t x, uint32_t y, uint8_t *attr)
{
    uint16_t cell;
    if (!con.ready || !console_bounds(x, y)) {
        if (attr)
            *attr = con.attr;
        return ' ';
    }
    cell = con.cells[y][x];
    if (attr)
        *attr = (uint8_t)(cell >> 8);
    return (uint8_t)(cell & 0xFF);
}

void hal_console_fill(uint32_t x, uint32_t y, uint32_t width,
                      uint32_t height, uint8_t ch, uint8_t attr)
{
    uint32_t ix, iy;
    if (!con.ready || !hal_console_is_text())
        return;
    for (iy = y; iy < y + height && iy < con.rows; ++iy) {
        for (ix = x; ix < x + width && ix < con.cols; ++ix)
            hal_console_put_cell(ix, iy, ch, attr);
    }
}

void hal_console_bell(void)
{
    /* A PC-speaker driver is intentionally absent in v1.  Keep the call
     * site so adding one does not disturb the console ABI. */
#if TX_SERIAL_DEBUG
    hal_debug_putc('\a');
#endif
}
