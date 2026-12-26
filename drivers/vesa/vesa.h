/*
 * TX/OS - drivers/vesa/vesa.h
 * VESA BIOS Extensions / VBE driver interface.
 *
 * VBE is queried and mode switches are performed through a real-mode BIOS
 * trampoline (vesa_bios.S) copied into low conventional memory for each
 * call.  The kernel keeps VGA text mode as its console; VESA graphics
 * modes are available to applications and games through the TXE API (and
 * to kernel code through the functions below).  No bootloader VBE setup is
 * required.
 */
#ifndef TXOS_DRIVERS_VESA_H
#define TXOS_DRIVERS_VESA_H

#include "types.h"

#define VBE_MODE_ATTR_SUPPORTED      0x0001u
#define VBE_MODE_ATTR_GRAPHICS       0x0010u
#define VBE_MODE_ATTR_LINEAR         0x0080u
#define VBE_MODE_ATTR_LINEAR_PHYS    0x8000u

#define VBE_MODE_LINEAR_FLAG         0x4000u
#define VBE_MODE_NUMBER_MASK         0x01FFu

typedef struct TX_PACKED vbe_info_block {
    char     signature[4];       /* "VESA" */
    uint16_t version;
    uint32_t oem_string;
    uint32_t capabilities;
    uint32_t video_modes;
    uint16_t total_memory_64k;
    uint16_t oem_software_rev;
    uint32_t oem_vendor_name;
    uint32_t oem_product_name;
    uint32_t oem_product_rev;
    uint8_t  reserved[222];
    uint8_t  oem_data[256];
} vbe_info_block_t;

typedef struct TX_PACKED vbe_mode_info {
    uint16_t attributes;
    uint8_t  window_a;
    uint8_t  window_b;
    uint16_t granularity;
    uint16_t window_size;
    uint16_t segment_a;
    uint16_t segment_b;
    uint32_t win_func_ptr;
    uint16_t bytes_per_scanline;
    uint16_t width;
    uint16_t height;
    uint8_t  char_width;
    uint8_t  char_height;
    uint8_t  planes;
    uint8_t  bpp;
    uint8_t  banks;
    uint8_t  memory_model;
    uint8_t  bank_size;
    uint8_t  image_pages;
    uint8_t  reserved1;
    uint8_t  red_mask;
    uint8_t  red_position;
    uint8_t  green_mask;
    uint8_t  green_position;
    uint8_t  blue_mask;
    uint8_t  blue_position;
    uint8_t  reserved_mask;
    uint8_t  reserved_position;
    uint8_t  direct_color_attributes;
    uint32_t framebuffer;
    uint32_t off_screen_mem_off;
    uint16_t off_screen_mem_size;
    uint8_t  reserved2[206];
} vbe_mode_info_t;

typedef struct vesa_display {
    bool     available;      /* VBE BIOS responded and the mode list is valid */
    uint16_t mode;           /* current VBE mode, or 0xFFFF for text mode */
    uint16_t width;
    uint16_t height;
    uint16_t bpp;
    uint16_t pitch;          /* bytes per scanline */
    uint32_t framebuffer;    /* linear framebuffer physical address */
    bool     linear;         /* current mode uses the linear framebuffer */
} vesa_display_t;

typedef struct vesa_mode_entry {
    uint16_t        mode;    /* VBE mode number for vesa_set_mode() */
    vbe_mode_info_t info;
} vesa_mode_entry_t;

int  vesa_init(void);
bool vesa_available(void);
const vesa_display_t *vesa_display(void);

/* VBE version in BCD (e.g. 0x0300), or 0 when unavailable. */
uint16_t vesa_version(void);

/* Usable linear-framebuffer graphics modes (bpp 8/16/24/32, packed or
 * direct colour), cached at init.  The list is stable until vesa_init()
 * runs again. */
uint32_t vesa_mode_count(void);
const vesa_mode_entry_t *vesa_mode_entry(uint32_t index);
const vesa_mode_entry_t *vesa_find_mode(uint16_t mode);

/* Mode info is served from the cached list; returns TX_ERR_UNSUPPORTED if
 * the mode is not a usable linear graphics mode. */
int  vesa_get_mode_info(uint16_t mode, vbe_mode_info_t *out);

/* Switch the adapter to a cached graphics mode.  Returns TX_OK and updates
 * vesa_display(), or a negative TX_ERR_* value (the adapter is unchanged on
 * failure). */
int  vesa_set_mode(uint16_t mode);

/* Hand the adapter back to the text mode that was active when vesa_init()
 * ran (saved from the BIOS data area).  Safe to call in text mode. */
int  vesa_restore_text(void);

bool vesa_graphics_active(void);

#endif /* TXOS_DRIVERS_VESA_H */
