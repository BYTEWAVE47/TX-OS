/*
 * TX/OS - hal/input/input.c
 * Interrupt-safe single-producer/multi-consumer ring queue.
 */
#include "hal/input/input.h"
#include "hal/irq/irq.h"
#include "hal/timer/timer.h"
#include "kstring.h"

static hal_input_event_t queue[HAL_INPUT_QUEUE_SIZE];
static volatile uint32_t head;
static volatile uint32_t tail;
static bool input_ready;

int hal_input_init(void)
{
    hal_input_reset();
    input_ready = true;
    return TX_OK;
}

void hal_input_reset(void)
{
    uint32_t flags = hal_irq_save();
    head = 0;
    tail = 0;
    kmemset(queue, 0, sizeof(queue));
    hal_irq_restore(flags);
}

bool hal_input_available(void)
{
    return head != tail;
}

static bool queue_pop(hal_input_event_t *event)
{
    uint32_t flags = hal_irq_save();
    if (head == tail) {
        hal_irq_restore(flags);
        return false;
    }
    if (event)
        *event = queue[tail % HAL_INPUT_QUEUE_SIZE];
    tail = (tail + 1u) % HAL_INPUT_QUEUE_SIZE;
    hal_irq_restore(flags);
    return true;
}

bool hal_input_poll(hal_input_event_t *event)
{
    if (!input_ready)
        return false;
    return queue_pop(event);
}

void hal_input_flush(void)
{
    uint32_t flags = hal_irq_save();
    tail = head;
    hal_irq_restore(flags);
}

void hal_input_push_key_ex(uint16_t key, uint8_t ch, uint8_t modifiers,
                           bool pressed)
{
    uint32_t flags;
    uint32_t next;
    hal_input_event_t ev;

    if (!input_ready)
        return;
    flags = hal_irq_save();
    next = (head + 1u) % HAL_INPUT_QUEUE_SIZE;
    if (next == tail) {
        /* Full queue: drop the newest key rather than corrupt state. */
        hal_irq_restore(flags);
        return;
    }
    kmemset(&ev, 0, sizeof(ev));
    ev.type = HAL_INPUT_KEY;
    ev.modifiers = modifiers;
    ev.key = key;
    ev.ch = ch;
    ev.pressed = pressed ? 1u : 0u;
    queue[head] = ev;
    head = next;
    hal_irq_restore(flags);
}

void hal_input_push_key(uint16_t key, uint8_t ch, uint8_t modifiers)
{
    hal_input_push_key_ex(key, ch, modifiers, true);
}

void hal_input_push_pointer(int16_t dx, int16_t dy, uint8_t buttons)
{
    uint32_t flags;
    uint32_t next;
    hal_input_event_t ev;

    if (!input_ready)
        return;
    flags = hal_irq_save();
    next = (head + 1u) % HAL_INPUT_QUEUE_SIZE;
    if (next == tail) {
        hal_irq_restore(flags);
        return;
    }
    kmemset(&ev, 0, sizeof(ev));
    ev.type = HAL_INPUT_POINTER;
    ev.pointer_x = dx;
    ev.pointer_y = dy;
    ev.buttons = buttons;
    queue[head] = ev;
    head = next;
    hal_irq_restore(flags);
}

bool hal_input_wait(hal_input_event_t *event, uint32_t timeout_ms)
{
    uint32_t start;

    if (!input_ready || !event)
        return false;
    if (queue_pop(event))
        return true;
    if (timeout_ms == 0)
        return false;

    start = hal_timer_ms();
    for (;;) {
        uint32_t flags;
        int32_t elapsed;

        if (queue_pop(event))
            return true;

        elapsed = (int32_t)(hal_timer_ms() - start);
        if (timeout_ms != HAL_INPUT_WAIT_FOREVER &&
            elapsed >= (int32_t)timeout_ms)
            return false;

        flags = hal_irq_save();
        if (!(flags & 0x00000200u)) {
            /* Caller disabled interrupts: cannot use HLT safely.  Poll a
             * short while without sleeping, then give up. */
            hal_irq_restore(flags);
            return false;
        }
        __asm__ __volatile__("sti; hlt; cli" ::: "memory");
        hal_irq_restore(flags);
    }
}
