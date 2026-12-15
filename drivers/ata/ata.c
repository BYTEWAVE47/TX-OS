/*
 * TX/OS - drivers/ata/ata.c
 * Programmed-I/O ATA/ATAPI detection and LBA28/LBA48 sector access.
 *
 * The driver polls instead of using IRQ14/15 so it works before interrupt
 * setup and on odd chipsets.  One sector is transferred per command; that
 * is slower than multi-sector PIO but much easier to validate and keeps
 * the driver's buffer requirements at 512 bytes.
 */
#include "drivers/ata/ata.h"
#include "hal/block/block.h"
#include "hal/cpu/cpu.h"
#include "error.h"
#include "kstring.h"
#include "kprintf.h"

#define ATA_PRIMARY_IO      0x1F0u
#define ATA_PRIMARY_CTRL    0x3F6u
#define ATA_SECONDARY_IO    0x170u
#define ATA_SECONDARY_CTRL  0x376u

#define ATA_REG_DATA        0u
#define ATA_REG_ERROR       1u
#define ATA_REG_SECCOUNT    2u
#define ATA_REG_LBA0        3u
#define ATA_REG_LBA1        4u
#define ATA_REG_LBA2        5u
#define ATA_REG_DRIVE       6u
#define ATA_REG_STATUS      7u
#define ATA_REG_COMMAND     7u

#define ATA_STATUS_ERR      0x01u
#define ATA_STATUS_DRQ      0x08u
#define ATA_STATUS_DF       0x20u
#define ATA_STATUS_BSY      0x80u

#define ATA_CMD_READ        0x20u
#define ATA_CMD_WRITE       0x30u
#define ATA_CMD_FLUSH       0xE7u
#define ATA_CMD_IDENTIFY    0xECu
#define ATA_CMD_READ48      0x24u
#define ATA_CMD_WRITE48     0x34u

typedef struct ata_device {
    hal_block_device_t block;
    uint16_t io_base;
    uint16_t ctrl_base;
    uint8_t  drive;              /* 0 master, 1 slave */
    bool     lba48;
    bool     present;
} ata_device_t;

static ata_device_t ata_devices[4];
static uint32_t ata_count;

static void ata_delay_400ns(uint16_t ctrl_base)
{
    (void)hal_io_inb(ctrl_base);
    (void)hal_io_inb(ctrl_base);
    (void)hal_io_inb(ctrl_base);
    (void)hal_io_inb(ctrl_base);
}

static int ata_wait_ready(uint16_t io_base, bool need_drq)
{
    uint32_t spins;
    uint32_t zero_reads = 0;

    for (spins = 0; spins < 1000000u; ++spins) {
        uint8_t status = hal_io_inb(io_base + ATA_REG_STATUS);
        if (status == 0) {
            /* A present drive can briefly return 0 while the emulated
             * controller switches banks, especially at high cycle counts.
             * Only treat a sustained zero as "no device".  The bound is
             * deliberately loose: absent drives still fail quickly, while
             * a real controller gets several milliseconds to respond. */
            if (++zero_reads > 200000u)
                return TX_ERR_NODEV;
            hal_io_wait();
            continue;
        }
        zero_reads = 0;
        if ((status & ATA_STATUS_BSY) == 0) {
            if (status & (ATA_STATUS_ERR | ATA_STATUS_DF))
                return TX_ERR_IO;
            if (!need_drq || (status & ATA_STATUS_DRQ))
                return TX_OK;
        }
        hal_io_wait();
    }
    return TX_ERR_TIMEOUT;
}

/* Wait only for BSY to clear.  A zero status is fine here: the currently
 * selected device may be the empty slave left over from probing, and the
 * caller is about to switch the DRIVE register to the real target. */
static void ata_wait_not_busy(uint16_t io_base)
{
    uint32_t spins;
    for (spins = 0; spins < 1000000u; ++spins) {
        uint8_t status = hal_io_inb(io_base + ATA_REG_STATUS);
        if (status == 0 || (status & ATA_STATUS_BSY) == 0)
            return;
        hal_io_wait();
    }
}

static int ata_select(ata_device_t *dev, uint32_t lba)
{
    uint8_t select;

    /* Never write DRIVE while the selected device reports BSY.  Do not
     * demand a non-zero status first: after probing an absent slave the
     * channel legitimately reads 00 until DRIVE selects the master. */
    ata_wait_not_busy(dev->io_base);

    if (dev->lba48)
        select = (uint8_t)(0x40u | (dev->drive ? 0x10u : 0));
    else
        select = (uint8_t)(0xE0u | (dev->drive ? 0x10u : 0) |
                           ((lba >> 24) & 0x0Fu));
    hal_io_outb(dev->io_base + ATA_REG_DRIVE, select);
    ata_delay_400ns(dev->ctrl_base);
    return ata_wait_ready(dev->io_base, false);
}

static int ata_identify(ata_device_t *dev)
{
    uint16_t identify[256];
    uint8_t status;
    uint32_t sectors;
    uint32_t lba48_sectors = 0;
    bool lba48 = false;
    char model[41];
    int i;
    uint32_t idx;

    hal_io_outb(dev->ctrl_base, 0);      /* disable device IRQ */
    hal_io_outb(dev->io_base + ATA_REG_DRIVE,
                (uint8_t)(0xA0u | (dev->drive ? 0x10u : 0)));
    ata_delay_400ns(dev->ctrl_base);

    hal_io_outb(dev->io_base + ATA_REG_SECCOUNT, 0);
    hal_io_outb(dev->io_base + ATA_REG_LBA0, 0);
    hal_io_outb(dev->io_base + ATA_REG_LBA1, 0);
    hal_io_outb(dev->io_base + ATA_REG_LBA2, 0);
    hal_io_outb(dev->io_base + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);
    ata_delay_400ns(dev->ctrl_base);

    status = hal_io_inb(dev->io_base + ATA_REG_STATUS);
    if (status == 0)
        return TX_ERR_NODEV;
    if (ata_wait_ready(dev->io_base, false) != TX_OK)
        return TX_ERR_NODEV;
    if (ata_wait_ready(dev->io_base, true) != TX_OK)
        return TX_ERR_UNSUPPORTED;      /* likely ATAPI */

    hal_io_insw(dev->io_base + ATA_REG_DATA, identify, 256);

    /* Let the drive finish the command before selecting it again. */
    (void)ata_wait_ready(dev->io_base, false);

    if (identify[0] & 0x8000u)          /* ATAPI general configuration */
        return TX_ERR_UNSUPPORTED;

    if ((identify[49] & 0x0200u) != 0)  /* LBA supported */
        lba48 = (identify[83] & 0x0400u) != 0;

    sectors = (uint32_t)identify[60] | ((uint32_t)identify[61] << 16);
    if (lba48) {
        lba48_sectors = (uint32_t)identify[100] |
                        ((uint32_t)identify[101] << 16);
        if (identify[102] != 0 || identify[103] != 0)
            lba48_sectors = 0xFFFFFFFFu;
        else if (lba48_sectors == 0)
            lba48_sectors = sectors;

        /* LBA28 addresses the first 128 GiB.  Use it for smaller disks:
         * the commands are shorter and some controllers, including
         * emulated ones, advertise LBA48 but mishandle its command set. */
        if (lba48_sectors > 0x0FFFFFFFu) {
            sectors = lba48_sectors;
        } else {
            lba48 = false;
            if (sectors == 0)
                sectors = lba48_sectors;
        }
    } else if (sectors > 0x0FFFFFFFu) {
        sectors = 0x0FFFFFFFu;
    }

    if (sectors == 0)
        return TX_ERR_NODEV;

    for (i = 0; i < 20; ++i) {
        uint16_t w = identify[27 + i];
        model[i * 2] = (char)(w >> 8);
        model[i * 2 + 1] = (char)(w & 0xFF);
    }
    model[40] = 0;
    /* Trim trailing spaces. */
    idx = kstrlen(model);
    while (idx > 0 && (model[idx - 1] == ' ' || model[idx - 1] == 0))
        model[--idx] = 0;

    dev->lba48 = lba48;
    dev->present = true;
    dev->block.sector_count = sectors;
    dev->block.sector_size = HAL_BLOCK_SECTOR_SIZE;
    dev->block.read_only = false;
    dev->block.removable = false;
    dev->block.private_data = dev;

    klog("ata", "%s: %u sectors, %s",
         dev->block.name, sectors, lba48 ? "LBA48" : "LBA28");
    if (model[0])
        klog("ata", "  model: %s", model);
    return TX_OK;
}

static tx_status_t ata_transfer(ata_device_t *dev, uint32_t lba,
                                uint32_t count, void *buffer, bool write)
{
    uint32_t sector;
    uint8_t *bytes = (uint8_t *)buffer;

    if (!dev || !dev->present || !buffer)
        return TX_ERR_INVAL;
    if (count == 0)
        return TX_OK;
    if (lba >= dev->block.sector_count ||
        count > dev->block.sector_count - lba)
        return TX_ERR_RANGE;

    for (sector = 0; sector < count; ++sector) {
        uint32_t current = lba + sector;
        int rc;

        rc = ata_select(dev, current);
        if (rc != TX_OK) {
            klog("ata", "%s: LBA %u select failed (%s), status %02X",
                 dev->block.name, current, tx_strerror(rc),
                 hal_io_inb(dev->io_base + ATA_REG_STATUS));
            return rc;
        }

        if (!dev->lba48) {
            hal_io_outb(dev->io_base + ATA_REG_SECCOUNT, 1);
            hal_io_outb(dev->io_base + ATA_REG_LBA0,
                        (uint8_t)(current & 0xFF));
            hal_io_outb(dev->io_base + ATA_REG_LBA1,
                        (uint8_t)((current >> 8) & 0xFF));
            hal_io_outb(dev->io_base + ATA_REG_LBA2,
                        (uint8_t)((current >> 16) & 0xFF));
        } else {
            hal_io_outb(dev->io_base + ATA_REG_SECCOUNT, 0);
            hal_io_outb(dev->io_base + ATA_REG_LBA0,
                        (uint8_t)((current >> 24) & 0xFF));
            hal_io_outb(dev->io_base + ATA_REG_LBA1, 0);
            hal_io_outb(dev->io_base + ATA_REG_LBA2, 0);

            hal_io_outb(dev->io_base + ATA_REG_SECCOUNT, 1);
            hal_io_outb(dev->io_base + ATA_REG_LBA0,
                        (uint8_t)(current & 0xFF));
            hal_io_outb(dev->io_base + ATA_REG_LBA1,
                        (uint8_t)((current >> 8) & 0xFF));
            hal_io_outb(dev->io_base + ATA_REG_LBA2,
                        (uint8_t)((current >> 16) & 0xFF));
        }

        if (write)
            hal_io_outb(dev->io_base + ATA_REG_COMMAND,
                        dev->lba48 ? ATA_CMD_WRITE48 : ATA_CMD_WRITE);
        else
            hal_io_outb(dev->io_base + ATA_REG_COMMAND,
                        dev->lba48 ? ATA_CMD_READ48 : ATA_CMD_READ);
        ata_delay_400ns(dev->ctrl_base);

        rc = ata_wait_ready(dev->io_base, true);
        if (rc != TX_OK) {
            klog("ata", "%s: LBA %u %s failed (%s), status %02X error %02X",
                 dev->block.name, current, write ? "write" : "read",
                 dev->lba48 ? "LBA48" : "LBA28",
                 hal_io_inb(dev->io_base + ATA_REG_STATUS),
                 hal_io_inb(dev->io_base + ATA_REG_ERROR));
            return rc;
        }

        if (write)
            hal_io_outsw(dev->io_base + ATA_REG_DATA, bytes, 256);
        else
            hal_io_insw(dev->io_base + ATA_REG_DATA, bytes, 256);

        if (write) {
            hal_io_outb(dev->io_base + ATA_REG_COMMAND, ATA_CMD_FLUSH);
            ata_delay_400ns(dev->ctrl_base);
            rc = ata_wait_ready(dev->io_base, false);
            if (rc != TX_OK)
                return rc;
        }
        bytes += HAL_BLOCK_SECTOR_SIZE;
    }
    return TX_OK;
}

static tx_status_t ata_read_sectors(hal_block_device_t *block, uint32_t lba,
                                    uint32_t count, void *buffer)
{
    return ata_transfer((ata_device_t *)block->private_data,
                        lba, count, buffer, false);
}

static tx_status_t ata_write_sectors(hal_block_device_t *block, uint32_t lba,
                                     uint32_t count, const void *buffer)
{
    return ata_transfer((ata_device_t *)block->private_data,
                        lba, count, (void *)buffer, true);
}

static void prepare_device(ata_device_t *dev, uint16_t io, uint16_t ctrl,
                           uint8_t drive, const char *name)
{
    kmemset(dev, 0, sizeof(*dev));
    dev->io_base = io;
    dev->ctrl_base = ctrl;
    dev->drive = drive;
    dev->block.sector_size = HAL_BLOCK_SECTOR_SIZE;
    kstrncpy(dev->block.name, name, sizeof(dev->block.name) - 1);
    dev->block.name[sizeof(dev->block.name) - 1] = 0;
    dev->block.read_sectors = ata_read_sectors;
    dev->block.write_sectors = ata_write_sectors;
}

int ata_init(void)
{
    static const struct {
        uint16_t io;
        uint16_t ctrl;
        const char *name_master;
        const char *name_slave;
    } channels[2] = {
        { ATA_PRIMARY_IO, ATA_PRIMARY_CTRL, "ATA0M", "ATA0S" },
        { ATA_SECONDARY_IO, ATA_SECONDARY_CTRL, "ATA1M", "ATA1S" }
    };
    uint32_t c, d;
    int registered = 0;

    ata_count = 0;
    kmemset(ata_devices, 0, sizeof(ata_devices));

    for (c = 0; c < 2; ++c) {
        for (d = 0; d < 2; ++d) {
            ata_device_t *dev;
            if (ata_count >= TX_ARRAY_SIZE(ata_devices))
                break;
            dev = &ata_devices[ata_count];
            prepare_device(dev, channels[c].io, channels[c].ctrl,
                           (uint8_t)d, d == 0 ?
                           channels[c].name_master : channels[c].name_slave);
            if (ata_identify(dev) != TX_OK)
                continue;
            if (hal_block_register(&dev->block) == TX_OK)
                ++registered;
            ++ata_count;
        }
    }

    if (registered == 0)
        return TX_ERR_NODEV;
    return TX_OK;
}

uint32_t ata_device_count(void)
{
    return ata_count;
}
