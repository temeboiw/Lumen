/* win32/k32_obj.inc - PE resources, events and mutexes, FormatMessage (milestone 2c). #included after k32_file.inc, so it shares
 * the handle table (FH/fh_alloc/fh_get) and the other helpers. Original code.
 *
 * Honest limits:
 *   - resources: read from the program's own image or kernel32.dll (the only modules that exist); language choice for
 *     "neutral" lookups prefers language 0, then 0x0409, then the first one present
 *   - events/mutexes are process-local (names are accepted and ignored) and there is one thread: waiting on an unsignaled
 *     event with a finite timeout sleeps and times out; waiting on it with INFINITE would hang forever, so it fails instead
 *   - FormatMessage: system messages use Lumen's own short wording for ~30 common error codes (not Windows' text);
 *     inserts support %1..%99 with %s %S %d %u %x %X %c plus width/'-'/'0'; floats are not supported; the language and
 *     MAX_WIDTH arguments are ignored; output is limited to 4096 UTF-16 units */
#define ERROR_NOT_OWNER 288
#define ERROR_MR_MID_NOT_FOUND 317
#define ERROR_RESOURCE_DATA_NOT_FOUND 1812
#define ERROR_RESOURCE_TYPE_NOT_FOUND 1813
#define ERROR_RESOURCE_NAME_NOT_FOUND 1814
#define ERROR_RESOURCE_LANG_NOT_FOUND 1815

/* ---------------- PE resources ---------------- */
typedef struct { DWORD chars, stamp; WORD major, minor, nnamed, nid; } RESDIR;      /* 16 bytes */
typedef struct { DWORD name, off; } RESENT;                                         /* 8 bytes */
typedef struct { DWORD rva, size, codepage, reserved; } RESDATA;                    /* 16 bytes */
typedef struct { int is_id; DWORD id; const WCHAR *str; } RESKEY;

static int res_module(HANDLE m, uintptr_t *base) {
    if (!m) m = (HANDLE)EXE_BASE;
    if ((uintptr_t)m == EXE_BASE || (uintptr_t)m == SELF_BASE) { *base = (uintptr_t)m; return 1; }
    g_last_error = ERROR_MOD_NOT_FOUND;
    return 0;
}
static int res_section(uintptr_t base, const uint8_t **rs, DWORD *size) {
    const uint8_t *nt = pe_nt(base);
    if (!nt) { g_last_error = ERROR_MOD_NOT_FOUND; return 0; }
    DWORD rva = *(const DWORD *)(nt + 24 + 112 + 2 * 8), sz = *(const DWORD *)(nt + 24 + 112 + 2 * 8 + 4);
    if (!rva || sz < sizeof(RESDIR)) { g_last_error = ERROR_RESOURCE_DATA_NOT_FOUND; return 0; }
    *rs = (const uint8_t *)base + rva; *size = sz;
    return 1;
}
static void res_key(RESKEY *k, const WCHAR *p) {
    uintptr_t v = (uintptr_t)p;
    k->str = 0; k->id = 0;
    if (v < 0x10000) { k->is_id = 1; k->id = (DWORD)v; return; }                    /* MAKEINTRESOURCE */
    if (p[0] == '#') {                                                              /* "#123" means the integer id 123 */
        DWORD n = 0; int i = 1, ok = p[1] != 0;
        for (; p[i]; i++) { if (p[i] < '0' || p[i] > '9') { ok = 0; break; } n = n * 10 + (DWORD)(p[i] - '0'); }
        if (ok) { k->is_id = 1; k->id = n; return; }
    }
    k->is_id = 0; k->str = p;
}
static WCHAR lc16(WCHAR c) { return (c >= 'A' && c <= 'Z') ? (WCHAR)(c + 32) : c; }
static const RESENT *res_find(const uint8_t *rs, DWORD size, DWORD dir_off, const RESKEY *k) {
    if ((uint64_t)dir_off + sizeof(RESDIR) > size) return 0;
    const RESDIR *d = (const RESDIR *)(rs + dir_off);
    DWORD total = (DWORD)d->nnamed + d->nid;
    if ((uint64_t)dir_off + sizeof(RESDIR) + (uint64_t)total * sizeof(RESENT) > size) return 0;
    const RESENT *e = (const RESENT *)(rs + dir_off + sizeof(RESDIR));
    for (DWORD i = 0; i < total; i++) {
        int named = i < d->nnamed;
        if (k->is_id) { if (!named && e[i].name == k->id) return &e[i]; continue; }
        if (!named || !(e[i].name & 0x80000000u)) continue;
        DWORD so = e[i].name & 0x7FFFFFFFu;
        if ((uint64_t)so + 2 > size) continue;
        DWORD len = *(const WORD *)(rs + so);
        if ((uint64_t)so + 2 + (uint64_t)len * 2 > size) continue;
        const WCHAR *s = (const WCHAR *)(rs + so + 2), *w = k->str;
        DWORD j = 0;
        while (j < len && w[j] && lc16(s[j]) == lc16(w[j])) j++;
        if (j == len && !w[j]) return &e[i];
    }
    return 0;
}
EXPORT HANDLE FindResourceExW(HANDLE mod, const WCHAR *type, const WCHAR *name, WORD lang) {
    uintptr_t base; const uint8_t *rs; DWORD size;
    if (!res_module(mod, &base) || !res_section(base, &rs, &size)) return 0;
    RESKEY kt, kn;
    if (!type || !name) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    res_key(&kt, type); res_key(&kn, name);
    const RESENT *te = res_find(rs, size, 0, &kt);
    if (!te || !(te->off & 0x80000000u)) { g_last_error = ERROR_RESOURCE_TYPE_NOT_FOUND; return 0; }
    const RESENT *ne = res_find(rs, size, te->off & 0x7FFFFFFFu, &kn);
    if (!ne || !(ne->off & 0x80000000u)) { g_last_error = ERROR_RESOURCE_NAME_NOT_FOUND; return 0; }
    DWORD lo = ne->off & 0x7FFFFFFFu;
    if ((uint64_t)lo + sizeof(RESDIR) > size) { g_last_error = ERROR_RESOURCE_NAME_NOT_FOUND; return 0; }
    const RESDIR *ld = (const RESDIR *)(rs + lo);
    DWORD total = (DWORD)ld->nnamed + ld->nid;
    if (!total || (uint64_t)lo + sizeof(RESDIR) + (uint64_t)total * sizeof(RESENT) > size) { g_last_error = ERROR_RESOURCE_NAME_NOT_FOUND; return 0; }
    const RESENT *le = (const RESENT *)(rs + lo + sizeof(RESDIR)), *pick = 0;
    if (lang) { for (DWORD i = 0; i < total; i++) if (i >= ld->nnamed && le[i].name == lang) pick = &le[i]; if (!pick) { g_last_error = ERROR_RESOURCE_LANG_NOT_FOUND; return 0; } }
    else {
        for (DWORD i = ld->nnamed; i < total && !pick; i++) if (le[i].name == 0) pick = &le[i];
        for (DWORD i = ld->nnamed; i < total && !pick; i++) if (le[i].name == 0x0409) pick = &le[i];
        if (!pick) pick = &le[0];
    }
    if (pick->off & 0x80000000u) { g_last_error = ERROR_RESOURCE_LANG_NOT_FOUND; return 0; }      /* a deeper level than type/name/language */
    if ((uint64_t)pick->off + sizeof(RESDATA) > size) { g_last_error = ERROR_RESOURCE_DATA_NOT_FOUND; return 0; }
    return (HANDLE)(rs + pick->off);
}
EXPORT HANDLE FindResourceW(HANDLE mod, const WCHAR *name, const WCHAR *type) { return FindResourceExW(mod, type, name, 0); }
static const RESDATA *res_data(HANDLE mod, HANDLE hres, uintptr_t *base) {                   /* validate that hres points into this module's resource section */
    const uint8_t *rs; DWORD size;
    if (!res_module(mod, base) || !res_section(*base, &rs, &size)) return 0;
    if ((const uint8_t *)hres < rs || (const uint8_t *)hres + sizeof(RESDATA) > rs + size) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    return (const RESDATA *)hres;
}
EXPORT HANDLE LoadResource(HANDLE mod, HANDLE hres) { uintptr_t base; const RESDATA *d = res_data(mod, hres, &base); return d ? (HANDLE)(base + d->rva) : 0; }
EXPORT LPVOID LockResource(HANDLE hglobal) { return hglobal; }
EXPORT DWORD SizeofResource(HANDLE mod, HANDLE hres) { uintptr_t base; const RESDATA *d = res_data(mod, hres, &base); return d ? d->size : 0; }

/* ---------------- events and mutexes ---------------- */
#define FK_EVENT 4
#define FK_MUTEX 5
EXPORT HANDLE CreateEventW(void *sa, BOOL manual, BOOL initial, const WCHAR *name) {
    (void)sa; (void)name;
    HANDLE h; FH *f = fh_alloc(&h);
    if (!f) return 0;
    f->kind = FK_EVENT; f->fd = -1; f->root = manual ? 1 : 0; f->idx = initial ? 1 : 0;
    return h;
}
EXPORT BOOL SetEvent(HANDLE h) { FH *f = fh_get(h, FK_EVENT); if (!f) { g_last_error = ERROR_INVALID_HANDLE; return 0; } __atomic_store_n(&f->idx,1,__ATOMIC_RELEASE); return 1; }
EXPORT BOOL ResetEvent(HANDLE h) { FH *f = fh_get(h, FK_EVENT); if (!f) { g_last_error = ERROR_INVALID_HANDLE; return 0; } __atomic_store_n(&f->idx,0,__ATOMIC_RELEASE); return 1; }
EXPORT HANDLE CreateMutexW(void *sa, BOOL initial_owner, const WCHAR *name) {
    (void)sa; (void)name;
    HANDLE h; FH *f = fh_alloc(&h);
    if (!f) return 0;
    f->kind = FK_MUTEX; f->fd = -1;
    if (initial_owner) { f->owner = GetCurrentThreadId(); f->recursion = 1; }
    return h;
}
EXPORT BOOL ReleaseMutex(HANDLE h) {
    FH *f=fh_get(h,FK_MUTEX); if(!f){g_last_error=ERROR_INVALID_HANDLE;return 0;}
    DWORD tid=GetCurrentThreadId(); if(f->owner!=tid||!f->recursion){g_last_error=ERROR_NOT_OWNER;return 0;}
    if(--f->recursion==0)__atomic_store_n(&f->owner,0,__ATOMIC_RELEASE); return 1;
}
static DWORD wait_event(FH *f,DWORD ms) {
    ULONGLONG start=(ULONGLONG)sc(SYS_TICKS,0,0,0);
    for(;;){
        int ready=f->root?__atomic_load_n(&f->idx,__ATOMIC_ACQUIRE):__atomic_exchange_n(&f->idx,0,__ATOMIC_ACQ_REL);
        if(ready)return 0;
        ULONGLONG now=(ULONGLONG)sc(SYS_TICKS,0,0,0);
        if(!ms||(ms!=0xFFFFFFFFu&&now-start>=ms))return 0x102;
        sc(SYS_SLEEP,1,0,0);
    }
}
static DWORD wait_mutex(FH *f,DWORD ms) {
    DWORD tid=GetCurrentThreadId(); ULONGLONG start=(ULONGLONG)sc(SYS_TICKS,0,0,0);
    for(;;){
        if(__atomic_load_n(&f->owner,__ATOMIC_ACQUIRE)==tid){f->recursion++;return 0;}
        uint32_t expected=0;
        if(__atomic_compare_exchange_n(&f->owner,&expected,tid,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)){f->recursion=1;return 0;}
        ULONGLONG now=(ULONGLONG)sc(SYS_TICKS,0,0,0);
        if(!ms||(ms!=0xFFFFFFFFu&&now-start>=ms))return 0x102;
        sc(SYS_SLEEP,1,0,0);
    }
}
EXPORT DWORD WaitForSingleObject(HANDLE h,DWORD ms) {
    if(is_thread_handle(h)){
        long long r=sc(SYS_THREAD_WAIT,thread_handle_id(h),ms,0);
        if(r==0)return 0; if(r==-2)return 0x102; g_last_error=ERROR_INVALID_HANDLE;return 0xFFFFFFFFu;
    }
    FH *f=fh_get(h,0); if(f&&f->kind==FK_MUTEX)return wait_mutex(f,ms);
    if(f&&f->kind==FK_EVENT)return wait_event(f,ms);
    g_last_error=ERROR_INVALID_HANDLE;return 0xFFFFFFFFu;
}

/* ---------------- FormatMessage ---------------- */
static const struct { DWORD code; const char *text; } sysmsg[] = {
    {0, "The operation succeeded."}, {1, "Invalid function."}, {2, "File not found."}, {3, "Path not found."}, {4, "Too many open files."},
    {5, "Access denied."}, {6, "Invalid handle."}, {8, "Not enough memory."}, {18, "No more files."}, {50, "Request not supported."},
    {80, "The file already exists."}, {87, "Invalid parameter."}, {112, "Disk full."}, {122, "Buffer too small."}, {123, "Invalid file name."},
    {126, "Module not found."}, {127, "Procedure not found."}, {131, "Negative file position."}, {145, "Directory not empty."},
    {183, "Already exists."}, {206, "File name too long."}, {259, "No more items."}, {267, "Not a directory."}, {288, "Not the owner."},
    {317, "Message not found."}, {1113, "No Unicode translation."}, {1460, "Timed out."}, {1812, "Resource data not found."},
    {1813, "Resource type not found."}, {1814, "Resource name not found."}, {1815, "Resource language not found."},
};
typedef struct { WCHAR *o; int n, cap, over; } WBUF;
static void wb_put(WBUF *b, WCHAR c) { if (b->n < b->cap - 1) b->o[b->n++] = c; else b->over = 1; }
static void wb_str(WBUF *b, const WCHAR *s) { while (*s) wb_put(b, *s++); }
static void wb_num(WBUF *b, uint64_t v, int base, int upper, int neg, int width, int zero, int left) {
    char d[24]; int n = 0;
    do { int x = (int)(v % (uint64_t)base); d[n++] = (char)(x < 10 ? '0' + x : (upper ? 'A' : 'a') + x - 10); v /= (uint64_t)base; } while (v);
    int total = n + (neg ? 1 : 0), pad = width > total ? width - total : 0;
    if (!left && !zero) while (pad--) wb_put(b, ' ');
    if (neg) wb_put(b, '-');
    if (!left && zero) while (pad--) wb_put(b, '0');
    while (n) wb_put(b, (WCHAR)(uint8_t)d[--n]);
    if (left) while (pad--) wb_put(b, ' ');
}
static int digit(WCHAR c) { return c >= '0' && c <= '9'; }
static int fmt_max_insert(const WCHAR *t) {
    int mx = 0;
    for (; *t; t++) if (*t == '%') { t++; if (!*t) break; if (digit(*t) && *t != '0') { int n = 0; while (digit(*t) && n < 100) n = n * 10 + (*t++ - '0'); t--; if (n <= 99 && n > mx) mx = n; } }
    return mx;
}
/* expand template into out; returns length or -1 (last error set) */
static int fmt_build(DWORD flags, const WCHAR *tpl, int narrow, void *args, WCHAR *out, int cap) {
    WBUF b = { out, 0, cap, 0 };
    uintptr_t va[100]; const uintptr_t *arr = 0;
    int ignore = (flags & 0x200u) != 0, nonl = 0;
    if (!ignore) {
        if (flags & 0x2000u) arr = (const uintptr_t *)args;
        else if (args) {
            int mx = fmt_max_insert(tpl); char *cur = *(char **)args;
            for (int i = 0; i < mx; i++) { va[i] = *(uintptr_t *)cur; cur += 8; }
            arr = va;
        }
    }
    for (const WCHAR *t = tpl; *t; t++) {
        if (*t != '%' || ignore) { wb_put(&b, *t); continue; }
        t++;
        if (!*t) break;
        if (*t == '%') wb_put(&b, '%');
        else if (*t == 'n') { wb_put(&b, '\r'); wb_put(&b, '\n'); }
        else if (*t == 'r') wb_put(&b, '\r');
        else if (*t == 't') wb_put(&b, '\t');
        else if (*t == '.') wb_put(&b, '.');
        else if (*t == '!') wb_put(&b, '!');
        else if (*t == '0') { nonl = 1; break; }
        else if (digit(*t)) {
            int n = 0; while (digit(*t) && n < 100) n = n * 10 + (*t++ - '0');
            if (n < 1 || n > 99 || !arr) { g_last_error = ERROR_INVALID_PARAMETER; return -1; }
            uintptr_t arg = arr[n - 1]; int left = 0, zero = 0, width = 0; WCHAR conv = narrow ? 's' : 's';
            if (*t == '!') {
                t++;
                if (*t == '-') { left = 1; t++; }
                if (*t == '0') { zero = 1; t++; }
                while (digit(*t)) width = width * 10 + (*t++ - '0');
                while (*t == 'l' || *t == 'h' || *t == 'w' || *t == 'I' || *t == '6' || *t == '4' || *t == '3' || *t == '2') t++;
                conv = *t; if (*t) t++;
                while (*t && *t != '!') t++;                              /* skip to the closing '!' */
            } else t--;
            switch (conv) {
            case 's': case 'S': {
                int use_narrow = (conv == 's') == (narrow != 0);
                const WCHAR *ws = 0; WCHAR tmp[512];
                if (!arg) ws = u"(null)";
                else if (use_narrow) { if (MultiByteToWideChar(65001, 0, (const char *)arg, -1, tmp, 512) > 0) ws = tmp; else ws = u"?"; }
                else ws = (const WCHAR *)arg;
                int len = 0; while (ws[len]) len++;
                int pad = width > len ? width - len : 0;
                if (!left) while (pad--) wb_put(&b, ' ');
                wb_str(&b, ws);
                if (left) while (pad--) wb_put(&b, ' ');
                break; }
            case 'd': case 'i': { int64_t v = (int32_t)(uint32_t)arg; wb_num(&b, v < 0 ? (uint64_t)(-v) : (uint64_t)v, 10, 0, v < 0, width, zero, left); break; }
            case 'u': wb_num(&b, (uint32_t)arg, 10, 0, 0, width, zero, left); break;
            case 'x': wb_num(&b, (uint32_t)arg, 16, 0, 0, width, zero, left); break;
            case 'X': wb_num(&b, (uint32_t)arg, 16, 1, 0, width, zero, left); break;
            case 'c': case 'C': wb_put(&b, (WCHAR)arg); break;
            default: g_last_error = ERROR_INVALID_PARAMETER; return -1;
            }
        } else { wb_put(&b, '%'); wb_put(&b, *t); }
    }
    if ((flags & 0x1000u) && !nonl) { wb_put(&b, '\r'); wb_put(&b, '\n'); }      /* system messages end with a line break */
    out[b.n] = 0;
    if (b.over) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return -1; }
    return b.n;
}
static int fmt_source(DWORD flags, const void *src, DWORD id, int narrow, WCHAR *tplbuf, int cap) {   /* template text as UTF-16, or -1 */
    if (flags & 0x400u) {                                                         /* FORMAT_MESSAGE_FROM_STRING */
        if (!src) { g_last_error = ERROR_INVALID_PARAMETER; return -1; }
        if (narrow) { if (MultiByteToWideChar(65001, 0, (const char *)src, -1, tplbuf, cap) <= 0) { g_last_error = ERROR_INVALID_PARAMETER; return -1; } }
        else { int i = 0; const WCHAR *s = (const WCHAR *)src; while (s[i] && i < cap - 1) { tplbuf[i] = s[i]; i++; } tplbuf[i] = 0; }
        return 0;
    }
    if (flags & 0x1000u) {                                                        /* FORMAT_MESSAGE_FROM_SYSTEM */
        for (SIZE_T i = 0; i < sizeof sysmsg / sizeof sysmsg[0]; i++) if (sysmsg[i].code == id) {
            int k = 0; while (sysmsg[i].text[k] && k < cap - 1) { tplbuf[k] = (WCHAR)(uint8_t)sysmsg[i].text[k]; k++; }
            tplbuf[k] = 0; return 0;
        }
        g_last_error = ERROR_MR_MID_NOT_FOUND; return -1;
    }
    g_last_error = ERROR_NOT_SUPPORTED;                                           /* FROM_HMODULE and message tables: not supported */
    return -1;
}
EXPORT DWORD FormatMessageW(DWORD flags, const void *src, DWORD id, DWORD lang, WCHAR *buf, DWORD size, void *args) {
    (void)lang;
    static WCHAR tpl[4096], res[4096];
    if (fmt_source(flags, src, id, 0, tpl, 4096) < 0) return 0;
    int n = fmt_build(flags, tpl, 0, args, res, 4096);
    if (n < 0) return 0;
    if (flags & 0x100u) {                                                         /* ALLOCATE_BUFFER: buf is really a WCHAR ** */
        WCHAR *p = heap_alloc((SIZE_T)(n + 1) * 2);
        if (!p) return 0;
        memcpy(p, res, (SIZE_T)(n + 1) * 2);
        *(WCHAR **)buf = p;
        return (DWORD)n;
    }
    if (!buf || size < (DWORD)n + 1) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
    memcpy(buf, res, (SIZE_T)(n + 1) * 2);
    return (DWORD)n;
}
EXPORT DWORD FormatMessageA(DWORD flags, const void *src, DWORD id, DWORD lang, char *buf, DWORD size, void *args) {
    (void)lang;
    static WCHAR tpl[4096], res[4096];
    static char nar[4096 * 3];
    if (fmt_source(flags, src, id, 1, tpl, 4096) < 0) return 0;
    int n = fmt_build(flags, tpl, 1, args, res, 4096);
    if (n < 0) return 0;
    int len = WideCharToMultiByte(65001, 0, res, n + 1, nar, (int)sizeof nar, 0, 0);
    if (len <= 0) return 0;
    len--;                                                                        /* without the terminator */
    if (flags & 0x100u) {
        char *p = heap_alloc((SIZE_T)len + 1);
        if (!p) return 0;
        memcpy(p, nar, (SIZE_T)len + 1);
        *(char **)buf = p;
        return (DWORD)len;
    }
    if (!buf || size < (DWORD)len + 1) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
    memcpy(buf, nar, (SIZE_T)len + 1);
    return (DWORD)len;
}
