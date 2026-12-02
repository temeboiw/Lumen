#pragma once
/* Standard 32-bpp modes offered by miniports that can program arbitrary modes (Bochs VBE, virtio-gpu). */
#include <stdint.h>

static const struct { uint16_t w, h; } dxgk_std_modes[] = {
    { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1280, 800 }, { 1280, 1024 },
    { 1440, 900 }, { 1600, 900 }, { 1680, 1050 }, { 1920, 1080 }, { 1920, 1200 }, { 2560, 1440 },
};
#define DXGK_STD_MODE_COUNT ((uint32_t)(sizeof dxgk_std_modes / sizeof dxgk_std_modes[0]))

/* index 0 is the boot (console) mode, then the standard list without duplicates, limited to max_bytes per surface */
static inline int dxgk_mode_at(uint32_t boot_w, uint32_t boot_h, uint64_t max_bytes, uint32_t index, uint32_t *w, uint32_t *h) {
    uint32_t n = 0;
    if ((uint64_t)boot_w * boot_h * 4 <= max_bytes) { if (index == 0) { *w = boot_w; *h = boot_h; return 0; } n = 1; }
    for (uint32_t i = 0; i < DXGK_STD_MODE_COUNT; i++) {
        uint32_t mw = dxgk_std_modes[i].w, mh = dxgk_std_modes[i].h;
        if (mw == boot_w && mh == boot_h) continue;
        if ((uint64_t)mw * mh * 4 > max_bytes) continue;
        if (n++ == index) { *w = mw; *h = mh; return 0; }
    }
    return -1;
}
static inline int dxgk_mode_valid(uint32_t boot_w, uint32_t boot_h, uint64_t max_bytes, uint32_t w, uint32_t h) {
    uint32_t mw, mh;
    for (uint32_t i = 0; dxgk_mode_at(boot_w, boot_h, max_bytes, i, &mw, &mh) == 0; i++) if (mw == w && mh == h) return 1;
    return 0;
}
