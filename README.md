<div align="center">
  <img src="assets/lumen-prism.svg" alt="Lumen OS prism logo" width="360">
  <h1>LUMEN OS</h1>
  <p><strong>LUMEN NT · prism 0.3 · x86-64</strong></p>
  <p>
    <img src="https://img.shields.io/badge/architecture-x86__64-68cfff?style=flat-square" alt="Architecture x86-64">
    <img src="https://img.shields.io/badge/boot-UEFI-9b8cff?style=flat-square" alt="UEFI">
    <img src="https://img.shields.io/badge/kernel-NT--style-75d7c5?style=flat-square" alt="NT-style kernel">
    <img src="https://img.shields.io/badge/status-experimental-f0b86e?style=flat-square" alt="Experimental">
  </p>
  <p><em>A from-scratch x86-64 operating-system project with a UEFI boot path, a custom NT-style kernel, and a small user-mode environment.</em></p>
</div>

---

## Overview

**Lumen OS** is an experimental operating system built from the ground up for the x86-64 architecture. Its design takes inspiration from the structure of NT-family systems: a PE-based boot and kernel image layout, a kernel executive, a hardware abstraction layer (HAL), boot-start drivers, system processes, and user-mode programs.

The project is named **Lumen**, with the kernel identity **LUMEN NT · prism 0.3**.

Lumen is an independent hobby/research operating-system project. It is not Windows, is not affiliated with Microsoft, and does not claim Windows compatibility. Its NT-style naming and architecture describe the project's design direction, not compatibility with Windows internals or applications.

## System identity

The `systeminfo` utility displays live information reported by the running system, including the OS identity, kernel string, uptime, CPU brand string, memory totals, framebuffer dimensions, and RTC time.

Example layout (values are illustrative and depend on the machine or emulator):

```text
C:\> systeminfo

        /\\          lumen@prism
       /  \\         -----------
      / /\\ \\       OS       LUMEN OS x86_64
     / /  \\ \\      Kernel   LUMEN NT prism 0.3
    / /    \\ \\     Uptime   0m 6s
   / /______\\ \\    CPU      QEMU Virtual CPU version 2.5+
  /_/________\\_\\   Memory   0 / 2034 MiB
                    Display  1920x1080
                    Time     2026-11-29 12:31:24

C:\> explorer
```

At startup, Session Manager launches `explorer.exe`; the desktop hosts File Explorer and a built-in Command Prompt window. The prompt and file browser start in `C:\\Windows\\System32`. The desktop's Command Prompt and the standalone `cmd.exe` run the same interpreter (`user/shcore.c`), so every command and program that works in one works in the other.\n\nThe system-information program uses ANSI true-colour escape sequences to render the prism mark and labels in a cyan-to-violet palette. The README logo uses the same visual direction.

## Design goals

- **Own the whole stack:** boot manager, kernel, HAL, drivers, and initial user-mode programs live in this repository.
- **UEFI-first boot:** load the operating-system images through an x86-64 UEFI application.
- **NT-style component boundaries:** keep kernel executive, HAL, boot video, drivers, and user programs as distinct components.
- **PE image format:** build the boot manager, kernel components, drivers, and user applications as PE images for the x86-64 Windows ABI where applicable.
- **User/kernel separation:** execute user processes at ring 3 and keep privileged kernel execution at ring 0.
- **Iterative engineering:** prioritize a bootable, testable foundation before expanding compatibility or adding nonessential features.

## Repository layout

| Path | Purpose |
| --- | --- |
| `boot/loader.c` | UEFI boot manager; loads kernel components and boot-start drivers, prepares boot information, and transfers control to the kernel. |
| `boot/efi.h` | UEFI definitions used by the boot manager. |
| `kernel/` | Kernel entry, architecture setup, memory management, process scheduling, syscalls, and RAM filesystem. |
| `kernel/entry.S` | Low-level kernel entry and assembly support. |
| `kernel/arch.c` | x86-64 architecture and interrupt/context-switch support. |
| `kernel/mem.c` | Physical page allocation and virtual-memory management. |
| `kernel/proc.c` | Process creation, scheduling, blocking, waiting, and cleanup paths. |
| `kernel/syscall.c` | Native x64 and x86 compatibility-mode system-call dispatch. |
| `kernel/wow64.c` | PE32 mapping, HIGHLOW relocations, recursive x86 DLL imports, export forwarding, and PEB/TEB initialization. |
| `include/wow64.h` | Width-correct PE32 image structures and SysWOW64 mapper interface. |
| `syswow/` | SysWOW64 implementation scope, architecture, and compatibility limitations. |
| `win32/ntdll_x86.c` | Minimal I386 ntdll compatibility runtime. |
| `win32/kernel32.c` | Native x64 kernel32 source plus I386 stdcall/int 0x80 build path. |
| `win32/w32_extra.c` | advapi32/user32 source with I386 stdcall/int 0x80 build path. |
| `kernel/ramfs.c` | VFS, writable RAM boot overlay, and persistent NTFS routing. |
| `kernel/kmain.c` | Kernel system initialization and initial system-process startup. |
| `hal/` | Hardware abstraction layer implementation and exports. |
| `bootvid/` | Boot/kernel video output and font data. |
| `drivers/` | Kernel-mode drivers, including disk class, VirtIO block, AHCI, NVMe, and i8042 PS/2. |
| `include/` | Shared boot, ABI, and PE format definitions. |
| `user/` | User-mode runtime/library, shell, desktop, system utilities, and sample programs. |
| `user/shcore.c` | The command interpreter (parsing, built-in commands, redirection, program start-up) shared by `cmd.exe` and the desktop's Command Prompt. |
| `user/vt.h` | Terminal emulator (colour cell grid, scrollback, ANSI SGR) used by the desktop's Command Prompt window. |
| `tools/` | Build helpers and GPT disk-image construction script. |
| `build.sh` | Main build entry point. |
| `build_kernel.sh` | Kernel-mode image build script. |
| `assets/lumen-prism.svg` | Lumen prism logo used by this README. |

Generated files currently present in the repository include `build/`, `lumendisk.img`, and `OVMF.fd`. The `build/` directory contains compiled PE images and intermediate object/library files.

## Current implementation

The following points are based on the source currently present in this repository. They describe implemented code paths, not a claim that every subsystem is production-ready.

### UEFI boot manager

The boot manager is built as `BOOTX64.EFI`. Its source describes and implements a flow that:

1. Opens the boot volume and reads the configured kernel, HAL, boot-video, and boot-start driver images.
2. Loads PE images and applies base relocations.
3. Resolves imports between the loaded boot components.
4. Preloads the files listed in the boot-files configuration.
5. Obtains a UEFI Graphics Output Protocol framebuffer.
6. Exits UEFI boot services and enters the kernel with a `BootInfo` structure.

The boot disk is a GPT raw image with a FAT32 EFI System Partition and a separate NTFS data partition. The UEFI boot manager currently reads its kernel and startup files from the FAT32 partition.

### Kernel and architecture

The kernel is built as `ntoskrnl.exe`. The current initialization path includes:

- GDT, TSS, and IDT setup.
- x86-64 `SYSCALL/SYSRET` entry support.
- A 32-bit compatibility-mode GDT pair and DPL3 `int 0x80` entry for x86 processes.
- NX enablement and ring 0/ring 3 execution separation.
- Four-level paging and higher-half kernel mappings.
- Physical page allocation using a memory bitmap.
- Per-process page-table/address-space setup.
- A preemptive process scheduler.
- A system-call dispatcher for the user-mode ABI.
- Kernel initialization of the RAM-backed filesystem, input, and process subsystem.

### HAL, boot video, and drivers

The repository builds separate `hal.dll` and `bootvid.dll` images, plus the `i8042prt.sys` boot-start driver.

The HAL source currently exposes hardware-facing routines for the platform services used by the kernel. The boot-video component provides framebuffer/console output. The i8042 driver is the current PS/2 input driver; the boot configuration lists it as a boot-start driver.

### Memory and processes

The memory manager includes bitmap-backed physical-page allocation with allocation ownership tracking, contiguous DMA allocation, four-level page-table walking, per-process address spaces, and supervisor-only shared kernel mappings. Virtual mapping validates canonical addresses, physical page-table references, mapping permissions, and address-space ownership; mapping changes invalidate the relevant TLB entry. Unmapping supports shared high-half kernel mappings without tearing down page-table structures still referenced by process address spaces. Address-space destruction refuses to free the active CR3 and skips unsupported huge-page entries rather than interpreting them as lower-level tables. Contiguous frees validate the complete allocation before releasing any page.

User process and thread stacks have unmapped guard pages. Kernel threads use four-page supervisor-only, NX stacks with unmapped guard pages on both ends, allocated from the kernel's shared high-half address space. The process subsystem includes process records, context switching, scheduling, blocking/waiting, process startup, and address-space cleanup.

The kernel starts `smss.exe` as its initial user-mode system process. The source also contains syscall paths for operations such as writing to the console, reading/polling keyboard input, sleeping, yielding, spawning, waiting, retrieving a process ID, mapping the framebuffer, and retrieving system information.

### Filesystem and boot files

The VFS combines a writable RAM boot overlay with a mounted persistent NTFS data volume. The kernel discovers GPT partitions, reads NTFS metadata and file data, and routes file creation, writes, growth, truncation, deletion, directory creation/removal, and rename operations to NTFS when the parent directory is on the persistent volume. Files preloaded by the UEFI boot manager remain available through the RAM overlay; overlay-only paths such as `C:\Windows\Temp` continue to use RAMFS.

Completed NTFS mutations update MFT records, allocation bitmaps, and directory indexes. The volume is marked dirty during mutation and returned to the clean state after a successful operation. Phase 5.1 adds bounded parsers and regression fixtures for `$LogFile` restart pages, record pages, LFS record headers, NTFS client metadata, and transaction/LSN tracking. Phase 5.2 adds bounded NTFS redo/undo operation decoding, transaction-state reconstruction, repeat-history redo in LSN order, reverse undo of incomplete transactions, and compensation-record undo-next chain handling through an idempotent apply callback. The callback is not yet connected to volume writes. Phase 5.3 crash recovery (real log scanning, metadata redo/undo, and boot-time integration) remains pending.

### User-mode environment

The current build creates these user-mode programs:

| Program | Output image | Purpose |
| --- | --- | --- |
| Session manager | `smss.exe` | Initial user-mode system process. |
| Command shell | `cmd.exe` | Interactive shell. |
| Desktop / Explorer | `explorer.exe` | Framebuffer-based user-mode desktop. |
| System information | `systeminfo.exe` | Displays kernel, CPU, uptime, memory, display, and time information. |
| Hello | `hello.exe` | Small user-mode test program. |
| Plasma | `plasma.exe` | Graphics/demo program. |
| Stars | `stars.exe` | Graphics/demo program. |
| Native NT I/O test | `ntapitest.exe`, `ntapitest32.exe` | Exercise native NT file services in x64 and WOW64. |
| Win32 file test | `k32filetest.exe`, `k32filetest32.exe` | Exercise kernel32 file APIs, including persistent NTFS mutations. |

The desktop is implemented as a ring 3 program and draws through the framebuffer mapping provided by the kernel.

## Building from source

### Toolchain

The build scripts expect these tools to be available:

- Clang with the x86-64 Windows target support.
- LLVM `lld-link`.
- Python 3.
- `dosfstools` (`mkfs.fat`) for FAT32 formatting.
- `ntfs-3g` (`mkntfs`, `ntfscp`) for NTFS formatting and fixture staging.
- `gdisk` (`sgdisk`) for GPT partition tables.
- `mtools` (including `mmd` and `mcopy`).

The exact package names and installation commands depend on the Linux distribution.

### Build command

From the repository root:

```sh
sh build.sh
```

The main script:

1. Compiles the UEFI boot manager for `x86_64-unknown-windows`.
2. Runs `build_kernel.sh` to build kernel-mode images and the driver.
3. Compiles the x64 user-mode programs and Win32 DLLs.
4. Builds separate I386 SysWOW64 `ntdll.dll`, `kernel32.dll`, `advapi32.dll`, and `user32.dll` images.
5. Generates boot configuration files and stages x86 DLLs under `C:\\Windows\\SysWOW64`.
6. Calls `tools/mkdisk.sh` to construct a GPT disk image with a FAT32 EFI System Partition and an NTFS data partition.

A successful build produces:

```text
lumendisk.img
```

The build uses `set -e`, so a failed compile or image-building command stops the script.

## Running in a virtual machine

Lumen targets x86-64 UEFI environments. The repository includes an `OVMF.fd` firmware image, and the build creates a GPT raw disk image with a FAT32 EFI System Partition and an NTFS data partition.

For virtual-machine testing, the repository includes a Termux-friendly QEMU launcher:

```sh
sh tools/run-termux.sh
```

The launcher connects the guest's COM1 serial port to the current terminal with `-serial stdio`, while keeping the graphical VNC display available at `127.0.0.1:5901`. The Lumen shell accepts normal text input, Enter, Backspace, Ctrl+C, and common terminal arrow/home/end keys through the serial port. You can therefore run commands directly in Termux without switching to the VNC viewer.

The launcher looks for a system OVMF image and then the repository's `OVMF.fd`. Override paths or VM sizing when needed:

```sh
OVMF=/path/to/OVMF_CODE.fd LUMEN_DISK=./lumendisk.img LUMEN_MEMORY=2048 LUMEN_CPUS=4 sh tools/run-termux.sh
```

QEMU and OVMF must be installed in the environment where the script runs.

**Always test new kernel, memory-management, driver, and loader changes in a virtual machine before trying physical hardware.**

## Shell commands and included programs

The in-tree user readme suggests trying:

```text
dir
cd Windows\System32
systeminfo
explorer
hello crash
plasma
help
```

Command availability can change as the shell evolves. The examples above are taken from the repository's current user-facing readme.

### Command Prompt in the desktop

The Command Prompt window runs the real shell, not a separate mini-shell. Programs are started with `spawn`, found in the current directory first and then in `C:\Windows\System32`. While a program runs the desktop keeps redrawing; its output is collected through the kernel's console capture (`SYS_CONCAP`) and shown in the window, with ANSI colours. **Ctrl+C** ends the running program (`SYS_KILL`, also used by `taskkill`), **PgUp/PgDn** or the scrollbar scroll back 500 lines, **Ctrl+L** clears. A program that takes over the display (`plasma`, `stars`, `dxdiag`) gets the screen and keyboard until it exits, then the desktop repaints itself. `open files|monitor|paint|clock` opens desktop windows, `exit` closes the prompt.

Not changed: programs cannot read the keyboard line-by-line through the desktop window, and a program that needs Windows APIs Lumen does not implement (for example the NVIDIA `setup.exe`) still fails; the Command Prompt now shows its crash report instead of hiding it.

## Development status

Lumen is an early-stage operating system. The repository provides a bootable-system foundation and several distinct kernel/user components, but it should not be treated as a general-purpose or secure daily-use OS.

Known scope limitations visible in the current source include:

- NTFS read/write and persistent create, growth, truncation, delete, and rename paths are implemented and covered by x64/WOW64 regression executables. `$LogFile` recovery is not yet connected to persistent volume mutation: Phase 5.2 provides the decoded redo/undo planning engine, including repeat-history redo and loser-transaction undo. Phase 5.3 must add durable log writes, actual metadata application and boot-time recovery before crash consistency can be claimed. Attribute-list extension records and full Windows filesystem semantics also remain incomplete.
- SysWOW64 now has a PE32 mapper with HIGHLOW relocation support, recursive static-import DLL loading, export forwarding, I386 `ntdll.dll` / `kernel32.dll` / `advapi32.dll` / `user32.dll` build targets, and minimal PEB/TEB/process-parameter setup. This is a limited compatibility runtime: dynamic `LdrLoadDll`, TLS callbacks, `DllMain`, structured exception handling, broad Windows API coverage, and several common installer DLLs are still missing. Do not assume arbitrary installers such as `setup.exe` will run.
- The driver set is still experimental; VirtIO block is runtime-tested, while AHCI and NVMe controller paths need broader hardware testing.
- Hardware support is limited to the devices and platform services implemented in the source.
- The process model is present, but a full multi-threading and mature synchronization subsystem is not established by the current source.
- The project does not claim Windows application compatibility.

These are development areas, not promises that a particular future release will include them.

## Roadmap direction

The most valuable next engineering milestones are foundational:

1. Strengthen virtual-memory permission enforcement and process isolation.
2. Implement NTFS `$LogFile` replay and crash recovery, then broaden attribute-list, large-file, and advanced stream support.
3. Complete SysWOW64 dynamic DLL loading, TLS and DLL initialization, exception handling, and the wider Win32 API surface; then extend PE32+ loading with safe import resolution and DLL dependency handling.
4. Expand PCI/ACPI hardware discovery and the driver framework.
5. Mature process/thread management, synchronization, and lifecycle handling.

A milestone should only be called complete after it builds, has relevant tests, and has been exercised in an emulator. A feature that is only stubbed or partially implemented should be documented as such.

## Contributing and project principles

When changing Lumen:

- Preserve the x86-64 target, UEFI boot flow, PE image format, and existing project architecture unless a change is technically necessary.
- Inspect existing interfaces before adding new ones.
- Keep kernel, HAL, driver, and user-mode responsibilities separated.
- Validate firmware-provided data, executable headers, addresses, and lengths before using them.
- Handle allocation and initialization failures without leaving partially initialized global state.
- Include build instructions and actual test results with substantial changes.
- Do not claim successful boot, hardware support, or compatibility unless it has been tested.

## License and reuse

No explicit license file is currently present in this repository. The repository being publicly viewable on GitHub does **not** automatically grant permission to copy, modify, redistribute, or use its code. Unless the owner adds a license, all rights remain with the copyright holder. Contact the repository owner for permission before reusing the source.


### Phase 5.3 — durable block flush ordering

The block-device class exposes `IoFlushBlocks`. VirtIO block negotiates and submits the standard FLUSH request when the device advertises `VIRTIO_BLK_F_FLUSH`; AHCI issues ATA FLUSH CACHE/FLUSH CACHE EXT; NVMe submits the namespace Flush command. NTFS now flushes the dirty-volume marker before starting a metadata mutation, flushes all preceding metadata writes before clearing the marker, and flushes the clean marker itself. A failed flush leaves the volume dirty and prevents a successful mutation completion. This provides durable write ordering and fail-closed dirty-volume detection; it is not a substitute for replaying an NTFS `$LogFile` after an interrupted metadata transaction.


### Phase 5.3 log record format correction

The NTFS client-data decoder now follows the on-disk `LOG_REC_HDR` layout: the target VCN is at offset 0x18, LCN-follow count at 0x0E, record/attribute/cluster offsets at 0x10/0x12/0x14, and the optional page-LCN vector starts at 0x20. Payload offsets are validated against the complete variable-sized header (including the mandatory first LCN slot). This corrects the earlier generic decoder's incorrect target-field offsets. It remains a parser correction, not a claim that full NTFS replay is finished.

### Phase 5.3 — dirty-volume log discovery

The NTFS mount path now bootstraps the MFT on dirty volumes, locates MFT record 2 (`$LogFile`), reads both LFS restart pages, validates them with the existing restart-page parser, and selects the valid checkpoint with the greatest current LSN. This is intentionally not described as crash recovery: dirty volumes remain unmounted until log-record reconstruction and metadata redo/undo are implemented.
