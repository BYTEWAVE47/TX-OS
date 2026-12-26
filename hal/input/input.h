/*
 * TX/OS - hal/input/input.h
 * Unified keyboard/pointer event queue.  PS/2 and (later) USB HID drivers
 * push events here; the shell and applications are source-independent.
 */
#ifndef TXOS_HAL_INPUT_H
#define TXOS_HAL_INPUT_H

#include "types.h"
#include "error.h"

#define HAL_INPUT_QUEUE_SIZE 64u
#define HAL_INPUT_WAIT_FOREVER 0xFFFFFFFFu

#define HAL_MOD_SHIFT 0x01u
#define HAL_MOD_CTRL  0x02u
#define HAL_MOD_ALT   0x04u
#define HAL_MOD_CAPS  0x08u
#define HAL_MOD_EXT   0x10u

typedef enum hal_input_type {
    HAL_INPUT_KEY = 1,
    HAL_INPUT_POINTER = 2
} hal_input_type_t;

/* Special key codes start above the CP437 byte range.  Plain characters
 * use HAL_KEY_NONE and carry the CP437 byte in ch. */
enum hal_key_code {
    HAL_KEY_NONE = 0,
    HAL_KEY_ESCAPE = 0x100,
    HAL_KEY_UP,
    HAL_KEY_DOWN,
    HAL_KEY_LEFT,
    HAL_KEY_RIGHT,
    HAL_KEY_HOME,
    HAL_KEY_END,
    HAL_KEY_PAGEUP,
    HAL_KEY_PAGEDOWN,
    HAL_KEY_INSERT,
    HAL_KEY_DELETE,
    HAL_KEY_F1,
    HAL_KEY_F2,
    HAL_KEY_F3,
    HAL_KEY_F4,
    HAL_KEY_F5,
    HAL_KEY_F6,
    HAL_KEY_F7,
    HAL_KEY_F8,
    HAL_KEY_F9,
    HAL_KEY_F10,
    HAL_KEY_F11,
    HAL_KEY_F12
};

typedef struct hal_input_event {
    uint8_t  type;        /* hal_input_type_t */
    uint8_t  modifiers;
    uint16_t key;         /* hal_key_code, or 0 for a character key */
    uint8_t  ch;          /* CP437 byte for ordinary keys, else 0 */
    uint8_t  pressed;     /* 1 for key press, 0 for key release / pointer */
    int16_t  pointer_x;   /* relative pointer motion for POINTER events */
    int16_t  pointer_y;
    uint8_t  buttons;
    uint8_t  reserved;
} hal_input_event_t;

int  hal_input_init(void);
void hal_input_reset(void);

bool hal_input_poll(hal_input_event_t *event);
bool hal_input_wait(hal_input_event_t *event, uint32_t timeout_ms);
bool hal_input_available(void);
void hal_input_flush(void);

/* Every key produces a press event followed later by a release event.
 * Character-oriented consumers must ignore events with pressed == 0;
 * games can use the release edge to track held keys.  The layout and size
 * (12 bytes) stay compatible with the TXE input event structure. */
void hal_input_push_key(uint16_t key, uint8_t ch, uint8_t modifiers);
void hal_input_push_key_ex(uint16_t key, uint8_t ch, uint8_t modifiers,
                           bool pressed);
void hal_input_push_pointer(int16_t dx, int16_t dy, uint8_t buttons);

#endif /* TXOS_HAL_INPUT_H */
