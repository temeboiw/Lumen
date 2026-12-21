#!/usr/bin/env python3
"""Create a standards-compliant 512-byte-sector GPT disk image without block ioctls."""
import os
import struct
import sys
import uuid
import zlib

SECTOR = 512
ENTRY_COUNT = 128
ENTRY_SIZE = 128
EFI_SYSTEM = uuid.UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b")
BASIC_DATA = uuid.UUID("ebd0a0a2-b9e5-4433-87c0-68b6b72699c7")

def main():
    if len(sys.argv) != 6:
        raise SystemExit("usage: mkgpt.py IMAGE ESP_START ESP_SECTORS DATA_START DATA_SECTORS")
    image, esp_start, esp_count, data_start, data_count = sys.argv[1:]
    esp_start, esp_count, data_start, data_count = map(int, (esp_start, esp_count, data_start, data_count))
    if min(esp_start, esp_count, data_start, data_count) <= 0 or data_start != esp_start + esp_count:
        raise SystemExit("mkgpt: invalid or non-contiguous partition geometry")
    total = data_start + data_count + 33
    backup_lba = total - 1
    first_usable = 2 + (ENTRY_COUNT * ENTRY_SIZE // SECTOR)
    last_usable = backup_lba - 1 - (ENTRY_COUNT * ENTRY_SIZE // SECTOR)
    if esp_start < first_usable or data_start + data_count - 1 > last_usable:
        raise SystemExit("mkgpt: partitions overlap GPT metadata or exceed disk bounds")
    disk_guid = uuid.uuid4()
    entries = bytearray(ENTRY_COUNT * ENTRY_SIZE)
    def entry(index, kind, start, count, name):
        off = index * ENTRY_SIZE
        unique = uuid.uuid4()
        struct.pack_into("<16s16sQQQ", entries, off, kind.bytes_le, unique.bytes_le, start, start + count - 1, 0)
        encoded = name.encode("utf-16le")[:72]
        entries[off + 56:off + 56 + len(encoded)] = encoded
    entry(0, EFI_SYSTEM, esp_start, esp_count, "Lumen EFI")
    entry(1, BASIC_DATA, data_start, data_count, "Lumen NTFS System")
    entries_crc = zlib.crc32(entries) & 0xffffffff
    entry_sectors = len(entries) // SECTOR
    def header(current, backup, entries_lba):
        raw = bytearray(SECTOR)
        struct.pack_into("<8sIIIIQQQQ16sQIII", raw, 0, b"EFI PART", 0x00010000, 92, 0, 0,
                         current, backup, first_usable, last_usable, disk_guid.bytes_le,
                         entries_lba, ENTRY_COUNT, ENTRY_SIZE, entries_crc)
        struct.pack_into("<I", raw, 16, zlib.crc32(raw[:92]) & 0xffffffff)
        return raw
    mbr = bytearray(SECTOR)
    # Protective MBR: one 0xEE partition covering the GPT disk.
    struct.pack_into("<B3sB3sII", mbr, 446, 0, b"\x00\x02\x00", 0xEE,
                     b"\xff\xff\xff", 1, min(total - 1, 0xffffffff))
    mbr[510:512] = b"\x55\xaa"
    with open(image, "wb") as out:
        out.truncate(total * SECTOR)
        out.seek(0); out.write(mbr)
        out.seek(SECTOR); out.write(header(1, backup_lba, 2))
        out.seek(2 * SECTOR); out.write(entries)
        out.seek((backup_lba - entry_sectors) * SECTOR); out.write(entries)
        out.seek(backup_lba * SECTOR); out.write(header(backup_lba, 1, backup_lba - entry_sectors))
    print(f"mkgpt: created GPT with EFI LBA {esp_start}-{esp_start + esp_count - 1} and NTFS LBA {data_start}-{data_start + data_count - 1}")

if __name__ == "__main__":
    main()
