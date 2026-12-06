/* win32/w32_extra.c - advapi32.dll, ole32.dll, oleaut32.dll and user32.dll for Lumen (milestone 3). One source, built four times
 * with -DBUILD_ADVAPI32 / -DBUILD_OLE32 / -DBUILD_OLEAUT32 / -DBUILD_USER32. Original code, freestanding, single-threaded.
 * Each DLL is self-contained (no imports), because the loader does not resolve DLL-to-DLL imports yet.
 *
 * Scope is exactly what NVIDIA's setup.exe imports from these four DLLs, no more:
 *   advapi32: the registry (in memory), OpenProcessToken/GetTokenInformation (a fixed administrator token), LsaNtStatusToWinError
 *   ole32:    CoInitializeEx / CoUninitialize / CoInitializeSecurity as counters (there is no COM)
 *   oleaut32: BSTR and VARIANT basics, exported by the ordinals the installer uses (2 4 6 7 8 9)
 *   user32:   MessageBoxW as console text (there is no window system)
 *
 * Honest limits:
 *   - the registry lives in this process only: nothing is shared with other programs and nothing survives the process;
 *     deleted keys and replaced values leak (bump arena); security descriptors, notifications and last-write times do not exist;
 *     key enumeration is sorted case-insensitively, value enumeration is in creation order
 *   - the token is always "elevated administrator, session 0"; only a handful of information classes are answered
 *   - BSTRs are never freed individually; VariantClear does not destroy SAFEARRAYs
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
    uintptr_t v = (uintptr_t)h; uint64_t hi = v >> 32; uint32_t lo = (uint32_t)v;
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
#endif /* BUILD_ADVAPI32 */

#ifdef BUILD_OLE32
/* ========================================================================= ole32 ========================================================================= */
static int g_co_init;
EXPORT HRESULT CoInitializeEx(void *reserved, DWORD flags) { (void)reserved; (void)flags; return g_co_init++ ? 1 : 0; }      /* S_OK first time, S_FALSE after */
EXPORT void CoUninitialize(void) { if (g_co_init) g_co_init--; }
EXPORT HRESULT CoInitializeSecurity(void *sd, LONG nauth, void *authsvc, void *res1, DWORD authn, DWORD imp, void *authlist, DWORD caps, void *res3) {
    (void)sd; (void)nauth; (void)authsvc; (void)res1; (void)authn; (void)imp; (void)authlist; (void)caps; (void)res3;
    return 0;                                                                   /* there is no security layer to configure */
}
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
EXPORT void VariantInit(void *v) { memset(v, 0, 24); }                          /* ordinal 8: a VARIANT is 24 bytes on x64 */
EXPORT HRESULT VariantClear(void *v) {                                          /* ordinal 9 */
    if (!v) return (HRESULT)0x80070057;                                         /* E_INVALIDARG */
    uint16_t vt = *(uint16_t *)v, base = vt & 0x0FFF;
    int valid = base <= 14 || (base >= 16 && base <= 31) || base == 36 || (base >= 64 && base <= 72);     /* VT_EMPTY..VT_LPWSTR, VT_RECORD, VT_FILETIME..VT_CF-ish */
    if ((vt & 0x8000) || !valid) return (HRESULT)0x80020008;                    /* DISP_E_BADVARTYPE: validated before anything is touched */
    if (vt & 0x6000) { memset(v, 0, 24); return 0; }                            /* VT_BYREF: nothing is owned; VT_ARRAY: SAFEARRAY destruction is not available, the array leaks */
    switch (vt) {
    case 8: SysFreeString(*(BSTR *)((uint8_t *)v + 8)); break;                  /* VT_BSTR */
    case 9: case 13: {                                                          /* VT_DISPATCH / VT_UNKNOWN: Release() is vtable slot 2 */
        void *obj = *(void **)((uint8_t *)v + 8);
        if (obj) ((uint32_t (*)(void *))(*(void ***)obj)[2])(obj);
        break; }
    default: break;
    }
    memset(v, 0, 24);
    return 0;
}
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
#endif /* BUILD_USER32 */
