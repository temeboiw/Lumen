/* viogpudo.sys - virtio-gpu (1af4:1050, also virtio-vga) display-only miniport, 2D.
 * virtio 1.x PCI transport, one split virtqueue (controlq) driven by polling.
 * The scanout is a guest-memory resource: present = copy into the backing store, TRANSFER_TO_HOST_2D, RESOURCE_FLUSH.
 * The boot-size "console" resource lives for the life of the adapter; other modes get a temporary second resource. */
#include "../include/dxgkrnl.h"
#include "../include/dxgkmodes.h"

#ifndef VG_R16
#define VG_R8(a)     (*(volatile uint8_t *)(a))
#define VG_R16(a)    (*(volatile uint16_t *)(a))
#define VG_R32(a)    (*(volatile uint32_t *)(a))
#define VG_W8(a, v)  (*(volatile uint8_t *)(a) = (uint8_t)(v))
#define VG_W16(a, v) (*(volatile uint16_t *)(a) = (uint16_t)(v))
#define VG_W32(a, v) (*(volatile uint32_t *)(a) = (uint32_t)(v))
#endif

#define VIRTIO_VENDOR     0x1AF4
#define VIRTIO_GPU_DEVICE 0x1050
#define VG_MAX_SURF       (32ULL << 20)
#define VG_WAIT_ITERS     200000u

/* virtio-pci capability types and common-config offsets */
enum { CAP_COMMON = 1, CAP_NOTIFY = 2, CAP_ISR = 3, CAP_DEVICE = 4 };
enum { CC_DFSEL = 0x00, CC_DF = 0x04, CC_GFSEL = 0x08, CC_GF = 0x0C, CC_STATUS = 0x14, CC_QSEL = 0x16, CC_QSIZE = 0x18,
       CC_QENABLE = 0x1C, CC_QNOFF = 0x1E, CC_QDESC = 0x20, CC_QAVAIL = 0x28, CC_QUSED = 0x30 };
enum { ST_ACK = 1, ST_DRIVER = 2, ST_DRIVER_OK = 4, ST_FEATURES_OK = 8 };

/* virtio-gpu 2D commands and responses */
enum { CMD_GET_DISPLAY_INFO = 0x100, CMD_RESOURCE_CREATE_2D = 0x101, CMD_RESOURCE_UNREF = 0x102, CMD_SET_SCANOUT = 0x103,
       CMD_RESOURCE_FLUSH = 0x104, CMD_TRANSFER_TO_HOST_2D = 0x105, CMD_RESOURCE_ATTACH_BACKING = 0x106 };
enum { RESP_OK_NODATA = 0x1100, RESP_OK_DISPLAY_INFO = 0x1101 };
enum { FMT_B8G8R8X8 = 2, FMT_R8G8B8X8 = 134 };               /* byte order in memory; matches BGRX / RGBX */

typedef struct { uint64_t addr; uint32_t len; uint16_t flags, next; } VQ_DESC;

typedef struct { uint8_t *va; uint64_t pa, bytes; uint32_t w, h, id; } SURF;

typedef struct {
    pci_info_t pci;
    uint8_t *map[6]; uint64_t mapbytes[6];
    uint8_t *cc, *notify_addr;
    uint16_t qsize, avail_idx, last_used;
    uint8_t *qmem; uint64_t qpa;
    uint8_t *cmd; uint64_t cmd_pa;
    uint32_t rl[4], pl[4];
    int owner, dead, started;
    uint32_t fmt, vfmt, boot_w, boot_h;
    SURF con, extra, *cur;
} VG;

/* ---------------- virtio PCI transport ---------------- */
static uint8_t *vg_bar(VG *g, uint32_t bar) {
    if (bar > 5 || (g->pci.bar[bar].flags & (PCI_BAR_VALID | PCI_BAR_IO)) != PCI_BAR_VALID) return 0;
    if (!g->map[bar]) {
        uint64_t n = g->pci.bar[bar].size < (1u << 20) ? g->pci.bar[bar].size : (1u << 20);
        g->map[bar] = MmMapIoSpace(g->pci.bar[bar].base, n, MM_NONCACHED);
        g->mapbytes[bar] = n;
    }
    return g->map[bar];
}

typedef struct { int found; uint32_t bar, off, len; } VCAP;

static void vg_parse_caps(const pci_info_t *p, VCAP *common, VCAP *notify, uint32_t *mult, VCAP *dev) {
    uint32_t pos = p->cap_ptr;
    for (int n = 0; pos >= 0x40 && pos < 0xFC && n < 48; n++) {
        uint32_t id = PciReadConfig(p, pos, 1), next = PciReadConfig(p, pos + 1, 1);
        if (id == 0x09) {                                   /* vendor-specific = virtio capability */
            uint32_t type = PciReadConfig(p, pos + 3, 1);
            VCAP c; c.found = 1; c.bar = PciReadConfig(p, pos + 4, 1); c.off = PciReadConfig(p, pos + 8, 4); c.len = PciReadConfig(p, pos + 12, 4);
            if (type == CAP_COMMON && !common->found) *common = c;
            else if (type == CAP_NOTIFY && !notify->found) { *notify = c; *mult = PciReadConfig(p, pos + 16, 4); }
            else if (type == CAP_DEVICE && !dev->found) *dev = c;
        }
        pos = next & 0xFC;
    }
}

static void vg_reset(VG *g) {
    if (!g->cc) return;
    VG_W8(g->cc + CC_STATUS, 0);
    for (int i = 0; i < 1000 && VG_R8(g->cc + CC_STATUS) != 0; i++) KeStallExecutionProcessor(100);
}

/* ---------------- controlq: batched command submission, polled ---------------- */
static uint8_t *REQ(VG *g, int k) { return g->cmd + (size_t)k * 1024; }
static uint8_t *RSP(VG *g, int k) { return g->cmd + (size_t)k * 1024 + 512; }
static void put_hdr(uint8_t *p, uint32_t type) { memset(p, 0, 24); *(uint32_t *)p = type; }
static void put_rect(uint8_t *p, uint32_t x, uint32_t y, uint32_t w, uint32_t h) { uint32_t *r = (uint32_t *)p; r[0] = x; r[1] = y; r[2] = w; r[3] = h; }

static int vg_exec(VG *g, int n) {                          /* slots 0..n-1 are prepared; each is req + resp descriptor chain */
    volatile VQ_DESC *desc = (volatile VQ_DESC *)g->qmem;
    volatile uint16_t *avail = (volatile uint16_t *)(g->qmem + 16u * g->qsize);
    volatile uint16_t *used = (volatile uint16_t *)(g->qmem + 4096);
    if (g->dead) return -1;
    for (int k = 0; k < n; k++) {
        desc[2 * k].addr = g->cmd_pa + (uint64_t)k * 1024; desc[2 * k].len = g->rl[k]; desc[2 * k].flags = 1; desc[2 * k].next = (uint16_t)(2 * k + 1);
        desc[2 * k + 1].addr = g->cmd_pa + (uint64_t)k * 1024 + 512; desc[2 * k + 1].len = g->pl[k]; desc[2 * k + 1].flags = 2; desc[2 * k + 1].next = 0;
        *(volatile uint32_t *)RSP(g, k) = 0;
        avail[2 + ((g->avail_idx + k) % g->qsize)] = (uint16_t)(2 * k);
    }
    __asm__ volatile("" ::: "memory");
    g->avail_idx = (uint16_t)(g->avail_idx + n);
    avail[1] = g->avail_idx;
    __asm__ volatile("mfence" ::: "memory");
    VG_W16(g->notify_addr, 0);
    uint32_t i;
    for (i = 0; i < VG_WAIT_ITERS; i++) {
        if ((uint16_t)(used[1] - g->last_used) >= (uint16_t)n) break;
        KeStallExecutionProcessor(5);
    }
    if (i == VG_WAIT_ITERS) { g->dead = 1; DbgPrint("viogpudo: device did not complete %d command(s); adapter disabled\n", n); return -1; }
    g->last_used = (uint16_t)(g->last_used + n);
    for (int k = 0; k < n; k++) {
        uint32_t t = *(volatile uint32_t *)RSP(g, k);
        if (t != RESP_OK_NODATA && t != RESP_OK_DISPLAY_INFO) {
            DbgPrint("viogpudo: command %x failed, response %x\n", *(uint32_t *)REQ(g, k), t);
            return -1;
        }
    }
    return 0;
}

static void c_create(VG *g, int k, SURF *s) {
    uint8_t *p = REQ(g, k); put_hdr(p, CMD_RESOURCE_CREATE_2D);
    ((uint32_t *)p)[6] = s->id; ((uint32_t *)p)[7] = g->vfmt; ((uint32_t *)p)[8] = s->w; ((uint32_t *)p)[9] = s->h;
    g->rl[k] = 40; g->pl[k] = 24;
}
static void c_attach(VG *g, int k, SURF *s) {
    uint8_t *p = REQ(g, k); put_hdr(p, CMD_RESOURCE_ATTACH_BACKING);
    ((uint32_t *)p)[6] = s->id; ((uint32_t *)p)[7] = 1;
    *(uint64_t *)(p + 32) = s->pa; ((uint32_t *)p)[10] = (uint32_t)s->bytes; ((uint32_t *)p)[11] = 0;
    g->rl[k] = 48; g->pl[k] = 24;
}
static void c_scanout(VG *g, int k, SURF *s) {
    uint8_t *p = REQ(g, k); put_hdr(p, CMD_SET_SCANOUT);
    put_rect(p + 24, 0, 0, s->w, s->h); ((uint32_t *)p)[10] = 0; ((uint32_t *)p)[11] = s->id;
    g->rl[k] = 48; g->pl[k] = 24;
}
static void c_transfer(VG *g, int k, SURF *s, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint8_t *p = REQ(g, k); put_hdr(p, CMD_TRANSFER_TO_HOST_2D);
    put_rect(p + 24, x, y, w, h); *(uint64_t *)(p + 40) = (uint64_t)y * s->w * 4 + (uint64_t)x * 4;
    ((uint32_t *)p)[12] = s->id; ((uint32_t *)p)[13] = 0;
    g->rl[k] = 56; g->pl[k] = 24;
}
static void c_flush(VG *g, int k, SURF *s, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint8_t *p = REQ(g, k); put_hdr(p, CMD_RESOURCE_FLUSH);
    put_rect(p + 24, x, y, w, h); ((uint32_t *)p)[10] = s->id; ((uint32_t *)p)[11] = 0;
    g->rl[k] = 48; g->pl[k] = 24;
}
static void c_unref(VG *g, int k, SURF *s) {
    uint8_t *p = REQ(g, k); put_hdr(p, CMD_RESOURCE_UNREF);
    ((uint32_t *)p)[6] = s->id; ((uint32_t *)p)[7] = 0;
    g->rl[k] = 32; g->pl[k] = 24;
}

/* ---------------- surfaces ---------------- */
static int surf_alloc(VG *g, SURF *s, uint32_t w, uint32_t h, uint32_t id) {
    memset(s, 0, sizeof *s);
    s->w = w; s->h = h; s->id = id; s->bytes = (uint64_t)w * h * 4;
    s->va = MmAllocateContiguousMemory(s->bytes, 0, &s->pa);
    if (!s->va) return -1;
    c_create(g, 0, s); c_attach(g, 1, s);
    if (vg_exec(g, 2)) { MmFreeContiguousMemory(s->va, s->bytes); memset(s, 0, sizeof *s); return -1; }
    return 0;
}
static void surf_free(VG *g, SURF *s) {
    if (!s->va) return;
    if (!g->dead) { c_unref(g, 0, s); vg_exec(g, 1); }
    MmFreeContiguousMemory(s->va, s->bytes);
    memset(s, 0, sizeof *s);
}
static int surf_show(VG *g, SURF *s) {                      /* scanout, then push the whole surface */
    c_scanout(g, 0, s); c_transfer(g, 1, s, 0, 0, s->w, s->h); c_flush(g, 2, s, 0, 0, s->w, s->h);
    return vg_exec(g, 3);
}

/* ---------------- DDI ---------------- */
static int VgAddDevice(const pci_info_t *pdo, void **ctx) {
    if (!pdo || pdo->vendor != VIRTIO_VENDOR || pdo->device != VIRTIO_GPU_DEVICE) return DXGK_E_FAIL;
    VCAP common = {0}, notify = {0}, dev = {0}; uint32_t mult = 0;
    vg_parse_caps(pdo, &common, &notify, &mult, &dev);
    if (!common.found || !notify.found) return DXGK_E_FAIL;           /* legacy-only device: not supported */
    VG *g = ExAllocatePoolZero(sizeof *g, POOLTAG('V', 'g', 'p', 'u'));
    if (!g) return DXGK_E_NO_MEMORY;
    g->pci = *pdo;
    *ctx = g;
    return DXGK_OK;
}

static void VgTeardown(VG *g) {
    if (g->started) vg_reset(g);                                     /* device stops using our memory before we free it */
    g->started = 0;
    if (g->extra.va) { MmFreeContiguousMemory(g->extra.va, g->extra.bytes); memset(&g->extra, 0, sizeof g->extra); }
    if (g->con.va) { MmFreeContiguousMemory(g->con.va, g->con.bytes); memset(&g->con, 0, sizeof g->con); }
    if (g->cmd) { MmFreeContiguousMemory(g->cmd, 4096); g->cmd = 0; }
    if (g->qmem) { MmFreeContiguousMemory(g->qmem, 8192); g->qmem = 0; }
    for (int i = 0; i < 6; i++) if (g->map[i]) { MmUnmapIoSpace(g->map[i], g->mapbytes[i]); g->map[i] = 0; }
    g->cc = 0; g->notify_addr = 0;
    if (g->owner) { DxgkCbReleasePostDisplayOwnership(); g->owner = 0; }
}

static int VgStartDevice(void *vg, DXGK_ADAPTER_INFO *ai, DXGK_MODE *mode) {
    VG *g = vg;
    VCAP common = {0}, notify = {0}, dev = {0}; uint32_t mult = 0;
    DXGK_DISPLAY_INFORMATION di;
    int have_boot = DxgkCbQueryPostDisplayInformation(&di) == DXGK_OK;
    vg_parse_caps(&g->pci, &common, &notify, &mult, &dev);
    uint8_t *cb = vg_bar(g, common.bar), *nb = vg_bar(g, notify.bar);
    if (!cb || !nb || (uint64_t)common.off + 0x38 > g->mapbytes[common.bar] || (uint64_t)notify.off + 2 > g->mapbytes[notify.bar]) { VgTeardown(g); return DXGK_E_FAIL; }
    g->cc = cb + common.off;

    g->boot_w = have_boot ? di.Width : 1024; g->boot_h = have_boot ? di.Height : 768;
    g->fmt = have_boot ? di.Format : DXGK_FORMAT_BGRX;
    g->vfmt = g->fmt == DXGK_FORMAT_RGBX ? FMT_R8G8B8X8 : FMT_B8G8R8X8;
    if (!dxgk_mode_valid(g->boot_w, g->boot_h, VG_MAX_SURF, g->boot_w, g->boot_h)) { VgTeardown(g); return DXGK_E_FAIL; }

    /* virtio 1.x initialisation */
    VG_W8(g->cc + CC_STATUS, 0);
    for (int i = 0; i < 1000 && VG_R8(g->cc + CC_STATUS) != 0; i++) KeStallExecutionProcessor(100);
    if (VG_R8(g->cc + CC_STATUS) != 0) { DbgPrint("viogpudo: device reset did not complete\n"); VgTeardown(g); return DXGK_E_FAIL; }
    g->started = 1;                                                   /* from here on every failure path resets the device */
    VG_W8(g->cc + CC_STATUS, ST_ACK);
    VG_W8(g->cc + CC_STATUS, ST_ACK | ST_DRIVER);
    VG_W32(g->cc + CC_DFSEL, 1);
    if (!(VG_R32(g->cc + CC_DF) & 1)) { DbgPrint("viogpudo: device lacks VIRTIO_F_VERSION_1\n"); VgTeardown(g); return DXGK_E_FAIL; }
    VG_W32(g->cc + CC_GFSEL, 0); VG_W32(g->cc + CC_GF, 0);            /* no 2D feature bits wanted */
    VG_W32(g->cc + CC_GFSEL, 1); VG_W32(g->cc + CC_GF, 1);            /* VERSION_1 */
    VG_W8(g->cc + CC_STATUS, ST_ACK | ST_DRIVER | ST_FEATURES_OK);
    if (!(VG_R8(g->cc + CC_STATUS) & ST_FEATURES_OK)) { DbgPrint("viogpudo: FEATURES_OK rejected\n"); VgTeardown(g); return DXGK_E_FAIL; }

    VG_W16(g->cc + CC_QSEL, 0);
    uint32_t qmax = VG_R16(g->cc + CC_QSIZE);
    if (qmax < 8) { DbgPrint("viogpudo: controlq too small (%u)\n", qmax); VgTeardown(g); return DXGK_E_FAIL; }
    g->qsize = (uint16_t)(qmax > 64 ? 64 : qmax);
    VG_W16(g->cc + CC_QSIZE, g->qsize);
    g->qmem = MmAllocateContiguousMemory(8192, 0, &g->qpa);
    g->cmd = MmAllocateContiguousMemory(4096, 0, &g->cmd_pa);
    if (!g->qmem || !g->cmd) { VgTeardown(g); return DXGK_E_NO_MEMORY; }
    uint64_t pd = g->qpa, pa = g->qpa + 16u * g->qsize, pu = g->qpa + 4096;
    VG_W32(g->cc + CC_QDESC, (uint32_t)pd);  VG_W32(g->cc + CC_QDESC + 4, (uint32_t)(pd >> 32));
    VG_W32(g->cc + CC_QAVAIL, (uint32_t)pa); VG_W32(g->cc + CC_QAVAIL + 4, (uint32_t)(pa >> 32));
    VG_W32(g->cc + CC_QUSED, (uint32_t)pu);  VG_W32(g->cc + CC_QUSED + 4, (uint32_t)(pu >> 32));
    VG_W16(g->cc + CC_QENABLE, 1);
    uint32_t noff = VG_R16(g->cc + CC_QNOFF);
    uint64_t naddr = (uint64_t)notify.off + (uint64_t)noff * mult;
    if (naddr + 2 > g->mapbytes[notify.bar]) { DbgPrint("viogpudo: notify address outside its BAR\n"); VgTeardown(g); return DXGK_E_FAIL; }
    g->notify_addr = nb + naddr;
    VG_W8(g->cc + CC_STATUS, ST_ACK | ST_DRIVER | ST_FEATURES_OK | ST_DRIVER_OK);

    /* liveness check, then the console surface becomes the scanout */
    put_hdr(REQ(g, 0), CMD_GET_DISPLAY_INFO); g->rl[0] = 24; g->pl[0] = 24 + 16 * 24;
    if (vg_exec(g, 1)) { VgTeardown(g); return DXGK_E_FAIL; }
    if (surf_alloc(g, &g->con, g->boot_w, g->boot_h, 1)) { VgTeardown(g); return DXGK_E_FAIL; }
    if (surf_show(g, &g->con)) { VgTeardown(g); return DXGK_E_FAIL; }
    g->cur = &g->con;

    if (have_boot && di.PhysicAddress >= g->pci.bar[0].base && di.PhysicAddress < g->pci.bar[0].base + g->pci.bar[0].size &&
        (g->pci.bar[0].flags & PCI_BAR_VALID) && !(g->pci.bar[0].flags & PCI_BAR_IO)) {
        if (DxgkCbAcquirePostDisplayOwnership(&di) == DXGK_OK) g->owner = 1;   /* we replace the firmware scanout */
    }
    ai->VendorId = g->pci.vendor; ai->DeviceId = g->pci.device;
    ai->SubsystemId = (uint32_t)g->pci.subsys_vendor | ((uint32_t)g->pci.subsys_device << 16);
    ai->RevisionId = g->pci.revision;
    ai->DedicatedVideoMemory = g->con.bytes;
    ai->Capabilities = DXGK_CAP_MODESET | DXGK_CAP_DMA_SCANOUT;
    const char *d = "Red Hat VirtIO GPU (2D)";
    int n = 0; while (d[n] && n < 47) { ai->Description[n] = d[n]; n++; } ai->Description[n] = 0;
    mode->Width = g->boot_w; mode->Height = g->boot_h; mode->Format = g->fmt; mode->RefreshRate = 0;
    DbgPrint("viogpudo: virtio-gpu up, %ux%u scanout, controlq %u entries\n", g->boot_w, g->boot_h, g->qsize);
    return DXGK_OK;
}

static void VgStopDevice(void *vg) { VgTeardown(vg); }
static void VgRemoveDevice(void *vg) { ExFreePool(vg); }

static int VgEnumVidPnModes(void *vg, uint32_t i, DXGK_MODE *m) {
    VG *g = vg;
    uint32_t w, h;
    if (dxgk_mode_at(g->boot_w, g->boot_h, VG_MAX_SURF, i, &w, &h)) return DXGK_E_INVALID;
    m->Width = w; m->Height = h; m->Format = g->fmt; m->RefreshRate = 0;
    return DXGK_OK;
}

static int VgCommitVidPn(void *vg, const DXGK_MODE *m) {
    VG *g = vg;
    if (g->dead) return DXGK_E_FAIL;
    if (!dxgk_mode_valid(g->boot_w, g->boot_h, VG_MAX_SURF, m->Width, m->Height)) return DXGK_E_NOT_SUPPORTED;
    if (m->Width == g->cur->w && m->Height == g->cur->h) return DXGK_OK;
    SURF tmp; memset(&tmp, 0, sizeof tmp);
    SURF *target;
    if (m->Width == g->con.w && m->Height == g->con.h) target = &g->con;
    else {
        uint32_t id = (g->extra.va && g->extra.id == 2) ? 3 : 2;
        if (surf_alloc(g, &tmp, m->Width, m->Height, id)) return DXGK_E_NO_MEMORY;
        target = &tmp;
    }
    if (surf_show(g, target)) { if (target == &tmp) surf_free(g, &tmp); return DXGK_E_FAIL; }
    if (g->extra.va) surf_free(g, &g->extra);                          /* the previous non-console resource */
    if (target == &tmp) { g->extra = tmp; g->cur = &g->extra; } else g->cur = &g->con;
    return DXGK_OK;
}

static int VgPresent(void *vg, const DXGK_PRESENT *p) {
    VG *g = vg;
    SURF *s = g->cur;
    if (g->dead) return DXGK_E_FAIL;
    if (p->Dest.left < 0 || p->Dest.top < 0 || p->Dest.right <= p->Dest.left || p->Dest.bottom <= p->Dest.top ||
        (uint32_t)p->Dest.right > s->w || (uint32_t)p->Dest.bottom > s->h) return DXGK_E_INVALID;
    uint32_t x = (uint32_t)p->Dest.left, y = (uint32_t)p->Dest.top, w = (uint32_t)(p->Dest.right - p->Dest.left), h = (uint32_t)(p->Dest.bottom - p->Dest.top);
    uint32_t pitch = s->w * 4;
    uint8_t *d = s->va + (size_t)y * pitch + (size_t)x * 4;
    if ((const uint8_t *)p->Src != d) {                                 /* console flushes already sit in the backing store */
        const uint8_t *src = p->Src;
        for (uint32_t j = 0; j < h; j++, src += p->SrcPitch, d += pitch) memcpy(d, src, (size_t)w * 4);
    }
    c_transfer(g, 0, s, x, y, w, h); c_flush(g, 1, s, x, y, w, h);
    return vg_exec(g, 2) ? DXGK_E_FAIL : DXGK_OK;
}

static int VgGetConsoleSurface(void *vg, DXGK_CONSOLE_SURFACE *cs) {
    VG *g = vg;
    if (!g->con.va) return DXGK_E_FAIL;
    cs->Base = g->con.va; cs->Pitch = g->con.w * 4; cs->Width = g->con.w; cs->Height = g->con.h; cs->Format = g->fmt;
    return DXGK_OK;
}

int DriverEntry(void) {
    DXGK_INITIALIZATION_DATA d;
    memset(&d, 0, sizeof d);
    d.Size = sizeof d; d.Version = DXGK_DDI_VERSION;
    d.Name = "viogpudo.sys";
    d.DxgkDdiAddDevice = VgAddDevice;
    d.DxgkDdiStartDevice = VgStartDevice;
    d.DxgkDdiStopDevice = VgStopDevice;
    d.DxgkDdiRemoveDevice = VgRemoveDevice;
    d.DxgkDdiEnumVidPnModes = VgEnumVidPnModes;
    d.DxgkDdiCommitVidPn = VgCommitVidPn;
    d.DxgkDdiPresent = VgPresent;
    d.DxgkDdiGetConsoleSurface = VgGetConsoleSurface;
    return DxgkInitialize(&d);
}
