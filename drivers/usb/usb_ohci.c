/*
 * TX/OS - drivers/usb/usb_ohci.c
 * USB 1.1 Open Host Controller Interface (OHCI) transport.
 *
 * Schedule layout:
 *   - one 256-byte aligned HCCA per controller; all 32 interrupt table
 *     entries point at the first interrupt ED, and the interrupt EDs form a
 *     single chain, so every idle endpoint is visited once per 1 ms frame;
 *   - the control list holds one persistent ED whose TDs are rebuilt for
 *     each synchronous control transfer and kicked with ControlListFilled;
 *   - completed TDs (control and interrupt) are harvested from the HCCA
 *     done list; HID interrupt endpoints are re-armed from the timer hook
 *     once their TD has been written back to the done list;
 *   - controller interrupts stay disabled (MIE clear); status registers
 *     and the HCCA done head are polled.
 */
#include "drivers/usb/usb_hcd.h"
#include "hal/cpu/cpu.h"
#include "kstring.h"
#include "error.h"

#define OHCI_MAX_CTRL      4u
#define OHCI_INTR_MAX      4u
#define OHCI_CTRL_TDS      4u
#define OHCI_CTRL_MAX_DATA 4096u

/* Register offsets (bytes from BAR0). */
#define OHCI_REVISION         0x00u
#define OHCI_CONTROL          0x04u
#define OHCI_CMDSTATUS        0x08u
#define OHCI_INTRSTATUS       0x0Cu
#define OHCI_INTRENABLE       0x10u
#define OHCI_INTRDISABLE      0x14u
#define OHCI_HCCA             0x18u
#define OHCI_PERIODCURRENTED  0x1Cu
#define OHCI_CONTROLHEADED    0x20u
#define OHCI_CONTROLCURRENTED 0x24u
#define OHCI_BULKHEADED       0x28u
#define OHCI_BULKCURRENTED    0x2Cu
#define OHCI_DONEHEAD         0x30u
#define OHCI_FMINTERVAL       0x34u
#define OHCI_FMREMAINING      0x38u
#define OHCI_FMNUMBER         0x3Cu
#define OHCI_PERIODICSTART    0x40u
#define OHCI_LSTHRESH         0x44u
#define OHCI_RHDESCRIPTORA    0x48u
#define OHCI_RHDESCRIPTORB    0x4Cu
#define OHCI_RHSTATUS         0x50u
#define OHCI_RHPORTSTATUS     0x54u

/* HcControl bits. */
#define OHCI_CTRL_CBSR  0x00000003u
#define OHCI_CTRL_PLE   0x00000004u
#define OHCI_CTRL_IE    0x00000008u
#define OHCI_CTRL_CLE   0x00000010u
#define OHCI_CTRL_BLE   0x00000020u
#define OHCI_CTRL_HCFS  0x000000C0u
#define OHCI_CTRL_IR    0x00000100u
#define OHCI_CTRL_OPER  (2u << 6)

/* HcCommandStatus bits. */
#define OHCI_CMD_HCR    0x00000001u
#define OHCI_CMD_CLF    0x00000002u
#define OHCI_CMD_BLF    0x00000004u
#define OHCI_CMD_OCR    0x00000008u

/* HcInterruptStatus / Enable / Disable bits. */
#define OHCI_INTR_SO    0x00000001u
#define OHCI_INTR_WDH   0x00000002u
#define OHCI_INTR_SF    0x00000004u
#define OHCI_INTR_RD    0x00000008u
#define OHCI_INTR_UE    0x00000010u
#define OHCI_INTR_FNO   0x00000020u
#define OHCI_INTR_RHSC  0x00000040u
#define OHCI_INTR_OC    0x40000000u
#define OHCI_INTR_MIE   0x80000000u
#define OHCI_INTR_ALL   (OHCI_INTR_MIE | OHCI_INTR_OC | OHCI_INTR_RHSC | \
                         OHCI_INTR_FNO | OHCI_INTR_UE | OHCI_INTR_RD | \
                         OHCI_INTR_SF | OHCI_INTR_WDH | OHCI_INTR_SO)

/* Root hub descriptor A / status / port status bits. */
#define OHCI_RH_A_NDP   0x000000FFu
#define OHCI_RH_A_PSM   0x00000100u
#define OHCI_RH_A_NPS   0x00000200u
#define OHCI_RH_A_OCPM  0x00000800u
#define OHCI_RH_A_NOCP  0x00001000u
#define OHCI_RH_A_POTPGT 0xFF000000u
#define OHCI_RH_HS_LPSC 0x00010000u
#define OHCI_RH_PS_CCS  0x00000001u
#define OHCI_RH_PS_PES  0x00000002u
#define OHCI_RH_PS_PSS  0x00000004u
#define OHCI_RH_PS_POCI 0x00000008u
#define OHCI_RH_PS_PRS  0x00000010u
#define OHCI_RH_PS_PPS  0x00000100u
#define OHCI_RH_PS_LSDA 0x00000200u
#define OHCI_RH_PS_CSC  0x00010000u
#define OHCI_RH_PS_PESC 0x00020000u
#define OHCI_RH_PS_PSSC 0x00040000u
#define OHCI_RH_PS_OCIC 0x00080000u
#define OHCI_RH_PS_PRSC 0x00100000u
#define OHCI_RH_PS_CHANGES (OHCI_RH_PS_CSC | OHCI_RH_PS_PESC | \
                            OHCI_RH_PS_PSSC | OHCI_RH_PS_OCIC | \
                            OHCI_RH_PS_PRSC)

/* Endpoint descriptor bits. */
#define OHCI_ED_SKIP     (1u << 14)
#define OHCI_ED_LOWSPEED (1u << 13)
#define OHCI_ED_IN       (2u << 11)
#define OHCI_ED_OUT      (1u << 11)
#define OHCI_ED_H        0x00000001u
#define OHCI_ED_C        0x00000002u

/* Transfer descriptor bits. */
#define OHCI_TD_CC_SHIFT 28u
#define OHCI_TD_CC_NOTACCESSED 0xFu
#define OHCI_TD_T_DATA0  0x02000000u
#define OHCI_TD_T_DATA1  0x03000000u
#define OHCI_TD_T_TOGGLE 0x00000000u
#define OHCI_TD_R        0x00040000u
#define OHCI_TD_DP_IN    0x00100000u
#define OHCI_TD_DP_OUT   0x00080000u
#define OHCI_TD_DP_SETUP 0x00000000u

/* HcFmInterval FrameIntervalToggle bit. */
#define OHCI_FMINTERVAL_FIT 0x80000000u

#define OHCI_SLOT_ARMED 1u
#define OHCI_SLOT_DONE  2u

typedef struct __attribute__((aligned(16))) ohci_ed {
    volatile uint32_t info;
    volatile uint32_t tail;
    volatile uint32_t head;
    volatile uint32_t next;
} ohci_ed_t;

typedef struct __attribute__((aligned(16))) ohci_td {
    volatile uint32_t info;
    volatile uint32_t cbp;
    volatile uint32_t next;
    volatile uint32_t be;
} ohci_td_t;

typedef struct __attribute__((aligned(256))) ohci_hcca {
    volatile uint32_t int_table[32];
    volatile uint16_t frame_no;
    volatile uint16_t pad;
    volatile uint32_t done_head;
    uint8_t reserved[116];
} ohci_hcca_t;

typedef struct __attribute__((aligned(16))) ohci_intr_slot {
    ohci_ed_t ed;
    ohci_td_t td[2];
    uint8_t *buffer;
    uint8_t  used;
    uint8_t  state;
    uint8_t  low_speed;
    uint8_t  addr;
    uint8_t  ep;
    uint8_t  len;
    uint8_t  pad[2];
} ohci_intr_slot_t;

typedef struct __attribute__((aligned(16))) ohci_ctrl {
    ohci_ed_t ctrl_ed;
    ohci_td_t ctrl_td[OHCI_CTRL_TDS];
    ohci_intr_slot_t intr[OHCI_INTR_MAX];
    ohci_hcca_t *hcca;
    uint32_t regs;
    uint8_t  used;
    uint8_t  intr_count;
    uint8_t  ports;
    uint8_t  ctrl_harvested;
    uint8_t  pad[4];
} ohci_ctrl_t;

static ohci_ctrl_t ohci_ctrls[OHCI_MAX_CTRL];
static ohci_hcca_t ohci_hccas[OHCI_MAX_CTRL] __attribute__((aligned(256)));

static uint32_t ohci_in(const ohci_ctrl_t *c, uint32_t off)
{
    return *(volatile uint32_t *)(uintptr_t)(c->regs + off);
}

static void ohci_out(const ohci_ctrl_t *c, uint32_t off, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)(c->regs + off) = value;
}

static int ohci_reset(ohci_ctrl_t *c)
{
    uint32_t i;

    ohci_out(c, OHCI_INTRDISABLE, OHCI_INTR_ALL);

    /* Take ownership back from SMM firmware when necessary. */
    if (ohci_in(c, OHCI_CONTROL) & OHCI_CTRL_IR) {
        ohci_out(c, OHCI_CMDSTATUS, OHCI_CMD_OCR);
        for (i = 0; i < 500u; ++i) {
            usb_bus_delay_us(1000u);
            if ((ohci_in(c, OHCI_CONTROL) & OHCI_CTRL_IR) == 0u)
                break;
        }
        if (ohci_in(c, OHCI_CONTROL) & OHCI_CTRL_IR)
            return TX_ERR_TIMEOUT;
    }

    ohci_out(c, OHCI_CONTROL, 0u);
    usb_bus_delay_us(10u);
    ohci_out(c, OHCI_CMDSTATUS, OHCI_CMD_HCR);
    for (i = 0; i < 1000u; ++i) {
        if ((ohci_in(c, OHCI_CMDSTATUS) & OHCI_CMD_HCR) == 0u)
            break;
        usb_bus_delay_us(100u);
    }
    if (ohci_in(c, OHCI_CMDSTATUS) & OHCI_CMD_HCR)
        return TX_ERR_TIMEOUT;

    ohci_out(c, OHCI_INTRSTATUS, OHCI_INTR_ALL);
    return TX_OK;
}

/* Walk the HCCA done list: mark retired interrupt TDs and note when a
 * control TD has been written back.  The HC links done TDs through their
 * NextTD field, so a TD must not be reused until it was harvested here. */
static void ohci_harvest(ohci_ctrl_t *c)
{
    uint32_t sts = ohci_in(c, OHCI_INTRSTATUS);
    uint32_t round;

    if (sts != 0u)
        ohci_out(c, OHCI_INTRSTATUS, sts & OHCI_INTR_ALL);

    for (round = 0; round < 4u; ++round) {
        uint32_t head = c->hcca->done_head;
        uint32_t i;

        if (head == 0u)
            break;
        c->hcca->done_head = 0u;
        hal_cpu_memory_barrier();
        head &= ~0xFu;
        for (i = 0; i < 64u && head != 0u; ++i) {
            ohci_td_t *td = (ohci_td_t *)(uintptr_t)head;
            uint32_t j;
            uint32_t next;

            for (j = 0; j < OHCI_CTRL_TDS; ++j) {
                if (td == &c->ctrl_td[j])
                    c->ctrl_harvested = 1u;
            }
            for (j = 0; j < OHCI_INTR_MAX; ++j) {
                ohci_intr_slot_t *slot = &c->intr[j];
                if (slot->used && slot->state == OHCI_SLOT_ARMED &&
                    (td == &slot->td[0] || td == &slot->td[1]))
                    slot->state = OHCI_SLOT_DONE;
            }
            next = td->next & ~0xFu;
            if (next == head)
                break;
            head = next;
        }
        hal_cpu_memory_barrier();
    }
}

static int ohci_init(void **out, const hal_pci_device_t *pci)
{
    ohci_ctrl_t *c = NULL;
    ohci_hcca_t *hcca;
    uint32_t i;
    uint32_t bar;
    uint32_t addr = 0;
    uint32_t size = 0;
    bool is_io = true;
    bool found = false;
    uint32_t fi;
    uint32_t fsm;
    uint32_t fit;
    uint32_t val;
    int rc;

    if (!out || !pci)
        return TX_ERR_INVAL;
    for (i = 0; i < OHCI_MAX_CTRL; ++i) {
        if (!ohci_ctrls[i].used) {
            c = &ohci_ctrls[i];
            break;
        }
    }
    if (!c)
        return TX_ERR_FULL;

    for (bar = 0; bar < 6u; ++bar) {
        if (hal_pci_bar(pci, (uint8_t)bar, &addr, &size, &is_io) != TX_OK)
            continue;
        if (!is_io && addr != 0u) {
            found = true;
            break;
        }
    }
    if (!found || addr == 0u)
        return TX_ERR_UNSUPPORTED;
    (void)hal_pci_enable_bus_master(pci);

    kmemset(c, 0, sizeof(*c));
    hcca = &ohci_hccas[i];
    kmemset(hcca, 0, sizeof(*hcca));
    c->hcca = hcca;
    c->regs = addr;

    rc = ohci_reset(c);
    if (rc != TX_OK)
        return rc;

    ohci_out(c, OHCI_HCCA, (uint32_t)(uintptr_t)hcca);

    /* 12 MHz frame timing as recommended by the OHCI spec and Linux. */
    fi = 0x2EDFu;
    fsm = (((fi - 210u) * 6u) / 7u) & 0x3FFFu;
    fit = ohci_in(c, OHCI_FMINTERVAL) & OHCI_FMINTERVAL_FIT;
    ohci_out(c, OHCI_FMINTERVAL,
             (fit ^ OHCI_FMINTERVAL_FIT) | (fsm << 16) | fi);
    ohci_out(c, OHCI_PERIODICSTART, (9u * fi) / 10u);
    ohci_out(c, OHCI_LSTHRESH, 0x628u);
    usb_bus_delay_us(10000u);

    /* Park an empty, skipped control ED at the head of the control list. */
    kmemset(c->ctrl_td, 0, sizeof(c->ctrl_td));
    c->ctrl_ed.info = OHCI_ED_SKIP;
    c->ctrl_ed.tail = (uint32_t)(uintptr_t)&c->ctrl_td[0];
    c->ctrl_ed.head = (uint32_t)(uintptr_t)&c->ctrl_td[0];
    c->ctrl_ed.next = 0u;
    ohci_out(c, OHCI_CONTROLHEADED,
             (uint32_t)(uintptr_t)&c->ctrl_ed);
    ohci_out(c, OHCI_CONTROLCURRENTED, 0u);
    ohci_out(c, OHCI_BULKHEADED, 0u);
    ohci_out(c, OHCI_BULKCURRENTED, 0u);

    ohci_out(c, OHCI_INTRDISABLE, OHCI_INTR_ALL);
    ohci_out(c, OHCI_INTRENABLE, 0u);
    ohci_out(c, OHCI_INTRSTATUS, OHCI_INTR_ALL);

    /* Periodic and control lists enabled; bus state operational. */
    ohci_out(c, OHCI_CONTROL, OHCI_CTRL_OPER | OHCI_CTRL_PLE |
                              OHCI_CTRL_IE | OHCI_CTRL_CLE);
    usb_bus_delay_us(10000u);

    /* Root hub: per-port over-current reporting, power all ports, wait
     * for power-good (POTPGT is in 2 ms units). */
    val = ohci_in(c, OHCI_RHDESCRIPTORA);
    val &= ~OHCI_RH_A_NOCP;
    val |= OHCI_RH_A_OCPM;
    ohci_out(c, OHCI_RHDESCRIPTORA, val);
    ohci_out(c, OHCI_RHSTATUS, OHCI_RH_HS_LPSC);
    if ((val & OHCI_RH_A_NPS) == 0u)
        ohci_out(c, OHCI_RHDESCRIPTORB, 0xFFFF0000u);
    c->ports = (uint8_t)(val & OHCI_RH_A_NDP);
    if (c->ports > 15u)
        c->ports = 15u;
    for (i = 0; i < c->ports; ++i)
        ohci_out(c, OHCI_RHPORTSTATUS + i * 4u, OHCI_RH_PS_PPS);
    usb_bus_delay_us(((val & OHCI_RH_A_POTPGT) >> 24) * 2000u + 20000u);

    c->used = 1u;
    c->intr_count = 0u;
    c->ctrl_harvested = 0u;
    *out = c;
    return TX_OK;
}

static uint8_t ohci_port_count(void *priv)
{
    ohci_ctrl_t *c = (ohci_ctrl_t *)priv;
    return c ? c->ports : 0u;
}

static int ohci_port_connect(void *priv, uint8_t port, bool *connected,
                             bool *low_speed)
{
    ohci_ctrl_t *c = (ohci_ctrl_t *)priv;
    uint32_t st;

    if (!c || !c->used || !connected || !low_speed || port >= c->ports)
        return TX_ERR_INVAL;
    st = ohci_in(c, OHCI_RHPORTSTATUS + (uint32_t)port * 4u);
    *connected = (st & OHCI_RH_PS_CCS) != 0u;
    *low_speed = (st & OHCI_RH_PS_LSDA) != 0u;
    return TX_OK;
}

static int ohci_port_reset(void *priv, uint8_t port, bool *connected,
                           bool *low_speed)
{
    ohci_ctrl_t *c = (ohci_ctrl_t *)priv;
    uint32_t reg;
    uint32_t st;
    uint32_t i;

    if (!c || !c->used || !connected || !low_speed || port >= c->ports)
        return TX_ERR_INVAL;
    reg = OHCI_RHPORTSTATUS + (uint32_t)port * 4u;
    st = ohci_in(c, reg);
    if ((st & OHCI_RH_PS_CCS) == 0u) {
        *connected = false;
        *low_speed = false;
        return TX_ERR_NODEV;
    }
    if ((st & OHCI_RH_PS_PPS) == 0u) {
        ohci_out(c, reg, OHCI_RH_PS_PPS);
        usb_bus_delay_us(20000u);
        st = ohci_in(c, reg);
    }
    if (st & OHCI_RH_PS_CHANGES)
        ohci_out(c, reg, st & OHCI_RH_PS_CHANGES);

    /* Drive a port reset; the HC holds SE0 for 10 ms and clears PRS. */
    ohci_out(c, reg, OHCI_RH_PS_PRS);
    usb_bus_delay_us(20000u);
    st = ohci_in(c, reg);
    for (i = 0; i < 200u && (st & OHCI_RH_PS_PRS); ++i) {
        usb_bus_delay_us(1000u);
        st = ohci_in(c, reg);
    }
    if (st & OHCI_RH_PS_PRS)
        return TX_ERR_TIMEOUT;
    ohci_out(c, reg, OHCI_RH_PS_PRSC);
    st = ohci_in(c, reg);
    if ((st & OHCI_RH_PS_CCS) == 0u) {
        *connected = false;
        *low_speed = false;
        return TX_ERR_NODEV;
    }
    *connected = true;
    *low_speed = (st & OHCI_RH_PS_LSDA) != 0u;
    if ((st & OHCI_RH_PS_PES) == 0u) {
        ohci_out(c, reg, OHCI_RH_PS_PES);
        usb_bus_delay_us(10000u);
        st = ohci_in(c, reg);
    }
    return (st & OHCI_RH_PS_PES) ? TX_OK : TX_ERR_IO;
}

static bool ohci_wait_harvest(ohci_ctrl_t *c, uint32_t timeout_us)
{
    uint32_t elapsed;

    for (elapsed = 0; elapsed < timeout_us; elapsed += 50u) {
        ohci_harvest(c);
        if (c->ctrl_harvested)
            return true;
        usb_bus_delay_us(50u);
    }
    ohci_harvest(c);
    return c->ctrl_harvested != 0u;
}

static int ohci_control(void *priv, uint8_t addr, bool low_speed,
                        uint8_t ep0_max, const usb_setup_t *setup,
                        void *data, uint32_t *actual)
{
    ohci_ctrl_t *c = (ohci_ctrl_t *)priv;
    ohci_td_t *tds;
    ohci_ed_t *ed;
    uint32_t n = 0;
    uint32_t i;
    uint32_t dlen;
    uint32_t mps;
    uint32_t base_info;
    uint32_t elapsed;
    uint32_t got;
    int data_idx = -1;
    int status_idx;
    bool dir_in;
    bool dir_out;
    bool finished = false;
    bool failed = false;

    if (!c || !c->used || !setup || !actual)
        return TX_ERR_INVAL;
    if (addr > 0x7Fu)
        return TX_ERR_INVAL;
    mps = ep0_max;
    if (mps != 8u && mps != 16u && mps != 32u && mps != 64u)
        return TX_ERR_INVAL;
    if (low_speed && mps != 8u)
        mps = 8u;
    dlen = setup->wLength;
    if (dlen != 0u && !data)
        return TX_ERR_INVAL;
    if (dlen > OHCI_CTRL_MAX_DATA)
        return TX_ERR_RANGE;
    *actual = 0u;

    dir_in = (setup->bmRequestType & 0x80u) != 0u;
    dir_out = !dir_in;
    tds = c->ctrl_td;
    ed = &c->ctrl_ed;

    ohci_harvest(c);
    c->ctrl_harvested = 0u;

    /* Hold the ED off the list while its descriptors are rebuilt. */
    ed->info |= OHCI_ED_SKIP;
    hal_cpu_memory_barrier();
    for (i = 0; i < 4000u; ++i) {
        if (ohci_in(c, OHCI_CONTROLCURRENTED) == 0u)
            break;
        usb_bus_delay_us(25u);
    }

    /* Setup stage. */
    tds[0].info = (OHCI_TD_CC_NOTACCESSED << OHCI_TD_CC_SHIFT) |
                  OHCI_TD_DP_SETUP | OHCI_TD_T_DATA0;
    tds[0].cbp = (uint32_t)(uintptr_t)setup;
    tds[0].be = (uint32_t)(uintptr_t)setup + 7u;
    tds[0].next = 0u;
    n = 1u;

    /* Optional data stage. */
    if (dlen > 0u) {
        data_idx = (int)n;
        tds[n].info = (OHCI_TD_CC_NOTACCESSED << OHCI_TD_CC_SHIFT) |
                      OHCI_TD_R | OHCI_TD_T_DATA1 |
                      (dir_in ? OHCI_TD_DP_IN : OHCI_TD_DP_OUT);
        tds[n].cbp = (uint32_t)(uintptr_t)data;
        tds[n].be = (uint32_t)(uintptr_t)data + dlen - 1u;
        tds[n].next = 0u;
        ++n;
    }

    /* Status stage. */
    status_idx = (int)n;
    tds[n].info = (OHCI_TD_CC_NOTACCESSED << OHCI_TD_CC_SHIFT) |
                  OHCI_TD_T_DATA1 |
                  ((dir_out || dlen == 0u) ? OHCI_TD_DP_IN : OHCI_TD_DP_OUT);
    tds[n].cbp = 0u;
    tds[n].be = 0u;
    tds[n].next = 0u;
    ++n;

    /* Tail dummy TD. */
    tds[n].info = 0u;
    tds[n].cbp = 0u;
    tds[n].be = 0u;
    tds[n].next = 0u;

    for (i = 0; i < n; ++i)
        tds[i].next = (uint32_t)(uintptr_t)&tds[i + 1u];

    base_info = (uint32_t)addr | (low_speed ? OHCI_ED_LOWSPEED : 0u) |
                ((uint32_t)mps << 16);
    ed->info = base_info;
    ed->tail = (uint32_t)(uintptr_t)&tds[n];
    ed->head = (uint32_t)(uintptr_t)&tds[0];
    ed->next = 0u;
    hal_cpu_memory_barrier();

    ohci_out(c, OHCI_CMDSTATUS, OHCI_CMD_CLF);

    for (elapsed = 0; elapsed < 500000u; elapsed += 50u) {
        for (i = 0; i <= (uint32_t)status_idx; ++i) {
            uint32_t st = tds[i].info;
            uint32_t cc = (st >> OHCI_TD_CC_SHIFT) & 0xFu;

            if (cc == OHCI_TD_CC_NOTACCESSED)
                break;                 /* not reached yet */
            if (cc == 0u) {
                if ((int)i == status_idx)
                    finished = true;
                continue;
            }
            if ((int)i == data_idx && cc == 9u)
                continue;              /* short IN packet accepted */
            failed = true;
            break;
        }
        if (finished || failed)
            break;
        ohci_harvest(c);
        usb_bus_delay_us(50u);
    }

    if (failed || !finished) {
        /* Stop the ED, let the HC write its done queue, then reset the ED
         * to empty so the next request starts clean. */
        ed->info |= OHCI_ED_SKIP;
        hal_cpu_memory_barrier();
        (void)ohci_wait_harvest(c, 20000u);
        c->ctrl_harvested = 0u;
        ed->head = (uint32_t)(uintptr_t)&tds[n];
        ed->tail = (uint32_t)(uintptr_t)&tds[n];
        hal_cpu_memory_barrier();
        ed->info = base_info;
        hal_cpu_memory_barrier();
        return finished ? TX_ERR_IO : TX_ERR_TIMEOUT;
    }

    if (data_idx >= 0 && dir_in) {
        uint32_t cbp = tds[data_idx].cbp;
        uint32_t base = (uint32_t)(uintptr_t)data;

        if (cbp == 0u)
            got = dlen;
        else if (cbp >= base)
            got = cbp - base;
        else
            got = 0u;
        if (got > dlen)
            got = dlen;
        *actual = got;
    }

    /* Wait for the done-list writeback so the TDs are no longer owned by
     * the HC before the next request rewrites them. */
    (void)ohci_wait_harvest(c, 20000u);
    c->ctrl_harvested = 0u;
    return TX_OK;
}

static void ohci_intr_arm(ohci_intr_slot_t *slot, uint32_t carry)
{
    ohci_td_t *td = &slot->td[0];
    ohci_td_t *dummy = &slot->td[1];
    uint32_t ed_addr = (uint32_t)(uintptr_t)&slot->ed;

    slot->ed.info |= OHCI_ED_SKIP;
    hal_cpu_memory_barrier();

    td->info = (OHCI_TD_CC_NOTACCESSED << OHCI_TD_CC_SHIFT) |
               OHCI_TD_R | OHCI_TD_DP_IN | OHCI_TD_T_TOGGLE;
    td->cbp = (uint32_t)(uintptr_t)slot->buffer;
    td->next = (uint32_t)(uintptr_t)dummy;
    td->be = (uint32_t)(uintptr_t)(slot->buffer + slot->len - 1u);

    dummy->info = 0u;
    dummy->cbp = 0u;
    dummy->next = 0u;
    dummy->be = 0u;

    slot->ed.head = ed_addr | (carry & OHCI_ED_C);
    slot->ed.tail = (uint32_t)(uintptr_t)dummy;
    slot->state = OHCI_SLOT_ARMED;
    hal_cpu_memory_barrier();

    slot->ed.info &= ~OHCI_ED_SKIP;
    hal_cpu_memory_barrier();
}

static int ohci_intr_open(void *priv, uint8_t addr, bool low_speed,
                          uint8_t ep, uint16_t mps, uint8_t *buffer,
                          uint8_t *xfer_len, int *handle)
{
    ohci_ctrl_t *c = (ohci_ctrl_t *)priv;
    ohci_intr_slot_t *slot;
    uint8_t h;
    uint32_t i;

    if (!c || !c->used || !buffer || !xfer_len || !handle)
        return TX_ERR_INVAL;
    if (addr > 0x7Fu || ep == 0u || ep > 15u || mps == 0u || mps > 8u)
        return TX_ERR_INVAL;
    if (c->intr_count >= OHCI_INTR_MAX)
        return TX_ERR_FULL;

    h = c->intr_count;
    slot = &c->intr[h];
    kmemset(slot, 0, sizeof(*slot));
    slot->buffer = buffer;
    slot->used = 1u;
    slot->low_speed = low_speed ? 1u : 0u;
    slot->addr = addr;
    slot->ep = ep;
    slot->len = (uint8_t)mps;

    slot->ed.info = (uint32_t)addr | ((uint32_t)ep << 7) | OHCI_ED_IN |
                    (low_speed ? OHCI_ED_LOWSPEED : 0u) |
                    ((uint32_t)mps << 16) | OHCI_ED_SKIP;
    slot->ed.tail = (uint32_t)(uintptr_t)&slot->td[1];
    slot->ed.head = (uint32_t)(uintptr_t)&slot->td[1];
    slot->ed.next = 0u;
    ohci_intr_arm(slot, 0u);

    /* All 32 table entries point at the first ED, whose chain reaches the
     * rest; each frame visits one entry, so every endpoint polls at 1 kHz. */
    if (h == 0u) {
        for (i = 0; i < 32u; ++i)
            c->hcca->int_table[i] = (uint32_t)(uintptr_t)&slot->ed;
    } else {
        ohci_intr_slot_t *prev = &c->intr[h - 1u];
        hal_cpu_memory_barrier();
        prev->ed.next = (uint32_t)(uintptr_t)&slot->ed;
    }
    hal_cpu_memory_barrier();
    c->intr_count = (uint8_t)(h + 1u);

    *xfer_len = slot->len;
    *handle = (int)h;
    return TX_OK;
}

static int ohci_intr_poll(void *priv, int handle, uint32_t *len)
{
    ohci_ctrl_t *c = (ohci_ctrl_t *)priv;
    ohci_intr_slot_t *slot;
    uint32_t cc;
    uint32_t got;
    uint32_t carry;
    int rc;

    if (!c || !c->used || !len || handle < 0 ||
        (uint32_t)handle >= c->intr_count)
        return TX_ERR_INVAL;
    slot = &c->intr[handle];
    if (!slot->used)
        return TX_ERR_INVAL;

    ohci_harvest(c);
    if (slot->state != OHCI_SLOT_DONE)
        return 0;

    cc = (slot->td[0].info >> OHCI_TD_CC_SHIFT) & 0xFu;
    if (cc == 0u || cc == 9u) {
        if (slot->td[0].cbp == 0u)
            got = slot->len;
        else if (slot->td[0].cbp >= (uint32_t)(uintptr_t)slot->buffer)
            got = slot->td[0].cbp - (uint32_t)(uintptr_t)slot->buffer;
        else
            got = 0u;
        if (got > slot->len)
            got = slot->len;
        *len = got;
        carry = slot->ed.head & OHCI_ED_C;
        rc = 1;
    } else {
        carry = 0u;                    /* error: reset data toggle */
        rc = TX_ERR_IO;
    }
    ohci_intr_arm(slot, carry);
    return rc;
}

const usb_hcd_ops_t usb_ohci_ops = {
    "OHCI",
    ohci_init,
    ohci_port_count,
    ohci_port_connect,
    ohci_port_reset,
    ohci_control,
    ohci_intr_open,
    ohci_intr_poll
};
