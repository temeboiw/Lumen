# Source tree map

```text
Lumen/
├── assets/                 branding and artwork
├── boot/                   UEFI loader
├── bootvid/                boot display component
├── drivers/                kernel drivers
├── hal/                    hardware abstraction layer
├── include/                shared ABI and platform headers
├── kernel/                 executive, VM, scheduler, VFS, PE/WOW64 loaders
├── user/                   Session Manager, Explorer, cmd and utilities
├── win32/                  Win32/NT compatibility DLLs and export definitions
├── tools/                  generators, image tools and diagnostics
├── build/config/           boot manifests and RAM-disk file list
├── docs/                   architecture and developer documentation
├── build.sh                complete build orchestration
└── build_kernel.sh         kernel/HAL/driver build orchestration
```

## Ownership rules

1. Keep hardware access in the HAL or driver layer.
2. Keep address-space, process, thread and loader policy in `kernel/`.
3. Keep interactive applications in `user/`; do not move desktop policy into the kernel.
4. Keep Win32 ABI shims in `win32/`; share syscall numbers and POD structures through `include/abi.h`.
5. Keep generated compatibility stubs reproducible from `tools/gen_w32_stubs.py`.
6. Keep boot-time files and driver ordering in `build/config/`, not in application source.
