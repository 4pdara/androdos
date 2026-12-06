#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 AndroDos contributors
"""Research only: extracts one logical partition from an Android emulator
system.img (a GPT disk whose "super" partition holds dynamic partitions in
the liblp metadata format), as a raw filesystem image.

Usage: extract_sysimg.py <system.img> <partition name> <out.img>

Formats (AOSP system/core/fs_mgr/liblp/include/liblp/metadata_format.h):
LP_PARTITION_RESERVED_BYTES = 4096, then the geometry (magic 0x616c4467) and
its backup (4096 bytes each), then the primary metadata (magic 0x414c5030):
header, then partitions (name[36], attributes, first_extent_index,
num_extents, group_index) and extents (num_sectors, target_type,
target_data, target_source). Linear extents only (target_type 0).
"""
import struct, sys

SECTOR = 512

def gpt_partitions(f):
    f.seek(SECTOR)
    header = f.read(92)
    if header[:8] != b"EFI PART":
        sys.exit("not a GPT disk")
    entries_lba = struct.unpack_from("<Q", header, 72)[0]
    count, size = struct.unpack_from("<II", header, 80)
    f.seek(entries_lba * SECTOR)
    parts = {}
    for _ in range(count):
        entry = f.read(size)
        if entry[:16] == b"\0" * 16:
            continue
        first, last = struct.unpack_from("<QQ", entry, 32)
        name = entry[56:128].decode("utf-16le").rstrip("\0")
        parts[name] = (first * SECTOR, (last - first + 1) * SECTOR)
    return parts

def lp_partitions(f, super_offset):
    f.seek(super_offset + 4096)
    geometry = f.read(4096)
    if struct.unpack_from("<I", geometry, 0)[0] != 0x616C4467:
        sys.exit("no liblp geometry")
    f.seek(super_offset + 3 * 4096)
    header = f.read(256)
    magic, major, minor, header_size = struct.unpack_from("<IHHI", header, 0)
    if magic != 0x414C5030:
        sys.exit("no liblp metadata")
    tables_size = struct.unpack_from("<I", header, 44)[0]
    descriptors = [struct.unpack_from("<III", header, 80 + 12 * i) for i in range(4)]
    f.seek(super_offset + 3 * 4096 + header_size)
    tables = f.read(tables_size)
    extents = []
    offset, count, size = descriptors[1]
    for i in range(count):
        extents.append(struct.unpack_from("<QIQI", tables, offset + i * size))
    parts = {}
    offset, count, size = descriptors[0]
    for i in range(count):
        o = offset + i * size
        name = tables[o:o + 36].rstrip(b"\0").decode()
        _, first, num, _ = struct.unpack_from("<IIII", tables, o + 36)
        parts[name] = extents[first:first + num]
    return "%d.%d" % (major, minor), parts

def main():
    image, wanted, out = sys.argv[1:4]
    with open(image, "rb") as f:
        gpt = gpt_partitions(f)
        print("GPT:", {k: v for k, v in gpt.items()})
        if "super" not in gpt:
            sys.exit("no super partition")
        version, parts = lp_partitions(f, gpt["super"][0])
        print("liblp %s:" % version, {k: v for k, v in parts.items()})
        if wanted not in parts:
            sys.exit("no partition " + wanted)
        with open(out, "wb") as o:
            for sectors, target_type, target_data, _ in parts[wanted]:
                if target_type != 0:
                    sys.exit("non-linear extent")
                f.seek(gpt["super"][0] + target_data * SECTOR)
                left = sectors * SECTOR
                while left:
                    chunk = f.read(min(left, 1 << 24))
                    if not chunk:
                        sys.exit("short read")
                    o.write(chunk)
                    left -= len(chunk)

if __name__ == "__main__":
    main()
