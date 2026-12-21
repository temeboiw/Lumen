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
static int boot_active, login_active;
static uint32_t boot_ticks, boot_progress;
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


static uint16_t bmp16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t bmp32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static int draw_logo_bmp(const BootInfo *bi) {
    const BootFile *files = (const BootFile *)(uintptr_t)bi->files;
    const uint8_t *bmp = 0; uint64_t size = 0;
    for (uint64_t i = 0; i < bi->file_count; i++) {
        const char *p = files[i].path; size_t n = strlen(p);
        if (n < 8) continue;
        const char *q = p + n - 8;
        if ((q[0]=='L'||q[0]=='l') && (q[1]=='o'||q[1]=='O') && (q[2]=='g'||q[2]=='G') &&
            (q[3]=='o'||q[3]=='O') && q[4]=='.' && (q[5]=='b'||q[5]=='B') &&
            (q[6]=='m'||q[6]=='M') && (q[7]=='p'||q[7]=='P')) {
            bmp = (const uint8_t *)(uintptr_t)(bi->hhdm + files[i].data_phys); size = files[i].size; break;
        }
    }
    if (!bmp || size < 54 || bmp16(bmp) != 0x4D42) return 0;
    uint32_t off = bmp32(bmp + 10), dib = bmp32(bmp + 14);
    int32_t sw = (int32_t)bmp32(bmp + 18), sh0 = (int32_t)bmp32(bmp + 22);
    uint16_t planes = bmp16(bmp + 26), bpp = bmp16(bmp + 28);
    uint32_t comp = bmp32(bmp + 30);
    if (dib < 40 || sw <= 0 || !sh0 || planes != 1 || bpp != 24 || comp != 0) return 0;
    uint32_t sh = (uint32_t)(sh0 < 0 ? -((int64_t)sh0) : sh0);
    uint64_t stride = ((uint64_t)sw * 3 + 3) & ~3ULL;
    if ((uint64_t)off + stride * sh > size) return 0;
    uint32_t dw = (uint32_t)sw, dh = sh;
    uint32_t maxw = C.w > 80 ? C.w - 80 : C.w, maxh = C.h * 58 / 100;
    if (dw > maxw) { dh = (uint64_t)dh * maxw / dw; dw = maxw; }
    if (dh > maxh) { dw = (uint64_t)dw * maxh / dh; dh = maxh; }
    if (!dw || !dh) return 0;
    int dx = ((int)C.w - (int)dw) / 2, dy = ((int)C.h - (int)dh) / 2 - (int)C.h / 14;
    if (dy < 12) dy = 12;
    mark(dy, (int)dh);
    for (uint32_t y = 0; y < dh; y++) {
        uint32_t sy = (uint64_t)y * sh / dh;
        if (sh0 > 0) sy = sh - 1 - sy;
        const uint8_t *src = bmp + off + (uint64_t)sy * stride;
        uint32_t *dst = (uint32_t *)(C.fb + (size_t)(dy + (int)y) * C.pitch) + dx;
        for (uint32_t x = 0; x < dw; x++) {
            uint32_t sx = (uint64_t)x * (uint32_t)sw / dw;
            const uint8_t *b = src + (size_t)sx * 3;
            dst[x] = pack(((uint32_t)b[2] << 16) | ((uint32_t)b[1] << 8) | b[0]);
        }
    }
    return 1;
}
static void draw_boot_progress(void) {
    int bw = (int)C.w * 52 / 100, bh = 10, bx = ((int)C.w - bw) / 2, by = (int)C.h * 78 / 100;
    fill_rect(bx - 2, by - 2, bw + 4, bh + 4, 0x26324d);
    fill_rect(bx, by, bw, bh, 0x151d31);
    int fw = (int)((uint64_t)bw * boot_progress / 100);
    for (int x = 0; x < fw; x++) fill_rect(bx + x, by, 1, bh, lerp(0x55d8f2, 0xb18cff, x, bw > 1 ? bw - 1 : 1));
    if (fw > 0) { int pulse = (int)((boot_ticks / 3) % (uint32_t)(bw > 32 ? bw - 24 : 1)); if (pulse > fw - 10) pulse = fw - 10; if (pulse < 0) pulse = 0; fill_rect(bx + pulse, by - 1, 10, bh + 2, 0xd7f4ff); }
    const char *label = "STARTING LUMEN";
    int x = ((int)C.w - (int)strlen(label) * 8) / 2;
    for (int i = 0; label[i]; i++, x += 8) draw_glyph((uint8_t)label[i], x, by + 24, 0x8c9fca, 0x0b1020, 1);
    flush_dirty();
}
static void draw_boot_splash(const BootInfo *bi) {
    fill_rect(0, 0, C.w, C.h, 0x0b1020);
    if (!draw_logo_bmp(bi)) {
        const char *fallback = "LUMEN OS";
        int x = ((int)C.w - (int)strlen(fallback) * 16) / 2;
        for (int i = 0; fallback[i]; i++, x += 16) draw_glyph((uint8_t)fallback[i], x, (int)C.h / 3, 0x7dcfff, 0x0b1020, 2);
    }
    boot_active = 1; boot_ticks = 0; boot_progress = 4;
    draw_boot_progress();
}
static void login_text(int x, int y, const char *s, uint32_t color, int scale) {
    for (; *s; s++, x += 8 * scale) draw_glyph((uint8_t)*s, x, y, color, 0x111a2b, scale);
}
static void login_center(int y, const char *s, uint32_t color, int scale) {
    int x = ((int)C.w - (int)strlen(s) * 8 * scale) / 2;
    login_text(x, y, s, color, scale);
}
void VidShowLogin(void) {
    if (!C.fb) return;
    boot_active = 0; login_active = 1;
    fill_rect(0, 0, C.w, C.h, 0x080d19);
    for (uint32_t y = 0; y < C.h; y++) fill_rect(0, (int)y, C.w, 1, lerp(0x101d36, 0x080d19, (int)y, C.h ? (int)C.h : 1));
    int cw = (int)C.w * 42 / 100, ch = (int)C.h * 54 / 100;
    if (cw > 560) cw = 560;
    if (cw < 300) cw = 300;
    if (ch > 430) ch = 430;
    if (ch < 300) ch = 300;
    int x = ((int)C.w - cw) / 2, y = ((int)C.h - ch) / 2;
    fill_rect(x + 8, y + 8, cw, ch, 0x050812);
    fill_rect(x, y, cw, ch, 0x111a2b);
    fill_rect(x, y, cw, 3, 0x7dcfff);
    int cx = (int)C.w / 2, avatar_y = y + 48, ar = 34;
    fill_rect(cx - ar, avatar_y, ar * 2, ar * 2, 0x263c60);
    fill_rect(cx - 12, avatar_y + 12, 24, 24, 0x7dcfff);
    fill_rect(cx - 22, avatar_y + 39, 44, 16, 0x7dcfff);
    login_center(y + ch / 2 - 25, "Welcome back", 0xf2f5ff, 2);
    login_center(y + ch / 2 + 12, "Lumen User", 0x9fb3d9, 1);
    int bw = cw - 96, bx = x + 48, by = y + ch - 88;
    fill_rect(bx, by, bw, 42, 0x4b8fd8);
    fill_rect(bx + 1, by + 1, bw - 2, 40, 0x367fc7);
    login_center(by + 13, "SIGN IN", 0xffffff, 1);
    login_center(y + ch - 30, "Press ENTER to continue", 0x8294b8, 1);
    flush_dirty();
}
void VidBootComplete(void) {
    if (!C.fb) return;
    boot_active = 0;
    login_active = 0;
    VidClear();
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
    draw_boot_splash(bi);
}
void VidGetSize(uint32_t *c, uint32_t *r) { *c = C.cols; *r = C.rows; }

void VidClear(void) {
    login_active = 0;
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
    if (boot_active) { if (++boot_ticks % 10 == 0) { if (boot_progress < 92) boot_progress++; draw_boot_progress(); } return; }
    if (login_active) return;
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
    if (boot_active || login_active || C.gfx_owner) return;
    cursor_hide();
    for (size_t i = 0; i < n; i++) putc_con((uint8_t)s[i]);
    cursor_show();
    flush_dirty();
}
