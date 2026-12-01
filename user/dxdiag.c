#include "lumen.h"

static const uint8_t bars[8][3] = { {255,255,255}, {255,255,0}, {0,255,255}, {0,255,0}, {255,0,255}, {255,0,0}, {0,0,255}, {0,0,0} };

int main(int argc, char **argv) {
    int test = argc > 1 && argv[1][0] == '-' && argv[1][1] == 't';
    gfxinfo_t g, prim;
    int n = gfx_info(0, &g);
    if (n <= 0) { printf("dxdiag: no display adapter is attached to the display port (dxgkrnl)\n"); return 1; }
    prim = g;
    printf("\n\x1b[96mLUMEN DirectX Diagnostic - dxgkrnl display port\x1b[0m   (dxdiag -t draws a test pattern)\n");
    for (int i = 0; i < n; i++) {
        if (gfx_info(i, &g) < 0) break;
        if (g.primary) prim = g;
        printf("\n \x1b[93mAdapter %d\x1b[0m%s\n", i, g.primary ? "  (primary, owns the boot display)" : "");
        printf("   Name          %s\n", g.name);
        printf("   Driver        %s\n", g.driver);
        if (g.has_pci) printf("   PCI           %02x:%02x.%u  %04x:%04x (%s)  rev %02x\n", g.bus, g.dev, g.func, g.vendor, g.device, pci_vendor_name(g.vendor), g.revision);
        else printf("   PCI           (root-enumerated)\n");
        printf("   Display mode  %ux%u, 32 bpp, %s, pitch %u\n", g.width, g.height, g.format ? "BGRX" : "RGBX", g.pitch);
        printf("   Video memory  %lu MiB\n", (unsigned long long)(g.vram_bytes >> 20));
        printf("   Capabilities  %s%s%s%s\n", (g.caps & GFX_CAP_CPU_BLIT) ? "cpu-blit " : "", (g.caps & GFX_CAP_GPU_BLIT) ? "gpu-blit " : "",
               (g.caps & GFX_CAP_MODESET) ? "modeset " : "", (g.caps & GFX_CAP_3D) ? "3d " : "");
        printf("   Present       %lu calls, %lu pixels\n", (unsigned long long)g.presents, (unsigned long long)g.pixels);
    }
    printf("\n");
    if (!test) return 0;

    int W = (int)prim.width, H = (int)prim.height, sh = 32;
    fbinfo_t f; memset(&f, 0, sizeof f); f.format = prim.format;
    uint32_t *strip = malloc((size_t)W * sh * 4);
    if (!strip) { printf("dxdiag: out of memory\n"); return 2; }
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
        if (gfx_present(&p) < 0) { printf("dxdiag: present failed at row %d\n", y0); return 3; }
    }
    sleep_ms(4000);
    return 0;
}
