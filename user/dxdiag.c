#include "lumen.h"
#include "../include/pcids.h"

static const uint8_t bars[8][3] = { {255,255,255}, {255,255,0}, {0,255,255}, {0,255,0}, {255,0,255}, {255,0,0}, {0,0,255}, {0,0,0} };

static int pattern(const gfxinfo_t *g) {
    int W = (int)g->width, H = (int)g->height, sh = 32;
    fbinfo_t f; memset(&f, 0, sizeof f); f.format = g->format;
    uint32_t *strip = malloc((size_t)W * sh * 4);
    if (!strip) return -1;
    for (int y0 = 0; y0 < H; y0 += sh) {
        int hh = y0 + sh > H ? H - y0 : sh;
        for (int j = 0; j < hh; j++) {
            int y = y0 + j;
            for (int x = 0; x < W; x++) {
                int r, gg, b;
                if (x < 4 || y < 4 || x >= W - 4 || y >= H - 4) { r = gg = b = 255; }
                else if (y < H * 2 / 3) { const uint8_t *c = bars[x * 8 / W]; r = c[0]; gg = c[1]; b = c[2]; }
                else { r = gg = b = x * 255 / W; }
                strip[j * W + x] = fb_rgb(&f, r, gg, b);
            }
        }
        gfxpresent_t p; p.src = (uint64_t)(uintptr_t)strip; p.pitch = (uint32_t)W * 4; p._pad = 0; p.x = 0; p.y = y0; p.w = W; p.h = hh;
        if (gfx_present(&p) < 0) return -2;
    }
    return 0;
}

/* PCI display controllers that no miniport started: identified by ID only, nothing controls them. */
static void report_unbound(int nadapters) {
    pci_info_t d; gfxinfo_t g;
    int count = pci_info(0, &d), shown = 0;
    for (int i = 0; i < count; i++) {
        if (pci_info(i, &d) < 0) break;
        if (d.class_code != PCI_CLASS_DISPLAY) continue;
        int bound = 0;
        for (int a = 0; a < nadapters && !bound; a++)
            if (gfx_info(a, &g) >= 0 && g.has_pci && g.bus == d.bus && g.dev == d.dev && g.func == d.func) bound = 1;
        if (bound) continue;
        char id[96]; pci_gpu_describe(d.vendor, d.device, id, sizeof id);
        if (!shown++) printf(" \x1b[93mDisplay controllers no driver controls\x1b[0m   (identified by PCI ID only)\n");
        printf("   PCI           %02x:%02x.%u  %04x:%04x (%s)  rev %02x\n", d.bus, d.dev, d.func, d.vendor, d.device, pci_vendor_name(d.vendor), d.revision);
        printf("   Identified    %s\n", id);
        printf("   Control       none: no miniport started on this device\n");
    }
}

static int parse_mode(const char *s, int *w, int *h) {
    int a = 0, b = 0;
    if (!*s) return -1;
    while (*s >= '0' && *s <= '9') a = a * 10 + (*s++ - '0');
    if (*s != 'x' && *s != 'X') return -1;
    s++;
    while (*s >= '0' && *s <= '9') b = b * 10 + (*s++ - '0');
    if (*s || a <= 0 || b <= 0) return -1;
    *w = a; *h = b;
    return 0;
}

int main(int argc, char **argv) {
    int test = 0, setw = 0, seth = 0;
    if (argc > 1 && argv[1][0] == '-') {
        if (argv[1][1] == 't') test = 1;
        else if (argv[1][1] == 'm') {
            if (argc < 3 || parse_mode(argv[2], &setw, &seth)) { printf("usage: dxdiag [-t] | [-m WIDTHxHEIGHT]\n"); return 1; }
        }
    }
    gfxinfo_t g, prim;
    int n = gfx_info(0, &g);
    if (n <= 0) { printf("dxdiag: no display adapter is attached to the display port (dxgkrnl)\n"); return 1; }
    prim = g;
    printf("\n\x1b[96mLUMEN DirectX Diagnostic - dxgkrnl display port\x1b[0m   (-t test pattern, -m WxH set a mode)\n");
    for (int i = 0; i < n; i++) {
        if (gfx_info(i, &g) < 0) break;
        if (g.primary) prim = g;
        printf("\n \x1b[93mAdapter %d\x1b[0m%s\n", i, g.primary ? "  (primary, owns the boot display)" : "");
        printf("   Name          %s\n", g.name);
        printf("   Driver        %s\n", g.driver);
        if (g.has_pci) printf("   PCI           %02x:%02x.%u  %04x:%04x (%s)  rev %02x\n", g.bus, g.dev, g.func, g.vendor, g.device, pci_vendor_name(g.vendor), g.revision);
        else printf("   PCI           (root-enumerated)\n");
        if (g.has_pci) {                                       /* identification is a name lookup only; it never implies driver control */
            char id[96]; pci_gpu_describe(g.vendor, g.device, id, sizeof id);
            printf("   Identified    %s\n", id);
        }
        if (g.flags & GFXINFO_FLAG_FALLBACK)
            printf("   Control       fallback only: %s scans out the firmware framebuffer; this device itself is not driven\n", g.driver);
        else
            printf("   Control       native miniport %s drives this device\n", g.driver);
        printf("   Display mode  %ux%u, 32 bpp, %s, pitch %u\n", g.width, g.height, g.format ? "BGRX" : "RGBX", g.pitch);
        printf("   Video memory  %lu MiB\n", (unsigned long long)(g.vram_bytes >> 20));
        printf("   Capabilities  %s%s%s%s%s\n", (g.caps & GFX_CAP_CPU_BLIT) ? "cpu-blit " : "", (g.caps & GFX_CAP_GPU_BLIT) ? "gpu-blit " : "",
               (g.caps & GFX_CAP_MODESET) ? "modeset " : "", (g.caps & GFX_CAP_3D) ? "3d " : "", (g.caps & GFX_CAP_DMA_SCANOUT) ? "dma-scanout " : "");
        printf("   Present       %lu calls, %lu pixels\n", (unsigned long long)g.presents, (unsigned long long)g.pixels);
        printf("   Modes         ");
        uint32_t seen_w[32], seen_h[32], nseen = 0;            /* a mode is listed once, whatever the miniport enumerates */
        for (uint32_t k = 0; k < 32; k++) {
            gfxmode_t m; memset(&m, 0, sizeof m); m.op = GFXMODE_ENUM; m.adapter = (uint32_t)i; m.index = k;
            if (gfx_mode(&m) < 0) break;
            int dup = 0;
            for (uint32_t q = 0; q < nseen; q++) if (seen_w[q] == m.width && seen_h[q] == m.height) { dup = 1; break; }
            if (dup) continue;
            seen_w[nseen] = m.width; seen_h[nseen] = m.height; nseen++;
            printf("%ux%u%s ", m.width, m.height, (m.width == g.width && m.height == g.height) ? "*" : "");
        }
        printf("\n");
    }
    report_unbound(n);
    printf("\n");

    if (setw) {
        gfxmode_t m; memset(&m, 0, sizeof m);
        m.op = GFXMODE_SET; m.adapter = prim.index; m.width = (uint32_t)setw; m.height = (uint32_t)seth;
        if (gfx_mode(&m) < 0) { printf("dxdiag: the driver cannot set %dx%d (see the Modes list above)\n", setw, seth); return 4; }
        gfxinfo_t ng;
        if (gfx_info((int)prim.index, &ng) < 0 || pattern(&ng) < 0) { m.op = GFXMODE_RESTORE; gfx_mode(&m); return 5; }
        sleep_ms(4000);
        m.op = GFXMODE_RESTORE; gfx_mode(&m);
        return 0;
    }
    if (test) {
        int r = pattern(&prim);
        if (r == -1) { printf("dxdiag: out of memory\n"); return 2; }
        if (r < 0) { printf("dxdiag: present failed\n"); return 3; }
        sleep_ms(4000);
    }
    return 0;
}
