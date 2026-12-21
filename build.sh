#!/bin/sh
# LUMEN OS (NT-style) build script. Needs: clang, lld (lld-link), mtools, dosfstools, ntfs-3g, gdisk.
# Works in proot / proot-distro / Termux: userspace tools only, no root, no mounts, no loop devices.
set -e
cd "$(dirname "$0")"
B=build; mkdir -p $B/user
. tools/env.sh
check_toolchain
check_disk_tools           # fail now, not after the whole compile
echo "== toolchain: $CLANG | $LLD_LINK"
python3 tools/gen_w32_stubs.py            # kernel32/advapi32/ole32/user32 additions + stub DLLs for NVIDIA's installer modules

# 1. boot manager (bootmgfw.efi / BOOTX64.EFI)
echo "== [1/5] boot manager"
$CLANG -target x86_64-unknown-windows -ffreestanding -fshort-wchar -mno-red-zone -fno-stack-protector -mno-stack-arg-probe -O2 -Wall -Wno-unused-function -c boot/loader.c -o $B/loader.o
$CLANG -target x86_64-unknown-windows -ffreestanding -fshort-wchar -mno-red-zone -fno-stack-protector -mno-stack-arg-probe -O2 -Wall -Wno-unused-function -c boot/ntfs_ro.c -o $B/ntfs_ro.o
$LLD_LINK /subsystem:efi_application /entry:efi_main /nodefaultlib /out:$B/BOOTX64.EFI $B/loader.o $B/ntfs_ro.o

# 2. kernel-mode images: ntoskrnl.exe, hal.dll, bootvid.dll, drivers\*.sys
echo "== [2/5] kernel-mode images"
sh build_kernel.sh

# 3. user-mode executables (PE, Windows x64 ABI)
echo "== [3/5] user-mode programs"
UF="-target x86_64-unknown-windows -ffreestanding -fno-stack-protector -mno-red-zone -mgeneral-regs-only -mno-stack-arg-probe -fno-builtin -fno-unwind-tables -fno-asynchronous-unwind-tables -O2 -Wall -Wno-unused-function"
$CLANG $UF -c user/lib.c -o $B/user/lib.o
$CLANG $UF -c user/shcore.c -o $B/user/shcore.o      # the command interpreter shared by cmd.exe and the desktop's Command Prompt
for pair in smss:smss winlogon:winlogon sh:cmd desk:explorer sysinfo:systeminfo hello:hello plasma:plasma stars:stars lspci:lspci dxdiag:dxdiag ntfstest:ntfstest; do
(
  src=${pair%%:*}; out=${pair##*:}
  extra=""; case $src in sh|desk) extra=$B/user/shcore.o ;; esac
  $CLANG $UF -c user/$src.c -o $B/user/$src.o
  $LLD_LINK /subsystem:console /entry:mainCRTStartup /nodefaultlib /base:0x140000000 /fixed /out:$B/user/$out.exe $B/user/lib.o $B/user/$src.o $extra
) & pjob $!
done
pwait

# 3b. Win32 layer (milestone 1): kernel32.dll built from Lumen source + exes that import it like any Windows program
echo "== [3b] win32: kernel32.dll + test programs"
mkdir -p $B/win32
$CLANG $UF -c win32/kernel32.c -o $B/win32/kernel32.o
$LLD_LINK /dll /noentry /nodefaultlib /subsystem:console /base:0x180000000 /fixed /dynamicbase:no /def:win32/kernel32.def /out:$B/win32/kernel32.dll /implib:$B/win32/kernel32.lib $B/win32/kernel32.o
# Native x64 ntdll: PE exception-directory lookup and UNWIND_INFO processing.
$CLANG $UF -c win32/ntdll_x64.c -o $B/win32/ntdll_x64.o
$LLD_LINK /dll /noentry /nodefaultlib /subsystem:console /base:0x180500000 /fixed /dynamicbase:no /def:win32/ntdll_x64.def /out:$B/win32/ntdll.dll /implib:$B/win32/ntdll.lib $B/win32/ntdll_x64.o
$LLD_LINK /lib /machine:x64 /def:win32/badk32.def /out:$B/win32/badk32.lib >/dev/null
for t in w32hello:kernel32 w32crt:kernel32 w32fs:kernel32 w32res:kernel32 w32bad:badk32 w32thread:kernel32 testos:kernel32; do
(
  src=${t%%:*}; lib=${t##*:}
  $CLANG $UF -c user/$src.c -o $B/win32/$src.o
  $LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/$src.exe $B/win32/$src.o $B/win32/$lib.lib
) & pjob $!
done
pwait
$CLANG $UF -funwind-tables -fasynchronous-unwind-tables -c user/w64unwind.c -o $B/win32/w64unwind.o
$LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/w64unwind.exe $B/win32/w64unwind.o $B/win32/kernel32.lib $B/win32/ntdll.lib
$CLANG $UF -c user/ntapitest.c -o $B/win32/ntapitest.o
$LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/ntapitest.exe $B/win32/ntapitest.o $B/win32/kernel32.lib $B/win32/ntdll.lib
$CLANG $UF -c user/k32filetest.c -o $B/win32/k32filetest.o
$LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/k32filetest.exe $B/win32/k32filetest.o $B/win32/kernel32.lib

# 3c. Registry, COM and automation compatibility DLLs.
echo "== [3c] win32: advapi32 ole32 oleaut32"
for d in advapi32:0x180100000 ole32:0x180200000 oleaut32:0x180300000; do
(
  n=${d%%:*}; base=${d##*:}; up=$(echo $n | tr a-z A-Z)
  $CLANG $UF -DBUILD_$up -c win32/w32_extra.c -o $B/win32/$n.o
  $LLD_LINK /dll /noentry /nodefaultlib /subsystem:console /base:$base /fixed /dynamicbase:no /def:win32/$n.def /out:$B/win32/$n.dll /implib:$B/win32/$n.lib $B/win32/$n.o
) & pjob $!
done
pwait
# The USER32 window manager is a separate implementation; retain only the remaining compatibility exports.
$CLANG $UF -DBUILD_USER32 -c win32/w32_extra.c -o $B/win32/user32_compat.o
$CLANG $UF -c win32/user32.c -o $B/win32/user32.o
$LLD_LINK /dll /noentry /nodefaultlib /subsystem:console /base:0x180400000 /fixed /dynamicbase:no /def:win32/user32.def /out:$B/win32/user32.dll /implib:$B/win32/user32.lib $B/win32/user32.o $B/win32/user32_compat.o
# Native x64 GDI32 software rasterizer.
$CLANG $UF -c win32/gdi32.c -o $B/win32/gdi32.o
$LLD_LINK /dll /noentry /nodefaultlib /subsystem:console /base:0x180700000 /fixed /dynamicbase:no /def:win32/gdi32.def /out:$B/win32/gdi32.dll /implib:$B/win32/gdi32.lib $B/win32/gdi32.o
$LLD_LINK /lib /machine:x64 /def:win32/user32.def /out:$B/win32/user32.lib >/dev/null
$LLD_LINK /lib /machine:x64 /def:win32/gdi32.def /out:$B/win32/gdi32.lib >/dev/null
$CLANG $UF -c win32/comctl32.c -o $B/win32/comctl32.o
$LLD_LINK /dll /noentry /nodefaultlib /subsystem:console /base:0x180800000 /fixed /dynamicbase:no /def:win32/comctl32.def /out:$B/win32/comctl32.dll /implib:$B/win32/comctl32.lib $B/win32/comctl32.o $B/win32/user32.lib $B/win32/gdi32.lib
# 3d. SysWOW64 x86 DLLs: separate I386 PE32 images.
echo "== [3d] SysWOW64: x86 kernel32 / advapi32 / ole32 / oleaut32 / user32"
mkdir -p $B/syswow
WF="-target i686-unknown-windows -ffreestanding -fno-omit-frame-pointer -fno-stack-protector -fno-builtin -fno-unwind-tables -fno-asynchronous-unwind-tables -O2 -Wall -Wno-unused-function"
$CLANG $WF -c win32/compiler_rt_x86.c -o $B/syswow/compiler_rt.o
$CLANG $WF -c win32/ntdll_x86.c -o $B/syswow/ntdll.o
$LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:0x50000000 /fixed /dynamicbase:no /kill-at /def:win32/ntdll_x86.def /out:$B/syswow/ntdll.dll $B/syswow/ntdll.o
$CLANG $WF -c win32/kernel32.c -o $B/syswow/kernel32.o
$LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:0x60000000 /fixed /dynamicbase:no /kill-at /def:win32/kernel32.def /out:$B/syswow/kernel32.dll $B/syswow/kernel32.o $B/syswow/compiler_rt.o
for d in advapi32:0x61000000 ole32:0x63000000 oleaut32:0x64000000; do
(
  n=${d%%:*}; base=${d##*:}; up=$(echo $n | tr a-z A-Z)
  $CLANG $WF -DBUILD_$up -c win32/w32_extra.c -o $B/syswow/$n.o
  DEF=win32/$n.def
  if [ "$n" = oleaut32 ]; then DEF=win32/oleaut32_x86.def; fi
  $LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:$base /fixed /dynamicbase:no /kill-at /def:$DEF /out:$B/syswow/$n.dll $B/syswow/$n.o $B/syswow/compiler_rt.o
) & pjob $!
done
pwait
$CLANG $WF -DBUILD_USER32 -c win32/w32_extra.c -o $B/syswow/user32_compat.o
$CLANG $WF -c win32/user32.c -o $B/syswow/user32.o
$LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:0x62000000 /fixed /dynamicbase:no /kill-at /def:win32/user32.def /out:$B/syswow/user32.dll $B/syswow/user32.o $B/syswow/user32_compat.o $B/syswow/compiler_rt.o
$CLANG $WF -c win32/gdi32.c -o $B/syswow/gdi32.o
$LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:0x65000000 /fixed /dynamicbase:no /kill-at /def:win32/gdi32.def /out:$B/syswow/gdi32.dll $B/syswow/gdi32.o $B/syswow/compiler_rt.o
$LLD_LINK /lib /machine:x86 /def:win32/user32.def /out:$B/syswow/user32.lib >/dev/null
$LLD_LINK /lib /machine:x86 /def:win32/gdi32.def /out:$B/syswow/gdi32.lib >/dev/null
$CLANG $WF -c win32/comctl32.c -o $B/syswow/comctl32.o
ALT_COMCTL=""; for f in RegisterClassW:4 DefWindowProcW:16 SendMessageW:16 InvalidateRect:12 GetClientRect:8 BeginPaint:8 EndPaint:8 FillRect:12 TextOutW:20 CreateSolidBrush:4 DeleteObject:4 SetPixelV:16 GetObjectW:12 GetBitmapBits:12 CreateBitmap:20 GetIconInfo:8 LoadImageW:24 DestroyIcon:4 DestroyCursor:4 GetSysColor:4 GetWindowLongW:8 GetParent:4; do ALT_COMCTL="$ALT_COMCTL /alternatename:__imp__${f%%:*}@${f##*:}=__imp__${f%%:*}"; done
$LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:0x2E000000 /fixed /dynamicbase:no /kill-at $ALT_COMCTL /def:win32/comctl32.def /out:$B/syswow/comctl32.dll $B/syswow/comctl32.o $B/syswow/user32.lib $B/syswow/gdi32.lib $B/syswow/compiler_rt.o
$LLD_LINK /lib /machine:x86 /def:win32/kernel32.def /out:$B/syswow/kernel32.lib >/dev/null
$LLD_LINK /lib /machine:x86 /def:win32/ntdll_x86.def /out:$B/syswow/ntdll.lib >/dev/null
$LLD_LINK /lib /machine:x86 /def:win32/advapi32.def /out:$B/syswow/advapi32.lib >/dev/null
$LLD_LINK /lib /machine:x86 /def:win32/user32.def /out:$B/syswow/user32.lib >/dev/null
$CLANG $WF -c user/ntapitest.c -o $B/syswow/ntapitest.o
ALT_NTAPI=""; for f in GetStdHandle:4 WriteFile:20 ExitProcess:4 NtCreateFile:44 NtOpenFile:24 NtReadFile:36 NtWriteFile:36 NtQueryDirectoryFile:44 NtQueryInformationFile:20 NtSetInformationFile:20 NtFlushBuffersFile:8 NtClose:4; do ALT_NTAPI="$ALT_NTAPI /alternatename:__imp__${f%%:*}@${f##*:}=__imp__${f%%:*}"; done
$LLD_LINK /machine:x86 /subsystem:console /entry:w32start /nodefaultlib /base:0x00400000 /fixed $ALT_NTAPI /out:$B/user/ntapitest32.exe $B/syswow/ntapitest.o $B/syswow/kernel32.lib $B/syswow/ntdll.lib
$CLANG $WF -c user/k32filetest.c -o $B/syswow/k32filetest.o
ALT_K32FILE=""; for f in GetStdHandle:4 WriteFile:20 ExitProcess:4 CreateFileW:28 ReadFile:20 CloseHandle:4 SetFilePointerEx:20 GetFileSizeEx:8 GetFileSize:8 GetFileAttributesW:4 GetFileAttributesExW:12 SetEndOfFile:4 SetFilePointer:16 FlushFileBuffers:4 DeleteFileW:4 FindFirstFileW:8 FindClose:4 CreateDirectoryW:8 RemoveDirectoryW:4 MoveFileW:8 MoveFileExW:12; do ALT_K32FILE="$ALT_K32FILE /alternatename:__imp__${f%%:*}@${f##*:}=__imp__${f%%:*}"; done
$LLD_LINK /machine:x86 /subsystem:console /entry:w32start /nodefaultlib /base:0x00400000 /fixed $ALT_K32FILE /out:$B/user/k32filetest32.exe $B/syswow/k32filetest.o $B/syswow/kernel32.lib

# 3d2. SysWOW64 crypto / trust / device-store family (win32/w32_crypt.c, one source, ten DLLs)
# Bases must lie in 0x24000000-0x4C000000: that is the only window the run-time loader (kernel/ldr.c ldr_range_ok) allows an x86 DLL outside the boot-time images.
echo "== [3d2] SysWOW64: crypt32 cryptbase msasn1 cryptnet drvstore devobj wldp wintrust appmodel shell32"
for d in \
  crypt32:0x40000000:crypt32 \
  cryptbase:0x41000000:cryptbase \
  msasn1:0x42000000:msasn1 \
  cryptnet:0x43000000:cryptnet \
  drvstore:0x44000000:drvstore \
  devobj:0x45000000:devobj \
  wldp:0x46000000:wldp \
  wintrust:0x47000000:wintrust \
  appmodel:0x48000000:api-ms-win-appmodel-runtime-l1-1-2 \
  shell32:0x49000000:shell32; do
(
  n=${d%%:*}; rest=${d#*:}; base=${rest%%:*}; outname=${rest#*:}; up=$(echo $n | tr a-z A-Z)
  case $n in
    crypt32)   EXP="CertOpenStore CertOpenSystemStoreW CertCloseStore CertEnumCertificatesInStore CertFindCertificateInStore CertGetIssuerCertificateFromStore CertDuplicateCertificateContext CertFreeCertificateContext CertGetCertificateContextProperty CertAddCertificateContextToStore CertFindExtension CertGetNameStringA CertGetCertificateChain CertFreeCertificateChain CertCreateCertificateChainEngine CertFreeCertificateChainEngine CertVerifyCertificateChainPolicy CryptDecodeObjectEx CryptQueryObject CryptMsgClose CryptMsgGetParam PFXImportCertStore CryptStringToBinaryA" ;;
    cryptbase) EXP="SystemFunction040 SystemFunction041" ;;
    msasn1)    EXP="ASN1_CloseModule" ;;
    cryptnet)  EXP="CryptGetObjectUrl CryptRetrieveObjectByUrlW" ;;
    drvstore)  EXP="LumenDrvStoreStub" ;;
    devobj)    EXP="LumenDevObjStub" ;;
    wldp)      EXP="WldpGetLockdownPolicy WldpIsDynamicCodePolicyEnabled WldpQueryDynamicCodeTrust" ;;
    wintrust)  EXP="WinVerifyTrust WinVerifyTrustEx WTHelperProvDataFromStateData WTHelperGetProvSignerFromChain WTHelperGetProvCertFromChain" ;;
    shell32)   EXP="SHGetFolderPathW SHGetKnownFolderPath ShellExecuteExW ExtractIconW SHBrowseForFolderW SHGetPathFromIDListW SHGetFileInfoW SHFileOperationW" ;;
    appmodel)  EXP="GetCurrentPackageId GetCurrentPackageFullName GetCurrentPackageFamilyName GetCurrentPackagePath GetCurrentApplicationUserModelId" ;;
  esac
  { printf 'LIBRARY %s.dll\nEXPORTS\n' "$outname"; for e in $EXP; do printf '    %s\n' "$e"; done; } > $B/win32/crypt_$n.def
  $CLANG $WF -DBUILD_$up -c win32/w32_crypt.c -o $B/syswow/crypt_$n.o
  $LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:$base /fixed /dynamicbase:no /kill-at /def:$B/win32/crypt_$n.def /out:$B/syswow/$outname.dll $B/syswow/crypt_$n.o
) & pjob $!
done
pwait

# 3d3. SysWOW64: DLLs that NVIDIA's installer imports and Lumen did not have at all (win32/w32_stub.c, generated; bases 0x25000000-0x2D000000 stay inside the loader's window)
echo "== [3d3] SysWOW64: $(cut -d: -f1 win32/stub_dlls.txt | tr '\n' ' ')"
for d in $(cat win32/stub_dlls.txt); do
  [ "${d%%:*}" = comctl32 ] && continue
(
  n=${d%%:*}; base=${d#*:}; up=$(echo $n | tr a-z A-Z)
  $CLANG $WF -DBUILD_$up -c win32/w32_stub.c -o $B/syswow/stub_$n.o
  $LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:$base /fixed /dynamicbase:no /kill-at /def:win32/stub_$n.def /out:$B/syswow/$n.dll $B/syswow/stub_$n.o
) & pjob $!
done
pwait

# x86 C++ EH establisher, ntdll dispatch and RtlUnwind regression test (SysWOW64).
$CLANG $WF -c user/w32eh.c -o $B/syswow/w32eh.o
$LLD_LINK /machine:x86 /subsystem:console /entry:w32start /nodefaultlib /base:0x14000000 /fixed \
  /alternatename:__imp__GetStdHandle@4=__imp__GetStdHandle \
  /alternatename:__imp__WriteFile@20=__imp__WriteFile \
  /alternatename:__imp__RaiseException@16=__imp__RaiseException \
  /alternatename:__imp__RtlUnwind@16=__imp__RtlUnwind \
  /alternatename:__imp__RtlDispatchException@8=__imp__RtlDispatchException \
  /alternatename:__imp__ExitProcess@4=__imp__ExitProcess \
  /out:$B/user/w32eh.exe $B/syswow/w32eh.o $B/syswow/kernel32.lib $B/syswow/ntdll.lib

$LLD_LINK /lib /machine:x64 /def:win32/oleaut32_ord.def /out:$B/win32/oleaut32_ord.lib >/dev/null
$CLANG $UF -c user/w32adv.c -o $B/win32/w32adv.o
$LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/w32adv.exe $B/win32/w32adv.o $B/win32/kernel32.lib $B/win32/advapi32.lib $B/win32/ole32.lib $B/win32/user32.lib $B/win32/oleaut32_ord.lib

# 3e. run-time loader (LoadLibrary) self-test: w32ldr.exe + three test DLLs, for x64 and for I386 (SysWOW64)
echo "== [3e] run-time loader tests"
cat > $B/win32/w32ldrdll1.def <<'EOT'
LIBRARY w32ldrdll.dll
EXPORTS
    W32LdrAdd
    W32LdrAttaches
    W32LdrFwd = kernel32.GetCurrentProcessId
EOT
cat > $B/win32/w32ldrdll2.def <<'EOT'
LIBRARY w32ldrdll2.dll
EXPORTS
    W32LdrAdd3
EOT
cat > $B/win32/w32ldrdll3.def <<'EOT'
LIBRARY w32ldrdll3.dll
EXPORTS
    DllMain
EOT
for v in 1:w32ldrdll 2:w32ldrdll2 3:w32ldrdll3; do
  id=${v%%:*}; n=${v##*:}
  $CLANG $UF -DDLL_ID=$id -c user/w32ldrdll.c -o $B/win32/$n.o
  extra=""; [ "$id" = 2 ] && extra="$B/win32/w32ldrdll.lib"
  $LLD_LINK /dll /entry:DllMain /nodefaultlib /subsystem:console /fixed:no /dynamicbase /base:0x180600000 /def:$B/win32/w32ldrdll$id.def /out:$B/win32/$n.dll /implib:$B/win32/$n.lib $B/win32/$n.o $B/win32/kernel32.lib $extra
done
$CLANG $UF -c user/w32ldr.c -o $B/win32/w32ldr.o
$LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/w32ldr.exe $B/win32/w32ldr.o $B/win32/kernel32.lib
# I386 flavour. Stdcall imports of the undecorated import libraries are bound with /alternatename, like w32eh above.
ALT=""; for f in GetStdHandle:4 WriteFile:20 ExitProcess:4 LoadLibraryA:4 GetProcAddress:8 FreeLibrary:4 GetModuleHandleA:4 GetModuleFileNameA:12 GetLastError:0 GetCurrentProcessId:0 W32LdrAdd:8; do
  ALT="$ALT /alternatename:__imp__${f%%:*}@${f##*:}=__imp__${f%%:*}"
done
$LLD_LINK /lib /machine:x86 /def:$B/win32/w32ldrdll1.def /out:$B/syswow/w32ldrdll.lib >/dev/null
$LLD_LINK /lib /machine:x86 /def:win32/kernel32.def /out:$B/syswow/kernel32_all.lib >/dev/null
for v in 1:w32ldrdll 2:w32ldrdll2 3:w32ldrdll3; do
  id=${v%%:*}; n=${v##*:}
  $CLANG $WF -DDLL_ID=$id -c user/w32ldrdll.c -o $B/syswow/$n.o
  extra=""; [ "$id" = 2 ] && extra="$B/syswow/w32ldrdll.lib"
  $LLD_LINK /machine:x86 /dll /entry:DllMain@12 /nodefaultlib /subsystem:console /base:0x10000000 /kill-at $ALT /def:$B/win32/w32ldrdll$id.def /out:$B/syswow/$n.dll $B/syswow/$n.o $B/syswow/kernel32_all.lib $extra
done
# lld prefixes the forwarder of an I386 export with "_" ("_kernel32.X"); Windows tools do not. Patch the test DLL in place.
python3 - $B/syswow/w32ldrdll.dll <<'EOT'
import sys
p=sys.argv[1]; d=open(p,"rb").read(); o=b"_kernel32.GetCurrentProcessId\0"
open(p,"wb").write(d.replace(o,o[1:]+b"\0"))
EOT
$CLANG $WF -c user/w32ldr.c -o $B/syswow/w32ldr.o
$LLD_LINK /machine:x86 /subsystem:console /entry:w32start /nodefaultlib /base:0x14000000 /fixed $ALT /out:$B/user/w32ldr32.exe $B/syswow/w32ldr.o $B/syswow/kernel32_all.lib

# 4. boot configuration files
echo "== [4/5] boot configuration"
python3 tools/mklogo.py $B/Logo.bmp
mkdir -p $B/config
cat > $B/config/bootdrivers.txt <<'EOT'
# boot-start drivers, loaded from \Windows\System32\drivers by the boot manager
disk.sys
viostor.sys
storahci.sys
stornvme.sys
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
\Windows\System32\Logo.bmp
\Windows\System32\drivers\i8042prt.sys
\Windows\System32\drivers\basicdisplay.sys
\Windows\System32\drivers\bochsvga.sys
\Windows\System32\drivers\viogpudo.sys
\Windows\System32\drivers\nvprobe.sys
\Windows\System32\config\bootdrivers.txt
\LUMEN.MAP

\Windows\System32\kernel32.dll
\Windows\System32\ntdll.dll
\Windows\System32\w64unwind.exe
\Windows\System32\advapi32.dll
\Windows\System32\ole32.dll
\Windows\System32\oleaut32.dll
\Windows\System32\user32.dll
\Windows\System32\gdi32.dll
\Windows\System32\comctl32.dll
\Windows\SysWOW64\ntdll.dll
\Windows\SysWOW64\kernel32.dll
\Windows\SysWOW64\advapi32.dll
\Windows\SysWOW64\ole32.dll
\Windows\SysWOW64\oleaut32.dll
\Windows\SysWOW64\user32.dll
\Windows\SysWOW64\comctl32.dll
\Windows\SysWOW64\gdi32.dll
\Windows\SysWOW64\crypt32.dll
\Windows\SysWOW64\cryptbase.dll
\Windows\SysWOW64\msasn1.dll
\Windows\SysWOW64\cryptnet.dll
\Windows\SysWOW64\drvstore.dll
\Windows\SysWOW64\devobj.dll
\Windows\SysWOW64\wldp.dll
\Windows\SysWOW64\wintrust.dll
\Windows\SysWOW64\api-ms-win-appmodel-runtime-l1-1-2.dll
\Windows\SysWOW64\shell32.dll
\Windows\SysWOW64\bcrypt.dll
\Windows\SysWOW64\rpcrt4.dll
\Windows\SysWOW64\setupapi.dll
\Windows\SysWOW64\sfc.dll
\Windows\SysWOW64\shlwapi.dll
\Windows\SysWOW64\userenv.dll
\Windows\SysWOW64\version.dll
\Windows\SysWOW64\winhttp.dll
\Windows\SysWOW64\msi.dll
\Windows\System32\w32adv.exe
\Windows\System32\w32hello.exe
\Windows\System32\w32crt.exe
\Windows\System32\w32fs.exe
\Windows\System32\w32res.exe
\Windows\System32\w32bad.exe
\Windows\System32\w32thread.exe
\Windows\System32\w32eh.exe
\Windows\System32\w32ldr.exe
\Windows\System32\w32ldr32.exe
\Windows\System32\w32ldrdll.dll
\Windows\System32\w32ldrdll2.dll
\Windows\System32\w32ldrdll3.dll
\Windows\SysWOW64\w32ldrdll.dll
\Windows\SysWOW64\w32ldrdll2.dll
\Windows\SysWOW64\w32ldrdll3.dll
\readme.txt
EOT

# Every executable produced by this build is installed and preloaded automatically.
for f in "$B"/user/*.exe; do
  [ -f "$f" ] || continue
  printf '%s\n' "\\Windows\\System32\\$(basename "$f")" >> "$B/config/bootfiles.txt"
done

# files dropped into extras/ (e.g. a program to try on Lumen) are copied to \Windows\System32 and preloaded like everything else
for f in extras/*; do
  if [ -f "$f" ]; then
    dest="\\Windows\\System32\\$(basename "$f")"
    if ! grep -Fqx "$dest" "$B/config/bootfiles.txt"; then
      printf '%s\n' "$dest" >> $B/config/bootfiles.txt
    fi
    sz=$(wc -c < "$f"); if [ "$sz" -gt 8388608 ]; then echo "WARNING: extras/$(basename "$f") is $sz bytes; Lumen keeps at most 8388608 bytes per file"; fi
  fi
done

# directories in extras/ (e.g. extras/NVI2/) are copied to \\Windows\\System32\\<dir> and every file inside is preloaded too
if [ -d extras ]; then
  find extras -mindepth 2 -type f 2>/dev/null | sort | while IFS= read -r f; do
    rel=${f#extras/}
    bp="\\Windows\\System32\\$(printf '%s' "$rel" | tr '/' '\\')"
    [ ${#bp} -gt 90 ] && echo "WARNING: $bp is longer than 90 characters; Lumen paths are limited to 95"
    sz=$(wc -c < "$f"); [ "$sz" -gt 8388608 ] && echo "WARNING: $f is $sz bytes; Lumen keeps at most 8388608 bytes per file"
    printf '%s\n' "$bp" >> $B/config/bootfiles.txt
  done
fi

# 5. GPT disk image with a small FAT16 EFI partition and NTFS system volume
echo "== [5/5] GPT disk image"
sh tools/mkdisk.sh