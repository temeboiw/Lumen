/* Host test (plain gcc, no kernel): nv_decode_boot0() and the REAL drivers/nvprobe.c against mocked kernel services and
 * mocked BAR memory. Build/run: sh tests/run.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "../include/dxgkrnl.h"
#include "../include/nvchip.h"

#define DriverEntry nv_DriverEntry
#include "../drivers/nvprobe.c"
#undef DriverEntry

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* ---------------- mocks ---------------- */
static DXGK_INITIALIZATION_DATA reg;
static int pool_live, maps_live, owner_held, have_fw = 1;
static DXGK_DISPLAY_INFORMATION fw;
static uint32_t pci_cmd = PCI_CMD_MEMORY;
static uint64_t bar0_base = 0xF0000000ULL, fb_base = 0xE0000000ULL;
static uint8_t bar0_seed[0x1000], bar0_mem[0x1000];
static uint64_t last_bar0_bytes;

int DxgkInitialize(const DXGK_INITIALIZATION_DATA *d) { reg = *d; return DXGK_OK; }
int DxgkCbQueryPostDisplayInformation(DXGK_DISPLAY_INFORMATION *o) { if (!have_fw) return DXGK_E_FAIL; *o = fw; return DXGK_OK; }
int DxgkCbAcquirePostDisplayOwnership(DXGK_DISPLAY_INFORMATION *o) { if (owner_held || !have_fw) return DXGK_E_FAIL; owner_held = 1; *o = fw; return DXGK_OK; }
void DxgkCbReleasePostDisplayOwnership(void) { owner_held = 0; }
void *ExAllocatePoolZero(uint64_t n, uint32_t tag) { (void)tag; pool_live++; return calloc(1, n); }
void ExFreePool(void *p) { if (p) { pool_live--; free(p); } }
void *MmMapIoSpace(uint64_t phys, uint64_t bytes, uint32_t cache) {
    (void)cache; maps_live++;
    if (phys == bar0_base) { last_bar0_bytes = bytes; memcpy(bar0_mem, bar0_seed, sizeof bar0_mem); return bar0_mem; }
    return calloc(1, bytes);
}
void MmUnmapIoSpace(void *va, uint64_t bytes) { (void)bytes; maps_live--; if (va != bar0_mem) free(va); }
uint32_t PciReadConfig(const pci_info_t *p, uint32_t off, uint32_t size) { (void)p; (void)size; return off == 0x04 ? pci_cmd : 0; }
int DbgPrint(const char *f, ...) { (void)f; return 0; }

static pci_info_t make_dev(void) {
    pci_info_t p; memset(&p, 0, sizeof p);
    p.vendor = 0x10DE; p.device = 0x0FC6; p.class_code = PCI_CLASS_DISPLAY; p.revision = 0xA1;
    p.bar[0].base = bar0_base; p.bar[0].size = 16u << 20; p.bar[0].flags = PCI_BAR_VALID;
    p.bar[1].base = fb_base;   p.bar[1].size = 256u << 20; p.bar[1].flags = PCI_BAR_VALID | PCI_BAR_PREF;
    return p;
}
static void reset(uint32_t boot0) {
    pool_live = maps_live = owner_held = 0; have_fw = 1; pci_cmd = PCI_CMD_MEMORY;
    memset(bar0_seed, 0, sizeof bar0_seed); memcpy(bar0_seed, &boot0, 4);
    fw.PhysicAddress = fb_base + 0x1000; fw.Width = 1920; fw.Height = 1080; fw.Pitch = 7680; fw.Format = DXGK_FORMAT_BGRX;
}
/* AddDevice+StartDevice like dxgkrnl's start_on(); returns DXGK_OK only when the driver claimed the device */
static int claim(const pci_info_t *p, void **ctxo, DXGK_ADAPTER_INFO *ai, DXGK_MODE *m) {
    void *ctx = 0;
    memset(ai, 0, sizeof *ai); memset(m, 0, sizeof *m);
    if (reg.DxgkDdiAddDevice(p, &ctx) != DXGK_OK) return DXGK_E_FAIL;
    int st = reg.DxgkDdiStartDevice(ctx, ai, m);
    if (st != DXGK_OK) { reg.DxgkDdiRemoveDevice(ctx); return st; }
    *ctxo = ctx;
    return DXGK_OK;
}

int main(void) {
    nv_chip_t c;
    printf("[decode]\n");
    CHECK(nv_decode_boot0(0x0E7000A1u, &c) == 0 && c.chipset == 0x0E7 && c.revision == 0xA1 && !strcmp(c.arch, "Kepler") && c.tier == NV_TIER_DISPLAY);   /* GK107 */
    CHECK(nv_decode_boot0(0x0F0000A1u, &c) == 0 && !strcmp(c.arch, "Kepler"));                                                                           /* GK110 */
    CHECK(nv_decode_boot0(0x117000A2u, &c) == 0 && !strcmp(c.arch, "Maxwell") && c.tier == NV_TIER_DISPLAY);                                              /* GM107 (GTX 750) */
    CHECK(nv_decode_boot0(0x134000A1u, &c) == 0 && !strcmp(c.arch, "Pascal") && c.tier == NV_TIER_DISPLAY);                                               /* GP104 */
    CHECK(nv_decode_boot0(0x164000A1u, &c) == 0 && !strcmp(c.arch, "Turing") && c.tier == NV_TIER_FIRMWARE);                                              /* TU104 */
    CHECK(nv_decode_boot0(0x192000A1u, &c) == 0 && !strcmp(c.arch, "Ada Lovelace") && c.tier == NV_TIER_FIRMWARE);                                        /* AD102 */
    CHECK(nv_decode_boot0(0x0D9000A1u, &c) == 0 && !strcmp(c.arch, "Fermi") && c.tier == NV_TIER_LEGACY);
    CHECK(nv_decode_boot0(0xFFFFFFFFu, &c) == -1);       /* device not responding */
    CHECK(nv_decode_boot0(0x00000000u, &c) == -1);
    CHECK(nv_decode_boot0(0x000000A1u, &c) == -1);       /* pre-NV10 layout */
    CHECK(nv_decode_boot0(0xE0000000u, &c) == -1 || c.chipset != 0);   /* bits 28:24 zero but high bits set: must not decode as chipset 0xE00 */

    printf("[driver: successful claim, read-only]\n");
    reset(0x0E7000A1u);
    pci_info_t p = make_dev(); void *ctx = 0; DXGK_ADAPTER_INFO ai; DXGK_MODE m;
    nv_DriverEntry();
    CHECK(reg.Name && !strcmp(reg.Name, "nvprobe.sys") && !(reg.Flags & DXGK_DRIVER_FALLBACK));   /* vendor driver: tried before BasicDisplay */
    CHECK(claim(&p, &ctx, &ai, &m) == DXGK_OK);
    CHECK(ai.Capabilities == DXGK_CAP_CPU_BLIT);                                                   /* no modeset / dma / 3d / gpu-blit claimed */
    CHECK(strstr(ai.Description, "Kepler") && strstr(ai.Description, "0x0e7") && strstr(ai.Description, "probe only"));
    CHECK(m.Width == 1920 && m.Height == 1080 && owner_held == 1);
    CHECK(memcmp(bar0_mem, bar0_seed, sizeof bar0_seed) == 0);                                     /* GPU registers were never written */
    CHECK(last_bar0_bytes == 0x1000);                                                              /* only 4 KiB of BAR0 mapped */
    CHECK(maps_live == 1);                                                                         /* BAR0 mapping already released; framebuffer map live */
    reg.DxgkDdiStopDevice(ctx); reg.DxgkDdiRemoveDevice(ctx);
    CHECK(maps_live == 0 && owner_held == 0 && pool_live == 0);                                    /* clean teardown */

    printf("[driver: Turing is identified, still probe-only]\n");
    reset(0x164000A1u); p = make_dev();
    CHECK(claim(&p, &ctx, &ai, &m) == DXGK_OK && strstr(ai.Description, "Turing") && ai.Capabilities == DXGK_CAP_CPU_BLIT);
    reg.DxgkDdiStopDevice(ctx); reg.DxgkDdiRemoveDevice(ctx);

    printf("[driver: refusals leave the device to BasicDisplay and leak nothing]\n");
    reset(0x0E7000A1u); p = make_dev(); p.vendor = 0x8086;
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK);                                      /* not NVIDIA */
    p = make_dev(); p.vendor = 0x1002;
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK);                                      /* AMD/ATI */
    p = make_dev(); p.device = 0x10DE; p.vendor = 0x0FC6;                            /* vendor/device swapped */
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK);
    p = make_dev(); p.class_code = 0x02;
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK);                                      /* not a display controller */
    p = make_dev(); p.bar[0].flags |= PCI_BAR_IO;
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK);                                      /* BAR0 is I/O space */
    p = make_dev(); p.bar[0].flags = 0;
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK);                                      /* BAR0 missing */
    p = make_dev(); p.bar[0].size = 0x800;
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK);                                      /* BAR0 too small */
    p = make_dev(); have_fw = 0;
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK); have_fw = 1;                         /* no firmware framebuffer */
    p = make_dev(); fw.PhysicAddress = 0x10000000ULL;
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK); fw.PhysicAddress = fb_base + 0x1000; /* framebuffer is on another adapter */
    p = make_dev(); pci_cmd = 0;
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK); pci_cmd = PCI_CMD_MEMORY;            /* memory decode off: we do not enable it */
    CHECK(maps_live == 0 && owner_held == 0 && pool_live == 0);
    reset(0xFFFFFFFFu); p = make_dev();
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK);                                      /* device not responding */
    CHECK(maps_live == 0 && owner_held == 0 && pool_live == 0);
    reset(0x00000000u); p = make_dev();
    CHECK(claim(&p, &ctx, &ai, &m) != DXGK_OK);
    CHECK(maps_live == 0 && owner_held == 0 && pool_live == 0);

    printf("[driver: present stays inside the framebuffer]\n");
    reset(0x0E7000A1u); p = make_dev();
    CHECK(claim(&p, &ctx, &ai, &m) == DXGK_OK);
    static uint32_t px[64 * 64]; DXGK_PRESENT pr; memset(&pr, 0, sizeof pr);
    pr.Src = px; pr.SrcPitch = 64 * 4; pr.Dest.left = 0; pr.Dest.top = 0; pr.Dest.right = 64; pr.Dest.bottom = 64;
    CHECK(reg.DxgkDdiPresent(ctx, &pr) == DXGK_OK);
    pr.Dest.right = 2000; CHECK(reg.DxgkDdiPresent(ctx, &pr) == DXGK_E_INVALID);
    pr.Dest.right = 64; pr.Dest.left = -1; CHECK(reg.DxgkDdiPresent(ctx, &pr) == DXGK_E_INVALID);
    DXGK_MODE e; CHECK(reg.DxgkDdiEnumVidPnModes(ctx, 0, &e) == DXGK_OK && reg.DxgkDdiEnumVidPnModes(ctx, 1, &e) == DXGK_E_INVALID);
    e.Width = 1280; e.Height = 720; e.Format = fw.Format; CHECK(reg.DxgkDdiCommitVidPn(ctx, &e) == DXGK_E_NOT_SUPPORTED);   /* no modeset */
    reg.DxgkDdiStopDevice(ctx); reg.DxgkDdiRemoveDevice(ctx);
    CHECK(maps_live == 0 && owner_held == 0 && pool_live == 0);

    printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
