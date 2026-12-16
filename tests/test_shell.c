/* Host test (plain gcc, no kernel, no QEMU): the REAL user/shcore.c and user/vt.h against a mocked RAM filesystem and
 * mocked system calls. Build/run: sh tests/run.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include "../user/shcore.c"
#include "../user/vt.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* ---------------- mocked system layer ---------------- */
typedef struct { char path[96]; int type; char data[1024]; size_t len; } mfile_t;
static mfile_t mf[64]; static int nmf;
static struct { int used, node, pos, flags; } mfd[16];
static mfile_t *mfind(const char *p) { for (int i = 0; i < nmf; i++) if (!strcasecmp(mf[i].path, p)) return &mf[i]; return 0; }   /* the RAM fs is case-insensitive */
static mfile_t *madd(const char *p, int type, const char *data) {
    mfile_t *f = &mf[nmf++]; memset(f, 0, sizeof *f); snprintf(f->path, sizeof f->path, "%s", p); f->type = type;
    if (data) { f->len = strlen(data); memcpy(f->data, data, f->len); } return f;
}
int path_norm(const char *in, char *out) {
    char comp[16][48]; int nc = 0; const char *p = in;
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') p += 2;
    while (*p) {
        while (*p == '/' || *p == '\\') p++;
        if (!*p) break;
        char c[48]; int l = 0;
        while (*p && *p != '/' && *p != '\\') { if (l < 47) c[l++] = *p; p++; }
        c[l] = 0;
        if (!strcmp(c, ".")) continue;
        if (!strcmp(c, "..")) { if (nc) nc--; continue; }
        memcpy(comp[nc++], c, (size_t)l + 1);
    }
    int o = 0; if (!nc) { out[0] = '/'; out[1] = 0; return 0; }
    for (int i = 0; i < nc; i++) { int l = (int)strlen(comp[i]); out[o++] = '/'; memcpy(out + o, comp[i], (size_t)l); o += l; }
    out[o] = 0; return 0;
}
int sys_open(const char *p, int fl) {
    char n[96]; path_norm(p, n); mfile_t *f = mfind(n);
    if (!f && (fl & O_CREATE)) f = madd(n, 1, 0);
    if (!f || f->type == 2) return -1;
    if (fl & O_TRUNC) f->len = 0;
    for (int i = 0; i < 16; i++) if (!mfd[i].used) { mfd[i].used = 1; mfd[i].node = (int)(f - mf); mfd[i].pos = 0; mfd[i].flags = fl; return i; }
    return -1;
}
long long sys_read(int fd, void *b, long long n) {
    mfile_t *f = &mf[mfd[fd].node]; long long r = (long long)f->len - mfd[fd].pos; if (r > n) r = n; if (r < 0) r = 0;
    memcpy(b, f->data + mfd[fd].pos, (size_t)r); mfd[fd].pos += (int)r; return r;
}
long long sys_fwrite(int fd, const void *b, long long n) {
    mfile_t *f = &mf[mfd[fd].node]; memcpy(f->data + f->len, b, (size_t)n); f->len += (size_t)n; return n;
}
int sys_close(int fd) { mfd[fd].used = 0; return 0; }
int sys_unlink(const char *p) { char n[96]; path_norm(p, n); mfile_t *f = mfind(n); if (!f) return -1; f->path[0] = 0; return 0; }
int sys_mkdir(const char *p) { char n[96]; path_norm(p, n); if (mfind(n)) return -1; madd(n, 2, 0); return 0; }
int sys_stat(const char *p, dirent_t *d) {
    char n[96]; path_norm(p, n);
    if (!strcmp(n, "/")) { memset(d, 0, sizeof *d); d->type = 2; return 0; }
    mfile_t *f = mfind(n); if (!f) return -1; memset(d, 0, sizeof *d); d->type = (uint32_t)f->type; d->size = f->len; return 0;
}
int sys_readdir(const char *p, int idx, dirent_t *d) {
    char n[96]; path_norm(p, n); size_t pl = strlen(n); int k = 0;
    for (int i = 0; i < nmf; i++) {
        const char *q = mf[i].path; if (!*q) continue;
        if (strncmp(q, n, pl) || (pl > 1 && q[pl] != '/') || !q[pl + (pl > 1)]) continue;
        const char *nm = q + pl + (pl > 1); if (strchr(nm, '/')) continue;
        if (k++ == idx) { memset(d, 0, sizeof *d); snprintf(d->name, sizeof d->name, "%s", nm); d->type = (uint32_t)mf[i].type; d->size = mf[i].len; return 0; }
    }
    return -1;
}
static char last_spawn[300]; static int spawn_ret = 7, killed_pid = -1, kill_ret = 0;
int spawn(const char *c) { snprintf(last_spawn, sizeof last_spawn, "%s", c); return spawn_ret; }
int kill_pid(int pid, int code) { (void)code; killed_pid = pid; return kill_ret; }
int getpid(void) { return 9; }
int ps_get(int i, psinfo_t *p) {
    static const char *nm[] = { "idle", "smss.exe", "explorer.exe", "hello.exe" };
    if (i >= 4) return -1; memset(p, 0, sizeof *p); p->pid = i; snprintf(p->name, sizeof p->name, "%s", nm[i]); return 0;
}
int sysinfo(sysinfo_t *s) { memset(s, 0, sizeof *s); s->mem_total_kb = 2048 * 1024; s->mem_free_kb = 1024 * 1024; snprintf(s->kernel, sizeof s->kernel, "LUMEN NT prism 0.3"); return 0; }
unsigned long long ticks_ms(void) { return 61000; }
int get_time(rtc_t *t) { memset(t, 0, sizeof *t); t->year = 2026; t->month = 12; t->day = 16; return 0; }
void reboot(void) { exit(99); }
void shutdown(void) { exit(98); }

/* ---------------- sink ---------------- */
static char outb[8192]; static int outn, cleared;
static void sink(const char *s, long long n) { memcpy(outb + outn, s, (size_t)n); outn += (int)n; outb[outn] = 0; }
static void clr(void) { cleared++; }
static void reset_out(void) { outn = 0; outb[0] = 0; }
static int run(const char *line, int *arg) { reset_out(); int a = 0; int r = sh_exec(line, &arg ? arg : &a); return r; }
static int has(const char *s) { return strstr(outb, s) != 0; }

int main(void) {
    madd("/Windows", 2, 0); madd("/Windows/System32", 2, 0);
    madd("/Windows/System32/hello.exe", 3, "MZ"); madd("/Windows/System32/readme.txt", 3, "hi there\n");
    madd("/tmp", 2, 0); madd("/tmp/tool.exe", 1, "MZ");
    sh_io_t io = { sink, clr, 0, 0 }; sh_init(&io);
    int arg = 0, r;

    printf("shell core\n");
    r = run("echo hello world", &arg); CHECK(r == SH_DONE && !strcmp(outb, "hello world\n"));
    r = run("   ", &arg); CHECK(r == SH_DONE && outn == 0);
    r = run("ECHO Case", &arg); CHECK(!strcmp(outb, "Case\n"));
    run("pwd", &arg); CHECK(!strcmp(outb, "C:\\Windows\\System32\n"));
    run("cd..", &arg); run("pwd", &arg); CHECK(!strcmp(outb, "C:\\Windows\n"));
    run("cd \\", &arg); run("pwd", &arg); CHECK(!strcmp(outb, "C:\\\n"));
    run("cd Windows\\System32", &arg); run("pwd", &arg); CHECK(!strcmp(outb, "C:\\Windows\\System32\n"));
    run("cd nonexistent", &arg); CHECK(has("not a directory"));
    run("dir", &arg); CHECK(has("hello.exe") && has("File(s)"));
    run("ls", &arg); CHECK(has("hello.exe") && has("bytes"));
    run("cls", &arg); CHECK(cleared == 1);
    run("c:", &arg); CHECK(outn == 0);

    /* redirection and file commands */
    run("echo data > /tmp/out.txt", &arg); CHECK(outn == 0);
    run("type /tmp/out.txt", &arg); CHECK(!strcmp(outb, "data\n"));
    run("echo more >> /tmp/out.txt", &arg); run("cat /tmp/out.txt", &arg); CHECK(!strcmp(outb, "data\nmore\n"));
    run("copy /tmp/out.txt /tmp/b.txt", &arg); run("cat /tmp/b.txt", &arg); CHECK(!strcmp(outb, "data\nmore\n"));
    run("ren /tmp/b.txt /tmp/c.txt", &arg); run("cat /tmp/b.txt", &arg); CHECK(has("cannot open"));
    run("cat /tmp/c.txt", &arg); CHECK(!strcmp(outb, "data\nmore\n"));
    run("del /tmp/c.txt", &arg); run("cat /tmp/c.txt", &arg); CHECK(has("cannot open"));
    run("mkdir /tmp/sub", &arg); run("cd /tmp/sub", &arg); run("pwd", &arg); CHECK(!strcmp(outb, "C:\\tmp\\sub\n"));
    run("echo x >", &arg); CHECK(has("syntax"));

    /* programs */
    run("cd /Windows/System32", &arg);
    r = run("hello crash now", &arg); CHECK(r == SH_SPAWNED && arg == 7 && !strcmp(last_spawn, "/Windows/System32/hello.exe crash now"));
    r = run("Hello", &arg); CHECK(r == SH_SPAWNED && !strcasecmp(last_spawn, "/Windows/System32/hello.exe"));
    run("cd /tmp", &arg); r = run("tool -v", &arg); CHECK(r == SH_SPAWNED && !strcmp(last_spawn, "/tmp/tool.exe -v"));
    run("cd /Windows/System32", &arg);
    r = run("setup.exe -s", &arg); CHECK(r == SH_SPAWNED && !strcmp(last_spawn, "setup.exe -s"));   /* kernel finds it in System32 */
    spawn_ret = -1; r = run("nosuch", &arg); CHECK(r == SH_DONE && has("nosuch: command not found"));
    spawn_ret = -2; r = run("hello", &arg); CHECK(has("not a valid executable"));
    spawn_ret = -6; r = run("setup", &arg); CHECK(has("SysWOW64"));
    spawn_ret = 7;
    r = run("desk", &arg); CHECK(r == SH_SPAWNED && !strcmp(last_spawn, "explorer"));
    r = run("sysinfo", &arg); CHECK(r == SH_SPAWNED && !strcmp(last_spawn, "systeminfo"));

    /* redirect + spawned program: console frontends drop the redirect, capture frontends keep it until sh_finish() */
    r = run("hello > /tmp/p.txt", &arg); CHECK(r == SH_SPAWNED && rfd < 0);
    io.capture = 1; sh_init(&io);
    r = run("hello > /tmp/p.txt", &arg); CHECK(r == SH_SPAWNED && rfd >= 0);
    sh_emit("from program\n", 13); sh_finish(); run("cat /tmp/p.txt", &arg); CHECK(!strcmp(outb, "from program\n"));
    io.capture = 0; sh_init(&io);

    /* sleep, exit, taskkill, stubs */
    r = run("sleep 2", &arg); CHECK(r == SH_SLEEP && arg == 2000);
    r = run("sleep abc", &arg); CHECK(r == SH_DONE && has("usage"));
    r = run("exit 3", &arg); CHECK(r == SH_EXIT && arg == 3);
    killed_pid = -1; r = run("taskkill 5", &arg); CHECK(killed_pid == 5 && has("SUCCESS"));
    killed_pid = -1; run("taskkill /f /im hello", &arg); CHECK(killed_pid == 3);
    kill_ret = -1; run("taskkill 9", &arg); CHECK(has("ERROR")); kill_ret = 0;
    run("taskkill nosuchproc", &arg); CHECK(has("nosuchproc"));
    run("ping 1.1.1.1", &arg); CHECK(has("stub"));
    run("tree", &arg); CHECK(has("not implemented yet"));
    run("help", &arg); CHECK(has("Built-in commands") && !has("Ctrl+C stops"));
    run("mem", &arg); CHECK(has("total 2048 MiB"));
    run("ps", &arg); CHECK(has("explorer.exe"));
    run("date", &arg); CHECK(has("2026-12-16"));
    run("time", &arg); CHECK(has("2026-12-16"));

    /* desktop mode */
    io.desktop = 1; sh_init(&io);
    r = run("explorer", &arg); CHECK(r == SH_DONE && has("already running"));
    r = run("cmd.exe", &arg); CHECK(r == SH_DONE && has("already is the Command Prompt"));
    run("help", &arg); CHECK(has("Ctrl+C stops"));
    io.desktop = 0; sh_init(&io);

    /* terminal emulator */
    printf("terminal\n");
    static vt_cell_t cells[VT_LINES * VT_COLS]; vt_t t; vt_init(&t, cells);
#define W(str) vt_write(&t, str, (long long)strlen(str))
    W("ab\r\ncd");
    CHECK(vt_line(&t, 0)[0].ch == 'a' && vt_line(&t, 0)[1].ch == 'b' && vt_line(&t, 1)[0].ch == 'c' && t.cy == 1 && t.cx == 2);
    const char *sg = "\x1b[38;2;10;20;30mX\x1b[0mY\x1b[91mZ\x1b[1;38;2;1;2;3mW\x1b[0m";
    W("\n"); vt_write(&t, sg, (long long)strlen(sg));
    vt_cell_t *l = vt_line(&t, 2);
    CHECK(l[0].fg == 0x0a141e && l[1].fg == VT_FG && l[2].fg == vt_pal[9] && l[3].fg == 0x010203 && l[3].ch == 'W');
    W("\n\x1b[44m  \x1b[0m"); l = vt_line(&t, 3);
    CHECK(l[0].bg == vt_pal[4] && l[1].bg == vt_pal[4]);
    W("\nabcdef\r\x1b[3C\x1b[K"); l = vt_line(&t, 4);
    CHECK(l[2].ch == 'c' && l[3].ch == ' ' && l[5].ch == ' ');
    W("\n"); for (int i = 0; i < VT_COLS + 5; i++) vt_putc(&t, 'x');
    CHECK(t.cy == 6 && t.cx == 5 && vt_line(&t, 5)[VT_COLS - 1].ch == 'x');
    W("\x1b[?25l\x1b[5;5r tail"); CHECK(vt_line(&t, 6)[5].ch == ' ' && vt_line(&t, 6)[6].ch == 't' && t.esc == 0);   /* unknown CSI sequences are swallowed */
    vt_ensure_bol(&t); CHECK(t.cx == 0);
    for (int i = 0; i < 100; i++) { char b[16]; int n = snprintf(b, sizeof b, "line%d\n", i); vt_write(&t, b, n); }
    CHECK(vt_max_scroll(&t) > 0 && t.scroll == 0);
    const vt_cell_t *bot = vt_view_row(&t, VT_ROWS - 1); CHECK(bot && bot[0].ch == ' ');       /* cursor line is empty */
    bot = vt_view_row(&t, VT_ROWS - 2); CHECK(bot[0].ch == 'l' && bot[4].ch == '9' && bot[5].ch == '9');
    vt_scroll_by(&t, 5); bot = vt_view_row(&t, VT_ROWS - 2); CHECK(bot[4].ch == '9' && bot[5].ch == '4');
    vt_scroll_by(&t, 100000); CHECK(t.scroll == vt_max_scroll(&t)); vt_scroll_by(&t, -100000); CHECK(t.scroll == 0);
    for (int i = 0; i < 2000; i++) W("scrolling output\n");                       /* ring wraps without breaking */
    CHECK(vt_max_scroll(&t) == VT_LINES - VT_ROWS);
    W("\x1b[2J"); CHECK(t.cy == 0 && vt_line(&t, 0)[0].ch == ' ');

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
