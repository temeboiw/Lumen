#pragma once
#include <stdint.h>

#define LUMEN_BOOT_MAGIC  0x4E454D554C4F4F42ULL
#define KERNEL_VIRT_BASE  0xFFFFFFFF80000000ULL
#define HHDM_BASE         0xFFFF800000000000ULL

enum { MEM_USABLE = 1, MEM_RESERVED, MEM_ACPI_RECLAIM, MEM_ACPI_NVS, MEM_BOOTLOADER };

typedef struct {
    uint64_t base, length;
    uint32_t type, _pad;
} MemRegion;

typedef struct {
    uint64_t magic;
    uint64_t hhdm;
    uint64_t fb_phys;
    uint32_t fb_width, fb_height, fb_pitch, fb_format; /* format: 0 = RGBX, 1 = BGRX */
    uint64_t mem_regions;   /* virtual address (HHDM) of MemRegion[] */
    uint64_t mem_count;
    uint64_t max_phys;
    uint64_t kernel_phys, kernel_size;
    uint64_t modules;       /* virtual (HHDM) address of BootModule[] */
    uint64_t module_count;
    uint64_t files;         /* virtual (HHDM) address of BootFile[] (preloaded files for the RAM disk) */
    uint64_t file_count;
    uint64_t rsdp_phys;
} BootInfo;

/* A kernel-mode image loaded and linked by the boot loader (ntoskrnl.exe, hal.dll, *.sys ...) */
typedef struct {
    char name[32];
    uint64_t base, size, entry;   /* virtual addresses */
    uint32_t is_driver, _pad;
} BootModule;

typedef struct {
    char path[96];               /* e.g. /Windows/System32/cmd.exe */
    uint64_t data_phys, size;
} BootFile;
