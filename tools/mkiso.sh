#!/bin/sh
# Builds lumen.iso: El Torito UEFI boot image (FAT) with a Windows-style tree, USB-hybrid (GPT).
# mtools + xorriso only: no mount, no loop device, no root -> works inside proot.
set -e
cd "$(dirname "$0")/.."
B=build; mkdir -p $B
. tools/env.sh
check_iso_tools

rm -rf iso && mkdir -p iso/EFI
IMG=$B/efiboot.img
rm -f $IMG
EXTRA_KB=$(du -sk extras 2>/dev/null | cut -f1); [ -n "$EXTRA_KB" ] || EXTRA_KB=0
IMG_MB=$(( 16 + EXTRA_KB / 512 + 8 ))              # room for everything in extras/ (twice: ESP copy + slack)
dd if=/dev/zero of=$IMG bs=1048576 count=$IMG_MB 2>/dev/null
mformat -i $IMG -v LUMENESP ::
for d in EFI EFI/BOOT EFI/LUMEN Windows Windows/System32 Windows/System32/drivers Windows/System32/config Windows/SysWOW64; do mmd -i $IMG ::/$d; done
mc() { mcopy -i $IMG "$@" </dev/null; }      # stdin closed: mtools can never block on an overwrite prompt
mc $B/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI
mc $B/BOOTX64.EFI ::/EFI/LUMEN/bootmgfw.efi
S=::/Windows/System32
# Phase 1 MM v2 regression executable must be present in the boot image.
[ -s "$B/user/testos.exe" ] || die "missing build/user/testos.exe; run build.sh first"
for f in "$B/user/w32ldr.exe" "$B/user/w32ldr32.exe" "$B/win32/w32ldrdll.dll" "$B/win32/w32ldrdll2.dll" "$B/syswow/w32ldrdll.dll" "$B/syswow/w32ldrdll2.dll"; do [ -s "$f" ] || die "missing loader regression fixture: $f; run build.sh first"; done
mc $B/ntoskrnl.exe $B/hal.dll $B/bootvid.dll $S/
mc $B/sys/i8042prt.sys $B/sys/basicdisplay.sys $B/sys/bochsvga.sys $B/sys/viogpudo.sys $B/sys/nvprobe.sys $S/drivers/
mc $B/config/bootdrivers.txt $B/config/bootfiles.txt $S/config/
# Package every executable and DLL produced by the build; no per-program copy list to maintain.
# one mcopy per directory instead of one per file: each call re-reads the FAT, which dominated the time
mc_all() { dest=$1; shift; set -- $(for f in "$@"; do [ -f "$f" ] && printf '%s\n' "$f"; done); [ $# -eq 0 ] || mc "$@" "$dest"; }
mc_all "$S/" "$B"/user/*.exe "$B"/win32/*.dll
mc_all ::/Windows/SysWOW64/ "$B"/syswow/*.dll
mc user/readme.txt ::/readme.txt
mc_all "$S/" extras/*
for f in extras/*; do if [ -d "$f" ]; then mc -s "$f" $S/; fi; done
cp $IMG iso/EFI/efiboot.img
if ! $XORRISO -as mkisofs -R -J -V LUMEN_OS \
  -e EFI/efiboot.img -no-emul-boot \
  -append_partition 2 0xef $IMG -appended_part_as_gpt \
  -o lumen.iso iso >$B/xorriso.log 2>&1; then
  cat $B/xorriso.log >&2
  die "xorriso failed (log above)"
fi
tail -2 $B/xorriso.log
[ -s lumen.iso ] || die "lumen.iso was not created"
ls -la lumen.iso
