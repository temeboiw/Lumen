#!/bin/sh
# Build a GPT disk image with a FAT32 EFI System Partition and an NTFS data partition.
# No loop devices, mounts, root access, or ISO tooling required.
set -eu
cd "$(dirname "$0")/.."
B=build
IMG="${LUMEN_DISK:-lumendisk.img}"
ESP_MB="${LUMEN_ESP_MB:-512}"
DATA_MB="${LUMEN_DATA_MB:-4096}"
. tools/env.sh
check_disk_tools
[ -s "$B/BOOTX64.EFI" ] || die "missing build/BOOTX64.EFI; run build.sh first"
[ -s "$B/Logo.bmp" ] || die "missing build/Logo.bmp; run build.sh first"
[ -s "$B/ntoskrnl.exe" ] || die "missing build/ntoskrnl.exe with NTFS Phase 5.3 durable block flush support; run build.sh first"
[ "$ESP_MB" -ge 128 ] || die "EFI partition must be at least 128 MiB"
[ "$DATA_MB" -ge 256 ] || die "NTFS data partition must be at least 256 MiB"
case "$IMG" in /*) ;; *) IMG="$(pwd)/$IMG" ;; esac
mkdir -p "$B"
ESP="$B/lumen-esp.img"
DATA="$B/lumen-data.img"
rm -f "$ESP" "$DATA" "$IMG"
truncate -s "${ESP_MB}M" "$ESP"
truncate -s "${DATA_MB}M" "$DATA"
# Calculate partition geometry before formatting so the NTFS BPB records the
# real disk partition offset and conventional BIOS geometry, even in a file.
ESP_START=2048
ESP_SECTORS=$((ESP_MB * 2048))
DATA_START=$((ESP_START + ESP_SECTORS))
DATA_SECTORS=$((DATA_MB * 2048))
DATA_END=$((DATA_START + DATA_SECTORS - 1))
DISK_SECTORS=$((DATA_END + 34))
mkfs.fat -F 32 -S 512 -n LUMEN_EFI "$ESP" >/dev/null
mkntfs --force --quick --label LUMEN_DATA --sector-size 512 --partition-start "$DATA_START" --heads 255 --sectors-per-track 63 "$DATA" >/dev/null 2>&1
# Install a deterministic on-disk fixture so ntfstest.exe can exercise real NTFS reads/writes.
printf "LUMEN_NTFS_PHASE4_PERSISTENCE_FIXTURE_V1\\n" > "$B/ntfstest.dat"
ntfscp "$DATA" "$B/ntfstest.dat" /NTFSTEST.BIN
printf "LUMEN_NTFS_PHASE4_PERSISTENCE_FIXTURE_V1\\n" > "$B/phase4-seed.txt"
ntfscp "$DATA" "$B/phase4-seed.txt" /PHASE4.SEED

# The kernel mounts the NTFS data partition as C:. Populate the actual Windows
# tree there as well as on the EFI staging volume; otherwise Win32 cannot see
# C:\Windows, its Temp directory, or the executables staged only on the ESP.
for d in /Windows /Windows/Temp /Windows/System32 /Windows/System32/drivers /Windows/System32/config /Windows/SysWOW64; do ntfsmkdir "$DATA" "$d"; done
ncopy() { ntfscp "$DATA" "$1" "$2"; }
ncopy "$B/ntoskrnl.exe" /Windows/System32/ntoskrnl.exe
ncopy "$B/hal.dll" /Windows/System32/hal.dll
ncopy "$B/bootvid.dll" /Windows/System32/bootvid.dll
ncopy "$B/Logo.bmp" /Windows/System32/Logo.bmp
for f in "$B"/sys/*.sys; do [ -f "$f" ] && ncopy "$f" "/Windows/System32/drivers/$(basename "$f")"; done
for f in "$B"/config/*; do [ -f "$f" ] && ncopy "$f" "/Windows/System32/config/$(basename "$f")"; done
for f in "$B"/user/*.exe "$B"/win32/*.dll extras/*; do [ -f "$f" ] && ncopy "$f" "/Windows/System32/$(basename "$f")"; done
for f in "$B"/syswow/*.dll; do [ -f "$f" ] && ncopy "$f" "/Windows/SysWOW64/$(basename "$f")"; done
if [ -d extras/NVI2 ]; then ntfsmkdir "$DATA" /Windows/System32/NVI2; for f in extras/NVI2/*; do [ -f "$f" ] && ncopy "$f" "/Windows/System32/NVI2/$(basename "$f")"; done; fi


# Stage the complete boot tree on the ESP. The boot manager currently reads its
# kernel and boot files from this FAT32 volume through UEFI Simple File System.
mmd -i "$ESP" ::/EFI ::/EFI/BOOT ::/EFI/LUMEN ::/Windows ::/Windows/System32 ::/Windows/System32/drivers ::/Windows/System32/config ::/Windows/SysWOW64
mc() { mcopy -o -i "$ESP" "$@" </dev/null; }
mc "$B/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI
mc "$B/BOOTX64.EFI" ::/EFI/LUMEN/bootmgfw.efi
S=::/Windows/System32
[ -s "$B/user/testos.exe" ] || die "missing build/user/testos.exe; run build.sh first"
[ -s "$B/user/ntapitest.exe" ] || die "missing build/user/ntapitest.exe; run build.sh first"
[ -s "$B/user/ntapitest32.exe" ] || die "missing build/user/ntapitest32.exe; run build.sh first"
[ -s "$B/user/k32filetest.exe" ] || die "missing build/user/k32filetest.exe; run build.sh first"
[ -s "$B/user/k32filetest32.exe" ] || die "missing build/user/k32filetest32.exe; run build.sh first"
[ -s "$B/syswow/kernel32.dll" ] || die "missing build/syswow/kernel32.dll with native WOW64 rename marshalling; run build.sh first"
[ -s "$B/syswow/ntdll.dll" ] || die "missing build/syswow/ntdll.dll with WOW64 NT rename marshalling; run build.sh first"
for f in "$B/user/w32ldr.exe" "$B/user/w32ldr32.exe" "$B/win32/w32ldrdll.dll" "$B/win32/w32ldrdll2.dll" "$B/syswow/w32ldrdll.dll" "$B/syswow/w32ldrdll2.dll"; do
  [ -s "$f" ] || die "missing loader regression fixture: $f; run build.sh first"
done
mc "$B/ntoskrnl.exe" "$B/hal.dll" "$B/bootvid.dll" "$S/"
mc "$B/Logo.bmp" "$S/Logo.bmp"
mc "$B/sys/disk.sys" "$B/sys/i8042prt.sys" "$B/sys/basicdisplay.sys" "$B/sys/bochsvga.sys" "$B/sys/viogpudo.sys" "$B/sys/nvprobe.sys" "$B/sys/viostor.sys" "$B/sys/storahci.sys" "$B/sys/stornvme.sys" "$S/drivers/"
mc "$B/config/bootdrivers.txt" "$B/config/bootfiles.txt" "$S/config/"
mc_all() { dest=$1; shift; set -- $(for f in "$@"; do [ -f "$f" ] && printf '%s\n' "$f"; done); [ $# -eq 0 ] || mc "$@" "$dest"; }
mc "$B/user/ntapitest.exe" "$B/user/ntapitest32.exe" "$B/user/k32filetest.exe" "$B/user/k32filetest32.exe" "$S/"
mc_all "$S/" "$B"/user/*.exe "$B"/win32/*.dll
mc_all ::/Windows/SysWOW64/ "$B"/syswow/*.dll
mc "$B/syswow/ntdll.dll" ::/Windows/SysWOW64/ntdll.dll
mc "$B/syswow/kernel32.dll" ::/Windows/SysWOW64/kernel32.dll
mc user/readme.txt ::/readme.txt
# Copy only top-level extras files into System32; directories are staged explicitly below.
for f in extras/*; do
  [ -f "$f" ] || continue
  mc "$f" "$S/"
done
# Preserve extras recursively on the EFI filesystem. Copy each file to its
# exact destination path so mtools never has to infer whether the target is a
# directory or a filename.
if [ -d extras ]; then
  find extras -mindepth 1 -type d -print | sort | while IFS= read -r d; do
    rel=${d#extras/}
    dst="::/Windows/System32/$rel"
    mmd -i "$ESP" "$dst"
  done
  find extras -mindepth 2 -type f -print | sort | while IFS= read -r f; do
    rel=${f#extras/}
    dst="::/Windows/System32/$rel"
    mc "$f" "$dst"
  done
  if [ -d extras/NVI2 ]; then
    mdir -i "$ESP" ::/Windows/System32/NVI2 >/dev/null || die "NVI2 directory was not staged on the EFI partition"
    for f in extras/NVI2/*; do
      [ -f "$f" ] || continue
      name=$(basename "$f")
      mdir -i "$ESP" "::/Windows/System32/NVI2/$name" >/dev/null || die "NVI2 file missing from EFI image: $name"
    done
  fi
fi

# Create GPT metadata, then write the two formatted filesystems at their offsets.
truncate -s "$((DISK_SECTORS * 512))" "$IMG"
sgdisk --clear --new="1:$ESP_START:$((DATA_START - 1))" --typecode=1:EF00 --change-name=1:"Lumen EFI" --new="2:$DATA_START:$DATA_END" --typecode=2:0700 --change-name=2:"Lumen Data" "$IMG" >/dev/null
dd if="$ESP" of="$IMG" bs=512 seek="$ESP_START" conv=notrunc status=none
dd if="$DATA" of="$IMG" bs=512 seek="$DATA_START" conv=notrunc status=none
rm -f "$ESP" "$DATA"
echo "Created $IMG"
echo "  GPT partition 1: FAT32 EFI, ${ESP_MB} MiB, start sector $ESP_START"
echo "  GPT partition 2: NTFS data, ${DATA_MB} MiB, start sector $DATA_START"
echo "  NTFS data partition: kernel mounts this as persistent C: at boot after MFT validation."
ls -lh "$IMG"
