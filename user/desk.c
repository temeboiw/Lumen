/* LUMEN Desktop: windowed GUI running entirely in ring 3 on top of the mapped framebuffer. */
#include "lumen.h"
#include "font.h"
#include "shcore.h"
#include "vt.h"

static fbinfo_t fi;
static uint32_t *fb, *back, *wall;
static int W, H, FS;
static int CX0, CY0, CX1, CY1;                 /* current clip rectangle (screen coordinates) */
static int dr[16][4], ndr;                      /* pending damage rectangles x,y,w,h */
static void damage(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; } if (y < 0) { h += y; y = 0; }
    if (x + w > W) w = W - x; if (y + h > H) h = H - y;
    if (w <= 0 || h <= 0) return;
    if (ndr == 16) { ndr = 1; dr[0][0] = 0; dr[0][1] = 0; dr[0][2] = W; dr[0][3] = H; return; }
    dr[ndr][0] = x; dr[ndr][1] = y; dr[ndr][2] = w; dr[ndr][3] = h; ndr++;
}

static inline uint32_t col(uint32_t h) { return fb_rgb(&fi, (h >> 16) & 255, (h >> 8) & 255, h & 255); }
static uint32_t lerp(uint32_t a, uint32_t b, int t, int max) {
    int r = ((a >> 16) & 255) + (((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * t) / max;
    int g = ((a >> 8) & 255) + (((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * t) / max;
    int bl = (a & 255) + (((int)(b & 255) - (int)(a & 255)) * t) / max;
    return (uint32_t)((r << 16) | (g << 8) | bl);
}

/* ---------- drawing primitives (all into the back buffer) ---------- */
static void fillr(int x, int y, int w, int h, uint32_t c) {
    if (x < CX0) { w -= CX0 - x; x = CX0; } if (y < CY0) { h -= CY0 - y; y = CY0; }
    if (x + w > CX1) w = CX1 - x; if (y + h > CY1) h = CY1 - y;
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; j++) { uint32_t *p = back + (y + j) * W + x; for (int i = 0; i < w; i++) p[i] = c; }
}
static void shadowr(int x, int y, int w, int h) {      /* darken by 50% (cheap: works on any channel order) */
    if (x < CX0) { w -= CX0 - x; x = CX0; } if (y < CY0) { h -= CY0 - y; y = CY0; }
    if (x + w > CX1) w = CX1 - x; if (y + h > CY1) h = CY1 - y;
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; j++) { uint32_t *p = back + (y + j) * W + x; for (int i = 0; i < w; i++) p[i] = (p[i] >> 1) & 0x007F7F7F; }
}
static void dimr(int x, int y, int w, int h, uint32_t c) {   /* 75% colour c over the background */
    if (x < CX0) { w -= CX0 - x; x = CX0; } if (y < CY0) { h -= CY0 - y; y = CY0; }
    if (x + w > CX1) w = CX1 - x; if (y + h > CY1) h = CY1 - y;
    if (w <= 0 || h <= 0) return;
    uint32_t k = ((c >> 2) & 0x003F3F3F) * 3;
    for (int j = 0; j < h; j++) { uint32_t *p = back + (y + j) * W + x; for (int i = 0; i < w; i++) p[i] = ((p[i] >> 2) & 0x003F3F3F) + k; }
}
static void rrect(int x, int y, int w, int h, uint32_t c) {   /* rounded rectangle, radius 4 */
    static const int inset[4] = { 4, 2, 1, 1 };
    for (int j = 0; j < h; j++) {
        int in = j < 4 ? inset[j] : (h - 1 - j < 4 ? inset[h - 1 - j] : 0);
        fillr(x + in, y + j, w - 2 * in, 1, c);
    }
}
static void text(int x, int y, const char *s, uint32_t c, int sc) {
    if (y + 16 * sc <= CY0 || y >= CY1) return;
    for (; *s; s++, x += 8 * sc) {
        if (x + 8 * sc <= CX0 || x >= CX1) continue;
        const unsigned char *g = font8x16[(uint8_t)*s];
        for (int r = 0; r < 16; r++) {
            uint8_t bits = g[r]; if (!bits) continue;
            for (int i = 0; i < 8; i++) if (bits & (0x80 >> i)) {
                if (sc == 1) { int px = x + i, py = y + r; if (px >= CX0 && py >= CY0 && px < CX1 && py < CY1) back[py * W + px] = c; }
                else fillr(x + i * sc, y + r * sc, sc, sc, c);
            }
        }
    }
}
static int textw(const char *s, int sc) { return (int)strlen(s) * 8 * sc; }
static void gtext(int x, int y, const char *s, uint32_t c0, uint32_t c1, int sc) {
    int n = (int)strlen(s); char one[2] = { 0, 0 };
    for (int i = 0; i < n; i++, x += 8 * sc) { one[0] = s[i]; text(x, y, one, lerp(c0, c1, i, n > 1 ? n - 1 : 1), sc); }
}

/* ---------- windows ---------- */
enum { A_FILES, A_TERM, A_MON, A_PAINT, A_CLOCK, NAPPS };
typedef struct { int open, x, y, w, h; } win_t;
static win_t wins[NAPPS];
static int zorder[NAPPS], nz, focus = -1;
static const char *titles[NAPPS] = { "File Explorer", "Command Prompt", "System Monitor", "Paint", "Clock" };
static const char letters[NAPPS] = { 'F', 'T', 'M', 'P', 'C' };
static const uint32_t icol[NAPPS] = { 0x7aa2f7, 0x9ece6a, 0xe0af68, 0xbb9af7, 0x7dcfff };
#define TITLE_H 28
#define DOCK_H 56

static void wdamage(int a) { damage(wins[a].x - 2, wins[a].y - 2, wins[a].w + 14, wins[a].h + 16); }
static void z_remove(int a) { int j = 0; for (int i = 0; i < nz; i++) if (zorder[i] != a) zorder[j++] = zorder[i]; nz = j; }
static void raise_win(int a) { if (focus >= 0 && focus != a) wdamage(focus); z_remove(a); zorder[nz++] = a; focus = a; wdamage(a); }
static void close_win(int a) { wdamage(a); wins[a].open = 0; z_remove(a); focus = nz ? zorder[nz - 1] : -1; if (focus >= 0) wdamage(focus); damage(0, H - DOCK_H, W, DOCK_H); }

/* ---------- Files ---------- */
static void open_app(int a);
static void term_run(const char *line);                        /* the Command Prompt runs it as if typed */
static char fcwd[96] = "/Windows/System32";
static dirent_t fent[32];
static int fn, fsel = -1, fclk_i = -1;
static unsigned long long fclk_t;
static void files_reload(void) { fn = 0; fsel = -1; fclk_i = -1; dirent_t d; for (int i = 0; i < 32 && sys_readdir(fcwd, i, &d) == 0; i++) fent[fn++] = d; }
static void files_draw(int x, int y, int w, int h) {
    (void)h;
    fillr(x, y, w, h, col(0x1a1b26));
    char win_cwd[112]; int wp = 0; win_cwd[wp++] = 'C'; win_cwd[wp++] = ':';
    for (const char *q = fcwd; *q && wp < (int)sizeof win_cwd - 1; q++) win_cwd[wp++] = *q == '/' ? '\\' : *q;
    win_cwd[wp] = 0;
    text(x + 12, y + 8, win_cwd, col(0xe0af68), 1);
    fillr(x + 8, y + 28, w - 16, 1, col(0x3b4261));
    int row = 0;
    if (strcmp(fcwd, "/")) { text(x + 34, y + 34, "..", col(0x7aa2f7), 1); rrect(x + 14, y + 36, 12, 12, col(0x7aa2f7)); row = 1; }
    for (int i = 0; i < fn; i++, row++) {
        int ry = y + 34 + row * 20; if (ry + 16 > y + h) break;
        uint32_t c = fent[i].type == 2 ? 0x7aa2f7 : (fent[i].type == 3 ? 0x9ece6a : 0xa9b1d6);
        if (i == fsel) fillr(x + 8, ry - 2, w - 16, 20, col(0x292e42));
        rrect(x + 14, ry + 2, 12, 12, col(c));
        text(x + 34, ry, fent[i].name, col(0xc0caf5), 1);
        if (fent[i].type != 2) { char b[24]; snprintf(b, sizeof b, "%lu B", fent[i].size); text(x + w - 16 - textw(b, 1), ry, b, col(0x565f89), 1); }
    }
    text(x + 12, y + h - 18, "double-click a .exe to run it", col(0x565f89), 1);
}
static int is_ext(const char *name, const char *ext) {
    size_t n = strlen(name), e = strlen(ext);
    if (n < e) return 0;
    for (size_t i = 0; i < e; i++) { char a = name[n - e + i], b = ext[i]; if (a >= 'A' && a <= 'Z') a += 32; if (a != b) return 0; }
    return 1;
}
/* double-click: programs run in the Command Prompt (so their output is visible), other files are shown with "type" */
static void files_open(const dirent_t *d) {
    char line[SH_MAXLINE + 2];
    if (is_ext(d->name, ".dll") || is_ext(d->name, ".sys") || is_ext(d->name, ".bin")) return;
    if (is_ext(d->name, ".exe")) snprintf(line, sizeof line, "%s/%s", strcmp(fcwd, "/") ? fcwd : "", d->name);
    else snprintf(line, sizeof line, "type %s/%s", strcmp(fcwd, "/") ? fcwd : "", d->name);
    term_run(line);
}
static void files_click(int lx, int ly) {
    (void)lx;
    if (ly < 34) return;
    int r = (ly - 34) / 20, up = strcmp(fcwd, "/") ? 1 : 0;
    if (up && r == 0) {
        char t[96]; snprintf(t, sizeof t, "%s/..", fcwd); path_norm(t, fcwd); files_reload(); return;
    }
    int i = r - up;
    if (i >= 0 && i < fn && fent[i].type == 2) {
        char t[200]; snprintf(t, sizeof t, "%s/%s", fcwd, fent[i].name);
        path_norm(t, fcwd); files_reload();
    } else if (i >= 0 && i < fn) {
        unsigned long long now = ticks_ms();
        if (i == fclk_i && now - fclk_t < 600) { fclk_i = -1; files_open(&fent[i]); }
        else { fclk_i = i; fclk_t = now; }
        fsel = i;
    }
}

/* ---------- Terminal ----------
 * The Command Prompt window runs the same interpreter as cmd.exe (shcore.c). This file supplies the terminal (vt.h), the
 * line editor and the foreground-job handling: a started program is polled from the main loop, so the desktop keeps
 * redrawing while it runs, its output is collected through the kernel's console capture and shown in the window, and
 * Ctrl+C ends it. A program that takes over the display (plasma, stars, dxdiag...) gets the screen and the keyboard
 * until it exits, then the desktop repaints itself. */
#define TW (VT_COLS * 8 + 20)
#define TH (TITLE_H + VT_ROWS * 16 + 16)
static vt_t vt;
static int term_dirty;
static char tin[SH_MAXLINE + 2];
static int tlen, tpos;
static char thist[16][SH_MAXLINE + 1];
static int thist_n, thist_i;

enum { J_NONE, J_PROC, J_SLEEP };
static int job = J_NONE, job_pid, job_gui, job_killed;
static unsigned long long job_until;

static void open_app(int a);
static void term_out(const char *s, long long n) { vt_write(&vt, s, n); term_dirty = 1; }
static void term_clear(void) { vt_clear(&vt); term_dirty = 1; }
static void term_say(const char *fmt, ...) {
    char b[400]; va_list ap; va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (n >= (int)sizeof b) n = (int)sizeof b - 1;
    term_out(b, n);
}
static void term_ensure_bol(void) { vt_ensure_bol(&vt); }

/* geometry of the prompt line: prompt length, first visible input character, visible input width */
static void term_geom(int *plen, int *vstart, int *vis) {
    char wp[100]; sh_winpath(wp, sizeof wp);
    int pl = (int)strlen(wp) + 2, v = VT_COLS - pl - 1;
    if (v < 8) v = 8;
    *plen = pl; *vis = v; *vstart = tpos >= v ? tpos - v + 1 : 0;
}
static void term_cursor_damage(void) {
    int pl, vs, vis; term_geom(&pl, &vs, &vis);
    long row = vt.cy - vt_top(&vt);
    if (row < 0 || row >= VT_ROWS) return;
    int cxp = pl + tpos - vs; if (cxp >= VT_COLS) cxp = VT_COLS - 1;
    damage(wins[A_TERM].x + 10 + cxp * 8, wins[A_TERM].y + TITLE_H + 8 + (int)row * 16, 8, 16);
}

static int term_open_cmd(const char *line) {                 /* "open <app>": desktop windows; not part of the shell */
    if (strncmp(line, "open", 4) || (line[4] && line[4] != ' ')) return 0;
    const char *arg = line + 4; while (*arg == ' ') arg++;
    int a = -1;
    if (!strcmp(arg, "files")) a = A_FILES; else if (!strcmp(arg, "terminal")) a = A_TERM; else if (!strcmp(arg, "monitor")) a = A_MON;
    else if (!strcmp(arg, "paint")) a = A_PAINT; else if (!strcmp(arg, "clock")) a = A_CLOCK;
    if (a < 0) term_say("usage: open files | terminal | monitor | paint | clock\n"); else open_app(a);
    return 1;
}

static void job_end(int code) {
    concap(CONCAP_END, 0, 0);
    sh_finish();
    if (job == J_PROC && code) { term_ensure_bol(); term_say("\x1b[90m[exit %d]\x1b[0m\n", code); }
    term_ensure_bol();
    job = J_NONE;
    if (job_gui) {                                             /* the program drew over the desktop: take the screen back */
        job_gui = 0;
        fbinfo_t f; fb_open(&f);                               /* re-claims display ownership (also in the raw-framebuffer fallback) */
        ndr = 0; damage(0, 0, W, H);
    }
    term_dirty = 1;
}
static void term_drain(void) {
    char b[512]; long long n;
    while ((n = concap(CONCAP_READ, b, sizeof b)) > 0) sh_emit(b, n);
}
static void job_poll(void) {
    if (job == J_NONE) return;
    unsigned f;
    if (job == J_SLEEP) {
        f = (unsigned)concap(CONCAP_STATUS, 0, 0);
        if (f & CONCAPF_CTRLC) { term_ensure_bol(); term_say("^C\n"); job_end(0); }
        else if (ticks_ms() >= job_until) job_end(0);
        return;
    }
    term_drain();
    f = (unsigned)concap(CONCAP_STATUS, 0, 0);
    if (f & CONCAPF_DISPLAY) job_gui = 1;
    if ((f & CONCAPF_CTRLC) && !job_killed) { job_killed = 1; kill_pid(job_pid, 130); term_ensure_bol(); term_say("^C\n"); }
    int state = -1; psinfo_t p;
    for (int i = 0; ps_get(i, &p) == 0; i++) if (p.pid == job_pid) { state = (int)p.state; break; }
    if (state == -1 || state == 3 /* zombie */) {
        int code = state == 3 ? wait_pid(job_pid) : 0;
        term_drain();
        job_end(code);
    }
}

static void term_echo_line(const char *text_in) {
    char wp[100]; sh_winpath(wp, sizeof wp);
    term_say("\x1b[38;2;224;175;104m%s\x1b[0m\x1b[38;2;158;206;106m>\x1b[0m %s", wp, text_in);
}
static void copy_line(char *dst, const char *src) { size_t n = strlen(src); if (n > SH_MAXLINE) n = SH_MAXLINE; memcpy(dst, src, n); dst[n] = 0; }
static void term_exec_line(const char *line_in) {
    char line[SH_MAXLINE + 2];
    copy_line(line, line_in);
    term_echo_line(line); term_out("\n", 1);
    char *s = line; while (*s == ' ') s++;
    if (!*s) { thist_i = thist_n; return; }
    if (!thist_n || strcmp(thist[(thist_n - 1) % 16], s)) { memcpy(thist[thist_n % 16], s, strlen(s) + 1); thist_n++; }
    thist_i = thist_n;
    if (term_open_cmd(s)) return;

    concap(CONCAP_BEGIN, 0, 0);                                /* before the program exists, so none of its output can be missed */
    int arg = 0;
    switch (sh_exec(s, &arg)) {
    case SH_SPAWNED: job = J_PROC; job_pid = arg; job_gui = 0; job_killed = 0; break;
    case SH_SLEEP:   job = J_SLEEP; job_until = ticks_ms() + (unsigned long long)arg; break;
    case SH_EXIT:    concap(CONCAP_END, 0, 0); close_win(A_TERM); break;
    default:         concap(CONCAP_END, 0, 0); term_ensure_bol(); break;
    }
}
static void term_submit(void) {
    char line[SH_MAXLINE + 2];
    tin[tlen] = 0; memcpy(line, tin, (size_t)tlen + 1);
    tlen = tpos = 0;
    term_exec_line(line);
}
/* run a command from elsewhere on the desktop (the Files window): show the Command Prompt and execute it as if typed */
static void term_run(const char *line) {
    open_app(A_TERM);
    if (job != J_NONE) { term_ensure_bol(); term_say("\x1b[91mA program is still running - press Ctrl+C to stop it first.\x1b[0m\n"); term_dirty = 1; return; }
    vt.scroll = 0;
    term_exec_line(line);
    term_dirty = 1;
}
static void term_key(int k) {
    if (k == KEY_PGUP) { vt_scroll_by(&vt, VT_ROWS / 2); term_dirty = 1; return; }
    if (k == KEY_PGDN) { vt_scroll_by(&vt, -VT_ROWS / 2); term_dirty = 1; return; }
    if (job != J_NONE) return;                                 /* a program is running: Ctrl+C is handled by job_poll() */
    if (vt.scroll) { vt.scroll = 0; term_dirty = 1; }
    term_dirty = 1;
    if (k == '\n') term_submit();
    else if (k == 3) { term_echo_line(tin); term_say("^C\n"); tlen = tpos = 0; thist_i = thist_n; }
    else if (k == 12) { vt_clear(&vt); }
    else if (k == 21) { tlen = tpos = 0; }                     /* Ctrl+U */
    else if (k == '\b') { if (tpos > 0) { memmove(tin + tpos - 1, tin + tpos, (size_t)(tlen - tpos)); tpos--; tlen--; } }
    else if (k == KEY_DEL) { if (tpos < tlen) { memmove(tin + tpos, tin + tpos + 1, (size_t)(tlen - tpos - 1)); tlen--; } }
    else if (k == KEY_LEFT) { if (tpos > 0) tpos--; }
    else if (k == KEY_RIGHT) { if (tpos < tlen) tpos++; }
    else if (k == KEY_HOME) tpos = 0;
    else if (k == KEY_END) tpos = tlen;
    else if (k == KEY_UP || k == KEY_DOWN) {
        int ni = thist_i + (k == KEY_UP ? -1 : 1);
        if (ni < 0 || ni > thist_n || thist_n - ni > 16) return;
        thist_i = ni;
        if (ni == thist_n) tlen = 0; else { tlen = (int)strlen(thist[ni % 16]); memcpy(tin, thist[ni % 16], (size_t)tlen); }
        tpos = tlen;
    }
    else if (k >= 32 && k < 127 && tlen < SH_MAXLINE) {
        memmove(tin + tpos + 1, tin + tpos, (size_t)(tlen - tpos)); tin[tpos++] = (char)k; tlen++;
    }
}
static void term_scrollbar(int x, int y, int w, int h, int *th_y, int *th_h) {   /* track geometry; thumb is 0-height when nothing to scroll */
    int tr_y = y + 6, tr_h = h - 12, mx = vt_max_scroll(&vt);
    (void)x; (void)w;
    if (!mx) { *th_y = tr_y; *th_h = 0; return; }
    long total = VT_ROWS + mx;
    int hh = (int)((long)tr_h * VT_ROWS / total); if (hh < 14) hh = 14;
    *th_h = hh;
    *th_y = tr_y + (int)((long)(tr_h - hh) * (mx - vt.scroll) / mx);
}
static void term_draw(int x, int y, int w, int h) {
    fillr(x, y, w, h, col(VT_BG));
    int ox = x + 10, oy = y + 8;
    for (int r = 0; r < VT_ROWS; r++) {
        const vt_cell_t *c = vt_view_row(&vt, r); if (!c) break;
        int ry = oy + r * 16;
        if (ry + 16 <= CY0 || ry >= CY1) continue;
        for (int i = 0; i < VT_COLS; i++) {
            if (c[i].bg != VT_BG) fillr(ox + i * 8, ry, 8, 16, col(c[i].bg));
            if (c[i].ch != ' ') { char g[2] = { (char)c[i].ch, 0 }; text(ox + i * 8, ry, g, col(c[i].fg), 1); }
        }
    }
    long row = vt.cy - vt_top(&vt);
    if (job == J_NONE && row >= 0 && row < VT_ROWS) {          /* the prompt and the line being edited sit on the (empty) cursor line */
        int pl, vs, vis; term_geom(&pl, &vs, &vis);
        char wp[100]; sh_winpath(wp, sizeof wp);
        int ry = oy + (int)row * 16, plen_path = (int)strlen(wp);
        text(ox, ry, wp, col(0xe0af68), 1);
        text(ox + plen_path * 8, ry, ">", col(0x9ece6a), 1);
        char b[SH_MAXLINE + 2]; int n = tlen - vs; if (n > vis) n = vis; if (n < 0) n = 0;
        memcpy(b, tin + vs, (size_t)n); b[n] = 0;
        text(ox + pl * 8, ry, b, col(0xffffff), 1);
        if (focus == A_TERM && ((ticks_ms() / 500) & 1)) {
            int cxp = pl + tpos - vs; if (cxp >= VT_COLS) cxp = VT_COLS - 1;
            fillr(ox + cxp * 8, ry + 13, 8, 2, col(0x7dcfff));
        }
    }
    int ty, thh; term_scrollbar(x, y, w, h, &ty, &thh);
    if (thh) {
        fillr(x + w - 8, y + 6, 3, h - 12, col(0x24283b));
        fillr(x + w - 8, ty, 3, thh, col(vt.scroll ? 0x7aa2f7 : 0x565f89));
        if (vt.scroll) { char b[24]; snprintf(b, sizeof b, "-%d lines", vt.scroll); text(x + w - 18 - textw(b, 1), y + 4, b, col(0x565f89), 1); }
    }
}
static void term_click(int lx, int ly, int w, int h) {         /* the scrollbar strip: above the thumb pages back, below pages forward */
    if (lx < w - 16) return;
    int ty, thh; term_scrollbar(0, 0, w, h, &ty, &thh);
    if (!thh) return;
    if (ly < ty) vt_scroll_by(&vt, VT_ROWS / 2); else if (ly > ty + thh) vt_scroll_by(&vt, -VT_ROWS / 2);
    term_dirty = 1;
}

/* ---------- Monitor ---------- */
static void mon_draw(int x, int y, int w, int h) {
    fillr(x, y, w, h, col(0x1a1b26));
    sysinfo_t s; sysinfo(&s);
    char b[96];
    unsigned long long up = (unsigned long long)(s.uptime_ms / 1000);
    snprintf(b, sizeof b, "Uptime %lum %lus   Procs %u   %s", up / 60, up % 60, s.nprocs, s.kernel); text(x + 12, y + 10, b, col(0xa9b1d6), 1);
    unsigned long long used = s.mem_total_kb - s.mem_free_kb;
    snprintf(b, sizeof b, "Memory  %lu / %lu MiB", used / 1024, s.mem_total_kb / 1024); text(x + 12, y + 36, b, col(0x7dcfff), 1);
    int bw = w - 24;
    rrect(x + 12, y + 58, bw, 14, col(0x24283b));
    int fillw = (int)(used * (unsigned long long)bw / (s.mem_total_kb ? s.mem_total_kb : 1)); if (fillw < 6) fillw = 6;
    rrect(x + 12, y + 58, fillw, 14, col(0x7aa2f7));
    text(x + 12, y + 86, "Processes (CPU share)", col(0xbb9af7), 1);
    psinfo_t p[12]; int n = 0; unsigned long long tot = 1;
    for (; n < 12 && ps_get(n, &p[n]) == 0; n++) tot += p[n].cpu_ticks;
    for (int i = 0; i < n; i++) {
        int ry = y + 108 + i * 22; if (ry + 18 > y + h) break;
        snprintf(b, sizeof b, "%2d %-9s", p[i].pid, p[i].name); text(x + 12, ry, b, col(0xc0caf5), 1);
        int ww = (int)(p[i].cpu_ticks * 200 / tot);
        rrect(x + 150, ry + 2, 200, 12, col(0x24283b));
        if (ww > 0) rrect(x + 150, ry + 2, ww < 4 ? 4 : ww, 12, col(0x9ece6a));
    }
}

/* ---------- Paint ---------- */
#define CW 360
#define CH 240
static uint32_t *canvas;
static int pcol = 6, plast_x = -1, plast_y;
static const uint32_t ppal[8] = { 0xffffff, 0xf7768e, 0xff9e64, 0xe0af68, 0x9ece6a, 0x7dcfff, 0x7aa2f7, 0xbb9af7 };
static void paint_clear(void) { for (int i = 0; i < CW * CH; i++) canvas[i] = col(0x16161e); }
static void paint_draw(int x, int y, int w, int h) {
    fillr(x, y, w, h, col(0x1a1b26));
    for (int i = 0; i < 8; i++) {
        rrect(x + 20 + i * 32, y + 8, 26, 26, col(ppal[i]));
        if (i == pcol) { fillr(x + 20 + i * 32, y + 36, 26, 2, col(0xffffff)); }
    }
    rrect(x + w - 76, y + 8, 56, 26, col(0x3b4261)); text(x + w - 68, y + 13, "Clear", col(0xffffff), 1);
    for (int j = 0; j < CH; j++) {
        int py = y + 44 + j, x0 = x + 20, x1 = x0 + CW;
        if (py < CY0 || py >= CY1) continue;
        if (x0 < CX0) x0 = CX0; if (x1 > CX1) x1 = CX1;
        if (x1 > x0) memcpy(back + py * W + x0, canvas + j * CW + (x0 - (x + 20)), (size_t)(x1 - x0) * 4);
    }
}
static void paint_dot(int cx, int cy) {
    for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) {
        int px = cx + i, py = cy + j;
        if (px >= 0 && py >= 0 && px < CW && py < CH) canvas[py * CW + px] = col(ppal[pcol]);
    }
}
static void paint_stroke(int cx, int cy, int press) {
    if (cx < 0 || cy < 0 || cx >= CW || cy >= CH) { plast_x = -1; return; }
    int ox = plast_x < 0 ? cx : plast_x, oy = plast_x < 0 ? cy : plast_y;
    damage(wins[A_PAINT].x + 20 + (ox < cx ? ox : cx) - 4, wins[A_PAINT].y + TITLE_H + 44 + (oy < cy ? oy : cy) - 4,
           (ox < cx ? cx - ox : ox - cx) + 10, (oy < cy ? cy - oy : oy - cy) + 10);
    if (press || plast_x < 0) { paint_dot(cx, cy); }
    else {
        int dx = cx - plast_x, dy = cy - plast_y, n = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
        for (int i = 0; i <= n; i++) paint_dot(plast_x + (n ? dx * i / n : 0), plast_y + (n ? dy * i / n : 0));
    }
    plast_x = cx; plast_y = cy;
}
static void paint_click(int lx, int ly, int w) {
    if (ly >= 8 && ly < 34) {
        for (int i = 0; i < 8; i++) if (lx >= 20 + i * 32 && lx < 46 + i * 32) pcol = i;
        if (lx >= w - 76 && lx < w - 20) paint_clear();
    }
    paint_stroke(lx - 20, ly - 44, 1);
}

/* ---------- Clock ---------- */
static rtc_t now;
static void clock_draw(int x, int y, int w, int h) {
    fillr(x, y, w, h, col(0x1a1b26));
    char b[32]; snprintf(b, sizeof b, "%02u:%02u:%02u", now.hour, now.min, now.sec);
    gtext(x + (w - textw(b, 4)) / 2, y + 22, b, 0x7dcfff, 0xbb9af7, 4);
    snprintf(b, sizeof b, "%04u-%02u-%02u", now.year, now.month, now.day);
    text(x + (w - textw(b, 2)) / 2, y + 96, b, col(0xa9b1d6), 2);
    text(x + (w - textw("LUMEN OS  NT prism 0.3", 1)) / 2, y + 136, "LUMEN OS  NT prism 0.3", col(0x565f89), 1);
}

/* ---------- window management ---------- */
static void app_draw(int a, int x, int y, int w, int h) {
    switch (a) {
    case A_FILES: files_draw(x, y, w, h); break;
    case A_TERM: term_draw(x, y, w, h); break;
    case A_MON: mon_draw(x, y, w, h); break;
    case A_PAINT: paint_draw(x, y, w, h); break;
    case A_CLOCK: clock_draw(x, y, w, h); break;
    }
}
static void open_app(int a) {
    static const int dim[NAPPS][4] = { {60, 60, 360, 320}, {110, 80, TW, TH}, {720, 70, 420, 300}, {280, 170, 400, 340}, {920, 440, 320, 190} };
    if (!wins[a].open) {
        wins[a].open = 1; wins[a].x = dim[a][0]; wins[a].y = dim[a][1]; wins[a].w = dim[a][2]; wins[a].h = dim[a][3];
        if (wins[a].x + wins[a].w > W) wins[a].x = W - wins[a].w - 10;
        if (wins[a].y + wins[a].h > H - DOCK_H) wins[a].y = H - DOCK_H - wins[a].h - 10;
        if (wins[a].x < 0) wins[a].x = 0; if (wins[a].y < 0) wins[a].y = 0;
        if (a == A_FILES) files_reload();
    }
    raise_win(a);
}
static void draw_window(int a, int focused) {
    win_t *w = &wins[a];
    shadowr(w->x + 8, w->y + 10, w->w, w->h);
    rrect(w->x - 1, w->y - 1, w->w + 2, w->h + 2, col(focused ? 0x7aa2f7 : 0x3b4261));
    rrect(w->x, w->y, w->w, w->h, col(0x1a1b26));
    fillr(w->x, w->y + 3, w->w, TITLE_H - 3, col(focused ? 0x292e42 : 0x1f2335));
    fillr(w->x + 3, w->y, w->w - 6, 3, col(focused ? 0x292e42 : 0x1f2335));
    text(w->x + 12, w->y + 6, titles[a], col(focused ? 0xffffff : 0x787c99), 1);
    rrect(w->x + w->w - 26, w->y + 6, 16, 16, col(0xf7768e));
    text(w->x + w->w - 22, w->y + 6, "x", col(0x1a1b26), 1);
    app_draw(a, w->x, w->y + TITLE_H, w->w, w->h - TITLE_H);
}
static void draw_dock(void) {
    dimr(0, H - DOCK_H, W, DOCK_H, col(0x0f0f14));
    fillr(0, H - DOCK_H, W, 1, col(0x3b4261));
    gtext(18, H - DOCK_H + 14, "LUMEN", 0x7dcfff, 0xbb9af7, 2);
    int x0 = W / 2 - NAPPS * 26;
    for (int i = 0; i < NAPPS; i++) {
        int x = x0 + i * 52, y = H - DOCK_H + 8;
        rrect(x, y, 40, 40, col(icol[i]));
        char l[2] = { letters[i], 0 }; text(x + 12, y + 4, l, col(0x15161e), 2);
        if (wins[i].open) fillr(x + 16, y + 43, 8, 3, col(0xffffff));
    }
    char b[8]; snprintf(b, sizeof b, "%02u:%02u", now.hour, now.min);
    text(W - 150, H - DOCK_H + 14, b, col(0xc0caf5), 2);
    rrect(W - 46, H - DOCK_H + 12, 32, 32, col(0xf7768e)); text(W - 38, H - DOCK_H + 20, "Q", col(0x15161e), 2);
}
static void composite_rect(int x, int y, int w, int h) {
    CX0 = x; CY0 = y; CX1 = x + w; CY1 = y + h;
    for (int j = y; j < y + h; j++) memcpy(back + j * W + x, wall + j * W + x, (size_t)w * 4);
    for (int i = 0; i < nz; i++) {
        win_t *k = &wins[zorder[i]];
        if (k->x + k->w + 14 <= x || k->x - 2 >= x + w || k->y + k->h + 16 <= y || k->y - 2 >= y + h) continue;
        draw_window(zorder[i], zorder[i] == focus);
    }
    if (y + h > H - DOCK_H) draw_dock();
    CX0 = 0; CY0 = 0; CX1 = W; CY1 = H;
}
static inline void flush_wc(void) { __asm__ volatile("sfence" ::: "memory"); }
static int use_gfx = 1;
static void present_buf(const uint32_t *src, int pitch_bytes, int x, int y, int w, int h) {
    if (use_gfx) {
        gfxpresent_t p; p.src = (uint64_t)(uintptr_t)src; p.pitch = (uint32_t)pitch_bytes; p._pad = 0; p.x = x; p.y = y; p.w = w; p.h = h;
        if (gfx_present(&p) == 0) return;
        use_gfx = 0;                      /* no display adapter / unsupported: fall back to the mapped framebuffer */
    }
    for (int j = 0; j < h; j++) memcpy(fb + (y + j) * FS + x, (const uint8_t *)src + (size_t)j * pitch_bytes, (size_t)w * 4);
    flush_wc();
}
static void blit_rect(int x, int y, int w, int h) { present_buf(back + y * W + x, W * 4, x, y, w, h); }

static const char *cur_art[19] = {
    "X           ", "XX          ", "X.X         ", "X..X        ", "X...X       ", "X....X      ", "X.....X     ", "X......X    ",
    "X.......X   ", "X........X  ", "X.....XXXXX ", "X..X..X     ", "X.X X..X    ", "XX  X..X    ", "X    X..X   ", "     X..X   ",
    "      X..X  ", "      X..X  ", "       XX   " };
static inline void flush_wc2(void) { __asm__ volatile("sfence" ::: "memory"); }
static uint32_t cbuf[19 * 12];
static void cursor_put(int x, int y, int draw) {      /* compose scene (+ cursor) for the 12x19 box and present it */
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + 12 > W ? W : x + 12, y1 = y + 19 > H ? H : y + 19;
    if (x1 <= x0 || y1 <= y0) return;
    uint32_t k = col(0x000000), wh = col(0xffffff);
    for (int py = y0; py < y1; py++)
        for (int px = x0; px < x1; px++) {
            uint32_t v = back[py * W + px];
            if (draw) { char c = cur_art[py - y][px - x]; if (c != ' ') v = c == 'X' ? k : wh; }
            cbuf[(py - y0) * 12 + (px - x0)] = v;
        }
    present_buf(cbuf, 12 * 4, x0, y0, x1 - x0, y1 - y0);
}
static void cursor_restore(int x, int y) { cursor_put(x, y, 0); }
static void cursor_draw(int x, int y) { cursor_put(x, y, 1); }

static void make_wallpaper(void) {
    int bx = W * 3 / 4, by = H * 3 / 10, br = H * 6 / 10, cx2 = W / 5, cy2 = H * 7 / 10, cr = H / 2;
    for (int y = 0; y < H; y++) {
        uint32_t base = lerp(0x16161e, 0x24283b, y, H);
        for (int x = 0; x < W; x++) {
            int dx = x - bx, dy = y - by, d = (dx * dx + dy * dy) / 64, R = br * br / 64;
            int dx2 = x - cx2, dy2 = y - cy2, d2 = (dx2 * dx2 + dy2 * dy2) / 64, R2 = cr * cr / 64;
            uint32_t c = base;
            if (d < R) c = lerp(c, 0x3d59a1, R - d, R * 2);
            if (d2 < R2) c = lerp(c, 0x6b3fa0, R2 - d2, R2 * 2);
            wall[y * W + x] = col(c);
        }
    }
}

int main(void) {
    if (!fb_open(&fi)) return 1;
    fb = (uint32_t *)fi.addr; W = (int)fi.width; H = (int)fi.height; FS = (int)(fi.pitch / 4);
    back = malloc((size_t)W * H * 4); wall = malloc((size_t)W * H * 4); canvas = malloc(CW * CH * 4);
    if (!back || !wall || !canvas) return 2;
    paint_clear();
    make_wallpaper();
    get_time(&now);
    vt_cell_t *vcells = malloc((size_t)VT_LINES * VT_COLS * sizeof(vt_cell_t));
    if (!vcells) return 2;
    vt_init(&vt, vcells);
    static const sh_io_t shio = { term_out, term_clear, 1, 1 };
    sh_init(&shio);
    { sysinfo_t si; sysinfo(&si);
      term_say("\x1b[38;2;125;207;255m%s\x1b[0m  Command Prompt - same shell as cmd.exe\n", si.kernel);
      term_say("\x1b[90mType help for commands. Ctrl+C stops a program, PgUp/PgDn scroll. Ctrl+T = this window, Ctrl+F = Files.\x1b[0m\n\n"); }
    open_app(A_CLOCK); open_app(A_MON); open_app(A_TERM);

    CX0 = 0; CY0 = 0; CX1 = W; CY1 = H;
    int prev_down = 0, drag = -1, dox = 0, doy = 0, cx = -100, cy = -100, quit = 0, blink_ph = 0;
    unsigned long long last_sec = 0;
    damage(0, 0, W, H);
    while (!quit) {
        if (job != J_NONE) {
            job_poll();
            if (job_gui) { sleep_ms(10); continue; }            /* a program owns the display and the keyboard: stay out of its way */
        }
        mouse_t m; mouse_get(&m);
        int down = m.buttons & 1, press = down && !prev_down, release = !down && prev_down;
        int moved = (m.x != cx || m.y != cy);

        if (press) {
            if (m.y >= H - DOCK_H) {
                int x0 = W / 2 - NAPPS * 26;
                for (int i = 0; i < NAPPS; i++) if (m.x >= x0 + i * 52 && m.x < x0 + i * 52 + 40 && m.y >= H - DOCK_H + 8 && m.y < H - DOCK_H + 48) { open_app(i); damage(0, H - DOCK_H, W, DOCK_H); }
                if (m.x >= W - 46 && m.x < W - 14) quit = 1;
            } else {
                for (int i = nz - 1; i >= 0; i--) {
                    int a = zorder[i]; win_t *w = &wins[a];
                    if (m.x < w->x || m.x >= w->x + w->w || m.y < w->y || m.y >= w->y + w->h) continue;
                    raise_win(a);
                    int lx = m.x - w->x, ly = m.y - w->y;
                    if (ly < TITLE_H) {
                        if (lx >= w->w - 28) close_win(a);
                        else { drag = a; dox = lx; doy = ly; }
                    } else {
                        ly -= TITLE_H;
                        if (a == A_FILES) { files_click(lx, ly); wdamage(a); }
                        else if (a == A_PAINT) { paint_click(lx, ly, w->w); wdamage(a); }
                        else if (a == A_TERM) term_click(lx, ly, w->w, w->h - TITLE_H);
                    }
                    break;
                }
            }
        }
        if (down && drag >= 0 && moved) {
            win_t *w = &wins[drag];
            wdamage(drag);
            w->x = m.x - dox; w->y = m.y - doy;
            if (w->y < 0) w->y = 0; if (w->y > H - DOCK_H - TITLE_H) w->y = H - DOCK_H - TITLE_H;
            if (w->x < -w->w + 80) w->x = -w->w + 80; if (w->x > W - 80) w->x = W - 80;
            wdamage(drag);
        } else if (down && drag < 0 && !press && focus == A_PAINT && moved) {
            win_t *w = &wins[A_PAINT];
            paint_stroke(m.x - (w->x + 20), m.y - (w->y + TITLE_H + 44), 0);
        }
        if (release) { drag = -1; plast_x = -1; }
        prev_down = down;

        for (int n = 0; n < 16; n++) {
            int k = pollkey(); if (k < 0) break;
            if (k == 17) quit = 1;
            else if (k == 20) open_app(A_TERM);                 /* Ctrl+T */
            else if (k == 6) open_app(A_FILES);                 /* Ctrl+F */
            else if (focus == A_TERM) term_key(k);
        }
        unsigned long long t = ticks_ms();
        if (t / 1000 != last_sec) {
            last_sec = t / 1000; get_time(&now);
            if (wins[A_CLOCK].open) wdamage(A_CLOCK);
            if (wins[A_MON].open) wdamage(A_MON);
            damage(W - 160, H - DOCK_H + 8, 160, 40);
        }
        { int ph = (int)((ticks_ms() / 500) & 1);                /* blinking cursor: repaint just its cell */
          if (ph != blink_ph) { blink_ph = ph; if (wins[A_TERM].open && focus == A_TERM && job == J_NONE) term_cursor_damage(); } }
        if (term_dirty) { term_dirty = 0; if (wins[A_TERM].open) wdamage(A_TERM); }

        if (ndr) {
            cursor_restore(cx, cy);
            for (int i = 0; i < ndr; i++) {
                int x = dr[i][0], y = dr[i][1], w = dr[i][2], h = dr[i][3];
                composite_rect(x, y, w, h); blit_rect(x, y, w, h);
            }
            ndr = 0;
            cursor_draw(m.x, m.y); flush_wc2(); cx = m.x; cy = m.y;
        } else if (moved) { cursor_restore(cx, cy); cursor_draw(m.x, m.y); flush_wc2(); cx = m.x; cy = m.y; }
        else sleep_ms(10);
    }
    return 0;
}