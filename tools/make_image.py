#!/usr/bin/env python3
"""Build the TX/OS 1.44 MiB floppy image from the three raw pieces.

Image layout (512-byte sectors):
    0        stage 1 boot sector (exactly 512 bytes)
    1..8     stage 2 loader (up to 4096 bytes, zero padded)
    9        TXK1 header: b"TXK1" + little-endian u32 kernel byte length
    10..     flat kernel image

The kernel must fit in the 896 sectors between LBA 10 and LBA 905,
i.e. in the 0x10000..0x7FFFF real-mode staging area.
"""

import argparse
import os
import struct
import sys

SECTOR = 512
IMAGE_SECTORS = 2880
STAGE1_SECTORS = 1
STAGE2_LBA = 1
STAGE2_SECTORS = 8
HEADER_LBA = 9
KERNEL_LBA = 10
MAX_KERNEL = 896 * SECTOR


def read_file(path):
    with open(path, "rb") as f:
        return f.read()


def fail(message):
    print("make_image: " + message, file=sys.stderr)
    sys.exit(1)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--stage1", required=True)
    parser.add_argument("--stage2", required=True)
    parser.add_argument("--kernel", required=True)
    parser.add_argument("--output", required=True)
    args = parser.parse_args()

    stage1 = read_file(args.stage1)
    stage2 = read_file(args.stage2)
    kernel = read_file(args.kernel)

    if len(stage1) != SECTOR:
        fail("stage1 is %d bytes, expected exactly 512" % len(stage1))
    if stage1[510] != 0x55 or stage1[511] != 0xAA:
        fail("stage1 is missing the 0xAA55 boot signature")
    if len(stage2) > STAGE2_SECTORS * SECTOR:
        fail("stage2 is %d bytes, limit is %d"
             % (len(stage2), STAGE2_SECTORS * SECTOR))
    if not kernel:
        fail("kernel image is empty")
    if len(kernel) > MAX_KERNEL:
        fail("kernel is %d bytes, real-mode staging limit is %d"
             % (len(kernel), MAX_KERNEL))

    image = bytearray(IMAGE_SECTORS * SECTOR)
    image[0:SECTOR] = stage1

    stage2_off = STAGE2_LBA * SECTOR
    image[stage2_off:stage2_off + len(stage2)] = stage2

    header_off = HEADER_LBA * SECTOR
    image[header_off:header_off + 4] = b"TXK1"
    image[header_off + 4:header_off + 8] = struct.pack("<I", len(kernel))

    kernel_off = KERNEL_LBA * SECTOR
    image[kernel_off:kernel_off + len(kernel)] = kernel

    out_dir = os.path.dirname(os.path.abspath(args.output))
    if out_dir and not os.path.isdir(out_dir):
        os.makedirs(out_dir)
    with open(args.output, "wb") as f:
        f.write(image)

    print("make_image: %s" % args.output)
    print("  stage1: %d bytes" % len(stage1))
    print("  stage2: %d bytes" % len(stage2))
    print("  kernel: %d bytes (%d sectors, max %d)"
          % (len(kernel), (len(kernel) + SECTOR - 1) // SECTOR,
             MAX_KERNEL // SECTOR))
    print("  image:  %d bytes" % len(image))


if __name__ == "__main__":
    main()
