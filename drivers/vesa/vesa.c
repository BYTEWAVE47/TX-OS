/*
 * TX/OS - drivers/vesa/vesa.c
 * Protected-mode-safe VBE discovery stub.
 *
 * There is intentionally no BIOS call here.  Invoking INT 10h while the
 * CPU is in 32-bit protected mode is invalid; a real-mode transition is
 * required.  The implementation keeps the seam explicit and returns a
 * clean failure so the console can choose VGA or serial.
 */
#include "drivers/vesa/vesa.h"
#include "error.h"
#include "kprintf.h"

static vesa_display_t display;

int vesa_init(void)
{
    display.available = false;
    display.mode = 0xFFFFu;
    display.width = 0;
    display.height = 0;
    display.bpp = 0;
    display.pitch = 0;
    display.framebuffer = 0;
    display.linear = false;

    /* TODO(vesa): detect through a BIOS trampoline or adopt Multiboot 2
     * framebuffer tags.  We intentionally do not trust the Multiboot 1 VBE
     * pointers because they point into firmware/real-mode memory that may
     * be stale by the time the kernel runs. */
    klog("vesa", "VBE mode setting deferred (protected-mode BIOS trampoline not yet implemented)");
    return TX_ERR_UNSUPPORTED;
}

bool vesa_available(void)
{
    return display.available;
}

const vesa_display_t *vesa_display(void)
{
    return &display;
}

int vesa_set_mode(uint16_t mode)
{
    TX_UNUSED_VAR(mode);
    return TX_ERR_UNSUPPORTED;
}

int vesa_get_mode_info(uint16_t mode, vbe_mode_info_t *out)
{
    TX_UNUSED_VAR(mode);
    TX_UNUSED_VAR(out);
    return TX_ERR_UNSUPPORTED;
}
