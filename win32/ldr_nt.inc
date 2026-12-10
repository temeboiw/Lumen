/* ntdll Ldr* entry points on top of ldr_user.inc. Includer defines LDRNT_EXPORT (calling convention + dllexport). */
typedef struct { uint16_t Length, MaximumLength; uintptr_t Buffer; } LDRNT_STRING;     /* UNICODE_STRING / ANSI_STRING layout */
static uint32_t ldrnt_status(uint32_t win32) {
    switch (win32) {
    case 126: return 0xC0000135u;           /* STATUS_DLL_NOT_FOUND */
    case 127: return 0xC000007Au;           /* STATUS_PROCEDURE_NOT_FOUND */
    case 193: return 0xC000007Bu;           /* STATUS_INVALID_IMAGE_FORMAT */
    case 1114: return 0xC0000142u;          /* STATUS_DLL_INIT_FAILED */
    case 8: return 0xC0000017u;             /* STATUS_NO_MEMORY */
    default: return 0xC000000Du;            /* STATUS_INVALID_PARAMETER */
    }
}
static int ldrnt_name(const LDRNT_STRING *s, char *out, unsigned cap) {
    if (!s || !s->Buffer) return 0;
    unsigned n = s->Length / 2;
    if (!n || n + 1 > cap) return 0;
    const uint16_t *w = (const uint16_t *)s->Buffer;
    for (unsigned i = 0; i < n; i++) { if (w[i] > 0x7F) return 0; out[i] = (char)w[i]; }
    out[n] = 0; return 1;
}
LDRNT_EXPORT uint32_t LdrLoadDll(const uint16_t *path, uint32_t *flags, const LDRNT_STRING *name, uintptr_t *out) {
    char a[128]; uint32_t err = 0; (void)path; (void)flags;
    if (!out || !ldrnt_name(name, a, sizeof a)) return 0xC000000Du;
    uintptr_t b = ldru_load(a, 0, &err);
    if (!b) return ldrnt_status(err);
    *out = b; return 0;
}
LDRNT_EXPORT uint32_t LdrGetDllHandle(const uint16_t *path, uint32_t *flags, const LDRNT_STRING *name, uintptr_t *out) {
    char a[128]; (void)path; (void)flags;
    if (!out || !ldrnt_name(name, a, sizeof a)) return 0xC000000Du;
    long long r = ldru_sc(SYS_LDR_QUERY, 0, (long long)(uintptr_t)a, 0, 0);
    if (r <= 0) return 0xC0000135u;
    *out = (uintptr_t)r; return 0;
}
LDRNT_EXPORT uint32_t LdrUnloadDll(uintptr_t module) { return ldru_free(module) ? 0 : 0xC0000008u; }
LDRNT_EXPORT uint32_t LdrGetProcedureAddress(uintptr_t module, const LDRNT_STRING *name, uint32_t ordinal, void **out) {
    char a[128]; uint32_t err = 0; const char *arg;
    if (!module || !out) return 0xC000000Du;
    if (name && name->Buffer && name->Length) {
        if (name->Length + 1u > sizeof a) return 0xC000000Du;
        for (unsigned i = 0; i < name->Length; i++) a[i] = ((const char *)name->Buffer)[i];
        a[name->Length] = 0; arg = a;
    } else { if (!ordinal || ordinal >= 0x10000) return 0xC000000Du; arg = (const char *)(uintptr_t)ordinal; }
    void *p = ldru_proc(module, arg, &err);
    if (!p) return ldrnt_status(err);
    *out = p; return 0;
}
