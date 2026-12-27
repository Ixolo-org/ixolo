#!/usr/bin/env python3
# $MINIX$
#
# mkgpt.py - build a GPT disk image with a hybrid MBR for a UEFI MINIX image.
#
# No host GPT tool (sgdisk/parted) is assumed and the in-tree nbpartition only
# writes MINIX MBR tables, so this builds a valid GPT by hand: primary and
# backup GPT headers (with the required CRC32s) and a partition-entry array.
#
# Two partitions are placed:
#   1. an EFI System Partition (FAT) -- the UEFI firmware boots GRUB from here;
#   2. a MINIX root partition (MFS) -- mounted on demand by the running kernel.
#
# UEFI firmware finds the ESP through the GPT.  MINIX, however, reads MBR
# partition tables rather than GPT, so we also write a *hybrid* MBR: a 0xEE
# protective entry (so the disk still presents as GPT) plus real MBR entries
# for the MINIX root and the ESP, so MINIX sees the root as /dev/c0d0p1.
#
# With --bios, the MBR also boots GRUB on a legacy-BIOS machine: GRUB's
# boot.img goes in the MBR's code area and core.img in the gap between the
# GPT entry array and the ESP, patched the way grub-bios-setup does it (the
# MBR points at core.img's first sector, which lists the rest).  The root
# partition is marked active, which some BIOSes need to boot a disk at all.
#
# Usage: mkgpt.py [--bios <boot.img> <core.img>] <esp.img> <root.img> <out.img>

import sys, struct, zlib

SECTOR = 512
ALIGN = 2048                              # 1 MiB partition alignment
NUM_ENTRIES = 128
ENTRY_SIZE = 128
ENTRIES_LBAS = (NUM_ENTRIES * ENTRY_SIZE) // SECTOR    # 32

ESP_TYPE_GUID = bytes([                   # EFI System Partition
    0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11,
    0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B])
DATA_TYPE_GUID = bytes([                  # Linux filesystem data (generic)
    0xAF, 0x3D, 0xC6, 0x0F, 0x83, 0x84, 0x72, 0x47,
    0x8E, 0x79, 0x3D, 0x69, 0xD8, 0x47, 0x7D, 0xE4])
BIOS_BOOT_GUID = bytes([                  # BIOS Boot Partition (21686148-...)
    0x48, 0x61, 0x68, 0x21, 0x49, 0x64, 0x6F, 0x6E,
    0x74, 0x4E, 0x65, 0x65, 0x64, 0x45, 0x46, 0x49])

DISK_GUID = bytes(range(0x10, 0x20))
ESP_PART_GUID = bytes(range(0x20, 0x30))
ROOT_PART_GUID = bytes(range(0x30, 0x40))
BIOS_PART_GUID = bytes(range(0x40, 0x50))

MBR_PROTECTIVE = 0xEE
MBR_MINIX = 0x81
MBR_EFI = 0xEF


def roundup(n, a):
    return (n + a - 1) // a * a


def utf16le_name(s):
    b = s.encode('utf-16-le')
    return b + b'\x00' * (72 - len(b))


def read_padded(path):
    d = open(path, 'rb').read()
    if len(d) % SECTOR:
        d += b'\x00' * (SECTOR - len(d) % SECTOR)
    return d, len(d) // SECTOR


def mbr_entry(boot, ptype, start, sectors):
    # CHS fields are left as "max" placeholders; firmware/MINIX use the LBA
    # start+size for large disks.
    start = min(start, 0xFFFFFFFF)
    sectors = min(sectors, 0xFFFFFFFF)
    return struct.pack('<B3sB3sII', boot, b'\x00\x02\x00', ptype,
                       b'\xff\xff\xff', start, sectors)


# GRUB i386-pc offsets (include/grub/i386/pc/boot.h).
GRUB_BOOT_MACHINE_KERNEL_SECTOR = 0x5c
GRUB_BOOT_MACHINE_DRIVE_CHECK = 0x66
GRUB_BOOT_MACHINE_LIST_SIZE = 12          # diskboot.img's block list entry
MBR_CODE_SIZE = 440


def main():
    args = sys.argv[1:]
    bios = None
    if args[:1] == ['--bios']:
        if len(args) < 3:
            args = []
        else:
            bios, args = (args[1], args[2]), args[3:]
    if len(args) != 3:
        sys.stderr.write("usage: mkgpt.py [--bios <boot.img> <core.img>] "
                         "<esp.img> <root.img> <out.img>\n")
        return 1
    esp_path, root_path, out_path = args

    esp, esp_sec = read_padded(esp_path)
    root, root_sec = read_padded(root_path)

    esp_first = ALIGN
    esp_last = esp_first + esp_sec - 1
    root_first = roundup(esp_last + 1, ALIGN)
    root_last = root_first + root_sec - 1

    last_lba = root_last + 1 + ENTRIES_LBAS        # backup GPT header LBA
    total = last_lba + 1
    first_usable = 2 + ENTRIES_LBAS                # 34
    last_usable = root_last

    core = None
    core_first = first_usable                      # LBA 34
    boot = None
    if bios:
        boot = open(bios[0], 'rb').read()
        core, core_sec = read_padded(bios[1])
        if len(boot) != SECTOR:
            sys.stderr.write("mkgpt: %s is not one sector\n" % bios[0])
            return 1
        if core_sec < 2:
            sys.stderr.write("mkgpt: %s must be at least 2 sectors\n"
                             % bios[1])
            return 1
        if core_first + core_sec > esp_first:
            sys.stderr.write("mkgpt: core.img (%d sectors) does not fit "
                             "before the ESP\n" % core_sec)
            return 1

    # --- GPT partition entry array ---
    def part(type_guid, part_guid, first, last, name):
        return struct.pack('<16s16sQQQ72s', type_guid, part_guid,
                           first, last, 0, utf16le_name(name))
    entries = (part(ESP_TYPE_GUID, ESP_PART_GUID, esp_first, esp_last,
                    "EFI System Partition") +
               part(DATA_TYPE_GUID, ROOT_PART_GUID, root_first, root_last,
                    "MINIX root"))
    if bios:
        # Protect core.img from GPT-aware partitioning tools; omitted from the
        # hybrid MBR so MINIX still sees the root as p1.
        entries += part(BIOS_BOOT_GUID, BIOS_PART_GUID,
                        core_first, esp_first - 1, "BIOS boot partition")
    entries += b'\x00' * (ENTRY_SIZE * NUM_ENTRIES - len(entries))
    entries_crc = zlib.crc32(entries) & 0xffffffff

    def gpt_header(my_lba, alt_lba, entries_lba):
        hdr = struct.pack('<8sIIIIQQQQ16sQIII',
                          b'EFI PART', 0x00010000, 92, 0, 0,
                          my_lba, alt_lba, first_usable, last_usable,
                          DISK_GUID, entries_lba, NUM_ENTRIES, ENTRY_SIZE,
                          entries_crc)
        crc = zlib.crc32(hdr) & 0xffffffff
        return (hdr[:16] + struct.pack('<I', crc) + hdr[20:]).ljust(SECTOR, b'\x00')

    primary_hdr = gpt_header(1, last_lba, 2)
    backup_hdr = gpt_header(last_lba, 1, root_last + 1)

    # --- hybrid MBR ---
    # MINIX sorts the MBR primaries by start LBA before numbering them
    # (libblockdriver/drvlib.c), so the partition device index depends on
    # start order, not slot order.  We therefore write exactly two entries:
    #   - a 0xEE protective entry over the GPT area *before* the ESP (LBA
    #     1..esp_first-1), so the disk still presents as GPT to firmware; and
    #   - the MINIX root.
    # Sorted by start LBA that is [protective, root], so MINIX sees the root
    # as /dev/c0d0p1.  The ESP is deliberately *not* in the MBR: UEFI finds it
    # via the GPT, and adding it here would sort ahead of the root and shift
    # the root to p2.
    mbr = bytearray(SECTOR)
    mbr[446:446+16]    = mbr_entry(0x00, MBR_PROTECTIVE, 1, esp_first - 1)
    mbr[446+16:446+32] = mbr_entry(0x80 if bios else 0x00, MBR_MINIX,
                                   root_first, root_sec)
    mbr[510], mbr[511] = 0x55, 0xAA

    if bios:
        mbr[0:MBR_CODE_SIZE] = boot[0:MBR_CODE_SIZE]
        # Where boot.img loads core.img's first sector (diskboot.img) from.
        struct.pack_into('<Q', mbr, GRUB_BOOT_MACHINE_KERNEL_SECTOR,
                         core_first)
        # As grub-bios-setup does for a hard disk: trust the BIOS drive
        # number (no floppy check).
        mbr[GRUB_BOOT_MACHINE_DRIVE_CHECK] = 0x90
        mbr[GRUB_BOOT_MACHINE_DRIVE_CHECK + 1] = 0x90
        # diskboot.img loads the rest of core.img from the block list at
        # the end of its sector: start LBA, sector count (segment kept).
        core = bytearray(core)
        lst = SECTOR - GRUB_BOOT_MACHINE_LIST_SIZE
        struct.pack_into('<QH', core, lst, core_first + 1, core_sec - 1)

    with open(out_path, 'wb') as f:
        f.truncate(total * SECTOR)
        f.seek(0);                        f.write(mbr)
        f.seek(1 * SECTOR);               f.write(primary_hdr)
        f.seek(2 * SECTOR);               f.write(entries)
        if core is not None:
            f.seek(core_first * SECTOR);  f.write(core)
        f.seek(esp_first * SECTOR);       f.write(esp)
        f.seek(root_first * SECTOR);      f.write(root)
        f.seek((root_last + 1) * SECTOR); f.write(entries)   # backup entries
        f.seek(last_lba * SECTOR);        f.write(backup_hdr)

    sys.stderr.write(
        "GPT %s: %d sectors; ESP %d..%d (p2), MINIX root %d..%d (p1)\n"
        % (out_path, total, esp_first, esp_last, root_first, root_last))
    return 0


if __name__ == '__main__':
    sys.exit(main())
