#!/usr/bin/env python3
"""Build bootable TX/OS disk and floppy images.

Two layouts are supported:

Hard disk (default):
    0            MBR: stage-1 boot code + one FAT partition
    1..8         stage-2 loader
    9            TXK1 header: b"TXK1" + little-endian u32 kernel length
    10..         flat kernel image
    2048..       FAT12/FAT16/FAT32 partition (BPB, FATs, root, files)

1.44 MiB floppy (--floppy):
    0            FAT12 boot sector: stage-1 code + BPB
    1..8         stage-2 loader
    9            TXK1 header
    10..         flat kernel image
    reserved..   FAT12 FATs, fixed root directory, files

The stage-1 MBR and stage-2 loader use BIOS LBA reads with a CHS fallback,
so the same code boots from a hard disk or a 1.44 MiB floppy.

Usage:
    make_disk.py --stage1 S.BIN --stage2 S.BIN --kernel K.BIN \\
                 --files DIR --output TXOS.IMG [--size-mb 64] \\
                 [--fstype fat16] [--floppy --stage1-floppy F.BIN]
"""

import argparse
import os
import struct
import sys

SECTOR = 512
STAGE2_LBA = 1
STAGE2_SECTORS = 8
HEADER_LBA = 9
KERNEL_LBA = 10
DEFAULT_PARTITION_LBA = 2048
MAX_KERNEL = 896 * SECTOR
NUM_FATS = 2
FLOPPY_SECTORS = 2880
FLOPPY_SPT = 18
FLOPPY_HEADS = 2
DISK_SPT = 63
DISK_HEADS = 255
VOLUME_LABEL = "TXOS"
FAT32_MIN_CLUSTERS = 65525
FAT16_MIN_CLUSTERS = 4085
FAT12_MAX_CLUSTERS = 4084
FAT16_MAX_CLUSTERS = 65524
FAT32_MAX_CLUSTERS = 0x0FFFFFF5


def fail(message):
    print("make_disk: " + message, file=sys.stderr)
    sys.exit(1)


def read_file(path):
    with open(path, "rb") as f:
        return f.read()


def short_name(name):
    """Return the 11-byte FAT 8.3 name, or raise ValueError."""
    upper = name.upper()
    if upper.count(".") > 1:
        raise ValueError("more than one dot")
    base, _, ext = upper.partition(".")
    allowed = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789$%'-_@~!(){}^#&`")
    if not base or len(base) > 8 or len(ext) > 3:
        raise ValueError("name is not 8.3")
    if any(c not in allowed for c in base + ext):
        raise ValueError("character not allowed in 8.3 name")
    return (base.ljust(8) + ext.ljust(3)).encode("ascii")


def chs_bytes(lba, heads, spt):
    if lba >= heads * spt * 1024:
        return bytes((0xFE, 0xFF, 0xFF))
    cylinder = lba // (heads * spt)
    remainder = lba % (heads * spt)
    head = remainder // spt
    sector = remainder % spt + 1
    return bytes((
        head & 0xFF,
        ((cylinder >> 2) & 0xC0) | (sector & 0x3F),
        cylinder & 0xFF,
    ))


def fat_datetime():
    # Fixed timestamp: 2026-12-13 12:00:00.
    date = ((2026 - 1980) << 9) | (12 << 5) | 13
    time = (12 << 11) | (0 << 5) | (0 // 2)
    return date, time


def choose_spc(total_sectors, reserved, root_entries, bits):
    """Pick a cluster size that lands in the right FAT cluster range."""
    root_dir_sectors = (root_entries * 32 + SECTOR - 1) // SECTOR
    spc = 1
    while spc <= 128:
        # Iterate the FAT size because it depends on the cluster count.
        fat_size = 1
        data_start = total_sectors
        clusters = 0
        for _ in range(64):
            data_start = reserved + NUM_FATS * fat_size + root_dir_sectors
            if data_start >= total_sectors:
                break
            clusters = (total_sectors - data_start) // spc
            needed = (clusters + 2) * bits + 7
            needed //= 8
            new_size = max(1, (needed + SECTOR - 1) // SECTOR)
            if new_size == fat_size:
                break
            fat_size = new_size
        if data_start < total_sectors:
            if bits == 12 and clusters <= FAT12_MAX_CLUSTERS:
                return spc, fat_size, clusters
            if bits == 16 and FAT16_MIN_CLUSTERS <= clusters <= FAT16_MAX_CLUSTERS:
                return spc, fat_size, clusters
            if bits == 32 and clusters >= FAT32_MIN_CLUSTERS:
                return spc, fat_size, clusters
        spc *= 2
    if bits == 12:
        fail("volume is too large for FAT12 (use a floppy-sized image)")
    if bits == 16:
        fail("volume does not fit FAT16 (4085..65524 clusters)")
    fail("volume is too small for FAT32 (needs at least 65525 clusters)")


class FatVolume:
    def __init__(self, total_sectors, reserved, bits, media, hidden,
                 root_entries, spt, heads, label=VOLUME_LABEL):
        self.total = total_sectors
        self.reserved = reserved
        self.bits = bits
        self.media = media
        self.hidden = hidden
        self.root_entries = root_entries
        self.root_dir_sectors = (root_entries * 32 + SECTOR - 1) // SECTOR
        self.spt = spt
        self.heads = heads
        self.label = label
        self.spc, self.fat_size, self.cluster_count = choose_spc(
            total_sectors, reserved, root_entries, bits)
        self.fat_start = self.reserved
        self.root_start = self.fat_start + NUM_FATS * self.fat_size
        self.data_start = self.root_start + self.root_dir_sectors
        self.max_cluster = self.cluster_count + 1
        self.fat = [0] * (self.fat_size * SECTOR * 8 // bits)
        if bits == 12:
            self.fat[0] = 0xF00 | media
            self.fat[1] = 0xFFF
        elif bits == 16:
            self.fat[0] = 0xFF00 | media
            self.fat[1] = 0xFFFF
        else:
            self.fat[0] = 0x0FFFFFF8
            self.fat[1] = 0x0FFFFFFF
        self.next_cluster = 2
        self.volume = bytearray(total_sectors * SECTOR)
        self.date, self.time = fat_datetime()
        self.root_blob = bytearray(self.root_dir_sectors * SECTOR)
        self.root_records = []

    def eoc(self):
        if self.bits == 12:
            return 0xFFF
        if self.bits == 16:
            return 0xFFFF
        return 0x0FFFFFFF

    def cluster_offset(self, cluster):
        lba = self.data_start + (cluster - 2) * self.spc
        return lba * SECTOR

    def alloc(self, count):
        if count == 0:
            return 0
        if self.next_cluster + count > self.max_cluster + 1:
            fail("files do not fit in the FAT partition")
        first = self.next_cluster
        for i in range(count):
            c = first + i
            self.fat[c] = c + 1 if i + 1 < count else self.eoc()
        self.next_cluster += count
        return first

    def put_data(self, first, data):
        if not data:
            return
        off = self.cluster_offset(first)
        self.volume[off:off + len(data)] = data

    def dirent(self, name11, attr, cluster, size):
        entry = bytearray(32)
        entry[0:11] = name11
        entry[11] = attr
        entry[12] = 0
        entry[13] = 0
        struct.pack_into("<H", entry, 14, self.time)
        struct.pack_into("<H", entry, 16, self.date)
        struct.pack_into("<H", entry, 18, self.date)
        if self.bits == 32:
            struct.pack_into("<H", entry, 20, (cluster >> 16) & 0xFFFF)
        else:
            struct.pack_into("<H", entry, 20, 0)
        struct.pack_into("<H", entry, 22, self.time)
        struct.pack_into("<H", entry, 24, self.date)
        struct.pack_into("<H", entry, 26, cluster & 0xFFFF)
        struct.pack_into("<I", entry, 28, size)
        return bytes(entry)

    def label_entry(self):
        entry = bytearray(32)
        entry[0:11] = (self.label.ljust(11)[:11]).encode("ascii")
        entry[11] = 0x08
        return bytes(entry)

    def dot_entry(self, name11, cluster):
        return self.dirent(name11, 0x10, cluster, 0)

    def write_records(self, cluster, records, byte_count):
        blob = b"".join(r for r in records if r is not None)
        if len(blob) > byte_count:
            fail("internal error: directory records exceed allocation")
        blob += bytes(byte_count - len(blob))
        if cluster == 0:
            self.root_blob[0:byte_count] = blob
        else:
            self.put_data(cluster, blob)

    def build_tree(self, tree):
        """Allocate and write the root directory plus all children."""
        if self.bits == 32:
            root_cluster = self.alloc(1)
            if root_cluster != 2:
                fail("internal error: root directory did not start at cluster 2")
        else:
            root_cluster = 0

        self.root_records = [self.label_entry()]
        for name, item in tree:
            try:
                name11 = short_name(name)
            except ValueError as exc:
                fail("%s: %s" % (name, exc))
            if isinstance(item, list):
                child = self._build_subdir(item, root_cluster, root_cluster)
                self.root_records.append(self.dirent(name11, 0x10, child, 0))
            else:
                child = self._write_file(item)
                self.root_records.append(
                    self.dirent(name11, 0x20, child, len(item)))

        if self.bits == 32:
            cluster_bytes = self.spc * SECTOR
            needed = len(self.root_records) * 32
            count = max(1, (needed + cluster_bytes - 1) // cluster_bytes)
            cluster = root_cluster
            have = 1
            while have < count:
                nxt = self.alloc(1)
                self.fat[cluster] = nxt
                cluster = nxt
                have += 1
            self.write_records(root_cluster, self.root_records,
                               count * cluster_bytes)
        else:
            self.write_records(0, self.root_records,
                               self.root_dir_sectors * SECTOR)
        return root_cluster

    def _write_file(self, data):
        cluster_bytes = self.spc * SECTOR
        clusters = (len(data) + cluster_bytes - 1) // cluster_bytes
        if clusters == 0:
            return 0
        first = self.alloc(clusters)
        self.put_data(first, data)
        return first

    def _build_subdir(self, tree, parent_cluster, root_cluster):
        cluster_bytes = self.spc * SECTOR
        needed = (len(tree) + 2) * 32
        count = max(1, (needed + cluster_bytes - 1) // cluster_bytes)
        first = self.alloc(count)

        records = [
            self.dot_entry(b".          ", first),
            self.dot_entry(b"..         ", parent_cluster),
        ]
        for name, item in tree:
            try:
                name11 = short_name(name)
            except ValueError as exc:
                fail("%s: %s" % (name, exc))
            if isinstance(item, list):
                child = self._build_subdir(item, first, root_cluster)
                records.append(self.dirent(name11, 0x10, child, 0))
            else:
                child = self._write_file(item)
                records.append(self.dirent(name11, 0x20, child, len(item)))
        self.write_records(first, records, count * cluster_bytes)
        return first

    def _encode_fat(self):
        blob = bytearray(self.fat_size * SECTOR)
        if self.bits == 12:
            for i, value in enumerate(self.fat):
                if value == 0 and i >= 2:
                    continue
                off = (i * 3) // 2
                if off + 1 >= len(blob):
                    break
                value &= 0xFFF
                if i & 1:
                    blob[off] = (blob[off] & 0x0F) | ((value << 4) & 0xF0)
                    blob[off + 1] = (value >> 4) & 0xFF
                else:
                    blob[off] = value & 0xFF
                    blob[off + 1] = (blob[off + 1] & 0xF0) | ((value >> 8) & 0x0F)
        elif self.bits == 16:
            struct.pack_into("<%dH" % len(self.fat), blob, 0,
                             *[v & 0xFFFF for v in self.fat])
        else:
            struct.pack_into("<%dI" % len(self.fat), blob, 0,
                             *[v & 0xFFFFFFFF for v in self.fat])
        return bytes(blob)

    def boot_sector(self):
        boot = bytearray(SECTOR)
        boot[0:3] = b"\xEB\x3C\x90"
        boot[3:11] = b"TXOS    "
        struct.pack_into("<H", boot, 11, SECTOR)
        boot[13] = self.spc
        struct.pack_into("<H", boot, 14, self.reserved)
        boot[16] = NUM_FATS
        struct.pack_into("<H", boot, 17,
                         self.root_entries if self.bits != 32 else 0)
        if self.total < 65536:
            struct.pack_into("<H", boot, 19, self.total)
            struct.pack_into("<I", boot, 32, 0)
        else:
            struct.pack_into("<H", boot, 19, 0)
            struct.pack_into("<I", boot, 32, self.total)
        boot[21] = self.media
        if self.bits == 32:
            struct.pack_into("<H", boot, 22, 0)
            struct.pack_into("<I", boot, 36, self.fat_size)
            struct.pack_into("<H", boot, 40, 0)
            struct.pack_into("<H", boot, 42, 0)
            struct.pack_into("<I", boot, 44, 2)
            struct.pack_into("<H", boot, 48, 1)
            struct.pack_into("<H", boot, 50, 6)
        else:
            struct.pack_into("<H", boot, 22, self.fat_size)
            struct.pack_into("<I", boot, 36, 0)
            struct.pack_into("<I", boot, 44, 0)
            struct.pack_into("<H", boot, 48, 0)
            struct.pack_into("<H", boot, 50, 0)
        struct.pack_into("<H", boot, 24, self.spt)
        struct.pack_into("<H", boot, 26, self.heads)
        struct.pack_into("<I", boot, 28, self.hidden)
        boot[36:40] = boot[36:40]
        if self.bits == 32:
            boot[64] = 0x80 if self.media != 0xF0 else 0x00
            boot[66] = 0x29
            struct.pack_into("<I", boot, 67, 0x54584F53)
            boot[71:82] = (self.label.ljust(11)[:11]).encode("ascii")
            boot[82:90] = b"FAT32   "
        else:
            boot[36] = 0x80 if self.media != 0xF0 else 0x00
            boot[38] = 0x29
            struct.pack_into("<I", boot, 39, 0x54584F53)
            boot[43:54] = (self.label.ljust(11)[:11]).encode("ascii")
            if self.bits == 12:
                boot[54:62] = b"FAT12   "
            else:
                boot[54:62] = b"FAT16   "
        boot[510:512] = b"\x55\xAA"
        return bytes(boot)

    def finish(self):
        free = self.cluster_count - (self.next_cluster - 2)
        next_free = self.next_cluster
        if next_free > self.max_cluster:
            next_free = 0xFFFFFFFF

        fat_blob = self._encode_fat()
        for copy in range(NUM_FATS):
            off = (self.fat_start + copy * self.fat_size) * SECTOR
            self.volume[off:off + len(fat_blob)] = fat_blob

        if self.bits != 32:
            root_off = self.root_start * SECTOR
            self.volume[root_off:root_off + len(self.root_blob)] = self.root_blob

        self.volume[0:SECTOR] = self.boot_sector()

        if self.bits == 32:
            fsinfo = bytearray(SECTOR)
            struct.pack_into("<I", fsinfo, 0, 0x41615252)
            struct.pack_into("<I", fsinfo, 484, 0x61417272)
            struct.pack_into("<I", fsinfo, 488, free)
            struct.pack_into("<I", fsinfo, 492, next_free)
            struct.pack_into("<I", fsinfo, 508, 0xAA550000)
            # Reserved sector 1 is FSInfo, 6 is its backup.  The kernel only
            # reads sector 1; both are written for compatibility.
            self.volume[SECTOR:2 * SECTOR] = fsinfo
            self.volume[6 * SECTOR:7 * SECTOR] = self.boot_sector()
            self.volume[7 * SECTOR:8 * SECTOR] = fsinfo
        return bytes(self.volume), free


def load_tree(directory):
    entries = []
    for name in sorted(os.listdir(directory)):
        path = os.path.join(directory, name)
        if os.path.isfile(path):
            entries.append((name, read_file(path)))
        elif os.path.isdir(path):
            entries.append((name, load_tree(path)))
    return entries


def build_mbr(stage1, partition_lba, partition_sectors, part_type):
    if len(stage1) != SECTOR:
        fail("stage1 is %d bytes, expected exactly 512" % len(stage1))
    if stage1[510] != 0x55 or stage1[511] != 0xAA:
        fail("stage1 is missing the 0xAA55 boot signature")
    if any(stage1[446:510]):
        fail("stage1 code overlaps the MBR partition table (446..509)")

    mbr = bytearray(SECTOR)
    mbr[0:446] = stage1[0:446]
    entry = bytearray(16)
    entry[0] = 0x00                  # MBR code boots; no partition chainload
    entry[1:4] = chs_bytes(partition_lba, DISK_HEADS, DISK_SPT)
    entry[4] = part_type
    entry[5:8] = chs_bytes(partition_lba + partition_sectors - 1,
                           DISK_HEADS, DISK_SPT)
    struct.pack_into("<I", entry, 8, partition_lba)
    struct.pack_into("<I", entry, 12, partition_sectors)
    mbr[446:462] = entry
    mbr[510:512] = b"\x55\xAA"
    return bytes(mbr)


def write_image(path, image, description):
    out_dir = os.path.dirname(os.path.abspath(path))
    if out_dir and not os.path.isdir(out_dir):
        os.makedirs(out_dir)
    with open(path, "wb") as f:
        f.write(image)
    print("make_disk: %s" % path)
    print(description)
    print("  image: %d bytes" % len(image))


def build_disk(args, stage1, stage2, kernel, tree):
    if not stage1:
        fail("--stage1 is required for hard-disk images")
    total_sectors = args.size_mb * 1024 * 1024 // SECTOR
    if args.partition_lba <= 0:
        fail("--partition-lba must be positive")
    partition_lba = args.partition_lba
    partition_sectors = total_sectors - partition_lba
    if partition_sectors <= 0:
        fail("image is too small")

    if args.fstype == "fat12":
        fail("FAT12 is intended for floppy images; use --fstype fat16 or fat32")
    bits = 16 if args.fstype == "fat16" else 32
    root_entries = 512 if bits == 16 else 0
    part_type = 0x06 if bits == 16 else 0x0C
    volume = FatVolume(partition_sectors, 32, bits, 0xF8, partition_lba,
                       root_entries, DISK_SPT, DISK_HEADS)
    volume.build_tree(tree)
    partition, free = volume.finish()

    mbr = build_mbr(stage1, partition_lba, partition_sectors, part_type)
    image = bytearray(total_sectors * SECTOR)
    image[0:SECTOR] = mbr
    image[STAGE2_LBA * SECTOR:
          STAGE2_LBA * SECTOR + len(stage2)] = stage2
    header_off = HEADER_LBA * SECTOR
    image[header_off:header_off + 4] = b"TXK1"
    image[header_off + 4:header_off + 8] = struct.pack("<I", len(kernel))
    kernel_off = KERNEL_LBA * SECTOR
    image[kernel_off:kernel_off + len(kernel)] = kernel
    part_off = partition_lba * SECTOR
    image[part_off:part_off + len(partition)] = partition

    description = (
        "  MBR boot code: 446 bytes\n"
        "  stage2: %d bytes\n"
        "  kernel: %d bytes (%d sectors, max %d)\n"
        "  partition: type %02X, LBA %d, %d MiB, FAT%d, %d clusters, "
        "%d KiB free"
        % (len(stage2), len(kernel), (len(kernel) + SECTOR - 1) // SECTOR,
           MAX_KERNEL // SECTOR, part_type, partition_lba,
           partition_sectors * SECTOR // (1024 * 1024), bits,
           volume.cluster_count, free * volume.spc * SECTOR // 1024))
    write_image(args.output, image, description)


def build_floppy(args, stage1_floppy, stage2, kernel, tree):
    if len(stage1_floppy) != SECTOR:
        fail("floppy stage1 is %d bytes, expected exactly 512"
             % len(stage1_floppy))
    if stage1_floppy[510] != 0x55 or stage1_floppy[511] != 0xAA:
        fail("floppy stage1 is missing the 0xAA55 boot signature")

    kernel_sectors = (len(kernel) + SECTOR - 1) // SECTOR
    reserved = max(KERNEL_LBA + kernel_sectors, 16)
    if reserved + 2 * 9 + 14 >= FLOPPY_SECTORS:
        fail("kernel is too large for a 1.44 MiB floppy")

    # The FAT12 volume is addressed from LBA 0; its reserved region covers
    # stage 1, stage 2, the TXK1 header and the kernel.  The FATs and root
    # directory therefore start at the BPB's reserved-sector count.
    volume = FatVolume(FLOPPY_SECTORS, reserved, 12, 0xF0, 0, 224,
                       FLOPPY_SPT, FLOPPY_HEADS)
    volume.build_tree(tree)
    image, free = volume.finish()
    image = bytearray(image)

    boot = bytearray(stage1_floppy)
    # The FAT12 BPB lives at offsets 3..61; the floppy stage1 reserves that
    # area and starts its code at offset 0x3E with an EB 3C 90 jump.
    boot[0:62] = image[0:62]
    boot[510:512] = b"\x55\xAA"
    image[0:SECTOR] = boot

    image[STAGE2_LBA * SECTOR:
          STAGE2_LBA * SECTOR + len(stage2)] = stage2
    header_off = HEADER_LBA * SECTOR
    image[header_off:header_off + 4] = b"TXK1"
    image[header_off + 4:header_off + 8] = struct.pack("<I", len(kernel))
    kernel_off = KERNEL_LBA * SECTOR
    image[kernel_off:kernel_off + len(kernel)] = kernel

    description = (
        "  floppy stage1: 512 bytes (FAT12 BPB patched)\n"
        "  stage2: %d bytes\n"
        "  kernel: %d bytes (%d sectors, max %d)\n"
        "  FAT12: reserved %d, FATs %d, root %d entries, %d clusters, "
        "%d KiB free"
        % (len(stage2), len(kernel), kernel_sectors, MAX_KERNEL // SECTOR,
           reserved, volume.fat_size, volume.root_entries,
           volume.cluster_count, free * volume.spc * SECTOR // 1024))
    write_image(args.output, image, description)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--stage1")
    parser.add_argument("--stage1-floppy")
    parser.add_argument("--stage2", required=True)
    parser.add_argument("--kernel", required=True)
    parser.add_argument("--files", required=True,
                        help="directory tree copied into the FAT root")
    parser.add_argument("--output", required=True)
    parser.add_argument("--size-mb", type=int, default=64)
    parser.add_argument("--fstype", choices=("fat12", "fat16", "fat32"),
                        default="fat32")
    parser.add_argument("--floppy", action="store_true")
    parser.add_argument("--partition-lba", type=int,
                        default=DEFAULT_PARTITION_LBA)
    args = parser.parse_args()

    stage1 = read_file(args.stage1) if args.stage1 else None
    stage2 = read_file(args.stage2)
    kernel = read_file(args.kernel)
    tree = load_tree(args.files)

    if len(stage2) > STAGE2_SECTORS * SECTOR:
        fail("stage2 is %d bytes, limit is %d"
             % (len(stage2), STAGE2_SECTORS * SECTOR))
    if not kernel:
        fail("kernel image is empty")
    if len(kernel) > MAX_KERNEL:
        fail("kernel is %d bytes, real-mode staging limit is %d"
             % (len(kernel), MAX_KERNEL))
    if len(stage2) + (STAGE2_LBA * SECTOR) > HEADER_LBA * SECTOR:
        fail("stage2 overlaps the TXK1 header")

    if args.floppy:
        if not args.stage1_floppy:
            fail("--floppy requires --stage1-floppy")
        stage1_floppy = read_file(args.stage1_floppy)
        build_floppy(args, stage1_floppy, stage2, kernel, tree)
    else:
        build_disk(args, stage1, stage2, kernel, tree)


if __name__ == "__main__":
    main()
