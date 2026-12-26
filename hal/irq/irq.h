/*
 * TX/OS - hal/irq/irq.h
 * IDT, 8259A PIC, and interrupt dispatch.  All interrupt stubs live in
 * hal/irq/isr.S; no other module owns raw vectors.
 */
#ifndef TXOS_HAL_IRQ_H
#define TXOS_HAL_IRQ_H

#include "types.h"

#define IRQ_VECTOR_BASE 0x20u
#define IRQ_COUNT       16u

/* Stack layout built by isr.S.  Field order must match the pushes there.
 *
 * isr_common saves the segment registers first (ds, es, fs, gs), then runs
 * PUSHA, which pushes EAX, ECX, EDX, EBX, the original ESP, EBP, ESI and
 * EDI in that order.  The lowest address therefore holds EDI and the
 * highest holds GS.  Getting this order wrong silently scrambles every
 * register read by an interrupt or system-call handler. */
typedef struct irq_regs {
    uint32_t edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
    uint32_t ds, es, fs, gs;
    uint32_t vector;
    uint32_t error;
    uint32_t eip, cs, eflags;
    uint32_t useresp, ss;
} irq_regs_t;

typedef void (*irq_handler_fn)(irq_regs_t *regs);

void hal_irq_init(void);
int  hal_irq_register(uint8_t irq, irq_handler_fn handler);
void hal_irq_unregister(uint8_t irq);

void hal_irq_mask(uint8_t irq);
void hal_irq_unmask(uint8_t irq);

/* Install the software interrupt gate at vector 0x30.  Vectors below 0x30
 * are reserved for processor exceptions (0x00-0x1F) and the remapped PIC
 * (0x20-0x2F).  isr.S currently supplies a single software stub that
 * records vector 0x30, so other vector numbers are rejected.  The handler
 * may modify the passed register frame; EAX is the natural system-call
 * return value.  Set user_accessible when future user-mode code must be
 * able to execute the gate. */
int  hal_irq_install_vector(uint8_t vector, irq_handler_fn handler,
                            bool user_accessible);
void hal_irq_remove_vector(uint8_t vector);
void hal_irq_enable(void);
void hal_irq_disable(void);
bool hal_irq_enabled(void);

/* Save the IF flag and disable interrupts.  Pass the result to
 * hal_irq_restore(). */
static inline uint32_t hal_irq_save(void)
{
    uint32_t flags;
    __asm__ __volatile__("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void hal_irq_restore(uint32_t flags)
{
    if (flags & 0x00000200u)
        __asm__ __volatile__("sti" ::: "memory");
    else
        __asm__ __volatile__("cli" ::: "memory");
}

static inline bool hal_interrupts_enabled(void)
{
    uint32_t flags;
    __asm__ __volatile__("pushfl; popl %0" : "=r"(flags));
    return (flags & 0x00000200u) != 0;
}

/* Called only by isr.S. */
void hal_irq_dispatch(irq_regs_t *regs);

#endif /* TXOS_HAL_IRQ_H */
