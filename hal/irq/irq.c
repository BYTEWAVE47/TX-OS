/*
 * TX/OS - hal/irq/irq.c
 * IDT construction, PIC remapping, and IRQ dispatching.
 */
#include "hal/irq/irq.h"
#include "hal/cpu/cpu.h"
#include "error.h"
#include "kstring.h"
#include "kprintf.h"

typedef struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  zero;
    uint8_t  type_attr;
    uint16_t offset_high;
} TX_PACKED idt_entry_t;

typedef struct idt_descriptor {
    uint16_t limit;
    uint32_t base;
} TX_PACKED idt_descriptor_t;

extern void (*const isr_stub_table[32])(void);
extern void (*const irq_stub_table[16])(void);
extern void isr_service(void);

static idt_entry_t idt[256];
static idt_descriptor_t idt_descriptor;
static irq_handler_fn irq_handlers[IRQ_COUNT];
static irq_handler_fn vector_handlers[256];
static uint16_t pic_masks = 0xFFFFu;
static bool irq_initialized;

static void idt_set_gate_ex(uint8_t vector, uint32_t handler, uint8_t dpl)
{
    idt[vector].offset_low = (uint16_t)(handler & 0xFFFFu);
    idt[vector].selector = 0x08;
    idt[vector].zero = 0;
    idt[vector].type_attr = (uint8_t)(0x8E | ((dpl & 3u) << 5));
    idt[vector].offset_high = (uint16_t)((handler >> 16) & 0xFFFFu);
}

static void idt_set_gate(uint8_t vector, uint32_t handler)
{
    idt_set_gate_ex(vector, handler, 0);
}

static void pic_remap(void)
{
    /* ICW1: cascade, ICW4 needed */
    hal_io_outb(0x20, 0x11);
    hal_io_wait();
    hal_io_outb(0xA0, 0x11);
    hal_io_wait();
    /* ICW2: vector bases 0x20 and 0x28 */
    hal_io_outb(0x21, IRQ_VECTOR_BASE);
    hal_io_wait();
    hal_io_outb(0xA1, IRQ_VECTOR_BASE + 8);
    hal_io_wait();
    /* ICW3: master has slave on IRQ2, slave cascade identity 2 */
    hal_io_outb(0x21, 0x04);
    hal_io_wait();
    hal_io_outb(0xA1, 0x02);
    hal_io_wait();
    /* ICW4: 8086 mode, normal EOI */
    hal_io_outb(0x21, 0x01);
    hal_io_wait();
    hal_io_outb(0xA1, 0x01);
    hal_io_wait();

    pic_masks = 0xFFFFu;
    hal_io_outb(0x21, (uint8_t)(pic_masks & 0xFF));
    hal_io_outb(0xA1, (uint8_t)(pic_masks >> 8));
}

static void pic_write_masks(void)
{
    uint16_t effective = pic_masks;

    /* The slave PIC is reached through master IRQ2.  Automatically unmask
     * the cascade line whenever any slave IRQ is enabled. */
    if ((effective & 0xFF00u) != 0xFF00u)
        effective &= (uint16_t)~(1u << 2);
    else
        effective |= (uint16_t)(1u << 2);

    hal_io_outb(0x21, (uint8_t)(effective & 0xFF));
    hal_io_outb(0xA1, (uint8_t)(effective >> 8));
}

static void pic_eoi(uint8_t irq)
{
    if (irq >= 8)
        hal_io_outb(0xA0, 0x20);
    hal_io_outb(0x20, 0x20);
}

void hal_irq_init(void)
{
    uint32_t i;

    kmemset(idt, 0, sizeof(idt));
    kmemset(irq_handlers, 0, sizeof(irq_handlers));
    kmemset(vector_handlers, 0, sizeof(vector_handlers));

    for (i = 0; i < 32; ++i)
        idt_set_gate((uint8_t)i, (uint32_t)isr_stub_table[i]);
    for (i = 0; i < IRQ_COUNT; ++i)
        idt_set_gate((uint8_t)(IRQ_VECTOR_BASE + i),
                     (uint32_t)irq_stub_table[i]);

    idt_descriptor.limit = (uint16_t)(sizeof(idt) - 1);
    idt_descriptor.base = (uint32_t)&idt[0];
    __asm__ __volatile__("lidt %0" :: "m"(idt_descriptor));

    pic_remap();
    irq_initialized = true;
}

int hal_irq_register(uint8_t irq, irq_handler_fn handler)
{
    uint32_t flags;
    if (!irq_initialized || irq >= IRQ_COUNT || !handler)
        return TX_ERR_INVAL;

    flags = hal_irq_save();
    if (irq_handlers[irq]) {
        hal_irq_restore(flags);
        return TX_ERR_BUSY;
    }
    irq_handlers[irq] = handler;
    pic_masks &= (uint16_t)~(1u << irq);
    pic_write_masks();
    hal_irq_restore(flags);
    return TX_OK;
}

void hal_irq_unregister(uint8_t irq)
{
    uint32_t flags;
    if (!irq_initialized || irq >= IRQ_COUNT)
        return;
    flags = hal_irq_save();
    irq_handlers[irq] = NULL;
    pic_masks |= (uint16_t)(1u << irq);
    pic_write_masks();
    hal_irq_restore(flags);
}

void hal_irq_mask(uint8_t irq)
{
    uint32_t flags;
    if (irq >= IRQ_COUNT)
        return;
    flags = hal_irq_save();
    pic_masks |= (uint16_t)(1u << irq);
    pic_write_masks();
    hal_irq_restore(flags);
}

void hal_irq_unmask(uint8_t irq)
{
    uint32_t flags;
    if (irq >= IRQ_COUNT)
        return;
    flags = hal_irq_save();
    pic_masks &= (uint16_t)~(1u << irq);
    pic_write_masks();
    hal_irq_restore(flags);
}

int hal_irq_install_vector(uint8_t vector, irq_handler_fn handler,
                           bool user_accessible)
{
    uint32_t flags;

    /* isr.S currently provides one software-gate stub, which pushes the
     * fixed vector 0x30.  Accepting other vectors here would dispatch to
     * the wrong handler, so keep the API honest until more stubs exist. */
    if (!irq_initialized || vector != 0x30 || !handler)
        return TX_ERR_UNSUPPORTED;
    flags = hal_irq_save();
    if (vector_handlers[vector]) {
        hal_irq_restore(flags);
        return TX_ERR_BUSY;
    }
    vector_handlers[vector] = handler;
    idt_set_gate_ex(vector, (uint32_t)isr_service,
                    user_accessible ? 3u : 0u);
    hal_irq_restore(flags);
    return TX_OK;
}

void hal_irq_remove_vector(uint8_t vector)
{
    uint32_t flags;
    if (!irq_initialized || vector != 0x30)
        return;
    flags = hal_irq_save();
    vector_handlers[vector] = NULL;
    idt[vector].offset_low = 0;
    idt[vector].offset_high = 0;
    idt[vector].type_attr = 0;
    hal_irq_restore(flags);
}

void hal_irq_enable(void) { __asm__ __volatile__("sti" ::: "memory"); }
void hal_irq_disable(void) { __asm__ __volatile__("cli" ::: "memory"); }
bool hal_irq_enabled(void) { return hal_interrupts_enabled(); }

static const char *exception_name(uint32_t vector)
{
    static const char *names[32] = {
        "Divide error", "Debug", "NMI", "Breakpoint",
        "Overflow", "BOUND range exceeded", "Invalid opcode",
        "Device not available", "Double fault", "Coprocessor segment",
        "Invalid TSS", "Segment not present", "Stack fault",
        "General protection fault", "Page fault", "Reserved",
        "x87 floating-point exception", "Alignment check",
        "Machine check", "SIMD floating-point exception",
        "Virtualization exception", "Control protection",
        "Reserved", "Reserved", "Reserved", "Reserved", "Reserved",
        "Reserved", "Hypervisor injection", "VMM communication",
        "Security exception", "Reserved"
    };
    if (vector < 32)
        return names[vector];
    return "Unknown exception";
}

static TX_NORETURN void exception_panic(irq_regs_t *regs)
{
    uint32_t cr2 = 0;
    if (regs->vector == 14)
        __asm__ __volatile__("mov %%cr2, %0" : "=r"(cr2));

    kprintf("\r\n\r\nException %u: %s\r\n",
            regs->vector, exception_name(regs->vector));
    kprintf("Error code %08X  EIP %08X  CS %04X  EFLAGS %08X\r\n",
            regs->error, regs->eip, regs->cs, regs->eflags);
    kprintf("EAX %08X EBX %08X ECX %08X EDX %08X\r\n",
            regs->eax, regs->ebx, regs->ecx, regs->edx);
    kprintf("ESI %08X EDI %08X EBP %08X ESP %08X\r\n",
            regs->esi, regs->edi, regs->ebp, regs->esp_dummy);
    if (regs->vector == 14)
        kprintf("CR2 %08X (faulting linear address)\r\n", cr2);
    kpanic("Unrecoverable processor exception.");
}

void hal_irq_dispatch(irq_regs_t *regs)
{
    if (!regs)
        hal_cpu_halt_forever();

    if (regs->vector < 32)
        exception_panic(regs);

    if (regs->vector >= IRQ_VECTOR_BASE &&
        regs->vector < IRQ_VECTOR_BASE + IRQ_COUNT) {
        uint8_t irq = (uint8_t)(regs->vector - IRQ_VECTOR_BASE);

        /* Spurious IRQ7 has no in-service bit and must not be EOI'd.
         * Spurious IRQ15 still needs a master EOI. */
        if (irq == 7) {
            hal_io_outb(0x20, 0x0B);
            if ((hal_io_inb(0x20) & 0x80u) == 0)
                return;
        } else if (irq == 15) {
            hal_io_outb(0xA0, 0x0B);
            if ((hal_io_inb(0xA0) & 0x80u) == 0) {
                hal_io_outb(0x20, 0x20);
                return;
            }
        }

        if (irq_handlers[irq])
            irq_handlers[irq](regs);

        pic_eoi(irq);
        return;
    }

    if (vector_handlers[regs->vector]) {
        vector_handlers[regs->vector](regs);
        return;
    }

    kprintf("Unexpected interrupt vector %02X\r\n", regs->vector);
}
