#pragma once
/* dxgkrnl display port + miniport DDI (a compact, WDDM-shaped interface).
 * Display miniports (BasicDisplay.sys, bochsvga.sys, viogpudo.sys, later vendor drivers) call DxgkInitialize()
 * from DriverEntry. dxgkrnl enumerates PCI display adapters, offers each to the registered miniports
 * (vendor drivers first, DXGK_DRIVER_FALLBACK drivers last) and routes presents from user mode. */
#include <stdint.h>
#include <stddef.h>
#include "ntddk.h"
#include "abi.h"

#define DXGK_DDI_VERSION   1
#define DXGK_MAX_DRIVERS   8
#define DXGK_MAX_ADAPTERS  4

#define DXGK_OK               0
#define DXGK_E_FAIL          (-1)
#define DXGK_E_NOT_SUPPORTED (-2)
#define DXGK_E_INVALID       (-3)
#define DXGK_E_NO_MEMORY     (-4)

#define DXGK_DRIVER_FALLBACK 0x1u      /* only tried on adapters no other miniport claimed */

#define DXGK_CAP_CPU_BLIT    GFX_CAP_CPU_BLIT      /* DdiPresent copies pixels with the CPU */
#define DXGK_CAP_GPU_BLIT    GFX_CAP_GPU_BLIT      /* DdiPresent is executed by a 2D engine */
#define DXGK_CAP_MODESET     GFX_CAP_MODESET       /* DdiCommitVidPn can change the mode */
#define DXGK_CAP_3D          GFX_CAP_3D
#define DXGK_CAP_DMA_SCANOUT GFX_CAP_DMA_SCANOUT   /* the device scans out of system memory it reads by DMA */

enum { DXGK_FORMAT_RGBX = 0, DXGK_FORMAT_BGRX = 1 };   /* same numbering as BootInfo.fb_format */

#define POOLTAG(a, b, c, d) ((uint32_t)(uint8_t)(a) | ((uint32_t)(uint8_t)(b) << 8) | ((uint32_t)(uint8_t)(c) << 16) | ((uint32_t)(uint8_t)(d) << 24))

typedef struct { int32_t left, top, right, bottom; } DXGK_RECT;

typedef struct {                       /* firmware ("post") display handed over from the boot manager */
    uint64_t PhysicAddress;
    uint32_t Width, Height, Pitch, Format;
} DXGK_DISPLAY_INFORMATION;

typedef struct { uint32_t Width, Height, Format, RefreshRate; } DXGK_MODE;   /* always 32 bits per pixel */

typedef struct {
    uint32_t VendorId, DeviceId, SubsystemId, RevisionId;
    uint64_t DedicatedVideoMemory;
    uint32_t Capabilities, _pad;
    char     Description[48];
} DXGK_ADAPTER_INFO;

typedef struct {
    const void *Src;                   /* pixel for Dest.left/Dest.top, in the current address space */
    uint32_t    SrcPitch;              /* bytes per source row; pixel format = the adapter's mode format */
    DXGK_RECT   Dest;                  /* already clipped to the current mode */
} DXGK_PRESENT;

typedef struct {                       /* system-memory surface the boot console draws into (miniports that do not scan out the firmware fb) */
    void    *Base;                     /* kernel virtual address, stays valid for the life of the adapter */
    uint32_t Pitch, Width, Height, Format;
} DXGK_CONSOLE_SURFACE;

typedef struct {
    uint32_t Size, Version, Flags;
    const char *Name;
    int  (*DxgkDdiAddDevice)(const pci_info_t *PhysicalDeviceObject, void **MiniportDeviceContext);  /* pdo == NULL: root-enumerated */
    int  (*DxgkDdiStartDevice)(void *Ctx, DXGK_ADAPTER_INFO *AdapterInfo, DXGK_MODE *CurrentMode);
    void (*DxgkDdiStopDevice)(void *Ctx);
    void (*DxgkDdiRemoveDevice)(void *Ctx);
    int  (*DxgkDdiEnumVidPnModes)(void *Ctx, uint32_t Index, DXGK_MODE *Mode);   /* DXGK_E_INVALID past the end */
    int  (*DxgkDdiCommitVidPn)(void *Ctx, const DXGK_MODE *Mode);
    int  (*DxgkDdiPresent)(void *Ctx, const DXGK_PRESENT *Present);
    int  (*DxgkDdiGetConsoleSurface)(void *Ctx, DXGK_CONSOLE_SURFACE *Surface);   /* optional */
} DXGK_INITIALIZATION_DATA;

/* ---- services for miniports (exported by ntoskrnl.exe) ---- */
int  DxgkInitialize(const DXGK_INITIALIZATION_DATA *InitData);
int  DxgkCbQueryPostDisplayInformation(DXGK_DISPLAY_INFORMATION *Info);   /* read-only peek at the firmware display */
int  DxgkCbAcquirePostDisplayOwnership(DXGK_DISPLAY_INFORMATION *Info);   /* only one adapter can own it */
void DxgkCbReleasePostDisplayOwnership(void);

/* ---- kernel-internal side of the port ---- */
void DxgkStartAdapters(void);
int  DxgkGetAdapterCount(void);
int  DxgkQueryAdapterStatus(int adapter, gfxinfo_t *out);
int  DxgkPresent(const void *src, uint32_t pitch, int32_t x, int32_t y, int32_t w, int32_t h);
int  DxgkEnumDisplayModes(int adapter, uint32_t index, DXGK_MODE *mode);
int  DxgkSetDisplayMode(int adapter, const DXGK_MODE *mode);             /* must be one of the enumerated modes */
int  DxgkRestoreBootMode(void);                                          /* back to the firmware (console) geometry */
void KeSetGfxOwner(int pid);                                             /* console ownership; restores the boot mode on release */
void VidSetSurface(void *base, uint32_t pitch);                          /* bootvid.dll */
void VidSetFlushCallback(void (*cb)(uint32_t y0, uint32_t y1));
