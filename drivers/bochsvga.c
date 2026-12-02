/* bochsvga.sys - QEMU/Bochs "standard VGA" (1234:1111) miniport.
 * Programs modes through the VBE "dispi" registers (BAR2 + 0x500) and presents into the linear framebuffer (BAR0).
 * The firmware mode is kept at start so the boot console stays valid; the boot mode is restored on demand. */
#include "../include/dxgkrnl.h"
#include "../include/dxgkmodes.h"

#ifndef BV_R16
#define BV_R16(a)    (*(volatile uint16_t *)(a))
#define BV_W16(a, v) (*(volatile uint16_t *)(a) = (uint16_t)(v))
#endif

enum { VBE_ID = 0, VBE_XRES, VBE_YRES, VBE_BPP, VBE_ENABLE, VBE_BANK, VBE_VIRT_W, VBE_VIRT_H, VBE_XOFF, VBE_YOFF, VBE_VMEM64K };
#define VBE_ENABLED 0x01
#define VBE_LFB     0x40
#define BV_MAX_FB   (256ULL << 20)

typedef struct {
    pci_info_t pci;
    uint8_t *mmio, *fb, *vbe;
    uint64_t vram;
    uint32_t boot_w, boot_h, w, h, pitch;
    int owner;
} BOCHS;

#define RD(g, i)    BV_R16((g)->vbe + (i) * 2)
#define WR(g, i, v) BV_W16((g)->vbe + (i) * 2, (v))

static void BochsCleanup(BOCHS *g) {
    if (g->fb) { MmUnmapIoSpace(g->fb, g->vram); g->fb = 0; }
    if (g->mmio) { MmUnmapIoSpace(g->mmio, 0x1000); g->mmio = 0; }
    if (g->owner) { DxgkCbReleasePostDisplayOwnership(); g->owner = 0; }
}

static int BochsAddDevice(const pci_info_t *pdo, void **ctx) {
    if (!pdo || pdo->vendor != 0x1234 || pdo->device != 0x1111) return DXGK_E_FAIL;
    if ((pdo->bar[0].flags & (PCI_BAR_VALID | PCI_BAR_IO)) != PCI_BAR_VALID) return DXGK_E_FAIL;
    if ((pdo->bar[2].flags & (PCI_BAR_VALID | PCI_BAR_IO)) != PCI_BAR_VALID || pdo->bar[2].size < 0x520) return DXGK_E_FAIL;
    BOCHS *g = ExAllocatePoolZero(sizeof *g, POOLTAG('B', 'o', 'c', 'h'));
    if (!g) return DXGK_E_NO_MEMORY;
    g->pci = *pdo;
    *ctx = g;
    return DXGK_OK;
}

static int BochsStartDevice(void *vg, DXGK_ADAPTER_INFO *ai, DXGK_MODE *mode) {
    BOCHS *g = vg;
    DXGK_DISPLAY_INFORMATION di;
    if (DxgkCbQueryPostDisplayInformation(&di) != DXGK_OK) return DXGK_E_FAIL;
    if (di.Format != DXGK_FORMAT_BGRX || di.PhysicAddress != g->pci.bar[0].base) return DXGK_E_FAIL;   /* firmware fb = start of VRAM */
    uint64_t mb = g->pci.bar[2].size < 0x1000 ? g->pci.bar[2].size : 0x1000;
    g->mmio = MmMapIoSpace(g->pci.bar[2].base, mb, MM_NONCACHED);
    if (!g->mmio) return DXGK_E_NO_MEMORY;
    g->vbe = g->mmio + 0x500;
    if ((RD(g, VBE_ID) & 0xFFF0) != 0xB0C0) { BochsCleanup(g); return DXGK_E_FAIL; }
    if (!(RD(g, VBE_ENABLE) & VBE_ENABLED) || RD(g, VBE_BPP) != 32 || RD(g, VBE_XRES) != di.Width || RD(g, VBE_YRES) != di.Height ||
        (uint32_t)RD(g, VBE_VIRT_W) * 4 != di.Pitch) { BochsCleanup(g); return DXGK_E_FAIL; }   /* not the mode the console assumes */
    g->vram = (uint64_t)RD(g, VBE_VMEM64K) * 65536;
    if (!g->vram || g->vram > g->pci.bar[0].size) g->vram = g->pci.bar[0].size;
    if (g->vram > BV_MAX_FB) g->vram = BV_MAX_FB;
    if ((uint64_t)di.Pitch * di.Height > g->vram) { BochsCleanup(g); return DXGK_E_FAIL; }
    g->fb = MmMapIoSpace(g->pci.bar[0].base, g->vram, MM_WRITECOMBINED);
    if (!g->fb) { BochsCleanup(g); return DXGK_E_NO_MEMORY; }
    if (DxgkCbAcquirePostDisplayOwnership(&di) != DXGK_OK) { BochsCleanup(g); return DXGK_E_FAIL; }
    g->owner = 1;
    g->boot_w = g->w = di.Width; g->boot_h = g->h = di.Height; g->pitch = di.Pitch;
    ai->VendorId = g->pci.vendor; ai->DeviceId = g->pci.device;
    ai->SubsystemId = (uint32_t)g->pci.subsys_vendor | ((uint32_t)g->pci.subsys_device << 16);
    ai->RevisionId = g->pci.revision;
    ai->DedicatedVideoMemory = g->vram;
    ai->Capabilities = DXGK_CAP_CPU_BLIT | DXGK_CAP_MODESET;
    const char *d = "QEMU Standard VGA (Bochs VBE)";
    int n = 0; while (d[n] && n < 47) { ai->Description[n] = d[n]; n++; } ai->Description[n] = 0;
    mode->Width = g->w; mode->Height = g->h; mode->Format = DXGK_FORMAT_BGRX; mode->RefreshRate = 0;
    return DXGK_OK;
}

static void BochsStopDevice(void *vg) { BochsCleanup(vg); }
static void BochsRemoveDevice(void *vg) { ExFreePool(vg); }

static int BochsEnumVidPnModes(void *vg, uint32_t i, DXGK_MODE *m) {
    BOCHS *g = vg;
    uint32_t w, h;
    if (dxgk_mode_at(g->boot_w, g->boot_h, g->vram, i, &w, &h)) return DXGK_E_INVALID;
    m->Width = w; m->Height = h; m->Format = DXGK_FORMAT_BGRX; m->RefreshRate = 0;
    return DXGK_OK;
}

static void BochsProgram(BOCHS *g, uint32_t w, uint32_t h) {
    WR(g, VBE_ENABLE, 0);                                  /* registers are only reliably writable while disabled */
    WR(g, VBE_XRES, w); WR(g, VBE_YRES, h); WR(g, VBE_BPP, 32);
    WR(g, VBE_ENABLE, VBE_ENABLED | VBE_LFB);              /* memory is cleared by the enable */
}

static int BochsCommitVidPn(void *vg, const DXGK_MODE *m) {
    BOCHS *g = vg;
    if (!dxgk_mode_valid(g->boot_w, g->boot_h, g->vram, m->Width, m->Height)) return DXGK_E_NOT_SUPPORTED;
    if (m->Width == g->w && m->Height == g->h) return DXGK_OK;
    uint32_t ow = g->w, oh = g->h;
    BochsProgram(g, m->Width, m->Height);
    if (RD(g, VBE_XRES) != m->Width || RD(g, VBE_YRES) != m->Height || (uint64_t)RD(g, VBE_VIRT_W) * 4 * m->Height > g->vram) {
        BochsProgram(g, ow, oh);                           /* the device refused: go back */
        return DXGK_E_FAIL;
    }
    g->w = m->Width; g->h = m->Height; g->pitch = (uint32_t)RD(g, VBE_VIRT_W) * 4;
    return DXGK_OK;
}

static int BochsPresent(void *vg, const DXGK_PRESENT *p) {
    BOCHS *g = vg;
    if (p->Dest.left < 0 || p->Dest.top < 0 || p->Dest.right <= p->Dest.left || p->Dest.bottom <= p->Dest.top ||
        (uint32_t)p->Dest.right > g->w || (uint32_t)p->Dest.bottom > g->h) return DXGK_E_INVALID;
    size_t w = (size_t)(p->Dest.right - p->Dest.left) * 4;
    const uint8_t *s = p->Src;
    uint8_t *d = g->fb + (size_t)p->Dest.top * g->pitch + (size_t)p->Dest.left * 4;
    for (int32_t j = p->Dest.top; j < p->Dest.bottom; j++, s += p->SrcPitch, d += g->pitch) memcpy(d, s, w);
    __asm__ volatile("sfence" ::: "memory");
    return DXGK_OK;
}

int DriverEntry(void) {
    DXGK_INITIALIZATION_DATA d;
    memset(&d, 0, sizeof d);
    d.Size = sizeof d; d.Version = DXGK_DDI_VERSION;
    d.Name = "bochsvga.sys";
    d.DxgkDdiAddDevice = BochsAddDevice;
    d.DxgkDdiStartDevice = BochsStartDevice;
    d.DxgkDdiStopDevice = BochsStopDevice;
    d.DxgkDdiRemoveDevice = BochsRemoveDevice;
    d.DxgkDdiEnumVidPnModes = BochsEnumVidPnModes;
    d.DxgkDdiCommitVidPn = BochsCommitVidPn;
    d.DxgkDdiPresent = BochsPresent;
    return DxgkInitialize(&d);
}
