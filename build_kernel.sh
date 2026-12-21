#!/bin/sh
# Builds the NT-style kernel-mode images: ntoskrnl.exe, hal.dll, bootvid.dll, drivers\\*.sys
# Works in proot / proot-distro / Termux (userspace tools only).
set -e
cd "$(dirname "$0")"
B=build; mkdir -p $B/sys
. tools/env.sh
check_toolchain
CF="-target x86_64-unknown-windows -ffreestanding -fno-stack-protector -mno-red-zone -mgeneral-regs-only -mno-stack-arg-probe -fno-unwind-tables -fno-asynchronous-unwind-tables -O2 -Wall -Wno-unused-function"
LF="/nodefaultlib /fixed:no /dynamicbase /base:0x140000000"

# import libraries from the export definitions (circular imports between ntoskrnl and hal are fine)
for m in ntoskrnl:kernel hal:hal bootvid:bootvid; do
  n=${m%%:*}; d=${m##*:}
  $LLD_LINK /lib /machine:x64 /def:$d/$n.def /out:$B/$n.lib >/dev/null
done

# hal.dll
$CLANG $CF -c hal/hal.c -o $B/hal.o
$LLD_LINK /dll /noentry /subsystem:native $LF /def:hal/hal.def /out:$B/hal.dll /implib:$B/hal_self.lib $B/hal.o

# bootvid.dll
$CLANG $CF -c bootvid/bootvid.c -o $B/bootvid.o
$LLD_LINK /dll /noentry /subsystem:native $LF /def:bootvid/bootvid.def /out:$B/bootvid.dll /implib:$B/bootvid_self.lib $B/bootvid.o $B/hal.lib $B/ntoskrnl.lib

# ntoskrnl.exe (wow64.c provides the width-correct PE32 inspection boundary)
OBJS=""
for f in lib arch mem input proc syscall ramfs ntfs ntfs_log ntio pool pci blk dxgkrnl wow64 ldr kmain; do OBJS="$OBJS $B/k_$f.o"; done
for f in lib arch mem input proc syscall ramfs ntfs ntfs_log ntio pool pci blk dxgkrnl wow64 ldr kmain; do
( $CLANG $CF -c kernel/$f.c -o $B/k_$f.o ) & pjob $!
done
pwait
$CLANG $CF -c kernel/entry.S -o $B/k_entry.o
$LLD_LINK /subsystem:native /entry:KiSystemStartup $LF /def:kernel/ntoskrnl.def /out:$B/ntoskrnl.exe /implib:$B/ntoskrnl_self.lib $B/k_entry.o $OBJS $B/hal.lib $B/bootvid.lib

# disk class driver
$CLANG $CF -c drivers/disk.c -o $B/disk.o
$LLD_LINK /dll /subsystem:native /entry:DriverEntry $LF /out:$B/sys/disk.sys $B/disk.o $B/ntoskrnl.lib $B/hal.lib

# controller and device drivers
$CLANG $CF -c drivers/i8042prt.c -o $B/i8042prt.o
$LLD_LINK /dll /subsystem:native /entry:DriverEntry $LF /out:$B/sys/i8042prt.sys $B/i8042prt.o $B/ntoskrnl.lib $B/hal.lib
$CLANG $CF -c drivers/basicdisplay.c -o $B/basicdisplay.o
$LLD_LINK /dll /subsystem:native /entry:DriverEntry $LF /out:$B/sys/basicdisplay.sys $B/basicdisplay.o $B/ntoskrnl.lib $B/hal.lib
for d in bochsvga viogpudo nvprobe viostor storahci stornvme; do
(
  $CLANG $CF -c drivers/$d.c -o $B/$d.o
  $LLD_LINK /dll /subsystem:native /entry:DriverEntry $LF /out:$B/sys/$d.sys $B/$d.o $B/ntoskrnl.lib $B/hal.lib
) & pjob $!
done
pwait
ls -la $B/ntoskrnl.exe $B/hal.dll $B/bootvid.dll $B/sys/disk.sys $B/sys/i8042prt.sys $B/sys/basicdisplay.sys $B/sys/bochsvga.sys $B/sys/viogpudo.sys $B/sys/nvprobe.sys $B/sys/viostor.sys $B/sys/storahci.sys $B/sys/stornvme.sys
