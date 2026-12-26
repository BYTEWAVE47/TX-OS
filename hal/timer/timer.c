/*
 * TX/OS - hal/timer/timer.c
 * 8253/8254 channel-0 tick.  Works on the original PC/AT and every
 * conventional PC afterwards.
 */
#include "hal/timer/timer.h"
#include "hal/irq/irq.h"
#include "hal/cpu/cpu.h"
#include "error.h"

#define PIT_INPUT_HZ 1193182u

typedef struct timer_hook {
    hal_timer_hook_fn fn;
    void *ctx;
} timer_hook_t;

static volatile uint32_t ticks;
static volatile uint32_t milliseconds;
static uint32_t tick_hz;
static uint32_t ms_remainder;
static bool timer_ready;
static timer_hook_t hooks[HAL_TIMER_MAX_HOOKS];

static void timer_irq(irq_regs_t *regs)
{
    uint32_t i;
    TX_UNUSED_VAR(regs);
    ++ticks;
    ms_remainder += 1000u;
    while (ms_remainder >= tick_hz) {
        ms_remainder -= tick_hz;
        ++milliseconds;
    }
    for (i = 0; i < HAL_TIMER_MAX_HOOKS; ++i) {
        if (hooks[i].fn)
            hooks[i].fn(hooks[i].ctx);
    }
}

int hal_timer_add_hook(hal_timer_hook_fn hook, void *ctx)
{
    uint32_t flags;
    uint32_t i;
    if (!hook)
        return TX_ERR_INVAL;
    flags = hal_irq_save();
    for (i = 0; i < HAL_TIMER_MAX_HOOKS; ++i) {
        if (!hooks[i].fn) {
            hooks[i].ctx = ctx;
            hooks[i].fn = hook;
            hal_irq_restore(flags);
            return TX_OK;
        }
    }
    hal_irq_restore(flags);
    return TX_ERR_FULL;
}

int hal_timer_init(uint32_t frequency_hz)
{
    uint32_t divisor;

    if (tick_hz != 0)
        return TX_ERR_BUSY;
    if (frequency_hz == 0)
        frequency_hz = HAL_TIMER_DEFAULT_HZ;
    if (frequency_hz < 19)
        frequency_hz = 19;
    if (frequency_hz > 1000)
        frequency_hz = 1000;

    ticks = 0;
    milliseconds = 0;
    ms_remainder = 0;
    tick_hz = frequency_hz;

    divisor = PIT_INPUT_HZ / frequency_hz;
    if (divisor == 0)
        divisor = 1;
    if (divisor > 65535u)
        divisor = 65535u;

    hal_io_outb(0x43, 0x36);              /* channel 0, lo/hi, mode 3 */
    hal_io_outb(0x40, (uint8_t)(divisor & 0xFF));
    hal_io_outb(0x40, (uint8_t)((divisor >> 8) & 0xFF));

    if (hal_irq_register(0, timer_irq) != TX_OK) {
        tick_hz = 0;
        return TX_ERR_BUSY;
    }
    timer_ready = true;
    return TX_OK;
}

uint32_t hal_timer_hz(void) { return tick_hz; }
uint32_t hal_timer_ticks(void) { return ticks; }
uint32_t hal_timer_ms(void) { return milliseconds; }
uint32_t hal_timer_seconds(void) {
    return tick_hz ? (ticks / tick_hz) : 0;
}

void hal_timer_sleep_ms(uint32_t delay_ms)
{
    uint32_t start;
    if (delay_ms == 0 || !timer_ready)
        return;
    if (!hal_irq_enabled()) {
        /* Polling cannot advance the tick with interrupts off.  Rather than
         * spin forever, refuse the sleep.  Drivers use I/O delays during
         * early setup instead. */
        return;
    }

    start = hal_timer_ms();
    while ((uint32_t)(hal_timer_ms() - start) < delay_ms) {
        uint32_t flags = hal_irq_save();
        __asm__ __volatile__("sti; hlt; cli" ::: "memory");
        hal_irq_restore(flags);
    }
}
