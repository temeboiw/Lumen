/* basicdisplay.sys - Lumen Basic Display driver (cf. Microsoft's Basic Display Driver).
 * Scans out the firmware (UEFI GOP) framebuffer; present = CPU copy into a write-combined mapping of it.
 * Registered as the fallback miniport: it only gets adapters that no vendor miniport claimed. */
#include "../include/dxgkrnl.h"

typedef struct {
    DXGK_DISPLAY_INFORMATION di;
    uint8_t *fb;
    uint64_t bytes;
    int owner, has_pci;
    pci_info_t pci;
} BASIC_CTX;

static const pci_bar_t *bar_holding(const pci_info_t *p, uint64_t addr) {
    for (int i = 0; i < 6; i++) {
        const pci_bar_t *b = &p->bar[i];
        if ((b->flags & (PCI_BAR_VALID | PCI_BAR_IO)) != PCI_BAR_VALID) continue;
        if (addr >= b->base && addr < b->base + b->size) return b;
    }
    return 0;
}

static int BasicAddDevice(const pci_info_t *pdo, void **ctx) {
    DXGK_DISPLAY_INFORMATION di;
    if (DxgkCbQueryPostDisplayInformation(&di) != DXGK_OK) return DXGK_E_FAIL;      /* no firmware framebuffer */
    if (pdo && !bar_holding(pdo, di.PhysicAddress)) return DXGK_E_FAIL;              /* boot display lives on another adapter */
    BASIC_CTX *c = ExAllocatePoolZero(sizeof *c, POOLTAG('B', 's', 'c', 'D'));
    if (!c) return DXGK_E_NO_MEMORY;
    c->di = di;
    if (pdo) { c->has_pci = 1; c->pci = *pdo; }
    *ctx = c;
    return DXGK_OK;
}

static int BasicStartDevice(void *vc, DXGK_ADAPTER_INFO *ai, DXGK_MODE *mode) {
    BASIC_CTX *c = vc;
    if (DxgkCbAcquirePostDisplayOwnership(&c->di) != DXGK_OK) return DXGK_E_FAIL;
    c->owner = 1;
    c->bytes = (uint64_t)c->di.Pitch * c->di.Height;
    c->fb = MmMapIoSpace(c->di.PhysicAddress, c->bytes, MM_WRITECOMBINED);
    if (!c->fb) { DxgkCbReleasePostDisplayOwnership(); c->owner = 0; return DXGK_E_NO_MEMORY; }
    const char *vn = "Display";
    ai->DedicatedVideoMemory = c->bytes;
    if (c->has_pci) {
        const pci_bar_t *b = bar_holding(&c->pci, c->di.PhysicAddress);
        ai->VendorId = c->pci.vendor; ai->DeviceId = c->pci.device;
        ai->SubsystemId = (uint32_t)c->pci.subsys_vendor | ((uint32_t)c->pci.subsys_device << 16);
        ai->RevisionId = c->pci.revision;
        if (b) ai->DedicatedVideoMemory = b->size;
        vn = pci_vendor_name(c->pci.vendor);
    }
    ai->Capabilities = DXGK_CAP_CPU_BLIT;
    const char *pre = "Lumen Basic Display Adapter (";
    int n = 0;
    for (const char *s = pre; *s && n < 40; s++) ai->Description[n++] = *s;
    for (const char *s = vn; *s && n < 46; s++) ai->Description[n++] = *s;
    ai->Description[n++] = ')';
    ai->Description[n] = 0;
    mode->Width = c->di.Width; mode->Height = c->di.Height; mode->Format = c->di.Format; mode->RefreshRate = 0;
    return DXGK_OK;
}

static void BasicStopDevice(void *vc) {
    BASIC_CTX *c = vc;
    if (c->fb) { MmUnmapIoSpace(c->fb, c->bytes); c->fb = 0; }
    if (c->owner) { DxgkCbReleasePostDisplayOwnership(); c->owner = 0; }
}
static void BasicRemoveDevice(void *vc) { ExFreePool(vc); }

static int BasicEnumVidPnModes(void *vc, uint32_t i, DXGK_MODE *m) {
    BASIC_CTX *c = vc;
    if (i) return DXGK_E_INVALID;
    m->Width = c->di.Width; m->Height = c->di.Height; m->Format = c->di.Format; m->RefreshRate = 0;
    return DXGK_OK;
}
static int BasicCommitVidPn(void *vc, const DXGK_MODE *m) {           /* the firmware mode is the only mode */
    BASIC_CTX *c = vc;
    return (m->Width == c->di.Width && m->Height == c->di.Height && m->Format == c->di.Format) ? DXGK_OK : DXGK_E_NOT_SUPPORTED;
}

static int BasicPresent(void *vc, const DXGK_PRESENT *p) {
    BASIC_CTX *c = vc;
    if (p->Dest.left < 0 || p->Dest.top < 0 || p->Dest.right <= p->Dest.left || p->Dest.bottom <= p->Dest.top ||
        (uint32_t)p->Dest.right > c->di.Width || (uint32_t)p->Dest.bottom > c->di.Height) return DXGK_E_INVALID;
    size_t w = (size_t)(p->Dest.right - p->Dest.left) * 4;
    const uint8_t *s = p->Src;
    uint8_t *d = c->fb + (size_t)p->Dest.top * c->di.Pitch + (size_t)p->Dest.left * 4;
    for (int32_t j = p->Dest.top; j < p->Dest.bottom; j++, s += p->SrcPitch, d += c->di.Pitch) memcpy(d, s, w);
    __asm__ volatile("sfence" ::: "memory");
    return DXGK_OK;
}

int DriverEntry(void) {
    DXGK_INITIALIZATION_DATA d;
    memset(&d, 0, sizeof d);
    d.Size = sizeof d; d.Version = DXGK_DDI_VERSION; d.Flags = DXGK_DRIVER_FALLBACK;
    d.Name = "basicdisplay.sys";
    d.DxgkDdiAddDevice = BasicAddDevice;
    d.DxgkDdiStartDevice = BasicStartDevice;
    d.DxgkDdiStopDevice = BasicStopDevice;
    d.DxgkDdiRemoveDevice = BasicRemoveDevice;
    d.DxgkDdiEnumVidPnModes = BasicEnumVidPnModes;
    d.DxgkDdiCommitVidPn = BasicCommitVidPn;
    d.DxgkDdiPresent = BasicPresent;
    return DxgkInitialize(&d);
}
