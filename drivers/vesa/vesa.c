/*
 * TX/OS - drivers/vesa/vesa.c
 * VESA BIOS Extensions discovery and mode switching.
 *
 * Firmware VBE calls run through the low-memory real-mode trampoline in
 * vesa_bios.S.  At init we request the VBE2 controller information, walk
 * the BIOS mode list, and cache the modes that provide a linear
 * framebuffer with 8/16/24/32 bits per pixel and packed or direct colour.
 * Switching modes only uses that validated cache.  VGA text mode remains
 * the kernel console; vesa_restore_text() hands the adapter back to the
 * text mode recorded by the BIOS at boot.
 */
#include "drivers/vesa/vesa.h"
#include "hal/cpu/cpu.h"
#include "kstring.h"
#include "error.h"
#include "kprintf.h"

#define VESA_MAX_MODES        64u
#define VESA_MODE_SCAN_LIMIT  1024u

/* Low-memory buffers defined in vesa_bios.S. */
#define VESA_LOW_MODEINFO     0x9800u
#define VESA_LOW_VBEINFO      0x9900u
#define VESA_LOW_PARAMS       0x9B00u

#define VESA_CMD_INFO         1u
#define VESA_CMD_MODE_INFO    2u
#define VESA_CMD_SET_MODE     3u
#define VESA_CMD_GET_MODE     4u
#define VESA_CMD_TEXT_MODE    5u

#define VBE_CALL_OK           0x004Fu

/* Must match the parameter block offsets documented in vesa_bios.S. */
typedef struct vesa_bios_params {
    uint32_t cmd;          /* 0x00 */
    uint32_t eax_in;       /* 0x04 */
    uint32_t ebx_in;       /* 0x08 */
    uint32_t ecx_in;       /* 0x0C */
    uint32_t edx_in;       /* 0x10 */
    uint32_t es_in;        /* 0x14 */
    uint32_t edi_in;       /* 0x18 */
    uint32_t eax_out;      /* 0x1C */
    uint32_t ebx_out;      /* 0x20 */
    uint32_t ecx_out;      /* 0x24 */
    uint32_t edx_out;      /* 0x28 */
    uint32_t saved_esp;    /* 0x2C */
    uint32_t saved_flags;  /* 0x30 */
    uint8_t  saved_gdtr[6];/* 0x34 */
    uint8_t  saved_idtr[6];/* 0x3A */
    uint8_t  saved_pic1;   /* 0x40 */
    uint8_t  saved_pic2;   /* 0x41 */
} vesa_bios_params_t;

extern void vesa_bios_entry(void);

/* The packed VBE structures must exactly match the BIOS buffer sizes. */
typedef char vesa_info_size_check[
    (sizeof(vbe_info_block_t) == 512u && sizeof(vbe_mode_info_t) == 256u)
        ? 1 : -1];

static vesa_display_t display;
static vesa_mode_entry_t modes[VESA_MAX_MODES];
static uint32_t mode_count;
static uint16_t vbe_version;
static uint8_t saved_text_mode;
static bool vbe_ready;
static bool graphics_active;

static bool vesa_bios_run(uint32_t cmd, uint16_t ebx, uint16_t ecx,
                          uint16_t edx, uint16_t edi)
{
    volatile vesa_bios_params_t *p =
        (volatile vesa_bios_params_t *)(uintptr_t)VESA_LOW_PARAMS;
    volatile uint8_t *raw = (volatile uint8_t *)p;
    uint32_t i;

    for (i = 0; i < sizeof(*p); ++i)
        raw[i] = 0;
    p->cmd = cmd;
    p->ebx_in = ebx;
    p->ecx_in = ecx;
    p->edx_in = edx;
    p->edi_in = edi;
    __asm__ __volatile__("" ::: "memory");
    vesa_bios_entry();
    __asm__ __volatile__("" ::: "memory");
    return (p->eax_out & 0xFFFFu) == VBE_CALL_OK;
}

static bool vesa_bios_mode_info(uint16_t mode, vbe_mode_info_t *out)
{
    vbe_mode_info_t tmp;

    if (!vesa_bios_run(VESA_CMD_MODE_INFO, 0, mode, 0,
                       (uint16_t)VESA_LOW_MODEINFO))
        return false;
    kmemcpy(&tmp, (const void *)(uintptr_t)VESA_LOW_MODEINFO, sizeof(tmp));
    *out = tmp;
    return true;
}

static bool mode_is_usable(vbe_mode_info_t *mi)
{
    uint32_t stride;

    if ((mi->attributes & (VBE_MODE_ATTR_SUPPORTED |
                           VBE_MODE_ATTR_GRAPHICS |
                           VBE_MODE_ATTR_LINEAR)) !=
        (VBE_MODE_ATTR_SUPPORTED | VBE_MODE_ATTR_GRAPHICS |
         VBE_MODE_ATTR_LINEAR))
        return false;
    if (mi->framebuffer == 0 || mi->width == 0 || mi->height == 0)
        return false;
    if (mi->bpp != 8 && mi->bpp != 16 && mi->bpp != 24 && mi->bpp != 32)
        return false;
    if (mi->memory_model != 4 && mi->memory_model != 6)
        return false;

    stride = mi->bytes_per_scanline;
    if (stride == 0)
        stride = (uint32_t)mi->width * ((uint32_t)mi->bpp / 8u);
    if (stride == 0 || stride > 0xFFFFu)
        return false;
    mi->bytes_per_scanline = (uint16_t)stride;
    return true;
}

static const vesa_mode_entry_t *find_mode(uint16_t mode)
{
    uint32_t i;
    for (i = 0; i < mode_count; ++i) {
        if (modes[i].mode == mode)
            return &modes[i];
    }
    return NULL;
}

static void reset_display(void)
{
    kmemset(&display, 0, sizeof(display));
    display.mode = 0xFFFFu;
    display.available = vbe_ready;
    graphics_active = false;
}

int vesa_init(void)
{
    vbe_info_block_t info;
    volatile uint8_t *low_info = (volatile uint8_t *)(uintptr_t)VESA_LOW_VBEINFO;
    uint32_t list_phys;
    const volatile uint16_t *list;
    uint32_t i;

    vbe_ready = false;
    vbe_version = 0;
    mode_count = 0;
    kmemset(modes, 0, sizeof(modes));
    reset_display();

    /* The kernel console is text mode; remember which firmware text mode
     * the BIOS selected so a later graphics session can restore it. */
    saved_text_mode = *(volatile uint8_t *)(uintptr_t)0x449u;
    if (saved_text_mode > 3u && saved_text_mode != 7u)
        saved_text_mode = 3u;

    /* Request VBE 2.0+ information by pre-filling the signature. */
    kmemset((void *)(uintptr_t)VESA_LOW_VBEINFO, 0, sizeof(info));
    low_info[0] = 'V';
    low_info[1] = 'B';
    low_info[2] = 'E';
    low_info[3] = '2';

    if (!vesa_bios_run(VESA_CMD_INFO, 0, 0, 0, (uint16_t)VESA_LOW_VBEINFO)) {
        klog("vesa", "VBE BIOS call failed");
        return TX_ERR_UNSUPPORTED;
    }
    kmemcpy(&info, (const void *)(uintptr_t)VESA_LOW_VBEINFO, sizeof(info));
    if (kmemcmp(info.signature, "VESA", 4) != 0) {
        klog("vesa", "Adapter did not return a VESA signature");
        return TX_ERR_UNSUPPORTED;
    }

    vbe_version = info.version;
    vbe_ready = true;
    display.available = true;

    /* Walk the real-mode mode list.  Its far pointer packs segment:offset. */
    list_phys = (((info.video_modes >> 16) & 0xFFFFu) << 4) +
                (info.video_modes & 0xFFFFu);
    list = (const volatile uint16_t *)(uintptr_t)list_phys;
    if (list_phys != 0) {
        for (i = 0; i < VESA_MODE_SCAN_LIMIT && mode_count < VESA_MAX_MODES; ++i) {
            uint16_t raw_mode = list[i];
            uint16_t mode;
            vbe_mode_info_t mi;

            if (raw_mode == 0xFFFFu)
                break;
            mode = (uint16_t)(raw_mode & VBE_MODE_NUMBER_MASK);
            if (mode == 0)
                continue;
            if (!vesa_bios_mode_info(mode, &mi))
                continue;
            if (!mode_is_usable(&mi))
                continue;
            modes[mode_count].mode = mode;
            modes[mode_count].info = mi;
            ++mode_count;
        }
    }

    klog("vesa", "VBE %X.%02X, %u linear graphics mode%s",
         (unsigned)(vbe_version >> 8), (unsigned)(vbe_version & 0xFFu),
         mode_count, mode_count == 1u ? "" : "s");
    reset_display();
    return TX_OK;
}

bool vesa_available(void)
{
    return vbe_ready;
}

const vesa_display_t *vesa_display(void)
{
    return &display;
}

uint16_t vesa_version(void)
{
    return vbe_version;
}

uint32_t vesa_mode_count(void)
{
    return mode_count;
}

const vesa_mode_entry_t *vesa_mode_entry(uint32_t index)
{
    return index < mode_count ? &modes[index] : NULL;
}

const vesa_mode_entry_t *vesa_find_mode(uint16_t mode)
{
    return find_mode((uint16_t)(mode & VBE_MODE_NUMBER_MASK));
}

int vesa_get_mode_info(uint16_t mode, vbe_mode_info_t *out)
{
    const vesa_mode_entry_t *entry;

    if (!out)
        return TX_ERR_INVAL;
    entry = find_mode((uint16_t)(mode & VBE_MODE_NUMBER_MASK));
    if (!entry)
        return TX_ERR_UNSUPPORTED;
    *out = entry->info;
    return TX_OK;
}

int vesa_set_mode(uint16_t mode)
{
    const vesa_mode_entry_t *entry;
    uint16_t number = (uint16_t)(mode & VBE_MODE_NUMBER_MASK);
    volatile vesa_bios_params_t *p =
        (volatile vesa_bios_params_t *)(uintptr_t)VESA_LOW_PARAMS;
    uint16_t current;

    if (!vbe_ready)
        return TX_ERR_UNSUPPORTED;
    entry = find_mode(number);
    if (!entry)
        return TX_ERR_UNSUPPORTED;

    if (!vesa_bios_run(VESA_CMD_SET_MODE,
                       (uint16_t)(number | VBE_MODE_LINEAR_FLAG), 0, 0, 0))
        return TX_ERR_UNSUPPORTED;

    /* Confirm the adapter accepted the requested mode. */
    if (vesa_bios_run(VESA_CMD_GET_MODE, 0, 0, 0, 0)) {
        current = (uint16_t)(p->ebx_out & 0xFFFFu);
        if ((current & VBE_MODE_NUMBER_MASK) != number)
            return TX_ERR_IO;
    }

    display.available = true;
    display.mode = number;
    display.width = entry->info.width;
    display.height = entry->info.height;
    display.bpp = entry->info.bpp;
    display.pitch = entry->info.bytes_per_scanline;
    display.framebuffer = entry->info.framebuffer;
    display.linear = true;
    graphics_active = true;
    return TX_OK;
}

int vesa_restore_text(void)
{
    if (!vbe_ready)
        return TX_ERR_UNSUPPORTED;
    if (!graphics_active)
        return TX_OK;
    (void)vesa_bios_run(VESA_CMD_TEXT_MODE, (uint16_t)saved_text_mode, 0, 0, 0);
    reset_display();
    return TX_OK;
}

bool vesa_graphics_active(void)
{
    return graphics_active;
}
