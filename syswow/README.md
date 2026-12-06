# Lumen SysWOW64

SysWOW64 is Lumen's 32-bit Windows compatibility subsystem. Its purpose is to
run x86 PE32 applications on the x86-64 Lumen kernel while keeping the existing
PE32+ / Win32 path unchanged.

## Current implementation in this commit

- A separate PE32 structure set in `include/wow64.h`. It uses 32-bit image
  bases, RVAs, import descriptors, relocation records, and thunk widths; it
  does not reuse PE32+ structures.
- A bounded PE32 image inspector in `kernel/wow64.c`. It checks the DOS and PE
  signatures, I386 machine type, PE32 optional-header magic, section table,
  section raw-data ranges, image bounds, alignment fields, and import/relocation
  directory metadata.
- The kernel build includes the inspector.
- `proc_spawn` classifies PE32 images before calling the PE32+ loader. An x86
  executable is identified in the kernel log and is not misparsed as x64.

## Important status

This is the SysWOW64 foundation, **not yet a working x86 application runtime**.
Lumen currently enters user mode in 64-bit mode and its syscall ABI is x64.
Executing PE32 applications still requires all of the following integrated
pieces:

1. A user-mode compatibility code segment and a process execution-mode field.
2. A 32-bit initial context and stack layout, plus correct interrupt/exception
   return handling for compatibility-mode tasks.
3. A 32-bit syscall transition/thunk ABI that safely widens pointers and
   validates 32-bit user address ranges.
4. A PE32 mapper with HIGHLOW relocations, 32-bit import and export resolution,
   forwarded exports, dependency loading, and DLL lifecycle handling.
5. The 32-bit Windows runtime DLL set under `C:\Windows\SysWOW64`, with
   explicit separation from the native x64 DLLs under `System32`.
6. A WOW64 user-mode transition layer for crossing between 32-bit Windows API
   calls and Lumen's native 64-bit kernel services.

Until those pieces exist, 32-bit setup programs and 32-bit vendor installers
will be detected but refused. The existing x64 Win32 subsystem and native x64
driver path remain separate and unchanged.

## Driver-installation implications

A vendor installer being 32-bit does not mean its kernel driver is 32-bit.
Installers often unpack or configure a separate x64 `.sys` driver. Lumen must
first be able to execute the installer (or provide an equivalent native
installation path), then validate the driver's PE machine type and kernel
interface before loading it. SysWOW64 user-mode support alone does not make an
incompatible kernel driver loadable.
