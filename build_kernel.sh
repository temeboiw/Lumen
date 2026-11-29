#!/bin/sh
# Builds the NT-style kernel-mode images: ntoskrnl.exe, hal.dll, bootvid.dll, drivers\*.sys
set -e
cd "$(dirname "$0")"
B=build; mkdir -p $B/sys
CF="-target x86_64-unknown-windows -ffreestanding -fno-stack-protector -mno-red-zone -mgeneral-regs-only -mno-stack-arg-probe -fno-unwind-tables -fno-asynchronous-unwind-tables -O2 -Wall -Wno-unused-function"
LF="/nodefaultlib /fixed:no /dynamicbase /base:0x140000000"

# import libraries from the export definitions (circular imports between ntoskrnl and hal are fine)
for m in ntoskrnl:kernel hal:hal bootvid:bootvid; do
  n=${m%%:*}; d=${m##*:}
  lld-link /lib /machine:x64 /def:$d/$n.def /out:$B/$n.lib >/dev/null
done

# hal.dll
clang $CF -c hal/hal.c -o $B/hal.o
lld-link /dll /noentry /subsystem:native $LF /def:hal/hal.def /out:$B/hal.dll /implib:$B/hal_self.lib $B/hal.o

# bootvid.dll
clang $CF -c bootvid/bootvid.c -o $B/bootvid.o
lld-link /dll /noentry /subsystem:native $LF /def:bootvid/bootvid.def /out:$B/bootvid.dll /implib:$B/bootvid_self.lib $B/bootvid.o $B/hal.lib $B/ntoskrnl.lib

# ntoskrnl.exe
OBJS=""
for f in lib arch mem input proc syscall ramfs kmain; do clang $CF -c kernel/$f.c -o $B/k_$f.o; OBJS="$OBJS $B/k_$f.o"; done
clang $CF -c kernel/entry.S -o $B/k_entry.o
lld-link /subsystem:native /entry:KiSystemStartup $LF /def:kernel/ntoskrnl.def /out:$B/ntoskrnl.exe /implib:$B/ntoskrnl_self.lib $B/k_entry.o $OBJS $B/hal.lib $B/bootvid.lib

# drivers
clang $CF -c drivers/i8042prt.c -o $B/i8042prt.o
lld-link /dll /subsystem:native /entry:DriverEntry $LF /out:$B/sys/i8042prt.sys $B/i8042prt.o $B/ntoskrnl.lib $B/hal.lib
ls -la $B/ntoskrnl.exe $B/hal.dll $B/bootvid.dll $B/sys/i8042prt.sys
