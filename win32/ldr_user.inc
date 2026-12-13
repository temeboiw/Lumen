/* Shared user-mode half of Lumen's run-time loader (LoadLibrary & friends).
 * Included by kernel32.c (x64 + x86), ntdll_x86.c and ntdll_x64.c.
 * The kernel maps and links the image (SYS_LDR_*); DllMain runs here, in user mode.
 * Needs <stdint.h> and ../include/abi.h; defines only static helpers. */
#if defined(__i386__)
#define LDRU_CALL __attribute__((stdcall))
#else
#define LDRU_CALL
#endif
typedef int (LDRU_CALL *ldru_dllmain_t)(void *, uint32_t, void *);

static long long ldru_sc(long long n, long long a, long long b, long long c, long long d) {
#if defined(__i386__)
    uint32_t r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"((uint32_t)n), "b"((uint32_t)a), "c"((uint32_t)b), "d"((uint32_t)c), "S"((uint32_t)d) : "memory", "cc");
    return (int32_t)r;
#else
    long long r;
    register long long r10 __asm__("r10") = d;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return r;
#endif
}
static uintptr_t ldru_ent_base(const ldrent_t *e) { return (uintptr_t)(((uint64_t)e->base_hi << 32) | e->base_lo); }
static uintptr_t ldru_ent_entry(const ldrent_t *e) { return (uintptr_t)(((uint64_t)e->entry_hi << 32) | e->entry_lo); }

/* Run DllMain(DLL_PROCESS_ATTACH) for every module the kernel just linked, dependencies first.
 * Returns 1 on success; 0 if a DllMain failed (already attached ones of this batch are detached). */
/* Dynamic PE32 TLS callbacks execute in user mode with the module's FS/TEB
   already installed. */
static void ldru_tls_notify(uintptr_t base, uint32_t reason) {
#if defined(__i386__)
    const uint8_t *image = (const uint8_t *)base;
    uint32_t pe = *(const uint32_t *)(image + 0x3c);
    if (*(const uint32_t *)(image + pe) != 0x00004550u) return;
    const uint8_t *opt = image + pe + 24;
    if (*(const uint16_t *)opt != 0x10bu || *(const uint32_t *)(opt + 92) <= 9) return;
    uint32_t rva = *(const uint32_t *)(opt + 96 + 9 * 8);
    if (!rva) return;
    uint32_t callbacks = *(const uint32_t *)(base + rva + 12);
    if (!callbacks) return;
    for (uint32_t i = 0; i < 32; i++) {
        uint32_t cb = ((const uint32_t *)(uintptr_t)callbacks)[i];
        if (!cb) break;
        ((void (__attribute__((stdcall)) *)(void *, uint32_t, void *))(uintptr_t)cb)((void *)base, reason, 0);
    }
#else
    (void)base; (void)reason;
#endif
}
static int ldru_init_pending(void) {
    ldrent_t list[32];
    for (;;) {
        long long n = ldru_sc(SYS_LDR_INIT, (long long)(uintptr_t)list, 32, 0, 0);
        if (n <= 0) return 1;
        for (long long i = 0; i < n; i++) {
            ldru_tls_notify((uintptr_t)ldru_ent_base(&list[i]), 1);
            if (!((ldru_dllmain_t)ldru_ent_entry(&list[i]))((void *)ldru_ent_base(&list[i]), 1, 0)) {
                ldru_tls_notify((uintptr_t)ldru_ent_base(&list[i]), 0);
                for (long long j = i - 1; j >= 0; j--) {
                    ((ldru_dllmain_t)ldru_ent_entry(&list[j]))((void *)ldru_ent_base(&list[j]), 0, 0);
                    ldru_tls_notify((uintptr_t)ldru_ent_base(&list[j]), 0);
                }
                return 0;
            }
        }
    }
}
/* LoadLibrary: returns the module base or 0 (+ *err = Win32 error). */
static uintptr_t ldru_load(const char *name, uint32_t flags, uint32_t *err) {
    long long r = ldru_sc(SYS_LDR_LOAD, (long long)(uintptr_t)name, flags, 0, 0);
    if (r <= 0) { *err = r < 0 ? (uint32_t)(-r) : 126u; return 0; }
    if (!(flags & LDR_F_IMAGEONLY) && !(flags & LDR_F_NOLOAD) && !ldru_init_pending()) {
        ldru_sc(SYS_LDR_UNLOAD, r, 1, 0, 0);
        *err = 1114u;                                             /* ERROR_DLL_INIT_FAILED */
        return 0;
    }
    return (uintptr_t)r;
}
/* FreeLibrary: DLL_PROCESS_DETACH for what is about to go away, then the release. */
static int ldru_free(uintptr_t base) {
    ldrent_t list[32];
    long long n = ldru_sc(SYS_LDR_UNLOAD, (long long)base, 0, (long long)(uintptr_t)list, 32);
    if (n < 0) return 0;
    for (long long i = 0; i < n; i++)
        { ((ldru_dllmain_t)ldru_ent_entry(&list[i]))((void *)ldru_ent_base(&list[i]), 0, 0); ldru_tls_notify((uintptr_t)ldru_ent_base(&list[i]), 0); }
    ldru_sc(SYS_LDR_UNLOAD, (long long)base, 1, 0, 0);
    return 1;
}
/* GetProcAddress: name pointer, or an ordinal (< 0x10000). Forwarded exports may load more DLLs. */
static void *ldru_proc(uintptr_t base, const char *name_or_ord, uint32_t *err) {
    long long r = ldru_sc(SYS_LDR_PROC, (long long)base, (long long)(uintptr_t)name_or_ord, 0, 0);
    if (r <= 0) { *err = r < 0 ? (uint32_t)(-r) : 127u; return 0; }
    ldru_init_pending();
    return (void *)(uintptr_t)r;
}
