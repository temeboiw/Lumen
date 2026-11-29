# Lumen OS

**Lumen** is an experimental x86-64 operating system built around a custom NT-style kernel and a UEFI boot flow.

The repository contains the boot manager, kernel, hardware-abstraction layer, boot video support, a small driver set, and initial user-mode programs. The project is under active development; it is not a production-ready operating system.

## Project structure

| Path | Purpose |
| --- | --- |
| `boot/` | UEFI boot manager source |
| `kernel/` | Kernel entry, architecture support, memory management, process management, syscalls, and RAM filesystem |
| `hal/` | Hardware abstraction layer |
| `bootvid/` | Boot/kernel video output |
| `drivers/` | Kernel-mode drivers |
| `include/` | Shared headers |
| `user/` | User-mode programs and user library |
| `tools/` | Image-building tools |
| `build.sh` | Main build script |
| `build_kernel.sh` | Kernel-mode image build script |

## Current implementation

The current source includes:

- An x86-64 UEFI boot manager that builds as `BOOTX64.EFI`.
- NT-style PE images, including `ntoskrnl.exe`, `hal.dll`, and `bootvid.dll`.
- GDT, TSS, IDT, syscall entry, and ring 0/ring 3 execution support.
- Physical-memory allocation and four-level x86-64 paging.
- Higher-half kernel mappings and per-process address spaces.
- A preemptive process scheduler and user-mode process startup.
- A boot-time RAM filesystem mounted as `C:\\`.
- An initial i8042 keyboard driver.
- Initial user-mode programs, including the system session manager, command shell, desktop, and system information utility.

This list describes code present in the repository; it does not imply full Windows compatibility or that every subsystem is feature-complete.

## Build requirements

The build scripts expect these tools to be available in your environment:

- Clang
- LLVM LLD, including `lld-link`
- Python 3
- `xorriso`
- `mtools`

The scripts use the x86-64 Windows target to produce PE-format boot, kernel, driver, and user-mode images.

## Build

From the repository root, run:

```sh
sh build.sh
```

The build script compiles the boot manager, kernel-mode images, and user-mode programs, then invokes the ISO-building script.

On a successful build, the bootable ISO is written to:

```text
lumen.iso
```

The repository currently also contains a checked-in `lumen.iso` and an `OVMF.fd` firmware image. Rebuild the ISO from source when you need an image corresponding to your latest source changes.

## Running

Lumen is designed for x86-64 UEFI systems. For virtual-machine testing, use a UEFI firmware configuration (such as OVMF) and attach the generated `lumen.iso` as boot media.

No universal QEMU command is specified here because the correct invocation depends on the host platform and installed firmware paths.

## Development status and limitations

Lumen is an early-stage operating-system project. Important functionality remains incomplete. For example, the current user PE loader rejects executables that require DLL imports, and the filesystem initialized during boot is RAM-backed rather than persistent storage.

Do not assume that hardware support, executable compatibility, isolation, or security is complete. Test changes in an emulator before attempting to boot on physical hardware.

## Contributions

Changes should preserve the existing x86-64 target, UEFI boot flow, PE image format, and project architecture. Include build and test results with substantial changes. Avoid describing unfinished or untested functionality as complete.

## License

No explicit open-source license is currently included in this repository. Public availability on GitHub does not by itself grant permission to reuse, modify, or redistribute the project. Contact the repository owner for permission.
