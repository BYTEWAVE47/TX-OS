/*
 * TX/OS - drivers/vga/vga.c
 * 80x25 character-cell VGA/MDA backend.
 *
 * The console buffer is authoritative; this backend merely mirrors cells
 * to video memory.  We probe memory and CRTC accessibility because "VGA
 * text mode exists" is treated as unverified.  The BIOS/GRUB is expected to
 * have selected a text mode before entering the kernel.  Mode setting via
 * a real-mode trampoline is deliberately deferred; if the current mode is
 * not text, the memory probe fails or the serial fallback takes over.
 */
#include "drivers/vga/vga.h"
#include "hal/console/console.h"
#include "hal/cpu/cpu.h"
#include "cp437.h"
#include "error.h"
#include "kprintf.h"

#define VGA_TEXT_COLS 80u
#define VGA_TEXT_ROWS 25u

static volatile uint16_t *video_mem;
static uint16_t crtc_port;
static uint16_t mem_cols = VGA_TEXT_COLS;
static uint16_t mem_rows = VGA_TEXT_ROWS;
static uint16_t view_cols = VGA_TEXT_COLS;
static uint16_t view_rows = VGA_TEXT_ROWS;
static bool detected;
static bool backend_registered;
static uint8_t saved_attr = HAL_ATTR_DEFAULT;

static void crtc_write(uint8_t index, uint8_t value)
{
    hal_io_outb(crtc_port, index);
    hal_io_outb(crtc_port + 1, value);
}

static void vga_update_cursor_shape(bool visible)
{
    if (visible) {
        crtc_write(0x0A, 14);       /* cursor start scan line */
        crtc_write(0x0B, 15);       /* cursor end scan line */
    } else {
        crtc_write(0x0A, 0x20);     /* disable cursor */
    }
}

static bool probe_memory(volatile uint16_t *base)
{
    uint16_t s0 = base[0];
    uint16_t s1 = base[1];
    uint16_t s40 = base[40];
    bool ok;

    base[0] = 0x55AA;
    base[1] = 0xAA55;
    base[40] = 0x1234;
    ok = (base[0] == 0x55AA && base[1] == 0xAA55 && base[40] == 0x1234);

    base[0] = s0;
    base[1] = s1;
    base[40] = s40;
    return ok;
}

static int vga_probe(void)
{
    uint8_t misc;
    uint8_t mode;
    bool color;
    uint16_t candidate_port;
    volatile uint16_t *candidate_mem;

    if (detected)
        return TX_OK;

    /* The BIOS data area records the mode the firmware actually selected.
     * CRTC data registers are write-only on real VGA hardware, so reading
     * them back is not a reliable presence test (and emulators often return
     * 0xFF).  Trust the BDA mode and verify that text memory is writable. */
    mode = *(volatile uint8_t *)0x449;
    if (mode > 3 && mode != 7)
        return TX_ERR_NODEV;

    misc = hal_io_inb(0x3CC);
    color = (misc & 0x01u) != 0;
    if (mode == 7)
        color = false;              /* monochrome text */
    else if (mode <= 3)
        color = true;               /* colour text */

    candidate_port = color ? 0x3D4 : 0x3B4;
    candidate_mem = color ? (volatile uint16_t *)0xB8000
                          : (volatile uint16_t *)0xB0000;

    if (probe_memory(candidate_mem)) {
        crtc_port = candidate_port;
        video_mem = candidate_mem;
        detected = true;
        return TX_OK;
    }

    /* Try the other legacy text aperture.  A few firmware/chipset
     * combinations leave the Misc register in an unexpected state. */
    candidate_port = color ? 0x3B4 : 0x3D4;
    candidate_mem = color ? (volatile uint16_t *)0xB0000
                          : (volatile uint16_t *)0xB8000;
    if (probe_memory(candidate_mem)) {
        crtc_port = candidate_port;
        video_mem = candidate_mem;
        detected = true;
        return TX_OK;
    }

    return TX_ERR_NODEV;
}

static int vga_backend_probe(void)
{
    return vga_probe();
}

static int vga_backend_init(uint32_t cols, uint32_t rows)
{
    uint32_t y;
    if (vga_probe() != TX_OK)
        return TX_ERR_NODEV;
    if (cols > mem_cols || rows > mem_rows)
        return TX_ERR_UNSUPPORTED;
    view_cols = (uint16_t)cols;
    view_rows = (uint16_t)rows;

    if (crtc_port == 0)
        return TX_ERR_NODEV;

    for (y = 0; y < mem_rows; ++y) {
        uint32_t x;
        for (x = 0; x < mem_cols; ++x)
            video_mem[y * mem_cols + x] =
                (uint16_t)(' ' | ((uint16_t)HAL_ATTR_DEFAULT << 8));
    }
    vga_update_cursor_shape(true);
    crtc_write(0x0E, 0);
    crtc_write(0x0F, 0);
    saved_attr = HAL_ATTR_DEFAULT;
    return TX_OK;
}

static void vga_put_cell(uint32_t x, uint32_t y, uint8_t ch, uint8_t attr)
{
    if (!detected || !video_mem || x >= view_cols || y >= view_rows)
        return;
    video_mem[y * mem_cols + x] = (uint16_t)ch | ((uint16_t)attr << 8);
    saved_attr = attr;
}

static void vga_clear(uint8_t attr);

static void vga_scroll_up(uint32_t lines, uint8_t attr)
{
    uint32_t y, x;
    uint16_t blank = (uint16_t)(' ' | ((uint16_t)attr << 8));

    if (!detected || !video_mem || lines == 0)
        return;
    if (lines >= view_rows) {
        vga_clear(attr);
        return;
    }

    /* Hardware text memory is scrolled a row at a time; only the new
     * bottom row is written as blanks.  This avoids the clear+full-repaint
     * flash the old console produced. */
    for (y = lines; y < view_rows; ++y) {
        for (x = 0; x < view_cols; ++x)
            video_mem[(y - lines) * mem_cols + x] =
                video_mem[y * mem_cols + x];
    }
    for (y = view_rows - lines; y < view_rows; ++y) {
        for (x = 0; x < view_cols; ++x)
            video_mem[y * mem_cols + x] = blank;
    }
    saved_attr = attr;
}

static void vga_clear(uint8_t attr)
{
    uint32_t y, x;
    uint16_t cell = (uint16_t)(' ' | ((uint16_t)attr << 8));
    if (!detected || !video_mem)
        return;
    for (y = 0; y < mem_rows; ++y)
        for (x = 0; x < mem_cols; ++x)
            video_mem[y * mem_cols + x] = cell;
    saved_attr = attr;
}

static void vga_set_cursor(uint32_t x, uint32_t y)
{
    uint16_t pos;
    if (!detected)
        return;
    if (x >= mem_cols) x = mem_cols - 1;
    if (y >= mem_rows) y = mem_rows - 1;
    pos = (uint16_t)(y * mem_cols + x);
    crtc_write(0x0E, (uint8_t)(pos >> 8));
    crtc_write(0x0F, (uint8_t)(pos & 0xFF));
}

static void vga_show_cursor(bool visible)
{
    TX_UNUSED_VAR(saved_attr);
    vga_update_cursor_shape(visible);
}

static void vga_write_char(char ch)
{
    /* Only used by a TTY fallback; VGA is a cell backend.  Keep a harmless
     * implementation for completeness. */
    TX_UNUSED_VAR(ch);
}

static const hal_console_backend_t vga_backend = {
    .name = "VGA text",
    .priority = 100,
    .text_mode = true,
    .probe = vga_backend_probe,
    .init = vga_backend_init,
    .put_cell = vga_put_cell,
    .scroll_up = vga_scroll_up,
    .clear = vga_clear,
    .set_cursor = vga_set_cursor,
    .show_cursor = vga_show_cursor,
    .write_char = vga_write_char
};

int vga_init(void)
{
    if (vga_probe() != TX_OK) {
        klog("vga", "No text-mode VGA/MDA adapter detected");
        return TX_ERR_NODEV;
    }
    if (!backend_registered) {
        int rc = hal_console_register_backend(&vga_backend);
        if (rc != TX_OK)
            return rc;
        backend_registered = true;
    }
    klog("vga", "Text adapter probed at %s text memory",
         (video_mem == (volatile uint16_t *)0xB8000) ? "B8000" : "B0000");
    return TX_OK;
}

bool vga_text_present(void)
{
    return detected;
}
