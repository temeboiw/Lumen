#!/bin/sh
# LUMEN OS (NT-style) build script. Needs: clang, lld (lld-link), xorriso, mtools.
# Works in proot / proot-distro / Termux: userspace tools only, no root, no mounts, no loop devices.
set -e
cd "$(dirname "$0")"
B=build; mkdir -p $B/user
. tools/env.sh
check_toolchain
check_iso_tools            # fail now, not after the whole compile
echo "== toolchain: $CLANG | $LLD_LINK"

# 1. boot manager (bootmgfw.efi / BOOTX64.EFI)
echo "== [1/5] boot manager"
$CLANG -target x86_64-unknown-windows -ffreestanding -fshort-wchar -mno-red-zone -fno-stack-protector -mno-stack-arg-probe -O2 -Wall -Wno-unused-function -c boot/loader.c -o $B/loader.o
$LLD_LINK /subsystem:efi_application /entry:efi_main /nodefaultlib /out:$B/BOOTX64.EFI $B/loader.o

# 2. kernel-mode images: ntoskrnl.exe, hal.dll, bootvid.dll, drivers\*.sys
echo "== [2/5] kernel-mode images"
sh build_kernel.sh

# 3. user-mode executables (PE, Windows x64 ABI)
echo "== [3/5] user-mode programs"
UF="-target x86_64-unknown-windows -ffreestanding -fno-stack-protector -mno-red-zone -mgeneral-regs-only -mno-stack-arg-probe -fno-builtin -fno-unwind-tables -fno-asynchronous-unwind-tables -O2 -Wall -Wno-unused-function"
$CLANG $UF -c user/lib.c -o $B/user/lib.o
for pair in smss:smss sh:cmd desk:explorer sysinfo:systeminfo hello:hello plasma:plasma stars:stars lspci:lspci dxdiag:dxdiag; do
  src=${pair%%:*}; out=${pair##*:}
  $CLANG $UF -c user/$src.c -o $B/user/$src.o
  $LLD_LINK /subsystem:console /entry:mainCRTStartup /nodefaultlib /base:0x140000000 /fixed /out:$B/user/$out.exe $B/user/lib.o $B/user/$src.o
done

# 3b. Win32 layer (milestone 1): kernel32.dll built from Lumen source + exes that import it like any Windows program
echo "== [3b] win32: kernel32.dll + test programs"
mkdir -p $B/win32
$CLANG $UF -c win32/kernel32.c -o $B/win32/kernel32.o
$LLD_LINK /dll /noentry /nodefaultlib /subsystem:console /base:0x180000000 /fixed /dynamicbase:no /def:win32/kernel32.def /out:$B/win32/kernel32.dll /implib:$B/win32/kernel32.lib $B/win32/kernel32.o
$LLD_LINK /lib /machine:x64 /def:win32/badk32.def /out:$B/win32/badk32.lib >/dev/null
for t in w32hello:kernel32 w32crt:kernel32 w32fs:kernel32 w32bad:badk32; do
  src=${t%%:*}; lib=${t##*:}
  $CLANG $UF -c user/$src.c -o $B/win32/$src.o
  $LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/$src.exe $B/win32/$src.o $B/win32/$lib.lib
done

# 4. boot configuration files
echo "== [4/5] boot configuration"
mkdir -p $B/config
cat > $B/config/bootdrivers.txt <<'EOT'
# boot-start drivers, loaded from \Windows\System32\drivers by the boot manager
i8042prt.sys
basicdisplay.sys
bochsvga.sys
viogpudo.sys
nvprobe.sys
EOT
cat > $B/config/bootfiles.txt <<'EOT'
# files preloaded into the RAM disk (C:\)
\Windows\System32\ntoskrnl.exe
\Windows\System32\hal.dll
\Windows\System32\bootvid.dll
\Windows\System32\drivers\i8042prt.sys
\Windows\System32\drivers\basicdisplay.sys
\Windows\System32\drivers\bochsvga.sys
\Windows\System32\drivers\viogpudo.sys
\Windows\System32\drivers\nvprobe.sys
\Windows\System32\config\bootdrivers.txt
\Windows\System32\smss.exe
\Windows\System32\cmd.exe
\Windows\System32\explorer.exe
\Windows\System32\systeminfo.exe
\Windows\System32\hello.exe
\Windows\System32\plasma.exe
\Windows\System32\stars.exe
\Windows\System32\lspci.exe
\Windows\System32\dxdiag.exe
\Windows\System32\kernel32.dll
\Windows\System32\w32hello.exe
\Windows\System32\w32crt.exe
\Windows\System32\w32fs.exe
\Windows\System32\w32bad.exe
\readme.txt
EOT

# 5. boot volume image + ISO
echo "== [5/5] boot volume + ISO"
sh tools/mkiso.sh
