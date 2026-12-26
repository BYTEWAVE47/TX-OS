/*
 * TX/OS - hal/timer/timer.h
 * PIT-based system tick.  PIT channel 0 is the v1 clock; HPET/APIC timers
 * can be added later behind the same API.
 */
#ifndef TXOS_HAL_TIMER_H
#define TXOS_HAL_TIMER_H

#include "types.h"

#define HAL_TIMER_DEFAULT_HZ 100u

typedef void (*hal_timer_hook_fn)(void *ctx);
#define HAL_TIMER_MAX_HOOKS 4u

int  hal_timer_init(uint32_t frequency_hz);
uint32_t hal_timer_hz(void);
uint32_t hal_timer_ticks(void);
uint32_t hal_timer_ms(void);
uint32_t hal_timer_seconds(void);

/* Per-tick callbacks run in interrupt context (IF cleared) from the PIT IRQ.
 * They are meant for short polling/cleanup work such as harvesting
 * completed USB transfers; keep them bounded and do not sleep. */
int  hal_timer_add_hook(hal_timer_hook_fn hook, void *ctx);

/* Sleep using HLT while interrupts are enabled.  If the caller has disabled
 * interrupts this returns immediately rather than deadlocking. */
void hal_timer_sleep_ms(uint32_t milliseconds);

#endif /* TXOS_HAL_TIMER_H */
