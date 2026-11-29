#include "kernel.h"

void *memcpy(void *d, const void *s, size_t n) { void *r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) :: "memory"); return r; }
void *memset(void *d, int c, size_t n) { void *r = d; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory"); return r; }
void *memmove(void *d, const void *s, size_t n) {
    uint8_t *a = d; const uint8_t *b = s;
    if (a == b || !n) return d;
    if (a < b) { __asm__ volatile("rep movsb" : "+D"(a), "+S"(b), "+c"(n) :: "memory"); }
    else { a += n - 1; b += n - 1; while (n--) *a-- = *b--; }
    return d;
}
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    while (n--) { if (*x != *y) return *x - *y; x++; y++; }
    return 0;
}
int kstricmp(const char *a, const char *b) {
    for (;; a++, b++) {
        int x = (uint8_t)*a, y = (uint8_t)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return x - y;
        if (!x) return 0;
    }
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (uint8_t)*a - (uint8_t)*b; }
int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    return n ? (uint8_t)*a - (uint8_t)*b : 0;
}

static char *put_num(char *end, uint64_t v, unsigned base, int upper) {
    const char *dg = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    *--end = 0;
    if (!v) *--end = '0';
    while (v) { *--end = dg[v % base]; v /= base; }
    return end;
}

int kvsnprintf(char *buf, size_t n, const char *f, va_list ap) {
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
        case 'd': case 'i': {
            int64_t v = lng ? va_arg(ap, int64_t) : va_arg(ap, int);
            uint64_t u = v < 0 ? (neg = 1, -(uint64_t)v) : (uint64_t)v;
            s = put_num(tmp + sizeof tmp, u, 10, 0); break; }
        case 'u': s = put_num(tmp + sizeof tmp, lng ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 10, 0); break;
        case 'x': s = put_num(tmp + sizeof tmp, lng ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 16, 0); break;
        case 'X': s = put_num(tmp + sizeof tmp, lng ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 16, 1); break;
        case 'p': s = put_num(tmp + sizeof tmp, (uint64_t)va_arg(ap, void *), 16, 0); PUT('0'); PUT('x'); break;
        case 'c': tmp[0] = (char)va_arg(ap, int); tmp[1] = 0; s = tmp; break;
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

void kprintf(const char *fmt, ...) {
    char buf[512]; va_list ap; va_start(ap, fmt);
    int n = kvsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (n >= (int)sizeof buf) n = sizeof buf - 1;
    console_write(buf, (size_t)n);
}

void kpanic(const char *fmt, ...) {
    __asm__ volatile("cli");
    console_gfx_owner(0);
    char buf[512]; va_list ap; va_start(ap, fmt);
    kvsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    kprintf("\n\x1b[1;37;41m  KERNEL PANIC  \x1b[0m \x1b[91m%s\x1b[0m\n", buf);
    for (;;) __asm__ volatile("hlt");
}

int DbgPrint(const char *fmt, ...) {
    char buf[512]; va_list ap; va_start(ap, fmt);
    int n = kvsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (n >= (int)sizeof buf) n = (int)sizeof buf - 1;
    console_write(buf, (size_t)n);
    return 0;
}
