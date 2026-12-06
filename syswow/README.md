# Lumen SysWOW64

SysWOW64 is Lumen's 32-bit Windows compatibility subsystem. The x86 execution
foundation is now present, but Windows application compatibility is not yet
complete.

## Implemented

- A separate PE32 structure set in `include/wow64.h`, with 32-bit image bases,
  RVAs, import metadata, and relocation metadata.
- Bounded PE32/I386 inspection in `kernel/wow64.c`.
- PE32 image mapping at the preferred image base, with per-section user,
  writable, and executable page permissions.
- A 32-bit user code/data descriptor pair in the GDT, entering x86
  compatibility mode while the CPU remains in long mode.
- A DPL3 `int 0x80` interrupt gate and 32-bit syscall register convention:
  `EAX` = syscall number; `EBX`, `ECX`, `EDX` = first three arguments;
  result in `EAX`.
- Per-process x86 mode tracking and a separate initial CS/SS frame.
- Shared kernel syscall dispatch with zero-extended 32-bit pointers.

## Current execution boundary

Lumen can now create an x86 compatibility-mode process for a structurally valid
PE32 executable that has no DLL imports and can run against Lumen's own
`int 0x80` syscall ABI. The mapper currently requires the preferred image base
to be free; relocation application and fallback image placement are not yet
implemented.

A normal Windows `.exe` such as `setup.exe` imports Windows DLLs (commonly
`kernel32.dll`, `user32.dll`, and `advapi32.dll`). Such an image is detected
and deliberately refused rather than started with unresolved IAT entries.
This is expected until the 32-bit DLL/API loader exists. Compatibility mode
alone does not provide the Win32 API.

## Remaining work for Windows setup.exe

1. A PE32 relocation engine supporting `IMAGE_REL_BASED_HIGHLOW`.
2. A 32-bit DLL mapper and dependency graph under
   `C:\\Windows\\SysWOW64`.
3. PE32 import thunk resolution by name and ordinal, including forwarded
   exports.
4. 32-bit `ntdll.dll` and the WOW64 transition/runtime layer.
5. 32-bit `kernel32.dll`, `user32.dll`, `advapi32.dll`, and the other APIs
   required by the target installer.
6. Windows process startup structures, TLS callbacks, exception handling,
   command-line/environment blocks, and loader initialization.

A 32-bit installer also may install a separate x64 kernel driver. Its driver
must be validated independently; 32-bit user-mode support does not make an
x86 kernel driver loadable by Lumen's x64 kernel.
