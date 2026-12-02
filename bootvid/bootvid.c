/* bootvid.dll - boot-time video: framebuffer text console with ANSI colour, big gradient text, serial mirror. */
#include <stdint.h>
#include <stddef.h>
#include "../include/bootinfo.h"
#include "font.h"

/* imported from ntoskrnl.exe / hal.dll */
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
size_t strlen(const char *);
void HalSerialWrite(char c);
#define serial_putc HalSerialWrite
void VidClear(void);

/* ---- framebuffer console ---- */
#define BG_DEFAULT 0x1a1b26
#define FG_DEFAULT 0xc0caf5
static const uint32_t pal[16] = {
    0x15161e, 0xf7768e, 0x9ece6a, 0xe0af68, 0x7aa2f7, 0xbb9af7, 0x7dcfff, 0xa9b1d6,
    0x414868, 0xff899d, 0xb9f27c, 0xffc777, 0x9ab8ff, 0xcfb0ff, 0x9fe0ff, 0xffffff };

static struct {
    uint8_t *fb; uint32_t w, h, pitch, fmt;
    int scale, cw, ch, mx, top, cols, rows, cx, cy;
    uint32_t fg, bg; int bold, rev;
    int st, np; int par[8];
    int cur_vis, cur_x, cur_y, cur_w, cur_h, gfx_owner;
} C;

static inline uint32_t pack(uint32_t rgb) {
    return C.fmt == 1 ? rgb : (((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF));
}
/* ---- display-port hooks (dxgkrnl): redirectable surface + dirty-row reporting ---- */
#ifndef LUMEN_HOST_TEST
static inline uint64_t irq_save(void) { uint64_t f; __asm__ volatile("pushfq; popq %0; cli" : "=r"(f) :: "memory"); return f; }
static inline void irq_restore(uint64_t f) { if (f & 0x200) __asm__ volatile("sti" ::: "memory"); }
#else
static inline uint64_t irq_save(void) { return 0; }
static inline void irq_restore(uint64_t f) { (void)f; }
#endif
static uint32_t dirty_y0 = 0xFFFFFFFFu, dirty_y1;
static void (*flush_cb)(uint32_t y0, uint32_t y1);
static void mark(int y, int h) {
    if (h <= 0) return;
    int y0 = y < 0 ? 0 : y, y1 = y + h > (int)C.h ? (int)C.h : y + h;
    if (y1 <= y0) return;
    uint64_t fl = irq_save();
    if ((uint32_t)y0 < dirty_y0) dirty_y0 = (uint32_t)y0;
    if ((uint32_t)y1 > dirty_y1) dirty_y1 = (uint32_t)y1;
    irq_restore(fl);
}
static void flush_dirty(void) {
    uint64_t fl = irq_save();
    uint32_t a = dirty_y0, b = dirty_y1;
    dirty_y0 = 0xFFFFFFFFu; dirty_y1 = 0;
    irq_restore(fl);
    if (b > a && flush_cb) flush_cb(a, b);
}
void VidSetSurface(void *base, uint32_t pitch) { C.fb = (uint8_t *)base; C.pitch = pitch; }
void VidSetFlushCallback(void (*cb)(uint32_t y0, uint32_t y1)) { flush_cb = cb; }

static void fill_rect(int x, int y, int w, int h, uint32_t rgb) {
    uint32_t p = pack(rgb);
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)C.w) w = C.w - x;
    if (y + h > (int)C.h) h = C.h - y;
    if (w > 0) mark(y, h);
    for (int j = 0; j < h; j++) {
        uint32_t *row = (uint32_t *)(C.fb + (size_t)(y + j) * C.pitch) + x;
        for (int i = 0; i < w; i++) row[i] = p;
    }
}
static void xor_rect(int x, int y, int w, int h) {
    mark(y, h);
    for (int j = 0; j < h; j++) {
        uint32_t *row = (uint32_t *)(C.fb + (size_t)(y + j) * C.pitch) + x;
        for (int i = 0; i < w; i++) row[i] ^= 0x00FFFFFF;
    }
}
static void draw_glyph(uint8_t c, int px, int py, uint32_t fg, uint32_t bg, int scale) {
    uint32_t f = pack(fg), b = pack(bg);
    mark(py, 16 * scale);
    for (int r = 0; r < 16; r++) {
        uint8_t bits = font8x16[c][r];
        for (int sy = 0; sy < scale; sy++) {
            uint32_t *row = (uint32_t *)(C.fb + (size_t)(py + r * scale + sy) * C.pitch) + px;
            for (int i = 0; i < 8; i++) {
                uint32_t v = (bits & (0x80 >> i)) ? f : b;
                for (int sx = 0; sx < scale; sx++) row[i * scale + sx] = v;
            }
        }
    }
}
static uint32_t lerp(uint32_t a, uint32_t b, int t, int max) {
    int ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
    int br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
    int r = ar + (br - ar) * t / max, g = ag + (bg - ag) * t / max, bl = ab + (bb - ab) * t / max;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}
static void draw_bar(void) {
    int bh = C.ch + 12;
    fill_rect(0, 0, C.w, bh, 0x16161e);
    for (uint32_t x = 0; x < C.w; x++) fill_rect(x, bh, 1, 2, lerp(0x7dcfff, 0xbb9af7, x, C.w));
    const char *t = " LUMEN OS ";
    int x = C.mx;
    for (int i = 0; t[i]; i++, x += C.cw)
        draw_glyph((uint8_t)t[i], x, 6, lerp(0x7dcfff, 0xbb9af7, i, 9), 0x16161e, C.scale);
    const char *r = "ntoskrnl 0.3  |  x86_64  |  UEFI";
    int len = (int)strlen(r);
    x = C.w - C.mx - len * C.cw;
    for (int i = 0; r[i]; i++, x += C.cw) draw_glyph((uint8_t)r[i], x, 6, 0x565f89, 0x16161e, C.scale);
}

void VidInitialize(const BootInfo *bi) {
    C.fb = (uint8_t *)(bi->hhdm + bi->fb_phys);
    C.w = bi->fb_width; C.h = bi->fb_height; C.pitch = bi->fb_pitch; C.fmt = bi->fb_format;
    C.scale = C.h >= 1000 ? 2 : 1;
    C.cw = 8 * C.scale; C.ch = 16 * C.scale;
    C.mx = 16;
    C.top = C.ch + 12 + 2 + 10;
    C.cols = (C.w - 2 * C.mx) / C.cw;
    C.rows = (C.h - C.top - 8) / C.ch;
    VidClear();
}
void VidGetSize(uint32_t *c, uint32_t *r) { *c = C.cols; *r = C.rows; }

void VidClear(void) {
    fill_rect(0, 0, C.w, C.h, BG_DEFAULT);
    draw_bar();
    C.cx = C.cy = 0; C.fg = FG_DEFAULT; C.bg = BG_DEFAULT; C.bold = C.rev = 0; C.st = 0; C.cur_vis = 0;
    flush_dirty();
}
void VidSetGfxOwner(int pid) {
    int was = C.gfx_owner;
    C.gfx_owner = pid;
    if (was && !pid) VidClear();
}
int VidGetGfxOwner(void) { return C.gfx_owner; }

static void cursor_hide(void) {
    if (C.cur_vis) { xor_rect(C.cur_x, C.cur_y, C.cur_w, C.cur_h); C.cur_vis = 0; }
}
static void cursor_show(void) {
    if (C.cur_vis) return;
    C.cur_x = C.mx + C.cx * C.cw; C.cur_y = C.top + C.cy * C.ch; C.cur_w = C.cw; C.cur_h = C.ch;
    xor_rect(C.cur_x, C.cur_y, C.cur_w, C.cur_h); C.cur_vis = 1;
}
void VidBlink(void) {
    if (C.gfx_owner) return;
    static int phase;
    if (++phase < 40) return;   /* 40 ticks ~ 400 ms */
    phase = 0;
    if (C.cur_vis) cursor_hide(); else cursor_show();
    flush_dirty();
}

static void scroll(void) {
    mark(C.top, C.rows * C.ch);
    size_t rowb = (size_t)C.ch * C.pitch;
    memmove(C.fb + (size_t)C.top * C.pitch, C.fb + (size_t)C.top * C.pitch + rowb, rowb * (C.rows - 1));
    fill_rect(0, C.top + (C.rows - 1) * C.ch, C.w, C.ch + 4, C.bg == 0 ? BG_DEFAULT : BG_DEFAULT);
}
static void newline(void) {
    C.cx = 0;
    if (++C.cy >= C.rows) { C.cy = C.rows - 1; scroll(); }
}
static void console_skip_px(int px) {
    int rows = (px + C.ch - 1) / C.ch;
    C.cy += rows; if (C.cy >= C.rows) C.cy = C.rows - 1; C.cx = 0;
}
void VidBigText(const char *s, int scale, uint32_t c0, uint32_t c1) {
    int x = C.mx, y = C.top + C.cy * C.ch, n = (int)strlen(s);
    for (int i = 0; i < n; i++) {
        draw_glyph((uint8_t)s[i], x, y, lerp(c0, c1, i, n > 1 ? n - 1 : 1), BG_DEFAULT, scale);
        x += 8 * scale + 2 * scale;
    }
    console_skip_px(16 * scale + 8);
    flush_dirty();
}

static void sgr(void) {
    for (int i = 0; i < C.np; i++) {
        int p = C.par[i];
        if (p == 0) { C.fg = FG_DEFAULT; C.bg = BG_DEFAULT; C.bold = C.rev = 0; }
        else if (p == 1) C.bold = 1;
        else if (p == 22) C.bold = 0;
        else if (p == 7) C.rev = 1;
        else if (p == 27) C.rev = 0;
        else if (p >= 30 && p <= 37) C.fg = pal[(p - 30) + (C.bold ? 8 : 0)];
        else if (p >= 90 && p <= 97) C.fg = pal[8 + p - 90];
        else if (p == 39) C.fg = FG_DEFAULT;
        else if (p >= 40 && p <= 47) C.bg = pal[p - 40];
        else if (p >= 100 && p <= 107) C.bg = pal[8 + p - 100];
        else if (p == 49) C.bg = BG_DEFAULT;
        else if ((p == 38 || p == 48) && i + 1 < C.np) {
            if (C.par[i + 1] == 2 && i + 4 < C.np) {
                uint32_t c = ((C.par[i + 2] & 255) << 16) | ((C.par[i + 3] & 255) << 8) | (C.par[i + 4] & 255);
                if (p == 38) C.fg = c; else C.bg = c;
                i += 4;
            } else if (C.par[i + 1] == 5) i += 2;
        }
    }
}
static void csi(char f) {
    int a = C.np > 0 ? C.par[0] : 0;
    switch (f) {
    case 'm': if (!C.np) { C.np = 1; C.par[0] = 0; } sgr(); break;
    case 'H': case 'f': {
        int r = C.np > 0 && C.par[0] ? C.par[0] : 1, c = C.np > 1 && C.par[1] ? C.par[1] : 1;
        C.cy = r - 1 < C.rows ? r - 1 : C.rows - 1; C.cx = c - 1 < C.cols ? c - 1 : C.cols - 1; break; }
    case 'J': if (a == 2) { VidClear(); } break;
    case 'K': fill_rect(C.mx + C.cx * C.cw, C.top + C.cy * C.ch, C.w - (C.mx + C.cx * C.cw), C.ch, C.bg); break;
    case 'C': C.cx += a ? a : 1; if (C.cx >= C.cols) C.cx = C.cols - 1; break;
    case 'D': C.cx -= a ? a : 1; if (C.cx < 0) C.cx = 0; break;
    case 'A': C.cy -= a ? a : 1; if (C.cy < 0) C.cy = 0; break;
    case 'B': C.cy += a ? a : 1; if (C.cy >= C.rows) C.cy = C.rows - 1; break;
    }
}
static void putc_con(uint8_t c) {
    if (C.st == 1) { if (c == '[') { C.st = 2; C.np = 0; memset(C.par, 0, sizeof C.par); C.par[0] = 0; C.np = 0; } else C.st = 0; return; }
    if (C.st == 2) {
        if (c >= '0' && c <= '9') { if (C.np == 0) C.np = 1; C.par[C.np - 1] = C.par[C.np - 1] * 10 + (c - '0'); }
        else if (c == ';') { if (C.np == 0) C.np = 1; if (C.np < 8) C.np++; }
        else { C.st = 0; csi((char)c); }
        return;
    }
    switch (c) {
    case 0x1b: C.st = 1; return;
    case '\n': newline(); return;
    case '\r': C.cx = 0; return;
    case '\b': if (C.cx > 0) C.cx--; return;
    case '\t': C.cx = (C.cx + 8) & ~7; if (C.cx >= C.cols) newline(); return;
    }
    if (C.cx >= C.cols) newline();
    uint32_t fg = C.fg, bg = C.bg;
    if (C.rev) { uint32_t t = fg; fg = bg; bg = t; }
    draw_glyph(c, C.mx + C.cx * C.cw, C.top + C.cy * C.ch, fg, bg, C.scale);
    C.cx++;
}

void VidWrite(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n') serial_putc('\r');
        serial_putc(s[i]);
    }
    if (C.gfx_owner) return;
    cursor_hide();
    for (size_t i = 0; i < n; i++) putc_con((uint8_t)s[i]);
    cursor_show();
    flush_dirty();
}
