# EFI-to-NTFS boot path

The disk image has a 12 MiB FAT16 EFI System Partition and a 4096 MiB NTFS system partition by default. The ESP contains only the UEFI fallback loader at \`EFI/BOOT/BOOTX64.EFI\`.

The NTFS partition stores payload files in its root under short generated IDs. The existing NTFS persistence regression fixtures remain at the volume root as `NTFSTEST.BIN` and `PHASE4.SEED`. \`LUMEN.MAP\` maps each ID to its canonical Windows path. This avoids requiring directory-creation support in the host-side \`ntfscp\` utility and lets the EFI loader read boot-critical files before the kernel starts.

The EFI loader discovers the Microsoft Basic Data GPT partition, validates its GPT checksums and NTFS boot geometry, then uses a read-only MFT/runlist/index reader to resolve and read files. It does not write to NTFS. The kernel later mounts that same partition as C:. Session Manager reads \`LUMEN.MAP\`, creates the Windows directories through the kernel's NTFS writer, and copies each staged payload into its canonical location before starting winlogon.

The image builder uses mtools and ntfs-3g userspace utilities only; it does not mount filesystems or require loop devices. Override \`LUMEN_ESP_MB\`, \`LUMEN_DATA_MB\`, or \`LUMEN_DISK\` to change the defaults.
