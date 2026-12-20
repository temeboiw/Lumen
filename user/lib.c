#include "lumen.h"

/* PE entry point (Windows-style mainCRTStartup): argc/argv are on the stack, set up by the kernel's process loader */
__asm__(".text\n.global mainCRTStartup\nmainCRTStartup:\n"
        "mov (%rsp), %rcx\n lea 8(%rsp), %rdx\n and $-16, %rsp\n sub $32, %rsp\n call main\n mov %eax, %ecx\n call exit\n");

long long lumen_syscall(long long n, long long a, long long b, long long c) {
    long long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return r;
}
void exit(int code) { lumen_syscall(SYS_EXIT, code, 0, 0); for (;;) ; }
long long write(const void *buf, long long len) { return lumen_syscall(SYS_WRITE, (long long)buf, len, 0); }
int readkey(void) { return (int)lumen_syscall(SYS_READKEY, 0, 0, 0); }
int pollkey(void) { return (int)lumen_syscall(SYS_POLLKEY, 0, 0, 0); }
void sleep_ms(unsigned ms) { lumen_syscall(SYS_SLEEP, ms, 0, 0); }
unsigned long long ticks_ms(void) { return (unsigned long long)lumen_syscall(SYS_TICKS, 0, 0, 0); }
int spawn(const char *c) { return (int)lumen_syscall(SYS_SPAWN, (long long)c, 0, 0); }
int wait_pid(int pid) { return (int)lumen_syscall(SYS_WAIT, pid, 0, 0); }
int getpid(void) { return (int)lumen_syscall(SYS_GETPID, 0, 0, 0); }
int fs_list(int i, char *n, uint64_t *s) { return (int)lumen_syscall(SYS_FS_LIST, i, (long long)n, (long long)s); }
long long fs_read(const char *n, void *b, long long m) { return lumen_syscall(SYS_FS_READ, (long long)n, (long long)b, m); }
uint32_t *fb_open(fbinfo_t *fi) { return lumen_syscall(SYS_MAPFB, (long long)fi, 0, 0) ? 0 : (uint32_t *)fi->addr; }
int sysinfo(sysinfo_t *si) { return (int)lumen_syscall(SYS_SYSINFO, (long long)si, 0, 0); }
void clear_screen(void) { lumen_syscall(SYS_CLEAR, 0, 0, 0); }
int ps_get(int i, psinfo_t *p) { return (int)lumen_syscall(SYS_PS, i, (long long)p, 0); }
void reboot(void) { lumen_syscall(SYS_REBOOT, 0, 0, 0); for (;;) ; }
void shutdown(void) { lumen_syscall(SYS_SHUTDOWN, 0, 0, 0); for (;;) ; }
int get_time(rtc_t *t) { return (int)lumen_syscall(SYS_GETTIME, (long long)t, 0, 0); }

void *memcpy(void *d, const void *s, size_t n) { void *r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) :: "memory"); return r; }
void *memset(void *d, int c, size_t n) { void *r = d; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory"); return r; }
void *memmove(void *d, const void *s, size_t n) {
    uint8_t *a = d; const uint8_t *b = s;
    if (a < b) while (n--) *a++ = *b++; else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
int memcmp(const void *a, const void *b, size_t n) { const uint8_t *x = a, *y = b; while (n--) { if (*x != *y) return *x - *y; x++; y++; } return 0; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (uint8_t)*a - (uint8_t)*b; }
int strncmp(const char *a, const char *b, size_t n) { while (n && *a && *a == *b) { a++; b++; n--; } return n ? (uint8_t)*a - (uint8_t)*b : 0; }
int atoi(const char *s) { int v = 0, neg = 0; if (*s == '-') { neg = 1; s++; } while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return neg ? -v : v; }

static char *put_num(char *end, uint64_t v, unsigned base) {
    *--end = 0;
    if (!v) *--end = '0';
    while (v) { *--end = "0123456789abcdef"[v % base]; v /= base; }
    return end;
}
int vsnprintf(char *buf, size_t n, const char *f, va_list ap) {
    size_t o = 0;
#define PUT(c) do { if (o + 1 < n) buf[o] = (c); o++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        int left = 0, zero = 0, width = 0, lng = 0;
        for (;; f++) { if (*f == '-') left = 1; else if (*f == '0') zero = 1; else break; }
        while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        while (*f == 'l' || *f == 'z') { lng++; f++; }
        char tmp[24]; const char *s = tmp; int neg = 0;
        switch (*f) {
        case 'd': case 'i': { int64_t v = lng ? va_arg(ap, int64_t) : va_arg(ap, int);
            uint64_t u = v < 0 ? (neg = 1, -(uint64_t)v) : (uint64_t)v; s = put_num(tmp + sizeof tmp, u, 10); break; }
        case 'u': s = put_num(tmp + sizeof tmp, lng ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 10); break;
        case 'x': s = put_num(tmp + sizeof tmp, lng ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 16); break;
        case 'c': tmp[0] = (char)va_arg(ap, int); tmp[1] = 0; break;
        case 's': s = va_arg(ap, const char *); if (!s) s = "(null)"; break;
        case '%': PUT('%'); continue;
        default: PUT('%'); PUT(*f); continue;
        }
        int len = (int)strlen(s) + neg;
        if (!left) for (int i = len; i < width; i++) { if (zero && neg) { PUT('-'); neg = 0; len--; } PUT(zero ? '0' : ' '); }
        if (neg) PUT('-');
        for (; *s; s++) PUT(*s);
        if (left) for (int i = len; i < width; i++) PUT(' ');
    }
    if (n) buf[o < n ? o : n - 1] = 0;
    return (int)o;
#undef PUT
}
int snprintf(char *b, size_t n, const char *f, ...) { va_list ap; va_start(ap, f); int r = vsnprintf(b, n, f, ap); va_end(ap); return r; }
int printf(const char *f, ...) {
    char buf[1024]; va_list ap; va_start(ap, f);
    int n = vsnprintf(buf, sizeof buf, f, ap); va_end(ap);
    if (n >= (int)sizeof buf) n = sizeof buf - 1;
    out_write(buf, n); return n;
}
void puts_(const char *s) { out_write(s, (long long)strlen(s)); }

/* ---- files, heap, mouse ---- */
int sys_open(const char *p, int f) { return (int)lumen_syscall(SYS_OPEN, (long long)p, f, 0); }
long long sys_read(int fd, void *b, long long n) { return lumen_syscall(SYS_READ, fd, (long long)b, n); }
long long sys_fwrite(int fd, const void *b, long long n) { return lumen_syscall(SYS_FWRITE, fd, (long long)b, n); }
int sys_close(int fd) { return (int)lumen_syscall(SYS_CLOSE, fd, 0, 0); }
int sys_unlink(const char *p) { return (int)lumen_syscall(SYS_UNLINK, (long long)p, 0, 0); }
int sys_mkdir(const char *p) { return (int)lumen_syscall(SYS_MKDIR, (long long)p, 0, 0); }
int sys_readdir(const char *p, int i, dirent_t *d) { return (int)lumen_syscall(SYS_READDIR, (long long)p, i, (long long)d); }
int sys_stat(const char *p, dirent_t *d) { return (int)lumen_syscall(SYS_STAT, (long long)p, (long long)d, 0); }
int sys_ntfs_index_test(void) { return (int)lumen_syscall(SYS_NTFS_INDEX_TEST, 0, 0, 0); }
int mouse_get(mouse_t *m) { return (int)lumen_syscall(SYS_MOUSE, (long long)m, 0, 0); }
void *sbrk(long long n) { long long r = lumen_syscall(SYS_SBRK, n, 0, 0); return r == -1 ? (void *)-1 : (void *)r; }

static int g_out_fd = -1;
void set_stdout(int fd) { g_out_fd = fd; }
long long out_write(const void *b, long long n) { return g_out_fd >= 0 ? sys_fwrite(g_out_fd, b, n) : write(b, n); }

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
        if (nc >= 16) return -1;
        memcpy(comp[nc++], c, (size_t)l + 1);
    }
    int o = 0;
    if (!nc) { out[0] = '/'; out[1] = 0; return 0; }
    for (int i = 0; i < nc; i++) {
        int l = (int)strlen(comp[i]);
        if (o + 1 + l >= 95) return -1;
        out[o++] = '/'; memcpy(out + o, comp[i], (size_t)l); o += l;
    }
    out[o] = 0;
    return 0;
}

/* first-fit allocator on top of sbrk */
typedef struct blk { size_t size; int free; struct blk *next; } blk_t;
static blk_t *heap_head, *heap_tail;
void *malloc(size_t n) {
    n = (n + 15) & ~15ULL;
    if (!n) n = 16;
    for (blk_t *b = heap_head; b; b = b->next)
        if (b->free && b->size >= n) {
            if (b->size >= n + sizeof(blk_t) + 32) {
                blk_t *s = (blk_t *)((uint8_t *)(b + 1) + n);
                s->size = b->size - n - sizeof(blk_t); s->free = 1; s->next = b->next;
                b->size = n; b->next = s; if (heap_tail == b) heap_tail = s;
            }
            b->free = 0; return b + 1;
        }
    size_t need = n + sizeof(blk_t);
    size_t grow = (need + 4095) & ~4095ULL;
    blk_t *b = sbrk((long long)grow);
    if (b == (void *)-1) return 0;
    b->size = grow - sizeof(blk_t); b->free = 0; b->next = 0;
    if (heap_tail) heap_tail->next = b; else heap_head = b;
    heap_tail = b;
    if (b->size >= n + sizeof(blk_t) + 32) {
        blk_t *s = (blk_t *)((uint8_t *)(b + 1) + n);
        s->size = b->size - n - sizeof(blk_t); s->free = 1; s->next = 0;
        b->size = n; b->next = s; heap_tail = s;
    }
    return b + 1;
}
void free(void *p) {
    if (!p) return;
    blk_t *b = (blk_t *)p - 1; b->free = 1;
    while (b->next && b->next->free && (uint8_t *)(b + 1) + b->size == (uint8_t *)b->next) {
        if (heap_tail == b->next) heap_tail = b;
        b->size += sizeof(blk_t) + b->next->size; b->next = b->next->next;
    }
}
void *calloc(size_t n, size_t s) { void *p = malloc(n * s); if (p) memset(p, 0, n * s); return p; }
void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    blk_t *b = (blk_t *)p - 1;
    if (b->size >= n) return p;
    void *q = malloc(n);
    if (q) { memcpy(q, p, b->size); free(p); }
    return q;
}

int pci_info(int idx, pci_info_t *p) { return (int)lumen_syscall(SYS_PCIINFO, idx, (long long)p, 0); }

int gfx_info(int idx, gfxinfo_t *g) { return (int)lumen_syscall(SYS_GFXINFO, idx, (long long)g, 0); }
int gfx_present(const gfxpresent_t *p) { return (int)lumen_syscall(SYS_GFXPRESENT, (long long)p, 0, 0); }

int gfx_mode(gfxmode_t *m) { return (int)lumen_syscall(SYS_GFXMODE, (long long)m, 0, 0); }

long long concap(int op, void *buf, long long n) { return lumen_syscall(SYS_CONCAP, op, (long long)buf, n); }
int kill_pid(int pid, int code) { return (int)lumen_syscall(SYS_KILL, pid, code, 0); }