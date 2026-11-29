#!/bin/sh
# Builds lumen.iso: El Torito UEFI boot image (FAT) with a Windows-style tree, USB-hybrid (GPT).
set -e
B=build
rm -rf iso && mkdir -p iso/EFI
IMG=$B/efiboot.img
rm -f $IMG
dd if=/dev/zero of=$IMG bs=1M count=16 2>/dev/null
mformat -i $IMG -v LUMENESP ::
for d in EFI EFI/BOOT EFI/LUMEN Windows Windows/System32 Windows/System32/drivers Windows/System32/config; do mmd -i $IMG ::/$d; done
mcopy -i $IMG $B/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI
mcopy -i $IMG $B/BOOTX64.EFI ::/EFI/LUMEN/bootmgfw.efi
S=::/Windows/System32
mcopy -i $IMG $B/ntoskrnl.exe $B/hal.dll $B/bootvid.dll $S/
mcopy -i $IMG $B/sys/i8042prt.sys $S/drivers/
mcopy -i $IMG $B/config/bootdrivers.txt $B/config/bootfiles.txt $S/config/
mcopy -i $IMG $B/config/bootdrivers.txt $S/config/bootdrivers.txt 2>/dev/null || true
for e in smss cmd explorer systeminfo hello plasma stars; do mcopy -i $IMG $B/user/$e.exe $S/; done
mcopy -i $IMG user/readme.txt ::/readme.txt
cp $IMG iso/EFI/efiboot.img
xorriso -as mkisofs -R -J -V LUMEN_OS \
  -e EFI/efiboot.img -no-emul-boot \
  -append_partition 2 0xef $IMG -appended_part_as_gpt \
  -o lumen.iso iso 2>&1 | tail -2
ls -la lumen.iso
