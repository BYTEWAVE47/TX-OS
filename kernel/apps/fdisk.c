/*
 * TX/OS - kernel/apps/fdisk.c
 * Interactive fixed-disk partition editor.
 *
 * FDISK edits the four primary entries in an MBR.  Changes are held in
 * memory until the user chooses Write, so a mistake can be abandoned with
 * Exit.  Bytes 0..445 (boot code) and 510..511 (signature) are preserved.
 *
 * A FAT12/16/32 "superfloppy" (a BPB at sector 0 and no partition table)
 * is shown but never modified: rewriting its sector 0 would destroy the
 * volume.  The utility only understands primary partitions; extended
 * partitions are displayed with their type but not traversed.
 */
#include "kernel/apps/fdisk.h"
#include "kernel/fs/fs.h"
#include "kernel/shell/shell_internal.h"
#include "hal/block/block.h"
#include "hal/console/console.h"
#include "config.h"
#include "error.h"
#include "kstring.h"
#include "kprintf.h"

#define FDISK_PARTS        4u
#define FDISK_ENTRY_OFFSET 446u
#define FDISK_ENTRY_SIZE   16u
#define FDISK_MIN_START    2048u
#define FDISK_ALIGN        2048u
#define FDISK_HEADS        255u
#define FDISK_SPT          63u

typedef struct fdisk_part {
    uint8_t  boot;
    uint8_t  type;
    uint32_t start;
    uint32_t count;
} fdisk_part_t;

typedef struct fdisk_state {
    hal_block_device_t *device;
    uint32_t disk_index;
    uint8_t  sector0[512];
    fdisk_part_t parts[FDISK_PARTS];
    bool     superfloppy;
    bool     editable;
    bool     dirty;
} fdisk_state_t;

static uint32_t read_u32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void write_u32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value & 0xFFu);
    p[1] = (uint8_t)((value >> 8) & 0xFFu);
    p[2] = (uint8_t)((value >> 16) & 0xFFu);
    p[3] = (uint8_t)((value >> 24) & 0xFFu);
}

static uint32_t align_up(uint32_t value, uint32_t alignment)
{
    uint32_t rem = value % alignment;
    return rem ? value + (alignment - rem) : value;
}

static bool is_power_of_two(uint32_t value)
{
    return value != 0u && (value & (value - 1u)) == 0u;
}

static const char *partition_type_name(uint8_t type)
{
    switch (type) {
    case 0x00: return "empty";
    case 0x01: return "FAT12";
    case 0x04: return "FAT16 <32M";
    case 0x05: return "extended";
    case 0x06: return "FAT16";
    case 0x07: return "NTFS/HPFS";
    case 0x0B: return "FAT32 CHS";
    case 0x0C: return "FAT32 LBA";
    case 0x0E: return "FAT16 LBA";
    case 0x0F: return "extended LBA";
    case 0x11: return "hidden FAT12";
    case 0x12: return "OEM recovery";
    case 0x14: return "hidden FAT16";
    case 0x16: return "hidden FAT16";
    case 0x1B: return "hidden FAT32";
    case 0x1C: return "hidden FAT32";
    case 0x1E: return "hidden FAT16";
    case 0x82: return "Linux swap";
    case 0x83: return "Linux";
    case 0x8E: return "Linux LVM";
    case 0xEE: return "GPT protective";
    default:   return "unknown";
    }
}

static void format_capacity(uint32_t sectors, char *out, size_t size)
{
    if (sectors >= 2048u)
        ksnprintf(out, size, "%u MiB", sectors / 2048u);
    else
        ksnprintf(out, size, "%u KiB", (sectors + 1u) / 2u);
}

/* Comma-separated list of mounted drive letters backed by this device,
 * e.g. "C:" or "A:, C:".  FDISK's disk list uses this so a user who knows
 * the drive letter does not have to guess the block-device index. */
static void format_drive_letters(const hal_block_device_t *device,
                                 char *out, size_t size)
{
    uint32_t i;
    size_t used = 0;

    if (!out || size == 0)
        return;
    out[0] = 0;
    for (i = 0; i < FS_MAX_DRIVES; ++i) {
        hal_block_device_t *mapped = NULL;
        uint32_t lba = 0;
        if (!fs_drive_mounted((uint8_t)i))
            continue;
        if (fs_drive_device((uint8_t)i, &mapped, &lba) != TX_OK)
            continue;
        if (mapped != device)
            continue;
        if (used + 4u >= size)
            break;
        if (used != 0) {
            out[used++] = ',';
            out[used++] = ' ';
        }
        out[used++] = (char)('A' + i);
        out[used++] = ':';
        out[used] = 0;
    }
    if (used == 0)
        ksnprintf(out, size, "-");
}

static void encode_chs(uint8_t out[3], uint32_t lba)
{
    uint32_t track = FDISK_HEADS * FDISK_SPT;
    uint32_t cylinder = lba / track;
    uint32_t remainder = lba % track;
    uint32_t head = remainder / FDISK_SPT;
    uint32_t sector = remainder % FDISK_SPT + 1u;

    if (cylinder > 1023u) {
        out[0] = 0xFE;
        out[1] = 0xFF;
        out[2] = 0xFF;
        return;
    }
    out[0] = (uint8_t)head;
    out[1] = (uint8_t)(((cylinder >> 2) & 0xC0u) | (sector & 0x3Fu));
    out[2] = (uint8_t)(cylinder & 0xFFu);
}

static bool prompt_yes_no(const char *prompt)
{
    char line[32];
    int length;

    kprintf("%s", prompt);
    length = shell_read_line(line, sizeof(line));
    if (length <= 0)
        return false;
    kstrtrim(line);
    return line[0] == 'Y' || line[0] == 'y';
}

static bool prompt_number(const char *prompt, uint32_t *value)
{
    char line[48];
    int length;

    kprintf("%s", prompt);
    length = shell_read_line(line, sizeof(line));
    if (length <= 0)
        return false;
    return kparse_u32(kstrtrim(line), value);
}

static bool prompt_hex(const char *prompt, uint32_t *value)
{
    char line[48];
    int length;

    kprintf("%s", prompt);
    length = shell_read_line(line, sizeof(line));
    if (length <= 0)
        return false;
    return kparse_hex32(kstrtrim(line), value);
}

static void fdisk_pause(void)
{
    char line[8];
    kprintf("\r\nPress Enter to continue...");
    (void)shell_read_line(line, sizeof(line));
    kprintf("\r\n");
}

static void parse_partitions(fdisk_state_t *state)
{
    uint32_t i;

    kmemset(state->parts, 0, sizeof(state->parts));
    for (i = 0; i < FDISK_PARTS; ++i) {
        const uint8_t *entry = state->sector0 + FDISK_ENTRY_OFFSET +
                               i * FDISK_ENTRY_SIZE;
        state->parts[i].boot = entry[0];
        state->parts[i].type = entry[4];
        state->parts[i].start = read_u32(entry + 8);
        state->parts[i].count = read_u32(entry + 12);
    }
}

static int fdisk_load(fdisk_state_t *state, uint32_t index)
{
    hal_block_device_t *device = hal_block_get(index);
    uint32_t bytes_per_sector;
    uint32_t spc;

    if (!device)
        return TX_ERR_NODEV;
    kmemset(state, 0, sizeof(*state));
    state->device = device;
    state->disk_index = index;

    {
        tx_status_t rc = hal_block_read(device, 0, 1, state->sector0);
        if (rc != TX_OK)
            return rc;
    }

    bytes_per_sector = (uint32_t)state->sector0[11] |
                       ((uint32_t)state->sector0[12] << 8);
    spc = state->sector0[13];
    state->superfloppy = (state->sector0[0] == 0xEBu ||
                          state->sector0[0] == 0xE9u) &&
                         bytes_per_sector == 512u &&
                         is_power_of_two(spc);
    state->editable = !state->superfloppy;
    state->dirty = false;
    parse_partitions(state);
    return TX_OK;
}

static void rebuild_mbr(fdisk_state_t *state)
{
    uint32_t i;

    for (i = 0; i < FDISK_PARTS; ++i) {
        uint8_t *entry = state->sector0 + FDISK_ENTRY_OFFSET +
                         i * FDISK_ENTRY_SIZE;
        const fdisk_part_t *part = &state->parts[i];

        kmemset(entry, 0, FDISK_ENTRY_SIZE);
        if (part->count == 0 || part->start == 0)
            continue;
        entry[0] = (part->boot & 0x80u) ? 0x80u : 0x00u;
        entry[4] = part->type;
        encode_chs(entry + 1, part->start);
        encode_chs(entry + 5, part->start + part->count - 1u);
        write_u32(entry + 8, part->start);
        write_u32(entry + 12, part->count);
    }
    state->sector0[510] = 0x55;
    state->sector0[511] = 0xAA;
}

static void fdisk_draw(const fdisk_state_t *state)
{
    const hal_block_device_t *device = state->device;
    char capacity[32];
    char drives[64];
    uint32_t i;

    format_drive_letters(device, drives, sizeof(drives));
    hal_console_clear();
    kprintf("TX/OS FDISK " TXOS_VERSION " - Fixed Disk Setup\r\n");
    kprintf("====================================================\r\n");
    format_capacity(device->sector_count, capacity, sizeof(capacity));
    kprintf("Disk %u: ", state->disk_index);
    shell_put_padded(device->name, 8, true);
    kprintf("%u sectors  ", device->sector_count);
    shell_put_padded(capacity, 10, true);
    kprintf("%s\r\n", device->removable ? "removable" : "fixed");
    kprintf("Drive:  %s", drives);
    if (!drives[0] || drives[0] == '-')
        kprintf("  (not mounted)");
    kprintf("\r\n");
    if (state->superfloppy) {
        kprintf("This disk is a FAT superfloppy; its BPB would be damaged "
                "by an MBR.\r\nView only.\r\n");
    } else {
        kprintf("\r\n");
        kprintf("Part  Act  Type  Name              Start LBA       Size\r\n");
        for (i = 0; i < FDISK_PARTS; ++i) {
            const fdisk_part_t *part = &state->parts[i];
            char size[32];
            if (part->count == 0 || part->start == 0) {
                kprintf("  %u     -    --   unused\r\n", i + 1u);
                continue;
            }
            format_capacity(part->count, size, sizeof(size));
            kprintf("  %u    %s   %02X    ", i + 1u,
                    (part->boot & 0x80u) ? "yes" : " - ",
                    part->type);
            shell_put_padded(partition_type_name(part->type), 16, true);
            kprintf("%10u  ", part->start);
            shell_put_padded(size, 10, true);
            kprintf("\r\n");
        }
    }
    kprintf("\r\n");
    kprintf("1 Create   2 Delete   3 Activate   4 Change type\r\n");
    kprintf("5 Write    6 Select disk   0 Exit%s\r\n",
            state->dirty ? "   * unsaved changes *" : "");
    kprintf("\r\nChoice: ");
}

static int fdisk_create(fdisk_state_t *state)
{
    uint32_t size_mib;
    uint32_t type;
    uint32_t count;
    uint32_t start = FDISK_MIN_START;
    uint32_t slot;
    uint32_t max_mib;
    uint32_t i;
    char line[16];
    int length;

    if (!state->editable) {
        kprintf("\r\nThis disk cannot be partitioned.\r\n");
        return TX_ERR_UNSUPPORTED;
    }
    if (state->device->sector_count <= FDISK_MIN_START + FDISK_ALIGN) {
        kprintf("\r\nDisk is too small for a partition.\r\n");
        return TX_ERR_RANGE;
    }
    max_mib = (state->device->sector_count - FDISK_MIN_START) / 2048u;
    kprintf("\r\nCreate partition\r\n");
    kprintf("Size in MiB (1..%u): ", max_mib);
    length = shell_read_line(line, sizeof(line));
    if (length <= 0)
        return TX_ERR_CANCEL;
    if (!kparse_u32(kstrtrim(line), &size_mib) || size_mib == 0u ||
        size_mib > max_mib) {
        kprintf("Invalid size.\r\n");
        return TX_ERR_INVAL;
    }
    count = size_mib * 2048u;
    if (count == 0u || count > state->device->sector_count - FDISK_MIN_START) {
        kprintf("Invalid size.\r\n");
        return TX_ERR_RANGE;
    }

    if (size_mib >= 64u)
        type = 0x0Cu;                  /* FAT32 LBA */
    else if (size_mib >= 2u)
        type = 0x06u;                  /* FAT16 */
    else
        type = 0x01u;                  /* FAT12 */

    kprintf("Type hex (Enter = %02X): ", type);
    length = shell_read_line(line, sizeof(line));
    if (length < 0)
        return TX_ERR_CANCEL;
    if (length > 0) {
        kstrtrim(line);
        if (line[0]) {
            if (!kparse_hex32(line, &type) || type > 0xFFu) {
                kprintf("Invalid type.\r\n");
                return TX_ERR_INVAL;
            }
        }
    }

    for (;;) {
        bool moved = false;
        for (i = 0; i < FDISK_PARTS; ++i) {
            const fdisk_part_t *part = &state->parts[i];
            uint32_t end;
            if (part->count == 0 || part->start == 0)
                continue;
            end = part->start + part->count;
            if (start < end && start + count > part->start) {
                start = align_up(end, FDISK_ALIGN);
                moved = true;
            }
        }
        if (!moved)
            break;
    }
    if (start >= state->device->sector_count ||
        count > state->device->sector_count - start) {
        kprintf("No free space for %u MiB.\r\n", size_mib);
        return TX_ERR_FULL;
    }

    for (slot = 0; slot < FDISK_PARTS; ++slot) {
        if (state->parts[slot].count == 0)
            break;
    }
    if (slot == FDISK_PARTS) {
        kprintf("All four primary partitions are in use.\r\n");
        return TX_ERR_FULL;
    }

    state->parts[slot].boot = 0;
    state->parts[slot].type = (uint8_t)type;
    state->parts[slot].start = start;
    state->parts[slot].count = count;
    state->dirty = true;
    kprintf("Partition %u created: type %02X, LBA %u..%u (%u MiB).\r\n",
            slot + 1u, type, start, start + count - 1u, size_mib);
    return TX_OK;
}

static int fdisk_delete(fdisk_state_t *state)
{
    uint32_t number;

    if (!state->editable) {
        kprintf("\r\nThis disk cannot be partitioned.\r\n");
        return TX_ERR_UNSUPPORTED;
    }
    if (!prompt_number("\r\nPartition to delete (1-4): ", &number) ||
        number < 1u || number > FDISK_PARTS) {
        kprintf("Invalid partition.\r\n");
        return TX_ERR_INVAL;
    }
    if (state->parts[number - 1u].count == 0) {
        kprintf("Partition %u is empty.\r\n", number);
        return TX_ERR_NOENT;
    }
    if (!prompt_yes_no("Delete it? Data on the partition is not erased, "
                       "but it will be unreachable (Y/N): "))
        return TX_ERR_CANCEL;
    kmemset(&state->parts[number - 1u], 0, sizeof(fdisk_part_t));
    state->dirty = true;
    kprintf("Partition %u deleted from the in-memory table.\r\n", number);
    return TX_OK;
}

static int fdisk_activate(fdisk_state_t *state)
{
    uint32_t number;
    uint32_t i;

    if (!state->editable) {
        kprintf("\r\nThis disk cannot be partitioned.\r\n");
        return TX_ERR_UNSUPPORTED;
    }
    if (!prompt_number("\r\nPartition to activate (1-4, 0 = none): ", &number) ||
        number > FDISK_PARTS) {
        kprintf("Invalid partition.\r\n");
        return TX_ERR_INVAL;
    }
    if (number != 0u && state->parts[number - 1u].count == 0) {
        kprintf("Partition %u is empty.\r\n", number);
        return TX_ERR_NOENT;
    }
    for (i = 0; i < FDISK_PARTS; ++i)
        state->parts[i].boot = 0;
    if (number != 0u)
        state->parts[number - 1u].boot = 0x80u;
    state->dirty = true;
    if (number == 0u)
        kprintf("No partition is active now.\r\n");
    else
        kprintf("Partition %u is active.\r\n", number);
    return TX_OK;
}

static int fdisk_change_type(fdisk_state_t *state)
{
    uint32_t number;
    uint32_t type;

    if (!state->editable) {
        kprintf("\r\nThis disk cannot be partitioned.\r\n");
        return TX_ERR_UNSUPPORTED;
    }
    if (!prompt_number("\r\nPartition to change (1-4): ", &number) ||
        number < 1u || number > FDISK_PARTS) {
        kprintf("Invalid partition.\r\n");
        return TX_ERR_INVAL;
    }
    if (state->parts[number - 1u].count == 0) {
        kprintf("Partition %u is empty.\r\n", number);
        return TX_ERR_NOENT;
    }
    if (!prompt_hex("New type in hex (e.g. 0C): ", &type) || type > 0xFFu) {
        kprintf("Invalid type.\r\n");
        return TX_ERR_INVAL;
    }
    state->parts[number - 1u].type = (uint8_t)type;
    state->dirty = true;
    kprintf("Partition %u type is now %02X (%s).\r\n", number, type,
            partition_type_name((uint8_t)type));
    return TX_OK;
}

static int fdisk_write(fdisk_state_t *state)
{
    tx_status_t rc;

    if (!state->editable) {
        kprintf("\r\nThis disk cannot be partitioned.\r\n");
        return TX_ERR_UNSUPPORTED;
    }
    if (!state->dirty) {
        kprintf("\r\nNo changes to write.\r\n");
        return TX_OK;
    }
    if (!prompt_yes_no("Write the partition table to disk (Y/N): "))
        return TX_ERR_CANCEL;

    rebuild_mbr(state);
    rc = hal_block_write(state->device, 0, 1, state->sector0);
    if (rc != TX_OK) {
        kprintf("Write failed: %s\r\n", tx_strerror(rc));
        return rc;
    }
    state->dirty = false;
    kprintf("Partition table written. Reboot to use the new layout.\r\n");
    return TX_OK;
}

static void fdisk_list_disks(void)
{
    uint32_t i;
    uint32_t count = hal_block_count();

    kprintf("\r\nDisks:\r\n");
    for (i = 0; i < count; ++i) {
        const hal_block_device_t *dev = hal_block_get(i);
        char capacity[32];
        char drives[64];
        if (!dev)
            continue;
        format_capacity(dev->sector_count, capacity, sizeof(capacity));
        format_drive_letters(dev, drives, sizeof(drives));
        kprintf("  %u  ", i);
        shell_put_padded(dev->name, 8, true);
        kprintf("%10u sectors  ", dev->sector_count);
        shell_put_padded(capacity, 10, true);
        shell_put_padded(drives, 8, true);
        kprintf("%s\r\n", dev->removable ? "removable" : "fixed");
    }
}

static int fdisk_select(fdisk_state_t *state)
{
    uint32_t index;

    fdisk_list_disks();
    if (!prompt_number("Disk number: ", &index) ||
        index >= hal_block_count()) {
        kprintf("Invalid disk.\r\n");
        return TX_ERR_INVAL;
    }
    {
        int rc = fdisk_load(state, index);
        if (rc != TX_OK)
            kprintf("Cannot read disk %u: %s\r\n", index, tx_strerror(rc));
        return rc;
    }
}

static uint32_t fdisk_default_disk(void)
{
    uint32_t i;
    uint32_t count = hal_block_count();

    /* Prefer a fixed disk with an MBR; fall back to the first disk. */
    for (i = 0; i < count; ++i) {
        hal_block_device_t *dev = hal_block_get(i);
        uint8_t sector[512];
        if (!dev || dev->removable)
            continue;
        if (hal_block_read(dev, 0, 1, sector) != TX_OK)
            continue;
        if (sector[510] == 0x55u && sector[511] == 0xAAu)
            return i;
    }
    for (i = 0; i < count; ++i) {
        hal_block_device_t *dev = hal_block_get(i);
        if (dev && !dev->removable)
            return i;
    }
    return 0;
}

void fdisk_print_help(void)
{
    kprintf("FDISK [disk|drive:]  - fixed-disk partition editor\r\n");
    kprintf("  Examples: FDISK   FDISK 0   FDISK C:\r\n");
    kprintf("  Disk numbers are 0-based block-device indexes (see MEM).\r\n");
    kprintf("  1 Create   add a primary partition from free space\r\n");
    kprintf("  2 Delete   remove a partition table entry (data is not erased)\r\n");
    kprintf("  3 Activate mark one partition bootable\r\n");
    kprintf("  4 Type     change the partition type byte\r\n");
    kprintf("  5 Write    commit the in-memory table to sector 0\r\n");
    kprintf("  6 Select   switch to another disk\r\n");
    kprintf("  0 Exit     leave, with a discard prompt if changes are pending\r\n");
    kprintf("  Creation starts at LBA 2048, preserving the TX/OS loader area.\r\n");
    kprintf("  FAT superfloppies such as the A: image are view-only.\r\n");
}

int fdisk_run(uint32_t initial_disk)
{
    fdisk_state_t state;
    int rc;

    if (hal_block_count() == 0) {
        kprintf("FDISK: no block devices found.\r\n");
        return TX_ERR_NODEV;
    }
    if (!hal_console_is_text()) {
        kprintf("FDISK requires a text-mode display.\r\n");
        return TX_ERR_UNSUPPORTED;
    }

    if (initial_disk == 0xFFFFFFFFu)
        initial_disk = fdisk_default_disk();
    if (initial_disk >= hal_block_count()) {
        kprintf("FDISK: disk %u does not exist.\r\n", initial_disk);
        fdisk_list_disks();
        kprintf("Use one of the disk numbers above, or a drive letter such as "
                "FDISK C:.\r\n");
        return TX_ERR_NODEV;
    }
    rc = fdisk_load(&state, initial_disk);
    if (rc != TX_OK) {
        kprintf("FDISK: cannot read disk %u: %s\r\n", initial_disk,
                tx_strerror(rc));
        return rc;
    }

    for (;;) {
        uint32_t choice;

        fdisk_draw(&state);
        {
            char line[16];
            int length = shell_read_line(line, sizeof(line));
            if (length < 0)
                break;
            if (length == 0)
                continue;
            if (!kparse_u32(kstrtrim(line), &choice)) {
                continue;
            }
        }

        rc = TX_OK;
        switch (choice) {
        case 0:
            if (state.dirty &&
                !prompt_yes_no("\r\nDiscard unsaved changes? (Y/N): "))
                continue;
            hal_console_clear();
            return TX_OK;
        case 1:
            rc = fdisk_create(&state);
            break;
        case 2:
            rc = fdisk_delete(&state);
            break;
        case 3:
            rc = fdisk_activate(&state);
            break;
        case 4:
            rc = fdisk_change_type(&state);
            break;
        case 5:
            rc = fdisk_write(&state);
            break;
        case 6:
            rc = fdisk_select(&state);
            break;
        default:
            kprintf("\r\nUnknown choice.\r\n");
            break;
        }
        if (rc != TX_OK && rc != TX_ERR_CANCEL)
            kprintf("%s\r\n", tx_strerror(rc));
        fdisk_pause();
    }

    hal_console_clear();
    return TX_OK;
}
