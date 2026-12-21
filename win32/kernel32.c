/* kernel32.dll for Lumen - freestanding Win32 base APIs.
 *
 * Thread creation, generation-safe IDs/handles, kernel-scheduled contexts, per-thread TLS/FLS,
 * critical sections, SRW locks, condition variables, events, mutexes and thread waits are
 * implemented in this module. Remaining unsupported Win32 APIs fail explicitly at their call sites.
 *   - GetVersionExW reports Windows 10.0 build 19045 (what installers expect); Lumen is not Windows
 *   - HeapFree/VirtualFree release nothing (bump arena); VirtualProtect refuses to make memory executable
 *   - LoadLibrary/GetProcAddress/FreeLibrary use the kernel run-time loader (SYS_LDR_*, see ldr_user.inc); DllMain runs here
 *   - x86 synchronous SEH walks the TEB registration chain; hardware fault dispatch and x64 SEH remain separate work */
#include <stdint.h>
#include <stddef.h>
#include "../include/abi.h"

typedef void *HANDLE;
typedef uint32_t DWORD;
typedef int32_t LONG;
typedef int BOOL;
typedef void *LPVOID;
typedef uintptr_t SIZE_T;
typedef uint64_t ULONGLONG;
typedef uint16_t WCHAR;
typedef uint16_t WORD;
typedef uint8_t BYTE;
#if defined(__i386__)
#define EXPORT __declspec(dllexport) __attribute__((stdcall))
#else
#define EXPORT __declspec(dllexport)
#endif

#define ERROR_INVALID_FUNCTION 1
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_INVALID_HANDLE 6
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_NOT_SUPPORTED 50
#define ERROR_INVALID_PARAMETER 87
#define ERROR_INVALID_FLAGS 1004
#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_MOD_NOT_FOUND 126
#define ERROR_PROC_NOT_FOUND 127
#define ERROR_NO_MORE_ITEMS 259
#define ERROR_NO_UNICODE_TRANSLATION 1113
#define ERROR_TIMEOUT 1460

extern char __ImageBase;                                   /* this DLL's own base (provided by the linker) */
#define EXE_BASE ((uintptr_t)0x140000000ULL)               /* Win32 programs are linked here on Lumen */
#define SELF_BASE ((uintptr_t)&__ImageBase)

static long long sc(long long n, long long a, long long b, long long c) {
#if defined(__i386__)
    uint32_t r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"((uint32_t)n), "b"((uint32_t)a), "c"((uint32_t)b), "d"((uint32_t)c) : "memory", "cc");
    return (int32_t)r;
#else
    long long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return r;
#endif
}

/* ---- memory primitives (no C library; rep-string asm so the optimizer cannot turn them into calls to themselves) ---- */
void *memcpy(void *d, const void *s, size_t n) { void *r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory"); return r; }
void *memset(void *d, int c, size_t n) { void *r = d; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory"); return r; }
void *memmove(void *d, const void *s, size_t n) {
    if ((uintptr_t)d <= (uintptr_t)s || (uintptr_t)d >= (uintptr_t)s + n) return memcpy(d, s, n);
    void *r = d; d = (char *)d + n - 1; s = (const char *)s + n - 1;
    __asm__ volatile("std\n\trep movsb\n\tcld" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
static SIZE_T k_wcslen(const WCHAR *s) { SIZE_T n = 0; while (s[n]) n++; return n; }
static SIZE_T k_strlen(const char *s) { SIZE_T n = 0; while (s[n]) n++; return n; }
static int k_streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

/* ---- per-thread error state and console output ---- */
#define K32_THREAD_SLOTS 64
static DWORD last_error_values[K32_THREAD_SLOTS];
static uintptr_t current_teb_base(void);
static DWORD *last_error_slot(void) {
    uintptr_t teb = current_teb_base();
    if (teb) {
#if defined(__i386__)
        return (DWORD *)(teb + 0x34u);
#else
        return (DWORD *)(teb + 0x68u);
#endif
    }
    DWORD tid = (DWORD)sc(SYS_GETTID, 0, 0, 0);
    return &last_error_values[tid & (K32_THREAD_SLOTS - 1)];
}
/* LUMEN_DIAG_MARK: remember which API last touched the error slot, so a C++ throw can say what failed just before it. */
static const char *k32_err_ring[12];
static DWORD k32_err_pos;
static DWORD *last_error_slot_tr(const char *fn) {
    if (!k32_err_pos || k32_err_ring[(k32_err_pos - 1) % 12] != fn) k32_err_ring[k32_err_pos++ % 12] = fn;
    return last_error_slot();
}
#define g_last_error (*last_error_slot_tr(__func__))
EXPORT DWORD GetLastError(void) { return *last_error_slot(); }
EXPORT void SetLastError(DWORD e) { *last_error_slot() = e; }

#define HANDLE_STDIN  ((HANDLE)(uintptr_t)3)
#define HANDLE_STDOUT ((HANDLE)(uintptr_t)7)
#define HANDLE_STDERR ((HANDLE)(uintptr_t)11)
#define HANDLE_HEAP   ((HANDLE)(uintptr_t)0x100)
#define PSEUDO_PROCESS ((HANDLE)(intptr_t)-1)
static int is_console(HANDLE h) { return h == HANDLE_STDIN || h == HANDLE_STDOUT || h == HANDLE_STDERR; }
#define THREAD_HANDLE_TAG 0x70000000u
static int is_thread_handle(HANDLE h) { return ((uintptr_t)h & 0xF0000000u) == THREAD_HANDLE_TAG; }
static DWORD thread_handle_id(HANDLE h) { return (DWORD)((uintptr_t)h & 0x0FFFFFFFu); }
static int is_file_handle(HANDLE h);                                         /* file/dir/find handles live in k32_file.inc */
static int fh_kind_is_open(HANDLE h);
static BOOL file_write(HANDLE h, const void *buf, DWORD n, DWORD *written, LPVOID overlapped);
static BOOL file_close(HANDLE h);
EXPORT DWORD GetCurrentThreadId(void);
EXPORT __attribute__((noreturn)) void ExitThread(DWORD code);

static long out_bytes(const char *p, DWORD n) {
    DWORD done = 0;
    while (done < n) {
        DWORD chunk = n - done > 4096 ? 4096 : n - done;
        long long r = sc(SYS_WRITE, (long long)(p + done), chunk, 0);
        if (r <= 0) return -1;
        done += (DWORD)r;
    }
    return (long)done;
}
static void say(const char *s) { out_bytes(s, (DWORD)k_strlen(s)); }
static void say_hex(DWORD v) { char b[11] = "0x00000000"; for (int i = 0; i < 8; i++) b[2 + i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15]; out_bytes(b, 10); }

#if defined(__i386__)
static void miss_w(const char *what, const WCHAR *w) {
    say("MISS: "); say(what); say(" ");
    if (!w) { say("(null)\n"); return; }
    for (int i = 0; w[i] && i < 200; i++) { char c = (w[i] < 127 && w[i] >= 32) ? (char)w[i] : '?'; out_bytes(&c, 1); }
    say("\n");
}
static void miss_a(const char *what, const char *s) {
    say("MISS: "); say(what); say(" ");
    if (!s) { say("(null)\n"); return; }
    if ((uintptr_t)s < 0x10000u) { say("ordinal "); say_hex((DWORD)(uintptr_t)s); say("\n"); return; }
    for (int i = 0; s[i] && i < 200; i++) out_bytes(&s[i], 1);
    say("\n");
}
#else
#define miss_w(a,b) ((void)0)
#define miss_a(a,b) ((void)0)
#endif
EXPORT __attribute__((noreturn)) void ExitProcess(DWORD code) {
#if defined(__i386__)
    say("WOWEXIT: ExitProcess code="); say_hex(code);
    say(" caller="); say_hex((DWORD)(uintptr_t)__builtin_return_address(0)); say("\n");
#endif
    sc(SYS_EXIT, code, 0, 0); for (;;) ;
}
EXPORT BOOL TerminateProcess(HANDLE h, DWORD code) {
    if (h != PSEUDO_PROCESS) { g_last_error = ERROR_INVALID_HANDLE; return 0; }          /* only "this process" exists as a handle */
    ExitProcess(code);
}

EXPORT HANDLE GetStdHandle(DWORD which) {
    switch (which) {
    case (DWORD)-10: return HANDLE_STDIN;
    case (DWORD)-11: return HANDLE_STDOUT;
    case (DWORD)-12: return HANDLE_STDERR;
    }
    g_last_error = ERROR_INVALID_HANDLE;
    return (HANDLE)(intptr_t)-1;
}
EXPORT BOOL SetStdHandle(DWORD which, HANDLE h) {
    if ((which != (DWORD)-10 && which != (DWORD)-11 && which != (DWORD)-12) || !is_console(h)) { g_last_error = ERROR_INVALID_HANDLE; return 0; }
    return 1;                                              /* only the console handles exist, so there is nothing to redirect to */
}
EXPORT BOOL CloseHandle(HANDLE h) {
    /* advapi32's current-process token is a fixed process-local pseudo-handle. */
    if ((uintptr_t)h == 0x3000u) return 1;
    if (is_console(h)) return 1;
    if (is_thread_handle(h)) {
        if (sc(SYS_THREAD_CLOSE, thread_handle_id(h), 0, 0) == 0) return 1;
        g_last_error = ERROR_INVALID_HANDLE; return 0;
    }
    if (is_file_handle(h)) return file_close(h);
    g_last_error = ERROR_INVALID_HANDLE; return 0;
}
EXPORT DWORD GetFileType(HANDLE h) { if (is_console(h)) return 2; if (is_file_handle(h)) return fh_kind_is_open(h) ? 1 : 0; g_last_error = ERROR_INVALID_HANDLE; return 0; }   /* FILE_TYPE_CHAR */
EXPORT BOOL GetConsoleMode(HANDLE h, DWORD *mode) { if (!is_console(h) || !mode) { g_last_error = ERROR_INVALID_HANDLE; return 0; } *mode = 3; return 1; }
EXPORT DWORD GetConsoleOutputCP(void) { return 65001; }

EXPORT BOOL WriteFile(HANDLE h, const void *buf, DWORD n, DWORD *written, LPVOID overlapped) {
    if (written) *written = 0;
    if (is_file_handle(h)) return file_write(h, buf, n, written, overlapped);
    if (h != HANDLE_STDOUT && h != HANDLE_STDERR) { g_last_error = ERROR_INVALID_HANDLE; return 0; }
    if (!buf && n) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    long r = out_bytes((const char *)buf, n);
    if (r < 0) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    if (written) *written = (DWORD)r;
    return 1;
}

/* ---- UTF-16 <-> UTF-8 / Latin-1 ---- */
static int utf8_next(const uint8_t *s, SIZE_T n, uint32_t *cp) {            /* bytes consumed, 0 = invalid sequence */
    uint8_t c = s[0];
    if (c < 0x80) { *cp = c; return 1; }
    if (c >= 0xC2 && c <= 0xDF && n >= 2 && (s[1] & 0xC0) == 0x80) { *cp = ((uint32_t)(c & 0x1F) << 6) | (s[1] & 0x3F); return 2; }
    if (c >= 0xE0 && c <= 0xEF && n >= 3 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        uint32_t v = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        if (v < 0x800 || (v >= 0xD800 && v <= 0xDFFF)) return 0;
        *cp = v; return 3;
    }
    if (c >= 0xF0 && c <= 0xF4 && n >= 4 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        uint32_t v = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) | ((uint32_t)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        if (v < 0x10000 || v > 0x10FFFF) return 0;
        *cp = v; return 4;
    }
    return 0;
}
static int cp_is_utf8(DWORD cp) { return cp == 65001; }
static int cp_known(DWORD cp) { return cp == 0 || cp == 1 || cp == 2 || cp == 3 || cp == 437 || cp == 850 || cp == 1252 || cp == 20127 || cp == 28591 || cp == 65001; }

EXPORT int MultiByteToWideChar(DWORD cp, DWORD flags, const char *src, int cb, WCHAR *dst, int cchDst) {
    if (!src || cb == 0 || cchDst < 0 || (cchDst > 0 && !dst) || !cp_known(cp)) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    SIZE_T n = cb < 0 ? k_strlen(src) + 1 : (SIZE_T)cb;
    const uint8_t *s = (const uint8_t *)src;
    SIZE_T count = 0;
    for (int pass = 0; pass < 2; pass++) {
        SIZE_T i = 0, o = 0;
        while (i < n) {
            uint32_t c; int used;
            if (cp_is_utf8(cp)) {
                used = utf8_next(s + i, n - i, &c);
                if (!used) { if (flags & 8) { g_last_error = ERROR_NO_UNICODE_TRANSLATION; return 0; } used = 1; c = 0xFFFD; }
            } else { c = s[i]; used = 1; }                  /* every other code page is treated as Latin-1 */
            i += (SIZE_T)used;
            if (c >= 0x10000) {
                if (pass) { dst[o] = (WCHAR)(0xD800 + ((c - 0x10000) >> 10)); dst[o + 1] = (WCHAR)(0xDC00 + ((c - 0x10000) & 0x3FF)); }
                o += 2;
            } else { if (pass) dst[o] = (WCHAR)c; o++; }
        }
        count = o;
        if (pass == 0) {
            if (cchDst == 0) return (int)count;
            if (count > (SIZE_T)cchDst) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
        }
    }
    return (int)count;
}

EXPORT int WideCharToMultiByte(DWORD cp, DWORD flags, const WCHAR *src, int cch, char *dst, int cbDst, const char *defchar, BOOL *used_def) {
    (void)flags; (void)defchar;
    if (used_def) *used_def = 0;
    if (!src || cch == 0 || cbDst < 0 || (cbDst > 0 && !dst) || !cp_known(cp)) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    SIZE_T n = cch < 0 ? k_wcslen(src) + 1 : (SIZE_T)cch;
    SIZE_T count = 0;
    for (int pass = 0; pass < 2; pass++) {
        SIZE_T i = 0, o = 0;
        while (i < n) {
            uint32_t c = src[i++];
            if (c >= 0xD800 && c <= 0xDBFF && i < n && src[i] >= 0xDC00 && src[i] <= 0xDFFF) { c = 0x10000 + ((c - 0xD800) << 10) + (src[i] - 0xDC00); i++; }
            else if (c >= 0xD800 && c <= 0xDFFF) c = 0xFFFD;                              /* unpaired surrogate */
            uint8_t tmp[4]; int len;
            if (cp_is_utf8(cp)) {
                if (c < 0x80) { tmp[0] = (uint8_t)c; len = 1; }
                else if (c < 0x800) { tmp[0] = (uint8_t)(0xC0 | (c >> 6)); tmp[1] = (uint8_t)(0x80 | (c & 0x3F)); len = 2; }
                else if (c < 0x10000) { tmp[0] = (uint8_t)(0xE0 | (c >> 12)); tmp[1] = (uint8_t)(0x80 | ((c >> 6) & 0x3F)); tmp[2] = (uint8_t)(0x80 | (c & 0x3F)); len = 3; }
                else { tmp[0] = (uint8_t)(0xF0 | (c >> 18)); tmp[1] = (uint8_t)(0x80 | ((c >> 12) & 0x3F)); tmp[2] = (uint8_t)(0x80 | ((c >> 6) & 0x3F)); tmp[3] = (uint8_t)(0x80 | (c & 0x3F)); len = 4; }
            } else {
                if (c > 0xFF) { tmp[0] = '?'; if (used_def) *used_def = 1; } else tmp[0] = (uint8_t)c;
                len = 1;
            }
            if (pass) for (int k = 0; k < len; k++) dst[o + (SIZE_T)k] = (char)tmp[k];
            o += (SIZE_T)len;
        }
        count = o;
        if (pass == 0) {
            if (cbDst == 0) return (int)count;
            if (count > (SIZE_T)cbDst) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
        }
    }
    return (int)count;
}

EXPORT BOOL WriteConsoleW(HANDLE h, const WCHAR *buf, DWORD n, DWORD *written, LPVOID reserved) {
    (void)reserved;
    if (written) *written = 0;
    if (h != HANDLE_STDOUT && h != HANDLE_STDERR) { g_last_error = ERROR_INVALID_HANDLE; return 0; }
    if (!buf && n) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    DWORD i = 0;
    while (i < n) {                                         /* convert in chunks that never split a surrogate pair */
        DWORD take = n - i > 256 ? 256 : n - i;
        if (take < n - i && buf[i + take - 1] >= 0xD800 && buf[i + take - 1] <= 0xDBFF) take--;
        char tmp[256 * 3 + 8];
        int len = WideCharToMultiByte(65001, 0, buf + i, (int)take, tmp, (int)sizeof tmp, 0, 0);
        if (len <= 0 || out_bytes(tmp, (DWORD)len) < 0) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
        i += take;
    }
    if (written) *written = n;
    return 1;
}

EXPORT DWORD GetACP(void) { return 65001; }                /* Lumen's text is UTF-8 */
EXPORT DWORD GetOEMCP(void) { return 437; }
EXPORT BOOL IsValidCodePage(DWORD cp) { return cp != 0 && cp != 1 && cp != 2 && cp != 3 && cp_known(cp); }
typedef struct { DWORD MaxCharSize; BYTE DefaultChar[2]; BYTE LeadByte[12]; } CPINFO;
EXPORT BOOL GetCPInfo(DWORD cp, CPINFO *info) {
    if (!info || !cp_known(cp)) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    for (int i = 0; i < 12; i++) info->LeadByte[i] = 0;
    info->MaxCharSize = cp_is_utf8(cp) ? 4 : 1; info->DefaultChar[0] = '?'; info->DefaultChar[1] = 0;
    return 1;
}

/* ASCII-only locale services: every non-ASCII character is passed through unchanged */
EXPORT int LCMapStringW(DWORD locale, DWORD flags, const WCHAR *src, int cch, WCHAR *dst, int cchDst) {
    (void)locale;
    if (!src || cchDst < 0 || (cchDst > 0 && !dst)) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    SIZE_T n = cch < 0 ? k_wcslen(src) + 1 : (SIZE_T)cch;
    if (cchDst == 0) return (int)n;
    if (n > (SIZE_T)cchDst) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
    for (SIZE_T i = 0; i < n; i++) {
        WCHAR c = src[i];
        if ((flags & 0x200) && c >= 'a' && c <= 'z') c = (WCHAR)(c - 32);              /* LCMAP_UPPERCASE */
        else if ((flags & 0x100) && c >= 'A' && c <= 'Z') c = (WCHAR)(c + 32);         /* LCMAP_LOWERCASE */
        dst[i] = c;
    }
    return (int)n;
}
EXPORT BOOL GetStringTypeW(DWORD type, const WCHAR *src, int cch, WORD *out) {
    if (type != 1 || !src || !out) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }       /* CT_CTYPE1 only */
    SIZE_T n = cch < 0 ? k_wcslen(src) + 1 : (SIZE_T)cch;
    for (SIZE_T i = 0; i < n; i++) {
        WCHAR c = src[i]; WORD f = 0;
        if (c >= 'A' && c <= 'Z') f = 0x1 | 0x100;                      /* C1_UPPER | C1_ALPHA */
        else if (c >= 'a' && c <= 'z') f = 0x2 | 0x100;                 /* C1_LOWER | C1_ALPHA */
        else if (c >= '0' && c <= '9') f = 0x4 | 0x80;                  /* C1_DIGIT | C1_XDIGIT */
        else if (c == ' ') f = 0x8 | 0x40;                              /* C1_SPACE | C1_BLANK */
        else if (c == '\t') f = 0x8 | 0x20 | 0x40;
        else if (c == '\n' || c == '\r' || c == 0x0B || c == 0x0C) f = 0x8 | 0x20;
        else if (c < 0x20 || c == 0x7F) f = 0x20;                       /* C1_CNTRL */
        else if (c < 0x80) f = 0x10;                                    /* C1_PUNCT */
        else f = 0x100;                                                 /* assume non-ASCII is a letter */
        if ((c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')) f |= 0x80;
        out[i] = f;
    }
    return 1;
}
EXPORT int lstrcmpW(const WCHAR *a, const WCHAR *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)*a - (int)*b;
}

/* ---- memory: bump arena over sbrk; every heap block carries a 16-byte header so HeapSize/HeapReAlloc work ---- */
static uintptr_t arena_cur, arena_end;
static volatile uint32_t arena_lock;
static void arena_lock_acquire(void) {
    uint32_t expected;
    do { expected = 0; if (!__atomic_compare_exchange_n(&arena_lock, &expected, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) sc(SYS_YIELD, 0, 0, 0); } while (expected != 0);
}
static void arena_lock_release(void) { __atomic_store_n(&arena_lock, 0, __ATOMIC_RELEASE); }
static void *bump(SIZE_T n, SIZE_T align) {
    if (!n || n > 0x10000000ULL) return 0;
    arena_lock_acquire();
    if (align < 16) align = 16;
    n = (n + 15) & ~(SIZE_T)15;
    for (;;) {
        uintptr_t p = (arena_cur + align - 1) & ~(uintptr_t)(align - 1);
        if (arena_cur && p + n <= arena_end) { arena_cur = p + n; arena_lock_release(); return (void *)p; }
        SIZE_T need = n + align;
        if (need < 65536) need = 65536;
        need = (need + 4095) & ~(SIZE_T)4095;
        long long old = sc(SYS_SBRK, (long long)need, 0, 0);       /* fresh pages arrive zeroed */
        if (old == -1 || old == 0) { arena_lock_release(); return 0; }
        if ((uintptr_t)old == arena_end) arena_end += need; else { arena_cur = (uintptr_t)old; arena_end = arena_cur + need; }
    }
}
typedef struct { uint64_t size, tag; } HEAPHDR;
#define HEAP_TAG 0x4B33324845415021ULL
static void *heap_alloc(SIZE_T n) {
    HEAPHDR *h = bump(n + sizeof(HEAPHDR), 16);
    if (!h) { g_last_error = ERROR_NOT_ENOUGH_MEMORY; return 0; }
    h->size = n; h->tag = HEAP_TAG;
    return h + 1;
}
static HEAPHDR *heap_hdr(LPVOID p) {
    if (!p) return 0;
    HEAPHDR *h = (HEAPHDR *)p - 1;
    return h->tag == HEAP_TAG ? h : 0;
}
EXPORT HANDLE GetProcessHeap(void) { return HANDLE_HEAP; }
EXPORT HANDLE HeapCreate(DWORD options, SIZE_T initial, SIZE_T max) { (void)options; (void)initial; (void)max; return HANDLE_HEAP; }   /* one shared arena */
EXPORT BOOL HeapDestroy(HANDLE heap) { return heap == HANDLE_HEAP; }
EXPORT LPVOID HeapAlloc(HANDLE heap, DWORD flags, SIZE_T bytes) { (void)flags; if (heap != HANDLE_HEAP) { g_last_error = ERROR_INVALID_HANDLE; return 0; } return heap_alloc(bytes); }
EXPORT BOOL HeapFree(HANDLE heap, DWORD flags, LPVOID p) { (void)flags; if (heap != HANDLE_HEAP) return 0; if (p && !heap_hdr(p)) { g_last_error = ERROR_INVALID_PARAMETER; return 0; } return 1; }
EXPORT SIZE_T HeapSize(HANDLE heap, DWORD flags, const void *p) { (void)flags; HEAPHDR *h = heap == HANDLE_HEAP ? heap_hdr((LPVOID)p) : 0; if (!h) { g_last_error = ERROR_INVALID_PARAMETER; return (SIZE_T)-1; } return h->size; }
EXPORT LPVOID HeapReAlloc(HANDLE heap, DWORD flags, LPVOID p, SIZE_T bytes) {
    (void)flags;
    HEAPHDR *h = heap == HANDLE_HEAP ? heap_hdr(p) : 0;
    if (!h) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    if (bytes <= h->size) { h->size = bytes; return p; }
    void *n = heap_alloc(bytes);
    if (!n) return 0;
    memcpy(n, p, h->size);
    return n;
}
EXPORT LPVOID LocalAlloc(DWORD flags, SIZE_T bytes) { (void)flags; return heap_alloc(bytes); }
EXPORT LPVOID LocalFree(LPVOID p) { (void)p; return 0; }                 /* NULL = success */
EXPORT LPVOID VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD protect) {
    (void)type; (void)protect;
    if (addr) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }       /* fixed-address reservations: not supported yet */
    void *p = bump(size, 4096);
    if (!p) g_last_error = ERROR_NOT_ENOUGH_MEMORY;
    return p;
}
EXPORT BOOL VirtualFree(LPVOID addr, SIZE_T size, DWORD type) {
    if (!addr || !size || type != 0x4000u || ((uintptr_t)addr & 4095u)) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    long long r = sc(SYS_VM_FREE, (uintptr_t)addr, size, 0);
    if (r != 0) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    return 1;
}
EXPORT BOOL VirtualProtect(LPVOID addr, SIZE_T size, DWORD prot, DWORD *old) {
    (void)addr; (void)size;
    if (prot & 0xF0) { g_last_error = ERROR_NOT_SUPPORTED; return 0; }    /* PAGE_EXECUTE_*: the kernel cannot change page flags yet */
    if (old) *old = 0x04;                                                /* PAGE_READWRITE: all our memory is */
    return 1;
}

/* ---- synchronization: process-shared atomic locks and condition variables ---- */
typedef struct { void *DebugInfo; LONG LockCount; LONG RecursionCount; HANDLE OwningThread; HANDLE LockSemaphore; uintptr_t SpinCount; } CRITSEC;
EXPORT void InitializeCriticalSection(CRITSEC *c) { memset(c, 0, sizeof *c); c->LockCount = -1; }
EXPORT BOOL InitializeCriticalSectionEx(CRITSEC *c, DWORD spin, DWORD flags) { (void)spin; (void)flags; InitializeCriticalSection(c); return 1; }
EXPORT BOOL InitializeCriticalSectionAndSpinCount(CRITSEC *c, DWORD spin) { (void)spin; InitializeCriticalSection(c); return 1; }
EXPORT void EnterCriticalSection(CRITSEC *c) {
    DWORD tid = GetCurrentThreadId();
    for (;;) {
        if ((uintptr_t)__atomic_load_n((uintptr_t *)&c->OwningThread, __ATOMIC_ACQUIRE) == tid) { c->RecursionCount++; return; }
        LONG expected = -1;
        if (__atomic_compare_exchange_n(&c->LockCount, &expected, 0, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            c->RecursionCount = 1;
            __atomic_store_n((uintptr_t *)&c->OwningThread, tid, __ATOMIC_RELEASE);
            return;
        }
        sc(SYS_YIELD, 0, 0, 0);
    }
}
EXPORT BOOL TryEnterCriticalSection(CRITSEC *c) {
    DWORD tid = GetCurrentThreadId();
    if ((uintptr_t)__atomic_load_n((uintptr_t *)&c->OwningThread, __ATOMIC_ACQUIRE) == tid) { c->RecursionCount++; return 1; }
    LONG expected = -1;
    if (!__atomic_compare_exchange_n(&c->LockCount, &expected, 0, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return 0;
    c->RecursionCount = 1; __atomic_store_n((uintptr_t *)&c->OwningThread, tid, __ATOMIC_RELEASE); return 1;
}
EXPORT void LeaveCriticalSection(CRITSEC *c) {
    if ((uintptr_t)__atomic_load_n((uintptr_t *)&c->OwningThread, __ATOMIC_ACQUIRE) != GetCurrentThreadId() || !c->RecursionCount) return;
    if (--c->RecursionCount == 0) {
        __atomic_store_n((uintptr_t *)&c->OwningThread, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&c->LockCount, -1, __ATOMIC_RELEASE);
    }
}
EXPORT void DeleteCriticalSection(CRITSEC *c) { InitializeCriticalSection(c); }
typedef struct { uintptr_t state; } SRWLOCK;
#define SRW_WRITER ((uintptr_t)1 << (sizeof(uintptr_t) * 8 - 1))
EXPORT void InitializeSRWLock(SRWLOCK *l) { __atomic_store_n(&l->state, 0, __ATOMIC_RELAXED); }
EXPORT void AcquireSRWLockExclusive(SRWLOCK *l) {
    for (;;) { uintptr_t expected = 0; if (__atomic_compare_exchange_n(&l->state, &expected, SRW_WRITER, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return; sc(SYS_YIELD, 0, 0, 0); }
}
EXPORT void ReleaseSRWLockExclusive(SRWLOCK *l) { __atomic_store_n(&l->state, 0, __ATOMIC_RELEASE); }
EXPORT void AcquireSRWLockShared(SRWLOCK *l) {
    for (;;) { uintptr_t v = __atomic_load_n(&l->state, __ATOMIC_ACQUIRE); if (!(v & SRW_WRITER) && v != SRW_WRITER - 1 && __atomic_compare_exchange_n(&l->state, &v, v + 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return; sc(SYS_YIELD, 0, 0, 0); }
}
EXPORT void ReleaseSRWLockShared(SRWLOCK *l) { __atomic_fetch_sub(&l->state, 1, __ATOMIC_RELEASE); }
/* CONDITION_VARIABLE packs waiter count in the low word and wake permits in the high word. */
static uint64_t cv_remove_waiter(volatile uint64_t *state) {
    uint64_t old = __atomic_load_n(state, __ATOMIC_ACQUIRE);
    for (;;) {
        uint32_t waiters = (uint32_t)old, permits = (uint32_t)(old >> 32);
        if (!waiters) return old;
        uint32_t nw = waiters - 1, np = permits > nw ? nw : permits;
        uint64_t next = ((uint64_t)np << 32) | nw;
        if (__atomic_compare_exchange_n(state, &old, next, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return next;
    }
}
EXPORT BOOL SleepConditionVariableSRW(void *cv, SRWLOCK *l, DWORD ms, DWORD flags) {
    if (!cv || !l) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    volatile uint64_t *state = (volatile uint64_t *)cv;
    uint64_t old = __atomic_load_n(state, __ATOMIC_ACQUIRE);
    for (;;) {
        uint32_t waiters = (uint32_t)old;
        if (waiters == 0xFFFFFFFFu) { g_last_error = ERROR_NOT_ENOUGH_MEMORY; return 0; }
        uint64_t next = (old & 0xFFFFFFFF00000000ULL) | (uint64_t)(waiters + 1);
        if (__atomic_compare_exchange_n(state, &old, next, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) break;
    }
    if (flags & 1) ReleaseSRWLockShared(l); else ReleaseSRWLockExclusive(l);
    ULONGLONG start = (ULONGLONG)sc(SYS_TICKS, 0, 0, 0);
    int awoken = 0;
    for (;;) {
        old = __atomic_load_n(state, __ATOMIC_ACQUIRE);
        uint32_t waiters = (uint32_t)old, permits = (uint32_t)(old >> 32);
        if (permits) {
            uint64_t next = ((uint64_t)(permits - 1) << 32) | (uint64_t)(waiters - 1);
            if (__atomic_compare_exchange_n(state, &old, next, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { awoken = 1; break; }
            continue;
        }
        ULONGLONG now = (ULONGLONG)sc(SYS_TICKS, 0, 0, 0);
        if (!ms || (ms != 0xFFFFFFFFu && now - start >= ms)) {
            cv_remove_waiter(state);
            if (flags & 1) AcquireSRWLockShared(l); else AcquireSRWLockExclusive(l);
            g_last_error = ERROR_TIMEOUT; return 0;
        }
        sc(SYS_SLEEP, 1, 0, 0);
    }
    (void)awoken;
    if (flags & 1) AcquireSRWLockShared(l); else AcquireSRWLockExclusive(l);
    return 1;
}
EXPORT void InitializeConditionVariable(void *cv) { if (cv) __atomic_store_n((uint64_t *)cv, 0, __ATOMIC_RELAXED); }
EXPORT void WakeConditionVariable(void *cv) {
    if (!cv) return;
    volatile uint64_t *state = (volatile uint64_t *)cv;
    uint64_t old = __atomic_load_n(state, __ATOMIC_ACQUIRE);
    for (;;) {
        uint32_t waiters = (uint32_t)old, permits = (uint32_t)(old >> 32);
        if (permits >= waiters) return;
        uint64_t next = ((uint64_t)(permits + 1) << 32) | waiters;
        if (__atomic_compare_exchange_n(state, &old, next, 0, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) return;
    }
}
EXPORT void WakeAllConditionVariable(void *cv) {
    if (!cv) return;
    volatile uint64_t *state = (volatile uint64_t *)cv;
    uint64_t old = __atomic_load_n(state, __ATOMIC_ACQUIRE);
    for (;;) {
        uint32_t waiters = (uint32_t)old;
        uint64_t next = ((uint64_t)waiters << 32) | waiters;
        if (__atomic_compare_exchange_n(state, &old, next, 0, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) return;
    }
}

/* ---- per-thread TLS/FLS ---- */
#define SLOTS 256
#define MAX_THREADS 64
static void *tls_val[MAX_THREADS][SLOTS], *fls_val[MAX_THREADS][SLOTS];
typedef void (__attribute__((stdcall)) *K32_FLS_CALLBACK)(void *);
static K32_FLS_CALLBACK fls_callback[SLOTS];
static uint8_t tls_used[SLOTS], fls_used[SLOTS];
static volatile uint32_t tls_fls_lock;
static uintptr_t thread_teb_bases[MAX_THREADS];
static void tls_fls_acquire(void);
static void tls_fls_release(void);
static uintptr_t current_teb_base(void) {
#if defined(__i386__)
    uint32_t teb; __asm__ volatile("movl %%fs:0x18,%0" : "=r"(teb)); return teb;
#else
    uint64_t teb; __asm__ volatile("movq %%gs:0x30,%0" : "=r"(teb)); return (uintptr_t)teb;
#endif
}
static DWORD current_tls_tid(void) {
    DWORD tid = (DWORD)sc(SYS_GETTID, 0, 0, 0) & (MAX_THREADS - 1);
    uintptr_t teb = current_teb_base();
    if (teb) {
        tls_fls_acquire();
        thread_teb_bases[tid] = teb;
        tls_fls_release();
    }
    return tid;
}
static void tls_teb_mirror(DWORD index, void *value) {
    if (index >= SLOTS) return;
    uintptr_t teb = current_teb_base();
    if (!teb) return;
#if defined(__i386__)
    *(uint32_t *)(teb + 0xE10u + index * 4u) = (uint32_t)(uintptr_t)value;
#else
    *(uintptr_t *)(teb + 0x1480u + index * sizeof(uintptr_t)) = (uintptr_t)value;
#endif
}
static void tls_fls_acquire(void) {
    while (__atomic_exchange_n(&tls_fls_lock, 1, __ATOMIC_ACQUIRE))
        sc(SYS_YIELD, 0, 0, 0);
}
static void tls_fls_release(void) { __atomic_store_n(&tls_fls_lock, 0, __ATOMIC_RELEASE); }
static DWORD slot_alloc(uint8_t *used) {
    tls_fls_acquire();
    for (DWORD i=0;i<SLOTS;i++) if(!used[i]) { used[i]=1; tls_fls_release(); return i; }
    tls_fls_release(); g_last_error=ERROR_NO_MORE_ITEMS; return 0xFFFFFFFFu;
}
static BOOL slot_set(uint8_t *used, void *values[MAX_THREADS][SLOTS], DWORD i, void *v) {
    DWORD tid=current_tls_tid(); tls_fls_acquire();
    if(i>=SLOTS||!used[i]){tls_fls_release();g_last_error=ERROR_INVALID_PARAMETER;return 0;}
    values[tid][i]=v; tls_fls_release(); return 1;
}
static void *slot_get(uint8_t *used, void *values[MAX_THREADS][SLOTS], DWORD i) {
    DWORD tid=current_tls_tid(); tls_fls_acquire();
    if(i>=SLOTS||!used[i]){tls_fls_release();g_last_error=ERROR_INVALID_PARAMETER;return 0;}
    void *v=values[tid][i]; tls_fls_release(); g_last_error=0; return v;
}
EXPORT DWORD TlsAlloc(void) {
    (void)current_tls_tid();
    tls_fls_acquire();
    for (DWORD i=0;i<SLOTS;i++) if (!tls_used[i]) {
        tls_used[i]=1;
        for (DWORD t=0;t<MAX_THREADS;t++) {
            tls_val[t][i]=0;
            if (thread_teb_bases[t]) {
#if defined(__i386__)
                *(uint32_t *)(thread_teb_bases[t] + 0xE10u + i * 4u) = 0;
#else
                *(uintptr_t *)(thread_teb_bases[t] + 0x1480u + i * sizeof(uintptr_t)) = 0;
#endif
            }
        }
        tls_fls_release(); return i;
    }
    tls_fls_release(); g_last_error=ERROR_NO_MORE_ITEMS; return 0xFFFFFFFFu;
}
EXPORT BOOL TlsFree(DWORD i) {
    (void)current_tls_tid();
    tls_fls_acquire();
    if(i>=SLOTS||!tls_used[i]){tls_fls_release();g_last_error=ERROR_INVALID_PARAMETER;return 0;}
    tls_used[i]=0;
    for(DWORD t=0;t<MAX_THREADS;t++) {
        tls_val[t][i]=0;
        if (thread_teb_bases[t]) {
#if defined(__i386__)
            *(uint32_t *)(thread_teb_bases[t] + 0xE10u + i * 4u) = 0;
#else
            *(uintptr_t *)(thread_teb_bases[t] + 0x1480u + i * sizeof(uintptr_t)) = 0;
#endif
        }
    }
    tls_fls_release(); return 1;
}
EXPORT LPVOID TlsGetValue(DWORD i) { return slot_get(tls_used,tls_val,i); }
EXPORT BOOL TlsSetValue(DWORD i, LPVOID v) {
    if (!slot_set(tls_used,tls_val,i,v)) return 0;
    tls_teb_mirror(i,v); return 1;
}
EXPORT DWORD FlsAlloc(void *callback) {
    tls_fls_acquire();
    for (DWORD i=0;i<SLOTS;i++) if (!fls_used[i]) {
        fls_used[i]=1; fls_callback[i]=callback;
        for (DWORD t=0;t<MAX_THREADS;t++) fls_val[t][i]=0;
        tls_fls_release(); return i;
    }
    tls_fls_release(); g_last_error=ERROR_NO_MORE_ITEMS; return 0xFFFFFFFFu;
}
EXPORT BOOL FlsFree(DWORD i) {
    tls_fls_acquire();
    if(i>=SLOTS||!fls_used[i]){tls_fls_release();g_last_error=ERROR_INVALID_PARAMETER;return 0;}
    fls_used[i]=0; fls_callback[i]=0;
    for(DWORD t=0;t<MAX_THREADS;t++) fls_val[t][i]=0;
    tls_fls_release(); return 1;
}
EXPORT LPVOID FlsGetValue(DWORD i) { return slot_get(fls_used,fls_val,i); }
EXPORT LPVOID FlsGetValue2(DWORD i) { return slot_get(fls_used,fls_val,i); }   /* same as FlsGetValue; the UCRT looks it up by name */
EXPORT BOOL FlsSetValue(DWORD i, LPVOID v) { return slot_set(fls_used,fls_val,i,v); }

/* ---- singly linked lists (layout of the header is private to this DLL) ---- */
typedef struct SLE { struct SLE *Next; } SLE;
typedef struct { SLE *Next; ULONGLONG Depth; } SLH;
EXPORT void InitializeSListHead(SLH *h) { h->Next = 0; h->Depth = 0; }
EXPORT SLE *InterlockedPushEntrySList(SLH *h, SLE *e) { SLE *old = h->Next; e->Next = old; h->Next = e; h->Depth++; return old; }
EXPORT SLE *InterlockedPopEntrySList(SLH *h) { SLE *e = h->Next; if (e) { h->Next = e->Next; h->Depth--; } return e; }
EXPORT SLE *InterlockedFlushSList(SLH *h) { SLE *e = h->Next; h->Next = 0; h->Depth = 0; return e; }
EXPORT WORD QueryDepthSList(SLH *h) { return (WORD)h->Depth; }

/* ---- pointer encoding (a fixed per-build cookie: obfuscation only, like the real thing's purpose is hardening) ---- */
#define PTR_COOKIE ((uintptr_t)0x4C554D454E5A3F21ULL)
EXPORT LPVOID EncodePointer(LPVOID p) { return (LPVOID)((uintptr_t)p ^ PTR_COOKIE); }
EXPORT LPVOID DecodePointer(LPVOID p) { return (LPVOID)((uintptr_t)p ^ PTR_COOKIE); }

/* ---- process, system, time ---- */
EXPORT DWORD GetCurrentProcessId(void) { return (DWORD)sc(SYS_GETPID, 0, 0, 0); }
EXPORT HANDLE GetCurrentThread(void) { return (HANDLE)(intptr_t)-2; }
EXPORT DWORD GetCurrentThreadId(void) { return (DWORD)sc(SYS_GETTID, 0, 0, 0); }
EXPORT DWORD GetThreadId(HANDLE thread) {
    if (thread == (HANDLE)(intptr_t)-2) return GetCurrentThreadId();
    if (!is_thread_handle(thread)) { g_last_error = ERROR_INVALID_HANDLE; return 0; }
    long long value = sc(SYS_THREAD_QUERY, thread_handle_id(thread), 0, 0);
    if (value < 0) { g_last_error = ERROR_INVALID_HANDLE; return 0; }
    return thread_handle_id(thread);
}
EXPORT BOOL GetExitCodeThread(HANDLE thread, DWORD *code) {
    if (!code) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    if (thread == (HANDLE)(intptr_t)-2) { *code = 259; return 1; }
    if (!is_thread_handle(thread)) { g_last_error = ERROR_INVALID_HANDLE; return 0; }
    long long value = sc(SYS_THREAD_QUERY, thread_handle_id(thread), 0, 0);
    if (value < 0) { g_last_error = ERROR_INVALID_HANDLE; return 0; }
    *code = (DWORD)value; return 1;
}
#if !defined(__i386__)
typedef DWORD (*LPTHREAD_START_ROUTINE)(LPVOID);
static __attribute__((naked, noreturn)) void k32_thread_return(void) {
    __asm__ volatile("mov %eax, %ecx\n\tsub $32, %rsp\n\tcall ExitThread\n\tud2");
}
static long long sc_thread_create(uint64_t entry, uint64_t arg, uint64_t stack, uint64_t retstub) {
    register uint64_t r10 __asm__("r10") = retstub;
    long long result;
    __asm__ volatile("syscall" : "=a"(result) : "a"((uint64_t)SYS_THREAD_CREATE),
        "D"(entry), "S"(arg), "d"(stack), "r"(r10) : "rcx", "r11", "memory", "cc");
    return result;
}
EXPORT HANDLE CreateThread(void *attrs, SIZE_T stack_size, LPTHREAD_START_ROUTINE start,
                           LPVOID parameter, DWORD flags, DWORD *thread_id) {
    (void)attrs;
    if (!start || flags) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    if (!stack_size) stack_size = 1024u * 1024u;
    if (stack_size < 16384u) stack_size = 16384u;
    if (stack_size > 8u * 1024u * 1024u) { g_last_error = ERROR_NOT_ENOUGH_MEMORY; return 0; }
    long long tid = sc_thread_create((uint64_t)(uintptr_t)start,
        (uint64_t)(uintptr_t)parameter, stack_size, (uint64_t)(uintptr_t)k32_thread_return);
    if (tid <= 0) { g_last_error = ERROR_NOT_ENOUGH_MEMORY; return 0; }
    DWORD handle = (DWORD)tid;
    /* Child is runnable before this syscall returns. ExitThread clears its
       TLS/FLS slot; resetting it here can erase values already set by child. */
    if (thread_id) *thread_id = handle;
    g_last_error = 0;
    return (HANDLE)(uintptr_t)(THREAD_HANDLE_TAG | handle);
}
EXPORT __attribute__((noreturn)) void ExitThread(DWORD code) {
    DWORD tid = (DWORD)sc(SYS_GETTID, 0, 0, 0) & (MAX_THREADS - 1);
    for (DWORD pass = 0; pass < 4; pass++) {
        int called = 0;
        for (DWORD i = 0; i < SLOTS; i++) {
            tls_fls_acquire();
            void *value = fls_val[tid][i];
            K32_FLS_CALLBACK callback = fls_callback[i];
            if (!fls_used[i] || !callback) value = 0;
            if (value) fls_val[tid][i] = 0;
            tls_fls_release();
            if (value) { callback(value); called = 1; }
        }
        if (!called) break;
    }
    tls_fls_acquire();
    for (DWORD i = 0; i < SLOTS; i++) { tls_val[tid][i] = 0; fls_val[tid][i] = 0; }
    tls_fls_release();
    last_error_values[tid] = 0;
    tls_fls_acquire(); thread_teb_bases[tid] = 0; tls_fls_release();
    sc(SYS_THREAD_EXIT, code, 0, 0);
    for (;;) __asm__ volatile("hlt");
}
#else
static int32_t sc_thread_create32(uint32_t entry, uint32_t arg, uint32_t stack, uint32_t retstub) {
    uint32_t result;
    __asm__ volatile("int $0x80" : "=a"(result)
        : "a"((uint32_t)SYS_THREAD_CREATE), "b"(entry), "c"(arg), "d"(stack), "S"(retstub)
        : "memory", "cc");
    return (int32_t)result;
}
static void k32_thread_return_x86(void) {
    DWORD code;
    __asm__ volatile("movl %%eax,%0" : "=r"(code));
    ExitThread(code);
}
EXPORT HANDLE CreateThread(void *attrs, SIZE_T stack_size, void *start, LPVOID parameter, DWORD flags, DWORD *thread_id) {
    (void)attrs;
    if (!start || flags) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    if (!stack_size) stack_size = 1024u * 1024u;
    if (stack_size < 16384u) stack_size = 16384u;
    if (stack_size > 8u * 1024u * 1024u) { g_last_error = ERROR_NOT_ENOUGH_MEMORY; return 0; }
    int32_t tid = sc_thread_create32((uint32_t)(uintptr_t)start,
        (uint32_t)(uintptr_t)parameter, (uint32_t)stack_size,
        (uint32_t)(uintptr_t)k32_thread_return_x86);
    if (tid <= 0) { g_last_error = ERROR_NOT_ENOUGH_MEMORY; return 0; }
    DWORD handle = (DWORD)tid;
    /* Child is runnable before this syscall returns. ExitThread clears its
       TLS/FLS slot; resetting it here can erase values already set by child. */
    if (thread_id) *thread_id = handle;
    g_last_error = 0;
    return (HANDLE)(uintptr_t)(THREAD_HANDLE_TAG | handle);
}
EXPORT __attribute__((noreturn)) void ExitThread(DWORD code) {
    DWORD tid = (DWORD)sc(SYS_GETTID, 0, 0, 0) & (MAX_THREADS - 1);
    for (DWORD pass = 0; pass < 4; pass++) {
        int called = 0;
        for (DWORD i = 0; i < SLOTS; i++) {
            tls_fls_acquire();
            void *value = fls_val[tid][i];
            K32_FLS_CALLBACK callback = fls_callback[i];
            if (!fls_used[i] || !callback) value = 0;
            if (value) fls_val[tid][i] = 0;
            tls_fls_release();
            if (value) { callback(value); called = 1; }
        }
        if (!called) break;
    }
    tls_fls_acquire();
    for (DWORD i = 0; i < SLOTS; i++) { tls_val[tid][i] = 0; fls_val[tid][i] = 0; }
    tls_fls_release();
    last_error_values[tid] = 0;
    tls_fls_acquire(); thread_teb_bases[tid] = 0; tls_fls_release();
    sc(SYS_THREAD_EXIT, code, 0, 0);
    for (;;) __asm__ volatile("hlt");
}
#endif

EXPORT HANDLE GetCurrentProcess(void) { return PSEUDO_PROCESS; }
EXPORT BOOL IsDebuggerPresent(void) { return 0; }
EXPORT __attribute__((noreturn)) void DebugBreak(void) { say("DebugBreak: no debugger on Lumen, terminating\n"); ExitProcess(0x80000003u); }
EXPORT void OutputDebugStringW(const WCHAR *s) { (void)s; }
EXPORT DWORD SetErrorMode(DWORD mode) { (void)mode; return 0; }
EXPORT BOOL SetDefaultDllDirectories(DWORD flags) { (void)flags; return 1; }
EXPORT BOOL IsProcessorFeaturePresent(DWORD f) {
    switch (f) {
    case 2: case 8: case 9: case 10: case 12: return 1;        /* CMPXCHG8B, RDTSC, PAE, SSE2, NX: every x86-64 CPU has these */
    default: return 0;                                           /* incl. 23 (__fastfail): callers then fall back to a breakpoint */
    }
}
#if defined(__i386__)
static uint32_t wow_peb(void) { uint32_t p; __asm__ volatile("movl %%fs:0x30,%0" : "=r"(p)); return p; }
static uint32_t wow_params(void) { uint32_t p=wow_peb(), q=0; if(p) memcpy(&q,(const void *)(uintptr_t)(p+0x10),4); return q; }
static const WCHAR *wow_unicode_buffer(uint32_t offset) {
    uint32_t p=wow_params(), b=0;
    if(p) memcpy(&b,(const void *)(uintptr_t)(p+offset+4),4);
    return (const WCHAR *)(uintptr_t)b;
}
EXPORT const char *GetCommandLineA(void) {
    static char out[2048]; const WCHAR *w=wow_unicode_buffer(0x40);
    if(!w){out[0]=0;return out;}
    int n=WideCharToMultiByte(65001,0,w,-1,out,sizeof out,0,0);
    if(n<=0)out[0]=0; return out;
}
EXPORT const WCHAR *GetCommandLineW(void) { const WCHAR *w=wow_unicode_buffer(0x40); return w?w:u""; }
#else
EXPORT const char *GetCommandLineA(void) { return "lumen-win32-program"; }
EXPORT const WCHAR *GetCommandLineW(void) { return u"lumen-win32-program"; }
#endif
static const WCHAR empty_env[2] = {0, 0};
EXPORT const WCHAR *GetEnvironmentStringsW(void) { return empty_env; }                      /* an empty environment block */
EXPORT BOOL FreeEnvironmentStringsW(const WCHAR *p) { (void)p; return 1; }
EXPORT DWORD ExpandEnvironmentStringsW(const WCHAR *src, WCHAR *dst, DWORD size) {          /* no variables exist: the text is returned unchanged */
    if (!src) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    DWORD n = (DWORD)k_wcslen(src) + 1;
    if (dst && size >= n) memcpy(dst, src, (SIZE_T)n * 2);
    return n;
}
#if defined(__i386__)
typedef struct { DWORD cb; BYTE rest[64]; } STARTUPINFOW;
#else
typedef struct { DWORD cb; BYTE rest[100]; } STARTUPINFOW;
#endif
EXPORT void GetStartupInfoW(STARTUPINFOW *si) { memset(si, 0, sizeof *si); si->cb = sizeof *si; }

typedef struct { WORD arch, reserved; DWORD page; uintptr_t min_addr, max_addr, mask; DWORD nproc, type, gran; WORD level, rev; } SYSINFO;
EXPORT void GetSystemInfo(SYSINFO *si) {
    memset(si, 0, sizeof *si);
#if defined(__i386__)
    si->arch = 0; si->max_addr = 0x7FFEFFFFu; si->type = 586;
#else
    si->arch = 9; si->max_addr = 0x7FFFFFFEFFFFULL; si->type = 8664;
#endif
    si->page = 4096; si->min_addr = 0x10000; si->mask = 1;
    si->nproc = 1; si->gran = 65536; si->level = 6;
}
typedef struct { DWORD size, major, minor, build, platform; WCHAR csd[128]; } OSVERSIONINFOW;
EXPORT BOOL GetVersionExW(OSVERSIONINFOW *v) {
    if (!v || v->size < sizeof(OSVERSIONINFOW)) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
    v->major = 10; v->minor = 0; v->build = 19045; v->platform = 2;       /* reported as Windows 10 so installers proceed */
    for (int i = 0; i < 128; i++) v->csd[i] = 0;
    return 1;
}
EXPORT ULONGLONG VerSetConditionMask(ULONGLONG mask, DWORD types, BYTE cond) {
    for (int i = 0; i < 8; i++) if (types & (1u << i)) mask = (mask & ~(7ULL << (i * 3))) | ((ULONGLONG)(cond & 7) << (i * 3));
    return mask;
}
EXPORT BOOL VerifyVersionInfoW(void *info, DWORD types, ULONGLONG mask) { (void)info; (void)types; (void)mask; return 1; }   /* we claim to satisfy any requirement */

EXPORT ULONGLONG GetTickCount64(void) { return (ULONGLONG)sc(SYS_TICKS, 0, 0, 0); }
EXPORT void Sleep(DWORD ms) { sc(SYS_SLEEP, ms, 0, 0); }
EXPORT BOOL QueryPerformanceFrequency(int64_t *f) { if (!f) { g_last_error = ERROR_INVALID_PARAMETER; return 0; } *f = 1000000; return 1; }
EXPORT BOOL QueryPerformanceCounter(int64_t *c) { if (!c) { g_last_error = ERROR_INVALID_PARAMETER; return 0; } *c = (int64_t)sc(SYS_TICKS, 0, 0, 0) * 1000; return 1; }   /* microseconds since boot */
typedef struct { DWORD lo, hi; } FILETIME;
EXPORT void GetSystemTimeAsFileTime(FILETIME *ft) {
    rtc_t t; memset(&t, 0, sizeof t);
    sc(SYS_GETTIME, (long long)&t, 0, 0);
    int64_t y = t.year, m = t.month, d = t.day;                           /* days from 1970-01-01 to the given civil date */
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    uint64_t secs = (uint64_t)days * 86400 + t.hour * 3600u + t.min * 60u + t.sec + 11644473600ULL;   /* seconds since 1601 */
    uint64_t v = secs * 10000000ULL;
    ft->lo = (DWORD)v; ft->hi = (DWORD)(v >> 32);
}

/* The platform clock currently has RTC resolution. Keep this ABI-compatible
   entry point backed by the same clock conversion as GetSystemTimeAsFileTime. */
EXPORT void GetSystemTimePreciseAsFileTime(FILETIME *ft) {
    GetSystemTimeAsFileTime(ft);
}


/* ---- modules: only the program and this DLL exist; their export tables can be searched ---- */
static const uint8_t *pe_nt(uintptr_t base) {
    const uint8_t *b = (const uint8_t *)base;
    if (b[0] != 'M' || b[1] != 'Z') return 0;
    uint32_t off = *(const uint32_t *)(b + 0x3C);
    if (off > 0x1000 || *(const uint32_t *)(b + off) != 0x4550) return 0;
    return b + off;
}
static void *pe_export(uintptr_t base, const char *name) {
    const uint8_t *nt = pe_nt(base), *b = (const uint8_t *)base;
    if (!nt) return 0;
#if defined(__i386__)
    uint32_t erva = *(const uint32_t *)(nt + 24 + 96), esz = *(const uint32_t *)(nt + 24 + 100);
#else
    uint32_t erva = *(const uint32_t *)(nt + 24 + 112), esz = *(const uint32_t *)(nt + 24 + 116);
#endif
    if (!erva) return 0;
    const uint8_t *e = b + erva;
    uint32_t nbase = *(const uint32_t *)(e + 16), nfun = *(const uint32_t *)(e + 20), nnam = *(const uint32_t *)(e + 24);
    const uint32_t *fun = (const uint32_t *)(b + *(const uint32_t *)(e + 28)), *nam = (const uint32_t *)(b + *(const uint32_t *)(e + 32));
    const uint16_t *ord = (const uint16_t *)(b + *(const uint32_t *)(e + 36));
    uint32_t idx;
    if ((uintptr_t)name < 0x10000) { uint32_t o = (uint32_t)(uintptr_t)name; if (o < nbase || o - nbase >= nfun) return 0; idx = o - nbase; }
    else {
        uint32_t i;
        for (i = 0; i < nnam; i++) if (k_streq((const char *)(b + nam[i]), name)) break;
        if (i == nnam) return 0;
        idx = ord[i];
        if (idx >= nfun) return 0;
    }
    uint32_t rva = fun[idx];
    if (!rva || (rva >= erva && rva < erva + esz)) return 0;           /* missing or forwarded export */
    return (void *)(b + rva);
}
static int wide_eq_ascii_nocase(const WCHAR *w, const char *a) {
    for (; *a; a++, w++) { WCHAR c = *w; if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + 32); if (c != (WCHAR)*a) return 0; }
    return *w == 0;
}
#include "ldr_user.inc"
static int k32_w2a(const WCHAR *w, char *out, SIZE_T cap) {
    SIZE_T i = 0;
    for (; w[i]; i++) { if (i + 1 >= cap || w[i] > 0x7F) { g_last_error = ERROR_MOD_NOT_FOUND; return 0; } out[i] = (char)w[i]; }
    out[i] = 0; return 1;
}
static HANDLE k32_module_a(const char *name) {
    long long r = ldru_sc(SYS_LDR_QUERY, 0, (long long)(uintptr_t)name, 0, 0);
    if (r <= 0) { g_last_error = ERROR_MOD_NOT_FOUND; return 0; }
    return (HANDLE)(uintptr_t)r;
}
EXPORT HANDLE GetModuleHandleW(const WCHAR *name) {
    char a[128];
    if (!name) return k32_module_a(0);
    return k32_w2a(name, a, sizeof a) ? k32_module_a(a) : 0;
}
EXPORT HANDLE GetModuleHandleA(const char *name) { return name ? k32_module_a(name) : k32_module_a(0); }
/* GetModuleHandleEx flags: 1 = PIN, 2 = UNCHANGED_REFCOUNT, 4 = FROM_ADDRESS. Unless UNCHANGED_REFCOUNT is given the call takes
 * a reference that the caller later drops with FreeLibrary; modules that look themselves up this way (GetModuleHandleEx on
 * an address inside the DLL, GetModuleFileName, FreeLibrary) would otherwise unload themselves from under their own code.
 * PIN takes one more reference that is never released, which keeps the module for the life of the process. */
static void k32_module_ref(HANDLE mod, DWORD flags) {
    char path[128];
    int refs = ((flags & 1) ? 1 : 0) + ((flags & 2) ? 0 : 1);
    if (!mod || !refs) return;
    long long n = ldru_sc(SYS_LDR_QUERY, 2, (long long)(uintptr_t)mod, (long long)(uintptr_t)path, sizeof path);
    if (n <= 0) return;
    while (refs--) ldru_sc(SYS_LDR_LOAD, (long long)(uintptr_t)path, LDR_F_NOLOAD, 0, 0);       /* NOLOAD: find the loaded module, add a reference */
}
static BOOL k32_module_ex(DWORD flags, HANDLE found, const char *name, HANDLE *out) {
    (void)name;
    if (!found) return 0;
    k32_module_ref(found, flags);
    *out = found; return 1;
}
EXPORT BOOL GetModuleHandleExA(DWORD flags, const char *name, HANDLE *out) {
    if (!out) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    *out = 0;
    if (flags & 4) {
        long long r = ldru_sc(SYS_LDR_QUERY, 1, (long long)(uintptr_t)name, 0, 0);
        if (r <= 0) { g_last_error = ERROR_MOD_NOT_FOUND; return 0; }
        k32_module_ref((HANDLE)(uintptr_t)r, flags);
        *out = (HANDLE)(uintptr_t)r; return 1;
    }
    return k32_module_ex(flags, name ? k32_module_a(name) : k32_module_a(0), name, out);
}
EXPORT BOOL GetModuleHandleExW(DWORD flags, const WCHAR *name, HANDLE *out) {
    char a[128];
    if (!out) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    *out = 0;
    if (flags & 4) return GetModuleHandleExA(flags, (const char *)name, out);
    if (!name) return k32_module_ex(flags, k32_module_a(0), 0, out);
    if (!k32_w2a(name, a, sizeof a)) return 0;
    return k32_module_ex(flags, k32_module_a(a), a, out);
}
static DWORD k32_module_path(HANDLE mod, char *tmp, DWORD cap) {
    long long r = ldru_sc(SYS_LDR_QUERY, 2, (long long)(uintptr_t)(mod ? mod : k32_module_a(0)), (long long)(uintptr_t)tmp, cap);
    if (r <= 0) { g_last_error = ERROR_MOD_NOT_FOUND; return 0; }
    return (DWORD)r;
}
EXPORT DWORD GetModuleFileNameA(HANDLE mod, char *buf, DWORD size) {
    char tmp[128];
    if (!buf || !size) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
    DWORD n = k32_module_path(mod, tmp, sizeof tmp);
    if (!n) return 0;
    if (size <= n) { memcpy(buf, tmp, size); buf[size - 1] = 0; g_last_error = ERROR_INSUFFICIENT_BUFFER; return size; }
    memcpy(buf, tmp, n + 1);
    return n;
}
EXPORT DWORD GetModuleFileNameW(HANDLE mod, WCHAR *buf, DWORD size) {
    char tmp[128];
    if (!buf || !size) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
    DWORD n = k32_module_path(mod, tmp, sizeof tmp);
    if (!n) return 0;
    DWORD lim = size <= n ? size - 1 : n;
    for (DWORD i = 0; i < lim; i++) buf[i] = (BYTE)tmp[i];
    buf[lim] = 0;
    if (size <= n) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return size; }
    return n;
}
EXPORT void *GetProcAddress(HANDLE mod, const char *name) {
    uint32_t err = 0;
    if (!mod || !name) { g_last_error = mod ? ERROR_INVALID_PARAMETER : ERROR_MOD_NOT_FOUND; return 0; }
    void *p = ldru_proc((uintptr_t)mod, name, &err);
    if (!p) g_last_error = err;
    return p;
}
static int k32_directory_module_name(const char *name) {
    const char *end = name + k_strlen(name);
    while (end > name && (end[-1] == '\\\\' || end[-1] == '/')) --end;
    const char *base = end;
    while (base > name && base[-1] != '\\\\' && base[-1] != '/') --base;
    if ((size_t)(end - base) != 8) return 0;
    static const char *const dirs[] = { "system32", "syswow64" };
    for (unsigned d = 0; d < 2; ++d) {
        unsigned i;
        for (i = 0; i < 8; ++i) { char c = base[i]; if (c >= 'A' && c <= 'Z') c = (char)(c + 32); if (c != dirs[d][i]) break; }
        if (i == 8) return 1;
    }
    return 0;
}
static HANDLE k32_load_a(const char *name, DWORD flags) {
    uint32_t err = 0, lf = 0;
    if (!name || !*name) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    /* A directory passed as lpLibFileName is not a DLL. Reject it before the
       kernel loader can append ".dll" and perform a pointless NTFS search. */
    if (k32_directory_module_name(name)) { g_last_error = 126u; return 0; }
    if (flags & (0x1u | 0x2u | 0x10u | 0x20u)) lf |= LDR_F_IMAGEONLY;      /* DONT_RESOLVE_DLL_REFERENCES, *_AS_DATAFILE, *_AS_IMAGE_RESOURCE */
    uintptr_t b = ldru_load(name, lf, &err);
    if (!b) g_last_error = err;
    return (HANDLE)b;
}
#if defined(__i386__)
static void k32_trace_system32_load(const char *name, uintptr_t caller) {
    if (!name) return;
    const char *b = name; for (const char *p = name; *p; p++) if (*p == '\\' || *p == '/') b = p + 1;
    if ((b[0] | 32) != 's' || (b[1] | 32) != 'y' || (b[2] | 32) != 's' || (b[3] | 32) != 't' || (b[4] | 32) != 'e' || (b[5] | 32) != 'm' || (b[6] | 32) != '3' || (b[7] | 32) != '2' || b[8]) return;
    say("WOWLOAD: directory-like LoadLibrary caller="); say_hex((DWORD)caller); say(" name="); say(name); say("\n");
}
#else
#define k32_trace_system32_load(name, caller) ((void)0)
#endif
EXPORT HANDLE LoadLibraryA(const char *name) { k32_trace_system32_load(name, (uintptr_t)__builtin_return_address(0)); return k32_load_a(name, 0); }
EXPORT HANDLE LoadLibraryExA(const char *name, HANDLE file, DWORD flags) { (void)file; k32_trace_system32_load(name, (uintptr_t)__builtin_return_address(0)); return k32_load_a(name, flags); }
EXPORT HANDLE LoadLibraryW(const WCHAR *name) {
    char a[128];
    if (!name) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    if (!k32_w2a(name, a, sizeof a)) return 0;
    k32_trace_system32_load(a, (uintptr_t)__builtin_return_address(0));
    return k32_load_a(a, 0);
}
EXPORT HANDLE LoadLibraryExW(const WCHAR *name, HANDLE file, DWORD flags) {
    char a[128]; (void)file;
    if (!name) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    if (!k32_w2a(name, a, sizeof a)) return 0;
    k32_trace_system32_load(a, (uintptr_t)__builtin_return_address(0));
    return k32_load_a(a, flags);
}
EXPORT BOOL FreeLibrary(HANDLE mod) {
    if (!mod || !ldru_free((uintptr_t)mod)) { g_last_error = ERROR_INVALID_HANDLE; return 0; }
    return 1;
}

/* ---- WOW64 identification (installers probe these with GetProcAddress) ---- */
EXPORT void GetNativeSystemInfo(SYSINFO *si) {
    GetSystemInfo(si);
    si->arch = 9; si->type = 8664;
#if defined(__i386__)
    si->max_addr = 0x7FFEFFFFu;
#endif
}
EXPORT BOOL IsWow64Process(HANDLE process, BOOL *wow64) {
    if (!wow64 || process != PSEUDO_PROCESS) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
#if defined(__i386__)
    *wow64 = 1;
#else
    *wow64 = 0;
#endif
    return 1;
}
EXPORT BOOL IsWow64Process2(HANDLE process, WORD *process_machine, WORD *native_machine) {
    if (!process_machine || !native_machine || process != PSEUDO_PROCESS) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
#if defined(__i386__)
    *process_machine = 0x014C;                  /* IMAGE_FILE_MACHINE_I386 */
#else
    *process_machine = 0;                       /* IMAGE_FILE_MACHINE_UNKNOWN: not running under WOW64 */
#endif
    *native_machine = 0x8664;                   /* IMAGE_FILE_MACHINE_AMD64 */
    return 1;
}
/* Lumen has no file-system redirection layer: SysWOW64 is addressed explicitly by the loader. */
EXPORT BOOL Wow64DisableWow64FsRedirection(LPVOID *old) { if (old) *old = 0; return 1; }
EXPORT BOOL Wow64RevertWow64FsRedirection(LPVOID old) { (void)old; return 1; }

/* ---- x86 structured exception handling ----
 * The PE32 TEB begins with the NT_TIB.ExceptionList pointer. Frames are the
 * classic { Previous, Handler } records and handlers use the x86 stdcall ABI.
 * This implements synchronous RaiseException dispatch and frame unwinding;
 * hardware faults still enter through the kernel trap path. */
typedef struct {
    DWORD code, flags, nested_record, address, parameter_count;
    uintptr_t information[15];
} LUMEN_EXCEPTION_RECORD;

typedef struct {
    DWORD flags;
    DWORD debug[6];
    uint8_t float_save[112];
    DWORD seg_gs, seg_fs, seg_es, seg_ds;
    DWORD edi, esi, ebx, edx, ecx, eax, ebp, eip, seg_cs, eflags, esp, seg_ss;
    uint8_t extended[512];
} LUMEN_X86_CONTEXT;

typedef struct { DWORD record, handler; } LUMEN_SEH_FRAME;
/* On 32-bit Windows the fourth language-handler argument is a pointer
   to the dispatcher frame pointer (used for nested/collided unwind), not
   the x64 DISPATCHER_CONTEXT structure. */
typedef int (__attribute__((cdecl)) *LUMEN_SEH_HANDLER)(
    LUMEN_EXCEPTION_RECORD *, LUMEN_SEH_FRAME *, LUMEN_X86_CONTEXT *, void *);
typedef LONG (__attribute__((stdcall)) *LUMEN_FILTER)(void *);

#define LUMEN_EXCEPTION_NONCONTINUABLE 0x1u
#define LUMEN_EXCEPTION_UNWINDING      0x2u
#define LUMEN_EXCEPTION_EXIT_UNWIND    0x4u
#define LUMEN_EXCEPTION_NESTED_CALL    0x10u
#define LUMEN_EXCEPTION_TARGET_UNWIND  0x20u
/* Windows EXCEPTION_DISPOSITION values. */
#define LUMEN_EXCEPTION_CONTINUE_EXECUTION 0
#define LUMEN_EXCEPTION_CONTINUE_SEARCH 1
#define LUMEN_EXCEPTION_EXECUTE_HANDLER 1
#define LUMEN_EXCEPTION_MAX_FRAMES 128u

static void *g_unhandled_filter;

#if defined(__i386__)
static DWORD x86_fs_dword(DWORD off) {
    DWORD v;
    __asm__ volatile("movl %%fs:(%1),%0" : "=r"(v) : "r"(off));
    return v;
}

static __attribute__((always_inline)) inline void x86_capture_context(LUMEN_X86_CONTEXT *c) {
    DWORD flags;
    uint16_t cs,ss,ds,es,fs,gs;
    DWORD frame=(DWORD)(uintptr_t)__builtin_frame_address(0);
    memset(c,0,sizeof *c);
    c->flags=0x00010007u; /* CONTEXT_i386 | CONTROL | INTEGER | SEGMENTS */
    __asm__ volatile("pushfl; popl %0":"=r"(flags));
    __asm__ volatile("movw %%cs,%0":"=r"(cs));
    __asm__ volatile("movw %%ss,%0":"=r"(ss));
    __asm__ volatile("movw %%ds,%0":"=r"(ds));
    __asm__ volatile("movw %%es,%0":"=r"(es));
    __asm__ volatile("movw %%fs,%0":"=r"(fs));
    __asm__ volatile("movw %%gs,%0":"=r"(gs));
    __asm__ volatile("movl %%edi,%0; movl %%esi,%1; movl %%ebx,%2; movl %%edx,%3; movl %%ecx,%4; movl %%eax,%5"
        :"=m"(c->edi),"=m"(c->esi),"=m"(c->ebx),"=m"(c->edx),"=m"(c->ecx),"=m"(c->eax)::"memory");
    /* With a frame pointer, [EBP] and [EBP+4] are the caller's EBP and EIP.
       RaiseException is stdcall with four 32-bit parameters. The caller's post-return ESP is EBP+24 (saved EBP + return address + 16 argument bytes). */
    c->ebp=*(volatile DWORD *)(uintptr_t)frame;
    c->eip=*(volatile DWORD *)(uintptr_t)(frame+4u);
    c->esp=frame+24u;
    c->seg_cs=cs; c->seg_ss=ss; c->seg_ds=ds; c->seg_es=es; c->seg_fs=fs; c->seg_gs=gs;
    c->eflags=flags;
}

static int x86_diag_ptr(DWORD p) { return p>=0x10000u && p<0x70000000u; }
/* MSVC x86 /GS C++ handler thunk. Its second argument is the establisher
   EBP, while FS:[0] points at the registration subrecord at EBP-12. */
static int x86_is_cpp_handler(DWORD handler) {
    if (!x86_diag_ptr(handler)) return 0;
    const volatile BYTE *h=(const volatile BYTE *)(uintptr_t)handler;
    int gs8=h[0]==0x90 && h[1]==0x90 && h[2]==0x8B && h[3]==0x54 &&
             h[4]==0x24 && h[5]==0x08 && h[6]==0x8D && h[7]==0x42 &&
             h[8]==0x0C && h[9]==0x8B && h[10]==0x4A &&
             (h[11]==0xD4 || h[11]==0xF4) &&
             ((h[12]==0x33 && h[13]==0xC8) || (h[12]==0x31 && h[13]==0xC1)) &&
             h[14]==0xE8 && h[19]==0xB8 && h[24]==0xE9;
    /* Large /GS frames encode the cookie load with disp32 ModRM. */
    int gs32=h[0]==0x90 && h[1]==0x90 && h[2]==0x8B && h[3]==0x54 &&
             h[4]==0x24 && h[5]==0x08 && h[6]==0x8D && h[7]==0x42 &&
             h[8]==0x0C && h[9]==0x8B && h[10]==0x8A && (h[14]&0x80) &&
             ((h[15]==0x33 && h[16]==0xC8) || (h[15]==0x31 && h[16]==0xC1)) &&
             h[17]==0xE8 && h[22]==0xB8 && h[27]==0xE9;
    int plain=h[0]==0xB8 && h[5]==0xE9;
    return (gs8 || gs32) ? 1 : (plain ? 2 : 0);
}
static int x86_rd_ok(DWORD p,DWORD n,DWORD lim,DWORD base) {
    if(p+n<p) return 0;
    if(p>=0x10000u && p+n<=0x70000000u) return 1;
    return p>=lim && p+n<=base;
}
static DWORD x86_rd(DWORD p) { return *(volatile DWORD *)(uintptr_t)p; }
static void x86_say_str(DWORD p,DWORD max,DWORD lim,DWORD base) {
    char b[2];
    for(DWORD i=0;i<max && x86_rd_ok(p+i,1,lim,base);i++){
        BYTE c=*(volatile BYTE *)(uintptr_t)(p+i);
        if(c<32||c>126) break;
        b[0]=(char)c; out_bytes(b,1);
    }
}
static void x86_dump_cpp_throw(LUMEN_EXCEPTION_RECORD *rec,LUMEN_X86_CONTEXT *ctx) {
    DWORD lim=x86_fs_dword(8),base=x86_fs_dword(4);
    DWORD obj=(DWORD)rec->information[1],ti=(DWORD)rec->information[2];
    say("CXXTHROW: object=");say_hex(obj);say(" throwinfo=");say_hex(ti);say("\n");
    if(x86_rd_ok(ti,16,lim,base)){
        DWORD cta=x86_rd(ti+12);
        if(x86_rd_ok(cta,4,lim,base)){
            DWORD n=x86_rd(cta); if(n>8)n=8;
            for(DWORD i=0;i<n && x86_rd_ok(cta+4+4*i,4,lim,base);i++){
                DWORD ct=x86_rd(cta+4+4*i);
                if(!x86_rd_ok(ct,8,lim,base)) break;
                DWORD td=x86_rd(ct+4);
                say("CXXTHROW: type[");say_hex(i);say("]=");
                if(x86_rd_ok(td,8,lim,base)) x86_say_str(td+8,120,lim,base);
                say("\n");
            }
        }
    }
    if(x86_rd_ok(obj,64,lim,base)){
        say("CXXTHROW: obj dwords:");
        for(DWORD i=0;i<16;i++){say(" ");say_hex(x86_rd(obj+4*i));}
        say("\n");
        for(DWORD i=1;i<6;i++){
            DWORD p=x86_rd(obj+4*i);
            if(x86_rd_ok(p,4,lim,base)){
                BYTE c=*(volatile BYTE *)(uintptr_t)p;
                if(c>=32&&c<=126){
                    say("CXXTHROW: obj+");say_hex(4*i);say(" -> \"");x86_say_str(p,200,lim,base);say("\"\n");
                }
            }
        }
    }
    say("CXXTHROW: stack:");say(" ");say_hex(ctx->eip);
    DWORD ebp=ctx->ebp,last=0;
    for(DWORD d=0;d<14;d++){
        if((ebp&3u)||ebp<lim||ebp+8u>base||ebp<=last) break;
        say(" ");say_hex(x86_rd(ebp+4u));
        last=ebp; ebp=x86_rd(ebp);
    }
    say("\n");
    say("CXXTHROW: recent APIs touching last-error (oldest first):");
    for(DWORD i=0;i<12;i++){
        DWORD idx=k32_err_pos>=12?(k32_err_pos+i)%12:i;
        if(k32_err_pos<12 && i>=k32_err_pos) break;
        const char *fn=k32_err_ring[idx];
        if(fn){say(" ");say(fn);}
    }
    say(" lasterr=");say_hex(*last_error_slot());say("\n");
}
static int x86_dispatch_exception(LUMEN_EXCEPTION_RECORD *rec,LUMEN_X86_CONTEXT *ctx) {
    DWORD frame=x86_fs_dword(0),limit=x86_fs_dword(8),base=x86_fs_dword(4),last=0,nested_frame=0;
    say("SEH: dispatch code=");say_hex(rec->code);
    say(" flags=");say_hex(rec->flags);say(" EIP=");say_hex(ctx->eip);
    say(" ESP=");say_hex(ctx->esp);say(" EBP=");say_hex(ctx->ebp);
    if(rec->code==0xE06D7363u){
        say(" info=");say_hex((DWORD)rec->information[0]);say("/");
        say_hex((DWORD)rec->information[1]);say("/");
        say_hex((DWORD)rec->information[2]);
    }
    say("\n");
    for(DWORD depth=0;depth<LUMEN_EXCEPTION_MAX_FRAMES;depth++){
        if(frame==0xFFFFFFFFu){say("SEH: end sentinel\n");break;}
        if((frame&3u)||base<8u||frame<limit||frame>base-8u||frame<=last){
            say("SEH: INVALID frame depth=");say_hex(depth);say(" frame=");say_hex(frame);say("\n");break;
        }
        LUMEN_SEH_FRAME *f=(LUMEN_SEH_FRAME *)(uintptr_t)frame;
        DWORD next=f->record,handler=f->handler;
        if(!handler||(next!=0xFFFFFFFFu&&(next<=frame||next>base-8u)))break;
        int cpp_gs=x86_is_cpp_handler(handler);
        if(cpp_gs && frame>base-20u)break;
        DWORD dispatcher_frame=frame;
        if(cpp_gs){
            say("SEH: C++ frame=");say_hex(frame);say(" kind=");say_hex((DWORD)cpp_gs);
            say(" state=");say_hex(*(volatile DWORD *)(uintptr_t)(frame+8u));say("\n");
        }
        LUMEN_SEH_HANDLER fn=(LUMEN_SEH_HANDLER)(uintptr_t)handler;
        /* Ordinary SEH handlers receive the registration node. Only the
           recognized non-GS C++ thunk expects the EBP establisher. */
        void *establisher=(void *)(uintptr_t)(cpp_gs==2?frame+12u:frame);
        int d=fn(rec,establisher,ctx,&dispatcher_frame);

        if(d==LUMEN_EXCEPTION_CONTINUE_EXECUTION){
            if(rec->flags&LUMEN_EXCEPTION_NONCONTINUABLE){say("SEH: continuation rejected: noncontinuable\n");return 0;}
            return 1;
        }
        if(d==2){
            if((dispatcher_frame&3u)||dispatcher_frame<limit||dispatcher_frame>base-8u){
                say("SEH: invalid nested dispatcher frame\n");break;
            }
            if(!nested_frame||nested_frame<dispatcher_frame)nested_frame=dispatcher_frame;
            rec->flags|=LUMEN_EXCEPTION_NESTED_CALL;
        }else if(d!=LUMEN_EXCEPTION_CONTINUE_SEARCH){
            say("SEH: invalid disposition\n");break;
        }
        if(frame==nested_frame){nested_frame=0;rec->flags&=~LUMEN_EXCEPTION_NESTED_CALL;}
        last=frame;frame=next;
    }
    return 0;
}
#endif

EXPORT void *SetUnhandledExceptionFilter(void *f) {
    void *old=g_unhandled_filter; g_unhandled_filter=f; return old;
}
EXPORT LONG UnhandledExceptionFilter(void *info) {
    if (g_unhandled_filter) return ((LUMEN_FILTER)g_unhandled_filter)(info);
    return LUMEN_EXCEPTION_EXECUTE_HANDLER;
}

EXPORT void RaiseException(DWORD code, DWORD flags, DWORD nargs, const uintptr_t *args) {
#if defined(__i386__)
    LUMEN_EXCEPTION_RECORD rec;
    LUMEN_X86_CONTEXT ctx;
    struct { void *record; void *context; } pointers;
    memset(&rec,0,sizeof rec);
    rec.code=code; rec.flags=flags; rec.address=(DWORD)(uintptr_t)__builtin_return_address(0);
    if (nargs>15) nargs=15;
    rec.parameter_count=nargs;
    for (DWORD i=0;i<nargs;i++) rec.information[i]=args?args[i]:0;
    x86_capture_context(&ctx);
    pointers.record=&rec; pointers.context=&ctx;
    if (code==0xE06D7363u && nargs>=3 && rec.information[0]==0x19930520u) x86_dump_cpp_throw(&rec,&ctx);
    if (x86_dispatch_exception(&rec,&ctx)) {
        say("SEH: handler requested continuation\n");
        return;
    }
    say("SEH: no handler accepted exception\n");
    LONG result=UnhandledExceptionFilter(&pointers);
    if (result==LUMEN_EXCEPTION_CONTINUE_EXECUTION && !(flags&LUMEN_EXCEPTION_NONCONTINUABLE)) return;
    say("RaiseException: unhandled exception "); say_hex(code); say("; terminating process\n");
    ExitProcess(code);
#else
    (void)flags; (void)nargs; (void)args;
    say("RaiseException: exception "); say_hex(code); say(" raised; no x64 dispatcher is installed\n");
    ExitProcess(code);
#endif
}

#if defined(__i386__)
/* RtlUnwind(TargetFrame, TargetIp, ...) does not continue inside the target
   frame's function. It resumes the *caller of RtlUnwind* with its own EBP and
   its post-return ESP (stdcall args popped), at EIP=TargetIp and EAX=ReturnValue.
   MSVC's UnwindNestedFrames relies on this: TargetIp is a label inside the very
   function that called RtlUnwind, and its locals are addressed through its EBP. */
static __attribute__((naked,noreturn)) void x86_unwind_resume(DWORD ip,DWORD value,DWORD ebx,DWORD esi,DWORD edi,DWORD ebp,DWORD esp) {
    __asm__ volatile(
        "movl 4(%esp),%ecx\n"         /* TargetIp */
        "movl 8(%esp),%eax\n"         /* RtlUnwind return value */
        "movl 12(%esp),%ebx\n"        /* caller's nonvolatile EBX */
        "movl 16(%esp),%esi\n"        /* caller's nonvolatile ESI */
        "movl 20(%esp),%edi\n"        /* caller's nonvolatile EDI */
        "movl 24(%esp),%ebp\n"        /* caller's EBP */
        "movl 28(%esp),%edx\n"        /* caller's ESP after the stdcall return */
        "movl %edx,%esp\n"
        "jmp *%ecx\n");
}
#endif

#if defined(__i386__)
__attribute__((optnone))
#endif
EXPORT void RtlUnwind(void *target_frame, void *target_ip,
                            void *exception_record, void *return_value) {
#if defined(__i386__)
    DWORD resume_ebx,resume_esi,resume_edi;
    __asm__ volatile("movl %%ebx,%0;movl %%esi,%1;movl %%edi,%2"
        :"=m"(resume_ebx),"=m"(resume_esi),"=m"(resume_edi)::"memory");
    DWORD frame=x86_fs_dword(0), target=(DWORD)(uintptr_t)target_frame;
    DWORD target_node=target;
    int target_found=0;
    DWORD stack_limit=x86_fs_dword(8), stack_base=x86_fs_dword(4);
    say("RtlUnwind: target=");say_hex(target);say(" head=");say_hex(frame);
    say(" limit=");say_hex(stack_limit);say(" base=");say_hex(stack_base);say("\n");
    LUMEN_EXCEPTION_RECORD local_rec;
    LUMEN_X86_CONTEXT ctx;
    LUMEN_EXCEPTION_RECORD *rec=(LUMEN_EXCEPTION_RECORD *)exception_record;
    if (!rec) {
        memset(&local_rec,0,sizeof local_rec);
        local_rec.code=0xC0000026u;
        rec=&local_rec;
    }
    rec->flags |= LUMEN_EXCEPTION_UNWINDING;
    if (!target) rec->flags |= LUMEN_EXCEPTION_EXIT_UNWIND;
    x86_capture_context(&ctx);
    /* Preserve RtlUnwind caller's frame and post-return stack for TargetIp. */
    DWORD resume_ebp=ctx.ebp, resume_esp=ctx.esp;
    for (DWORD depth=0; frame!=0xFFFFFFFFu &&
         depth<LUMEN_EXCEPTION_MAX_FRAMES; depth++) {
        if ((frame&3u) || stack_base<8u || frame<stack_limit || frame>stack_base-8u) break;
        LUMEN_SEH_FRAME *f=(LUMEN_SEH_FRAME *)(uintptr_t)frame;
        DWORD next=f->record, handler=f->handler, dispatcher_frame=frame;
        int cpp_gs=x86_is_cpp_handler(handler);
        say("RtlUnwind: frame=");say_hex(frame);say(" handler=");say_hex(handler);
        say(" next=");say_hex(next);say(" cpp=");say_hex((DWORD)cpp_gs);
        if (!cpp_gs && x86_diag_ptr(handler)) {
            const volatile BYTE *hb=(const volatile BYTE *)(uintptr_t)handler;
            say(" bytes=");
            for (DWORD bi=0;bi<32;bi++) {
                static const char hx[]="0123456789ABCDEF";
                char pair[2]={hx[hb[bi]>>4],hx[hb[bi]&15]};
                out_bytes(pair,2);
            }
        }
        say("\n");
        if(cpp_gs && frame>stack_base-20u)break;
        if (target && (frame==target || (cpp_gs && frame+12u==target))) {
            target_node=frame;
            target_found=1;
            break;
        }
        if (next!=0xFFFFFFFFu && (next<=frame || next>stack_base-8u)) break;
        if (handler) {
            /* Ordinary SEH handlers receive the registration node. Only the
           recognized non-GS C++ thunk expects the EBP establisher. */
        void *establisher=(void *)(uintptr_t)(cpp_gs==2?frame+12u:frame);
            int disposition=((LUMEN_SEH_HANDLER)(uintptr_t)handler)(rec,establisher,&ctx,&dispatcher_frame);
            if (disposition==3) {
                if ((dispatcher_frame&3u)||dispatcher_frame<stack_limit||dispatcher_frame>stack_base-8u) break;
                frame=dispatcher_frame;
                f=(LUMEN_SEH_FRAME *)(uintptr_t)frame;
                next=f->record;
            } else if (disposition!=LUMEN_EXCEPTION_CONTINUE_SEARCH) {
                say("RtlUnwind: invalid handler disposition\n");
                ExitProcess(0xC0000026u);
            }
        }
        __asm__ volatile("movl %0,%%fs:0" :: "r"(next) : "memory");
        if (next==0xFFFFFFFFu || next<=frame) { frame=next; break; }
        frame=next;
    }
    if (target && !target_found) {
        say("RtlUnwind: target frame is not reachable\n");
        ExitProcess(0xC0000026u);
    }
    if (target) {
        rec->flags |= LUMEN_EXCEPTION_TARGET_UNWIND;
        /* TargetFrame may be the C++ establisher EBP (node+12), but FS:[0]
           must retain the actual registration subrecord address. */
        __asm__ volatile("movl %0,%%fs:0" :: "r"(target_node) : "memory");
    } else {
        DWORD sentinel=0xFFFFFFFFu;
        __asm__ volatile("movl %0,%%fs:0" :: "r"(sentinel) : "memory");
    }
    if (target_ip) {
        if (!target) { say("RtlUnwind: TargetIp requires TargetFrame\n"); ExitProcess(0xC0000026u); }
        say("RtlUnwind: resume ip=");say_hex((DWORD)(uintptr_t)target_ip);
        say(" value=");say_hex((DWORD)(uintptr_t)return_value);
        say(" ebp=");say_hex(resume_ebp);say(" esp=");say_hex(resume_esp);
        if(resume_ebp>=stack_limit+20u && resume_ebp<=stack_base-8u){
            DWORD caller_ret=*(volatile DWORD *)(uintptr_t)(resume_ebp+4u);
            say(" caller-ret=");say_hex(caller_ret);
            say(" saved-fs=");say_hex(*(volatile DWORD *)(uintptr_t)(resume_ebp-8u));
            say(" saved-ip=");say_hex(*(volatile DWORD *)(uintptr_t)(resume_ebp-4u));
            say(" saved-ebx=");say_hex(*(volatile DWORD *)(uintptr_t)(resume_ebp-12u));
            say(" saved-esi=");say_hex(*(volatile DWORD *)(uintptr_t)(resume_ebp-16u));
            say(" saved-edi=");say_hex(*(volatile DWORD *)(uintptr_t)(resume_ebp-20u));
            if(caller_ret>=0x10000u && caller_ret<0x70000000u){
                say(" ret-code=");
                for(DWORD bi=0;bi<12u;bi++){say_hex(*(volatile BYTE *)(uintptr_t)(caller_ret+bi));say(" ");}
            }
        }
        say("\n");
        if((DWORD)(uintptr_t)target_ip>=0x10000u && (DWORD)(uintptr_t)target_ip<0x70000000u){
            say("RtlUnwind: target-code=");
            for(DWORD bi=0;bi<16u;bi++){say_hex(*(volatile BYTE *)((uintptr_t)target_ip+bi));say(" ");}
            say("\n");
        }
        x86_unwind_resume((DWORD)(uintptr_t)target_ip,(DWORD)(uintptr_t)return_value,resume_ebx,resume_esi,resume_edi,resume_ebp,resume_esp);
    }
    return;
#else
    (void)target_frame;(void)target_ip;(void)exception_record;(void)return_value;
    ExitProcess(0xC0000026u);
#endif
}

#include "k32_file.inc"
#include "k32_obj.inc"
#include "k32_more.inc"
#include "k32_stubs.inc"