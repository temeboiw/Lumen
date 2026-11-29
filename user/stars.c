#include "lumen.h"

#define N 300
static int sx[N], sy[N], sz[N], px[N], py[N];
static uint32_t rng = 12345;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

int main(void) {
    fbinfo_t fi; uint32_t *fb = fb_open(&fi);
    if (!fb) return 1;
    int stride = fi.pitch / 4, W = fi.width, H = fi.height;
    uint32_t black = fb_rgb(&fi, 0, 0, 8);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) fb[y * stride + x] = black;
    for (int i = 0; i < N; i++) {
        sx[i] = (int)(rnd() % 4096) - 2048; sy[i] = (int)(rnd() % 4096) - 2048; sz[i] = 64 + (int)(rnd() % 960); px[i] = -1;
    }
    for (;;) {
        if (pollkey() >= 0) break;
        for (int i = 0; i < N; i++) {
            if (px[i] >= 0) {
                for (int j = 0; j < 3; j++) for (int k = 0; k < 3; k++) {
                    int x = px[i] + k, y = py[i] + j;
                    if (x < W && y < H) fb[y * stride + x] = black;
                }
            }
            sz[i] -= 6;
            if (sz[i] < 8) { sx[i] = (int)(rnd() % 4096) - 2048; sy[i] = (int)(rnd() % 4096) - 2048; sz[i] = 1000; }
            int x = W / 2 + sx[i] * 256 / sz[i] * W / 1280, y = H / 2 + sy[i] * 256 / sz[i] * W / 1280;
            if (x < 0 || y < 0 || x >= W - 3 || y >= H - 3) { px[i] = -1; sz[i] = 1000; continue; }
            int br = 255 - sz[i] / 5; if (br < 60) br = 60;
            uint32_t c = fb_rgb(&fi, br, br, br < 255 ? br + 0 : 255);
            int size = sz[i] < 250 ? 3 : (sz[i] < 600 ? 2 : 1);
            for (int j = 0; j < size; j++) for (int k = 0; k < size; k++) fb[(y + j) * stride + x + k] = c;
            px[i] = x; py[i] = y;
        }
        sleep_ms(10);
    }
    return 0;
}
