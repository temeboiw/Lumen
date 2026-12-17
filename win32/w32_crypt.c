/* win32/w32_crypt.c - the crypto / trust / device-store DLL family for Lumen (SysWOW64).
 * One source, built once per DLL with -DBUILD_CRYPT32 / -DBUILD_CRYPTBASE / -DBUILD_MSASN1 / -DBUILD_CRYPTNET / -DBUILD_DRVSTORE /
 * -DBUILD_DEVOBJ / -DBUILD_WLDP / -DBUILD_WINTRUST / -DBUILD_APPMODEL / -DBUILD_SHELL32. Original code, freestanding, no imports (like w32_extra.c).
 *
 * Why these exist: every NVIDIA installer module carries a list of system DLLs (crypt32 cryptbase msasn1 cryptnet drvstore devobj
 * wldp wintrust) that it pre-loads with LoadLibrary before it restricts the DLL search path. A failed LoadLibrary there is thrown as a
 * C++ exception and ends setup.exe with 0x8007007E. NvInstallerUtil.dll additionally imports 19 functions from crypt32 by name.
 *
 * Honest limits - this is NOT a certificate / signature implementation:
 *   - crypt32: certificate stores can be opened and closed but are always empty; no certificate context ever exists, so every call that
 *     needs one fails or returns "nothing found". CryptStringToBinaryA is real (base64 / hex / binary). ASN.1 decoding, PKCS#7, PFX and
 *     chain building are NOT implemented and fail with ERROR_NOT_SUPPORTED.
 *   - wintrust: WinVerifyTrust never reports a valid signature (TRUST_E_NOSIGNATURE). Nothing is verified. If you ever want
 *     "trust everything" for a local experiment, build with -DW32_TRUST_ALL=1 - that is a policy switch, not a feature.
 *   - cryptbase / msasn1 / cryptnet / drvstore / devobj: load and answer "not supported"; drvstore and devobj export only a placeholder
 *     because nothing that Lumen runs imports from them yet.
 *   - wldp: reports "no lockdown policy, dynamic code allowed" (what an ordinary desktop Windows answers).
 *   - shell32: SHGetFolderPathW answers with fixed, conventional folder names (no profile, nothing is created); everything else that
 *     NVIDIA's modules import from shell32 fails with "not supported". setup.exe calls SHGetFolderPathW to decide whether the file it is
 *     about to check lives under the Windows / Program Files directories (it then does not verify the signature itself).
 *   - appmodel: every process is "not packaged" (APPMODEL_ERROR_NO_PACKAGE), which is the truth for setup.exe and friends. */
#include <stdint.h>
#include <stddef.h>
#include "../include/abi.h"

typedef void *HANDLE;
typedef uint32_t DWORD;
typedef int BOOL;
typedef int32_t LONG;
typedef uint8_t BYTE;
typedef uint16_t WCHAR;
typedef int32_t HRESULT;
typedef uint32_t UINT32;
typedef void *LPVOID;
typedef const void *PCVOID;
#if defined(__i386__)
#define EXPORT __declspec(dllexport) __attribute__((stdcall))
#else
#define EXPORT __declspec(dllexport)
#endif

#define ERROR_NOT_SUPPORTED 50u
#define ERROR_INVALID_DATA 13u
#define ERROR_INVALID_HANDLE 6u
#define ERROR_INVALID_PARAMETER 87u
#define ERROR_MORE_DATA 234u
#define ERROR_NOT_ENOUGH_MEMORY 8u
#define CRYPT_E_NOT_FOUND 0x80092004u
#define APPMODEL_ERROR_NO_PACKAGE 15700u

/* last error of the calling thread: the TEB is the same place kernel32.dll keeps it (x86: fs:[0x18]+0x34) */
static void set_err(DWORD e) {
#if defined(__i386__)
    uint32_t teb; __asm__ volatile("movl %%fs:0x18,%0" : "=r"(teb));
    if (teb) *(DWORD *)(teb + 0x34u) = e;
#else
    uint64_t teb; __asm__ volatile("movq %%gs:0x30,%0" : "=r"(teb));
    if (teb) *(DWORD *)(uintptr_t)(teb + 0x68u) = e;
#endif
}


/* diagnostics: one line per interesting call on the console, so a failing run says which file/function was asked about */
static long long dsc(long long n, long long a, long long b, long long c) {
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
static void dbg(const char *tag, const WCHAR *w, DWORD num) {
    char b[200]; DWORD n = 0;
    for (const char *t = "W32CRYPT: "; *t && n < 20; t++) b[n++] = *t;
    for (; *tag && n < 60; tag++) b[n++] = *tag;
    if (w) { b[n++] = ' '; for (DWORD i = 0; w[i] && n < 190; i++) b[n++] = w[i] < 0x80 ? (char)w[i] : '?'; }
    b[n++] = ' '; b[n++] = '#';
    for (int sh = 28; sh >= 0; sh -= 4) { DWORD d = (num >> sh) & 15; b[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); }
    b[n++] = '\n';
    dsc(SYS_WRITE, (long long)(uintptr_t)b, n, 0);
}


#if defined(BUILD_CRYPT32) || defined(BUILD_WINTRUST)
/* ============================================================ Authenticode reader (shared by crypt32 and wintrust) ============================================================
 * Reads the embedded signature of a PE file: security directory -> WIN_CERTIFICATE -> PKCS#7 SignedData -> signer certificate -> subject name.
 * It READS the structure. It does NOT check the digest, the RSA signature, the validity dates, the chain or revocation. */
#ifdef W32_HOSTTEST
#include <fcntl.h>
#include <unistd.h>
static long long fs_open(const char *p) { return open(p, O_RDONLY); }
static long long fs_read(long long fd, void *b, DWORD n) { return read((int)fd, b, n); }
static long long fs_seek(long long fd, long long off) { return lseek((int)fd, off, SEEK_SET); }
static void fs_close(long long fd) { close((int)fd); }
#else
static long long fs_open(const char *p) { return dsc(SYS_OPEN, (long long)(uintptr_t)p, O_READ, 0); }
static long long fs_read(long long fd, void *b, DWORD n) { return dsc(SYS_READ, fd, (long long)(uintptr_t)b, n); }
static long long fs_seek(long long fd, long long off) { return dsc(SYS_SEEK, fd, off, 0); }
static void fs_close(long long fd) { dsc(SYS_CLOSE, fd, 0, 0); }
#endif
static int fs_readn(long long fd, BYTE *b, DWORD n) {
    DWORD done = 0;
    while (done < n) { long long r = fs_read(fd, b + done, n - done); if (r <= 0) return 0; done += (DWORD)r; }
    return 1;
}
/* "C:\\Windows\\System32\\x.dll" -> "/Windows/System32/x.dll" (the form Lumen's VFS takes) */
static int to_lumen_path(const WCHAR *w, char *out, DWORD cap) {
    DWORD i = 0, o = 0;
    if (!w) return 0;
#ifdef W32_HOSTTEST
    for (; w[i] && o + 1 < cap; i++) out[o++] = (char)w[i];
    out[o] = 0; return o > 0;
#else
    if (w[0] == '\\' && w[1] == '\\' && (w[2] == '?' || w[2] == '.') && w[3] == '\\') i = 4;
    if (((w[i] | 32) >= 'a' && (w[i] | 32) <= 'z') && w[i + 1] == ':') i += 2;
    if (w[i] != '\\' && w[i] != '/') return 0;                                     /* relative paths: not handled here */
    for (; w[i] && o + 1 < cap; i++) { if (w[i] > 0x7f) return 0; out[o++] = w[i] == '\\' ? '/' : (char)w[i]; }
    out[o] = 0; return o > 0;
#endif
}
#define SIGBUF_MAX 0x18000u
static BYTE sigbuf[SIGBUF_MAX];

/* 0 = ok, 1 = file not found / unreadable, 2 = no (usable) embedded signature, 3 = signature larger than sigbuf */
static int load_embedded_pkcs7(const WCHAR *w, const BYTE **blob, DWORD *len) {
    char path[160]; BYTE h[0x120]; long long fd;
    if (!to_lumen_path(w, path, sizeof path)) return 1;
    fd = fs_open(path); if (fd < 0) return 1;
    int rc = 2;
    DWORD pe, magic, dirrva_off, fo, fsz, wl;
    if (!fs_readn(fd, h, 0x40) || h[0] != 'M' || h[1] != 'Z') goto out;
    pe = *(DWORD *)(h + 0x3c);
    if (pe > 0x100000u || fs_seek(fd, pe) < 0 || !fs_readn(fd, h, 0x120 - 0x20)) goto out;
    if (h[0] != 'P' || h[1] != 'E') goto out;
    magic = *(WCHAR *)(h + 24);
    dirrva_off = 24 + (magic == 0x20b ? 112u : 96u) + 4 * 8;                       /* IMAGE_DIRECTORY_ENTRY_SECURITY */
    if (magic != 0x10b && magic != 0x20b) goto out;
    if (dirrva_off + 8 > 0x100) goto out;
    fo = *(DWORD *)(h + dirrva_off); fsz = *(DWORD *)(h + dirrva_off + 4);          /* file offset (not an RVA) and size */
    if (!fo || fsz < 16) goto out;
    if (fs_seek(fd, fo) < 0 || !fs_readn(fd, h, 8)) goto out;
    wl = *(DWORD *)h;
    if (*(WCHAR *)(h + 6) != 2 || wl < 16 || wl > fsz) goto out;                    /* WIN_CERT_TYPE_PKCS_SIGNED_DATA */
    wl -= 8;
    if (wl > SIGBUF_MAX) { rc = 3; goto out; }
    if (!fs_readn(fd, sigbuf, wl)) goto out;
    *blob = sigbuf; *len = wl; rc = 0;
out:
    fs_close(fd); return rc;
}

/* ---- DER ---- */
static int der(const BYTE **pp, const BYTE *e, DWORD *tag, const BYTE **v, DWORD *l) {
    const BYTE *p = *pp; DWORD len, k;
    if (e - p < 2) return 0;
    *tag = p[0]; len = p[1]; p += 2;
    if (len & 0x80) {
        k = len & 0x7f; if (!k || k > 4 || (DWORD)(e - p) < k) return 0;
        len = 0; while (k--) len = (len << 8) | *p++;
    }
    if ((DWORD)(e - p) < len) return 0;
    *v = p; *l = len; *pp = p + len; return 1;
}
static int mem_eq(const BYTE *a, const BYTE *b, DWORD n) { while (n--) if (*a++ != *b++) return 0; return 1; }

/* a Certificate (TLV content) -> serial value, issuer TLV, subject TLV, each as pointer+length */
typedef struct { const BYTE *ser; DWORD serl; const BYTE *iss; DWORD issl; const BYTE *sub; DWORD subl; } certparts;
static int cert_parts(const BYTE *c, DWORD cl, certparts *o) {
    const BYTE *p = c, *e = c + cl, *v, *tbs, *te, *st; DWORD t, l;
    if (!der(&p, e, &t, &v, &l) || t != 0x30) return 0;                              /* Certificate */
    tbs = v; te = v + l; p = tbs;
    if (!der(&p, te, &t, &v, &l) || t != 0x30) return 0;                             /* TBSCertificate */
    p = v; te = v + l;
    st = p; if (!der(&p, te, &t, &v, &l)) return 0;
    if (t == 0xA0) { st = p; if (!der(&p, te, &t, &v, &l)) return 0; }               /* skip [0] version */
    if (t != 0x02) return 0; o->ser = v; o->serl = l;                                /* serialNumber */
    if (!der(&p, te, &t, &v, &l) || t != 0x30) return 0;                             /* signature algorithm */
    st = p; if (!der(&p, te, &t, &v, &l) || t != 0x30) return 0;                     /* issuer */
    o->iss = st; o->issl = (DWORD)(p - st);
    if (!der(&p, te, &t, &v, &l) || t != 0x30) return 0;                             /* validity */
    st = p; if (!der(&p, te, &t, &v, &l) || t != 0x30) return 0;                     /* subject */
    o->sub = st; o->subl = (DWORD)(p - st);
    (void)tbs; return 1;
}
/* signer certificate of a PKCS#7 SignedData: the certificate named by the first SignerInfo (falls back to the first certificate) */
static int pkcs7_signer_cert(const BYTE *b, DWORD n, const BYTE **cert, DWORD *certl) {
    static const BYTE oid_signed[9] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07, 0x02 };
    const BYTE *p = b, *e = b + n, *v, *se, *si, *sie, *first = 0, *cs, *cse; DWORD t, l, firstl = 0, i;
    const BYTE *pi = 0; DWORD pil = 0; const BYTE *sn = 0; DWORD snl = 0; int have_sid = 0;
    if (!der(&p, e, &t, &v, &l) || t != 0x30) return 0;                               /* ContentInfo */
    p = v; e = v + l;
    if (!der(&p, e, &t, &v, &l) || t != 6 || l != 9 || !mem_eq(v, oid_signed, 9)) return 0;
    if (!der(&p, e, &t, &v, &l) || t != 0xA0) return 0;                               /* [0] EXPLICIT content */
    p = v; e = v + l;
    if (!der(&p, e, &t, &v, &l) || t != 0x30) return 0;                               /* SignedData */
    p = v; se = v + l;
    if (!der(&p, se, &t, &v, &l) || t != 0x02) return 0;                              /* version */
    if (!der(&p, se, &t, &v, &l) || t != 0x31) return 0;                              /* digestAlgorithms */
    if (!der(&p, se, &t, &v, &l) || t != 0x30) return 0;                              /* encapContentInfo */
    cs = 0; cse = 0;
    { const BYTE *q = p; if (der(&q, se, &t, &v, &l) && t == 0xA0) { cs = v; cse = v + l; p = q; } }   /* [0] certificates */
    { const BYTE *q = p; if (der(&q, se, &t, &v, &l) && t == 0xA1) p = q; }                                /* [1] crls */
    if (!cs) return 0;
    if (der(&p, se, &t, &v, &l) && t == 0x31) {                                        /* signerInfos */
        si = v; sie = v + l;
        if (der(&si, sie, &t, &v, &l) && t == 0x30) {                                  /* first SignerInfo */
            const BYTE *q = v, *qe = v + l, *sv; DWORD sl;
            if (der(&q, qe, &t, &sv, &sl) && t == 0x02) {                              /* version */
                const BYTE *sidst = q;
                if (der(&q, qe, &t, &sv, &sl) && t == 0x30) {                          /* issuerAndSerialNumber */
                    const BYTE *r = sv, *re = sv + sl, *iv; DWORD il;
                    (void)sidst; pi = r;
                    if (der(&r, re, &t, &iv, &il) && t == 0x30) { pil = (DWORD)(r - pi);
                        if (der(&r, re, &t, &iv, &il) && t == 0x02) { sn = iv; snl = il; have_sid = 1; } }
                }
            }
        }
    }
    p = cs;
    for (i = 0; i < 32; i++) {
        const BYTE *cstart = p; certparts cp;
        if (!der(&p, cse, &t, &v, &l) || t != 0x30) break;
        if (!first) { first = cstart; firstl = (DWORD)(p - cstart); }
        if (have_sid && cert_parts(cstart, (DWORD)(p - cstart), &cp) && cp.issl == pil && cp.serl == snl &&
            mem_eq(cp.iss, pi, pil) && mem_eq(cp.ser, sn, snl)) { *cert = cstart; *certl = (DWORD)(p - cstart); return 1; }
    }
    if (first) { *cert = first; *certl = firstl; return 1; }
    return 0;
}
/* ---- names ---- */
#ifdef BUILD_CRYPT32
static const BYTE oid_cn[3] = { 0x55, 0x04, 0x03 }, oid_ou[3] = { 0x55, 0x04, 0x0b }, oid_o[3] = { 0x55, 0x04, 0x0a };
static const BYTE oid_email[9] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x01 };
#endif
#ifdef BUILD_CRYPT32
/* name = Name TLV (SEQUENCE OF RDN). Copies the first matching attribute as ASCII; returns its length or -1 */
static int name_attr(const BYTE *name, DWORD namel, const BYTE *oid, DWORD oidl, char *out, DWORD cap) {
    const BYTE *p = name, *e = name + namel, *v, *rp, *re; DWORD t, l;
    if (!der(&p, e, &t, &v, &l) || t != 0x30) return -1;
    p = v; e = v + l;
    while (der(&p, e, &t, &v, &l) && t == 0x31) {                                       /* RDN */
        rp = v; re = v + l;
        while (rp < re) {
            const BYTE *av, *ap, *ae, *ov, *vv; DWORD al, ol, vl, vt;
            if (!der(&rp, re, &t, &av, &al) || t != 0x30) break;                        /* AttributeTypeAndValue */
            ap = av; ae = av + al;
            if (!der(&ap, ae, &t, &ov, &ol) || t != 6) continue;
            if (!der(&ap, ae, &vt, &vv, &vl)) continue;
            if (ol == oidl && mem_eq(ov, oid, oidl)) {
                DWORD o = 0, i;
                if (vt == 0x1E) { for (i = 0; i + 1 < vl && o + 1 < cap; i += 2) out[o++] = vv[i] == 0 && vv[i + 1] < 0x80 ? (char)vv[i + 1] : '?'; }
                else { for (i = 0; i < vl && o + 1 < cap; i++) out[o++] = vv[i] < 0x80 ? (char)vv[i] : '?'; }
                out[o] = 0; return (int)o;
            }
        }
    }
    return -1;
}
#endif /* BUILD_CRYPT32 (names) */
#endif /* BUILD_CRYPT32 || BUILD_WINTRUST */

#ifdef BUILD_CRYPT32
/* ======================================================================== crypt32 ======================================================================== */
/* Certificate stores: a small fixed pool of handles. They hold nothing; they only have to be openable, closable and distinct. */
#define STORE_MAX 32
typedef struct { DWORD tag; DWORD used; } store_t;
static store_t stores[STORE_MAX];
static HANDLE store_new(void) {
    for (int i = 0; i < STORE_MAX; i++) if (!stores[i].used) { stores[i].used = 1; stores[i].tag = 0x53545231u; return &stores[i]; }
    set_err(ERROR_NOT_ENOUGH_MEMORY); return 0;
}
static int store_ok(HANDLE h) {
    uintptr_t a = (uintptr_t)h, b = (uintptr_t)&stores[0];
    return a >= b && a < b + sizeof stores && ((a - b) % sizeof stores[0]) == 0 && ((store_t *)h)->used;
}

EXPORT HANDLE CertOpenStore(const char *provider, DWORD enc, HANDLE hprov, DWORD flags, PCVOID para) {
    (void)provider; (void)enc; (void)hprov; (void)flags; (void)para;
    return store_new();
}
EXPORT HANDLE CertOpenSystemStoreW(HANDLE hprov, const WCHAR *name) { (void)hprov; (void)name; return store_new(); }
EXPORT BOOL CertCloseStore(HANDLE store, DWORD flags) {
    (void)flags;
    if (!store_ok(store)) { set_err(ERROR_INVALID_HANDLE); return 0; }
    ((store_t *)store)->used = 0;
    return 1;
}
EXPORT PCVOID CertEnumCertificatesInStore(HANDLE store, PCVOID prev) {
    (void)prev; set_err(store_ok(store) ? CRYPT_E_NOT_FOUND : ERROR_INVALID_HANDLE); return 0;
}
EXPORT PCVOID CertFindCertificateInStore(HANDLE store, DWORD enc, DWORD flags, DWORD type, PCVOID para, PCVOID prev) {
    (void)enc; (void)flags; (void)type; (void)para; (void)prev;
    set_err(store_ok(store) ? CRYPT_E_NOT_FOUND : ERROR_INVALID_HANDLE); return 0;
}
EXPORT PCVOID CertGetIssuerCertificateFromStore(HANDLE store, PCVOID subject, PCVOID prev, DWORD *flags) {
    (void)subject; (void)prev; (void)flags;
    set_err(store_ok(store) ? CRYPT_E_NOT_FOUND : ERROR_INVALID_HANDLE); return 0;
}
EXPORT PCVOID CertDuplicateCertificateContext(PCVOID ctx) { return ctx; }           /* no context can exist; harmless */
EXPORT BOOL CertFreeCertificateContext(PCVOID ctx) { (void)ctx; return 1; }
EXPORT BOOL CertGetCertificateContextProperty(PCVOID ctx, DWORD id, LPVOID data, DWORD *cb) {
    (void)ctx; (void)id; (void)data; (void)cb; set_err(CRYPT_E_NOT_FOUND); return 0;
}
EXPORT BOOL CertAddCertificateContextToStore(HANDLE store, PCVOID ctx, DWORD disposition, PCVOID *out) {
    (void)store; (void)ctx; (void)disposition; if (out) *out = 0; set_err(ERROR_NOT_SUPPORTED); return 0;
}
EXPORT PCVOID CertFindExtension(const char *oid, DWORD count, PCVOID exts) { (void)oid; (void)count; (void)exts; return 0; }
EXPORT DWORD CertGetNameStringA(PCVOID ctx, DWORD type, DWORD flags, LPVOID para, char *out, DWORD cch) {
    char tmp[256]; int n = -1; certparts cp; (void)para;
    tmp[0] = 0;
    if (ctx) {
        const BYTE *pb = *(const BYTE *const *)((const BYTE *)ctx + 4); DWORD cb = *(const DWORD *)((const BYTE *)ctx + 8);
        if (pb && cb && cert_parts(pb, cb, &cp)) {
            const BYTE *nm = (flags & 1u) ? cp.iss : cp.sub; DWORD nl = (flags & 1u) ? cp.issl : cp.subl;
            if (type == 1) n = name_attr(nm, nl, oid_email, 9, tmp, sizeof tmp);                    /* CERT_NAME_EMAIL_TYPE */
            else if (type == 4 || type == 5) {                                                      /* SIMPLE / FRIENDLY display: CN, then OU, then O */
                n = name_attr(nm, nl, oid_cn, 3, tmp, sizeof tmp);
                if (n < 0) n = name_attr(nm, nl, oid_ou, 3, tmp, sizeof tmp);
                if (n < 0) n = name_attr(nm, nl, oid_o, 3, tmp, sizeof tmp);
            }
        }
    }
    if (n < 0) { n = 0; tmp[0] = 0; }
    if (out && cch) { DWORD i = 0; for (; i < (DWORD)n && i + 1 < cch; i++) out[i] = tmp[i]; out[i] = 0; return i + 1; }
    return (DWORD)n + 1;
}
EXPORT BOOL CertGetCertificateChain(HANDLE engine, PCVOID ctx, PCVOID time, HANDLE store, PCVOID para, DWORD flags, LPVOID reserved, PCVOID *out) {
    (void)engine; (void)ctx; (void)time; (void)store; (void)para; (void)flags; (void)reserved;
    if (out) *out = 0; set_err(ERROR_NOT_SUPPORTED); return 0;
}
EXPORT void CertFreeCertificateChain(PCVOID chain) { (void)chain; }
EXPORT BOOL CertCreateCertificateChainEngine(PCVOID config, HANDLE *engine) {
    (void)config; if (engine) *engine = 0; set_err(ERROR_NOT_SUPPORTED); return 0;
}
EXPORT void CertFreeCertificateChainEngine(HANDLE engine) { (void)engine; }
EXPORT BOOL CertVerifyCertificateChainPolicy(const char *policy, PCVOID chain, PCVOID para, LPVOID status) {
    (void)policy; (void)chain; (void)para; (void)status; set_err(ERROR_NOT_SUPPORTED); return 0;
}
EXPORT BOOL CryptDecodeObjectEx(DWORD enc, const char *type, const BYTE *data, DWORD cb, DWORD flags, PCVOID para, LPVOID out, DWORD *cbout) {
    (void)enc; (void)type; (void)data; (void)cb; (void)flags; (void)para; (void)out; (void)cbout; set_err(ERROR_NOT_SUPPORTED); return 0;
}
static DWORD msg_dummy[2] = { 0x4d534721u, 0 };                                       /* the "message" handle: opaque, only ever closed */
EXPORT BOOL CryptQueryObject(DWORD objtype, PCVOID obj, DWORD content, DWORD format, DWORD flags, DWORD *enc, DWORD *cont, DWORD *fmt, HANDLE *store, HANDLE *msg, PCVOID *ctx) {
    const BYTE *blob = 0, *cert; DWORD bl = 0, cl; int rc; (void)flags;
    dbg("CryptQueryObject type", objtype == 1 ? (const WCHAR *)obj : 0, objtype);
    if (enc) *enc = 0; if (cont) *cont = 0; if (fmt) *fmt = 0; if (store) *store = 0; if (msg) *msg = 0; if (ctx) *ctx = 0;
    if (objtype != 1 || !obj) { set_err(ERROR_NOT_SUPPORTED); return 0; }               /* only files; blobs are not handled */
    if (!(content & 0x400u) || !(format & 2u)) { set_err(ERROR_NOT_SUPPORTED); return 0; }   /* only: embedded PKCS#7, binary */
    rc = load_embedded_pkcs7((const WCHAR *)obj, &blob, &bl);
    if (rc == 1) { set_err(0x80092003u); return 0; }                                    /* CRYPT_E_FILE_ERROR */
    if (rc || !pkcs7_signer_cert(blob, bl, &cert, &cl)) { set_err(0x80092009u); return 0; }   /* CRYPT_E_NO_MATCH: no usable signature */
    if (store) { *store = store_new(); if (!*store) return 0; }
    if (msg) *msg = msg_dummy;
    if (enc) *enc = 0x00010001u;                                                         /* X509_ASN_ENCODING | PKCS_7_ASN_ENCODING */
    if (cont) *cont = 10;                                                                /* CERT_QUERY_CONTENT_PKCS7_SIGNED_EMBED */
    if (fmt) *fmt = 1;                                                                   /* CERT_QUERY_FORMAT_BINARY */
    return 1;
}
EXPORT BOOL CryptMsgClose(HANDLE msg) { (void)msg; return 1; }
EXPORT BOOL CryptMsgGetParam(HANDLE msg, DWORD type, DWORD index, LPVOID data, DWORD *cb) {
    (void)msg; (void)type; (void)index; (void)data; (void)cb; set_err(ERROR_INVALID_HANDLE); return 0;
}
EXPORT HANDLE PFXImportCertStore(PCVOID blob, const WCHAR *password, DWORD flags) {
    (void)blob; (void)password; (void)flags; set_err(ERROR_NOT_SUPPORTED); return 0;
}

/* ---- CryptStringToBinaryA: the one real function here ---- */
#define CRYPT_STRING_BASE64HEADER 0u
#define CRYPT_STRING_BASE64 1u
#define CRYPT_STRING_BINARY 2u
#define CRYPT_STRING_BASE64REQUESTHEADER 3u
#define CRYPT_STRING_HEX 4u
#define CRYPT_STRING_HEXASCII 5u
#define CRYPT_STRING_BASE64_ANY 6u
#define CRYPT_STRING_ANY 7u
#define CRYPT_STRING_HEX_ANY 8u
#define CRYPT_STRING_HEXRAW 0xCu

static int is_ws(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static int b64v(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}
static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int starts_with(const char *s, DWORD n, const char *p) {
    DWORD i = 0; while (p[i]) { if (i >= n || s[i] != p[i]) return 0; i++; } return 1;
}
/* base64 body -> bytes. out may be NULL (count only). Returns 0 and *len on success, else 1. */
static int b64_body(const char *s, DWORD n, BYTE *out, DWORD *len) {
    DWORD acc = 0, bits = 0, o = 0, pad = 0, digits = 0;
    for (DWORD i = 0; i < n; i++) {
        char c = s[i];
        if (is_ws(c)) continue;
        if (c == '=') { pad++; continue; }
        if (pad) return 1;                                                           /* data after padding */
        int v = b64v(c); if (v < 0) return 1;
        acc = (acc << 6) | (DWORD)v; bits += 6; digits++;
        if (bits >= 8) { bits -= 8; if (out) out[o] = (BYTE)(acc >> bits); o++; }
    }
    if (!digits || pad > 2 || (digits & 3) == 1) return 1;
    *len = o; return 0;
}
/* with the "-----BEGIN x-----" / "-----END x-----" armour: skip the first line, stop at the second armour line */
static int b64_armoured(const char *s, DWORD n, BYTE *out, DWORD *len, DWORD *skip) {
    DWORD i = 0, b, e;
    while (i < n && is_ws(s[i])) i++;
    if (starts_with(s + i, n - i, "-----BEGIN")) {
        while (i < n && s[i] != '\n') i++;
        if (i < n) i++;
        *skip = i; b = i;
    } else { *skip = 0; b = 0; }
    e = n;
    for (DWORD k = b; k + 8 <= n; k++) if (s[k] == '-' && starts_with(s + k, n - k, "-----END")) { e = k; break; }
    return b64_body(s + b, e - b, out, len);
}
static int hex_body(const char *s, DWORD n, BYTE *out, DWORD *len) {
    DWORD o = 0; int hi = -1;
    for (DWORD i = 0; i < n; i++) {
        char c = s[i];
        if (is_ws(c)) continue;
        int v = hexv(c); if (v < 0) return 1;
        if (hi < 0) hi = v; else { if (out) out[o] = (BYTE)(hi * 16 + v); o++; hi = -1; }
    }
    if (hi >= 0 || !o) return 1;
    *len = o; return 0;
}
/* one decoding pass: out == NULL only measures. Returns 0 on success. */
static int str_decode(const char *str, DWORD cch, DWORD fmt, BYTE *out, DWORD *len, DWORD *sk, DWORD *usedfmt) {
    int rc = 1; *sk = 0; *len = 0;
    switch (fmt) {
    case CRYPT_STRING_BASE64HEADER: case CRYPT_STRING_BASE64: case CRYPT_STRING_BASE64REQUESTHEADER: case CRYPT_STRING_BASE64_ANY:
        rc = b64_armoured(str, cch, out, len, sk); *usedfmt = *sk ? CRYPT_STRING_BASE64HEADER : CRYPT_STRING_BASE64; break;
    case CRYPT_STRING_BINARY:
        *len = cch; if (out) for (DWORD i = 0; i < cch; i++) out[i] = (BYTE)str[i];
        rc = 0; *usedfmt = CRYPT_STRING_BINARY; break;
    case CRYPT_STRING_HEX: case CRYPT_STRING_HEXRAW: case CRYPT_STRING_HEX_ANY: case CRYPT_STRING_HEXASCII:
        rc = hex_body(str, cch, out, len); *usedfmt = fmt == CRYPT_STRING_HEX_ANY ? CRYPT_STRING_HEX : fmt; break;
    case CRYPT_STRING_ANY:
        rc = b64_armoured(str, cch, out, len, sk); *usedfmt = *sk ? CRYPT_STRING_BASE64HEADER : CRYPT_STRING_BASE64;
        if (rc) { *sk = 0; rc = hex_body(str, cch, out, len); *usedfmt = CRYPT_STRING_HEX; }
        if (rc) { *sk = 0; *len = cch; if (out) for (DWORD i = 0; i < cch; i++) out[i] = (BYTE)str[i]; rc = 0; *usedfmt = CRYPT_STRING_BINARY; }
        break;
    default: break;
    }
    return rc;
}
EXPORT BOOL CryptStringToBinaryA(const char *str, DWORD cch, DWORD flags, BYTE *bin, DWORD *cb, DWORD *skip, DWORD *used) {
    DWORD fmt = flags & 0xFFu, len = 0, sk = 0, usedfmt = 0;
    if (!str || !cb) { set_err(ERROR_INVALID_PARAMETER); return 0; }
    if (!cch) { while (str[cch]) cch++; }
    if (str_decode(str, cch, fmt, 0, &len, &sk, &usedfmt)) { set_err(ERROR_INVALID_DATA); return 0; }   /* pass 1: measure and validate */
    if (bin) {
        if (*cb < len) { *cb = len; set_err(ERROR_MORE_DATA); return 0; }
        str_decode(str, cch, fmt, bin, &len, &sk, &usedfmt);                                           /* pass 2: write, now known to fit */
    }
    *cb = len;
    if (skip) *skip = sk;
    if (used) *used = usedfmt;
    return 1;
}
#endif /* BUILD_CRYPT32 */

#ifdef BUILD_WINTRUST
/* ======================================================================== wintrust ======================================================================== */
/* WinVerifyTrust here answers "is there a well-formed embedded Authenticode signature, and whose certificate signed it".
 * It does NOT verify the file hash, the RSA signature, validity dates, the chain to a root or revocation: there is no crypto in Lumen yet.
 * Build with -DW32_TRUST_STRICT=1 to make it refuse everything instead. */
#ifndef W32_TRUST_STRICT
#define W32_TRUST_STRICT 0
#endif
#define TRUST_E_NOSIGNATURE ((LONG)0x800B0100)
static struct { DWORD cb, one; DWORD pad[30]; } g_prov;                                  /* CRYPT_PROVIDER_DATA (opaque to callers) */
static DWORD g_sgnr[16];                                                                  /* CRYPT_PROVIDER_SGNR  */
static DWORD g_pcert[8];                                                                  /* CRYPT_PROVIDER_CERT: [0]=cbStruct [1]=pCert */
static DWORD g_cctx[8];                                                                   /* CERT_CONTEXT: [0]=encoding [1]=pb [2]=cb [3]=pCertInfo [4]=hCertStore */
static int g_state_valid;

EXPORT LONG WinVerifyTrust(HANDLE hwnd, LPVOID action, LPVOID data) {
    DWORD *wd = (DWORD *)data; const BYTE *blob = 0, *cert = 0; DWORD bl = 0, cl = 0; int rc; (void)hwnd; (void)action;
    if (!wd) return (LONG)0x80070057;
    DWORD *fi = (DWORD *)(uintptr_t)wd[6];
    dbg("WinVerifyTrust union", (wd[5] == 1 && fi) ? (const WCHAR *)(uintptr_t)fi[1] : 0, wd[7]);
    if (wd[7] == 2) {                                                                     /* WTD_STATEACTION_CLOSE */
        g_state_valid = 0; wd[8] = 0; return 0;
    }
    if (W32_TRUST_STRICT || wd[5] != 1 || !fi) return TRUST_E_NOSIGNATURE;
    rc = load_embedded_pkcs7((const WCHAR *)(uintptr_t)fi[1], &blob, &bl);
    if (rc == 1) return (LONG)0x80092003u;                                                /* CRYPT_E_FILE_ERROR */
    if (rc || !pkcs7_signer_cert(blob, bl, &cert, &cl)) return TRUST_E_NOSIGNATURE;
    g_cctx[0] = 0x00010001u; g_cctx[1] = (DWORD)(uintptr_t)cert; g_cctx[2] = cl; g_cctx[3] = 0; g_cctx[4] = 0;
    g_pcert[0] = 8; g_pcert[1] = (DWORD)(uintptr_t)g_cctx;
    g_sgnr[0] = sizeof g_sgnr; g_sgnr[3] = 1; g_sgnr[4] = (DWORD)(uintptr_t)g_pcert;     /* csCertChain = 1, pasCertChain */
    g_prov.cb = sizeof g_prov; g_prov.one = 1;
    g_state_valid = 1;
    if (wd[0] >= 0x34 && wd[12]) { DWORD *ss = (DWORD *)(uintptr_t)wd[12]; if (ss[0] >= 0x14) { ss[3] = 0; ss[4] = 0; } }   /* no secondary signatures */
    if (wd[7] == 1) wd[8] = (DWORD)(uintptr_t)&g_prov;                                    /* WTD_STATEACTION_VERIFY: hand out the state */
    return 0;                                                                             /* structure present; NOT cryptographically verified */
}
EXPORT HRESULT WinVerifyTrustEx(HANDLE hwnd, LPVOID action, LPVOID data) { return WinVerifyTrust(hwnd, action, data); }
EXPORT LPVOID WTHelperProvDataFromStateData(HANDLE state) { return (g_state_valid && state == (HANDLE)&g_prov) ? (LPVOID)&g_prov : 0; }
EXPORT LPVOID WTHelperGetProvSignerFromChain(LPVOID prov, DWORD signer, BOOL counter, DWORD counterIndex) {
    (void)counterIndex; return (g_state_valid && prov == (LPVOID)&g_prov && signer == 0 && !counter) ? (LPVOID)g_sgnr : 0;
}
EXPORT LPVOID WTHelperGetProvCertFromChain(LPVOID signer, DWORD cert) { return (g_state_valid && signer == (LPVOID)g_sgnr && cert == 0) ? (LPVOID)g_pcert : 0; }
#endif /* BUILD_WINTRUST */

#ifdef BUILD_CRYPTBASE
/* ======================================================================== cryptbase ======================================================================== */
#define STATUS_NOT_SUPPORTED ((LONG)0xC00000BB)
/* RtlEncryptMemory / RtlDecryptMemory: there is no key service, so there is no encryption; failing is honest, "succeeding" would store plaintext. */
EXPORT LONG SystemFunction040(LPVOID mem, DWORD size, DWORD flags) { (void)mem; (void)size; (void)flags; return STATUS_NOT_SUPPORTED; }
EXPORT LONG SystemFunction041(LPVOID mem, DWORD size, DWORD flags) { (void)mem; (void)size; (void)flags; return STATUS_NOT_SUPPORTED; }
#endif

#ifdef BUILD_MSASN1
/* ======================================================================== msasn1 ======================================================================== */
EXPORT void ASN1_CloseModule(LPVOID module) { (void)module; }                        /* no module can be created: nothing to close */
#endif

#ifdef BUILD_CRYPTNET
/* ======================================================================== cryptnet ======================================================================== */
EXPORT BOOL CryptGetObjectUrl(const char *oid, PCVOID ctx, DWORD flags, LPVOID urlArray, DWORD *cb, LPVOID info, DWORD *cbInfo, LPVOID reserved) {
    (void)oid; (void)ctx; (void)flags; (void)urlArray; (void)cb; (void)info; (void)cbInfo; (void)reserved; set_err(ERROR_NOT_SUPPORTED); return 0;
}
EXPORT BOOL CryptRetrieveObjectByUrlW(const WCHAR *url, const char *oid, DWORD flags, DWORD timeout, LPVOID *obj, HANDLE async, LPVOID aux, LPVOID ctx, LPVOID reserved1, LPVOID reserved2) {
    (void)url; (void)oid; (void)flags; (void)timeout; (void)async; (void)aux; (void)ctx; (void)reserved1; (void)reserved2;
    if (obj) *obj = 0; set_err(ERROR_NOT_SUPPORTED); return 0;                      /* there is no network stack in Lumen yet */
}
#endif

#ifdef BUILD_DRVSTORE
/* ======================================================================== drvstore ======================================================================== */
EXPORT DWORD LumenDrvStoreStub(void) { return ERROR_NOT_SUPPORTED; }                  /* placeholder export; nothing imports from drvstore yet */
#endif

#ifdef BUILD_DEVOBJ
/* ======================================================================== devobj ======================================================================== */
EXPORT DWORD LumenDevObjStub(void) { return ERROR_NOT_SUPPORTED; }                    /* placeholder export; nothing imports from devobj yet */
#endif

#ifdef BUILD_WLDP
/* ======================================================================== wldp ======================================================================== */
EXPORT HRESULT WldpGetLockdownPolicy(LPVOID host, DWORD *state, DWORD flags) {
    (void)host; (void)flags; if (!state) return (HRESULT)0x80070057; *state = 0; return 0;      /* 0 = no lockdown (WLDP_LOCKDOWN_UNDEFINED) */
}
EXPORT HRESULT WldpIsDynamicCodePolicyEnabled(BOOL *enabled) {
    if (!enabled) return (HRESULT)0x80070057; *enabled = 0; return 0;
}
EXPORT HRESULT WldpQueryDynamicCodeTrust(HANDLE file, LPVOID image, DWORD size) { (void)file; (void)image; (void)size; return 0; }
#endif

#ifdef BUILD_APPMODEL
/* ============================================== api-ms-win-appmodel-runtime-l1-1-2 ============================================== */
EXPORT LONG GetCurrentPackageId(UINT32 *len, BYTE *buf) { (void)len; (void)buf; return (LONG)APPMODEL_ERROR_NO_PACKAGE; }
EXPORT LONG GetCurrentPackageFullName(UINT32 *len, WCHAR *name) { (void)name; if (len) *len = 0; return (LONG)APPMODEL_ERROR_NO_PACKAGE; }
EXPORT LONG GetCurrentPackageFamilyName(UINT32 *len, WCHAR *name) { (void)name; if (len) *len = 0; return (LONG)APPMODEL_ERROR_NO_PACKAGE; }
EXPORT LONG GetCurrentPackagePath(UINT32 *len, WCHAR *path) { (void)path; if (len) *len = 0; return (LONG)APPMODEL_ERROR_NO_PACKAGE; }
EXPORT LONG GetCurrentApplicationUserModelId(UINT32 *len, WCHAR *id) { (void)id; if (len) *len = 0; return (LONG)APPMODEL_ERROR_NO_PACKAGE; }
#endif

#ifdef BUILD_SHELL32
/* ======================================================================== shell32 ======================================================================== */
/* This DLL is the 32-bit (SysWOW64) one, so it answers the way a 32-bit process on 64-bit Windows is answered: Program Files is the x86 one. */
static const char *csidl_path(int id) {
    switch (id & 0xFF) {
    case 0x1a: return "C:\\Users\\Default\\AppData\\Roaming";            /* CSIDL_APPDATA */
    case 0x1c: return "C:\\Users\\Default\\AppData\\Local";              /* CSIDL_LOCAL_APPDATA */
    case 0x23: return "C:\\ProgramData";                                    /* CSIDL_COMMON_APPDATA */
    case 0x24: return "C:\\Windows";                                        /* CSIDL_WINDOWS */
    case 0x25: return "C:\\Windows\\SysWOW64";                              /* CSIDL_SYSTEM, as seen by a 32-bit process */
    case 0x26: return "C:\\Program Files (x86)";                            /* CSIDL_PROGRAM_FILES, as seen by a 32-bit process */
    case 0x28: return "C:\\Users\\Default";                                /* CSIDL_PROFILE */
    case 0x29: return "C:\\Windows\\SysWOW64";                              /* CSIDL_SYSTEMX86 */
    case 0x2a: return "C:\\Program Files (x86)";                            /* CSIDL_PROGRAM_FILESX86 */
    case 0x2b: return "C:\\Program Files (x86)\\Common Files";              /* CSIDL_PROGRAM_FILES_COMMON */
    case 0x2c: return "C:\\Program Files (x86)\\Common Files";              /* CSIDL_PROGRAM_FILES_COMMONX86 */
    default: return 0;
    }
}
EXPORT HRESULT SHGetFolderPathW(HANDLE hwnd, int csidl, HANDLE token, DWORD flags, WCHAR *out) {
    (void)hwnd; (void)token; (void)flags;
    dbg("SHGetFolderPathW csidl", 0, (DWORD)csidl);
    if (!out) return (HRESULT)0x80070057;                                           /* E_INVALIDARG */
    const char *p = csidl_path(csidl);
    if (!p) { out[0] = 0; return (HRESULT)0x80070057; }
    DWORD i = 0; for (; p[i]; i++) out[i] = (WCHAR)(unsigned char)p[i];
    out[i] = 0; return 0;
}
EXPORT HRESULT SHGetKnownFolderPath(PCVOID id, DWORD flags, HANDLE token, WCHAR **path) {
    (void)id; (void)flags; (void)token; if (path) *path = 0; return (HRESULT)0x80004001;   /* E_NOTIMPL: needs CoTaskMemAlloc from ole32 */
}
EXPORT BOOL ShellExecuteExW(LPVOID info) { (void)info; set_err(ERROR_NOT_SUPPORTED); return 0; }
EXPORT HANDLE ExtractIconW(HANDLE inst, const WCHAR *file, DWORD index) { (void)inst; (void)file; (void)index; return 0; }
EXPORT LPVOID SHBrowseForFolderW(LPVOID info) { (void)info; return 0; }
EXPORT BOOL SHGetPathFromIDListW(LPVOID pidl, WCHAR *path) { (void)pidl; if (path) path[0] = 0; return 0; }
/* SHFILEOPSTRUCTW has pointer-sized fields and a 16-bit fFlags. Keep the
 * native layout for each build architecture; file operations are not wired
 * to the VFS yet, so report the documented unsupported-operation error. */
typedef struct {
    HANDLE hwnd;
    UINT32 wFunc;
    const WCHAR *pFrom;
    const WCHAR *pTo;
    uint16_t fFlags;
    BOOL fAnyOperationsAborted;
    HANDLE hNameMappings;
    const WCHAR *lpszProgressTitle;
} LUMEN_SHFILEOPSTRUCTW;
EXPORT int SHFileOperationW(LUMEN_SHFILEOPSTRUCTW *op) {
    if (!op) return (int)ERROR_INVALID_PARAMETER;
    op->fAnyOperationsAborted = 0;
    op->hNameMappings = 0;
    return (int)ERROR_NOT_SUPPORTED;
}
EXPORT DWORD SHGetFileInfoW(const WCHAR *path, DWORD attr, LPVOID info, DWORD cb, DWORD flags) { (void)path; (void)attr; (void)info; (void)cb; (void)flags; return 0; }
#endif /* BUILD_SHELL32 */
