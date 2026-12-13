/* LUMEN Desktop: windowed GUI running entirely in ring 3 on top of the mapped framebuffer. */
#include "lumen.h"
#include "font.h"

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
static char fcwd[96] = "/Windows/System32";
static dirent_t fent[32];
static int fn;
static void files_reload(void) { fn = 0; dirent_t d; for (int i = 0; i < 32 && sys_readdir(fcwd, i, &d) == 0; i++) fent[fn++] = d; }
static void files_draw(int x, int y, int w, int h) {
    (void)h;
    fillr(x, y, w, h, col(0x1a1b26));
    char win_cwd[112]; int wp = 0; win_cwd[wp++] = 'C'; win_cwd[wp++] = ':';
    for (const char *q = fcwd; *q && wp < (int)sizeof win_cwd - 1; q++) win_cwd[wp++] = *q == '/' ? '\\\\' : *q;
    win_cwd[wp] = 0;
    text(x + 12, y + 8, win_cwd, col(0xe0af68), 1);
    fillr(x + 8, y + 28, w - 16, 1, col(0x3b4261));
    int row = 0;
    if (strcmp(fcwd, "/")) { text(x + 34, y + 34, "..", col(0x7aa2f7), 1); rrect(x + 14, y + 36, 12, 12, col(0x7aa2f7)); row = 1; }
    for (int i = 0; i < fn; i++, row++) {
        int ry = y + 34 + row * 20; if (ry + 16 > y + h) break;
        uint32_t c = fent[i].type == 2 ? 0x7aa2f7 : (fent[i].type == 3 ? 0x9ece6a : 0xa9b1d6);
        rrect(x + 14, ry + 2, 12, 12, col(c));
        text(x + 34, ry, fent[i].name, col(0xc0caf5), 1);
        if (fent[i].type != 2) { char b[24]; snprintf(b, sizeof b, "%lu B", fent[i].size); text(x + w - 16 - textw(b, 1), ry, b, col(0x565f89), 1); }
    }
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
    }
}

/* ---------- Terminal ---------- */
#define TCOLS 62
#define TROWS 16
static char tl[TROWS][TCOLS + 1];
static int tn;
static char tin[56];
static int tin_len;
static char tcwd[96] = "/Windows/System32";
static void tpush(const char *s, int len) {
    if (tn == TROWS) { memmove(tl[0], tl[1], (TROWS - 1) * (TCOLS + 1)); tn = TROWS - 1; }
    int l = len > TCOLS ? TCOLS : len; memcpy(tl[tn], s, (size_t)l); tl[tn][l] = 0; tn++;
}
static void tp(const char *fmt, ...) {
    char b[512]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    char *s = b;
    for (;;) {
        char *e = s; while (*e && *e != '\n') e++;
        int len = (int)(e - s);
        do { int c = len > TCOLS ? TCOLS : len; tpush(s, c); s += c; len -= c; } while (len > 0);
        if (!*e) break; s = e + 1; if (!*s) break;
    }
}
static void open_app(int a);
static void term_exec(char *c) {
    tp("> %s", c);
    while (*c == ' ') c++;
    char *arg = c; while (*arg && *arg != ' ') arg++;
    char cmd[16]; int cl = (int)(arg - c); if (cl > 15) cl = 15; memcpy(cmd, c, (size_t)cl); cmd[cl] = 0;
    while (*arg == ' ') arg++;
    if (!*cmd) return;
    if (!strcmp(cmd, "help")) tp("help clear echo date uptime mem ps ls cat cd pwd ver about open <app>\napps: files terminal monitor paint clock");
    else if (!strcmp(cmd, "clear")) tn = 0;
    else if (!strcmp(cmd, "echo")) tp("%s", arg);
    else if (!strcmp(cmd, "date")) { rtc_t t; get_time(&t); tp("%04u-%02u-%02u %02u:%02u:%02u", t.year, t.month, t.day, t.hour, t.min, t.sec); }
    else if (!strcmp(cmd, "uptime")) { unsigned long long s = ticks_ms() / 1000; tp("up %lum %lus", s / 60, s % 60); }
    else if (!strcmp(cmd, "mem")) { sysinfo_t s; sysinfo(&s); tp("total %lu MiB  used %lu MiB  free %lu MiB", s.mem_total_kb / 1024, (s.mem_total_kb - s.mem_free_kb) / 1024, s.mem_free_kb / 1024); }
    else if (!strcmp(cmd, "ver")) { sysinfo_t s; sysinfo(&s); tp("%s", s.kernel); }
    else if (!strcmp(cmd, "about")) tp("LUMEN Desktop - runs in ring 3 via SYSCALL,\nsoftware-composited on the mapped framebuffer.");
    else if (!strcmp(cmd, "pwd")) tp("%s", tcwd);
    else if (!strcmp(cmd, "ps")) { psinfo_t p; for (int i = 0; ps_get(i, &p) == 0; i++) tp("%3d  %-10s ticks=%lu", p.pid, p.name, p.cpu_ticks); }
    else if (!strcmp(cmd, "ls")) {
        char t[200], p[96]; snprintf(t, sizeof t, "%s/%s", tcwd, arg); path_norm(t, p);
        dirent_t d; for (int i = 0; sys_readdir(p, i, &d) == 0; i++) tp("%s%s", d.name, d.type == 2 ? "/" : "");
    }
    else if (!strcmp(cmd, "cd")) {
        char t[200], p[96]; snprintf(t, sizeof t, "%s/%s", *arg == '/' ? "" : tcwd, arg); path_norm(t, p);
        dirent_t d; if (sys_stat(p, &d) || d.type != 2) tp("cd: not a directory"); else memcpy(tcwd, p, strlen(p) + 1);
    }
    else if (!strcmp(cmd, "cat")) {
        char t[200], p[96]; snprintf(t, sizeof t, "%s/%s", *arg == '/' ? "" : tcwd, arg); path_norm(t, p);
        int fd = sys_open(p, O_READ);
        if (fd < 0) { tp("cat: cannot open"); return; }
        static char buf[1024]; long long n = sys_read(fd, buf, sizeof buf - 1); sys_close(fd);
        if (n > 0) { buf[n] = 0; tp("%s", buf); }
    }
    else if (!strcmp(cmd, "open")) {
        int a = -1;
        if (!strcmp(arg, "files")) a = A_FILES; else if (!strcmp(arg, "terminal")) a = A_TERM; else if (!strcmp(arg, "monitor")) a = A_MON;
        else if (!strcmp(arg, "paint")) a = A_PAINT; else if (!strcmp(arg, "clock")) a = A_CLOCK;
        if (a < 0) tp("open: unknown app"); else open_app(a);
    }
    else tp("%s: command not found", cmd);
}
static void term_key(int k) {
    if (k == '\n') { char l[56]; memcpy(l, tin, (size_t)tin_len); l[tin_len] = 0; tin_len = 0; term_exec(l); }
    else if (k == '\b') { if (tin_len) tin_len--; }
    else if (k >= 32 && k < 127 && tin_len < 52) tin[tin_len++] = (char)k;
}
static void term_draw(int x, int y, int w, int h) {
    fillr(x, y, w, h, col(0x16161e));
    for (int i = 0; i < tn; i++) text(x + 10, y + 8 + i * 16, tl[i], col(0xc0caf5), 1);
    int iy = y + 8 + (tn < TROWS ? tn : TROWS) * 16;
    char prompt[120]; int pp = 0; prompt[pp++] = 'C'; prompt[pp++] = ':';
    for (const char *q = tcwd; *q && pp < (int)sizeof prompt - 4; q++) prompt[pp++] = *q == '/' ? '\\\\' : *q;
    prompt[pp++] = '>'; prompt[pp++] = ' '; prompt[pp] = 0;
    text(x + 10, iy, prompt, col(0x9ece6a), 1);
    char b[60]; memcpy(b, tin, (size_t)tin_len); b[tin_len] = 0;
    text(x + 10 + textw(prompt, 1), iy, b, col(0xffffff), 1);
    if ((ticks_ms() / 500) & 1) fillr(x + 10 + textw(prompt, 1) + tin_len * 8, iy + 13, 8, 2, col(0x7dcfff));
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
    static const int dim[NAPPS][4] = { {60, 60, 360, 320}, {150, 100, 540, 330}, {720, 70, 420, 300}, {280, 170, 400, 340}, {920, 440, 320, 190} };
    if (!wins[a].open) {
        wins[a].open = 1; wins[a].x = dim[a][0]; wins[a].y = dim[a][1]; wins[a].w = dim[a][2]; wins[a].h = dim[a][3];
        if (wins[a].x + wins[a].w > W) wins[a].x = W - wins[a].w - 10;
        if (wins[a].y + wins[a].h > H - DOCK_H) wins[a].y = H - DOCK_H - wins[a].h - 10;
        if (wins[a].x < 0) wins[a].x = 0; if (wins[a].y < 0) wins[a].y = 0;
        if (a == A_FILES) files_reload();
        if (a == A_TERM && !tn) { tp("LUMEN Command Prompt - C:\\Windows\\System32"); tp("Type help for commands."); }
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
    open_app(A_CLOCK); open_app(A_MON); open_app(A_TERM);

    CX0 = 0; CY0 = 0; CX1 = W; CY1 = H;
    int prev_down = 0, drag = -1, dox = 0, doy = 0, cx = -100, cy = -100, quit = 0;
    unsigned long long last_sec = 0;
    damage(0, 0, W, H);
    while (!quit) {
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
            else if (focus == A_TERM) { term_key(k); wdamage(A_TERM); }
        }
        unsigned long long t = ticks_ms();
        if (t / 1000 != last_sec) {
            last_sec = t / 1000; get_time(&now);
            if (wins[A_CLOCK].open) wdamage(A_CLOCK);
            if (wins[A_MON].open) wdamage(A_MON);
            damage(W - 160, H - DOCK_H + 8, 160, 40);
        }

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
