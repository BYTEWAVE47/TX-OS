/*
 * TX/OS - cp437.h
 * IBM Code Page 437 console characters and UI glyph constants.
 *
 * The console stores raw CP437 bytes.  VGA text mode uses the adapter's
 * hardware CP437 font, so no software font is needed on the baseline path.
 * For the future VESA software-text path the HAL console accepts a compact
 * 8x16 glyph table (see cp437_font_t); the planned loader copies the VGA
 * BIOS 8x16 font via a real-mode trampoline.  A small built-in fallback
 * font can be supplied later without changing the console API.
 *
 * This module provides the CP437-to-Unicode mapping table (useful for
 * development tools and for future Unicode support), printability tests,
 * ASCII transliteration for serial terminals, and named box-drawing bytes.
 */
#ifndef TXOS_CP437_H
#define TXOS_CP437_H

#include "types.h"

/* Single-line box drawing. */
#define CP437_SINGLE_TL  0xDA
#define CP437_SINGLE_TR  0xBF
#define CP437_SINGLE_BL  0xC0
#define CP437_SINGLE_BR  0xD9
#define CP437_SINGLE_H   0xC4
#define CP437_SINGLE_V   0xB3
#define CP437_SINGLE_LT  0xC3
#define CP437_SINGLE_RT  0xB4
#define CP437_SINGLE_TT  0xC2
#define CP437_SINGLE_BT  0xC1
#define CP437_SINGLE_X   0xC5

/* Double-line box drawing. */
#define CP437_DOUBLE_TL  0xC9
#define CP437_DOUBLE_TR  0xBB
#define CP437_DOUBLE_BL  0xC8
#define CP437_DOUBLE_BR  0xBC
#define CP437_DOUBLE_H   0xCD
#define CP437_DOUBLE_V   0xBA
#define CP437_DOUBLE_LT  0xCC
#define CP437_DOUBLE_RT  0xB9
#define CP437_DOUBLE_TT  0xCB
#define CP437_DOUBLE_BT  0xCA
#define CP437_DOUBLE_X   0xCE

/* Blocks and shading. */
#define CP437_SHADE_LIGHT 0xB0
#define CP437_SHADE_MED   0xB1
#define CP437_SHADE_DARK  0xB2
#define CP437_BLOCK_FULL  0xDB
#define CP437_BLOCK_LOWER 0xDC
#define CP437_BLOCK_LEFT  0xDD
#define CP437_BLOCK_RIGHT 0xDE
#define CP437_BLOCK_UPPER 0xDF

/* Miscellaneous useful glyphs. */
#define CP437_ARROW_UP     0x18
#define CP437_ARROW_DOWN   0x19
#define CP437_ARROW_RIGHT  0x1A
#define CP437_ARROW_LEFT   0x1B
#define CP437_CHECK        0xFB
#define CP437_CENT         0x9B
#define CP437_POUND        0x9C
#define CP437_YEN          0x9D
#define CP437_PESETA       0x9E
#define CP437_FLORIN       0x9F
#define CP437_HOUSE        0x7F
#define CP437_PLUS_MINUS   0xF1
#define CP437_DIVIDE       0xF6
#define CP437_DEGREE       0xF8
#define CP437_BULLET       0xFA
#define CP437_NBSP         0xFF

typedef struct cp437_font {
    uint8_t width;
    uint8_t height;
    const uint8_t *glyphs;  /* 256 glyphs, row-major, each row is one byte
                             * for an 8-pixel-wide font (MSB = left pixel). */
} cp437_font_t;

/* Unicode scalar values for each CP437 byte.  Bytes 0x00..0x1F map to their
 * control values, 0x7F maps to U+2302 (house), and 0x80..0xFF follow the
 * canonical IBM CP437 mapping. */
extern const uint16_t cp437_unicode[256];

uint16_t cp437_to_unicode(uint8_t ch);
bool     cp437_is_printable(uint8_t ch);

/* Lossy conversion for dumb terminals and log files.  Returns a printable
 * ASCII approximation, or '.' for non-printable bytes. */
char     cp437_to_ascii(uint8_t ch);

/* Number of console columns a tab should advance to, given a zero-based
 * column.  DOS text files traditionally use 8-column stops; the editor
 * makes these configurable. */
uint32_t cp437_tab_advance(uint32_t column, uint32_t tab_width);

#endif /* TXOS_CP437_H */
