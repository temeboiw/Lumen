#!/bin/sh
# Build a GPT disk with a FAT32 EFI System Partition and a fully populated NTFS Windows volume.
set -eu
trap 'rc=$?; if [ "$rc" -ne 0 ]; then echo "mkdisk: aborted at line ${LINENO:-unknown} (exit $rc)" >&2; fi' EXIT
cd "$(dirname "$0")/.."
B=build
IMG=$(printenv LUMEN_DISK 2>/dev/null || printf lumendisk.img)
ESP_MB=$(printenv LUMEN_ESP_MB 2>/dev/null || printf 64)
DATA_MB=$(printenv LUMEN_DATA_MB 2>/dev/null || printf 4096)
. tools/env.sh
check_disk_tools
[ -s "$B/BOOTX64.EFI" ] || die "missing build/BOOTX64.EFI; run build.sh first"
[ -s "$B/Logo.bmp" ] || die "missing build/Logo.bmp; run build.sh first"
[ "$ESP_MB" -ge 32 ] || die "FAT32 EFI partition must be at least 32 MiB"
[ "$DATA_MB" -ge 256 ] || die "NTFS system partition must be at least 256 MiB"
command -v cc >/dev/null 2>&1 || die "cc not found. Install build-essential and libntfs-3g-dev."
[ -f /usr/include/ntfs-3g/volume.h ] || die "libntfs-3g-dev headers missing. Install: apt-get install -y build-essential libntfs-3g-dev"
cc -O2 -Wall -Wextra -I/usr/include/ntfs-3g tools/ntfs-mkdir.c -lntfs-3g -o "$B/ntfs-mkdir"
case "$IMG" in /*) ;; *) IMG="$(pwd)/$IMG" ;; esac
mkdir -p "$B"
ESP="$B/lumen-esp.img"; DATA="$B/lumen-data.img"
rm -f "$ESP" "$DATA" "$IMG" "$B/lumen-extras.list"
truncate -s "$ESP_MB"M "$ESP"; truncate -s "$DATA_MB"M "$DATA"
ESP_START=2048; ESP_SECTORS=$((ESP_MB * 2048)); DATA_START=$((ESP_START + ESP_SECTORS))
DATA_SECTORS=$((DATA_MB * 2048)); DATA_END=$((DATA_START + DATA_SECTORS - 1)); DISK_SECTORS=$((DATA_END + 34))
mkfs.fat -F 32 -S 512 -n LUMEN_EFI "$ESP" >/dev/null
echo "Formatting NTFS system partition: $DATA ($DATA_MB MiB)"
if ! mkntfs --force --quick --label LUMEN_DATA --sector-size 512 --partition-start "$DATA_START" --heads 255 --sectors-per-track 63 "$DATA"; then
  die "mkntfs failed while formatting $DATA; see the mkntfs diagnostics above"
fi
echo "Creating NTFS Windows directory tree"
"$B/ntfs-mkdir" "$DATA" /Windows /Windows/System32 /Windows/System32/config /Windows/System32/drivers /Windows/SysWOW64 /Windows/Temp /Windows/Fonts /Windows/Resources /Windows/Resources/Themes /Windows/Logs /Windows/Prefetch /ProgramData /Users /Users/Default "/Program Files" "/Program Files/Common Files"
printf "LUMEN_NTFS_PHASE4_PERSISTENCE_FIXTURE_V1\n" > "$B/ntfstest.dat"
ntfscp "$DATA" "$B/ntfstest.dat" /NTFSTEST.BIN
printf "LUMEN_NTFS_PHASE4_PERSISTENCE_FIXTURE_V1\\n" > "$B/phase4-seed.txt"
ntfscp "$DATA" "$B/phase4-seed.txt" /PHASE4.SEED
echo "Populating EFI system partition"
mmd -i "$ESP" ::/EFI ::/EFI/BOOT
mcopy -o -i "$ESP" "$B/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI
echo "Copying Windows system files into NTFS"
put_system() { ntfscp "$DATA" "$1" "$2"; }
put_system "$B/ntoskrnl.exe" "/Windows/System32/ntoskrnl.exe"
put_system "$B/hal.dll" "/Windows/System32/hal.dll"
put_system "$B/bootvid.dll" "/Windows/System32/bootvid.dll"
put_system "$B/Logo.bmp" "/Windows/System32/Logo.bmp"
[ -s "$B/config/bootdrivers.txt" ] || die "missing bootdrivers.txt; run build.sh first"
[ -s "$B/config/bootfiles.txt" ] || die "missing bootfiles.txt; run build.sh first"
put_system "$B/config/bootdrivers.txt" "/Windows/System32/config/bootdrivers.txt"
put_system "$B/config/bootfiles.txt" "/Windows/System32/config/bootfiles.txt"
for f in "$B"/sys/*.sys; do [ -f "$f" ] || continue; put_system "$f" "/Windows/System32/drivers/$(basename "$f")"; done
for f in "$B"/user/*.exe "$B"/win32/*.dll; do [ -f "$f" ] || continue; put_system "$f" "/Windows/System32/$(basename "$f")"; done
for f in "$B"/syswow/*.dll; do [ -f "$f" ] || continue; put_system "$f" "/Windows/SysWOW64/$(basename "$f")"; done
if [ -d extras ]; then
  find extras -type f -print | sort > "$B/lumen-extras.list"
  while IFS= read -r f; do
    rel=$(printf '%s' "$f" | sed 's#^extras/##'); dest="/Windows/System32/$rel"
    plen=$(printf '%s' "$dest" | wc -c); [ "$plen" -le 96 ] || die "NTFS path exceeds the kernel 95-byte limit: $dest"
    parent=$(dirname "$dest"); "$B/ntfs-mkdir" "$DATA" "$parent"
    put_system "$f" "$dest"
  done < "$B/lumen-extras.list"
fi
[ -f user/readme.txt ] && put_system user/readme.txt "/readme.txt"
echo "Creating GPT disk container: $IMG"
truncate -s "$((DISK_SECTORS * 512))" "$IMG"
python3 tools/mkgpt.py "$IMG" "$ESP_START" "$ESP_SECTORS" "$DATA_START" "$DATA_SECTORS"
echo "Writing EFI partition to disk image"
dd if="$ESP" of="$IMG" bs=512 seek="$ESP_START" conv=notrunc,sparse status=progress
echo "Writing NTFS partition to disk image (this copies $DATA_MB MiB)"
dd if="$DATA" of="$IMG" bs=512 seek="$DATA_START" conv=notrunc,sparse status=progress
rm -f "$ESP" "$DATA" "$B/lumen-extras.list"
echo "Created $IMG"
echo "  GPT partition 1: FAT32 EFI, $ESP_MB MiB, boot manager only"
echo "  GPT partition 2: NTFS, $DATA_MB MiB, populated Windows directory tree"
ls -lh "$IMG"
