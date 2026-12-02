/* ntoskrnl.exe - dxgkrnl: display port driver. Adapter discovery, miniport binding, present routing,
 * console redirection (for scanouts that are not the firmware framebuffer) and boot-mode restore. */
#include "kernel.h"

#ifndef LUMEN_HOST_TEST
static inline uint64_t irq_save(void) { uint64_t f; __asm__ volatile("pushfq; popq %0; cli" : "=r"(f) :: "memory"); return f; }
static inline void irq_restore(uint64_t f) { if (f & 0x200) __asm__ volatile("sti" ::: "memory"); }
#else
static inline uint64_t irq_save(void) { return 0; }
static inline void irq_restore(uint64_t f) { (void)f; }
#endif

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

static int g_busy;                                          /* a miniport call is in flight (console flushes arrive from the timer ISR) */
static uint32_t pend0 = 0xFFFFFFFFu, pend1;                 /* console rows waiting for the busy miniport */
static struct { int valid; uint8_t *base; uint32_t pitch, w, h, fmt; } con;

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

/* ---------------- presenting ---------------- */
static int present_core(adapter_t *a, const void *src, uint32_t pitch, int64_t x, int64_t y, int64_t w, int64_t h) {
    int64_t x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int64_t)a->mode.Width) x1 = a->mode.Width;
    if (y1 > (int64_t)a->mode.Height) y1 = a->mode.Height;
    if (x1 <= x0 || y1 <= y0) return DXGK_OK;             /* entirely off screen */
    DXGK_PRESENT p;
    p.Src = (const uint8_t *)src + (uint64_t)(y0 - y) * pitch + (uint64_t)(x0 - x) * 4;
    p.SrcPitch = pitch;
    p.Dest.left = (int32_t)x0; p.Dest.top = (int32_t)y0; p.Dest.right = (int32_t)x1; p.Dest.bottom = (int32_t)y1;
    g_busy = 1;
    int st = drivers[a->drv].DxgkDdiPresent(a->ctx, &p);
    g_busy = 0;
    if (st == DXGK_OK) { a->presents++; a->pixels += (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0); }
    return st;
}

static void console_present(uint32_t y0, uint32_t y1) {
    adapter_t *a = g_primary;
    if (!a || !con.valid) return;
    if (a->mode.Width != con.w || a->mode.Height != con.h) return;   /* display is not in the console geometry */
    if (y1 > con.h) y1 = con.h;
    if (y1 <= y0) return;
    present_core(a, con.base + (size_t)y0 * con.pitch, con.pitch, 0, y0, con.w, y1 - y0);
}

static void flush_pending(void) {
    for (;;) {
        uint64_t fl = irq_save();
        uint32_t a = pend0, b = pend1;
        pend0 = 0xFFFFFFFFu; pend1 = 0;
        irq_restore(fl);
        if (b <= a) return;
        console_present(a, b);
    }
}

static void console_flush_cb(uint32_t y0, uint32_t y1) {          /* called by bootvid, possibly from the timer ISR */
    uint64_t fl = irq_save();
    if (y0 < pend0) pend0 = y0;
    if (y1 > pend1) pend1 = y1;
    irq_restore(fl);
    if (!g_busy) flush_pending();
}

int DxgkPresent(const void *src, uint32_t pitch, int32_t x, int32_t y, int32_t w, int32_t h) {
    adapter_t *a = g_primary;
    if (!a || !src || w <= 0 || h <= 0) return DXGK_E_INVALID;
    int st = present_core(a, src, pitch, x, y, w, h);
    flush_pending();
    return st;
}

/* The console of a non-firmware scanout draws into the miniport's own surface; the existing picture is carried over. */
static void console_attach(adapter_t *a) {
    const DXGK_INITIALIZATION_DATA *dr = &drivers[a->drv];
    DXGK_CONSOLE_SURFACE s;
    const BootInfo *bi = boot_info();
    memset(&con, 0, sizeof con);
    if (!dr->DxgkDdiGetConsoleSurface) return;
    memset(&s, 0, sizeof s);
    if (dr->DxgkDdiGetConsoleSurface(a->ctx, &s) != DXGK_OK || !s.Base) return;
    if (!bi || !bi->fb_phys || s.Width != bi->fb_width || s.Height != bi->fb_height || s.Format != bi->fb_format) return;
    const uint8_t *fw = (const uint8_t *)(bi->hhdm + bi->fb_phys);
    for (uint32_t y = 0; y < s.Height; y++)
        memcpy((uint8_t *)s.Base + (size_t)y * s.Pitch, fw + (size_t)y * bi->fb_pitch, (size_t)s.Width * 4);
    uint64_t fl = irq_save();
    con.valid = 1; con.base = s.Base; con.pitch = s.Pitch; con.w = s.Width; con.h = s.Height; con.fmt = s.Format;
    VidSetSurface(s.Base, s.Pitch);
    VidSetFlushCallback(console_flush_cb);
    irq_restore(fl);
    console_present(0, con.h);
}

/* ---------------- adapter discovery ---------------- */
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
    if (g_primary) { g_primary->primary = 1; console_attach(g_primary); }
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
    if (drivers[a->drv].Flags & DXGK_DRIVER_FALLBACK) g->flags |= GFXINFO_FLAG_FALLBACK;
    g->presents = a->presents; g->pixels = a->pixels;
    copy_str(g->driver, drivers[a->drv].Name, sizeof g->driver);
    copy_str(g->name, a->info.Description, sizeof g->name);
    return DXGK_OK;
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
    DXGK_MODE want = *m, e;
    int listed = 0;
    for (uint32_t i = 0; i < 256 && DxgkEnumDisplayModes(idx, i, &e) == DXGK_OK; i++)
        if (e.Width == want.Width && e.Height == want.Height) { listed = 1; want.RefreshRate = e.RefreshRate; break; }
    if (!listed) return DXGK_E_INVALID;                    /* only modes the miniport enumerates */
    want.Format = a->mode.Format;                          /* the pixel format is fixed per adapter */
    if (g_busy) return DXGK_E_FAIL;
    g_busy = 1;
    int st = dr->DxgkDdiCommitVidPn(a->ctx, &want);
    g_busy = 0;
    if (st == DXGK_OK) a->mode = want;
    flush_pending();
    return st;
}

int DxgkRestoreBootMode(void) {
    adapter_t *a = g_primary;
    DXGK_DISPLAY_INFORMATION di;
    if (!a || g_busy || DxgkCbQueryPostDisplayInformation(&di) != DXGK_OK) return DXGK_E_FAIL;
    if (a->mode.Width == di.Width && a->mode.Height == di.Height) return DXGK_OK;
    DXGK_MODE m; m.Width = di.Width; m.Height = di.Height; m.Format = di.Format; m.RefreshRate = 0;
    return DxgkSetDisplayMode((int)(a - adapters), &m);
}

void KeSetGfxOwner(int pid) {
    if (pid == 0 && VidGetGfxOwner() != 0) DxgkRestoreBootMode();   /* console geometry first, then repaint it */
    VidSetGfxOwner(pid);
}
