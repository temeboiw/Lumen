#!/bin/sh
# Run from the lumen root:  sh apply_lumen_patch.sh   (then: sh build.sh)
set -e
[ -f build.sh ] && [ -d win32 ] && [ -d tools ] || { echo "run this from the lumen root"; exit 1; }
cat > win32/w32_crypt.c <<'LUMEN_EOF_0'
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
EXPORT DWORD SHGetFileInfoW(const WCHAR *path, DWORD attr, LPVOID info, DWORD cb, DWORD flags) { (void)path; (void)attr; (void)info; (void)cb; (void)flags; return 0; }
#endif /* BUILD_SHELL32 */
LUMEN_EOF_0
cat > tools/gen_w32_stubs.py <<'LUMEN_EOF_1'
#!/usr/bin/env python3
"""tools/gen_w32_stubs.py - generates the Win32 surface that NVIDIA's installer modules import but Lumen does not provide yet.
Original code. Run from build.sh before anything is compiled (idempotent). Writes into win32/:
  k32_more.inc, k32_stubs.inc      extra kernel32 exports (real ones / honest "not supported" stubs)   -> included at the end of kernel32.c
  adv_stubs.inc, ole_stubs.inc, usr_stubs.inc                                                         -> included by w32_extra.c
  w32_stub.c + stub_<dll>.def      nine DLLs that did not exist at all (bcrypt msi rpcrt4 setupapi sfc shlwapi userenv version winhttp)
  advapi32.def ole32.def user32.def are merged with the new names (existing names are kept).
Every stub states what it does in its kind: it never pretends to have done work. nargs is the stdcall argument count in 4-byte words
(it only matters on x86: it is what the callee pops)."""
import os, re, sys
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
W = os.path.join(root, 'win32')

KINDS = {  # kind -> (set last error, return value expression)
    'zero':   (None, '0'),            'one': (None, '1'),
    'ns':     (50, '0'),              'neg1ns': (50, '-1'),
    'nf':     (2, '0'),               'ad': (5, '0'),            'nomore': (18, '0'),   'notoken': (1008, '0'),
    'err':    (None, '120'),          # ERROR_CALL_NOT_IMPLEMENTED for APIs that return a Win32 error code
    'hr':     (None, '(intptr_t)(int32_t)0x80004001u'),            # E_NOTIMPL
    'hrcls':  (None, '(intptr_t)(int32_t)0x80040154u'),            # REGDB_E_CLASSNOTREG
    'status': (None, '(intptr_t)(int32_t)0xC00000BBu'),            # STATUS_NOT_SUPPORTED
    'cr':     (None, '0x13'),                                      # CR_FAILURE
    'rpc1722': (None, '1722'),        'rpc1705': (None, '1705'),
    'void':   (None, '0'),
}

# ------------------------------------------------------------------ kernel32 ------------------------------------------------------------------
K32_STUBS = [  # (name, nargs, kind)
 ('ActivateActCtx',2,'ns'),('CreateActCtxW',1,'neg1ns'),('DeactivateActCtx',2,'ns'),('ReleaseActCtx',1,'void'),
 ('CopyFileW',3,'ns'),('CopyFileExW',6,'ns'),('CreateFileMappingW',6,'ns'),('CreateProcessW',10,'ns'),('CreateSemaphoreW',4,'ns'),
 ('CreateToolhelp32Snapshot',2,'neg1ns'),('DeviceIoControl',8,'ns'),('DuplicateHandle',7,'ns'),('GetDiskFreeSpaceW',5,'ns'),
 ('GetExitCodeProcess',2,'ns'),('GetFileInformationByHandle',2,'ns'),('GetFileTime',4,'ns'),('GetOverlappedResult',4,'ns'),
 ('GetProcessTimes',5,'ns'),('MapViewOfFile',5,'ns'),('OpenEventA',3,'nf'),('OpenEventW',3,'nf'),('OpenMutexW',3,'nf'),('OpenProcess',3,'ad'),
 ('Process32FirstW',2,'nomore'),('Process32NextW',2,'nomore'),('ReadConsoleW',5,'ns'),('ReleaseSemaphore',3,'ns'),('ResumeThread',1,'neg1ns'),
 ('SetEndOfFile',1,'ns'),('SetFileTime',4,'ns'),('UnmapViewOfFile',1,'ns'),('VirtualQuery',3,'ns'),('SetThreadPriority',2,'one'),
 ('SetEnvironmentVariableW',2,'ns'),('GetDateFormatW',6,'ns'),('GetTimeFormatW',6,'ns'),('LCMapStringEx',9,'ns'),
]
K32_MORE = r'''
/* ---- generated by tools/gen_w32_stubs.py: real implementations of small kernel32 APIs (single-threaded, UTC, en-US) ---- */
typedef struct { WORD y, mo, dow, d, h, mi, s, ms; } SYSTEMTIME;
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {                 /* days since 1970-01-01 */
    y -= m <= 2; int64_t era = (y >= 0 ? y : y - 399) / 400; unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}
static void civil_from_days(int64_t z, int64_t *y, unsigned *m, unsigned *d) {
    z += 719468; int64_t era = (z >= 0 ? z : z - 146096) / 146097; unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; *y = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100); unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1; *m = mp < 10 ? mp + 3 : mp - 9; *y += *m <= 2;
}
#define FT_EPOCH_DAYS 134774LL                                                       /* 1601-01-01 -> 1970-01-01 */
EXPORT BOOL FileTimeToSystemTime(const FILETIME *ft, SYSTEMTIME *st) {
    if (!ft || !st) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    uint64_t t = ((uint64_t)ft->hi << 32) | ft->lo; if (t >> 63) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    uint64_t ms = t / 10000ULL; uint64_t days = ms / 86400000ULL; uint32_t rem = (uint32_t)(ms % 86400000ULL);
    int64_t y; unsigned m, d; civil_from_days((int64_t)days - FT_EPOCH_DAYS, &y, &m, &d);
    st->y = (WORD)y; st->mo = (WORD)m; st->d = (WORD)d; st->dow = (WORD)((days + 1) % 7);
    st->h = (WORD)(rem / 3600000u); st->mi = (WORD)(rem / 60000u % 60u); st->s = (WORD)(rem / 1000u % 60u); st->ms = (WORD)(rem % 1000u);
    return 1;
}
EXPORT BOOL SystemTimeToFileTime(const SYSTEMTIME *st, FILETIME *ft) {
    if (!st || !ft || st->mo < 1 || st->mo > 12 || st->d < 1 || st->d > 31) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    int64_t days = days_from_civil(st->y, st->mo, st->d) + FT_EPOCH_DAYS;
    uint64_t ms = (uint64_t)days * 86400000ULL + (uint64_t)st->h * 3600000ULL + (uint64_t)st->mi * 60000ULL + (uint64_t)st->s * 1000ULL + st->ms;
    uint64_t t = ms * 10000ULL; ft->lo = (DWORD)t; ft->hi = (DWORD)(t >> 32); return 1;
}
EXPORT void GetSystemTime(SYSTEMTIME *st) { FILETIME ft; GetSystemTimeAsFileTime(&ft); FileTimeToSystemTime(&ft, st); }
EXPORT void GetLocalTime(SYSTEMTIME *st) { GetSystemTime(st); }                    /* no time zone database: local time == UTC */
EXPORT DWORD GetTimeZoneInformation(void *tzi) {
    if (tzi) { memset(tzi, 0, 172); WCHAR *n = (WCHAR *)((char *)tzi + 4); n[0] = 'U'; n[1] = 'T'; n[2] = 'C'; }
    return 0;                                                                        /* TIME_ZONE_ID_UNKNOWN: no daylight saving */
}
EXPORT DWORD GetTickCount(void) { return (DWORD)GetTickCount64(); }
EXPORT int lstrlenW(const WCHAR *s) { return s ? (int)k_wcslen(s) : 0; }
static WCHAR fold(WCHAR c) { return (c >= 'A' && c <= 'Z') ? (WCHAR)(c + 32) : c; }
EXPORT int lstrcmpiW(const WCHAR *a, const WCHAR *b) {
    if (!a || !b) return a == b ? 0 : (a ? 1 : -1);
    while (*a && fold(*a) == fold(*b)) { a++; b++; }
    return (int)fold(*a) - (int)fold(*b);
}
static DWORD cmpstr(DWORD flags, const WCHAR *a, int na, const WCHAR *b, int nb) {   /* CSTR_LESS_THAN 1, EQUAL 2, GREATER 3 */
    if (!a || !b) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (na < 0) na = (int)k_wcslen(a);
    if (nb < 0) nb = (int)k_wcslen(b);
    int i = 0;
    for (; i < na && i < nb; i++) {
        WCHAR x = a[i], y = b[i]; if (flags & 1u) { x = fold(x); y = fold(y); }
        if (x != y) return x < y ? 1 : 3;
    }
    return na == nb ? 2 : (na < nb ? 1 : 3);
}
EXPORT DWORD CompareStringW(DWORD lcid, DWORD flags, const WCHAR *a, int na, const WCHAR *b, int nb) { (void)lcid; return cmpstr(flags, a, na, b, nb); }
EXPORT DWORD CompareStringEx(const WCHAR *loc, DWORD flags, const WCHAR *a, int na, const WCHAR *b, int nb, void *ver, void *res, LPVOID lp) {
    (void)loc; (void)ver; (void)res; (void)lp; return cmpstr(flags, a, na, b, nb);
}
static const char *loc_str(DWORD type) {
    switch (type & 0x0FFFFFFFu) {
    case 0x0001: return "0409";  case 0x0059: return "en";  case 0x005A: return "US";  case 0x005C: return "en-US";
    case 0x000C: case 0x000E + 0x1000: return ",";  case 0x000E: return ".";  case 0x000F: return ",";
    case 0x1004: return "1252";  case 0x0003: return "English (United States)";  case 0x0002: return "English (United States)";
    default: return 0;
    }
}
static int loc_get(DWORD type, WCHAR *buf, int cch) {
    const char *s = loc_str(type); int n;
    if (!s) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    n = (int)k_strlen(s) + 1;
    if (!buf || !cch) return n;
    if (cch < n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    for (int i = 0; i < n; i++) buf[i] = (WCHAR)(unsigned char)s[i];
    return n;
}
EXPORT int GetLocaleInfoW(DWORD lcid, DWORD type, WCHAR *buf, int cch) { (void)lcid; return loc_get(type, buf, cch); }
EXPORT int GetLocaleInfoEx(const WCHAR *name, DWORD type, WCHAR *buf, int cch) { (void)name; return loc_get(type, buf, cch); }
EXPORT DWORD GetUserDefaultLCID(void) { return 0x0409; }
EXPORT DWORD GetThreadLocale(void) { return 0x0409; }
EXPORT BOOL SetThreadLocale(DWORD lcid) { (void)lcid; return 1; }
EXPORT WORD GetSystemDefaultLangID(void) { return 0x0409; }
EXPORT WORD GetUserDefaultUILanguage(void) { return 0x0409; }
EXPORT BOOL IsValidLocale(DWORD lcid, DWORD flags) { (void)flags; return lcid == 0x0409 || lcid == 0x0800 || lcid == 0x0400; }
EXPORT BOOL EnumSystemLocalesW(void *proc, DWORD flags) { (void)proc; (void)flags; return 1; }   /* reports no locales: the callback is never called */
EXPORT BOOL GetStringTypeExW(DWORD lcid, DWORD type, const WCHAR *src, int cch, WORD *out) { (void)lcid; return GetStringTypeW(type, src, cch, out); }
EXPORT HANDLE GlobalAlloc(DWORD flags, SIZE_T n) {                                  /* GMEM_MOVEABLE handles are plain pointers here */
    void *p = HeapAlloc(GetProcessHeap(), 0, n ? n : 1); if (p && (flags & 0x40u)) memset(p, 0, n); return p;
}
EXPORT HANDLE GlobalFree(HANDLE h) { return HeapFree(GetProcessHeap(), 0, h) ? 0 : h; }
EXPORT LPVOID GlobalLock(HANDLE h) { return h; }
EXPORT BOOL GlobalUnlock(HANDLE h) { (void)h; return 0; }
EXPORT void GlobalMemoryStatus(void *ms) { if (ms) { memset(ms, 0, 32); *(DWORD *)ms = 32; } }   /* sizes unknown to this layer: reported as 0 */
EXPORT DWORD GetSystemWindowsDirectoryW(WCHAR *buf, DWORD size) { return GetWindowsDirectoryW(buf, size); }
EXPORT DWORD GetDriveTypeW(const WCHAR *root) { return (!root || (root[1] == ':' && (root[0] | 32) == 'c')) ? 3 : 1; }   /* C: is the one fixed disk */
EXPORT HANDLE CreateEventA(void *sa, BOOL manual, BOOL initial, const char *name) { (void)name; return CreateEventW(sa, manual, initial, 0); }
EXPORT DWORD WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL alertable) { (void)alertable; return WaitForSingleObject(h, ms); }
EXPORT DWORD WaitForMultipleObjects(DWORD n, const HANDLE *hs, BOOL all, DWORD ms) {
    if (!n || n > 64 || !hs) { SetLastError(ERROR_INVALID_PARAMETER); return 0xFFFFFFFFu; }
    ULONGLONG t0 = GetTickCount64();
    for (;;) {
        if (all) { DWORD i = 0; for (; i < n; i++) if (WaitForSingleObject(hs[i], 0) != 0) break; if (i == n) return 0; }
        else for (DWORD i = 0; i < n; i++) if (WaitForSingleObject(hs[i], 0) == 0) return i;
        if (ms == 0 || (ms != 0xFFFFFFFFu && GetTickCount64() - t0 >= ms)) return 0x102;      /* WAIT_TIMEOUT */
        Sleep(1);
    }
}
EXPORT DWORD WaitForMultipleObjectsEx(DWORD n, const HANDLE *hs, BOOL all, DWORD ms, BOOL alertable) { (void)alertable; return WaitForMultipleObjects(n, hs, all, ms); }
EXPORT BOOL TryAcquireSRWLockExclusive(SRWLOCK *l) { if (l->state) return 0; AcquireSRWLockExclusive(l); return 1; }
EXPORT DWORD GetFileSize(HANDLE h, DWORD *high) {
    int64_t sz; if (!GetFileSizeEx(h, &sz)) return 0xFFFFFFFFu;
    if (high) *high = (DWORD)((uint64_t)sz >> 32); return (DWORD)sz;
}
EXPORT DWORD SetFilePointer(HANDLE h, LONG lo, LONG *hi, DWORD method) {
    int64_t off = hi ? (((int64_t)*hi << 32) | (uint32_t)lo) : (int64_t)lo, np;
    if (!SetFilePointerEx(h, off, &np, method)) return 0xFFFFFFFFu;
    if (hi) *hi = (LONG)(np >> 32); return (DWORD)np;
}
EXPORT BOOL GetFileAttributesExW(const WCHAR *name, DWORD level, void *info) {
    DWORD a = GetFileAttributesW(name); DWORD *o = (DWORD *)info; (void)level;
    if (a == 0xFFFFFFFFu || !o) return 0;
    memset(o, 0, 36); o[0] = a;
    if (!(a & 0x10u)) { HANDLE f = CreateFileW(name, 0x80000000u, 1, 0, 3, 0, 0); int64_t sz;
        if (f != (HANDLE)(intptr_t)-1) { if (GetFileSizeEx(f, &sz)) { o[7] = (DWORD)((uint64_t)sz >> 32); o[8] = (DWORD)sz; } CloseHandle(f); } }
    return 1;
}
EXPORT BOOL SetFileAttributesW(const WCHAR *name, DWORD attrs) { (void)attrs; return GetFileAttributesW(name) != 0xFFFFFFFFu; }   /* attributes are not stored; reports success only for existing files */
static DWORD tmpname_counter = 1;
EXPORT DWORD GetTempFileNameW(const WCHAR *dir, const WCHAR *prefix, DWORD unique, WCHAR *out) {
    DWORD n = 0, u = unique ? unique : tmpname_counter++; static const char hex[] = "0123456789abcdef";
    if (!dir || !prefix || !out) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    while (dir[n] && n < 240) { out[n] = dir[n]; n++; }
    if (n && out[n - 1] != '\\' && out[n - 1] != '/') out[n++] = '\\';
    for (int i = 0; i < 3 && prefix[i]; i++) out[n++] = prefix[i];
    for (int sh = 12; sh >= 0; sh -= 4) out[n++] = (WCHAR)hex[(u >> sh) & 15];
    out[n++] = '.'; out[n++] = 't'; out[n++] = 'm'; out[n++] = 'p'; out[n] = 0;
    if (!unique) { HANDLE f = CreateFileW(out, 0x40000000u, 0, 0, 1, 0x80, 0); if (f == (HANDLE)(intptr_t)-1) return 0; CloseHandle(f); }
    return u & 0xFFFF;
}
EXPORT DWORD GetProcessId(HANDLE h) { if (h == GetCurrentProcess()) return GetCurrentProcessId(); SetLastError(ERROR_INVALID_HANDLE); return 0; }
EXPORT BOOL GetProcessAffinityMask(HANDLE h, uintptr_t *proc, uintptr_t *sys) { (void)h; if (proc) *proc = 1; if (sys) *sys = 1; return 1; }
EXPORT uintptr_t SetThreadAffinityMask(HANDLE h, uintptr_t mask) { (void)h; (void)mask; return 1; }   /* one CPU: the previous mask */
EXPORT __attribute__((noreturn)) void FreeLibraryAndExitThread(HANDLE mod, DWORD code) { FreeLibrary(mod); ExitThread(code); }
'''

# ------------------------------------------------------------------ advapi32 / ole32 / user32 ------------------------------------------------------------------
ADV_STUBS = [
 ('AccessCheck',8,'ns'),('AdjustTokenPrivileges',6,'one'),('AllocateAndInitializeSid',11,'ns'),('BuildTrusteeWithSidW',2,'void'),
 ('ChangeServiceConfig2W',3,'ns'),('ChangeServiceConfigW',11,'ns'),('CloseServiceHandle',1,'one'),('ControlService',3,'ns'),
 ('ConvertSecurityDescriptorToStringSecurityDescriptorW',5,'ns'),('ConvertSidToStringSidW',2,'ns'),('ConvertStringSidToSidW',2,'ns'),
 ('CreateServiceW',13,'ns'),('DeleteService',1,'ns'),('DuplicateToken',3,'ns'),('EnumDependentServicesW',6,'ns'),('FreeSid',1,'zero'),
 ('GetFileSecurityW',5,'ns'),('GetNamedSecurityInfoW',8,'err'),('GetSecurityDescriptorControl',3,'ns'),('GetSecurityDescriptorDacl',4,'ns'),
 ('GetSecurityDescriptorSacl',4,'ns'),('InitializeSecurityDescriptor',2,'ns'),('InitiateSystemShutdownW',5,'ns'),('IsValidSecurityDescriptor',1,'zero'),
 ('MapGenericMask',2,'void'),('OpenSCManagerW',3,'ad'),('OpenServiceW',3,'ns'),('OpenThreadToken',4,'notoken'),('QueryServiceConfig2W',5,'ns'),
 ('QueryServiceConfigW',4,'ns'),('QueryServiceObjectSecurity',5,'ns'),('QueryServiceStatusEx',5,'ns'),('RegGetKeySecurity',4,'err'),
 ('RegRenameKey',3,'err'),('SetEntriesInAclW',4,'err'),('SetNamedSecurityInfoW',7,'err'),('SetSecurityDescriptorDacl',4,'ns'),
 ('SetServiceObjectSecurity',3,'ns'),('StartServiceW',3,'ns'),
]
ADV_RAW = r'''
EXPORT int LookupPrivilegeValueW(const WCHAR *sys, const WCHAR *name, uint32_t *luid) {   /* LUIDs are handed out by name order of first use; nothing enforces privileges */
    static unsigned next = 1; (void)sys; (void)name; if (!luid) return 0; luid[0] = next++; luid[1] = 0; return 1;
}
'''
ADV_RAW_NAMES = ['LookupPrivilegeValueW']
OLE_STUBS = [('CoCreateInstance',5,'hrcls'),('CoRegisterClassObject',5,'hr'),('CoRevokeClassObject',1,'hr')]
OLE_RAW = r'''
EXPORT int StringFromGUID2(const uint8_t *g, WCHAR *out, int cch) {
    static const char hex[] = "0123456789ABCDEF"; char t[40]; int n = 0;
    if (!g || !out || cch < 39) return 0;
    t[n++] = '{';
    for (int i = 3; i >= 0; i--) { t[n++] = hex[g[i] >> 4]; t[n++] = hex[g[i] & 15]; } t[n++] = '-';
    for (int i = 5; i >= 4; i--) { t[n++] = hex[g[i] >> 4]; t[n++] = hex[g[i] & 15]; } t[n++] = '-';
    for (int i = 7; i >= 6; i--) { t[n++] = hex[g[i] >> 4]; t[n++] = hex[g[i] & 15]; } t[n++] = '-';
    for (int i = 8; i < 10; i++) { t[n++] = hex[g[i] >> 4]; t[n++] = hex[g[i] & 15]; } t[n++] = '-';
    for (int i = 10; i < 16; i++) { t[n++] = hex[g[i] >> 4]; t[n++] = hex[g[i] & 15]; }
    t[n++] = '}'; t[n] = 0;
    for (int i = 0; i <= n; i++) out[i] = (WCHAR)(unsigned char)t[i];
    return n + 1;
}
'''
OLE_RAW_NAMES = ['StringFromGUID2']
USR_STUBS = [('AllowSetForegroundWindow',1,'one'),('LoadStringW',4,'zero'),('SendMessageTimeoutW',7,'zero')]
USR_RAW = r'''
EXPORT WCHAR *CharNextW(WCHAR *p) { return (p && *p) ? p + 1 : p; }
EXPORT WCHAR *CharUpperW(WCHAR *p) {                                              /* a character (high word zero) or a string; ASCII only */
    if (((uintptr_t)p >> 16) == 0) { WCHAR c = (WCHAR)(uintptr_t)p; return (WCHAR *)(uintptr_t)((c >= 'a' && c <= 'z') ? c - 32 : c); }
    for (WCHAR *q = p; *q; q++) if (*q >= 'a' && *q <= 'z') *q = (WCHAR)(*q - 32);
    return p;
}
EXPORT void *GetLastActivePopup(void *h) { return h; }
EXPORT int GetSystemMetrics(int i) { return i == 0 ? 1024 : i == 1 ? 768 : 0; }  /* SM_CXSCREEN / SM_CYSCREEN placeholders; everything else 0 */
'''
USR_RAW_NAMES = ['CharNextW', 'CharUpperW', 'GetLastActivePopup', 'GetSystemMetrics']


# ------------------------------------------------------------------ oleaut32 (ordinal exports) ------------------------------------------------------------------
# (name, ordinal, nargs). Names 10/11/17/149/150 are the well-known ones; the others are exported as OleautOrdN: their real semantics are unknown here.
OA_FUNCS = [('VariantCopy',10,2),('VariantCopyInd',11,2),('SafeArrayGetDim',17,1),('SysStringByteLen',149,1),('SysAllocStringByteLen',150,2),
            ('OleautOrd40',40,2),('OleautOrd161',161,2),('OleautOrd162',162,5),('OleautOrd163',163,2),('OleautOrd176',176,4),
            ('OleautOrd186',186,1),('OleautOrd277',277,4),('OleautOrd314',314,4)]
OA_CODE = r"""
/* ---- generated by tools/gen_w32_stubs.py ---- */
static HRESULT oa_copy_value(void *dst, const void *src, int deref);
EXPORT HRESULT VariantCopy(void *dst, const void *src) {                          /* ordinal 10 */
    if (dst == src) return 0;
    HRESULT hr = VariantClear(dst); if (hr) return hr;
    return oa_copy_value(dst, src, 0);
}
EXPORT HRESULT VariantCopyInd(void *dst, const void *src) {                        /* ordinal 11 */
    if (dst == src) return 0x80070057;
    HRESULT hr = VariantClear(dst); if (hr) return hr;
    return oa_copy_value(dst, src, 1);
}
static HRESULT oa_copy_value(void *dst, const void *src, int deref) {
    uint16_t vt = *(const uint16_t *)src; const uint8_t *sv = (const uint8_t *)src + 8; uint8_t *dv = (uint8_t *)dst + 8;
    if ((vt & 0x4000) && deref) {                                                  /* VT_BYREF: copy what the pointer points at */
        const uint8_t *p = *(const uint8_t *const *)sv; unsigned base = vt & 0x0FFF; unsigned n;
        if (!p || (vt & 0x2000)) return 0x80070057;
        switch (base) { case 2: case 11: case 18: n = 2; break; case 16: case 17: n = 1; break; case 3: case 4: case 10: case 19: case 22: case 23: n = 4; break;
                        case 5: case 6: case 7: case 20: case 21: n = 8; break; case 8: case 9: case 13: n = sizeof(void *); break; case 12: return VariantCopy(dst, p); default: return 0x80070057; }
        if (base == 8) { *(uint16_t *)dst = 8; *(BSTR *)dv = *(BSTR const *)p ? SysAllocStringLen(*(BSTR const *)p, SysStringLen(*(BSTR const *)p)) : 0; return 0; }
        *(uint16_t *)dst = (uint16_t)base; for (unsigned i = 0; i < n; i++) dv[i] = p[i];
        if (base == 9 || base == 13) { void *u = *(void **)dv; if (u) (*(DWORD (__attribute__((stdcall)) **)(void *))(*(void ***)u + 1))(u); }   /* AddRef */
        return 0;
    }
    for (unsigned i = 0; i < LUMEN_VARIANT_SIZE; i++) ((uint8_t *)dst)[i] = ((const uint8_t *)src)[i];
    if ((vt & 0xFFF) == 8 && !(vt & 0x6000)) { BSTR b = *(BSTR const *)sv; *(BSTR *)dv = b ? SysAllocStringLen(b, SysStringLen(b)) : 0; }
    else if (vt & 0x2000) { void *arr = *(void *const *)sv; if (!(vt & 0x4000) && arr) { void *c = 0; HRESULT hr = SafeArrayCopy(arr, &c); if (hr) { *(uint16_t *)dst = 0; return hr; } *(void **)dv = c; } }
    else if (!(vt & 0x4000) && ((vt & 0xFFF) == 9 || (vt & 0xFFF) == 13)) { void *u = *(void *const *)sv; if (u) (*(DWORD (__attribute__((stdcall)) **)(void *))(*(void ***)u + 1))(u); }
    return 0;
}
EXPORT uint32_t SafeArrayGetDim(void *a) { return a ? *(uint16_t *)a : 0; }       /* ordinal 17: SAFEARRAY.cDims is the first field */
EXPORT unsigned SysStringByteLen(BSTR b) { return b ? *(DWORD *)((uint8_t *)b - 4) : 0; }   /* ordinal 149 */
EXPORT BSTR SysAllocStringByteLen(const char *s, unsigned len) {                  /* ordinal 150 */
    BSTR b = SysAllocStringLen(0, (len + 1) / 2); if (!b) return 0;
    if (s) memcpy(b, s, len);
    *(DWORD *)((uint8_t *)b - 4) = len; return b;
}
"""

# ------------------------------------------------------------------ new DLLs ------------------------------------------------------------------
NEWDLLS = [  # (dll, base, [(name, nargs, kind)], raw code, raw names)
 ('bcrypt', 0x25000000, [('BCryptOpenAlgorithmProvider',4,'status'),('BCryptCloseAlgorithmProvider',2,'zero'),('BCryptGetProperty',6,'status'),
    ('BCryptCreateHash',7,'status'),('BCryptHashData',4,'status'),('BCryptFinishHash',4,'status'),('BCryptDestroyHash',1,'zero')], '', []),
 ('rpcrt4', 0x26000000, [('RpcBindingFree',1,'zero'),('RpcBindingFromStringBindingW',2,'rpc1722'),('RpcStringBindingComposeW',6,'rpc1722'),
    ('RpcStringFreeW',1,'zero'),('UuidFromStringW',2,'rpc1705'),('UuidToStringW',2,'rpc1705')],
  r'''
EXPORTC intptr_t NdrClientCall2(void *stub, void *fmt, ...) { (void)stub; (void)fmt; return 1722; }   /* RPC_S_SERVER_UNAVAILABLE; cdecl, caller cleans */
static uint32_t uuid_state = 0x9E3779B9u;
EXPORT intptr_t UuidCreate(uint8_t *u) {                                         /* NOT cryptographically random: xorshift seeded from the tick counter */
    if (!u) return 87;
    if (uuid_state == 0x9E3779B9u) { uint32_t lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); uuid_state ^= lo ^ (hi * 2654435761u); if (!uuid_state) uuid_state = 1; }
    for (int i = 0; i < 16; i++) { uuid_state ^= uuid_state << 13; uuid_state ^= uuid_state >> 17; uuid_state ^= uuid_state << 5; u[i] = (uint8_t)uuid_state; }
    u[7] = (u[7] & 0x0F) | 0x40; u[8] = (u[8] & 0x3F) | 0x80; return 0;       /* RFC 4122 version 4 layout */
}
''', ['NdrClientCall2', 'UuidCreate']),
 ('setupapi', 0x27000000, [('CMP_WaitNoPendingInstallEvents',1,'zero'),('CM_Get_DevNode_Status',4,'cr'),('CM_Get_Device_IDW',4,'cr'),('SetupCloseInfFile',1,'void'),
    ('SetupDiBuildClassInfoList',4,'ns'),('SetupDiBuildDriverInfoList',3,'ns'),('SetupDiCreateDeviceInfoList',2,'neg1ns'),('SetupDiDeleteDeviceInfo',2,'ns'),
    ('SetupDiDestroyDeviceInfoList',1,'one'),('SetupDiEnumDeviceInfo',3,'nomore'),('SetupDiEnumDriverInfoW',5,'nomore'),
    ('SetupDiGetActualSectionToInstallExW',8,'ns'),('SetupDiGetClassDevsW',4,'neg1ns'),('SetupDiGetClassRegistryPropertyW',7,'ns'),
    ('SetupDiGetDeviceInstallParamsW',3,'ns'),('SetupDiGetDeviceInstanceIdW',5,'ns'),('SetupDiGetDeviceRegistryPropertyW',7,'ns'),
    ('SetupDiGetDriverInfoDetailW',5,'ns'),('SetupDiOpenDevRegKey',6,'neg1ns'),('SetupDiOpenDeviceInfoW',4,'ns'),('SetupDiSetClassRegistryPropertyW',5,'ns'),
    ('SetupDiSetDeviceInstallParamsW',3,'ns'),('SetupDiSetDeviceRegistryPropertyW',5,'ns'),('SetupDiSetSelectedDevice',2,'ns'),
    ('SetupDiSetSelectedDriverW',3,'ns'),('SetupFindFirstLineW',4,'ns'),('SetupFindNextLine',3,'ns'),('SetupFindNextMatchLineW',4,'ns'),
    ('SetupGetFieldCount',1,'zero'),('SetupGetIntField',3,'ns'),('SetupGetStringFieldW',5,'ns'),('SetupOpenAppendInfFileW',3,'ns'),
    ('SetupOpenInfFileW',4,'neg1ns'),('SetupUninstallOEMInfW',3,'ns')], '', []),
 ('sfc', 0x28000000, [('SfcIsFileProtected',2,'zero')], '', []),
 ('shlwapi', 0x29000000, [('PathCreateFromUrlW',4,'hr'),('UrlIsW',2,'zero')],
  r'''
EXPORT WCHAR *PathFindFileNameW(WCHAR *p) { WCHAR *r = p; if (!p) return p; for (; *p; p++) if (*p == '\\' || *p == '/') r = p + 1; return r; }
EXPORT int PathIsURLW(const WCHAR *p) {                                          /* "scheme:" with 2..16 letters/digits/+-. before the colon (so "C:\\" is not a URL) */
    int n = 0; if (!p) return 0;
    while (p[n] && n < 17 && (((p[n] | 32) >= 'a' && (p[n] | 32) <= 'z') || (p[n] >= '0' && p[n] <= '9') || p[n] == '+' || p[n] == '-' || p[n] == '.')) n++;
    return n >= 2 && n <= 16 && p[n] == ':';
}
''', ['PathFindFileNameW', 'PathIsURLW']),
 ('userenv', 0x2A000000, [('UnloadUserProfile',2,'one')], '', []),
 ('version', 0x2B000000, [('GetFileVersionInfoSizeW',2,'ns'),('GetFileVersionInfoW',4,'ns'),('VerQueryValueW',4,'ns')], '', []),
 ('winhttp', 0x2C000000, [('WinHttpOpen',5,'ns'),('WinHttpCloseHandle',1,'one'),('WinHttpConnect',4,'ns'),('WinHttpCrackUrl',4,'ns'),('WinHttpOpenRequest',7,'ns'),
    ('WinHttpQueryDataAvailable',2,'ns'),('WinHttpQueryHeaders',6,'ns'),('WinHttpReadData',4,'ns'),('WinHttpReceiveResponse',2,'ns'),
    ('WinHttpSendRequest',7,'ns'),('WinHttpSetOption',4,'ns')], '', []),
]
MSI_ORD = [8, 32, 70, 88, 92, 116, 141, 157, 159, 160, 281]   # msi.dll is imported by ordinal; ordinals are exported as MsiOrdN

SETERR = r'''
#ifndef STUB_SETERR
static void stub_seterr(unsigned e) {
#if defined(__i386__)
    uint32_t teb; __asm__ volatile("movl %%fs:0x18,%0" : "=r"(teb)); if (teb) *(uint32_t *)(teb + 0x34u) = e;
#else
    uint64_t teb; __asm__ volatile("movq %%gs:0x30,%0" : "=r"(teb)); if (teb) *(uint32_t *)(uintptr_t)(teb + 0x68u) = e;
#endif
}
#define STUB_SETERR(e) stub_seterr(e)
#endif
'''
def emit(stubs, cdecl=False):
    out = []
    for name, n, kind in stubs:
        err, ret = KINDS[kind]
        params = ', '.join('uintptr_t a%d' % i for i in range(n)) or 'void'
        body = ''
        if err is not None: body += ' STUB_SETERR(%d);' % err
        unused = ' '.join('(void)a%d;' % i for i in range(n))
        out.append('EXPORT intptr_t %s(%s) { %s%s return %s; }   /* %s */\n' % (name, params, unused, body, ret, kind))
    return ''.join(out)

def write(path, text):
    full = os.path.join(W, path)
    if os.path.exists(full) and open(full).read() == text: return
    open(full, 'w', newline='\n').write(text)

def merge_def(fname, lib, names):
    p = os.path.join(W, fname); cur = []
    if os.path.exists(p):
        for l in open(p).read().splitlines():
            if l.startswith('    ') and l.strip(): cur.append(l.strip())
    allnames = cur + [n for n in names if n not in cur]
    write(fname, 'LIBRARY %s\nEXPORTS\n' % lib + ''.join('    %s\n' % n for n in allnames))

hdr = '/* GENERATED by tools/gen_w32_stubs.py - do not edit; edit the tables in that script. */\n'
write('k32_stubs.inc', hdr + '#define STUB_SETERR(e) SetLastError(e)\n' + emit(K32_STUBS))
write('k32_more.inc', hdr + K32_MORE)
write('adv_stubs.inc', hdr + SETERR + emit(ADV_STUBS) + ADV_RAW)
write('ole_stubs.inc', hdr + SETERR + emit(OLE_STUBS) + OLE_RAW)
write('usr_stubs.inc', hdr + SETERR + emit(USR_STUBS) + USR_RAW)
merge_def('advapi32.def', 'advapi32.dll', [s[0] for s in ADV_STUBS] + ADV_RAW_NAMES)
merge_def('ole32.def', 'ole32.dll', [s[0] for s in OLE_STUBS] + OLE_RAW_NAMES)
merge_def('user32.def', 'user32.dll', [s[0] for s in USR_STUBS] + USR_RAW_NAMES)

c = [hdr, '''#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
typedef uint16_t WCHAR;
#define EXPORTC __declspec(dllexport)
#if defined(__i386__)
#define EXPORT __declspec(dllexport) __attribute__((stdcall))
#else
#define EXPORT __declspec(dllexport)
#endif
''', SETERR]
for dll, base, stubs, raw, rawn in NEWDLLS:
    c.append('\n#ifdef BUILD_%s\n%s%s#endif\n' % (dll.upper(), emit(stubs), raw))
    names = [s[0] for s in stubs] + rawn
    write('stub_%s.def' % dll, 'LIBRARY %s.dll\nEXPORTS\n' % dll + ''.join('    %s\n' % n for n in names))
c.append('\n#ifdef BUILD_MSI\n' + ''.join('EXPORT intptr_t MsiOrd%d(void) { return 120; }   /* ordinal %d: signature unknown, reports ERROR_CALL_NOT_IMPLEMENTED */\n' % (o, o) for o in MSI_ORD) + '#endif\n')
write('stub_msi.def', 'LIBRARY msi.dll\nEXPORTS\n' + ''.join('    MsiOrd%d @%d\n' % (o, o) for o in MSI_ORD))
write('w32_stub.c', ''.join(c))
# the loop in build.sh reads this list: name:base
write('stub_dlls.txt', ''.join('%s:0x%08X\n' % (d[0], d[1]) for d in NEWDLLS) + 'msi:0x2D000000\n')

oa = OA_CODE
for name, ordn, n in OA_FUNCS:
    if name.startswith('OleautOrd'):
        oa += 'EXPORT intptr_t %s(%s) { %s return (intptr_t)(int32_t)0x80004001u; }   /* ordinal %d: semantics unknown here -> E_NOTIMPL */\n' % (name, ', '.join('uintptr_t a%d' % i for i in range(n)), ' '.join('(void)a%d;' % i for i in range(n)), ordn)
write('oa_stubs.inc', hdr + oa)
def merge_lines(fname, make, key):
    p = os.path.join(W, fname); cur = open(p).read().splitlines()
    for name, ordn, n in OA_FUNCS:
        if not any(re.search(r'@%d\b' % ordn, l) for l in cur): cur.append(make(name, ordn, n))
    write(fname, '\n'.join(cur) + '\n')
merge_lines('oleaut32.def', lambda nm, o, n: '    %s @%d' % (nm, o), 0)
merge_lines('oleaut32_ord.def', lambda nm, o, n: '    %s @%d NONAME' % (nm, o), 0)
merge_lines('oleaut32_x86.def', lambda nm, o, n: '    %s=_%s@%d @%d NONAME' % (nm, nm, 4 * n, o), 0)
print('gen_w32_stubs: %d kernel32 stubs, %d advapi32, %d ole32, %d user32, %d new DLLs' % (len(K32_STUBS), len(ADV_STUBS), len(OLE_STUBS), len(USR_STUBS), len(NEWDLLS) + 1))
LUMEN_EOF_1
cat > build.sh <<'LUMEN_EOF_2'
#!/bin/sh
# LUMEN OS (NT-style) build script. Needs: clang, lld (lld-link), xorriso, mtools.
# Works in proot / proot-distro / Termux: userspace tools only, no root, no mounts, no loop devices.
set -e
cd "$(dirname "$0")"
B=build; mkdir -p $B/user
. tools/env.sh
check_toolchain
check_iso_tools            # fail now, not after the whole compile
echo "== toolchain: $CLANG | $LLD_LINK"
python3 tools/gen_w32_stubs.py            # kernel32/advapi32/ole32/user32 additions + stub DLLs for NVIDIA's installer modules

# 1. boot manager (bootmgfw.efi / BOOTX64.EFI)
echo "== [1/5] boot manager"
$CLANG -target x86_64-unknown-windows -ffreestanding -fshort-wchar -mno-red-zone -fno-stack-protector -mno-stack-arg-probe -O2 -Wall -Wno-unused-function -c boot/loader.c -o $B/loader.o
$LLD_LINK /subsystem:efi_application /entry:efi_main /nodefaultlib /out:$B/BOOTX64.EFI $B/loader.o

# 2. kernel-mode images: ntoskrnl.exe, hal.dll, bootvid.dll, drivers\*.sys
echo "== [2/5] kernel-mode images"
sh build_kernel.sh

# 3. user-mode executables (PE, Windows x64 ABI)
echo "== [3/5] user-mode programs"
UF="-target x86_64-unknown-windows -ffreestanding -fno-stack-protector -mno-red-zone -mgeneral-regs-only -mno-stack-arg-probe -fno-builtin -fno-unwind-tables -fno-asynchronous-unwind-tables -O2 -Wall -Wno-unused-function"
$CLANG $UF -c user/lib.c -o $B/user/lib.o
for pair in smss:smss sh:cmd desk:explorer sysinfo:systeminfo hello:hello plasma:plasma stars:stars lspci:lspci dxdiag:dxdiag; do
  src=${pair%%:*}; out=${pair##*:}
  $CLANG $UF -c user/$src.c -o $B/user/$src.o
  $LLD_LINK /subsystem:console /entry:mainCRTStartup /nodefaultlib /base:0x140000000 /fixed /out:$B/user/$out.exe $B/user/lib.o $B/user/$src.o
done

# 3b. Win32 layer (milestone 1): kernel32.dll built from Lumen source + exes that import it like any Windows program
echo "== [3b] win32: kernel32.dll + test programs"
mkdir -p $B/win32
$CLANG $UF -c win32/kernel32.c -o $B/win32/kernel32.o
$LLD_LINK /dll /noentry /nodefaultlib /subsystem:console /base:0x180000000 /fixed /dynamicbase:no /def:win32/kernel32.def /out:$B/win32/kernel32.dll /implib:$B/win32/kernel32.lib $B/win32/kernel32.o
# Native x64 ntdll: PE exception-directory lookup and UNWIND_INFO processing.
$CLANG $UF -c win32/ntdll_x64.c -o $B/win32/ntdll_x64.o
$LLD_LINK /dll /noentry /nodefaultlib /subsystem:console /base:0x180500000 /fixed /dynamicbase:no /def:win32/ntdll_x64.def /out:$B/win32/ntdll.dll /implib:$B/win32/ntdll.lib $B/win32/ntdll_x64.o
$LLD_LINK /lib /machine:x64 /def:win32/badk32.def /out:$B/win32/badk32.lib >/dev/null
for t in w32hello:kernel32 w32crt:kernel32 w32fs:kernel32 w32res:kernel32 w32bad:badk32 w32thread:kernel32; do
  src=${t%%:*}; lib=${t##*:}
  $CLANG $UF -c user/$src.c -o $B/win32/$src.o
  $LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/$src.exe $B/win32/$src.o $B/win32/$lib.lib
done
$CLANG $UF -funwind-tables -fasynchronous-unwind-tables -c user/w64unwind.c -o $B/win32/w64unwind.o
$LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/w64unwind.exe $B/win32/w64unwind.o $B/win32/kernel32.lib $B/win32/ntdll.lib

# 3c. advapi32 / ole32 / oleaut32 / user32 (one source, four DLLs, each at its own fixed base) + the milestone-3 self-test
echo "== [3c] win32: advapi32 ole32 oleaut32 user32"
for d in advapi32:0x180100000 ole32:0x180200000 oleaut32:0x180300000 user32:0x180400000; do
  n=${d%%:*}; base=${d##*:}; up=$(echo $n | tr a-z A-Z)
  $CLANG $UF -DBUILD_$up -c win32/w32_extra.c -o $B/win32/$n.o
  $LLD_LINK /dll /noentry /nodefaultlib /subsystem:console /base:$base /fixed /dynamicbase:no /def:win32/$n.def /out:$B/win32/$n.dll /implib:$B/win32/$n.lib $B/win32/$n.o
done
# 3d. SysWOW64 x86 DLLs: separate I386 PE32 images.
echo "== [3d] SysWOW64: x86 kernel32 / advapi32 / ole32 / oleaut32 / user32"
mkdir -p $B/syswow
WF="-target i686-unknown-windows -ffreestanding -fno-omit-frame-pointer -fno-stack-protector -fno-builtin -fno-unwind-tables -fno-asynchronous-unwind-tables -O2 -Wall -Wno-unused-function"
$CLANG $WF -c win32/compiler_rt_x86.c -o $B/syswow/compiler_rt.o
$CLANG $WF -c win32/ntdll_x86.c -o $B/syswow/ntdll.o
$LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:0x50000000 /fixed /dynamicbase:no /kill-at /def:win32/ntdll_x86.def /out:$B/syswow/ntdll.dll $B/syswow/ntdll.o
$CLANG $WF -c win32/kernel32.c -o $B/syswow/kernel32.o
$LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:0x60000000 /fixed /dynamicbase:no /kill-at /def:win32/kernel32.def /out:$B/syswow/kernel32.dll $B/syswow/kernel32.o $B/syswow/compiler_rt.o
for d in advapi32:0x61000000 ole32:0x63000000 oleaut32:0x64000000 user32:0x62000000; do
  n=${d%%:*}; base=${d##*:}; up=$(echo $n | tr a-z A-Z)
  $CLANG $WF -DBUILD_$up -c win32/w32_extra.c -o $B/syswow/$n.o
  DEF=win32/$n.def
  if [ "$n" = oleaut32 ]; then DEF=win32/oleaut32_x86.def; fi
  $LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:$base /fixed /dynamicbase:no /kill-at /def:$DEF /out:$B/syswow/$n.dll $B/syswow/$n.o $B/syswow/compiler_rt.o
done
$LLD_LINK /lib /machine:x86 /def:win32/kernel32.def /out:$B/syswow/kernel32.lib >/dev/null
$LLD_LINK /lib /machine:x86 /def:win32/ntdll_x86.def /out:$B/syswow/ntdll.lib >/dev/null
$LLD_LINK /lib /machine:x86 /def:win32/advapi32.def /out:$B/syswow/advapi32.lib >/dev/null
$LLD_LINK /lib /machine:x86 /def:win32/user32.def /out:$B/syswow/user32.lib >/dev/null

# 3d2. SysWOW64 crypto / trust / device-store family (win32/w32_crypt.c, one source, ten DLLs)
# Bases must lie in 0x24000000-0x4C000000: that is the only window the run-time loader (kernel/ldr.c ldr_range_ok) allows an x86 DLL outside the boot-time images.
echo "== [3d2] SysWOW64: crypt32 cryptbase msasn1 cryptnet drvstore devobj wldp wintrust appmodel shell32"
for d in \
  crypt32:0x40000000:crypt32 \
  cryptbase:0x41000000:cryptbase \
  msasn1:0x42000000:msasn1 \
  cryptnet:0x43000000:cryptnet \
  drvstore:0x44000000:drvstore \
  devobj:0x45000000:devobj \
  wldp:0x46000000:wldp \
  wintrust:0x47000000:wintrust \
  appmodel:0x48000000:api-ms-win-appmodel-runtime-l1-1-2 \
  shell32:0x49000000:shell32; do
  n=${d%%:*}; rest=${d#*:}; base=${rest%%:*}; outname=${rest#*:}; up=$(echo $n | tr a-z A-Z)
  case $n in
    crypt32)   EXP="CertOpenStore CertOpenSystemStoreW CertCloseStore CertEnumCertificatesInStore CertFindCertificateInStore CertGetIssuerCertificateFromStore CertDuplicateCertificateContext CertFreeCertificateContext CertGetCertificateContextProperty CertAddCertificateContextToStore CertFindExtension CertGetNameStringA CertGetCertificateChain CertFreeCertificateChain CertCreateCertificateChainEngine CertFreeCertificateChainEngine CertVerifyCertificateChainPolicy CryptDecodeObjectEx CryptQueryObject CryptMsgClose CryptMsgGetParam PFXImportCertStore CryptStringToBinaryA" ;;
    cryptbase) EXP="SystemFunction040 SystemFunction041" ;;
    msasn1)    EXP="ASN1_CloseModule" ;;
    cryptnet)  EXP="CryptGetObjectUrl CryptRetrieveObjectByUrlW" ;;
    drvstore)  EXP="LumenDrvStoreStub" ;;
    devobj)    EXP="LumenDevObjStub" ;;
    wldp)      EXP="WldpGetLockdownPolicy WldpIsDynamicCodePolicyEnabled WldpQueryDynamicCodeTrust" ;;
    wintrust)  EXP="WinVerifyTrust WinVerifyTrustEx WTHelperProvDataFromStateData WTHelperGetProvSignerFromChain WTHelperGetProvCertFromChain" ;;
    shell32)   EXP="SHGetFolderPathW SHGetKnownFolderPath ShellExecuteExW ExtractIconW SHBrowseForFolderW SHGetPathFromIDListW SHGetFileInfoW" ;;
    appmodel)  EXP="GetCurrentPackageId GetCurrentPackageFullName GetCurrentPackageFamilyName GetCurrentPackagePath GetCurrentApplicationUserModelId" ;;
  esac
  { printf 'LIBRARY %s.dll\nEXPORTS\n' "$outname"; for e in $EXP; do printf '    %s\n' "$e"; done; } > $B/win32/crypt_$n.def
  $CLANG $WF -DBUILD_$up -c win32/w32_crypt.c -o $B/syswow/crypt_$n.o
  $LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:$base /fixed /dynamicbase:no /kill-at /def:$B/win32/crypt_$n.def /out:$B/syswow/$outname.dll $B/syswow/crypt_$n.o
done

# 3d3. SysWOW64: DLLs that NVIDIA's installer imports and Lumen did not have at all (win32/w32_stub.c, generated; bases 0x25000000-0x2D000000 stay inside the loader's window)
echo "== [3d3] SysWOW64: $(cut -d: -f1 win32/stub_dlls.txt | tr '\n' ' ')"
for d in $(cat win32/stub_dlls.txt); do
  n=${d%%:*}; base=${d#*:}; up=$(echo $n | tr a-z A-Z)
  $CLANG $WF -DBUILD_$up -c win32/w32_stub.c -o $B/syswow/stub_$n.o
  $LLD_LINK /machine:x86 /dll /noentry /nodefaultlib /subsystem:console /base:$base /fixed /dynamicbase:no /kill-at /def:win32/stub_$n.def /out:$B/syswow/$n.dll $B/syswow/stub_$n.o
done

# x86 C++ EH establisher, ntdll dispatch and RtlUnwind regression test (SysWOW64).
$CLANG $WF -c user/w32eh.c -o $B/syswow/w32eh.o
$LLD_LINK /machine:x86 /subsystem:console /entry:w32start /nodefaultlib /base:0x14000000 /fixed \
  /alternatename:__imp__GetStdHandle@4=__imp__GetStdHandle \
  /alternatename:__imp__WriteFile@20=__imp__WriteFile \
  /alternatename:__imp__RaiseException@16=__imp__RaiseException \
  /alternatename:__imp__RtlUnwind@16=__imp__RtlUnwind \
  /alternatename:__imp__RtlDispatchException@8=__imp__RtlDispatchException \
  /alternatename:__imp__ExitProcess@4=__imp__ExitProcess \
  /out:$B/user/w32eh.exe $B/syswow/w32eh.o $B/syswow/kernel32.lib $B/syswow/ntdll.lib

$LLD_LINK /lib /machine:x64 /def:win32/oleaut32_ord.def /out:$B/win32/oleaut32_ord.lib >/dev/null
$CLANG $UF -c user/w32adv.c -o $B/win32/w32adv.o
$LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/w32adv.exe $B/win32/w32adv.o $B/win32/kernel32.lib $B/win32/advapi32.lib $B/win32/ole32.lib $B/win32/user32.lib $B/win32/oleaut32_ord.lib

# 3e. run-time loader (LoadLibrary) self-test: w32ldr.exe + three test DLLs, for x64 and for I386 (SysWOW64)
echo "== [3e] run-time loader tests"
cat > $B/win32/w32ldrdll1.def <<'EOT'
LIBRARY w32ldrdll.dll
EXPORTS
    W32LdrAdd
    W32LdrAttaches
    W32LdrFwd = kernel32.GetCurrentProcessId
EOT
cat > $B/win32/w32ldrdll2.def <<'EOT'
LIBRARY w32ldrdll2.dll
EXPORTS
    W32LdrAdd3
EOT
cat > $B/win32/w32ldrdll3.def <<'EOT'
LIBRARY w32ldrdll3.dll
EXPORTS
    DllMain
EOT
for v in 1:w32ldrdll 2:w32ldrdll2 3:w32ldrdll3; do
  id=${v%%:*}; n=${v##*:}
  $CLANG $UF -DDLL_ID=$id -c user/w32ldrdll.c -o $B/win32/$n.o
  extra=""; [ "$id" = 2 ] && extra="$B/win32/w32ldrdll.lib"
  $LLD_LINK /dll /entry:DllMain /nodefaultlib /subsystem:console /fixed:no /dynamicbase /base:0x180600000 /def:$B/win32/w32ldrdll$id.def /out:$B/win32/$n.dll /implib:$B/win32/$n.lib $B/win32/$n.o $B/win32/kernel32.lib $extra
done
$CLANG $UF -c user/w32ldr.c -o $B/win32/w32ldr.o
$LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/w32ldr.exe $B/win32/w32ldr.o $B/win32/kernel32.lib
# I386 flavour. Stdcall imports of the undecorated import libraries are bound with /alternatename, like w32eh above.
ALT=""; for f in GetStdHandle:4 WriteFile:20 ExitProcess:4 LoadLibraryA:4 GetProcAddress:8 FreeLibrary:4 GetModuleHandleA:4 GetModuleFileNameA:12 GetLastError:0 GetCurrentProcessId:0 W32LdrAdd:8; do
  ALT="$ALT /alternatename:__imp__${f%%:*}@${f##*:}=__imp__${f%%:*}"
done
$LLD_LINK /lib /machine:x86 /def:$B/win32/w32ldrdll1.def /out:$B/syswow/w32ldrdll.lib >/dev/null
$LLD_LINK /lib /machine:x86 /def:win32/kernel32.def /out:$B/syswow/kernel32_all.lib >/dev/null
for v in 1:w32ldrdll 2:w32ldrdll2 3:w32ldrdll3; do
  id=${v%%:*}; n=${v##*:}
  $CLANG $WF -DDLL_ID=$id -c user/w32ldrdll.c -o $B/syswow/$n.o
  extra=""; [ "$id" = 2 ] && extra="$B/syswow/w32ldrdll.lib"
  $LLD_LINK /machine:x86 /dll /entry:DllMain@12 /nodefaultlib /subsystem:console /base:0x10000000 /kill-at $ALT /def:$B/win32/w32ldrdll$id.def /out:$B/syswow/$n.dll $B/syswow/$n.o $B/syswow/kernel32_all.lib $extra
done
# lld prefixes the forwarder of an I386 export with "_" ("_kernel32.X"); Windows tools do not. Patch the test DLL in place.
python3 - $B/syswow/w32ldrdll.dll <<'EOT'
import sys
p=sys.argv[1]; d=open(p,"rb").read(); o=b"_kernel32.GetCurrentProcessId\0"
open(p,"wb").write(d.replace(o,o[1:]+b"\0"))
EOT
$CLANG $WF -c user/w32ldr.c -o $B/syswow/w32ldr.o
$LLD_LINK /machine:x86 /subsystem:console /entry:w32start /nodefaultlib /base:0x14000000 /fixed $ALT /out:$B/user/w32ldr32.exe $B/syswow/w32ldr.o $B/syswow/kernel32_all.lib

# 4. boot configuration files
echo "== [4/5] boot configuration"
mkdir -p $B/config
cat > $B/config/bootdrivers.txt <<'EOT'
# boot-start drivers, loaded from \Windows\System32\drivers by the boot manager
i8042prt.sys
basicdisplay.sys
bochsvga.sys
viogpudo.sys
nvprobe.sys
EOT
cat > $B/config/bootfiles.txt <<'EOT'
# files preloaded into the RAM disk (C:\)
\Windows\System32\ntoskrnl.exe
\Windows\System32\hal.dll
\Windows\System32\bootvid.dll
\Windows\System32\drivers\i8042prt.sys
\Windows\System32\drivers\basicdisplay.sys
\Windows\System32\drivers\bochsvga.sys
\Windows\System32\drivers\viogpudo.sys
\Windows\System32\drivers\nvprobe.sys
\Windows\System32\config\bootdrivers.txt
\Windows\System32\smss.exe
\Windows\System32\cmd.exe
\Windows\System32\explorer.exe
\Windows\System32\systeminfo.exe
\Windows\System32\hello.exe
\Windows\System32\plasma.exe
\Windows\System32\stars.exe
\Windows\System32\lspci.exe
\Windows\System32\dxdiag.exe
\Windows\System32\kernel32.dll
\Windows\System32\ntdll.dll
\Windows\System32\w64unwind.exe
\Windows\System32\advapi32.dll
\Windows\System32\ole32.dll
\Windows\System32\oleaut32.dll
\Windows\System32\user32.dll
\Windows\SysWOW64\ntdll.dll
\Windows\SysWOW64\kernel32.dll
\Windows\SysWOW64\advapi32.dll
\Windows\SysWOW64\ole32.dll
\Windows\SysWOW64\oleaut32.dll
\Windows\SysWOW64\user32.dll
\Windows\SysWOW64\crypt32.dll
\Windows\SysWOW64\cryptbase.dll
\Windows\SysWOW64\msasn1.dll
\Windows\SysWOW64\cryptnet.dll
\Windows\SysWOW64\drvstore.dll
\Windows\SysWOW64\devobj.dll
\Windows\SysWOW64\wldp.dll
\Windows\SysWOW64\wintrust.dll
\Windows\SysWOW64\api-ms-win-appmodel-runtime-l1-1-2.dll
\Windows\SysWOW64\shell32.dll
\Windows\SysWOW64\bcrypt.dll
\Windows\SysWOW64\rpcrt4.dll
\Windows\SysWOW64\setupapi.dll
\Windows\SysWOW64\sfc.dll
\Windows\SysWOW64\shlwapi.dll
\Windows\SysWOW64\userenv.dll
\Windows\SysWOW64\version.dll
\Windows\SysWOW64\winhttp.dll
\Windows\SysWOW64\msi.dll
\Windows\System32\w32adv.exe
\Windows\System32\w32hello.exe
\Windows\System32\w32crt.exe
\Windows\System32\w32fs.exe
\Windows\System32\w32res.exe
\Windows\System32\w32bad.exe
\Windows\System32\w32thread.exe
\Windows\System32\w32eh.exe
\Windows\System32\w32ldr.exe
\Windows\System32\w32ldr32.exe
\Windows\System32\w32ldrdll.dll
\Windows\System32\w32ldrdll2.dll
\Windows\System32\w32ldrdll3.dll
\Windows\SysWOW64\w32ldrdll.dll
\Windows\SysWOW64\w32ldrdll2.dll
\Windows\SysWOW64\w32ldrdll3.dll
\readme.txt
EOT

# files dropped into extras/ (e.g. a program to try on Lumen) are copied to \Windows\System32 and preloaded like everything else
for f in extras/*; do
  if [ -f "$f" ]; then
    printf '%s\n' "\\Windows\\System32\\$(basename "$f")" >> $B/config/bootfiles.txt
    sz=$(wc -c < "$f"); if [ "$sz" -gt 8388608 ]; then echo "WARNING: extras/$(basename "$f") is $sz bytes; Lumen keeps at most 8388608 bytes per file"; fi
  fi
done

# directories in extras/ (e.g. extras/NVI2/) are copied to \\Windows\\System32\\<dir> and every file inside is preloaded too
if [ -d extras ]; then
  find extras -mindepth 2 -type f 2>/dev/null | sort | while IFS= read -r f; do
    rel=${f#extras/}
    bp="\\Windows\\System32\\$(printf '%s' "$rel" | tr '/' '\\')"
    [ ${#bp} -gt 90 ] && echo "WARNING: $bp is longer than 90 characters; Lumen paths are limited to 95"
    sz=$(wc -c < "$f"); [ "$sz" -gt 8388608 ] && echo "WARNING: $f is $sz bytes; Lumen keeps at most 8388608 bytes per file"
    printf '%s\n' "$bp" >> $B/config/bootfiles.txt
  done
fi

# 5. boot volume image + ISO
echo "== [5/5] boot volume + ISO"
sh tools/mkiso.sh
LUMEN_EOF_2
cat > tools/mkiso.sh <<'LUMEN_EOF_3'
#!/bin/sh
# Builds lumen.iso: El Torito UEFI boot image (FAT) with a Windows-style tree, USB-hybrid (GPT).
# mtools + xorriso only: no mount, no loop device, no root -> works inside proot.
set -e
cd "$(dirname "$0")/.."
B=build; mkdir -p $B
. tools/env.sh
check_iso_tools

rm -rf iso && mkdir -p iso/EFI
IMG=$B/efiboot.img
rm -f $IMG
EXTRA_KB=$(du -sk extras 2>/dev/null | cut -f1); [ -n "$EXTRA_KB" ] || EXTRA_KB=0
IMG_MB=$(( 16 + EXTRA_KB / 512 + 8 ))              # room for everything in extras/ (twice: ESP copy + slack)
dd if=/dev/zero of=$IMG bs=1048576 count=$IMG_MB 2>/dev/null
mformat -i $IMG -v LUMENESP ::
for d in EFI EFI/BOOT EFI/LUMEN Windows Windows/System32 Windows/System32/drivers Windows/System32/config Windows/SysWOW64; do mmd -i $IMG ::/$d; done
mc() { mcopy -i $IMG "$@" </dev/null; }      # stdin closed: mtools can never block on an overwrite prompt
mc $B/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI
mc $B/BOOTX64.EFI ::/EFI/LUMEN/bootmgfw.efi
S=::/Windows/System32
mc $B/ntoskrnl.exe $B/hal.dll $B/bootvid.dll $S/
mc $B/sys/i8042prt.sys $B/sys/basicdisplay.sys $B/sys/bochsvga.sys $B/sys/viogpudo.sys $B/sys/nvprobe.sys $S/drivers/
mc $B/config/bootdrivers.txt $B/config/bootfiles.txt $S/config/
for e in smss cmd explorer systeminfo hello plasma stars lspci dxdiag w32hello w32crt w32fs w32res w32adv w32bad w32thread w32eh w32ldr w32ldr32 w64unwind; do mc $B/user/$e.exe $S/; done
mc $B/win32/kernel32.dll $B/win32/ntdll.dll $B/win32/advapi32.dll $B/win32/ole32.dll $B/win32/oleaut32.dll $B/win32/user32.dll $S/
mc $B/win32/w32ldrdll.dll $B/win32/w32ldrdll2.dll $B/win32/w32ldrdll3.dll $S/
mc $B/syswow/w32ldrdll.dll $B/syswow/w32ldrdll2.dll $B/syswow/w32ldrdll3.dll ::/Windows/SysWOW64/
mc $B/syswow/ntdll.dll $B/syswow/kernel32.dll $B/syswow/advapi32.dll $B/syswow/ole32.dll $B/syswow/oleaut32.dll $B/syswow/user32.dll ::/Windows/SysWOW64/
mc $B/syswow/crypt32.dll $B/syswow/cryptbase.dll $B/syswow/msasn1.dll $B/syswow/cryptnet.dll $B/syswow/drvstore.dll $B/syswow/devobj.dll $B/syswow/wldp.dll $B/syswow/wintrust.dll $B/syswow/api-ms-win-appmodel-runtime-l1-1-2.dll $B/syswow/shell32.dll ::/Windows/SysWOW64/
mc $B/syswow/bcrypt.dll $B/syswow/rpcrt4.dll $B/syswow/setupapi.dll $B/syswow/sfc.dll $B/syswow/shlwapi.dll $B/syswow/userenv.dll $B/syswow/version.dll $B/syswow/winhttp.dll $B/syswow/msi.dll ::/Windows/SysWOW64/
mc user/readme.txt ::/readme.txt
for f in extras/*; do
  if [ -f "$f" ]; then mc "$f" $S/; fi
  if [ -d "$f" ]; then mc -s "$f" $S/; fi
done
cp $IMG iso/EFI/efiboot.img
if ! $XORRISO -as mkisofs -R -J -V LUMEN_OS \
  -e EFI/efiboot.img -no-emul-boot \
  -append_partition 2 0xef $IMG -appended_part_as_gpt \
  -o lumen.iso iso >$B/xorriso.log 2>&1; then
  cat $B/xorriso.log >&2
  die "xorriso failed (log above)"
fi
tail -2 $B/xorriso.log
[ -s lumen.iso ] || die "lumen.iso was not created"
ls -la lumen.iso
LUMEN_EOF_3
# --- edits to existing files (idempotent) ---
# kernel32.c: FlsGetValue2, and include the generated additions
grep -q 'FlsGetValue2' win32/kernel32.c || sed -i '/^EXPORT LPVOID FlsGetValue(DWORD i)/a EXPORT LPVOID FlsGetValue2(DWORD i) { return slot_get(fls_used,fls_val,i); }   /* same as FlsGetValue; the UCRT looks it up by name */' win32/kernel32.c
grep -q 'k32_more.inc' win32/kernel32.c || sed -i 's/^#include "k32_obj.inc"$/#include "k32_obj.inc"\n#include "k32_more.inc"\n#include "k32_stubs.inc"/' win32/kernel32.c
# gen_k32_def.py must also scan the generated includes
grep -q 'k32_more.inc' tools/gen_k32_def.py || sed -i "s/'k32_obj.inc'\]/'k32_obj.inc', 'k32_more.inc', 'k32_stubs.inc']/" tools/gen_k32_def.py
# w32_extra.c: include the generated additions at the end of each DLL's section
grep -q 'adv_stubs.inc' win32/w32_extra.c || sed -i 's|^#endif /\* BUILD_ADVAPI32 \*/|#include "adv_stubs.inc"\n#endif /* BUILD_ADVAPI32 */|' win32/w32_extra.c
grep -q 'ole_stubs.inc' win32/w32_extra.c || sed -i 's|^#endif /\* BUILD_OLE32 \*/|#include "ole_stubs.inc"\n#endif /* BUILD_OLE32 */|' win32/w32_extra.c
grep -q 'oa_stubs.inc' win32/w32_extra.c || sed -i 's|^#endif /\* BUILD_OLEAUT32 \*/|#include "oa_stubs.inc"\n#endif /* BUILD_OLEAUT32 */|' win32/w32_extra.c
grep -q 'usr_stubs.inc' win32/w32_extra.c || sed -i 's|^#endif /\* BUILD_USER32 \*/|#include "usr_stubs.inc"\n#endif /* BUILD_USER32 */|' win32/w32_extra.c
# kernel loader: NVI2.dll is 7.3 MB, the old 6 MB limit made "LDR: NVI2.DLL not found" (error 126) even though the file exists
grep -q 'LDR_FILE_MAX   (12u << 20)' kernel/ldr.c || sed -i 's/#define LDR_FILE_MAX   (6u << 20)/#define LDR_FILE_MAX   (12u << 20)/' kernel/ldr.c
python3 tools/gen_w32_stubs.py
python3 tools/gen_k32_def.py
grep -c 'k32_more.inc\|adv_stubs.inc\|ole_stubs.inc\|oa_stubs.inc\|usr_stubs.inc' win32/kernel32.c win32/w32_extra.c
echo "patch applied; now run: sh build.sh"
