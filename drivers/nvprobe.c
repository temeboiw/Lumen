/* nvprobe.sys - NVIDIA phase 1: READ-ONLY chip probe + firmware-framebuffer scanout.
 *
 * What it does: reads PMC_BOOT_0 (BAR0 + 0) once, decodes the chip generation (include/nvchip.h), logs the raw value with
 * DbgPrint so a real card can report itself, and then presents exactly like BasicDisplay (CPU copy into the firmware
 * framebuffer). It programs NOTHING on the GPU: no register writes, no PCI command-register writes, no modesetting.
 * What it does not do: acceleration, modesetting, display-engine access, firmware loading. Capabilities stay cpu-blit only.
 *
 * It claims a device only if ALL of these hold; any failure returns an error and dxgkrnl falls back to BasicDisplay:
 *   - PCI vendor 0x10DE, class display, valid MEMORY BAR0 of at least 4 KiB, memory decode already enabled by firmware
 *   - a firmware framebuffer exists and lies inside one of this device's memory BARs
 *   - BOOT_0 reads back as a plausible value (not 0 / all-ones) */
#include "../include/dxgkrnl.h"
#include "../include/nvchip.h"

#define NV_VENDOR    0x10DE
#define NV_BAR0_MIN  0x1000ULL

typedef struct {
    DXGK_DISPLAY_INFORMATION di;
    uint8_t *fb;
    uint64_t bytes;
    int owner;
    pci_info_t pci;
    uint32_t boot0;
    nv_chip_t chip;
} NV_CTX;

static const pci_bar_t *nv_bar_holding(const pci_info_t *p, uint64_t addr) {
    for (int i = 0; i < 6; i++) {
        const pci_bar_t *b = &p->bar[i];
        if ((b->flags & (PCI_BAR_VALID | PCI_BAR_IO)) != PCI_BAR_VALID) continue;
        if (addr >= b->base && addr < b->base + b->size) return b;
    }
    return 0;
}

static int NvAddDevice(const pci_info_t *pdo, void **ctx) {
    DXGK_DISPLAY_INFORMATION di;
    if (!pdo || pdo->vendor != NV_VENDOR || pdo->class_code != PCI_CLASS_DISPLAY) return DXGK_E_FAIL;
    if ((pdo->bar[0].flags & (PCI_BAR_VALID | PCI_BAR_IO)) != PCI_BAR_VALID || pdo->bar[0].size < NV_BAR0_MIN) return DXGK_E_FAIL;
    if (DxgkCbQueryPostDisplayInformation(&di) != DXGK_OK) return DXGK_E_FAIL;
    if (!nv_bar_holding(pdo, di.PhysicAddress)) return DXGK_E_FAIL;                /* boot display is on another adapter */
    NV_CTX *c = ExAllocatePoolZero(sizeof *c, POOLTAG('N', 'v', 'P', 'r'));
    if (!c) return DXGK_E_NO_MEMORY;
    c->di = di; c->pci = *pdo;
    *ctx = c;
    return DXGK_OK;
}

static void NvCleanup(NV_CTX *c) {
    if (c->fb) { MmUnmapIoSpace(c->fb, c->bytes); c->fb = 0; }
    if (c->owner) { DxgkCbReleasePostDisplayOwnership(); c->owner = 0; }
}

static void nv_describe(const NV_CTX *c, char *d, int cap) {
    int n = 0;
    const char *a = "NVIDIA ", *b = c->chip.arch, *e = " 0x", *f = " (probe only)";
    for (const char *s = a; *s && n < cap - 1; s++) d[n++] = *s;
    for (const char *s = b; *s && n < cap - 1; s++) d[n++] = *s;
    for (const char *s = e; *s && n < cap - 1; s++) d[n++] = *s;
    for (int sh = 8; sh >= 0; sh -= 4) if (n < cap - 1) d[n++] = "0123456789abcdef"[(c->chip.chipset >> sh) & 15];
    for (const char *s = f; *s && n < cap - 1; s++) d[n++] = *s;
    d[n] = 0;
}

static int NvStartDevice(void *vc, DXGK_ADAPTER_INFO *ai, DXGK_MODE *mode) {
    NV_CTX *c = vc;
    /* memory decode must already be on (firmware did it); we never write the PCI command register */
    if (!(PciReadConfig(&c->pci, 0x04, 2) & PCI_CMD_MEMORY)) { DbgPrint("nvprobe: memory decode is off, not touching the device\n"); return DXGK_E_FAIL; }
    volatile uint32_t *regs = MmMapIoSpace(c->pci.bar[0].base, NV_BAR0_MIN, MM_NONCACHED);
    if (!regs) return DXGK_E_NO_MEMORY;
    c->boot0 = regs[NV_PMC_BOOT_0 / 4];                                           /* the only access to the GPU registers: one read */
    MmUnmapIoSpace((void *)regs, NV_BAR0_MIN);
    DbgPrint("nvprobe: %02x:%02x.%u %04x:%04x rev %02x PMC_BOOT_0=%08x\n", c->pci.bus, c->pci.dev, c->pci.func, c->pci.vendor, c->pci.device, c->pci.revision, c->boot0);
    if (nv_decode_boot0(c->boot0, &c->chip)) { DbgPrint("nvprobe: BOOT_0 is not a plausible NVIDIA chip id, leaving the device to BasicDisplay\n"); return DXGK_E_FAIL; }
    DbgPrint("nvprobe: chipset 0x%03x rev %02x arch %s tier %d\n", c->chip.chipset, c->chip.revision, c->chip.arch, c->chip.tier);

    if (DxgkCbAcquirePostDisplayOwnership(&c->di) != DXGK_OK) return DXGK_E_FAIL;
    c->owner = 1;
    c->bytes = (uint64_t)c->di.Pitch * c->di.Height;
    c->fb = MmMapIoSpace(c->di.PhysicAddress, c->bytes, MM_WRITECOMBINED);
    if (!c->fb) { NvCleanup(c); return DXGK_E_NO_MEMORY; }
    const pci_bar_t *b = nv_bar_holding(&c->pci, c->di.PhysicAddress);
    ai->VendorId = c->pci.vendor; ai->DeviceId = c->pci.device;
    ai->SubsystemId = (uint32_t)c->pci.subsys_vendor | ((uint32_t)c->pci.subsys_device << 16);
    ai->RevisionId = c->pci.revision;
    ai->DedicatedVideoMemory = b ? b->size : c->bytes;
    ai->Capabilities = DXGK_CAP_CPU_BLIT;                                         /* nothing else is implemented */
    nv_describe(c, ai->Description, (int)sizeof ai->Description);
    mode->Width = c->di.Width; mode->Height = c->di.Height; mode->Format = c->di.Format; mode->RefreshRate = 0;
    return DXGK_OK;
}

static void NvStopDevice(void *vc) { NvCleanup(vc); }
static void NvRemoveDevice(void *vc) { ExFreePool(vc); }

static int NvEnumVidPnModes(void *vc, uint32_t i, DXGK_MODE *m) {
    NV_CTX *c = vc;
    if (i) return DXGK_E_INVALID;
    m->Width = c->di.Width; m->Height = c->di.Height; m->Format = c->di.Format; m->RefreshRate = 0;
    return DXGK_OK;
}
static int NvCommitVidPn(void *vc, const DXGK_MODE *m) {                          /* the firmware mode is the only mode */
    NV_CTX *c = vc;
    return (m->Width == c->di.Width && m->Height == c->di.Height && m->Format == c->di.Format) ? DXGK_OK : DXGK_E_NOT_SUPPORTED;
}

static int NvPresent(void *vc, const DXGK_PRESENT *p) {
    NV_CTX *c = vc;
    if (p->Dest.left < 0 || p->Dest.top < 0 || p->Dest.right <= p->Dest.left || p->Dest.bottom <= p->Dest.top ||
        (uint32_t)p->Dest.right > c->di.Width || (uint32_t)p->Dest.bottom > c->di.Height) return DXGK_E_INVALID;
    size_t w = (size_t)(p->Dest.right - p->Dest.left) * 4;
    const uint8_t *s = p->Src;
    uint8_t *d = c->fb + (size_t)p->Dest.top * c->di.Pitch + (size_t)p->Dest.left * 4;
    for (int32_t j = p->Dest.top; j < p->Dest.bottom; j++, s += p->SrcPitch, d += c->di.Pitch) memcpy(d, s, w);
#ifndef LUMEN_HOST_TEST                                                         /* x86-only; host tests may run on other CPUs */
    __asm__ volatile("sfence" ::: "memory");
#endif
    return DXGK_OK;
}

int DriverEntry(void) {
    DXGK_INITIALIZATION_DATA d;
    memset(&d, 0, sizeof d);
    d.Size = sizeof d; d.Version = DXGK_DDI_VERSION;                              /* vendor driver: tried before BasicDisplay */
    d.Name = "nvprobe.sys";
    d.DxgkDdiAddDevice = NvAddDevice;
    d.DxgkDdiStartDevice = NvStartDevice;
    d.DxgkDdiStopDevice = NvStopDevice;
    d.DxgkDdiRemoveDevice = NvRemoveDevice;
    d.DxgkDdiEnumVidPnModes = NvEnumVidPnModes;
    d.DxgkDdiCommitVidPn = NvCommitVidPn;
    d.DxgkDdiPresent = NvPresent;
    return DxgkInitialize(&d);
}
