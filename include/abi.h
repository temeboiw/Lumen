#pragma once
/* LUMEN OS system call ABI (shared by kernel and userland).
 * SYSCALL instruction: rax = number, args in rdi, rsi, rdx, r10, r8, r9.
 * Return value in rax. rcx and r11 are clobbered by the CPU. */
#include <stdint.h>

enum {
    SYS_EXIT = 0, SYS_WRITE, SYS_READKEY, SYS_POLLKEY, SYS_SLEEP, SYS_TICKS,
    SYS_YIELD, SYS_SPAWN, SYS_WAIT, SYS_GETPID, SYS_FS_LIST, SYS_FS_READ,
    SYS_MAPFB, SYS_SYSINFO, SYS_CLEAR, SYS_PS, SYS_REBOOT, SYS_SHUTDOWN,
    SYS_GETTIME,
    SYS_SBRK, SYS_MOUSE, SYS_OPEN, SYS_READ, SYS_FWRITE, SYS_CLOSE, SYS_UNLINK, SYS_MKDIR,
    SYS_READDIR, SYS_STAT, SYS_COUNT
};

#define KEY_UP    256
#define KEY_DOWN  257
#define KEY_LEFT  258
#define KEY_RIGHT 259
#define KEY_HOME  260
#define KEY_END   261
#define KEY_DEL   262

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
