/*
 * TX/OS - drivers/usb/usb_uhci.c
 * USB 1.1 Universal Host Controller Interface (UHCI) transport.
 *
 * Schedule layout:
 *   - a 1024-entry frame list (4 KiB aligned); every entry points at the
 *     control QH, so the control QH is visited once per 1 ms frame;
 *   - the control QH chain continues breadth-first through the interrupt
 *     QHs (one per open interrupt IN endpoint), so each periodic endpoint
 *     is polled every frame;
 *   - synchronous control transfers build a temporary TD chain on the
 *     control QH and spin until its last TD retires;
 *   - interrupt TDs are re-armed from the timer hook after each report.
 *
 * Controller interrupts are left disabled; completion is observed by
 * polling the TD status words.
 */
#include "drivers/usb/usb_hcd.h"
#include "hal/cpu/cpu.h"
#include "kstring.h"
#include "error.h"

#define UHCI_MAX_CTRL      4u
#define UHCI_INTR_MAX      4u
#define UHCI_CTRL_TDS      24u
#define UHCI_CTRL_DATA_MAX (22u * 8u) /* 22 data TDs * 8-byte packet max */

/* I/O register offsets. */
#define UHCI_USBCMD   0x00u
#define UHCI_USBSTS   0x02u
#define UHCI_USBINTR  0x04u
#define UHCI_FRNUM    0x06u
#define UHCI_FLBASE   0x08u
#define UHCI_SOFMOD   0x0Cu
#define UHCI_PORTSC1  0x10u

#define UHCI_CMD_RS      0x0001u
#define UHCI_CMD_CF      0x0040u
#define UHCI_CMD_MAXP    0x0080u
#define UHCI_CMD_HCRESET 0x0002u

#define UHCI_STS_HCH     0x0020u
#define UHCI_STS_HSE     0x0008u
#define UHCI_STS_CLEAR   0x003Fu

/* Port status bits. */
#define UHCI_P_CCS   0x0001u
#define UHCI_P_CSC   0x0002u
#define UHCI_P_PE    0x0004u
#define UHCI_P_PEC   0x0008u
#define UHCI_P_LSDA  0x0100u
#define UHCI_P_PR    0x0200u
#define UHCI_P_OCC   0x0800u
#define UHCI_P_RWC   (UHCI_P_CSC | UHCI_P_PEC | UHCI_P_OCC)
#define UHCI_P_WZ    0xE000u

/* Link pointers. */
#define UHCI_TERM    0x00000001u
#define UHCI_PTR_QH  0x00000002u

/* TD status bits. */
#define UHCI_TD_SPD      (1u << 29)
#define UHCI_TD_MAXERR   (3u << 27)
#define UHCI_TD_LS       (1u << 26)
#define UHCI_TD_IOC      (1u << 24)
#define UHCI_TD_ACTIVE   (1u << 23)
#define UHCI_TD_STALLED  (1u << 22)
#define UHCI_TD_DBUFERR  (1u << 21)
#define UHCI_TD_BABBLE   (1u << 20)
#define UHCI_TD_CRCTIME  (1u << 18)
#define UHCI_TD_BITSTUFF (1u << 17)
#define UHCI_TD_ERRMASK  (UHCI_TD_STALLED | UHCI_TD_DBUFERR | \
                          UHCI_TD_BABBLE | UHCI_TD_CRCTIME | \
                          UHCI_TD_BITSTUFF)
#define UHCI_TD_ACTLEN   0x7FFu

/* PID values in the token low byte. */
#define UHCI_PID_OUT   0xE1u
#define UHCI_PID_IN    0x69u
#define UHCI_PID_SETUP 0x2Du

#define UHCI_CTRL_TIMEOUT_US 500000u

typedef struct __attribute__((aligned(16))) uhci_qh {
    volatile uint32_t link;
    volatile uint32_t element;
} uhci_qh_t;

typedef struct __attribute__((aligned(16))) uhci_td {
    volatile uint32_t link;
    volatile uint32_t status;
    volatile uint32_t token;
    volatile uint32_t buffer;
} uhci_td_t;

typedef struct uhci_intr_ep {
    uint8_t  addr;
    uint8_t  ep;
    uint8_t  low_speed;
    uint8_t  len;
    uint8_t  toggle;
    uint8_t *buffer;
} uhci_intr_ep_t;

typedef struct uhci_ctrl {
    bool     used;
    uint16_t io;
    uint8_t  intr_count;
    uhci_intr_ep_t intr[UHCI_INTR_MAX];
} uhci_ctrl_t;

static uhci_ctrl_t uhci_ctrls[UHCI_MAX_CTRL];
static uint32_t uhci_frames[UHCI_MAX_CTRL][1024]
    __attribute__((aligned(4096)));
static uhci_qh_t uhci_qhs[UHCI_MAX_CTRL][1u + UHCI_INTR_MAX]
    __attribute__((aligned(16)));
static uhci_td_t uhci_tds[UHCI_MAX_CTRL][UHCI_CTRL_TDS + UHCI_INTR_MAX]
    __attribute__((aligned(16)));

static uint32_t uhci_explen(uint32_t len)
{
    return (((len - 1u) & UHCI_TD_ACTLEN) << 21);
}

static void uhci_fill_td(uhci_td_t *td, uint32_t link, uint32_t status,
                         uint32_t token, uint32_t buffer)
{
    td->link = link;
    td->status = status;
    td->token = token;
    td->buffer = buffer;
}

static int uhci_init(void **out, const hal_pci_device_t *pci)
{
    uint32_t index;
    uint32_t bar;
    uint32_t addr = 0;
    uint32_t size = 0;
    bool found = false;
    bool is_io = false;
    uhci_ctrl_t *ctrl = NULL;
    uint16_t io;
    uint16_t cmd;
    uint32_t i;

    if (!out || !pci)
        return TX_ERR_INVAL;
    for (index = 0; index < UHCI_MAX_CTRL; ++index) {
        if (!uhci_ctrls[index].used) {
            ctrl = &uhci_ctrls[index];
            break;
        }
    }
    if (!ctrl)
        return TX_ERR_FULL;

    for (bar = 0; bar < 6u; ++bar) {
        if (hal_pci_bar(pci, (uint8_t)bar, &addr, &size, &is_io) != TX_OK)
            continue;
        if (is_io && addr != 0) {
            found = true;
            break;
        }
    }
    if (!found)
        return TX_ERR_UNSUPPORTED;

    io = (uint16_t)(addr & 0xFFE0u);
    if (io == 0)
        return TX_ERR_UNSUPPORTED;
    (void)hal_pci_enable_bus_master(pci);

    /* Stop and reset the host controller. */
    hal_io_outw((uint16_t)(io + UHCI_USBCMD), 0);
    hal_io_outw((uint16_t)(io + UHCI_USBINTR), 0);
    hal_io_outw((uint16_t)(io + UHCI_USBCMD), UHCI_CMD_HCRESET);
    for (i = 0; i < 1000u; ++i) {
        if ((hal_io_inw((uint16_t)(io + UHCI_USBCMD)) &
             UHCI_CMD_HCRESET) == 0)
            break;
        usb_bus_delay_us(100);
    }
    if (hal_io_inw((uint16_t)(io + UHCI_USBCMD)) & UHCI_CMD_HCRESET)
        return TX_ERR_TIMEOUT;

    kmemset(uhci_frames[index], 0, sizeof(uhci_frames[index]));
    kmemset(uhci_qhs[index], 0, sizeof(uhci_qhs[index]));
    kmemset(uhci_tds[index], 0, sizeof(uhci_tds[index]));
    kmemset(ctrl, 0, sizeof(*ctrl));

    /* Control QH is first; the interrupt QHs are appended to its
     * breadth-first link as endpoints are opened. */
    uhci_qhs[index][0].link = UHCI_TERM;
    uhci_qhs[index][0].element = UHCI_TERM;
    for (i = 0; i < 1024u; ++i) {
        uhci_frames[index][i] =
            (uint32_t)(uintptr_t)&uhci_qhs[index][0] | UHCI_PTR_QH;
    }

    hal_io_outl((uint16_t)(io + UHCI_FLBASE),
                (uint32_t)(uintptr_t)uhci_frames[index]);
    hal_io_outw((uint16_t)(io + UHCI_FRNUM), 0);
    hal_io_outb((uint16_t)(io + UHCI_SOFMOD), 0x40);
    hal_io_outw((uint16_t)(io + UHCI_USBSTS), UHCI_STS_CLEAR);

    /* Run: Run/Stop, Config Flag, 64-byte max packet. */
    hal_io_outw((uint16_t)(io + UHCI_USBCMD),
                UHCI_CMD_RS | UHCI_CMD_CF | UHCI_CMD_MAXP);
    usb_bus_delay_us(10000);

    cmd = hal_io_inw((uint16_t)(io + UHCI_USBCMD));
    (void)cmd;
    if (hal_io_inw((uint16_t)(io + UHCI_USBSTS)) & UHCI_STS_HSE) {
        hal_io_outw((uint16_t)(io + UHCI_USBCMD), 0);
        hal_io_outw((uint16_t)(io + UHCI_USBSTS), UHCI_STS_CLEAR);
        return TX_ERR_IO;
    }

    ctrl->io = io;
    ctrl->used = true;
    ctrl->intr_count = 0;
    *out = ctrl;
    return TX_OK;
}

static uint8_t uhci_port_count(void *priv)
{
    TX_UNUSED_VAR(priv);
    return 2;
}

static uint16_t uhci_port_addr(uhci_ctrl_t *ctrl, uint8_t port)
{
    return (uint16_t)(ctrl->io + UHCI_PORTSC1 + (uint16_t)port * 2u);
}

static int uhci_port_connect(void *priv, uint8_t port, bool *connected,
                             bool *low_speed)
{
    uhci_ctrl_t *ctrl = (uhci_ctrl_t *)priv;
    uint16_t st;

    if (!ctrl || !connected || !low_speed || port >= 2u)
        return TX_ERR_INVAL;
    st = hal_io_inw(uhci_port_addr(ctrl, port));
    *connected = (st & UHCI_P_CCS) != 0;
    *low_speed = (st & UHCI_P_LSDA) != 0;
    return TX_OK;
}

static int uhci_port_reset(void *priv, uint8_t port, bool *connected,
                           bool *low_speed)
{
    uhci_ctrl_t *ctrl = (uhci_ctrl_t *)priv;
    uint16_t reg;
    uint16_t st;
    uint16_t w;

    if (!ctrl || !connected || !low_speed || port >= 2u)
        return TX_ERR_INVAL;
    reg = uhci_port_addr(ctrl, port);
    st = hal_io_inw(reg);
    if (!(st & UHCI_P_CCS)) {
        *connected = false;
        return TX_ERR_NODEV;
    }

    /* Drive a 50 ms port reset, then release it and let the controller
     * re-enable the port. */
    w = (uint16_t)((st & (uint16_t)~(UHCI_P_RWC | UHCI_P_WZ)) |
                   UHCI_P_PR);
    hal_io_outw(reg, w);
    usb_bus_delay_us(50000);
    st = hal_io_inw(reg);
    w = (uint16_t)((st & (uint16_t)~(UHCI_P_RWC | UHCI_P_WZ)) &
                   (uint16_t)~UHCI_P_PR);
    hal_io_outw(reg, w);
    usb_bus_delay_us(10000);

    st = hal_io_inw(reg);
    if (!(st & UHCI_P_CCS)) {
        *connected = false;
        return TX_ERR_NODEV;
    }
    if (!(st & UHCI_P_PE)) {
        w = (uint16_t)((st & (uint16_t)~(UHCI_P_RWC | UHCI_P_WZ)) |
                       UHCI_P_PE);
        hal_io_outw(reg, w);
        usb_bus_delay_us(10000);
        st = hal_io_inw(reg);
    }
    if (st & UHCI_P_CCS) {
        w = (uint16_t)((st & (uint16_t)~(UHCI_P_RWC | UHCI_P_WZ)) |
                       UHCI_P_CSC | UHCI_P_PEC | UHCI_P_OCC);
        hal_io_outw(reg, w);
    }

    *connected = (st & UHCI_P_CCS) != 0;
    *low_speed = (st & UHCI_P_LSDA) != 0;
    if (!*connected)
        return TX_ERR_NODEV;
    return (st & UHCI_P_PE) ? TX_OK : TX_ERR_IO;
}

static void uhci_clear_chain(uhci_td_t *tds, uint32_t count)
{
    uint32_t i;
    for (i = 0; i < count; ++i)
        tds[i].status &= ~UHCI_TD_ACTIVE;
}

static int uhci_control(void *priv, uint8_t addr, bool low_speed,
                        uint8_t ep0_max, const usb_setup_t *setup,
                        void *data, uint32_t *actual)
{
    uhci_ctrl_t *ctrl = (uhci_ctrl_t *)priv;
    uhci_qh_t *qh;
    uhci_td_t *tds;
    uint32_t index = 0xFFFFFFFFu;
    uint32_t i;
    uint32_t n = 0;
    uint32_t dlen;
    uint32_t mps;
    uint32_t speed;
    bool dir_in;
    bool status_in;
    uint32_t data_toggle;
    uint32_t offset;
    uint32_t start;
    uint32_t elapsed;
    uint32_t avail_data_tds;

    if (!ctrl || !ctrl->used || !setup || !actual)
        return TX_ERR_INVAL;
    if (addr > 0x7Fu)
        return TX_ERR_INVAL;
    mps = ep0_max;
    if (mps != 8u && mps != 16u && mps != 32u && mps != 64u)
        return TX_ERR_INVAL;
    if (low_speed && mps != 8u)
        mps = 8u;
    dlen = setup->wLength;
    if (dlen != 0 && !data)
        return TX_ERR_INVAL;
    if (dlen > UHCI_CTRL_DATA_MAX)
        return TX_ERR_RANGE;

    for (i = 0; i < UHCI_MAX_CTRL; ++i) {
        if (&uhci_ctrls[i] == ctrl) {
            index = i;
            break;
        }
    }
    if (index == 0xFFFFFFFFu)
        return TX_ERR_INVAL;

    qh = &uhci_qhs[index][0];
    tds = uhci_tds[index];
    *actual = 0;
    avail_data_tds = UHCI_CTRL_TDS - 2u;

    /* Idle the queue before rebuilding its descriptors. */
    qh->element = UHCI_TERM;
    hal_cpu_memory_barrier();

    speed = low_speed ? UHCI_TD_LS : 0u;
    dir_in = (setup->bmRequestType & 0x80u) != 0;

    /* Setup stage: DATA0, 8 bytes. */
    uhci_fill_td(&tds[n], UHCI_TERM,
                 UHCI_TD_MAXERR | UHCI_TD_ACTIVE | speed,
                 UHCI_PID_SETUP | ((uint32_t)addr << 8) |
                 uhci_explen(8u),
                 (uint32_t)(uintptr_t)setup);
    ++n;

    /* Data stage: DATA1 first, alternating per packet. */
    data_toggle = 1u;
    offset = 0;
    start = (uint32_t)(uintptr_t)data;
    while (dlen > 0) {
        uint32_t chunk = dlen > mps ? mps : dlen;
        uint32_t token;

        if (n - 1u >= avail_data_tds)
            return TX_ERR_RANGE;
        token = (dir_in ? UHCI_PID_IN : UHCI_PID_OUT) |
                ((uint32_t)addr << 8) |
                (data_toggle << 19) | uhci_explen(chunk);
        uhci_fill_td(&tds[n], UHCI_TERM,
                     UHCI_TD_MAXERR | UHCI_TD_ACTIVE | speed |
                     (dir_in ? UHCI_TD_SPD : 0u),
                     token, start + offset);
        data_toggle ^= 1u;
        offset += chunk;
        dlen -= chunk;
        ++n;
    }

    /* Status stage: always DATA1, opposite direction to an IN data
     * stage, IN when there was no data stage. */
    status_in = !(offset > 0 && dir_in);
    uhci_fill_td(&tds[n], UHCI_TERM,
                 UHCI_TD_MAXERR | UHCI_TD_ACTIVE | speed |
                 (status_in ? UHCI_TD_SPD : 0u),
                 (status_in ? UHCI_PID_IN : UHCI_PID_OUT) |
                 ((uint32_t)addr << 8) | (1u << 19) |
                 uhci_explen(0u),
                 0);
    ++n;

    /* Link the chain. */
    for (i = 0; i + 1u < n; ++i)
        tds[i].link = (uint32_t)(uintptr_t)&tds[i + 1u];
    tds[n - 1u].link = UHCI_TERM;

    hal_cpu_memory_barrier();
    qh->element = (uint32_t)(uintptr_t)&tds[0];
    hal_cpu_memory_barrier();

    /* Poll until the status TD retires or fails. */
    for (elapsed = 0; elapsed < UHCI_CTRL_TIMEOUT_US; elapsed += 100u) {
        bool all_done = true;
        bool failed = false;

        for (i = 0; i < n; ++i) {
            uint32_t st = tds[i].status;
            if (st & UHCI_TD_ACTIVE) {
                all_done = false;
                continue;
            }
            if (st & UHCI_TD_ERRMASK) {
                failed = true;
                break;
            }
        }
        if (failed) {
            qh->element = UHCI_TERM;
            usb_bus_delay_us(2000);
            uhci_clear_chain(tds, n);
            return TX_ERR_IO;
        }
        if (all_done)
            break;
        usb_bus_delay_us(100u);
    }
    if (elapsed >= UHCI_CTRL_TIMEOUT_US) {
        qh->element = UHCI_TERM;
        usb_bus_delay_us(2000);
        uhci_clear_chain(tds, n);
        return TX_ERR_TIMEOUT;
    }

    if (offset > 0 && dir_in) {
        uint32_t got = 0;
        uint32_t td_index = 1u;
        uint32_t remain = offset;
        while (remain > 0) {
            uint32_t chunk = remain > mps ? mps : remain;
            uint32_t st = tds[td_index].status;
            uint32_t got_td = ((st + 1u) & UHCI_TD_ACTLEN);
            if (got_td > chunk)
                got_td = chunk;
            got += got_td;
            if (got_td < chunk)
                break;
            ++td_index;
            remain -= chunk;
        }
        *actual = got;
    }
    qh->element = UHCI_TERM;
    hal_cpu_memory_barrier();
    return TX_OK;
}

static void uhci_intr_arm(uhci_ctrl_t *ctrl, uint8_t index, uint32_t ci)
{
    uhci_intr_ep_t *ep = &ctrl->intr[index];
    uhci_qh_t *qh = &uhci_qhs[ci][1u + index];
    uhci_td_t *td = &uhci_tds[ci][UHCI_CTRL_TDS + index];

    td->link = UHCI_TERM;
    td->status = UHCI_TD_MAXERR | UHCI_TD_ACTIVE | UHCI_TD_SPD |
                 (ep->low_speed ? UHCI_TD_LS : 0u);
    td->token = UHCI_PID_IN | ((uint32_t)ep->addr << 8) |
                ((uint32_t)ep->ep << 15) |
                ((uint32_t)ep->toggle << 19) | uhci_explen(ep->len);
    td->buffer = (uint32_t)(uintptr_t)ep->buffer;
    hal_cpu_memory_barrier();
    qh->element = (uint32_t)(uintptr_t)td;
    hal_cpu_memory_barrier();
}

static int uhci_intr_open(void *priv, uint8_t addr, bool low_speed,
                          uint8_t ep, uint16_t mps, uint8_t *buffer,
                          uint8_t *xfer_len, int *handle)
{
    uhci_ctrl_t *ctrl = (uhci_ctrl_t *)priv;
    uint32_t ci = 0xFFFFFFFFu;
    uint32_t i;
    uint8_t h;
    uhci_intr_ep_t *slot;
    uhci_qh_t *qh;
    uhci_qh_t *prev;

    if (!ctrl || !ctrl->used || !buffer || !xfer_len || !handle)
        return TX_ERR_INVAL;
    if (addr > 0x7Fu || ep == 0 || ep > 15 || mps == 0 || mps > 8)
        return TX_ERR_INVAL;
    if (ctrl->intr_count >= UHCI_INTR_MAX)
        return TX_ERR_FULL;
    for (i = 0; i < UHCI_MAX_CTRL; ++i) {
        if (&uhci_ctrls[i] == ctrl) {
            ci = i;
            break;
        }
    }
    if (ci == 0xFFFFFFFFu)
        return TX_ERR_INVAL;

    h = ctrl->intr_count;
    slot = &ctrl->intr[h];
    slot->addr = addr;
    slot->ep = ep;
    slot->low_speed = low_speed ? 1u : 0u;
    slot->len = (uint8_t)mps;
    slot->toggle = 0;
    slot->buffer = buffer;

    qh = &uhci_qhs[ci][1u + h];
    qh->link = UHCI_TERM;
    qh->element = UHCI_TERM;
    prev = &uhci_qhs[ci][h];       /* control QH when h == 0 */
    hal_cpu_memory_barrier();
    prev->link = (uint32_t)(uintptr_t)qh | UHCI_PTR_QH;

    ctrl->intr_count = (uint8_t)(h + 1u);
    uhci_intr_arm(ctrl, h, ci);
    *xfer_len = slot->len;
    *handle = (int)h;
    return TX_OK;
}

static int uhci_intr_poll(void *priv, int handle, uint32_t *len)
{
    uhci_ctrl_t *ctrl = (uhci_ctrl_t *)priv;
    uint32_t ci = 0xFFFFFFFFu;
    uint32_t i;
    uint8_t h;
    uhci_intr_ep_t *slot;
    uhci_td_t *td;
    uint32_t st;
    uint32_t got;
    int rc = 0;

    if (!ctrl || !ctrl->used || !len || handle < 0 ||
        (uint32_t)handle >= ctrl->intr_count)
        return TX_ERR_INVAL;
    for (i = 0; i < UHCI_MAX_CTRL; ++i) {
        if (&uhci_ctrls[i] == ctrl) {
            ci = i;
            break;
        }
    }
    if (ci == 0xFFFFFFFFu)
        return TX_ERR_INVAL;

    h = (uint8_t)handle;
    slot = &ctrl->intr[h];
    td = &uhci_tds[ci][UHCI_CTRL_TDS + h];
    st = td->status;
    if (st & UHCI_TD_ACTIVE)
        return 0;

    if (st & UHCI_TD_ERRMASK) {
        slot->toggle = 0;
        rc = TX_ERR_IO;
    } else {
        got = (st + 1u) & UHCI_TD_ACTLEN;
        if (got > slot->len)
            got = slot->len;
        *len = got;
        slot->toggle ^= 1u;
        rc = 1;
    }
    uhci_intr_arm(ctrl, h, ci);
    return rc;
}

const usb_hcd_ops_t usb_uhci_ops = {
    "UHCI",
    uhci_init,
    uhci_port_count,
    uhci_port_connect,
    uhci_port_reset,
    uhci_control,
    uhci_intr_open,
    uhci_intr_poll
};
