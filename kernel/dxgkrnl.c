/* ntoskrnl.exe - dxgkrnl: display port driver. Adapter discovery, miniport binding, present routing. */
#include "kernel.h"

typedef struct {
    int owns_boot, primary, drv, has_pci;
    void *ctx;
    pci_info_t pci;
    DXGK_ADAPTER_INFO info;
    DXGK_MODE mode;
    uint64_t presents, pixels;
} adapter_t;

static DXGK_INITIALIZATION_DATA drivers[DXGK_MAX_DRIVERS];
static int ndrivers;
static adapter_t adapters[DXGK_MAX_ADAPTERS];
static int nadapters;
static adapter_t *g_primary;
static int boot_display_owned;

static void copy_str(char *d, const char *s, size_t n) {
    size_t i = 0;
    if (s) for (; i + 1 < n && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}

int DxgkInitialize(const DXGK_INITIALIZATION_DATA *d) {
    if (!d || d->Size != sizeof *d || d->Version != DXGK_DDI_VERSION) return DXGK_E_INVALID;
    if (!d->Name || !d->DxgkDdiAddDevice || !d->DxgkDdiStartDevice || !d->DxgkDdiPresent) return DXGK_E_INVALID;
    if (ndrivers >= DXGK_MAX_DRIVERS) return DXGK_E_NO_MEMORY;
    drivers[ndrivers++] = *d;
    return DXGK_OK;
}

int DxgkCbQueryPostDisplayInformation(DXGK_DISPLAY_INFORMATION *out) {
    const BootInfo *bi = boot_info();
    if (!out || !bi || !bi->fb_phys || !bi->fb_width || !bi->fb_height) return DXGK_E_FAIL;
    out->PhysicAddress = bi->fb_phys; out->Width = bi->fb_width; out->Height = bi->fb_height;
    out->Pitch = bi->fb_pitch; out->Format = bi->fb_format;
    return DXGK_OK;
}
int DxgkCbAcquirePostDisplayOwnership(DXGK_DISPLAY_INFORMATION *out) {
    if (boot_display_owned) return DXGK_E_FAIL;
    if (DxgkCbQueryPostDisplayInformation(out)) return DXGK_E_FAIL;
    boot_display_owned = 1;
    return DXGK_OK;
}
void DxgkCbReleasePostDisplayOwnership(void) { boot_display_owned = 0; }

/* Offer one device (pci == NULL: root-enumerated) to the miniports of one class; first that starts wins. */
static int start_on(const pci_info_t *pci, int fallback_pass) {
    for (int d = 0; d < ndrivers && nadapters < DXGK_MAX_ADAPTERS; d++) {
        const DXGK_INITIALIZATION_DATA *dr = &drivers[d];
        if (((dr->Flags & DXGK_DRIVER_FALLBACK) != 0) != (fallback_pass != 0)) continue;
        void *ctx = 0;
        if (dr->DxgkDdiAddDevice(pci, &ctx) != DXGK_OK) continue;
        adapter_t *a = &adapters[nadapters];
        memset(a, 0, sizeof *a);
        int owned_before = boot_display_owned;
        int st = dr->DxgkDdiStartDevice(ctx, &a->info, &a->mode);
        if (st == DXGK_OK && (a->mode.Width == 0 || a->mode.Height == 0)) {
            if (dr->DxgkDdiStopDevice) dr->DxgkDdiStopDevice(ctx);
            st = DXGK_E_FAIL;
        }
        if (st != DXGK_OK) {                       /* failed start: let the next miniport try */
            if (dr->DxgkDdiRemoveDevice) dr->DxgkDdiRemoveDevice(ctx);
            memset(a, 0, sizeof *a);
            continue;
        }
        a->info.Description[sizeof a->info.Description - 1] = 0;
        a->drv = d; a->ctx = ctx; a->owns_boot = !owned_before && boot_display_owned;
        if (pci) { a->has_pci = 1; a->pci = *pci; }
        nadapters++;
        return 1;
    }
    return 0;
}

void DxgkStartAdapters(void) {
    nadapters = 0; g_primary = 0;
    for (int i = 0; i < PciGetDeviceCount(); i++) {
        const pci_info_t *p = PciGetDevice(i);
        if (p->class_code != PCI_CLASS_DISPLAY) continue;
        if (!start_on(p, 0)) start_on(p, 1);
    }
    if (nadapters == 0 && ndrivers) start_on(0, 1);       /* nothing claimed a PCI adapter: root-enumerated fallback */
    for (int i = 0; i < nadapters; i++) if (adapters[i].owns_boot) g_primary = &adapters[i];
    if (!g_primary && nadapters) g_primary = &adapters[0];
    if (g_primary) g_primary->primary = 1;
}

int DxgkGetAdapterCount(void) { return nadapters; }

int DxgkQueryAdapterStatus(int idx, gfxinfo_t *g) {
    if (idx < 0 || idx >= nadapters || !g) return DXGK_E_INVALID;
    const adapter_t *a = &adapters[idx];
    memset(g, 0, sizeof *g);
    g->adapters = (uint32_t)nadapters; g->index = (uint32_t)idx; g->primary = a->primary;
    g->vendor = (uint16_t)a->info.VendorId; g->device = (uint16_t)a->info.DeviceId;
    g->subsys_vendor = (uint16_t)(a->info.SubsystemId & 0xFFFF); g->subsys_device = (uint16_t)(a->info.SubsystemId >> 16);
    g->revision = a->info.RevisionId;
    if (a->has_pci) { g->has_pci = 1; g->bus = a->pci.bus; g->dev = a->pci.dev; g->func = a->pci.func; }
    g->width = a->mode.Width; g->height = a->mode.Height; g->format = a->mode.Format;
    g->pitch = a->mode.Width * 4;
    g->caps = a->info.Capabilities; g->vram_bytes = a->info.DedicatedVideoMemory;
    g->presents = a->presents; g->pixels = a->pixels;
    copy_str(g->driver, drivers[a->drv].Name, sizeof g->driver);
    copy_str(g->name, a->info.Description, sizeof g->name);
    return DXGK_OK;
}

/* Present a rectangle of 32-bit pixels. (x,y) is where src's first pixel lands on the primary adapter's display. */
int DxgkPresent(const void *src, uint32_t pitch, int32_t x, int32_t y, int32_t w, int32_t h) {
    adapter_t *a = g_primary;
    if (!a || !src || w <= 0 || h <= 0) return DXGK_E_INVALID;
    int64_t x0 = x, y0 = y, x1 = (int64_t)x + w, y1 = (int64_t)y + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int64_t)a->mode.Width) x1 = a->mode.Width;
    if (y1 > (int64_t)a->mode.Height) y1 = a->mode.Height;
    if (x1 <= x0 || y1 <= y0) return DXGK_OK;             /* entirely off screen */
    DXGK_PRESENT p;
    p.Src = (const uint8_t *)src + (uint64_t)(y0 - y) * pitch + (uint64_t)(x0 - x) * 4;
    p.SrcPitch = pitch;
    p.Dest.left = (int32_t)x0; p.Dest.top = (int32_t)y0; p.Dest.right = (int32_t)x1; p.Dest.bottom = (int32_t)y1;
    int st = drivers[a->drv].DxgkDdiPresent(a->ctx, &p);
    if (st == DXGK_OK) { a->presents++; a->pixels += (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0); }
    return st;
}

int DxgkEnumDisplayModes(int idx, uint32_t i, DXGK_MODE *m) {
    if (idx < 0 || idx >= nadapters || !m) return DXGK_E_INVALID;
    const DXGK_INITIALIZATION_DATA *dr = &drivers[adapters[idx].drv];
    if (dr->DxgkDdiEnumVidPnModes) return dr->DxgkDdiEnumVidPnModes(adapters[idx].ctx, i, m);
    if (i) return DXGK_E_INVALID;
    *m = adapters[idx].mode;
    return DXGK_OK;
}

int DxgkSetDisplayMode(int idx, const DXGK_MODE *m) {
    if (idx < 0 || idx >= nadapters || !m || !m->Width || !m->Height) return DXGK_E_INVALID;
    adapter_t *a = &adapters[idx];
    const DXGK_INITIALIZATION_DATA *dr = &drivers[a->drv];
    if (!dr->DxgkDdiCommitVidPn) return DXGK_E_NOT_SUPPORTED;
    int st = dr->DxgkDdiCommitVidPn(a->ctx, m);
    if (st == DXGK_OK) a->mode = *m;
    return st;
}
