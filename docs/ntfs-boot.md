# EFI-to-NTFS boot path

The disk image has a 12 MiB FAT16 EFI System Partition and a 4096 MiB NTFS system partition by default. The ESP contains only `EFI/BOOT/BOOTX64.EFI`.

`tools/mkdisk.sh` creates the actual Windows directory hierarchy directly inside the NTFS image using the libntfs-3g API helper `tools/ntfs-mkdir.c`, then copies each payload to its canonical path with `ntfscp`. The image contains real files such as `/Windows/System32/ntoskrnl.exe`, `/Windows/System32/drivers/*.sys`, and `/Windows/SysWOW64/*.dll`; there is no root-level payload map and no first-boot unpacking step.

The EFI loader discovers the Microsoft Basic Data GPT partition, validates its GPT checksums and NTFS boot geometry, then traverses NTFS directory indexes and reads files by their real Windows paths. EFI access is read-only. The kernel later mounts the same NTFS volume as C:. `smss.exe` starts the Windows session manager flow and does not create or populate the Windows directory tree.

The image builder uses mtools, ntfs-3g utilities, and the libntfs-3g development headers/library. It does not mount filesystems, use loop devices, or require FUSE. Install the required host tools with `apt-get install -y clang lld mtools dosfstools ntfs-3g gdisk build-essential libntfs-3g-dev`. Override `LUMEN_ESP_MB`, `LUMEN_DATA_MB`, or `LUMEN_DISK` to change the defaults.
