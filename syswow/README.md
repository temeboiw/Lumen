# Lumen SysWOW64

Lumen's SysWOW64 subsystem runs I386 PE32 user images in x86 compatibility
mode while the x86-64 kernel remains in long mode. It is a Lumen-native
compatibility implementation, not Microsoft's WOW64 binaries.

## Implemented source paths

- `include/wow64.h` defines width-correct PE32 headers, directories,
  relocation metadata and process-loader interfaces.
- `kernel/wow64.c` validates PE32/I386 files, maps headers and sections,
  selects the preferred image base or a free low address, applies
  `IMAGE_REL_BASED_HIGHLOW` relocations, resolves import thunks by name and
  ordinal, recursively maps imported DLLs, and resolves forwarded exports.
- DLL images are loaded from `C:\\Windows\\SysWOW64`. The current loader
  supports up to eight DLL images, each up to 1 MiB.
- `kernel/proc.c` selects the x86 CS/SS frame, creates a Windows-style
  initial stack, and restores the process TEB through `IA32_FS_BASE` when
  scheduling an x86 process.
- `kernel/arch.c` provides a 32-bit user code/data descriptor pair and
  DPL3 `int 0x80` gate. The x86 syscall ABI is EAX for the number, EBX/ECX/EDX
  for the first three arguments, and EAX for the result.
- `kernel/syscall.c` zero-extends 32-bit user pointers and dispatches
  compatibility syscalls through the existing kernel syscall implementation.
- `Wow64LoadProcess` creates a minimal x86 PEB, TEB, process-parameters
  block, empty environment, process heap reservation, and loader module lists.
  `kernel32.dll` reads the command line and module list from these
  structures.
- `win32/ntdll_x86.c` supplies a small I386 ntdll surface including
  `RtlGetCurrentPeb`, `RtlGetCurrentTeb`, basic process queries,
  heap allocation, delay, and loader lookup APIs.
- `win32/kernel32.c` and `win32/w32_extra.c` have an I386 build
  path using stdcall exports and the Lumen `int 0x80` ABI. The x86
  `kernel32.dll`, `advapi32.dll`, and `user32.dll`
  binaries are built separately from their x64 counterparts.
- `build.sh` and `tools/mkiso.sh` build and stage these files under
  `C:\\Windows\\SysWOW64`.

## Runtime/API scope

The x86 `kernel32.dll` exports are built from the existing Lumen Win32
implementation. The x86 `advapi32.dll` includes the existing in-memory
registry and token API subset. The x86 `oleaut32.dll` exports, by ordinal, everything NVIDIA's `setup.exe` imports
(2 4 6 7 8 9 12 15 16 19 20 21 22 27 77): BSTR, VARIANT (including `VariantChangeType` for scalar/BSTR conversions)
and a minimal SAFEARRAY. The x86 `user32.dll` currently implements
`MessageBoxW` as console output; Lumen does not yet have a general window
manager.

The x86 `ntdll.dll` is a minimal compatibility runtime, not a complete
Windows NT native API implementation. Its `LdrLoadDll` currently returns
`STATUS_NOT_IMPLEMENTED`. DLL dependencies from the executable's static
import table are loaded during process creation; arbitrary dynamic `LoadLibrary`
requests are not yet supported.

## Explicit limitations

This is a substantial loader/runtime foundation, not a guarantee that arbitrary
Windows installers run. Still missing or incomplete:

1. TLS directory processing and TLS callbacks.
2. Calling DLL `DllMain` entrypoints with process/thread attach and detach.
3. Full `ntdll` exports, `LdrLoadDll`, loader lock and activation contexts.
4. Structured exception handling, x86 unwind metadata, vectored handlers and
   Windows exception dispatch.
5. Full Windows process parameters, environment inheritance, handles, threads,
   synchronization and native object manager semantics.
6. Broad `kernel32`, `user32` and `advapi32` API coverage.
7. Other common installer dependencies such as `kernelbase`,
   `shell32`, `shlwapi`, `gdi32`, `ole32`,
   `oleaut32` (beyond the subset above) and `version` in the x86 SysWOW64 directory.
8. A full Win32 GUI/windowing implementation; current `MessageBoxW` is
   console-backed.

A 32-bit installer can still fail when it imports a DLL or symbol outside the
implemented set. A 32-bit installer may also install a separate x64 kernel
driver; driver architecture and kernel interface compatibility must be checked
independently.

## Build note

The repository build script now has an I386 DLL build/staging path. It has not
been compiled or exercised as part of this change, so the first local build
should be treated as integration validation rather than a known-good release.
