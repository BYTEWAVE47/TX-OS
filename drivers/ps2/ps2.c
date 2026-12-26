/*
 * TX/OS - drivers/ps2/ps2.c
 * PS/2 controller bring-up, scan-code set 1 decoder, and 3-byte mouse.
 *
 * Keyboard input is the important path.  Mouse support is best-effort and
 * shares the controller with the keyboard.  No keyboard LEDs are updated
 * yet; Caps/Num Lock modify only the logical driver state.
 */
#include "drivers/ps2/ps2.h"
#include "hal/input/input.h"
#include "hal/irq/irq.h"
#include "hal/cpu/cpu.h"
#include "error.h"
#include "kprintf.h"

#define PS2_DATA    0x60
#define PS2_STATUS  0x64
#define PS2_COMMAND 0x64

static bool keyboard_ok;
static bool mouse_ok;

/* Keyboard state. */
static bool shift_down;
static bool ctrl_down;
static bool alt_down;
static bool caps_lock;
static bool num_lock;
static bool extended;
static uint8_t pause_guard;

/* One decoded key per (extended, set-1 scancode) slot.  A make records what
 * was emitted so the matching break can push a release carrying the same
 * key/ch value even if modifiers changed while the key was held. */
typedef struct ps2_key_slot {
    uint16_t key;
    uint8_t  ch;
    uint8_t  valid;
} ps2_key_slot_t;

static ps2_key_slot_t key_slots[256];

/* Set by emit_character/emit_special during handle_make(). */
static uint16_t pending_key;
static uint8_t  pending_ch;
static bool     pending_valid;

/* Mouse state. */
static uint8_t mouse_packet[3];
static uint8_t mouse_packet_count;
static uint8_t mouse_buttons;

static uint8_t modifier_bits(void)
{
    uint8_t m = 0;
    if (shift_down) m |= HAL_MOD_SHIFT;
    if (ctrl_down) m |= HAL_MOD_CTRL;
    if (alt_down) m |= HAL_MOD_ALT;
    if (caps_lock) m |= HAL_MOD_CAPS;
    if (extended) m |= HAL_MOD_EXT;
    return m;
}

static bool wait_input_clear(void)
{
    uint32_t i;
    for (i = 0; i < 200000u; ++i) {
        if ((hal_io_inb(PS2_STATUS) & 0x02u) == 0)
            return true;
        hal_io_wait();
    }
    return false;
}

static bool wait_output_full(void)
{
    uint32_t i;
    for (i = 0; i < 200000u; ++i) {
        if (hal_io_inb(PS2_STATUS) & 0x01u)
            return true;
        hal_io_wait();
    }
    return false;
}

static void flush_output(void)
{
    uint32_t i;
    for (i = 0; i < 64u; ++i) {
        if ((hal_io_inb(PS2_STATUS) & 0x01u) == 0)
            break;
        (void)hal_io_inb(PS2_DATA);
    }
}

static bool controller_command(uint8_t command)
{
    if (!wait_input_clear())
        return false;
    hal_io_outb(PS2_COMMAND, command);
    return true;
}

static bool controller_write_data(uint8_t data)
{
    if (!wait_input_clear())
        return false;
    hal_io_outb(PS2_DATA, data);
    return true;
}

static bool controller_read_data(uint8_t *data)
{
    if (!data || !wait_output_full())
        return false;
    *data = hal_io_inb(PS2_DATA);
    return true;
}

static bool keyboard_command(uint8_t command)
{
    uint8_t ack;
    if (!controller_write_data(command))
        return false;
    if (!controller_read_data(&ack))
        return false;
    return ack == 0xFA;
}

static bool mouse_command_byte(uint8_t command);

static bool mouse_write_byte(uint8_t data)
{
    if (!controller_command(0xD4))
        return false;
    return controller_write_data(data);
}

static bool mouse_command_byte(uint8_t command)
{
    uint8_t ack;
    if (!mouse_write_byte(command))
        return false;
    if (!controller_read_data(&ack))
        return false;
    return ack == 0xFA;
}

static void emit_character(uint8_t ch)
{
    pending_key = HAL_KEY_NONE;
    pending_ch = ch;
    pending_valid = true;
}

static void emit_special(uint16_t key)
{
    pending_key = key;
    pending_ch = 0;
    pending_valid = true;
}

static char scancode_char(uint8_t code)
{
    static const char normal[128] = {
        [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
        [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8',
        [0x0A] = '9', [0x0B] = '0', [0x0C] = '-', [0x0D] = '=',
        [0x0E] = '\b', [0x0F] = '\t',
        [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r',
        [0x14] = 't', [0x15] = 'y', [0x16] = 'u', [0x17] = 'i',
        [0x18] = 'o', [0x19] = 'p', [0x1A] = '[', [0x1B] = ']',
        [0x1C] = '\r',
        [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f',
        [0x22] = 'g', [0x23] = 'h', [0x24] = 'j', [0x25] = 'k',
        [0x26] = 'l', [0x27] = ';', [0x28] = '\'', [0x29] = '`',
        [0x2B] = '\\',
        [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v',
        [0x30] = 'b', [0x31] = 'n', [0x32] = 'm', [0x33] = ',',
        [0x34] = '.', [0x35] = '/', [0x39] = ' '
    };
    static const char shifted[128] = {
        [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$',
        [0x06] = '%', [0x07] = '^', [0x08] = '&', [0x09] = '*',
        [0x0A] = '(', [0x0B] = ')', [0x0C] = '_', [0x0D] = '+',
        [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R',
        [0x14] = 'T', [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I',
        [0x18] = 'O', [0x19] = 'P', [0x1A] = '{', [0x1B] = '}',
        [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F',
        [0x22] = 'G', [0x23] = 'H', [0x24] = 'J', [0x25] = 'K',
        [0x26] = 'L', [0x27] = ':', [0x28] = '"', [0x29] = '~',
        [0x2B] = '|',
        [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V',
        [0x30] = 'B', [0x31] = 'N', [0x32] = 'M', [0x33] = '<',
        [0x34] = '>', [0x35] = '?', [0x39] = ' '
    };
    if (code >= 128)
        return 0;
    return shift_down ? shifted[code] : normal[code];
}

static void emit_printable(uint8_t code)
{
    char ch = scancode_char(code);
    uint8_t uch;
    if (ch == 0)
        return;
    uch = (uint8_t)ch;

    if (shift_down && uch >= 'a' && uch <= 'z')
        uch = (uint8_t)(uch - 'a' + 'A');
    if (caps_lock && !shift_down && uch >= 'a' && uch <= 'z')
        uch = (uint8_t)(uch - 'a' + 'A');

    if (ctrl_down) {
        if (uch >= 'a' && uch <= 'z')
            uch = (uint8_t)(uch - 'a' + 1);
        else if (uch >= 'A' && uch <= 'Z')
            uch = (uint8_t)(uch - 'A' + 1);
    }

    emit_character(uch);
}

static void decode_extended(uint8_t code)
{
    switch (code) {
    case 0x1C: emit_character('\r'); break;      /* keypad Enter */
    case 0x1D: break;                            /* right Ctrl handled */
    case 0x35: emit_character('/'); break;       /* keypad slash */
    case 0x38: break;                            /* right Alt handled */
    case 0x47: emit_special(HAL_KEY_HOME); break;
    case 0x48: emit_special(HAL_KEY_UP); break;
    case 0x49: emit_special(HAL_KEY_PAGEUP); break;
    case 0x4B: emit_special(HAL_KEY_LEFT); break;
    case 0x4D: emit_special(HAL_KEY_RIGHT); break;
    case 0x4F: emit_special(HAL_KEY_END); break;
    case 0x50: emit_special(HAL_KEY_DOWN); break;
    case 0x51: emit_special(HAL_KEY_PAGEDOWN); break;
    case 0x52: emit_special(HAL_KEY_INSERT); break;
    case 0x53: emit_special(HAL_KEY_DELETE); break;
    case 0x57: emit_special(HAL_KEY_F11); break;
    case 0x58: emit_special(HAL_KEY_F12); break;
    default: break;
    }
}

static void decode_keypad(uint8_t code)
{
    bool numbers = num_lock && !shift_down;

    if (numbers) {
        switch (code) {
        case 0x47: emit_character('7'); return;
        case 0x48: emit_character('8'); return;
        case 0x49: emit_character('9'); return;
        case 0x4A: emit_character('-'); return;
        case 0x4B: emit_character('4'); return;
        case 0x4C: emit_character('5'); return;
        case 0x4D: emit_character('6'); return;
        case 0x4E: emit_character('+'); return;
        case 0x4F: emit_character('1'); return;
        case 0x50: emit_character('2'); return;
        case 0x51: emit_character('3'); return;
        case 0x52: emit_character('0'); return;
        case 0x53: emit_character('.'); return;
        default: return;
        }
    }

    switch (code) {
    case 0x47: emit_special(HAL_KEY_HOME); break;
    case 0x48: emit_special(HAL_KEY_UP); break;
    case 0x49: emit_special(HAL_KEY_PAGEUP); break;
    case 0x4A: emit_character('-'); break;
    case 0x4B: emit_special(HAL_KEY_LEFT); break;
    case 0x4C: emit_character('5'); break;
    case 0x4D: emit_special(HAL_KEY_RIGHT); break;
    case 0x4E: emit_character('+'); break;
    case 0x4F: emit_special(HAL_KEY_END); break;
    case 0x50: emit_special(HAL_KEY_DOWN); break;
    case 0x51: emit_special(HAL_KEY_PAGEDOWN); break;
    case 0x52: emit_special(HAL_KEY_INSERT); break;
    case 0x53: emit_special(HAL_KEY_DELETE); break;
    default: break;
    }
}

static void decode_function(uint8_t code)
{
    if (code >= 0x3B && code <= 0x44)
        emit_special((uint16_t)(HAL_KEY_F1 + (code - 0x3B)));
}

static void handle_make(uint8_t code)
{
    if (code == 0x01) {
        emit_special(HAL_KEY_ESCAPE);
        return;
    }
    if (code == 0x2A || code == 0x36) {
        if (!extended)
            shift_down = true;
        return;
    }
    if (code == 0x1D) {
        ctrl_down = true;
        return;
    }
    if (code == 0x38) {
        alt_down = true;
        return;
    }
    if (code == 0x3A) {
        caps_lock = !caps_lock;
        return;
    }
    if (code == 0x45) {
        num_lock = !num_lock;
        return;
    }

    if (code >= 0x3B && code <= 0x44) {
        decode_function(code);
        return;
    }
    if (code == 0x57 || code == 0x58) {
        emit_special(code == 0x57 ? HAL_KEY_F11 : HAL_KEY_F12);
        return;
    }

    if (extended) {
        decode_extended(code);
        return;
    }

    if (code >= 0x47 && code <= 0x53) {
        decode_keypad(code);
        return;
    }

    emit_printable(code);
}

static void handle_break(uint8_t code)
{
    if (code == 0x2A || code == 0x36)
        shift_down = false;
    else if (code == 0x1D)
        ctrl_down = false;
    else if (code == 0x38)
        alt_down = false;
}

static void keyboard_scancode(uint8_t scancode)
{
    uint8_t code;
    bool release;

    if (pause_guard) {
        --pause_guard;
        return;
    }
    if (scancode == 0xE1) {
        /* Pause/Break sends a multi-byte sequence; ignore it wholesale. */
        pause_guard = 5;
        extended = false;
        return;
    }
    if (scancode == 0xE0) {
        extended = true;
        return;
    }

    release = (scancode & 0x80u) != 0;
    code = (uint8_t)(scancode & 0x7Fu);

    if (release) {
        uint8_t slot = (uint8_t)(code | (extended ? 0x80u : 0u));
        handle_break(code);
        if (key_slots[slot].valid) {
            hal_input_push_key_ex(key_slots[slot].key, key_slots[slot].ch,
                                  modifier_bits(), false);
            key_slots[slot].valid = 0;
        }
    } else {
        uint8_t slot = (uint8_t)(code | (extended ? 0x80u : 0u));
        pending_valid = false;
        pending_key = HAL_KEY_NONE;
        pending_ch = 0;
        handle_make(code);
        if (pending_valid) {
            key_slots[slot].key = pending_key;
            key_slots[slot].ch = pending_ch;
            key_slots[slot].valid = 1;
            hal_input_push_key_ex(pending_key, pending_ch, modifier_bits(),
                                  true);
        }
    }

    extended = false;
}

static void mouse_byte(uint8_t byte)
{
    int16_t dx, dy;

    if (mouse_packet_count == 0 && (byte & 0x08u) == 0)
        return;
    mouse_packet[mouse_packet_count++] = byte;
    if (mouse_packet_count < 3)
        return;

    mouse_packet_count = 0;
    if (mouse_packet[0] & 0xC0u)        /* overflow bits */
        return;

    dx = (int16_t)(int8_t)mouse_packet[1];
    dy = (int16_t)(int8_t)mouse_packet[2];
    dx |= (int16_t)((mouse_packet[0] & 0x10u) ? 0xFF00 : 0);
    dy |= (int16_t)((mouse_packet[0] & 0x20u) ? 0xFF00 : 0);
    mouse_buttons = (uint8_t)(mouse_packet[0] & 0x07u);

    /* PS/2 Y grows upward; the input HAL uses screen-style positive-down. */
    hal_input_push_pointer(dx, (int16_t)-dy, mouse_buttons);
}

static void ps2_irq_common(void)
{
    uint8_t status;
    uint8_t data;

    status = hal_io_inb(PS2_STATUS);
    if ((status & 0x01u) == 0)
        return;
    data = hal_io_inb(PS2_DATA);

    if (status & 0x20u) {
        if (mouse_ok)
            mouse_byte(data);
    } else {
        if (keyboard_ok)
            keyboard_scancode(data);
    }
}

static void ps2_keyboard_irq(irq_regs_t *regs)
{
    TX_UNUSED_VAR(regs);
    ps2_irq_common();
}

static void ps2_mouse_irq(irq_regs_t *regs)
{
    TX_UNUSED_VAR(regs);
    ps2_irq_common();
}

static bool mouse_setup(void)
{
    uint8_t response;

    if (!controller_command(0xA8))
        return false;
    if (!controller_command(0xD4) ||
        !controller_write_data(0xFF))
        return false;
    if (!controller_read_data(&response) || response != 0xFA)
        return false;
    if (!controller_read_data(&response) || response != 0xAA)
        return false;
    if (!controller_read_data(&response) || response != 0x00)
        return false;

    if (!mouse_command_byte(0xF3) || !mouse_write_byte(0x64))
        return false;                         /* 100 samples/sec */
    if (!controller_read_data(&response) || response != 0xFA)
        return false;
    if (!mouse_command_byte(0xE8) || !mouse_write_byte(0x03))
        return false;                         /* 8 counts/mm */
    if (!controller_read_data(&response) || response != 0xFA)
        return false;
    if (!mouse_command_byte(0xF4))
        return false;                         /* data reporting on */
    return true;
}

int ps2_init(void)
{
    uint8_t config;
    uint8_t fake;
    int keyboard_irq;
    int mouse_irq = TX_ERR_NODEV;

    keyboard_ok = false;
    mouse_ok = false;
    shift_down = ctrl_down = alt_down = false;
    caps_lock = num_lock = false;
    extended = false;
    pause_guard = 0;
    pending_valid = false;
    pending_key = HAL_KEY_NONE;
    pending_ch = 0;
    {
        uint32_t i;
        for (i = 0; i < 256u; ++i)
            key_slots[i].valid = 0;
    }
    mouse_packet_count = 0;

    if (hal_io_inb(PS2_STATUS) == 0xFFu)
        return TX_ERR_NODEV;

    flush_output();
    if (!controller_command(0xAD))             /* disable keyboard */
        return TX_ERR_NODEV;
    if (!controller_command(0xA7))             /* disable mouse */
        return TX_ERR_NODEV;

    if (!controller_command(0x20) || !controller_read_data(&config))
        return TX_ERR_NODEV;
    config |= 0x01u;                           /* keyboard IRQ */
    config |= 0x02u;                           /* mouse IRQ */
    config |= 0x40u;                           /* translate to set 1 */
    config &= (uint8_t)~0x10u;                 /* keyboard clock on */
    config &= (uint8_t)~0x20u;                 /* mouse clock on */
    if (!controller_command(0x60) || !controller_write_data(config))
        return TX_ERR_NODEV;

    if (!controller_command(0xAE))
        return TX_ERR_NODEV;

    /* The BIOS normally leaves the keyboard in enabled mode.  A defaults
     * command is attempted, but failure is non-fatal because some emulated
     * controllers do not acknowledge it before IRQs are enabled. */
    (void)keyboard_command(0xF6);

    keyboard_irq = hal_irq_register(1, ps2_keyboard_irq);
    if (keyboard_irq != TX_OK)
        return keyboard_irq;
    keyboard_ok = true;

    if (mouse_setup()) {
        mouse_irq = hal_irq_register(12, ps2_mouse_irq);
        if (mouse_irq == TX_OK)
            mouse_ok = true;
    }
    if (!mouse_ok) {
        (void)controller_command(0xA7);        /* disable aux clock */
        (void)controller_command(0x20);
        if (controller_read_data(&fake)) {
            fake &= (uint8_t)~0x02u;
            (void)controller_command(0x60);
            (void)controller_write_data(fake);
        }
    }

    klog("ps2", "Keyboard %s, mouse %s",
         keyboard_ok ? "ready" : "failed",
         mouse_ok ? "ready" : "not available");
    return TX_OK;
}

bool ps2_keyboard_ok(void) { return keyboard_ok; }
bool ps2_mouse_ok(void) { return mouse_ok; }
