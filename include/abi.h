#pragma once
/* LUMEN OS system call ABI (shared by kernel and userland).
 * SYSCALL instruction: rax = number, args in rdi, rsi, rdx, r10, r8, r9.
 * Return value in rax. rcx and r11 are clobbered by the CPU.
 * x86 compatibility processes use int 0x80: eax = number, ebx/ecx/edx = args,
 * eax = result. The kernel zero-extends all 32-bit user pointers. */
#include <stdint.h>
#include "pci.h"

enum {
    SYS_EXIT = 0, SYS_WRITE, SYS_READKEY, SYS_POLLKEY, SYS_SLEEP, SYS_TICKS,
    SYS_YIELD, SYS_SPAWN, SYS_WAIT, SYS_GETPID, SYS_FS_LIST, SYS_FS_READ,
    SYS_MAPFB, SYS_SYSINFO, SYS_CLEAR, SYS_PS, SYS_REBOOT, SYS_SHUTDOWN,
    SYS_GETTIME,
    SYS_SBRK, SYS_MOUSE, SYS_OPEN, SYS_READ, SYS_FWRITE, SYS_CLOSE, SYS_UNLINK, SYS_MKDIR,
    SYS_READDIR, SYS_STAT, SYS_PCIINFO, SYS_GFXINFO, SYS_GFXPRESENT, SYS_GFXMODE, SYS_SEEK,
    SYS_THREAD_CREATE, SYS_THREAD_EXIT, SYS_GETTID, SYS_THREAD_WAIT, SYS_THREAD_CLOSE, SYS_THREAD_QUERY,
    SYS_LDR_LOAD, SYS_LDR_INIT, SYS_LDR_PROC, SYS_LDR_UNLOAD, SYS_LDR_QUERY,
    SYS_CONCAP, SYS_KILL, SYS_VM_FREE, SYS_NTFS_INDEX_TEST, SYS_NT_IO, SYS_COUNT
};

/* Native NT file system-service packet. Pointers are 64-bit zero-extended user addresses so x64 and WOW64 share this layout. */
#define NT_IO_CREATE_FILE 1u
#define NT_IO_OPEN_FILE   2u
#define NT_IO_READ_FILE   3u
#define NT_IO_WRITE_FILE  4u
#define NT_IO_CLOSE       5u
#define NT_IO_QUERY_DIRECTORY 6u
#define NT_IO_QUERY_INFORMATION 7u
#define NT_IO_SET_INFORMATION 8u
#define NT_IO_FLUSH 9u
typedef struct {
    uint32_t size, operation;
    uint64_t object_name;
    uint16_t name_length, name_maximum_length;
    uint32_t _reserved;
    uint32_t desired_access, share_access, disposition, options;
    uint64_t root_directory, handle, buffer, length;
    int64_t byte_offset;
    uint32_t status, information;
    uint32_t information_class, flags;
} NT_IO_REQUEST;
_Static_assert(sizeof(NT_IO_REQUEST)==96, "NT I/O service ABI");

/* ---- run-time loader (LoadLibrary): same numbers for x64 SYSCALL and x86 int 0x80 ----
 * SYS_LDR_LOAD   a=ASCII name/path, b=LDR_F_*            -> module base, or -(Win32 error)
 * SYS_LDR_INIT   a=ldrent_t[] out, b=max                 -> number of modules whose DllMain must run now (dependencies first)
 * SYS_LDR_PROC   a=module base, b=name pointer or ordinal (<0x10000) -> address, or -(Win32 error)
 * SYS_LDR_UNLOAD a=base, b=0 plan (ldrent_t[] out in c, max in d) / 1 release -> count / 0
 * SYS_LDR_QUERY  a=0 name in b (0 = EXE) / 1 address in b / 2 path of base b into buffer c (size d) */
#define LDR_F_NOLOAD    1u   /* only find an already loaded module (adds a reference) */
#define LDR_F_IMAGEONLY 2u   /* map only: no imports, no DllMain (LOAD_LIBRARY_AS_DATAFILE / DONT_RESOLVE_DLL_REFERENCES) */
typedef struct { uint32_t base_lo, base_hi, entry_lo, entry_hi; } ldrent_t;
_Static_assert(sizeof(ldrent_t) == 16, "ldrent_t ABI");

#define KEY_UP    256
#define KEY_DOWN  257
#define KEY_LEFT  258
#define KEY_RIGHT 259
#define KEY_HOME  260
#define KEY_END   261
#define KEY_DEL   262
#define KEY_PGUP  263
#define KEY_PGDN  264

/* ---- console capture (SYS_CONCAP) ----
 * A terminal host (explorer.exe) asks the kernel to collect what its descendants print instead of drawing it on the
 * console, which the host owns while the desktop is up. SYS_KILL a=pid, b=exit code -> 0, or -1 (no such process,
 * already exited, the caller itself, or the session manager). */
#define CONCAP_BEGIN   0   /* start capturing the output of this process's descendants; clears buffer and flags */
#define CONCAP_READ    1   /* b = buffer, c = size -> bytes copied (0 = nothing pending) */
#define CONCAP_END     2   /* stop capturing; output goes back to the console */
#define CONCAP_STATUS  3   /* -> CONCAPF_* bits (CTRLC and LOST are cleared by reading them) */
#define CONCAPF_DISPLAY 1  /* a descendant mapped the framebuffer, presented a frame or changed the mode (sticky until BEGIN) */
#define CONCAPF_CTRLC   2  /* Ctrl+C was typed since BEGIN or the previous STATUS */
#define CONCAPF_LOST    4  /* the capture buffer overflowed and some output was dropped */

#define USER_FB_BASE 0x20000000ULL

typedef struct { uint64_t addr; uint32_t width, height, pitch, format; } fbinfo_t;  /* format 0=RGBX 1=BGRX */
typedef struct {
    uint64_t mem_total_kb, mem_free_kb, uptime_ms;
    uint32_t nprocs, cols, rows, fb_w, fb_h, _pad;
    char kernel[32];
} sysinfo_t;
typedef struct { int32_t pid, parent; uint32_t state; uint32_t _pad; uint64_t cpu_ticks; char name[32]; } psinfo_t;
#define O_READ   1
#define O_WRITE  2
#define O_CREATE 4
#define O_TRUNC  8
#define O_APPEND 16
/* dirent type: 1 = file (RAM fs), 2 = directory, 3 = file in the read-only initrd (programs live here) */
typedef struct { char name[48]; uint64_t size; uint32_t type, _pad; } dirent_t;
typedef struct { int32_t x, y, buttons, _pad; } mouse_t;
typedef struct { uint16_t year; uint8_t month, day, hour, min, sec, _pad; } rtc_t;

/* ---- display port (dxgkrnl) ---- */
typedef struct { uint64_t src; uint32_t pitch, _pad; int32_t x, y, w, h; } gfxpresent_t;   /* src: user pointer to the pixel at (x,y) */
typedef struct {
    uint32_t adapters, index;
    uint16_t vendor, device, subsys_vendor, subsys_device;
    uint8_t  bus, dev, func, has_pci;
    uint32_t revision, width, height, pitch, format, caps, primary, flags, _pad;   /* flags: GFXINFO_FLAG_* (was _pad[0]) */
    uint64_t vram_bytes, presents, pixels;
    char     driver[32], name[48];
} gfxinfo_t;
_Static_assert(sizeof(gfxpresent_t) == 32, "gfxpresent_t ABI");
_Static_assert(sizeof(gfxinfo_t) == 160, "gfxinfo_t ABI");
#define GFXINFO_FLAG_FALLBACK 0x1u   /* the bound miniport is a DXGK_DRIVER_FALLBACK driver (generic scanout of the firmware framebuffer) */
#define GFX_CAP_CPU_BLIT 0x01u
#define GFX_CAP_GPU_BLIT 0x02u
#define GFX_CAP_MODESET  0x04u
#define GFX_CAP_3D       0x08u

/* ---- display port: modes (SYS_GFXMODE) ---- */
#define GFX_CAP_DMA_SCANOUT 0x10u
#define GFXMODE_ENUM    0   /* adapter, index -> width, height, format, refresh */
#define GFXMODE_SET     1   /* adapter, width, height (must be an enumerated mode) */
#define GFXMODE_RESTORE 2   /* back to the boot (console) mode */
typedef struct { uint32_t op, adapter, index, width, height, format, refresh, _pad; } gfxmode_t;
_Static_assert(sizeof(gfxmode_t) == 32, "gfxmode_t ABI");
