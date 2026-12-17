/* win32/w32_extra.c - advapi32.dll, ole32.dll, oleaut32.dll and user32.dll for Lumen (milestone 3). One source, built four times
 * with -DBUILD_ADVAPI32 / -DBUILD_OLE32 / -DBUILD_OLEAUT32 / -DBUILD_USER32. Original code, freestanding, single-threaded.
 * Each DLL is self-contained (no imports), because the loader does not resolve DLL-to-DLL imports yet.
 *
 * Scope is exactly what NVIDIA's setup.exe imports from these four DLLs, no more:
 *   advapi32: the registry (in memory), OpenProcessToken/GetTokenInformation (a fixed administrator token), LsaNtStatusToWinError
 *   ole32:    CoInitializeEx / CoUninitialize / CoInitializeSecurity as counters (there is no COM)
 *   oleaut32: BSTR and VARIANT basics, exported by the ordinals the installer uses (2 4 6 7 8 9 12 15 16 19 20 21 22 27 77)
 *   user32:   MessageBoxW as console text (there is no window system)
 *
 * Honest limits:
 *   - the registry lives in this process only: nothing is shared with other programs and nothing survives the process;
 *     deleted keys and replaced values leak (bump arena); security descriptors, notifications and last-write times do not exist;
 *     key enumeration is sorted case-insensitively, value enumeration is in creation order
 *   - the token is always "elevated administrator, session 0"; only a handful of information classes are answered
 *   - BSTRs are never freed individually; VariantClear does not destroy SAFEARRAYs; VariantChangeType covers scalar/BSTR conversions only (no dates, currency, decimals, arrays; floats via integer bit maths)
 *   - MessageBoxW cannot ask anything: it prints and returns the id of the default (first) button */
#include <stdint.h>
#include <stddef.h>
#include "../include/abi.h"

typedef void *HANDLE;
typedef uint32_t DWORD;
typedef int32_t LONG;
typedef int BOOL;
typedef uintptr_t SIZE_T;
typedef uint16_t WCHAR;
typedef uint8_t BYTE;
typedef int32_t HRESULT;
#if defined(__i386__)
#define EXPORT __declspec(dllexport) __attribute__((stdcall))
#else
#define EXPORT __declspec(dllexport)
#endif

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
void *memcpy(void *d, const void *s, size_t n) { void *r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory"); return r; }
void *memset(void *d, int c, size_t n) { void *r = d; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory"); return r; }
void *memmove(void *d, const void *s, size_t n) {
    if ((uintptr_t)d <= (uintptr_t)s || (uintptr_t)d >= (uintptr_t)s + n) return memcpy(d, s, n);
    void *r = d; d = (char *)d + n - 1; s = (const char *)s + n - 1;
    __asm__ volatile("std\n\trep movsb\n\tcld" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
static SIZE_T wlen(const WCHAR *s) { SIZE_T n = 0; while (s[n]) n++; return n; }

/* zeroed memory from a bump arena over sbrk (nothing is ever returned) */
static uintptr_t arena_cur, arena_end;
static void *xalloc(SIZE_T n) {
    n = (n + 15) & ~(SIZE_T)15;
    if (!n || n > 0x10000000ULL) return 0;
    for (;;) {
        if (arena_cur && arena_cur + n <= arena_end) { void *p = (void *)arena_cur; arena_cur += n; return p; }
        SIZE_T need = n < 65536 ? 65536 : (n + 4095) & ~(SIZE_T)4095;
        long long old = sc(SYS_SBRK, (long long)need, 0, 0);
        if (old == -1 || old == 0) return 0;
        if ((uintptr_t)old == arena_end) arena_end += need; else { arena_cur = (uintptr_t)old; arena_end = arena_cur + need; }
    }
}
#ifdef BUILD_ADVAPI32
/* ======================================================================== advapi32 ======================================================================== */
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_HANDLE 6
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_INVALID_PARAMETER 87
#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_MORE_DATA 234
#define ERROR_NO_MORE_ITEMS 259
#define ERROR_MR_MID_NOT_FOUND 317
#define ERROR_KEY_DELETED 1018
#define ERROR_UNSUPPORTED_TYPE 1630

typedef struct Val { struct Val *next; WCHAR *name; DWORD type, size; BYTE *data; } Val;
typedef struct Key { struct Key *parent, *child, *sibling; WCHAR *name; Val *vals, *vtail; DWORD nchild, nvals; int deleted; } Key;
typedef struct { DWORD lo, hi; } FILETIME_;
static Key roots[5];
static int roots_ready;
static Key *open_tab[64];                                   /* handle = 0x2000 + 4*index */
static const WCHAR emptyw[1] = {0};

static WCHAR lc(WCHAR c) { return (c >= 'A' && c <= 'Z') ? (WCHAR)(c + 32) : c; }
static int wcmpi(const WCHAR *a, const WCHAR *b) { while (*a && lc(*a) == lc(*b)) { a++; b++; } return (int)lc(*a) - (int)lc(*b); }
static WCHAR *wdup(const WCHAR *s) { SIZE_T n = wlen(s) + 1; WCHAR *p = xalloc(n * 2); if (p) memcpy(p, s, n * 2); return p; }
static void init_roots(void) {
    if (roots_ready) return;
    roots_ready = 1;
    roots[0].name = (WCHAR *)u"HKEY_CLASSES_ROOT"; roots[1].name = (WCHAR *)u"HKEY_CURRENT_USER"; roots[2].name = (WCHAR *)u"HKEY_LOCAL_MACHINE";
    roots[3].name = (WCHAR *)u"HKEY_USERS"; roots[4].name = (WCHAR *)u"HKEY_CURRENT_CONFIG";
}
/* HKEY -> Key. Predefined handles arrive sign-extended (0xFFFFFFFF80000002) on 64-bit Windows, so accept both forms. */
static Key *hk(void *h) {
    init_roots();
    uintptr_t v = (uintptr_t)h; uint64_t hi = (uint64_t)v >> 32; uint32_t lo = (uint32_t)v;     /* hi is 0 on x86, where a handle is only 32 bits wide */
    if ((hi == 0 || hi == 0xFFFFFFFFu) && lo >= 0x80000000u && lo <= 0x80000005u) {
        switch (lo - 0x80000000u) { case 0: return &roots[0]; case 1: return &roots[1]; case 2: return &roots[2]; case 3: return &roots[3]; case 5: return &roots[4]; }
        return 0;
    }
    if (v >= 0x2000 && v < 0x2000 + 4 * 64 && !((v - 0x2000) & 3)) return open_tab[(v - 0x2000) / 4];
    return 0;
}
static void *new_handle(Key *k) {
    for (int i = 0; i < 64; i++) if (!open_tab[i]) { open_tab[i] = k; return (void *)(uintptr_t)(0x2000 + 4 * i); }
    return 0;
}
static int next_comp(const WCHAR **p, WCHAR *out) {          /* 1 = got one, 0 = end, -1 = too long */
    const WCHAR *s = *p;
    while (*s == '\\') s++;
    if (!*s) { *p = s; return 0; }
    int n = 0;
    while (*s && *s != '\\') { if (n >= 255) return -1; out[n++] = *s++; }
    out[n] = 0; *p = s;
    return 1;
}
static Key *find_child(Key *k, const WCHAR *name) { for (Key *c = k->child; c; c = c->sibling) if (!wcmpi(c->name, name)) return c; return 0; }
static Key *make_child(Key *p, const WCHAR *name) {
    Key *c = xalloc(sizeof *c);
    if (!c) return 0;
    c->name = wdup(name); c->parent = p;
    if (!c->name) return 0;
    Key **pp = &p->child;
    while (*pp && wcmpi((*pp)->name, name) < 0) pp = &(*pp)->sibling;           /* keep children sorted */
    c->sibling = *pp; *pp = c; p->nchild++;
    return c;
}
/* walk a relative path below k; create missing keys when asked. Returns the key, or 0 with *err set. */
static Key *walk(Key *k, const WCHAR *sub, int create, int *created, DWORD *err) {
    WCHAR comp[256]; const WCHAR *p = sub ? sub : emptyw;
    if (created) *created = 0;
    for (;;) {
        int r = next_comp(&p, comp);
        if (r < 0) { *err = ERROR_INVALID_PARAMETER; return 0; }
        if (!r) return k;
        Key *c = find_child(k, comp);
        if (!c) {
            if (!create) { *err = ERROR_FILE_NOT_FOUND; return 0; }
            c = make_child(k, comp);
            if (!c) { *err = ERROR_NOT_ENOUGH_MEMORY; return 0; }
            if (created) *created = 1;
        }
        k = c;
    }
}
#define LIVE(k) do { if ((k)->deleted) return ERROR_KEY_DELETED; } while (0)

EXPORT LONG RegCreateKeyExW(void *hkey, const WCHAR *sub, DWORD res, WCHAR *cls, DWORD opts, DWORD sam, void *sa, void **out, DWORD *disp) {
    (void)res; (void)cls; (void)opts; (void)sam; (void)sa;
    Key *k = hk(hkey); DWORD err = 0; int created = 0;
    if (!k) return ERROR_INVALID_HANDLE;
    LIVE(k);
    if (!out) return ERROR_INVALID_PARAMETER;
    Key *t = walk(k, sub, 1, &created, &err);
    if (!t) return (LONG)err;
    void *h = new_handle(t);
    if (!h) return ERROR_NOT_ENOUGH_MEMORY;
    *out = h;
    if (disp) *disp = created ? 1 : 2;                                          /* REG_CREATED_NEW_KEY / REG_OPENED_EXISTING_KEY */
    return ERROR_SUCCESS;
}
EXPORT LONG RegOpenKeyExW(void *hkey, const WCHAR *sub, DWORD opts, DWORD sam, void **out) {
    (void)opts; (void)sam;
    Key *k = hk(hkey); DWORD err = 0;
    if (!k) return ERROR_INVALID_HANDLE;
    LIVE(k);
    if (!out) return ERROR_INVALID_PARAMETER;
    Key *t = walk(k, sub, 0, 0, &err);
    if (!t) return (LONG)err;
    void *h = new_handle(t);
    if (!h) return ERROR_NOT_ENOUGH_MEMORY;
    *out = h;
    return ERROR_SUCCESS;
}
EXPORT LONG RegOpenCurrentUser(DWORD sam, void **out) {
    (void)sam;
    init_roots();
    if (!out) return ERROR_INVALID_PARAMETER;
    void *h = new_handle(&roots[1]);
    if (!h) return ERROR_NOT_ENOUGH_MEMORY;
    *out = h;
    return ERROR_SUCCESS;
}
EXPORT LONG RegCloseKey(void *hkey) {
    uintptr_t v = (uintptr_t)hkey;
    if (hk(hkey) == 0) return ERROR_INVALID_HANDLE;
    if (v >= 0x2000 && v < 0x2000 + 4 * 64) open_tab[(v - 0x2000) / 4] = 0;      /* predefined keys: closing is a no-op */
    return ERROR_SUCCESS;
}
static Val *find_val(Key *k, const WCHAR *name) { if (!name) name = emptyw; for (Val *v = k->vals; v; v = v->next) if (!wcmpi(v->name, name)) return v; return 0; }
EXPORT LONG RegSetValueExW(void *hkey, const WCHAR *name, DWORD res, DWORD type, const BYTE *data, DWORD size) {
    (void)res;
    Key *k = hk(hkey);
    if (!k) return ERROR_INVALID_HANDLE;
    LIVE(k);
    if (!data && size) return ERROR_INVALID_PARAMETER;
    if (!name) name = emptyw;
    Val *v = find_val(k, name);
    BYTE *copy = size ? xalloc(size) : 0;
    if (size && !copy) return ERROR_NOT_ENOUGH_MEMORY;
    if (size) memcpy(copy, data, size);
    if (!v) {
        v = xalloc(sizeof *v);
        if (!v) return ERROR_NOT_ENOUGH_MEMORY;
        v->name = wdup(name);
        if (!v->name) return ERROR_NOT_ENOUGH_MEMORY;
        if (k->vtail) k->vtail->next = v; else k->vals = v;
        k->vtail = v; k->nvals++;
    }
    v->type = type; v->size = size; v->data = copy;
    return ERROR_SUCCESS;
}
EXPORT LONG RegQueryValueExW(void *hkey, const WCHAR *name, DWORD *res, DWORD *type, BYTE *data, DWORD *cb) {
    (void)res;
    Key *k = hk(hkey);
    if (!k) return ERROR_INVALID_HANDLE;
    LIVE(k);
    Val *v = find_val(k, name);
    if (!v) return ERROR_FILE_NOT_FOUND;
    if (type) *type = v->type;
    if (data && !cb) return ERROR_INVALID_PARAMETER;
    if (cb) {
        DWORD have = *cb;
        *cb = v->size;
        if (data) { if (have < v->size) return ERROR_MORE_DATA; if (v->size) memcpy(data, v->data, v->size); }
    }
    return ERROR_SUCCESS;
}
EXPORT LONG RegDeleteValueW(void *hkey, const WCHAR *name) {
    Key *k = hk(hkey);
    if (!k) return ERROR_INVALID_HANDLE;
    LIVE(k);
    if (!name) name = emptyw;
    Val *prev = 0;
    for (Val *v = k->vals; v; prev = v, v = v->next) if (!wcmpi(v->name, name)) {
        if (prev) prev->next = v->next; else k->vals = v->next;
        if (k->vtail == v) k->vtail = prev;
        k->nvals--;
        return ERROR_SUCCESS;
    }
    return ERROR_FILE_NOT_FOUND;
}
EXPORT LONG RegDeleteKeyW(void *hkey, const WCHAR *sub) {
    Key *k = hk(hkey); DWORD err = 0;
    if (!k) return ERROR_INVALID_HANDLE;
    LIVE(k);
    if (!sub || !sub[0]) return ERROR_INVALID_PARAMETER;
    Key *t = walk(k, sub, 0, 0, &err);
    if (!t) return (LONG)err;
    if (t == k || !t->parent) return ERROR_ACCESS_DENIED;
    if (t->nchild) return ERROR_ACCESS_DENIED;                                  /* a key with subkeys cannot be deleted this way */
    for (Key **pp = &t->parent->child; *pp; pp = &(*pp)->sibling) if (*pp == t) { *pp = t->sibling; break; }
    t->parent->nchild--; t->deleted = 1;
    return ERROR_SUCCESS;
}
/* RegDeleteTreeW recursively detaches a subtree. Existing handles to removed
 * descendants remain valid objects but report ERROR_KEY_DELETED. */
static void mark_tree_deleted(Key *k) {
    for (Key *c = k->child; c; c = c->sibling) mark_tree_deleted(c);
    k->deleted = 1;
}
EXPORT LONG RegDeleteTreeW(void *hkey, const WCHAR *sub) {
    Key *parent = hk(hkey); DWORD err = 0;
    if (!parent) return ERROR_INVALID_HANDLE;
    LIVE(parent);
    if (!sub || !sub[0]) {
        for (Key *c = parent->child; c; c = c->sibling) mark_tree_deleted(c);
        parent->child = 0; parent->nchild = 0;
        parent->vals = parent->vtail = 0; parent->nvals = 0;
        return ERROR_SUCCESS;
    }
    Key *t = walk(parent, sub, 0, 0, &err);
    if (!t) return (LONG)err;
    if (!t->parent) return ERROR_ACCESS_DENIED;
    Key *owner = t->parent;
    for (Key **pp = &owner->child; *pp; pp = &(*pp)->sibling) if (*pp == t) { *pp = t->sibling; break; }
    if (owner->nchild) owner->nchild--;
    mark_tree_deleted(t);
    return ERROR_SUCCESS;
}
EXPORT LONG RegFlushKey(void *hkey) { Key *k = hk(hkey); if (!k) return ERROR_INVALID_HANDLE; LIVE(k); return ERROR_SUCCESS; }
EXPORT LONG RegGetValueW(void *hkey, const WCHAR *sub, const WCHAR *name, DWORD flags, DWORD *type, void *data, DWORD *size) {
    Key *k = hk(hkey); DWORD err = 0;
    if (!k) return ERROR_INVALID_HANDLE;
    LIVE(k);
    if (sub && sub[0]) { k = walk(k, sub, 0, 0, &err); if (!k) return (LONG)err; }
    Val *v = find_val(k, name);
    if (!v) return ERROR_FILE_NOT_FOUND;
    if (flags & ~(0x0000FFFFu | 0x10000000u | 0x20000000u)) return ERROR_INVALID_PARAMETER;
    DWORD rt = flags & 0xFFFFu;
    if (rt && rt != 0xFFFFu) {
        DWORD bit = v->type == 0 ? 0x0001u : v->type == 1 ? 0x0002u : v->type == 2 ? 0x0004u :
                    v->type == 3 ? 0x0008u : v->type == 4 ? 0x0010u : v->type == 7 ? 0x0020u :
                    v->type == 11 ? 0x0040u : 0;
        if (!(rt & bit)) return ERROR_UNSUPPORTED_TYPE;
    }
    if (type) *type = v->type;
    if (!size) return data ? ERROR_INVALID_PARAMETER : ERROR_SUCCESS;
    DWORD cap = *size; *size = v->size;
    if (!data) return ERROR_SUCCESS;
    if (cap < v->size) return ERROR_MORE_DATA;
    if (v->size) memcpy(data, v->data, v->size);
    return ERROR_SUCCESS;
}

EXPORT LONG RegEnumKeyExW(void *hkey, DWORD idx, WCHAR *name, DWORD *cch, DWORD *res, WCHAR *cls, DWORD *cchcls, FILETIME_ *last) {
    (void)res;
    Key *k = hk(hkey);
    if (!k) return ERROR_INVALID_HANDLE;
    LIVE(k);
    if (!name || !cch) return ERROR_INVALID_PARAMETER;
    Key *c = k->child;
    for (DWORD i = 0; c && i < idx; i++) c = c->sibling;
    if (!c) return ERROR_NO_MORE_ITEMS;
    DWORD n = (DWORD)wlen(c->name);
    if (*cch < n + 1) { *cch = n; return ERROR_MORE_DATA; }
    memcpy(name, c->name, ((SIZE_T)n + 1) * 2); *cch = n;
    if (cls && cchcls && *cchcls) cls[0] = 0;
    if (cchcls) *cchcls = 0;
    if (last) { last->lo = 0; last->hi = 0; }
    return ERROR_SUCCESS;
}
/* RegEnumKeyW is the legacy four-argument form of RegEnumKeyExW. */
EXPORT LONG RegEnumKeyW(void *hkey, DWORD idx, WCHAR *name, DWORD cch) {
    return RegEnumKeyExW(hkey, idx, name, &cch, 0, 0, 0, 0);
}
EXPORT LONG RegEnumValueW(void *hkey, DWORD idx, WCHAR *name, DWORD *cch, DWORD *res, DWORD *type, BYTE *data, DWORD *cb) {
    (void)res;
    Key *k = hk(hkey);
    if (!k) return ERROR_INVALID_HANDLE;
    LIVE(k);
    if (!name || !cch) return ERROR_INVALID_PARAMETER;
    Val *v = k->vals;
    for (DWORD i = 0; v && i < idx; i++) v = v->next;
    if (!v) return ERROR_NO_MORE_ITEMS;
    DWORD n = (DWORD)wlen(v->name);
    if (*cch < n + 1) { *cch = n; return ERROR_MORE_DATA; }
    if (data && !cb) return ERROR_INVALID_PARAMETER;
    if (data && cb && *cb < v->size) { *cb = v->size; return ERROR_MORE_DATA; }
    memcpy(name, v->name, ((SIZE_T)n + 1) * 2); *cch = n;
    if (type) *type = v->type;
    if (cb) { *cb = v->size; if (data && v->size) memcpy(data, v->data, v->size); }
    return ERROR_SUCCESS;
}
EXPORT LONG RegQueryInfoKeyW(void *hkey, WCHAR *cls, DWORD *cchcls, DWORD *res, DWORD *nsub, DWORD *maxsub, DWORD *maxcls, DWORD *nval, DWORD *maxvname, DWORD *maxvdata, DWORD *secdesc, FILETIME_ *last) {
    (void)res;
    Key *k = hk(hkey);
    if (!k) return ERROR_INVALID_HANDLE;
    LIVE(k);
    DWORD ms = 0, mn = 0, md = 0;
    for (Key *c = k->child; c; c = c->sibling) { DWORD n = (DWORD)wlen(c->name); if (n > ms) ms = n; }
    for (Val *v = k->vals; v; v = v->next) { DWORD n = (DWORD)wlen(v->name); if (n > mn) mn = n; if (v->size > md) md = v->size; }
    if (cls && cchcls && *cchcls) cls[0] = 0;
    if (cchcls) *cchcls = 0;
    if (nsub) *nsub = k->nchild;
    if (maxsub) *maxsub = ms;
    if (maxcls) *maxcls = 0;
    if (nval) *nval = k->nvals;
    if (maxvname) *maxvname = mn;
    if (maxvdata) *maxvdata = md;
    if (secdesc) *secdesc = 0;
    if (last) { last->lo = 0; last->hi = 0; }
    return ERROR_SUCCESS;
}

#define TOKEN_HANDLE ((HANDLE)(uintptr_t)0x3000)
EXPORT BOOL OpenProcessToken(HANDLE proc, DWORD access, HANDLE *tok) {
    (void)access;
    if (proc != (HANDLE)(intptr_t)-1 || !tok) return 0;                         /* only the current-process pseudo handle exists */
    *tok = TOKEN_HANDLE;
    return 1;
}
EXPORT BOOL GetTokenInformation(HANDLE tok, DWORD cls, void *buf, DWORD len, DWORD *ret) {
    DWORD value;
    if (tok != TOKEN_HANDLE) return 0;
    switch (cls) {
    case 8:  value = 1; break;     /* TokenType: primary */
    case 12: value = 0; break;     /* TokenSessionId */
    case 18: value = 1; break;     /* TokenElevationType: default (not split) */
    case 20: value = 1; break;     /* TokenElevation: elevated */
    case 21: value = 0; break;     /* TokenHasRestrictions */
    case 26: value = 0; break;     /* TokenUIAccess */
    case 29: value = 0; break;     /* TokenIsAppContainer */
    default: return 0;             /* every other class (user, groups, privileges, ...) is not supported */
    }
    if (ret) *ret = 4;
    if (!buf || len < 4) return 0;
    *(DWORD *)buf = value;
    return 1;
}
EXPORT DWORD LsaNtStatusToWinError(LONG status) {
    switch ((uint32_t)status) {
    case 0x00000000u: return 0;
    case 0x80000005u: return ERROR_MORE_DATA;                                   /* STATUS_BUFFER_OVERFLOW */
    case 0xC0000005u: return 998;                                               /* access violation */
    case 0xC0000008u: return ERROR_INVALID_HANDLE;
    case 0xC000000Du: return ERROR_INVALID_PARAMETER;
    case 0xC0000022u: return ERROR_ACCESS_DENIED;
    case 0xC0000034u: return ERROR_FILE_NOT_FOUND;
    case 0xC000003Au: return 3;                                                 /* path not found */
    case 0xC0000035u: return 183;                                               /* already exists */
    default: return ERROR_MR_MID_NOT_FOUND;                                     /* what Windows returns for an unmapped status */
    }
}
#include "adv_stubs.inc"
#endif /* BUILD_ADVAPI32 */

#ifdef BUILD_OLE32
/* ========================================================================= ole32 =========================================================================
 * COM apartment bookkeeping and the process/task allocator.  Lumen currently
 * has no RPC transport or class-object activation service, so this is a real
 * local COM foundation, not a claim that arbitrary COM servers can be activated.
 */
#define S_OK_ ((HRESULT)0)
#define S_FALSE_ ((HRESULT)1)
#define E_POINTER_ ((HRESULT)0x80004003u)
#define E_INVALIDARG_ ((HRESULT)0x80070057u)
#define E_OUTOFMEMORY_ ((HRESULT)0x8007000Eu)
#define CO_E_NOTINITIALIZED_ ((HRESULT)0x800401F0u)
#define CO_E_ALREADYINITIALIZED_ ((HRESULT)0x800401F1u)
#define CO_E_INIT_TLS_ ((HRESULT)0x80004006u)
#define RPC_E_CHANGED_MODE_ ((HRESULT)0x80010106u)
#define RPC_E_TOO_LATE_ ((HRESULT)0x80010119u)
#define COINIT_APARTMENTTHREADED_ 2u
#define COINIT_DISABLE_OLE1DDE_ 4u
#define COINIT_SPEED_OVER_MEMORY_ 8u
#define MEMCTX_TASK_ 1u
static int g_co_init;
static DWORD g_co_flags;
static int g_co_security_set;

/* A small IMalloc-compatible arena allocator. Allocations are individually
 * tagged and sized; Free is accepted but storage is reclaimed with the
 * process arena, matching this OS's current bump-heap limitation. */
#define COM_ALLOC_MAGIC 0x434F4D41u
typedef struct { DWORD magic; DWORD size; } COM_ALLOC;
typedef struct IMalloc IMalloc;
typedef struct {
    HRESULT (__attribute__((stdcall)) *QueryInterface)(IMalloc *, const void *, void **);
    DWORD (__attribute__((stdcall)) *AddRef)(IMalloc *);
    DWORD (__attribute__((stdcall)) *Release)(IMalloc *);
    void *(__attribute__((stdcall)) *Alloc)(IMalloc *, SIZE_T);
    void *(__attribute__((stdcall)) *Realloc)(IMalloc *, void *, SIZE_T);
    void (__attribute__((stdcall)) *Free)(IMalloc *, void *);
    SIZE_T (__attribute__((stdcall)) *GetSize)(IMalloc *, void *);
    int (__attribute__((stdcall)) *DidAlloc)(IMalloc *, void *);
    void (__attribute__((stdcall)) *HeapMinimize)(IMalloc *);
} IMallocVtbl;
struct IMalloc { const IMallocVtbl *lpVtbl; };
static IMalloc g_task_malloc;
static DWORD g_task_malloc_refs = 1;
static COM_ALLOC *g_com_allocs[512];
static void *com_alloc(SIZE_T n) {
    if (n > 0x0FFFFFF0u) return 0;
    COM_ALLOC *h = xalloc(sizeof(COM_ALLOC) + (n ? n : 1));
    if (!h) return 0;
    unsigned slot=512; for(unsigned i=0;i<512;i++) if(!g_com_allocs[i]) {slot=i;break;}
    if(slot==512) return 0;
    h->magic = COM_ALLOC_MAGIC; h->size = (DWORD)n; g_com_allocs[slot]=h;
    return h + 1;
}
static COM_ALLOC *com_header(void *p) {
    if (!p) return 0;
    for (unsigned i=0;i<512;i++) if (g_com_allocs[i] && (void *)(g_com_allocs[i]+1)==p)
        return g_com_allocs[i]->magic==COM_ALLOC_MAGIC ? g_com_allocs[i] : 0;
    return 0;
}
static DWORD __attribute__((stdcall)) im_addref(IMalloc *self);
static HRESULT __attribute__((stdcall)) im_query(IMalloc *self, const void *iid, void **out) {
    (void)self; (void)iid;
    if (!out) return E_POINTER_;
    *out = &g_task_malloc; im_addref(&g_task_malloc); return S_OK_;
}
static DWORD __attribute__((stdcall)) im_addref(IMalloc *self) { (void)self; return ++g_task_malloc_refs; }
static DWORD __attribute__((stdcall)) im_release(IMalloc *self) { (void)self; if (g_task_malloc_refs > 1) --g_task_malloc_refs; return g_task_malloc_refs; }
static void * __attribute__((stdcall)) im_alloc(IMalloc *self, SIZE_T n) { (void)self; return com_alloc(n); }
static void * __attribute__((stdcall)) im_realloc(IMalloc *self, void *p, SIZE_T n) {
    (void)self; if (!p) return com_alloc(n); if (!n) return 0;
    COM_ALLOC *h = com_header(p); if (!h) return 0;
    void *q = com_alloc(n); if (!q) return 0;
    memcpy(q, p, h->size < n ? h->size : n); return q;
}
static void __attribute__((stdcall)) im_free(IMalloc *self, void *p) { (void)self; COM_ALLOC *h = com_header(p); if (h) h->magic = 0; }
static SIZE_T __attribute__((stdcall)) im_size(IMalloc *self, void *p) { (void)self; COM_ALLOC *h = com_header(p); return h ? h->size : (SIZE_T)-1; }
static int __attribute__((stdcall)) im_didalloc(IMalloc *self, void *p) { (void)self; return com_header(p) ? 1 : 0; }
static void __attribute__((stdcall)) im_minimize(IMalloc *self) { (void)self; }
static const IMallocVtbl g_imalloc_vtbl = {im_query,im_addref,im_release,im_alloc,im_realloc,im_free,im_size,im_didalloc,im_minimize};
static void com_init_allocator(void) { g_task_malloc.lpVtbl = &g_imalloc_vtbl; }

EXPORT HRESULT CoInitializeEx(void *reserved, DWORD flags) {
    if (reserved || (flags & ~(COINIT_APARTMENTTHREADED_|COINIT_DISABLE_OLE1DDE_|COINIT_SPEED_OVER_MEMORY_))) return E_INVALIDARG_;
    DWORD model = flags & COINIT_APARTMENTTHREADED_;
    if (g_co_init && model != g_co_flags) return RPC_E_CHANGED_MODE_;
    if (!g_co_init) g_co_flags = model;
    if (g_co_init == 0x7FFFFFFF) return CO_E_INIT_TLS_;
    g_co_init++;
    return g_co_init == 1 ? S_OK_ : S_FALSE_;
}
EXPORT HRESULT CoInitialize(const void *reserved) { return CoInitializeEx((void *)reserved, COINIT_APARTMENTTHREADED_); }
EXPORT void CoUninitialize(void) { if (g_co_init) { if (--g_co_init == 0) g_co_flags = 0; } }
/* OLE initialization is COM apartment initialization with OLE1 DDE disabled. */
EXPORT HRESULT OleInitialize(void *reserved) { return CoInitializeEx(reserved, COINIT_APARTMENTTHREADED_ | COINIT_DISABLE_OLE1DDE_); }
EXPORT void OleUninitialize(void) { CoUninitialize(); }

/* Parse the canonical GUID text form into the Windows in-memory GUID layout. */
static int guid_hex(WCHAR c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a') + 10;
    if (c >= 'A' && c <= 'F') return (int)(c - 'A') + 10;
    return -1;
}
EXPORT HRESULT IIDFromString(const WCHAR *text, void *iid) {
    if (!text || !iid) return E_POINTER_;
    const WCHAR *p = text;
    if (*p == '{') p++;
    unsigned char b[16];
    static const unsigned char sizes[5] = {4, 2, 2, 2, 6};
    for (int group = 0, pos = 0; group < 5; group++) {
        for (int j = 0; j < sizes[group]; j++, pos++) {
            int hi = guid_hex(p[0]), lo = guid_hex(p[1]);
            if (hi < 0 || lo < 0) return (HRESULT)0x800401F3u;
            b[pos] = (unsigned char)((hi << 4) | lo);
            p += 2;
        }
        if (group != 4) {
            if (*p++ != '-') return (HRESULT)0x800401F3u;
        }
    }
    if (*p == '}') p++;
    if (*p) return (HRESULT)0x800401F3u;
    unsigned char *out = (unsigned char *)iid;
    out[0]=b[3]; out[1]=b[2]; out[2]=b[1]; out[3]=b[0];
    out[4]=b[5]; out[5]=b[4]; out[6]=b[7]; out[7]=b[6];
    for (int i=8;i<16;i++) out[i]=b[i];
    return S_OK_;
}
EXPORT HRESULT CoInitializeSecurity(void *sd, LONG nauth, void *authsvc, void *res1, DWORD authn, DWORD imp, void *authlist, DWORD caps, void *res3) {
    if (!g_co_init) return CO_E_NOTINITIALIZED_;
    if (g_co_security_set) return RPC_E_TOO_LATE_;
    if (nauth < -1 || (nauth > 0 && !authsvc) || (nauth == 0 && authsvc)) return E_INVALIDARG_;
    (void)sd; (void)res1; (void)authn; (void)imp; (void)authlist; (void)caps; (void)res3;
    g_co_security_set = 1;
    return S_OK_;
}
/* Class-object registry. Nothing here activates COM servers, but installers (NVIDIA's NVI2.DLL among them) register their
 * class factories from DllMain and treat any failure as fatal, so a registration is accepted, kept and AddRef'ed, and
 * CoRevokeClassObject releases it again. */
#define CO_CLASS_MAX 64
typedef struct { void *unk; DWORD cookie; unsigned char clsid[16]; } co_class_t;
static co_class_t g_co_cls[CO_CLASS_MAX];
static DWORD g_co_cookie;
typedef DWORD (__attribute__((stdcall)) *co_unk_fn)(void *);
static void co_unk_call(void *unk, int slot) {                                   /* IUnknown slot 1 = AddRef, 2 = Release */
    co_unk_fn *vt = *(co_unk_fn **)unk;
    if (vt && vt[slot]) vt[slot](unk);
}
EXPORT HRESULT CoRegisterClassObject(const void *rclsid, void *punk, DWORD ctx, DWORD flags, DWORD *cookie) {
    (void)ctx; (void)flags;
    if (!cookie) return E_POINTER_;
    *cookie = 0;
    if (!rclsid || !punk) return E_INVALIDARG_;
    if (!g_co_init) return CO_E_NOTINITIALIZED_;
    for (int i = 0; i < CO_CLASS_MAX; i++) {
        if (g_co_cls[i].unk) continue;
        if (++g_co_cookie == 0) g_co_cookie = 1;
        g_co_cls[i].unk = punk; g_co_cls[i].cookie = g_co_cookie; memcpy(g_co_cls[i].clsid, rclsid, 16);
        co_unk_call(punk, 1);
        *cookie = g_co_cookie;
        return S_OK_;
    }
    return E_OUTOFMEMORY_;
}
EXPORT HRESULT CoRevokeClassObject(DWORD cookie) {
    for (int i = 0; i < CO_CLASS_MAX; i++) {
        if (!g_co_cls[i].unk || g_co_cls[i].cookie != cookie) continue;
        void *u = g_co_cls[i].unk; g_co_cls[i].unk = 0; g_co_cls[i].cookie = 0;
        co_unk_call(u, 2);
        return S_OK_;
    }
    return E_INVALIDARG_;
}
EXPORT HRESULT CoGetMalloc(DWORD context, IMalloc **out) {
    if (!out) return E_POINTER_;
    if (context != MEMCTX_TASK_) return E_INVALIDARG_;
    com_init_allocator(); *out = &g_task_malloc; im_addref(&g_task_malloc); return S_OK_;
}
EXPORT void *CoTaskMemAlloc(SIZE_T n) { return com_alloc(n); }
EXPORT void CoTaskMemFree(void *p) { im_free(&g_task_malloc, p); }
EXPORT void *CoTaskMemRealloc(void *p, SIZE_T n) { return im_realloc(&g_task_malloc, p, n); }
#include "ole_stubs.inc"
#endif /* BUILD_OLE32 */

#ifdef BUILD_OLEAUT32
/* ======================================================================== oleaut32 ======================================================================== */
/* Clang emits this MSVC-compatible marker when the DLL uses floating-point code. */
int _fltused = 0;
typedef WCHAR *BSTR;
EXPORT BSTR SysAllocStringLen(const WCHAR *s, unsigned len) {                   /* ordinal 4 */
    if (len > 0x3FFFFFF0u) return 0;
    uint8_t *p = xalloc(4 + (SIZE_T)len * 2 + 2);
    if (!p) return 0;
    *(DWORD *)p = len * 2;                                                      /* byte length lives just before the characters */
    if (s && len) memcpy(p + 4, s, (SIZE_T)len * 2);
    return (BSTR)(p + 4);                                                       /* NUL-terminated; zeroed memory already has the terminator */
}
EXPORT BSTR SysAllocString(const WCHAR *s) { return s ? SysAllocStringLen(s, (unsigned)wlen(s)) : 0; }      /* ordinal 2 */
EXPORT void SysFreeString(BSTR b) { (void)b; }                                  /* ordinal 6: the arena never reuses memory */
EXPORT unsigned SysStringLen(BSTR b) { return b ? *(DWORD *)((uint8_t *)b - 4) / 2 : 0; }
EXPORT HRESULT VarR4FromBool(int16_t value, float *out) { /* OLEAUT32 ordinal 76 */
    if (!out) return (HRESULT)0x80070057;
    *out = value ? -1.0f : 0.0f;
    return 0;
}
typedef struct { DWORD cElements; LONG lLbound; } LUMEN_SAFEARRAYBOUND;
typedef struct {
    uint16_t cDims, fFeatures;
    DWORD cbElements, cLocks;
    void *pvData;
    LUMEN_SAFEARRAYBOUND rgsabound[1];
} LUMEN_SAFEARRAY;
#define LUMEN_SA_MAGIC 0x53414645u
static DWORD sa_element_size(uint16_t vt) {
    switch (vt) {
    case 16: case 17: return 1;                          /* I1/UI1 */
    case 2: case 18: case 11: return 2;                  /* I2/UI2/VARIANT_BOOL */
    case 3: case 4: case 19: return 4;                   /* I4/R4/UI4 */
    case 5: case 7: case 6: case 20: case 21: return 8;  /* R8/DATE/CY/I8/UI8 */
    case 8: return sizeof(void *);                       /* BSTR */
    case 9: case 13: case 14: return sizeof(void *);     /* dispatch/unknown/decimal */
    case 12: return sizeof(void *) == 4 ? 16 : 24;       /* VARIANT */
    default: return 0;
    }
}
EXPORT void *SafeArrayCreate(uint16_t vt, DWORD dims, const LUMEN_SAFEARRAYBOUND *bounds) { /* ordinal 15 */
    if (!dims || dims > 8 || !bounds) return 0;
    DWORD elem = sa_element_size(vt);
    if (!elem) return 0;
    uint64_t count = 1;
    for (DWORD i = 0; i < dims; i++) {
        if (bounds[i].cElements && count > 0xFFFFFFFFu / bounds[i].cElements) return 0;
        count *= bounds[i].cElements;
    }
    if (count && elem > 0xFFFFFFFFu / count) return 0;
    SIZE_T bytes = (SIZE_T)count * elem;
    uint8_t *mem = xalloc(8 + sizeof(LUMEN_SAFEARRAY) + (SIZE_T)(dims - 1) * sizeof(LUMEN_SAFEARRAYBOUND));
    if (!mem) return 0;
    *(DWORD *)mem = LUMEN_SA_MAGIC;
    *(uint16_t *)(mem + 4) = vt;
    LUMEN_SAFEARRAY *sa = (LUMEN_SAFEARRAY *)(mem + 8);
    sa->cDims = (uint16_t)dims;
    sa->cbElements = elem;
    for (DWORD i = 0; i < dims; i++) sa->rgsabound[i] = bounds[dims - 1 - i];
    sa->pvData = bytes ? xalloc(bytes) : 0;
    if (bytes && !sa->pvData) return 0;
    return sa;
}
EXPORT HRESULT SafeArrayUnlock(void *array) { /* ordinal 22 */
    if (!array) return (HRESULT)0x80070057;
    LUMEN_SAFEARRAY *sa = (LUMEN_SAFEARRAY *)array;
    if (sa->cLocks == 0) return (HRESULT)0x8000FFFF;
    sa->cLocks--;
    return 0;
}
EXPORT HRESULT SafeArrayCopy(void *source, void **out) { /* ordinal 27 */
    if (!source || !out) return (HRESULT)0x80070057;
    LUMEN_SAFEARRAY *src = (LUMEN_SAFEARRAY *)source;
    if (src->cDims == 0 || src->cDims > 8 || !src->cbElements) return (HRESULT)0x8007000D;
    uint8_t *srcmem = (uint8_t *)source - 8;
    if (*(DWORD *)srcmem != LUMEN_SA_MAGIC) return (HRESULT)0x8007000D;
    uint16_t vt = *(uint16_t *)(srcmem + 4);
    uint64_t count = 1;
    for (DWORD i = 0; i < src->cDims; i++) {
        if (src->rgsabound[i].cElements && count > 0xFFFFFFFFu / src->rgsabound[i].cElements)
            return (HRESULT)0x8007000E;
        count *= src->rgsabound[i].cElements;
    }
    if (count && src->cbElements > 0xFFFFFFFFu / count) return (HRESULT)0x8007000E;
    SIZE_T bytes = (SIZE_T)count * src->cbElements;
    SIZE_T descsize = 8 + sizeof(LUMEN_SAFEARRAY) +
                      (SIZE_T)(src->cDims - 1) * sizeof(LUMEN_SAFEARRAYBOUND);
    uint8_t *mem = xalloc(descsize);
    if (!mem) return (HRESULT)0x8007000E;
    *(DWORD *)mem = LUMEN_SA_MAGIC;
    *(uint16_t *)(mem + 4) = vt;
    LUMEN_SAFEARRAY *dst = (LUMEN_SAFEARRAY *)(mem + 8);
    dst->cDims = src->cDims;
    dst->fFeatures = src->fFeatures;
    dst->cbElements = src->cbElements;
    dst->cLocks = 0;
    for (DWORD i = 0; i < src->cDims; i++) dst->rgsabound[i] = src->rgsabound[i];
    dst->pvData = bytes ? xalloc(bytes) : 0;
    if (bytes && !dst->pvData) return (HRESULT)0x8007000E;
    if (bytes && src->pvData) memcpy(dst->pvData, src->pvData, bytes);
    else if (bytes) return (HRESULT)0x8007000D;
    *out = dst;
    return 0;
}
EXPORT HRESULT SafeArrayDestroy(void *array) { /* ordinal 16; arena-backed allocations are reclaimed with the process */
    if (!array) return (HRESULT)0x80070057;
    LUMEN_SAFEARRAY *sa = array;
    if (sa->cDims == 0 || sa->cDims > 8 || !sa->cbElements) return (HRESULT)0x8007000D;
    sa->pvData = 0;
    sa->cDims = 0;
    return 0;
}
EXPORT HRESULT SafeArrayGetVartype(void *array, uint16_t *vt) { /* ordinal 77 */
    if (!array || !vt) return (HRESULT)0x80070057;
    uint8_t *mem = (uint8_t *)array - 8;
    if (*(DWORD *)mem != LUMEN_SA_MAGIC) return (HRESULT)0x8007000D;
    *vt = *(uint16_t *)(mem + 4);
    return 0;
}
#define LUMEN_VARIANT_SIZE (sizeof(void *) == 4 ? 16 : 24)                      /* a VARIANT is 16 bytes on x86, 24 on x64 */
EXPORT void VariantInit(void *v) { memset(v, 0, LUMEN_VARIANT_SIZE); }          /* ordinal 8 */
EXPORT HRESULT VariantClear(void *v) {                                          /* ordinal 9 */
    if (!v) return (HRESULT)0x80070057;                                         /* E_INVALIDARG */
    uint16_t vt = *(uint16_t *)v, base = vt & 0x0FFF;
    int valid = base <= 14 || (base >= 16 && base <= 31) || base == 36 || (base >= 64 && base <= 72);     /* VT_EMPTY..VT_LPWSTR, VT_RECORD, VT_FILETIME..VT_CF-ish */
    if ((vt & 0x8000) || !valid) return (HRESULT)0x80020008;                    /* DISP_E_BADVARTYPE: validated before anything is touched */
    if (vt & 0x6000) { memset(v, 0, LUMEN_VARIANT_SIZE); return 0; }                            /* VT_BYREF: nothing is owned; VT_ARRAY: SAFEARRAY destruction is not available, the array leaks */
    switch (vt) {
    case 8: SysFreeString(*(BSTR *)((uint8_t *)v + 8)); break;                  /* VT_BSTR */
    case 9: case 13: {                                                          /* VT_DISPATCH / VT_UNKNOWN: Release() is vtable slot 2 */
        void *obj = *(void **)((uint8_t *)v + 8);
        if (obj) ((uint32_t (*)(void *))(*(void ***)obj)[2])(obj);
        break; }
    default: break;
    }
    memset(v, 0, LUMEN_VARIANT_SIZE);
    return 0;
}
/* ---- SAFEARRAY: SafeArrayLock / GetUBound / GetLBound ---- */
static LUMEN_SAFEARRAY *sa_valid(void *array) {
    if (!array) return 0;
    LUMEN_SAFEARRAY *sa = (LUMEN_SAFEARRAY *)array;
    if (sa->cDims == 0 || sa->cDims > 8 || !sa->cbElements) return 0;
    if (*(DWORD *)((uint8_t *)array - 8) != LUMEN_SA_MAGIC) return 0;
    return sa;
}
EXPORT HRESULT SafeArrayLock(void *array) {                                      /* ordinal 21 */
    LUMEN_SAFEARRAY *sa = sa_valid(array);
    if (!sa) return (HRESULT)0x80070057;                                         /* E_INVALIDARG */
    if (sa->cLocks >= 0xFFFF) return (HRESULT)0x8000FFFF;                        /* E_UNEXPECTED: lock count overflow */
    sa->cLocks++;
    return 0;
}
/* rgsabound is stored rightmost-dimension-first (as SafeArrayCreate fills it), so 1-based dimension n lives at cDims - n */
EXPORT HRESULT SafeArrayGetLBound(void *array, DWORD dim, LONG *out) {           /* ordinal 20 */
    LUMEN_SAFEARRAY *sa = sa_valid(array);
    if (!sa || !out) return (HRESULT)0x80070057;
    if (dim < 1 || dim > sa->cDims) return (HRESULT)0x8002000B;                  /* DISP_E_BADINDEX */
    *out = sa->rgsabound[sa->cDims - dim].lLbound;
    return 0;
}
EXPORT HRESULT SafeArrayGetUBound(void *array, DWORD dim, LONG *out) {           /* ordinal 19 */
    LUMEN_SAFEARRAY *sa = sa_valid(array);
    if (!sa || !out) return (HRESULT)0x80070057;
    if (dim < 1 || dim > sa->cDims) return (HRESULT)0x8002000B;
    LUMEN_SAFEARRAYBOUND *b = &sa->rgsabound[sa->cDims - dim];
    *out = (LONG)((DWORD)b->lLbound + b->cElements - 1u);
    return 0;
}

/* ---- VariantChangeType (ordinal 12): scalar <-> scalar <-> BSTR for EMPTY, I1/I2/I4/I8/INT, UI1/UI2/UI4/UI8/UINT, R4, R8, BOOL, BSTR.
 * No floating-point instructions are used (user mode is built -mgeneral-regs-only, so FP maths would become soft-float library calls
 * that Lumen does not have): integers are int64 plus a flag for "unsigned and above INT64_MAX", and R4/R8 values are handled as IEEE-754
 * bit patterns with integer maths. Limits: no denormals; text <-> float handles plain decimal text between 1e-5 and 1e15 (15 digits for
 * R8, 7 for R4) when printing, and decimal text without a fractional part when parsing into a float (no exponent notation). */
#define VC_E_INVALIDARG ((HRESULT)0x80070057)
#define VC_E_OVERFLOW   ((HRESULT)0x8002000A)
#define VC_E_MISMATCH   ((HRESULT)0x80020005)
#define VC_E_BADVT      ((HRESULT)0x80020008)
#define VC_E_OOM        ((HRESULT)0x8007000E)
enum { VC_INT = 1, VC_FLT = 2, VC_STR = 3 };
#define FP_SIGN 0x8000000000000000ULL
#define FP_MANT 0x000FFFFFFFFFFFFFULL

static int vc_supported(uint16_t t) {
    switch (t) { case 0: case 2: case 3: case 4: case 5: case 8: case 11: case 16: case 17: case 18: case 19: case 20: case 21: case 22: case 23: return 1; }
    return 0;
}
/* double bits -> int64, round half to even; 0 on NaN/Inf/out of range */
static int fp_to_i64(uint64_t b, int64_t *out) {
    int neg = (int)(b >> 63), e = (int)((b >> 52) & 0x7FF);
    uint64_t m = b & FP_MANT, r;
    if (e == 0x7FF) return 0;
    if (e == 0) { *out = 0; return 1; }
    m |= 1ULL << 52;
    int sh = e - 1075;
    if (sh >= 0) { if (sh > 10) return 0; r = m << sh; }
    else {
        int rs = -sh;
        if (rs > 54) r = 0;
        else {
            r = m >> rs;
            uint64_t rem = m & ((1ULL << rs) - 1), half = 1ULL << (rs - 1);
            if (rem > half || (rem == half && (r & 1))) r++;
        }
    }
    if (neg) { if (r > 0x8000000000000000ULL) return 0; *out = (int64_t)(0 - r); }
    else { if (r > 0x7FFFFFFFFFFFFFFFULL) return 0; *out = (int64_t)r; }
    return 1;
}
/* magnitude (+ sign) -> double bits, round half to even */
static uint64_t i64_to_fp(uint64_t mag, int neg) {
    if (!mag) return 0;
    int msb = 63; while (!(mag >> msb)) msb--;
    int e = msb + 1023; uint64_t m;
    if (msb <= 52) m = mag << (52 - msb);
    else {
        int rs = msb - 52;
        m = mag >> rs;
        uint64_t rem = mag & ((1ULL << rs) - 1), half = 1ULL << (rs - 1);
        if (rem > half || (rem == half && (m & 1))) { m++; if (m >> 53) { m >>= 1; e++; } }
    }
    return (neg ? FP_SIGN : 0) | ((uint64_t)e << 52) | (m & FP_MANT);
}
static uint64_t f32_to_f64(uint32_t f) {
    uint64_t sign = (uint64_t)(f >> 31) << 63; uint32_t e = (f >> 23) & 0xFF, m = f & 0x7FFFFF;
    if (e == 0) return sign;                                                     /* zero (denormals flush to zero) */
    if (e == 0xFF) return sign | (0x7FFULL << 52) | ((uint64_t)m << 29);
    return sign | ((uint64_t)(e - 127 + 1023) << 52) | ((uint64_t)m << 29);
}
static int f64_to_f32(uint64_t b, uint32_t *out) {                               /* 0 when the value does not fit a float */
    uint32_t sign = (uint32_t)(b >> 63) << 31; int e = (int)((b >> 52) & 0x7FF);
    uint64_t m = b & FP_MANT;
    if (e == 0x7FF) return 0;
    if (e == 0) { *out = sign; return 1; }
    int de = e - 1023;
    if (de < -126) { *out = sign; return 1; }
    uint32_t m23 = (uint32_t)(m >> 29); uint64_t rem = m & ((1ULL << 29) - 1);
    if (rem > (1ULL << 28) || (rem == (1ULL << 28) && (m23 & 1))) { m23++; if (m23 >> 23) { m23 = 0; de++; } }
    if (de > 127) return 0;
    *out = sign | ((uint32_t)(de + 127) << 23) | m23;
    return 1;
}
static int vc_ieq(const WCHAR *s, const char *lit) {                             /* case-insensitive ASCII compare, surrounding blanks ignored */
    while (*s == ' ' || *s == '\t') s++;
    while (*lit) { WCHAR c = *s++; if (c >= 'A' && c <= 'Z') c += 32; if (c != (WCHAR)*lit++) return 0; }
    while (*s == ' ' || *s == '\t') s++;
    return *s == 0;
}
/* decimal text -> integer (a fraction is rounded half to even); 1 ok, 0 not a number, -1 overflow. *fracnz says a non-zero fraction was dropped */
static int vc_parse(const WCHAR *s, int64_t *iv, int *uns, int *fracnz) {
    int neg = 0, digits = 0, frac = 0, ovf = 0, f1 = 0, nfr = 0, restnz = 0;
    uint64_t u = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    for (;; s++) {
        if (*s >= '0' && *s <= '9') {
            unsigned dg = (unsigned)(*s - '0'); digits++;
            if (frac) { if (nfr++ == 0) f1 = (int)dg; else if (dg) restnz = 1; continue; }
            if (!ovf) { if (u > 0x1999999999999999ULL) ovf = 1; else { uint64_t n = u * 10; if (n + dg < n) ovf = 1; else u = n + dg; } }
        } else if (*s == '.' && !frac) frac = 1;
        else break;
    }
    while (*s == ' ' || *s == '\t') s++;
    if (*s || !digits) return 0;
    if (ovf) return -1;
    *fracnz = (f1 != 0 || restnz);
    if (f1 > 5 || (f1 == 5 && (restnz || (u & 1)))) { if (u == 0xFFFFFFFFFFFFFFFFULL) return -1; u++; }
    *uns = 0;
    if (neg) { if (u > 0x8000000000000000ULL) return -1; *iv = (int64_t)(0 - u); }
    else { *iv = (int64_t)u; *uns = u > 0x7FFFFFFFFFFFFFFFULL; }
    return 1;
}
static int u64_digits(uint64_t v, WCHAR *rev) {                                  /* decimal digits, least significant first; 16-bit limb division */
    uint16_t l[4]; l[0] = (uint16_t)v; l[1] = (uint16_t)(v >> 16); l[2] = (uint16_t)(v >> 32); l[3] = (uint16_t)(v >> 48);
    int n = 0;
    do {
        uint32_t rem = 0;
        for (int i = 3; i >= 0; i--) { uint32_t cur = (rem << 16) | l[i]; l[i] = (uint16_t)(cur / 10u); rem = cur % 10u; }
        rev[n++] = (WCHAR)('0' + rem);
    } while (l[0] | l[1] | l[2] | l[3]);
    return n;
}
static BSTR vc_fmt_int(uint64_t v, int neg) {
    WCHAR rev[24], out[24]; int n = u64_digits(v, rev), k = 0;
    if (neg) out[k++] = '-';
    while (n) out[k++] = rev[--n];
    return SysAllocStringLen(out, (unsigned)k);
}
/* double bits -> text with `sig` significant digits (round half up on the next digit), trailing zeros trimmed; 0 when out of the supported range */
static BSTR vc_fmt_fp(uint64_t b, int sig) {
    int neg = (int)(b >> 63), e = (int)((b >> 52) & 0x7FF);
    uint64_t m = b & FP_MANT, ip, rem = 0; int rs = 0;
    if (e == 0x7FF) return 0;
    if (e == 0) return SysAllocString(u"0");
    m |= 1ULL << 52;
    int sh = e - 1075;
    if (sh >= 0) { if (sh > 10) return 0; ip = m << sh; }
    else {
        rs = -sh;
        if (rs > 70) return 0;                                                   /* below 1e-5 */
        if (rs > 60) { m >>= (rs - 60); rs = 60; }
        ip = m >> rs; rem = m & ((1ULL << rs) - 1);
    }
    if (ip >= 1000000000000000ULL) return 0;
    WCHAR rev[24]; int in0 = u64_digits(ip, rev);
    uint8_t fr[28]; memset(fr, 0, sizeof fr);
    if (rs) {                                                                    /* exact fraction digits: rem < 2^rs <= 2^60, so rem * 10 never overflows */
        uint64_t mask = (1ULL << rs) - 1;
        for (int i = 0; i < 26; i++) { rem *= 10; fr[i] = (uint8_t)(rem >> rs); rem &= mask; }
    }
    int z = 0; if (!ip) { while (z < 26 && fr[z] == 0) z++; }                    /* below 1: leading zeros are not significant digits */
    int maxf = ip ? sig - in0 : z + sig; if (maxf < 0) maxf = 0; if (maxf > 24) maxf = 24;
    if (rs && fr[maxf] >= 5) {                                                   /* round half up on the next digit; a carry can reach the integer part */
        int i = maxf - 1;
        for (; i >= 0; i--) { if (++fr[i] < 10) break; fr[i] = 0; }
        if (i < 0) { ip++; in0 = u64_digits(ip, rev); }
    }
    for (int i = maxf; i < 26; i++) fr[i] = 0;
    WCHAR out[64]; int k = 0, n = in0, nz = 0;
    for (int i = 0; i < 26; i++) if (fr[i]) nz = 1;
    if (neg && (ip || nz)) out[k++] = '-';
    while (n) out[k++] = rev[--n];
    int last = 26; while (last > 0 && fr[last - 1] == 0) last--;
    if (last) { out[k++] = '.'; for (int i = 0; i < last; i++) out[k++] = (WCHAR)('0' + fr[i]); }
    return SysAllocStringLen(out, (unsigned)k);
}

EXPORT HRESULT VariantChangeType(void *dest, const void *src, uint16_t flags, uint16_t vt) {   /* ordinal 12 */
    (void)flags;
    if (!dest || !src) return VC_E_INVALIDARG;
    uint16_t st = *(const uint16_t *)src, sb = st & 0xFFF;
    if ((st & 0x8000) || (vt & 0xF000)) return VC_E_BADVT;
    int same = (sb == vt);                                                       /* a BYREF source of the same base type is dereferenced and copied */
    if ((st & 0x3000) || (!same && !vc_supported(vt))) return VC_E_MISMATCH;      /* arrays/vectors, or a destination type we cannot build */
    if (same && !vc_supported(vt) && vt != 1 && vt != 6 && vt != 7 && vt != 9 && vt != 13) return VC_E_MISMATCH;
    uint8_t tmp[24]; memset(tmp, 0, sizeof tmp);
    *(uint16_t *)tmp = vt;
    uint8_t *dd = tmp + 8;
    const uint8_t *sd = (const uint8_t *)src + 8;
    if (st & 0x4000) { sd = *(const uint8_t *const *)sd; if (!sd) return VC_E_INVALIDARG; }

    if (same) {                                                                  /* same type: duplicate the value */
        switch (vt) {
        case 8: { BSTR bs = *(BSTR const *)sd; if (bs) { bs = SysAllocStringLen(bs, SysStringLen(bs)); if (!bs) return VC_E_OOM; } *(BSTR *)dd = bs; break; }
        case 9: case 13: { void *o = *(void *const *)sd; if (o) ((uint32_t (*)(void *))(*(void ***)o)[1])(o); *(void **)dd = o; break; }   /* AddRef */
        case 0: case 1: break;
        case 16: case 17: *dd = *sd; break;
        case 2: case 11: case 18: *(uint16_t *)dd = *(const uint16_t *)sd; break;
        case 3: case 4: case 19: case 22: case 23: *(uint32_t *)dd = *(const uint32_t *)sd; break;
        default: *(uint64_t *)dd = *(const uint64_t *)sd; break;
        }
        goto commit;
    }

    int kind = VC_INT, uns = 0, fracnz = 0; int64_t iv = 0; uint64_t fb = 0; const WCHAR *str = 0;
    static const WCHAR empty[1] = { 0 };
    switch (sb) {                                                                /* load the source */
    case 0: break;
    case 2: iv = *(const int16_t *)sd; break;
    case 11: iv = *(const int16_t *)sd ? -1 : 0; break;
    case 16: iv = *(const int8_t *)sd; break;
    case 17: iv = *sd; break;
    case 18: iv = *(const uint16_t *)sd; break;
    case 3: case 22: iv = *(const int32_t *)sd; break;
    case 19: case 23: iv = (int64_t)*(const uint32_t *)sd; break;
    case 20: iv = *(const int64_t *)sd; break;
    case 21: iv = (int64_t)*(const uint64_t *)sd; uns = 1; break;
    case 4: kind = VC_FLT; fb = f32_to_f64(*(const uint32_t *)sd); break;
    case 5: kind = VC_FLT; fb = *(const uint64_t *)sd; break;
    case 8: kind = VC_STR; str = *(BSTR const *)sd; if (!str) str = empty; break;
    default: return VC_E_MISMATCH;
    }
    int big = uns && iv < 0;                                                     /* an unsigned 64-bit value above INT64_MAX */

    if (vt == 8) {                                                               /* to BSTR */
        BSTR out = 0;
        if (sb == 0) out = SysAllocStringLen(0, 0);
        else if (sb == 11) out = SysAllocString(iv ? u"True" : u"False");
        else if (kind == VC_INT) out = vc_fmt_int(big ? (uint64_t)iv : (iv < 0 ? (uint64_t)0 - (uint64_t)iv : (uint64_t)iv), !big && iv < 0);
        else { out = vc_fmt_fp(fb, sb == 4 ? 7 : 15); if (!out) return VC_E_MISMATCH; }
        if (!out) return VC_E_OOM;
        *(BSTR *)dd = out; goto commit;
    }
    if (kind == VC_STR) {                                                        /* parse the text; a bool target also takes True/False */
        if (vt == 11 && vc_ieq(str, "true")) { iv = -1; kind = VC_INT; }
        else if (vt == 11 && vc_ieq(str, "false")) { iv = 0; kind = VC_INT; }
        else {
            int pr = vc_parse(str, &iv, &uns, &fracnz);
            if (pr < 0) return VC_E_OVERFLOW;
            if (!pr || ((vt == 4 || vt == 5) && fracnz)) return VC_E_MISMATCH;   /* fractions into a float need decimal->binary rounding: not supported */
            kind = VC_INT; big = uns && iv < 0;
        }
    }
    if (vt == 4 || vt == 5) {                                                    /* to float */
        if (kind == VC_INT) fb = i64_to_fp(big ? (uint64_t)iv : (iv < 0 ? (uint64_t)0 - (uint64_t)iv : (uint64_t)iv), !big && iv < 0);
        if (vt == 4) { uint32_t f; if (!f64_to_f32(fb, &f)) return VC_E_OVERFLOW; *(uint32_t *)dd = f; }
        else *(uint64_t *)dd = fb;
        goto commit;
    }
    if (kind == VC_FLT) { if (!fp_to_i64(fb, &iv)) return VC_E_OVERFLOW; big = 0; }
    int64_t lo, hi;
    switch (vt) {                                                                /* to an integer type */
    case 0: return VC_E_MISMATCH;
    case 11: *(int16_t *)dd = (iv != 0 || big) ? -1 : 0; goto commit;
    case 2: lo = -32768; hi = 32767; break;
    case 16: lo = -128; hi = 127; break;
    case 17: lo = 0; hi = 255; break;
    case 18: lo = 0; hi = 65535; break;
    case 3: case 22: lo = -2147483647LL - 1; hi = 2147483647LL; break;
    case 19: case 23: lo = 0; hi = 4294967295LL; break;
    case 20: lo = (-9223372036854775807LL - 1); hi = 9223372036854775807LL; break;
    case 21: lo = 0; hi = 9223372036854775807LL; break;
    default: return VC_E_MISMATCH;
    }
    if (vt == 21 && big) { *(uint64_t *)dd = (uint64_t)iv; goto commit; }
    if (big || iv < lo || iv > hi) return VC_E_OVERFLOW;
    switch (vt) {
    case 16: case 17: *dd = (uint8_t)iv; break;
    case 2: case 18: *(uint16_t *)dd = (uint16_t)iv; break;
    case 3: case 22: case 19: case 23: *(uint32_t *)dd = (uint32_t)iv; break;
    default: *(uint64_t *)dd = (uint64_t)iv; break;
    }
commit:
    VariantClear(dest);                                                          /* the result is complete: now release what dest held (a bad vt in dest is ignored) */
    memcpy(dest, tmp, LUMEN_VARIANT_SIZE);
    return 0;
}
#include "oa_stubs.inc"
#endif /* BUILD_OLEAUT32 */

#ifdef BUILD_USER32
/* ========================================================================= user32 ======================================================================== */
static int to_utf8(const WCHAR *s, char *out, int cap) {
    int o = 0;
    for (SIZE_T i = 0; s[i];) {
        uint32_t c = s[i++];
        if (c >= 0xD800 && c <= 0xDBFF && s[i] >= 0xDC00 && s[i] <= 0xDFFF) { c = 0x10000 + ((c - 0xD800) << 10) + (s[i] - 0xDC00); i++; }
        else if (c >= 0xD800 && c <= 0xDFFF) c = 0xFFFD;
        uint8_t t[4]; int n;
        if (c < 0x80) { t[0] = (uint8_t)c; n = 1; }
        else if (c < 0x800) { t[0] = (uint8_t)(0xC0 | (c >> 6)); t[1] = (uint8_t)(0x80 | (c & 0x3F)); n = 2; }
        else if (c < 0x10000) { t[0] = (uint8_t)(0xE0 | (c >> 12)); t[1] = (uint8_t)(0x80 | ((c >> 6) & 0x3F)); t[2] = (uint8_t)(0x80 | (c & 0x3F)); n = 3; }
        else { t[0] = (uint8_t)(0xF0 | (c >> 18)); t[1] = (uint8_t)(0x80 | ((c >> 12) & 0x3F)); t[2] = (uint8_t)(0x80 | ((c >> 6) & 0x3F)); t[3] = (uint8_t)(0x80 | (c & 0x3F)); n = 4; }
        if (o + n >= cap) break;
        for (int k = 0; k < n; k++) out[o++] = (char)t[k];
    }
    out[o] = 0;
    return o;
}
static void out_str(const char *s) { int n = 0; while (s[n]) n++; if (n) sc(SYS_WRITE, (long long)s, n, 0); }
EXPORT int MessageBoxW(HANDLE owner, const WCHAR *text, const WCHAR *caption, unsigned type) {
    (void)owner;
    char b[1024];
    out_str("[MessageBox] ");
    if (caption) { to_utf8(caption, b, sizeof b); out_str(b); }
    out_str(": ");
    if (text) { to_utf8(text, b, sizeof b); out_str(b); }
    out_str("\n");
    switch (type & 0xF) {                       /* no window system: answer as if the user pressed the default (first) button */
    case 0: case 1: return 1;                   /* MB_OK, MB_OKCANCEL -> IDOK */
    case 2: return 3;                           /* MB_ABORTRETRYIGNORE -> IDABORT */
    case 3: case 4: return 6;                   /* MB_YESNOCANCEL, MB_YESNO -> IDYES */
    case 5: return 4;                           /* MB_RETRYCANCEL -> IDRETRY */
    case 6: return 2;                           /* MB_CANCELTRYCONTINUE -> IDCANCEL */
    default: return 1;
    }
}
#include "usr_stubs.inc"
#endif /* BUILD_USER32 */