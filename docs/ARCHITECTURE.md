# Lumen architecture

Lumen is an experimental x86-64 UEFI operating system. The repository is organized by runtime responsibility rather than by Windows naming.

## Boot and kernel

- `boot/` — UEFI entry point, firmware memory map and boot hand-off.
- `kernel/` — executive, memory manager, scheduler, process/thread management, VFS, PE loader and WOW64 support.
- `hal/` — platform abstraction and interrupt / power / timer services.
- `drivers/` — boot-start and display/input drivers.
- `bootvid/` — boot framebuffer presentation.

## User mode and compatibility

- `user/` — native Lumen applications: Session Manager, Explorer desktop, Command Prompt and diagnostics.
- `win32/` — PE/Win32 compatibility DLLs, ntdll entry points and generated API surfaces.
- `include/` — shared kernel, driver and user ABI declarations.

## Build and boot assets

- `build.sh`, `build_kernel.sh` — reproducible image build entry points.
- `build/config/` — boot driver and RAM-disk manifest inputs.
- `tools/` — image generation, PE inspection and source-generation utilities.
- `assets/` — project branding and non-runtime assets.
- `docs/` — architecture notes, subsystem maps and implementation status.

Generated files under `win32/*_stubs.inc` and generated build output under `build/` are not authoritative source. Update the generator or source file instead.

## Runtime directory model

The RAM disk is mounted as drive `C:\\`. The canonical system directory is `C:\\Windows\\System32`; 32-bit images and DLLs live in `C:\\Windows\\SysWOW64`. User-facing startup enters Explorer, whose desktop hosts a Command Prompt window. Both the desktop file browser and command prompt start in System32.

## Compatibility boundaries

The kernel PE loader maps images and resolves imports. The user-mode loader dispatches DLL entry points. WOW64 owns PE32 TEB/TLS state. Win32 APIs translate documented subsets to the native Lumen syscall/VFS interfaces. A named export or directory placeholder is not proof of full Windows semantic compatibility; unsupported operations must fail explicitly.
