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
mc $B/ntoskrnl.exe $B/hal.dll $B/bootvid.dll $S/
mc $B/sys/i8042prt.sys $B/sys/basicdisplay.sys $B/sys/bochsvga.sys $B/sys/viogpudo.sys $B/sys/nvprobe.sys $S/drivers/
mc $B/config/bootdrivers.txt $B/config/bootfiles.txt $S/config/
for e in smss cmd explorer systeminfo hello plasma stars lspci dxdiag w32hello w32crt w32fs w32res w32adv w32bad w32thread w32eh w32ldr w32ldr32 w64unwind; do mc $B/user/$e.exe $S/; done
mc $B/win32/kernel32.dll $B/win32/ntdll.dll $B/win32/advapi32.dll $B/win32/ole32.dll $B/win32/oleaut32.dll $B/win32/user32.dll $S/
mc $B/win32/w32ldrdll.dll $B/win32/w32ldrdll2.dll $B/win32/w32ldrdll3.dll $S/
mc $B/syswow/w32ldrdll.dll $B/syswow/w32ldrdll2.dll $B/syswow/w32ldrdll3.dll ::/Windows/SysWOW64/
mc $B/syswow/ntdll.dll $B/syswow/kernel32.dll $B/syswow/advapi32.dll $B/syswow/ole32.dll $B/syswow/oleaut32.dll $B/syswow/user32.dll ::/Windows/SysWOW64/
mc $B/syswow/crypt32.dll $B/syswow/cryptbase.dll $B/syswow/msasn1.dll $B/syswow/cryptnet.dll $B/syswow/drvstore.dll $B/syswow/devobj.dll $B/syswow/wldp.dll $B/syswow/wintrust.dll $B/syswow/api-ms-win-appmodel-runtime-l1-1-2.dll $B/syswow/shell32.dll ::/Windows/SysWOW64/
mc $B/syswow/bcrypt.dll $B/syswow/rpcrt4.dll $B/syswow/setupapi.dll $B/syswow/sfc.dll $B/syswow/shlwapi.dll $B/syswow/userenv.dll $B/syswow/version.dll $B/syswow/winhttp.dll $B/syswow/msi.dll ::/Windows/SysWOW64/
mc user/readme.txt ::/readme.txt
for f in extras/*; do
  if [ -f "$f" ]; then mc "$f" $S/; fi
  if [ -d "$f" ]; then mc -s "$f" $S/; fi
done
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
