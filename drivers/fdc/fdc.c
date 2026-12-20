/*
 * TX/OS - drivers/fdc/fdc.c
 * 82077AA-compatible floppy controller, 1.44 MiB media, DMA channel 2.
 *
 * The driver deliberately supports one geometry: 80 cylinders, two heads,
 * 18 sectors per track, 512-byte sectors.  That is the standard 3.5-inch
 * high-density floppy and the format of the TX/OS boot image.  Reads and
 * writes transfer one sector per command through a 512-byte bounce buffer,
 * which keeps the DMA programming and error recovery simple and reliable.
 *
 * IRQ6 signals command completion.  hal_irq_register() unmasks the line;
 * the caller must have interrupts enabled (fdc_init() enables them after
 * the timer and PS/2 layers are ready).
 */
#include "drivers/fdc/fdc.h"
#include "hal/block/block.h"
#include "hal/cpu/cpu.h"
#include "hal/irq/irq.h"
#include "hal/timer/timer.h"
#include "error.h"
#include "kstring.h"
#include "kprintf.h"

#define FDC_BASE        0x3F0u
#define FDC_SRA         (FDC_BASE + 0u)
#define FDC_DOR         (FDC_BASE + 2u)
#define FDC_TDR         (FDC_BASE + 3u)
#define FDC_MSR         (FDC_BASE + 4u)
#define FDC_FIFO        (FDC_BASE + 5u)
#define FDC_DSR         (FDC_BASE + 4u)
#define FDC_CCR         (FDC_BASE + 7u)

#define FDC_MSR_RQM     0x80u
#define FDC_MSR_DIO     0x40u

#define FDC_CMD_SPECIFY 0x03u
#define FDC_CMD_RECAL   0x07u
#define FDC_CMD_SENSE   0x08u
#define FDC_CMD_SEEK    0x0Fu
#define FDC_CMD_READ    0xE6u
#define FDC_CMD_WRITE   0xC5u

#define FDC_DRIVE_A     0u
#define FDC_CYLINDERS   80u
#define FDC_HEADS       2u
#define FDC_SECTORS     18u
#define FDC_MEDIA_SECTORS (FDC_CYLINDERS * FDC_HEADS * FDC_SECTORS)

#define DMA_CH2_ADDR    0x04u
#define DMA_CH2_COUNT   0x05u
#define DMA_CH2_PAGE    0x81u
#define DMA_MASK        0x0Au
#define DMA_MODE        0x0Bu
#define DMA_CLEAR_FF    0x0Cu

#define FDC_TIMEOUT_MS  2000u
#define FDC_IRQ_SPINS   20000000u
static hal_block_device_t fdc_block;
static volatile bool fdc_irq_seen;
static volatile uint32_t fdc_irq_errors;
static int current_cylinder;
static bool fdc_ready;

/* DMA and FDC transfers both address this buffer.  A 512-byte alignment
 * guarantees the transfer cannot cross a 64 KiB DMA boundary. */
static uint8_t fdc_dma[512] __attribute__((aligned(512)));

static void fdc_irq_handler(irq_regs_t *regs)
{
    TX_UNUSED_VAR(regs);
    fdc_irq_seen = true;
    ++fdc_irq_errors;
}

static void fdc_delay_ms(uint32_t ms)
{
    if (hal_timer_hz() != 0 && hal_interrupts_enabled()) {
        hal_timer_sleep_ms(ms);
        return;
    }
    while (ms--) {
        uint32_t spins;
        for (spins = 0; spins < 20000u; ++spins)
            hal_io_wait();
    }
}

static int fdc_wait_irq(uint32_t timeout_ms)
{
    uint32_t start = hal_timer_ms();
    uint32_t spins = 0;

    while (!fdc_irq_seen) {
        if (hal_timer_hz() != 0) {
            if ((uint32_t)(hal_timer_ms() - start) >= timeout_ms)
                return TX_ERR_TIMEOUT;
        } else if (++spins > FDC_IRQ_SPINS) {
            return TX_ERR_TIMEOUT;
        }
        if (hal_interrupts_enabled()) {
            __asm__ __volatile__("hlt" ::: "memory");
        } else {
            hal_io_wait();
        }
    }
    fdc_irq_seen = false;
    return TX_OK;
}

static int fdc_write_byte(uint8_t value)
{
    uint32_t spins;
    for (spins = 0; spins < 200000u; ++spins) {
        uint8_t msr = hal_io_inb(FDC_MSR);
        if ((msr & FDC_MSR_RQM) && !(msr & FDC_MSR_DIO)) {
            hal_io_outb(FDC_FIFO, value);
            return TX_OK;
        }
        if (msr == 0xFFu)
            return TX_ERR_NODEV;
        hal_io_wait();
    }
    return TX_ERR_TIMEOUT;
}

static int fdc_read_byte(uint8_t *value)
{
    uint32_t spins;
    for (spins = 0; spins < 200000u; ++spins) {
        uint8_t msr = hal_io_inb(FDC_MSR);
        if ((msr & FDC_MSR_RQM) && (msr & FDC_MSR_DIO)) {
            *value = hal_io_inb(FDC_FIFO);
            return TX_OK;
        }
        if (msr == 0xFFu)
            return TX_ERR_NODEV;
        hal_io_wait();
    }
    return TX_ERR_TIMEOUT;
}

static int fdc_write_command(const uint8_t *bytes, uint32_t count)
{
    uint32_t i;
    for (i = 0; i < count; ++i) {
        int rc = fdc_write_byte(bytes[i]);
        if (rc != TX_OK)
            return rc;
    }
    return TX_OK;
}

static int fdc_sense_interrupt(uint8_t *st0, uint8_t *cylinder)
{
    uint8_t command = FDC_CMD_SENSE;
    uint8_t result[2];
    uint32_t i;
    int rc;

    rc = fdc_write_command(&command, 1);
    if (rc != TX_OK)
        return rc;
    for (i = 0; i < 2; ++i) {
        rc = fdc_read_byte(&result[i]);
        if (rc != TX_OK)
            return rc;
    }
    if (st0)
        *st0 = result[0];
    if (cylinder)
        *cylinder = result[1];
    return TX_OK;
}

static void fdc_dma_setup(uint32_t physical, uint32_t length, bool to_memory)
{
    uint8_t mode = to_memory ? 0x46u : 0x4Au;

    hal_io_outb(DMA_MASK, 0x06u);          /* mask channel 2 */
    hal_io_outb(DMA_CLEAR_FF, 0xFFu);
    hal_io_outb(DMA_CH2_ADDR, (uint8_t)(physical & 0xFFu));
    hal_io_outb(DMA_CH2_ADDR, (uint8_t)((physical >> 8) & 0xFFu));
    hal_io_outb(DMA_CH2_PAGE, (uint8_t)((physical >> 16) & 0xFFu));
    hal_io_outb(DMA_CLEAR_FF, 0xFFu);
    hal_io_outb(DMA_CH2_COUNT, (uint8_t)((length - 1u) & 0xFFu));
    hal_io_outb(DMA_CH2_COUNT, (uint8_t)(((length - 1u) >> 8) & 0xFFu));
    hal_io_outb(DMA_MODE, mode);
    hal_io_outb(DMA_MASK, 0x02u);          /* unmask channel 2 */
}

static void fdc_motor(bool on)
{
    /* DOR: bits 0..1 drive select, bit 2 not-reset, bit 3 DMA enable,
     * bits 4..7 motor enables (active high).  Drive A is selected and the
     * controller's DMA gate stays open. */
    uint8_t value = 0x0Cu;
    if (on)
        value |= 0x10u;                    /* motor A on */
    hal_io_outb(FDC_DOR, value);
}

static int fdc_reset(void)
{
    uint8_t st0;
    uint32_t i;
    int irc;
    int src = TX_OK;
    bool got_sense = false;
    uint8_t first_st0 = 0;

    fdc_irq_seen = false;
    hal_io_outb(FDC_DOR, 0x00u);           /* controller reset, motors off */
    fdc_delay_ms(2);
    hal_io_outb(FDC_DOR, 0x1Cu);           /* release reset, drive A, motor on */
    fdc_delay_ms(500);                     /* 1.44 MiB spin-up */

    /* A reset raises one IRQ6 followed by four SENSE INTERRUPT results,
     * one per drive.  Wait once, then drain the result phase. */
    irc = fdc_wait_irq(500u);
    for (i = 0; i < 4u; ++i) {
        src = fdc_sense_interrupt(&st0, NULL);
        if (src != TX_OK)
            break;
        if (!got_sense) {
            first_st0 = st0;
            got_sense = true;
        }
    }
    klog("fdc", "reset: irq=%d sense=%d st0=%02X MSR=%02X", irc, src,
         first_st0, hal_io_inb(FDC_MSR));
    fdc_irq_seen = false;

    hal_io_outb(FDC_DSR, 0x00u);           /* 500 kbit/s */
    hal_io_outb(FDC_CCR, 0x00u);

    {
        uint8_t specify[3] = { FDC_CMD_SPECIFY, 0xDFu, 0x02u };
        int rc = fdc_write_command(specify, 3);
        if (rc != TX_OK)
            return rc;
    }
    current_cylinder = -1;
    return TX_OK;
}

static int fdc_recalibrate(void)
{
    uint8_t command[2] = { FDC_CMD_RECAL, FDC_DRIVE_A };
    uint8_t st0;
    uint8_t cylinder;
    int rc;

    fdc_irq_seen = false;
    rc = fdc_write_command(command, 2);
    if (rc != TX_OK)
        return rc;
    rc = fdc_wait_irq(FDC_TIMEOUT_MS);
    if (rc != TX_OK)
        return rc;
    rc = fdc_sense_interrupt(&st0, &cylinder);
    if (rc != TX_OK)
        return rc;
    if ((st0 & 0xC0u) != 0u)
        return TX_ERR_IO;
    current_cylinder = 0;
    return TX_OK;
}

static int fdc_seek(uint8_t cylinder)
{
    uint8_t command[3];
    uint8_t st0;
    uint8_t result_cylinder;
    int rc;

    if (current_cylinder == (int)cylinder)
        return TX_OK;

    command[0] = FDC_CMD_SEEK;
    command[1] = FDC_DRIVE_A;
    command[2] = cylinder;
    fdc_irq_seen = false;
    rc = fdc_write_command(command, 3);
    if (rc != TX_OK)
        return rc;
    rc = fdc_wait_irq(FDC_TIMEOUT_MS);
    if (rc != TX_OK)
        return rc;
    rc = fdc_sense_interrupt(&st0, &result_cylinder);
    if (rc != TX_OK)
        return rc;
    if ((st0 & 0xC0u) != 0u || result_cylinder != cylinder)
        return TX_ERR_IO;
    current_cylinder = (int)cylinder;
    return TX_OK;
}

static void lba_to_chs(uint32_t lba, uint8_t *cylinder, uint8_t *head,
                       uint8_t *sector)
{
    uint32_t track = lba / FDC_SECTORS;
    *cylinder = (uint8_t)(track / FDC_HEADS);
    *head = (uint8_t)(track % FDC_HEADS);
    *sector = (uint8_t)(lba % FDC_SECTORS) + 1u;
}

static int fdc_transfer_sector(uint32_t lba, void *buffer, bool write)
{
    uint8_t cylinder;
    uint8_t head;
    uint8_t sector;
    uint8_t command[9];
    uint8_t result[7];
    uint32_t i;
    int rc;

    lba_to_chs(lba, &cylinder, &head, &sector);

    rc = fdc_seek(cylinder);
    if (rc != TX_OK)
        return rc;

    if (!write)
        kmemset(fdc_dma, 0, sizeof(fdc_dma));
    fdc_dma_setup((uint32_t)(uintptr_t)fdc_dma, sizeof(fdc_dma),
                  !write);

    command[0] = write ? FDC_CMD_WRITE : FDC_CMD_READ;
    command[1] = (uint8_t)((head << 2) | FDC_DRIVE_A);
    command[2] = cylinder;
    command[3] = head;
    command[4] = sector;
    command[5] = 2;                        /* 512-byte sectors */
    command[6] = FDC_SECTORS;              /* end of track */
    command[7] = 0x1Bu;                    /* gap length */
    command[8] = 0xFFu;                    /* data length */

    fdc_irq_seen = false;
    rc = fdc_write_command(command, sizeof(command));
    if (rc != TX_OK)
        return rc;
    rc = fdc_wait_irq(FDC_TIMEOUT_MS);
    if (rc != TX_OK)
        return rc;

    for (i = 0; i < sizeof(result); ++i) {
        rc = fdc_read_byte(&result[i]);
        if (rc != TX_OK)
            return rc;
    }
    if ((result[0] & 0xC0u) != 0u || result[1] != 0u || result[2] != 0u)
        return TX_ERR_IO;

    if (!write)
        kmemcpy(buffer, fdc_dma, sizeof(fdc_dma));
    return TX_OK;
}

static int fdc_transfer(uint32_t lba, uint32_t count, void *buffer, bool write)
{
    uint8_t *bytes = (uint8_t *)buffer;
    uint32_t sector;
    int rc = TX_OK;

    if (!fdc_ready)
        return TX_ERR_NODEV;
    if (!buffer)
        return TX_ERR_INVAL;
    if (count == 0)
        return TX_OK;
    if (lba >= FDC_MEDIA_SECTORS || count > FDC_MEDIA_SECTORS - lba)
        return TX_ERR_RANGE;

    for (sector = 0; sector < count; ++sector) {
        uint32_t attempt;
        int last = TX_ERR_IO;

        for (attempt = 0; attempt < 3u; ++attempt) {
            if (write)
                kmemcpy(fdc_dma, bytes + sector * 512u, 512u);
            last = fdc_transfer_sector(lba + sector,
                                       bytes + sector * 512u, write);
            if (last == TX_OK)
                break;
            (void)fdc_recalibrate();
        }
        if (last != TX_OK) {
            rc = last;
            break;
        }
    }
    return rc;
}

static tx_status_t fdc_read_sectors(hal_block_device_t *block, uint32_t lba,
                                    uint32_t count, void *buffer)
{
    TX_UNUSED_VAR(block);
    return fdc_transfer(lba, count, buffer, false);
}

static tx_status_t fdc_write_sectors(hal_block_device_t *block, uint32_t lba,
                                     uint32_t count, const void *buffer)
{
    TX_UNUSED_VAR(block);
    return fdc_transfer(lba, count, (void *)buffer, true);
}

int fdc_init(void)
{
    int rc;
    bool was_enabled = hal_interrupts_enabled();

    fdc_ready = false;
    if (hal_irq_register(6, fdc_irq_handler) != TX_OK) {
        klog("fdc", "IRQ6 is unavailable");
        return TX_ERR_BUSY;
    }

    if (!was_enabled)
        hal_irq_enable();

    fdc_motor(true);
    fdc_delay_ms(350);                     /* motor spin-up */

    rc = fdc_reset();
    if (rc == TX_OK)
        rc = fdc_recalibrate();
    if (rc == TX_OK) {
        uint8_t id[512];
        /* fdc_transfer() refuses to run until the device is marked ready;
         * the media probe happens before registration, so open the gate
         * just for this read and close it again if the probe fails. */
        fdc_ready = true;
        /* A readable sector proves that media and DMA are working.  Do not
         * require 0x55AA: blank or non-bootable data floppies are valid. */
        rc = fdc_transfer(0, 1, id, false);
        if (rc != TX_OK)
            fdc_ready = false;
    }
    if (rc != TX_OK) {
        fdc_motor(false);
        hal_irq_unregister(6);
        klog("fdc", "no 1.44 MiB floppy in A: (%s)", tx_strerror(rc));
        if (!was_enabled)
            hal_irq_disable();
        return rc;
    }

    kmemset(&fdc_block, 0, sizeof(fdc_block));
    kstrcpy(fdc_block.name, "FDD0");
    fdc_block.sector_count = FDC_MEDIA_SECTORS;
    fdc_block.sector_size = HAL_BLOCK_SECTOR_SIZE;
    fdc_block.read_only = false;
    fdc_block.removable = true;
    fdc_block.read_sectors = fdc_read_sectors;
    fdc_block.write_sectors = fdc_write_sectors;
    fdc_block.private_data = &fdc_block;

    rc = hal_block_register(&fdc_block);
    if (rc != TX_OK) {
        fdc_motor(false);
        hal_irq_unregister(6);
        return rc;
    }
    fdc_ready = true;
    klog("fdc", "A: 1.44 MiB, %u sectors, 18 spt, 2 heads",
         FDC_MEDIA_SECTORS);
    return TX_OK;
}

uint32_t fdc_device_count(void)
{
    return fdc_ready ? 1u : 0u;
}
