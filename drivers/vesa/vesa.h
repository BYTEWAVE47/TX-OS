/*
 * TX/OS - drivers/vesa/vesa.h
 * VESA BIOS Extensions / VBE driver interface.
 *
 * v1 includes the interfaces and a protected-mode-safe stub.  Actually
 * selecting a VBE mode from GRUB's protected-mode hand-off requires a
 * real-mode trampoline (or V86 monitor); that is deliberately a later
 * step.  The console can already render to a character buffer, so when the
 * trampoline lands it only needs to register a cell backend that blits an
 * 8x16 CP437 font.
 */
#ifndef TXOS_DRIVERS_VESA_H
#define TXOS_DRIVERS_VESA_H

#include "types.h"

#define VBE_MODE_ATTR_SUPPORTED      0x0001u
#define VBE_MODE_ATTR_GRAPHICS       0x0010u
#define VBE_MODE_ATTR_LINEAR         0x0080u
#define VBE_MODE_ATTR_LINEAR_PHYS    0x8000u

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
    bool     available;
    uint16_t mode;
    uint16_t width;
    uint16_t height;
    uint16_t bpp;
    uint16_t pitch;
    uint32_t framebuffer;
    bool     linear;
} vesa_display_t;

int  vesa_init(void);
bool vesa_available(void);
const vesa_display_t *vesa_display(void);

/* TODO(vesa): real-mode trampoline implementation.
 *
 * vesa_set_mode() validates the request and currently returns
 * TX_ERR_UNSUPPORTED.  When the trampoline is added it must:
 *   1. save the protected-mode GDT/IDT state and stack,
 *   2. load a 16-bit GDT, disable protected mode, far-jump to a low-memory
 *      real-mode stub, set DS/ES/FS/GS,
 *   3. invoke INT 10h AX=4F02h (set super VGA mode) and AX=4F01h (mode
 *      info),
 *   4. return to protected mode and restore all descriptors.
 * The low-memory stub must not overlap TXE_LOAD_BASE or Multiboot data. */
int  vesa_set_mode(uint16_t mode);
int  vesa_get_mode_info(uint16_t mode, vbe_mode_info_t *out);

#endif /* TXOS_DRIVERS_VESA_H */
