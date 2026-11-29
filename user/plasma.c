#include "lumen.h"

static int8_t sint[256];
static inline int sn(int i) { return sint[i & 255]; }

int main(void) {
    for (int i = 0; i < 256; i++) {
        int x = i & 127, v = (4 * x * (128 - x)) >> 7;
        if (v > 127) v = 127;
        sint[i] = (int8_t)(i >= 128 ? -v : v);
    }
    fbinfo_t fi; uint32_t *fb = fb_open(&fi);
    if (!fb) return 1;
    int cs = fi.width / 320; if (cs < 2) cs = 2;
    int cols = fi.width / cs, rows = fi.height / cs, stride = fi.pitch / 4;
    uint32_t pal[256];
    for (int i = 0; i < 256; i++) pal[i] = fb_rgb(&fi, 128 + sn(i), 128 + sn(i + 85), 128 + sn(i + 170));
    for (int t = 0;; t++) {
        if (pollkey() >= 0) break;
        for (int y = 0; y < rows; y++) {
            for (int x = 0; x < cols; x++) {
                int v = sn(x * 3 + t * 2) + sn(y * 4 + t) + sn((x + y) * 2 + t * 3) + sn((x * x + y * y) / 64 - t * 2);
                uint32_t c = pal[((v >> 1) + t) & 255];
                uint32_t *p = fb + (y * cs) * stride + x * cs;
                for (int j = 0; j < cs; j++, p += stride)
                    for (int i = 0; i < cs; i++) p[i] = c;
            }
        }
        sleep_ms(1);
    }
    return 0;
}
