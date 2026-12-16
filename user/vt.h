#pragma once
/* vt.h - the terminal behind the desktop's Command Prompt window: a grid of coloured cells with scrollback and the
 * ANSI escape sequences LUMEN programs and the shell print (colours, erase line, clear). Header-only and free of system
 * calls so the host tests in tests/ can run the very same code. */
#include <stdint.h>
#include <stddef.h>

#define VT_COLS   80
#define VT_ROWS   22          /* rows shown in the window */
#define VT_LINES  500         /* rows kept, shown + scrollback */
#define VT_FG     0xc0caf5
#define VT_BG     0x16161e
#define VT_PARMAX 16

typedef struct { uint32_t fg, bg; uint8_t ch; } vt_cell_t;

typedef struct {
    vt_cell_t *cells;         /* VT_LINES * VT_COLS; line n lives in ring slot n % VT_LINES */
    long cy;                  /* number of the cursor line; lines count up from 0 */
    int cx;                   /* cursor column; VT_COLS means "wrap before the next character" */
    int scroll;               /* lines scrolled back from the newest (0 = following the cursor) */
    uint32_t fg, bg;          /* current rendition */
    int bold, rev;
    int esc;                  /* 0 text, 1 after ESC, 2 inside a CSI sequence */
    int par[VT_PARMAX], npar, pval, have;
} vt_t;

static const uint32_t vt_pal[16] = {
    0x15161e, 0xf7768e, 0x9ece6a, 0xe0af68, 0x7aa2f7, 0xbb9af7, 0x7dcfff, 0xa9b1d6,
    0x414868, 0xff899d, 0x9fe044, 0xfaba4a, 0x8db0ff, 0xc7a9ff, 0xa4daff, 0xc0caf5 };

static inline vt_cell_t *vt_line(const vt_t *t, long n) { return t->cells + (size_t)(n % VT_LINES) * VT_COLS; }
static inline void vt_blank(vt_t *t, long n) {
    vt_cell_t *c = vt_line(t, n);
    for (int i = 0; i < VT_COLS; i++) { c[i].ch = ' '; c[i].fg = VT_FG; c[i].bg = VT_BG; }
}
static inline long vt_first(const vt_t *t) { return t->cy >= VT_LINES ? t->cy - VT_LINES + 1 : 0; }   /* oldest line still held */
static inline int vt_max_scroll(const vt_t *t) {
    long have = t->cy - vt_first(t) + 1;
    return have > VT_ROWS ? (int)(have - VT_ROWS) : 0;
}
static inline void vt_scroll_by(vt_t *t, int delta) {     /* delta > 0 goes back in time */
    int s = t->scroll + delta, mx = vt_max_scroll(t);
    t->scroll = s < 0 ? 0 : (s > mx ? mx : s);
}
/* first line shown in the window */
static inline long vt_top(const vt_t *t) {
    long top = (t->cy >= VT_ROWS ? t->cy - VT_ROWS + 1 : 0) - t->scroll;
    return top < vt_first(t) ? vt_first(t) : top;
}
/* cells of window row r (0 = top), or 0 when that row holds no line yet */
static inline const vt_cell_t *vt_view_row(const vt_t *t, int r) {
    long n = vt_top(t) + r;
    return n > t->cy ? 0 : vt_line(t, n);
}

static inline void vt_reset_attr(vt_t *t) { t->fg = VT_FG; t->bg = VT_BG; t->bold = t->rev = 0; }
static inline void vt_clear(vt_t *t) {
    for (long i = 0; i < VT_LINES; i++) vt_blank(t, i);
    t->cy = 0; t->cx = 0; t->scroll = 0; t->esc = 0; t->npar = 0; vt_reset_attr(t);
}
static inline void vt_init(vt_t *t, vt_cell_t *storage) { t->cells = storage; vt_clear(t); }

static inline void vt_newline(vt_t *t) {
    t->cx = 0; t->cy++;
    vt_blank(t, t->cy);
    if (t->scroll) vt_scroll_by(t, 1);                    /* keep the lines the user is reading where they are */
}
static inline void vt_ensure_bol(vt_t *t) { if (t->cx) vt_newline(t); }

static inline uint32_t vt_rgb(int r, int g, int b) {
    if (r < 0) r = 0; if (r > 255) r = 255;
    if (g < 0) g = 0; if (g > 255) g = 255;
    if (b < 0) b = 0; if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}
static inline uint32_t vt_pal256(int n) {
    if (n < 0) n = 0;
    if (n < 16) return vt_pal[n];
    if (n < 232) { int v = n - 16, r = v / 36, g = (v / 6) % 6, b = v % 6; return vt_rgb(r ? 55 + 40 * r : 0, g ? 55 + 40 * g : 0, b ? 55 + 40 * b : 0); }
    int l = 8 + 10 * (n - 232); return vt_rgb(l, l, l);
}

static void vt_sgr(vt_t *t) {
    if (!t->npar) { t->par[0] = 0; t->npar = 1; }
    for (int i = 0; i < t->npar; i++) {
        int p = t->par[i];
        if (p == 0) vt_reset_attr(t);
        else if (p == 1) { t->bold = 1; if (t->fg == VT_FG) t->fg = 0xffffff; }
        else if (p == 22) t->bold = 0;
        else if (p == 7) t->rev = 1;
        else if (p == 27) t->rev = 0;
        else if (p >= 30 && p <= 37) t->fg = vt_pal[p - 30 + (t->bold ? 8 : 0)];
        else if (p == 39) t->fg = VT_FG;
        else if (p >= 40 && p <= 47) t->bg = vt_pal[p - 40];
        else if (p == 49) t->bg = VT_BG;
        else if (p >= 90 && p <= 97) t->fg = vt_pal[p - 90 + 8];
        else if (p >= 100 && p <= 107) t->bg = vt_pal[p - 100 + 8];
        else if (p == 38 || p == 48) {
            uint32_t *dst = p == 38 ? &t->fg : &t->bg;
            if (i + 4 < t->npar && t->par[i + 1] == 2) { *dst = vt_rgb(t->par[i + 2], t->par[i + 3], t->par[i + 4]); i += 4; }
            else if (i + 2 < t->npar && t->par[i + 1] == 5) { *dst = vt_pal256(t->par[i + 2]); i += 2; }
            else break;                                   /* malformed: ignore the rest */
        }
    }
}

static void vt_erase_line(vt_t *t, int mode) {
    vt_cell_t *c = vt_line(t, t->cy);
    int from = mode == 1 || mode == 2 ? 0 : (t->cx > VT_COLS ? VT_COLS : t->cx);
    int to = mode == 1 ? (t->cx >= VT_COLS ? VT_COLS - 1 : t->cx) : VT_COLS - 1;
    if (mode == 2) { from = 0; to = VT_COLS - 1; }
    for (int i = from; i <= to; i++) { c[i].ch = ' '; c[i].fg = t->fg; c[i].bg = t->bg; }
}

static void vt_csi(vt_t *t, int fin) {
    int a = t->npar > 0 ? t->par[0] : 0, n = a > 0 ? a : 1;
    switch (fin) {
    case 'm': vt_sgr(t); break;
    case 'K': vt_erase_line(t, a); break;
    case 'J': if (a == 2 || a == 3) vt_clear(t); else vt_erase_line(t, 0); break;
    case 'C': t->cx += n; if (t->cx > VT_COLS) t->cx = VT_COLS; break;
    case 'D': t->cx -= n; if (t->cx < 0) t->cx = 0; break;
    case 'G': t->cx = n - 1 < VT_COLS ? n - 1 : VT_COLS - 1; break;
    case 'H': case 'f': t->cx = t->npar > 1 && t->par[1] > 0 ? (t->par[1] - 1 < VT_COLS ? t->par[1] - 1 : VT_COLS - 1) : 0; break;
    default: break;                                       /* cursor rows, scrolling regions, modes: not needed */
    }
}

static inline void vt_putc(vt_t *t, uint8_t c) {
    if (t->esc == 1) {
        if (c == '[') { t->esc = 2; t->npar = 0; t->pval = 0; t->have = 0; } else t->esc = 0;
        return;
    }
    if (t->esc == 2) {
        if (c >= '0' && c <= '9') { if (t->pval < 10000) t->pval = t->pval * 10 + (c - '0'); t->have = 1; }
        else if (c == ';') { if (t->npar < VT_PARMAX) t->par[t->npar++] = t->pval; t->pval = 0; t->have = 0; }
        else if (c >= 0x40 && c <= 0x7e) {
            if ((t->have || t->npar) && t->npar < VT_PARMAX) t->par[t->npar++] = t->pval;
            t->esc = 0; vt_csi(t, c);
        }
        /* 0x20-0x3f other than digits and ';' (for example '?') are private markers / intermediates: skipped */
        return;
    }
    switch (c) {
    case 0x1b: t->esc = 1; return;
    case '\r': t->cx = 0; return;
    case '\n': vt_newline(t); return;
    case '\b': if (t->cx > 0) t->cx--; return;
    case '\t': { int nx = (t->cx + 8) & ~7; if (nx >= VT_COLS) nx = VT_COLS - 1; t->cx = nx; return; }
    default: break;
    }
    if (c < 32) return;                                   /* bell and other control codes draw nothing */
    if (t->cx >= VT_COLS) vt_newline(t);
    vt_cell_t *cell = &vt_line(t, t->cy)[t->cx++];
    cell->ch = c;
    cell->fg = t->rev ? t->bg : t->fg;
    cell->bg = t->rev ? t->fg : t->bg;
}
static inline void vt_write(vt_t *t, const char *s, long long n) {
    for (long long i = 0; i < n; i++) vt_putc(t, (uint8_t)s[i]);
}
