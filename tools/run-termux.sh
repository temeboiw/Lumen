#!/bin/sh
# Launch Lumen with COM1 attached to this terminal and VNC left available.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
QEMU=${QEMU:-qemu-system-x86_64}
DISK=${LUMEN_DISK:-$ROOT/lumendisk.img}
OVMF=${OVMF:-}

if [ -z "$OVMF" ]; then
  for candidate in /usr/share/OVMF/OVMF_CODE.fd /usr/share/edk2/x64/OVMF_CODE.fd /usr/share/qemu/OVMF.fd "$ROOT/OVMF.fd"; do
    if [ -f "$candidate" ]; then OVMF=$candidate; break; fi
  done
fi

command -v "$QEMU" >/dev/null 2>&1 || { echo "run: $QEMU not found" >&2; exit 1; }
[ -f "$DISK" ] || { echo "run: disk image not found: $DISK (run sh build.sh first)" >&2; exit 1; }
[ -n "$OVMF" ] && [ -f "$OVMF" ] || { echo "run: set OVMF=/path/to/OVMF_CODE.fd" >&2; exit 1; }

echo "Lumen serial console: type commands here (COM1 / stdio)"
echo "VNC remains available at 127.0.0.1:5901"
exec "$QEMU" \
  -machine q35 -cpu qemu64 -smp "${LUMEN_CPUS:-4}" -m "${LUMEN_MEMORY:-2048}" \
  -drive "if=pflash,format=raw,readonly=on,file=$OVMF" \
  -device virtio-vga -vga none \
  -display vnc=127.0.0.1:1 \
  -serial stdio -monitor none \
  -drive "file=$DISK,if=virtio,format=raw" -boot order=c
