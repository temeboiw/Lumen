/* winlogon.exe - owns the interactive sign-in transition and desktop session. */
#include "lumen.h"
#include "font.h"

static fbinfo_t screen;
static uint32_t *pixels;
static int pitch, width, height;

static uint32_t rgb(int r, int g, int b) {
    return fb_rgb(&screen, r, g, b);
}
static void rect(int x, int y, int w, int h, uint32_t c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > width) w = width - x;
    if (y + h > height) h = height - y;
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; j++) {
        uint32_t *p = pixels + (size_t)(y + j) * pitch + x;
        for (int i = 0; i < w; i++) p[i] = c;
    }
}
static void circle(int cx, int cy, int r, uint32_t c) {
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (x*x + y*y <= r*r && cx+x >= 0 && cy+y >= 0 && cx+x < width && cy+y < height)
                pixels[(size_t)(cy+y) * pitch + cx+x] = c;
}
static void draw_text(int x, int y, const char *s, uint32_t c, int scale) {
    for (; *s; s++, x += 8 * scale) {
        const uint8_t *glyph = font8x16[(uint8_t)*s];
        for (int row = 0; row < 16; row++)
            for (int col = 0; col < 8; col++)
                if (glyph[row] & (0x80u >> col))
                    rect(x + col * scale, y + row * scale, scale, scale, c);
    }
}
static void draw_centered(int y, const char *s, uint32_t c, int scale) {
    int x = (width - (int)strlen(s) * 8 * scale) / 2;
    draw_text(x, y, s, c, scale);
}
static void show_signin(void) {
    uint32_t top = rgb(15, 20, 38), bottom = rgb(35, 29, 68);
    for (int y = 0; y < height; y++) {
        int r = 15 + 20 * y / (height ? height : 1);
        int g = 20 + 9 * y / (height ? height : 1);
        int b = 38 + 30 * y / (height ? height : 1);
        rect(0, y, width, 1, rgb(r, g, b));
    }
    (void)top; (void)bottom;
    int cw = width < 520 ? width - 32 : 488;
    int ch = 390, x = (width - cw) / 2, y = (height - ch) / 2;
    if (y < 12) y = 12;
    rect(x + 8, y + 10, cw, ch, rgb(8, 10, 22));
    rect(x, y, cw, ch, rgb(29, 34, 57));
    rect(x, y, cw, 3, rgb(125, 207, 255));
    draw_centered(y + 28, "L U M E N", rgb(125, 207, 255), 2);
    circle(width / 2, y + 142, 43, rgb(76, 91, 145));
    circle(width / 2, y + 130, 15, rgb(220, 226, 245));
    circle(width / 2, y + 169, 23, rgb(220, 226, 245));
    draw_centered(y + 205, "Welcome", rgb(240, 243, 255), 2);
    draw_centered(y + 246, "Sign in to Lumen OS", rgb(169, 177, 214), 1);
    int bw = cw - 96;
    rect(x + 48, y + 292, bw, 42, rgb(75, 111, 190));
    draw_centered(y + 305, "Press ENTER to continue", rgb(255, 255, 255), 1);
    draw_centered(height - 34, "LUMEN OS", rgb(130, 139, 174), 1);
}
int main(void) {
    if (fb_open(&screen)) {
        pixels = (uint32_t *)(uintptr_t)screen.addr;
        width = (int)screen.width;
        height = (int)screen.height;
        pitch = (int)(screen.pitch / 4);
        if (pixels && width > 0 && height > 0 && pitch >= width) show_signin();
        else pixels = 0;
    }
    if (pixels) {
        for (;;) {
            int key = readkey();
            if (key == 10 || key == 13) break;
        }
    }
    clear_screen();
    for (;;) {
        int pid = spawn("explorer.exe");
        if (pid < 0) { sleep_ms(1000); continue; }
        wait_pid(pid);
        sleep_ms(250);
    }
}
