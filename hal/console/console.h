/*
 * TX/OS - hal/console/console.h
 * Character-cell text console with a pluggable rendering backend.
 *
 * The authoritative display is always an 80x25 (or larger) CP437 cell
 * buffer.  VGA text mode renders it through hardware.  A future VESA
 * software-text backend can render the same cells with an 8x16 font.  If
 * neither exists, a serial backend is selected and the console becomes a
 * line-oriented TTY (full-screen applications must check
 * hal_console_is_text()).
 *
 * Supported DOS-flavoured controls: CR, LF, BS, TAB, BEL (ignored on VGA
 * for now), and FF (clear).  LF also returns to column zero for convenience.
 */
#ifndef TXOS_HAL_CONSOLE_H
#define TXOS_HAL_CONSOLE_H

#include "types.h"

#define HAL_CONSOLE_MAX_BACKENDS 4u
#define HAL_ATTR(fg, bg) ((uint8_t)(((bg) << 4) | ((fg) & 0x0F)))
#define HAL_ATTR_DEFAULT HAL_ATTR(7, 0)
#define HAL_ATTR_INVERSE HAL_ATTR(0, 7)

typedef struct hal_console_backend {
    const char *name;
    int priority;
    bool text_mode;
    int  (*probe)(void);
    int  (*init)(uint32_t cols, uint32_t rows);
    void (*put_cell)(uint32_t x, uint32_t y, uint8_t ch, uint8_t attr);
    void (*scroll_up)(uint32_t lines, uint8_t attr);
    void (*clear)(uint8_t attr);
    void (*set_cursor)(uint32_t x, uint32_t y);
    void (*show_cursor)(bool visible);
    void (*write_char)(char ch);   /* used by TTY backends */
} hal_console_backend_t;

int  hal_console_register_backend(const hal_console_backend_t *backend);
int  hal_console_init(uint32_t cols, uint32_t rows);

bool hal_console_ready(void);
bool hal_console_is_text(void);
const char *hal_console_backend_name(void);
uint32_t hal_console_cols(void);
uint32_t hal_console_rows(void);

void hal_console_set_attr(uint8_t attr);
uint8_t hal_console_get_attr(void);
void hal_console_putc(char ch);
void hal_console_write(const char *text);
void hal_console_clear(void);

/* Repaint the whole character-cell buffer through the active text backend
 * and restore the cursor.  Used after a VESA graphics session hands the
 * adapter back to VGA text mode. */
void hal_console_redraw(void);

uint32_t hal_console_cursor_x(void);
uint32_t hal_console_cursor_y(void);
void hal_console_set_cursor(uint32_t x, uint32_t y);
void hal_console_show_cursor(bool visible);

void hal_console_put_cell(uint32_t x, uint32_t y, uint8_t ch, uint8_t attr);
uint8_t hal_console_get_cell(uint32_t x, uint32_t y, uint8_t *attr);
void hal_console_fill(uint32_t x, uint32_t y, uint32_t width,
                      uint32_t height, uint8_t ch, uint8_t attr);

/* Called by the HAL timer/input layer only if a speaker implementation is
 * added later. */
void hal_console_bell(void);

#endif /* TXOS_HAL_CONSOLE_H */
