#!/bin/sh
# Lumen GPT disk: small FAT16 ESP plus a 4 GiB NTFS system volume.
# UEFI reads NTFS read-only; the kernel owns persistent writes after handoff.
set -eu
cd "$(dirname "$0")/.."
B=build
IMG=$(printenv LUMEN_DISK 2>/dev/null || printf lumendisk.img)
ESP_MB=$(printenv LUMEN_ESP_MB 2>/dev/null || printf 12)
DATA_MB=$(printenv LUMEN_DATA_MB 2>/dev/null || printf 4096)
. tools/env.sh
check_disk_tools
[ -s "$B/BOOTX64.EFI" ] || die "missing build/BOOTX64.EFI; run build.sh first"
[ -s "$B/Logo.bmp" ] || die "missing build/Logo.bmp; run build.sh first"
[ "$ESP_MB" -ge 8 ] || die "EFI partition must be at least 8 MiB"
[ "$DATA_MB" -ge 256 ] || die "NTFS system partition must be at least 256 MiB"
case "$IMG" in /*) ;; *) IMG="$(pwd)/$IMG" ;; esac
mkdir -p "$B"
ESP="$B/lumen-esp.img"; DATA="$B/lumen-data.img"
rm -f "$ESP" "$DATA" "$IMG" "$B/lumen-map.txt" "$B/lumen-extras.list"
truncate -s "$ESP_MB"M "$ESP"; truncate -s "$DATA_MB"M "$DATA"
ESP_START=2048; ESP_SECTORS=$((ESP_MB * 2048)); DATA_START=$((ESP_START + ESP_SECTORS))
DATA_SECTORS=$((DATA_MB * 2048)); DATA_END=$((DATA_START + DATA_SECTORS - 1)); DISK_SECTORS=$((DATA_END + 34))
mkfs.fat -F 16 -S 512 -n LUMEN_EFI "$ESP" >/dev/null
mkntfs --force --quick --label LUMEN_DATA --sector-size 512 --partition-start "$DATA_START" --heads 255 --sectors-per-track 63 "$DATA" >/dev/null 2>&1
printf "LUMEN_NTFS_PHASE4_PERSISTENCE_FIXTURE_V1\\n" > "$B/ntfstest.dat"
ntfscp "$DATA" "$B/ntfstest.dat" /NTFSTEST.BIN
printf "LUMEN_NTFS_PHASE4_PERSISTENCE_FIXTURE_V1\\n" > "$B/phase4-seed.txt"
ntfscp "$DATA" "$B/phase4-seed.txt" /PHASE4.SEED
mmd -i "$ESP" ::/EFI ::/EFI/BOOT
mcopy -o -i "$ESP" "$B/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI
: > "$B/lumen-map.txt"
seqno=0
ntfs_put() {
  src=$1; dest=$2
  seqno=$((seqno + 1))
  id=$(printf 'F%07d.BIN' "$seqno")
  ntfscp "$DATA" "$src" "/$id"
  printf '%s|%s\n' "$id" "$dest" >> "$B/lumen-map.txt"
}
put_system() { ntfs_put "$1" "$2"; }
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
    put_system "$f" "$dest"
  done < "$B/lumen-extras.list"
fi
[ -f user/readme.txt ] && put_system user/readme.txt "/readme.txt"
map_size=$(wc -c < "$B/lumen-map.txt"); [ "$map_size" -lt 65536 ] || die "LUMEN.MAP exceeds the EFI reader limit"
ntfscp "$DATA" "$B/lumen-map.txt" /LUMEN.MAP
truncate -s "$((DISK_SECTORS * 512))" "$IMG"
sgdisk --clear --new="1:$ESP_START:$((DATA_START - 1))" --typecode=1:EF00 --change-name=1:"Lumen EFI" --new="2:$DATA_START:$DATA_END" --typecode=2:0700 --change-name=2:"Lumen NTFS System" "$IMG" >/dev/null
dd if="$ESP" of="$IMG" bs=512 seek="$ESP_START" conv=notrunc status=none
dd if="$DATA" of="$IMG" bs=512 seek="$DATA_START" conv=notrunc status=none
rm -f "$ESP" "$DATA" "$B/lumen-extras.list"
echo "Created $IMG"
echo "  GPT partition 1: FAT16 EFI, $ESP_MB MiB, boot manager only"
echo "  GPT partition 2: NTFS, $DATA_MB MiB, Windows system files"
echo "  NTFS payload is indexed by LUMEN.MAP; smss creates the Windows directory tree."
ls -lh "$IMG"
