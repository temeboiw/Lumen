/* Lumen run-time image loader (LoadLibrary back end).
 *
 * One implementation for both process flavours:
 *   - native x64 processes map PE32+ DLLs from \Windows\System32
 *   - SysWOW64 (x86) processes map PE32 DLLs from \Windows\SysWOW64
 *
 * The kernel maps the image, applies base relocations, resolves imports
 * (recursively, with forwarded exports) and keeps a per-process module table.
 * DllMain is NOT called here: user mode asks for the pending initialisation
 * list (SYS_LDR_INIT) and calls DllMain itself, exactly like ntdll's loader.
 *
 * Not implemented (documented limitation): static TLS of run-time loaded DLLs,
 * DLL_THREAD_ATTACH/DETACH notifications, delay-load/bound import directories,
 * activation contexts / SxS, loader lock.
 */
#include "kernel.h"
#include "../include/wow64.h"
#include "../include/pe.h"

#define LDR_MAX        32
#define LDR_DEPTH      12
#define LDR_FILE_MAX   (12u << 20)
#define LDR_PAGE       4096ULL

#define E_NOMEM    8
#define E_INVAL    87
#define E_NOMOD    126
#define E_NOPROC   127
#define E_BADEXE   193

enum { LS_FREE = 0, LS_LOADING, LS_PENDING, LS_READY };

typedef struct {
    char name[64];                 /* normalised stem: lower case, no ".dll" */
    char path[96];                 /* Windows path shown by GetModuleFileName */
    uint64_t base, entry;
    uint32_t size, seq, exp_rva, exp_size, tls_index;
    int32_t  ref;
    uint32_t deps;                 /* bit i = this module holds one reference on module i */
    uint8_t  state, is64, fixed, imageonly;
} ldr_mod_t;

typedef struct {
    ldr_mod_t m[LDR_MAX];
    uint64_t next_dyn;
    uint32_t seq;
    uint8_t  wow, active;
} ldr_proc_t;

static ldr_proc_t ldr_state[MAX_PROC];
static uint8_t ldr_file[LDR_FILE_MAX];

/* context of the process being served */
static ldr_proc_t *S;
static uint64_t L_cr3;

/* ------------------------------------------------------------------ helpers */
static int ldr_rd(uint64_t va, void *dst, uint64_t n) {
    uint8_t *d = dst;
    while (n) {
        uint64_t pa = vmm_virt_to_phys(L_cr3, va), k = LDR_PAGE - (va & (LDR_PAGE - 1));
        if (!pa) return -1;
        if (k > n) k = n;
        memcpy(d, P2V(pa), (size_t)k);
        d += k; va += k; n -= k;
    }
    return 0;
}
static int ldr_wr(uint64_t va, const void *src, uint64_t n) {
    const uint8_t *s = src;
    while (n) {
        uint64_t pa = vmm_virt_to_phys(L_cr3, va), k = LDR_PAGE - (va & (LDR_PAGE - 1));
        if (!pa) return -1;
        if (k > n) k = n;
        memcpy(P2V(pa), s, (size_t)k);
        s += k; va += k; n -= k;
    }
    return 0;
}
static int ldr_map_zero(uint64_t va, uint64_t size, uint64_t flags) {
    uint64_t first = va & ~(LDR_PAGE - 1), end = (va + size + LDR_PAGE - 1) & ~(LDR_PAGE - 1);
    if (end < va) return -1;
    for (uint64_t p = first; p < end; p += LDR_PAGE) {
        if (vmm_virt_to_phys(L_cr3, p)) continue;
        uint64_t f = pmm_alloc();
        if (!f) return -1;
        memset(P2V(f), 0, LDR_PAGE);
        if (vmm_map(L_cr3, p, f, flags)) { pmm_free(f); return -1; }
    }
    return 0;
}
static void ldr_unmap(uint64_t base, uint64_t size) {
    uint64_t end = (base + size + LDR_PAGE - 1) & ~(LDR_PAGE - 1);
    for (uint64_t p = base & ~(LDR_PAGE - 1); p < end; p += LDR_PAGE)
        if (vmm_virt_to_phys(L_cr3, p)) vmm_unmap(L_cr3, p);
}
static int ldr_range_free(uint64_t base, uint64_t size) {
    uint64_t end = (base + size + LDR_PAGE - 1) & ~(LDR_PAGE - 1);
    for (uint64_t p = base & ~(LDR_PAGE - 1); p < end; p += LDR_PAGE)
        if (vmm_virt_to_phys(L_cr3, p)) return 0;
    return 1;
}
/* Where a DLL may live. x86 keeps clear of the sbrk heap (0x10000000-0x1F000000), the
   framebuffer window (0x20000000) and thread stacks / TLS / PEB (0x6F000000 and up). */
static int ldr_range_ok(int wow, uint64_t base, uint64_t size) {
    uint64_t end = base + size;
    if (end < base || (base & 0xFFF)) return 0;
    if (wow) return (end <= 0x10000000ULL && base >= 0x10000ULL) || (base >= 0x24000000ULL && end <= 0x4C000000ULL);
    return base >= 0x100000000ULL && end < 0x400000000000ULL;
}

static int ldr_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

/* "C:\Windows\System32\Crypt32.DLL" / "crypt32" / "api-ms-win-core-x-l1-1-0.dll" -> "crypt32" / "kernel32" */
static int ldr_norm(const char *in, char *out, size_t cap) {
    const char *b = in;
    for (const char *p = in; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
    size_t n = 0;
    for (; b[n]; n++) { if (n + 1 >= cap) return -1; out[n] = (char)ldr_lower((unsigned char)b[n]); }
    out[n] = 0;
    if (n > 4 && !strcmp(out + n - 4, ".dll")) { out[n - 4] = 0; n -= 4; }
    if (!n) return -1;
    if (!strcmp(out, "kernelbase") || !strncmp(out, "api-ms-win-core-", 16) || !strncmp(out, "ext-ms-win-core-", 16)) { memcpy(out, "kernel32", 9); }
    else if (!strncmp(out, "api-ms-win-security-", 20)) { memcpy(out, "advapi32", 9); }
    return 0;
}
static int ldr_find(const char *stem) {
    for (int i = 0; i < LDR_MAX; i++)
        if (S->m[i].state != LS_FREE && !strcmp(S->m[i].name, stem)) return i;
    return -1;
}
static int ldr_find_base(uint64_t base) {
    for (int i = 0; i < LDR_MAX; i++)
        if (S->m[i].state != LS_FREE && S->m[i].base == base) return i;
    return -1;
}
static int ldr_alloc(void) {
    for (int i = 0; i < LDR_MAX; i++) if (S->m[i].state == LS_FREE) return i;
    return -1;
}

/* ------------------------------------------------------------- PE parsing */
typedef struct {
    int is64, nsec;
    uint64_t base;
    uint32_t size, hsize, entry, chars, dllchars, align;
    uint32_t dir_rva[16], dir_size[16];
    uint64_t sh_off;
} limg_t;

static int ldr_parse(const uint8_t *b, uint64_t fsz, limg_t *o) {
    wow64_dos_header_t dos; wow64_file_header_t fh; uint32_t sig;
    if (fsz < sizeof dos) return -E_BADEXE;
    memcpy(&dos, b, sizeof dos);
    if (dos.magic != 0x5A4D || (uint64_t)dos.pe_offset + 4 + sizeof fh > fsz) return -E_BADEXE;
    memcpy(&sig, b + dos.pe_offset, 4);
    if (sig != 0x4550) return -E_BADEXE;
    memcpy(&fh, b + dos.pe_offset + 4, sizeof fh);
    memset(o, 0, sizeof *o);
    uint64_t opt = (uint64_t)dos.pe_offset + 4 + sizeof fh;
    if (fh.sections == 0 || fh.sections > 96 || opt + fh.optional_size > fsz) return -E_BADEXE;
    uint32_t ndirs;
    if (fh.machine == 0x8664) {
        IMAGE_OPTIONAL_HEADER64 oh; memset(&oh, 0, sizeof oh);
        if (fh.optional_size < 112) return -E_BADEXE;
        memcpy(&oh, b + opt, fh.optional_size < sizeof oh ? fh.optional_size : sizeof oh);
        if (oh.Magic != 0x20B) return -E_BADEXE;
        o->is64 = 1; o->base = oh.ImageBase; o->size = oh.SizeOfImage; o->hsize = oh.SizeOfHeaders;
        o->entry = oh.AddressOfEntryPoint; o->align = oh.SectionAlignment; o->dllchars = oh.DllCharacteristics;
        ndirs = oh.NumberOfRvaAndSizes > 16 ? 16 : oh.NumberOfRvaAndSizes;
        if (112 + 8 * ndirs > fh.optional_size) ndirs = (fh.optional_size - 112) / 8;
        for (uint32_t i = 0; i < ndirs; i++) { o->dir_rva[i] = oh.DataDirectory[i].VirtualAddress; o->dir_size[i] = oh.DataDirectory[i].Size; }
    } else if (fh.machine == 0x14c) {
        wow64_optional_header_t oh; memset(&oh, 0, sizeof oh);
        if (fh.optional_size < 96) return -E_BADEXE;
        memcpy(&oh, b + opt, fh.optional_size < sizeof oh ? fh.optional_size : sizeof oh);
        if (oh.magic != 0x10B) return -E_BADEXE;
        o->is64 = 0; o->base = oh.image_base; o->size = oh.image_size; o->hsize = oh.headers_size;
        o->entry = oh.entry_rva; o->align = oh.section_alignment; o->dllchars = oh.dll_characteristics;
        ndirs = oh.directory_count > 16 ? 16 : oh.directory_count;
        if (96 + 8 * ndirs > fh.optional_size) ndirs = (fh.optional_size - 96) / 8;
        for (uint32_t i = 0; i < ndirs; i++) { o->dir_rva[i] = oh.directories[i].rva; o->dir_size[i] = oh.directories[i].size; }
    } else return -E_BADEXE;
    o->chars = fh.characteristics; o->nsec = fh.sections;
    o->sh_off = opt + fh.optional_size;
    if (o->size < LDR_PAGE || o->size > 0x20000000u || !o->hsize || o->hsize > o->size || o->hsize > fsz ||
        !o->align || (o->align & (o->align - 1)) || o->align < 0x1000 || o->align > 0x100000 ||
        o->entry >= o->size) return -E_BADEXE;
    for (uint32_t i = 0; i < 16; i++) {
        if (i == 4) continue; /* certificate directory uses a file offset, not an RVA */
        if (!!o->dir_rva[i] != !!o->dir_size[i]) return -E_BADEXE;
        if (o->dir_rva[i] && ((uint64_t)o->dir_rva[i] + o->dir_size[i] > o->size)) return -E_BADEXE;
    }
    if (o->sh_off + (uint64_t)o->nsec * sizeof(wow64_section_header_t) > o->hsize) return -E_BADEXE;
    const wow64_section_header_t *sh = (const void *)(b + o->sh_off);
    for (int i = 0; i < o->nsec; i++) {
        uint64_t span = sh[i].virtual_size > sh[i].raw_size ? sh[i].virtual_size : sh[i].raw_size;
        if ((uint64_t)sh[i].virtual_address + span > o->size) return -E_BADEXE;
        if (sh[i].raw_size && ((uint64_t)sh[i].raw_offset + sh[i].raw_size > fsz || sh[i].raw_offset < o->hsize)) return -E_BADEXE;
    }
    return 0;
}

static int ldr_map_sections(const uint8_t *b, uint64_t fsz, const limg_t *im, uint64_t base) {
    (void)fsz;
    if (ldr_map_zero(base, im->hsize, PTE_U | PTE_NX)) return -E_NOMEM;
    if (ldr_wr(base, b, im->hsize)) return -E_NOMEM;
    const wow64_section_header_t *sh = (const void *)(b + im->sh_off);
    for (int i = 0; i < im->nsec; i++) {
        uint64_t span = sh[i].virtual_size > sh[i].raw_size ? sh[i].virtual_size : sh[i].raw_size;
        if (!span) continue;
        uint64_t fl = PTE_U;
        if (sh[i].characteristics & WOW64_IMAGE_SCN_MEM_WRITE) fl |= PTE_W;
        if (!(sh[i].characteristics & WOW64_IMAGE_SCN_MEM_EXECUTE)) fl |= PTE_NX;
        if (ldr_map_zero(base + sh[i].virtual_address, span, fl)) return -E_NOMEM;
        if (sh[i].raw_size && ldr_wr(base + sh[i].virtual_address, b + sh[i].raw_offset, sh[i].raw_size)) return -E_NOMEM;
    }
    return 0;
}

/* An image may live at another base if it carries relocations, or if it is marked DYNAMICBASE
   and not RELOCS_STRIPPED (a linker emits no .reloc for fully position independent code). */
static int ldr_movable(const limg_t *im) {
    /* DYNAMICBASE without relocation records is not enough: ordinary PE code is not PIC. */
    return im->dir_rva[5] && im->dir_size[5] && !(im->chars & 1);
}

static int ldr_relocate(uint64_t base, const limg_t *im) {
    int64_t delta = (int64_t)base - (int64_t)im->base;
    if (!delta) return 0;
    if (!im->dir_rva[5] || !im->dir_size[5]) return ldr_movable(im) ? 0 : -1;     /* position independent: nothing to fix */
    uint64_t off = 0, end = im->dir_size[5];
    while (off + 8 <= end) {
        uint32_t hdr[2];
        if (ldr_rd(base + im->dir_rva[5] + off, hdr, 8)) return -1;
        uint32_t bs = hdr[1];
        if (!hdr[0] && !bs) break;
        if (bs < 8 || (bs & 1) || off + bs > end) return -1;
        uint32_t cnt = (bs - 8) / 2;
        for (uint32_t i = 0; i < cnt; i++) {
            uint16_t e;
            if (ldr_rd(base + im->dir_rva[5] + off + 8 + (uint64_t)i * 2, &e, 2)) return -1;
            uint32_t type = e >> 12, ro = e & 0xFFF;
            uint64_t va = base + hdr[0] + ro;
            if (type == 0) continue;
            uint32_t width = (type == 10 && im->is64) ? 8u : ((type == 1 || type == 2) ? 2u : 4u);
            if ((uint64_t)hdr[0] + ro + width > im->size) return -1;
            if (type == 3) { uint32_t v; if (ldr_rd(va, &v, 4)) return -1; v += (uint32_t)delta; if (ldr_wr(va, &v, 4)) return -1; }
            else if (type == 10 && im->is64) { uint64_t v; if (ldr_rd(va, &v, 8)) return -1; v += (uint64_t)delta; if (ldr_wr(va, &v, 8)) return -1; }
            else if (type == 1) { uint16_t v; if (ldr_rd(va, &v, 2)) return -1; v += (uint16_t)((uint64_t)delta >> 16); if (ldr_wr(va, &v, 2)) return -1; }
            else if (type == 2) { uint16_t v; if (ldr_rd(va, &v, 2)) return -1; v += (uint16_t)delta; if (ldr_wr(va, &v, 2)) return -1; }
            else return -1;
        }
        off += bs;
    }
    return 0;
}

/* ------------------------------------------------------- module bookkeeping */
static int  ldr_load_name(const char *name, uint32_t flags, int depth);
static void ldr_deref(int idx);

static void ldr_destroy(int idx) {
    ldr_mod_t *m = &S->m[idx];
    uint32_t deps = m->deps;
    if (m->tls_index && current && current->wow64) Wow64UnregisterDynamicTls(current, m->tls_index - 1u);
    ldr_unmap(m->base, m->size);
    DbgPrint("LDR: unloaded %s base=%lx\n", m->name, m->base);
    memset(m, 0, sizeof *m);
    for (int j = 0; j < LDR_MAX; j++) if (deps & (1u << j)) ldr_deref(j);
}
static void ldr_deref(int idx) {
    ldr_mod_t *m = &S->m[idx];
    if (m->state == LS_FREE || m->fixed) return;
    if (--m->ref <= 0) ldr_destroy(idx);
}
/* take ownership of one reference (returned by ldr_load_name) as a dependency of `from` */
static void ldr_add_dep(int from, int to) {
    if (from == to || (S->m[from].deps & (1u << to))) { S->m[to].ref--; return; }
    S->m[from].deps |= 1u << to;
}

/* ------------------------------------------------------------------ exports */
static void ldr_read_dir0(uint64_t base, int is64, uint32_t *rva, uint32_t *size) {
    uint32_t lf = 0, nd = 0, d[2] = {0, 0};
    *rva = *size = 0;
    if (ldr_rd(base + 0x3C, &lf, 4) || lf > 0x1000) return;
    uint64_t opt = base + lf + 24;
    if (ldr_rd(opt + (is64 ? 108 : 92), &nd, 4) || nd < 1) return;
    if (ldr_rd(opt + (is64 ? 112 : 96), d, 8)) return;
    *rva = d[0]; *size = d[1];
}

static uint64_t ldr_export(int mi, const char *name, uint32_t ord, int by_ord, int depth) {
    ldr_mod_t *m = &S->m[mi];
    if (depth > LDR_DEPTH || !m->exp_rva) return 0;
    uint32_t ex[6];                                    /* IMAGE_EXPORT_DIRECTORY from Base on */
    if (ldr_rd(m->base + m->exp_rva + 16, ex, sizeof ex)) return 0;
    uint32_t ebase = ex[0], nfun = ex[1], nname = ex[2], funcs = ex[3], names = ex[4], ords = ex[5];
    if (nfun > 65536 || nname > 65536 || funcs >= m->size || names >= m->size || ords >= m->size) return 0;
    uint32_t idx = 0;
    if (by_ord) {
        if (ord < ebase || ord - ebase >= nfun) return 0;
        idx = ord - ebase;
    } else {
        int found = 0;
        size_t nl = strlen(name);
        for (uint32_t i = 0; i < nname && !found; i++) {
            uint32_t nr; uint16_t oi; char cand[130];
            if (ldr_rd(m->base + names + (uint64_t)i * 4, &nr, 4) || ldr_rd(m->base + ords + (uint64_t)i * 2, &oi, 2)) return 0;
            if (nr >= m->size) continue;
            uint64_t avail = m->size - nr; if (avail > sizeof cand - 1) avail = sizeof cand - 1;
            if (ldr_rd(m->base + nr, cand, avail)) continue;
            cand[avail] = 0;
            if (strlen(cand) == nl && !memcmp(cand, name, nl)) { idx = oi; found = 1; }
        }
        if (!found || idx >= nfun) return 0;
    }
    uint32_t frva;
    if (ldr_rd(m->base + funcs + (uint64_t)idx * 4, &frva, 4) || !frva || frva >= m->size) return 0;
    if (frva >= m->exp_rva && frva - m->exp_rva < m->exp_size) {          /* forwarder "DLL.Func" or "DLL.#ord" */
        char fw[160]; uint64_t avail = m->size - frva; if (avail > sizeof fw - 1) avail = sizeof fw - 1;
        if (ldr_rd(m->base + frva, fw, avail)) return 0;
        fw[avail] = 0;
        char *dot = 0; for (char *p = fw; *p; p++) if (*p == '.') dot = p;
        if (!dot || !dot[1]) return 0;
        *dot++ = 0;
        int fi = ldr_load_name(fw, 0, depth + 1);
        if (fi < 0) return 0;
        ldr_add_dep(mi, fi);
        if (*dot == '#') { uint32_t o = 0; for (dot++; *dot >= '0' && *dot <= '9'; dot++) o = o * 10 + (uint32_t)(*dot - '0'); return ldr_export(fi, 0, o, 1, depth + 1); }
        return ldr_export(fi, dot, 0, 0, depth + 1);
    }
    return m->base + frva;
}

/* ------------------------------------------------------------------ imports */
static int ldr_imports(int mi, uint32_t imp_rva, int depth) {
    ldr_mod_t *m = &S->m[mi];
    if (!imp_rva) return 0;
    uint32_t esz = m->is64 ? 8 : 4;
    for (uint32_t k = 0; k < 4096; k++) {
        uint32_t d[5];
        if (ldr_rd(m->base + imp_rva + (uint64_t)k * 20, d, 20)) return -E_BADEXE;
        if (!d[0] && !d[1] && !d[2] && !d[3] && !d[4]) return 0;
        if (!d[3] || !d[4] || d[3] >= m->size || d[4] >= m->size) return -E_BADEXE;
        char dll[80]; uint64_t avail = m->size - d[3]; if (avail > sizeof dll - 1) avail = sizeof dll - 1;
        if (ldr_rd(m->base + d[3], dll, avail)) return -E_BADEXE;
        dll[avail] = 0;
        int di = ldr_load_name(dll, 0, depth + 1);
        if (di < 0) { DbgPrint("LDR: %s needs %s (error %d)\n", m->name, dll, -di); return di; }
        ldr_add_dep(mi, di);
        uint32_t lookup = d[0] ? d[0] : d[4];
        for (uint32_t i = 0; i < 65536; i++) {
            uint64_t ent = 0;
            if (ldr_rd(m->base + lookup + (uint64_t)i * esz, &ent, esz)) return -E_BADEXE;
            if (!ent) break;
            uint64_t addr;
            if (ent >> (esz * 8 - 1)) {
                addr = ldr_export(di, 0, (uint32_t)(ent & 0xFFFF), 1, 0);
                if (!addr) { DbgPrint("LDR: %s: unresolved import %s!#%u\n", m->name, dll, (unsigned)(ent & 0xFFFF)); return -E_NOPROC; }
            } else {
                char fn[130]; uint32_t nr = (uint32_t)(ent & 0x7FFFFFFF);
                if (nr + 2 >= m->size) return -E_BADEXE;
                uint64_t a2 = m->size - nr - 2; if (a2 > sizeof fn - 1) a2 = sizeof fn - 1;
                if (ldr_rd(m->base + nr + 2, fn, a2)) return -E_BADEXE;
                fn[a2] = 0;
                addr = ldr_export(di, fn, 0, 0, 0);
                if (!addr) { DbgPrint("LDR: %s: unresolved import %s!%s\n", m->name, dll, fn); return -E_NOPROC; }
            }
            if (ldr_wr(m->base + d[4] + (uint64_t)i * esz, &addr, esz)) return -E_BADEXE;
        }
    }
    return -E_BADEXE;
}

/* -------------------------------------------------------------- the loader */
static void ldr_set_path(ldr_mod_t *m, const char *dir, const char *file) {
    size_t a = strlen(dir), b = strlen(file);
    if (a + b >= sizeof m->path) { if (b >= sizeof m->path) b = sizeof m->path - 1; a = 0; }
    memcpy(m->path, dir, a); memcpy(m->path + a, file, b); m->path[a + b] = 0;
}

static int ldr_load_name(const char *name, uint32_t flags, int depth) {
    char stem[64];
    if (!name) return -E_INVAL;
    /* LoadLibrary on a directory is a normal failed load, not a DLL search.
       Do not turn C:\\Windows\\System32 into System32.dll and repeatedly
       walk NTFS when a caller retries the same invalid directory load. */
    const char *path_base = name;
    int has_extension = 0;
    for (const char *p = name; *p; p++) {
        if (*p == '/' || *p == '\\') path_base = p + 1;
        else if (*p == '.') has_extension = 1;
    }
    if (!has_extension &&
        (!strcmp(path_base, "System32") || !strcmp(path_base, "system32") ||
         !strcmp(path_base, "SysWOW64") || !strcmp(path_base, "syswow64"))) return -E_NOMOD;
    if (ldr_norm(name, stem, sizeof stem)) return -E_INVAL;
    int idx = ldr_find(stem);
    if (idx >= 0) { S->m[idx].ref++; return idx; }
    if (flags & 1) return -E_NOMOD;                          /* LDR_F_NOLOAD */
    if (depth > LDR_DEPTH) return -E_NOMOD;

    /* file name: basename, ".dll" appended when there is no extension */
    char file[64]; const char *bn = name;
    for (const char *p = name; *p; p++) if (*p == '/' || *p == '\\') bn = p + 1;
    size_t fl = strlen(bn);
    if (!fl || fl + 5 >= sizeof file) return -E_INVAL;
    memcpy(file, bn, fl + 1);
    int has_ext = 0; for (size_t i = 0; i < fl; i++) if (file[i] == '.') has_ext = 1;
    if (!has_ext) { memcpy(file + fl, ".dll", 5); }

    char cand[3][128]; int nc = 0;
    int has_dir = bn != name;
    if (has_dir) {                                           /* explicit path: try it as given first */
        size_t o = 0; const char *q = name;
        if (q[0] && q[1] == ':') q += 2;
        if (*q != '/' && *q != '\\') cand[nc][o++] = '/';
        for (; *q && o < 110; q++) cand[nc][o++] = (*q == '\\') ? '/' : *q;
        if (!has_ext) { for (const char *e = ".dll"; *e && o < 120; e++) cand[nc][o++] = *e; }
        cand[nc][o] = 0; nc++;
    }
    const char *dir1 = S->wow ? "/Windows/SysWOW64/" : "/Windows/System32/";
    { size_t a = strlen(dir1); memcpy(cand[nc], dir1, a); memcpy(cand[nc] + a, file, strlen(file) + 1); nc++; }
    if (S->wow) { const char *d2 = "/Windows/System32/"; size_t a = strlen(d2); memcpy(cand[nc], d2, a); memcpy(cand[nc] + a, file, strlen(file) + 1); nc++; }

    long long fsz = -1; int ci;
    for (ci = 0; ci < nc && fsz < 0; ci++) fsz = vfs_read_all(cand[ci], ldr_file, LDR_FILE_MAX);
    if (fsz < 0) { DbgPrint("LDR: %s not found\n", file); return -E_NOMOD; }
    const char *found_path = cand[ci - 1];

    limg_t im;
    int rc = ldr_parse(ldr_file, (uint64_t)fsz, &im);
    if (rc) { DbgPrint("LDR: %s is not a valid image\n", found_path); return rc; }
    if (im.is64 == S->wow) { DbgPrint("LDR: %s has the wrong machine type for this process\n", found_path); return -E_BADEXE; }

    int slot = ldr_alloc();
    if (slot < 0) return -E_NOMEM;
    uint64_t sz = (im.size + LDR_PAGE - 1) & ~(LDR_PAGE - 1);
    uint64_t base = 0;
    if (ldr_range_ok(S->wow, im.base, sz) && ldr_range_free(im.base, sz)) base = im.base;
    else if (ldr_movable(&im)) {
        uint64_t lo = S->wow ? 0x30000000ULL : 0x200000000ULL;
        if (S->next_dyn < lo) S->next_dyn = lo;
        for (int tries = 0; tries < 8192 && !base; tries++) {
            uint64_t c = (S->next_dyn + 0xFFFF) & ~0xFFFFULL;
            S->next_dyn = c + 0x10000;
            if (ldr_range_ok(S->wow, c, sz) && ldr_range_free(c, sz)) { base = c; S->next_dyn = c + ((sz + 0xFFFF) & ~0xFFFFULL) + 0x10000; }
        }
    }
    if (!base) { DbgPrint("LDR: no address range for %s (preferred %lx, size %x)\n", file, im.base, im.size); return -E_BADEXE; }

    ldr_mod_t *m = &S->m[slot];
    memset(m, 0, sizeof *m);
    memcpy(m->name, stem, strlen(stem) + 1);
    { /* Windows-style path */
        char winp[128]; size_t o = 0; const char *q = found_path;
        memcpy(winp, "C:", 2); o = 2;
        for (; *q && o < sizeof winp - 1; q++) winp[o++] = (*q == '/') ? '\\' : *q;
        winp[o] = 0; ldr_set_path(m, "", winp);
    }
    m->base = base; m->size = (uint32_t)sz; m->is64 = (uint8_t)im.is64; m->ref = 1; m->state = LS_LOADING;
    m->imageonly = (flags & 2) ? 1 : 0;
    if (!(im.chars & 0x2000)) m->imageonly = 1;              /* an EXE loaded as a library: map only */
    m->entry = im.entry ? base + im.entry : 0;

    rc = ldr_map_sections(ldr_file, (uint64_t)fsz, &im, base);
    if (!rc && base != im.base && ldr_relocate(base, &im)) rc = -E_BADEXE;
    if (rc) { ldr_unmap(base, sz); memset(m, 0, sizeof *m); DbgPrint("LDR: mapping %s failed (%d)\n", file, rc); return rc; }
    ldr_read_dir0(base, im.is64, &m->exp_rva, &m->exp_size);

    DbgPrint("LDR: %s -> base=%lx size=%x entry=%lx%s\n", found_path, base, im.size, m->entry, base != im.base ? " (relocated)" : "");

    if (!m->imageonly) {
        rc = ldr_imports(slot, im.dir_rva[1], depth);
        if (rc) { ldr_destroy(slot); return rc; }
    }
    if (!m->imageonly && im.dir_rva[9] && im.dir_size[9]) {
        if (S->wow) {
            int tls_slot = Wow64RegisterDynamicTls(current, (uint32_t)base, im.size, im.dir_rva[9], im.dir_size[9]);
            if (tls_slot < 0) {
                DbgPrint("LDR: dynamic static TLS registration failed for %s\\n", file);
                ldr_destroy(slot); return -E_BADEXE;
            }
            m->tls_index = (uint32_t)tls_slot;
        } else {
            DbgPrint("LDR: native x64 dynamic static TLS is not supported for %s\\n", file);
        }
    }
    m->seq = ++S->seq;
    m->state = (m->imageonly || !m->entry) ? LS_READY : LS_PENDING;
    return slot;
}

/* Map the initial native x64 executable through the same PE engine used by LoadLibrary. */
int LdrMapProcessImage(proc_t *p, const uint8_t *image, uint64_t fsz,
                       const char *exe_name, uint64_t *entry) {
    if (!p || !image || !entry || !fsz || fsz > LDR_FILE_MAX) return -E_INVAL;
    int pi = (int)(p - procs);
    if (pi < 1 || pi >= MAX_PROC) return -E_INVAL;
    S = &ldr_state[pi];
    L_cr3 = p->cr3;
    memset(S, 0, sizeof *S);
    S->wow = 0;
    S->active = 1;

    limg_t im;
    int rc = ldr_parse(image, fsz, &im);
    if (rc || !im.is64 || !im.entry || (im.chars & 0x2000)) { memset(S, 0, sizeof *S); return -E_BADEXE; }
    uint64_t size = ((uint64_t)im.size + LDR_PAGE - 1) & ~(LDR_PAGE - 1);
    uint64_t base = 0;
    if (ldr_range_ok(0, im.base, size) && ldr_range_free(im.base, size)) base = im.base;
    else if (ldr_movable(&im)) {
        uint64_t c = 0x200000000ULL;
        for (uint32_t tries = 0; tries < 8192; tries++, c += 0x10000) {
            if (ldr_range_ok(0, c, size) && ldr_range_free(c, size)) { base = c; break; }
        }
    }
    if (!base) { memset(S, 0, sizeof *S); return -E_BADEXE; }

    ldr_mod_t *m = &S->m[0];
    memset(m, 0, sizeof *m);
    const char *en = exe_name ? exe_name : "process.exe";
    size_t nn = strlen(en);
    if (nn >= sizeof m->name) nn = sizeof m->name - 1;
    for (size_t i = 0; i < nn; i++) m->name[i] = (char)ldr_lower((unsigned char)en[i]);
    m->name[nn] = 0;
    m->base = base; m->size = (uint32_t)size; m->is64 = 1;
    m->entry = im.entry ? base + im.entry : 0;
    m->ref = 1; m->fixed = 1; m->state = LS_LOADING;
    ldr_set_path(m, "C:\\Windows\\System32\\", exe_name ? exe_name : "process.exe");

    rc = ldr_map_sections(image, fsz, &im, base);
    if (!rc && base != im.base && ldr_relocate(base, &im)) rc = -E_BADEXE;
    if (!rc) {
        ldr_read_dir0(base, 1, &m->exp_rva, &m->exp_size);
        rc = ldr_imports(0, im.dir_rva[1], 0);
    }
    if (rc) {
        ldr_unmap(base, size);
        memset(S, 0, sizeof *S);
        return rc;
    }
    m->state = LS_READY;
    *entry = m->entry;
    DbgPrint("LDR: process %s -> base=%lx size=%x entry=%lx\\n", m->name, base, im.size, m->entry);
    return 0;
}

/* ------------------------------------------------------ process bring-up */
static void ldr_register_static(const char *name, const char *dir, uint64_t base, int is64, int exe) {
    int i = ldr_alloc();
    if (i < 0) return;
    ldr_mod_t *m = &S->m[i];
    memset(m, 0, sizeof *m);
    char stem[64];
    if (exe) { size_t n = strlen(name); if (n > 63) n = 63; for (size_t k = 0; k < n; k++) stem[k] = (char)ldr_lower((unsigned char)name[k]); stem[n] = 0; }
    else if (ldr_norm(name, stem, sizeof stem)) return;
    memcpy(m->name, stem, strlen(stem) + 1);
    { char winp[96]; const char *bn = name; for (const char *p = name; *p; p++) if (*p == '/' || *p == '\\') bn = p + 1;
      size_t a = strlen(dir), b = strlen(bn); if (a + b >= sizeof winp) b = sizeof winp - a - 1;
      memcpy(winp, dir, a); memcpy(winp + a, bn, b); winp[a + b] = 0; ldr_set_path(m, "", winp); }
    m->base = base; m->is64 = (uint8_t)is64; m->fixed = 1; m->ref = 1; m->state = LS_READY;
    uint32_t lf = 0, soi = 0;
    if (!ldr_rd(base + 0x3C, &lf, 4) && lf <= 0x1000 && !ldr_rd(base + lf + 24 + 56, &soi, 4)) m->size = soi;
    ldr_read_dir0(base, is64, &m->exp_rva, &m->exp_size);
}

void LdrInitProcess(proc_t *p, int wow, uint64_t exe_base, const char *exe_name) {
    if (!p) return;
    int pi = (int)(p - procs);
    if (pi < 0 || pi >= MAX_PROC) return;
    S = &ldr_state[pi]; L_cr3 = p->cr3;
    if (!wow && S->active && S->m[0].state != LS_FREE) return;
    memset(S, 0, sizeof *S);
    S->wow = wow ? 1 : 0; S->active = 1;
    const char *dir = wow ? "C:\\Windows\\SysWOW64\\" : "C:\\Windows\\System32\\";
    if (wow && p->wow64_peb) { uint32_t pb = 0; if (!ldr_rd(p->wow64_peb + 8, &pb, 4) && pb) exe_base = pb; }
    ldr_register_static(exe_name, "C:\\Windows\\System32\\", exe_base, wow ? 0 : 1, 1);
    if (wow) {
        const char *n; uint32_t b, s, e;
        for (int i = 0; Wow64StaticModule(i, &n, &b, &s, &e); i++) ldr_register_static(n, dir, b, 0, 0);
    }
}

static int ldr_enter(void) {
    if (!current) return -1;
    int pi = (int)(current - procs);
    if (pi < 0 || pi >= MAX_PROC || !ldr_state[pi].active) return -1;
    S = &ldr_state[pi]; L_cr3 = current->cr3;
    return 0;
}

/* -------------------------------------------------------- syscall surface */
int64_t LdrSysLoad(const char *name, uint32_t flags) {
    if (ldr_enter()) return -E_INVAL;
    int idx = ldr_load_name(name, flags, 0);
    if (idx < 0) { if (!(flags & LDR_F_NOLOAD)) DbgPrint("LDR: LoadLibrary(%s) failed, error %d\n", name, -idx); return idx; }
    return (int64_t)S->m[idx].base;
}

int64_t LdrSysInit(uint64_t out, uint32_t max) {
    if (ldr_enter()) return -E_INVAL;
    if (max > 32) max = 32;
    if (!vmm_user_ok(L_cr3, out, (uint64_t)max * 16, 1)) return -E_INVAL;
    uint32_t *o = (uint32_t *)out; uint32_t n = 0;
    while (n < max) {
        int best = -1;
        for (int i = 0; i < LDR_MAX; i++)
            if (S->m[i].state == LS_PENDING && (best < 0 || S->m[i].seq < S->m[best].seq)) best = i;
        if (best < 0) break;
        S->m[best].state = LS_READY;
        o[n * 4 + 0] = (uint32_t)S->m[best].base; o[n * 4 + 1] = (uint32_t)(S->m[best].base >> 32);
        o[n * 4 + 2] = (uint32_t)S->m[best].entry; o[n * 4 + 3] = (uint32_t)(S->m[best].entry >> 32);
        n++;
    }
    return n;
}

int64_t LdrSysProc(uint64_t base, const char *name, uint32_t ord) {
    if (ldr_enter()) return -E_INVAL;
    int mi = ldr_find_base(base);
    if (mi < 0) return -E_NOMOD;
    uint64_t a = name ? ldr_export(mi, name, 0, 0, 0) : ldr_export(mi, 0, ord, 1, 0);
    if (!a) { if (name) DbgPrint("LDR: GetProcAddress(%s!%s) not found\n", S->m[mi].name, name); else DbgPrint("LDR: GetProcAddress(%s!#%u) not found\n", S->m[mi].name, (unsigned)ord); }
    return a ? (int64_t)a : -E_NOPROC;
}

/* mode 0: list the modules that releasing `base` once would free (dependents first) so user mode can
   send DLL_PROCESS_DETACH; mode 1: really release. Static modules are never freed. */
int64_t LdrSysUnload(uint64_t base, uint32_t mode, uint64_t out, uint32_t max) {
    if (ldr_enter()) return -E_INVAL;
    int mi = ldr_find_base(base);
    if (mi < 0) return -E_INVAL;
    if (S->m[mi].fixed) return 0;
    if (mode == 1) { ldr_deref(mi); return 0; }
    if (max > 32) max = 32;
    if (!vmm_user_ok(L_cr3, out, (uint64_t)max * 16, 1)) return -E_INVAL;
    int32_t tr[LDR_MAX]; int stack[LDR_MAX * 2], sp = 0; uint32_t n = 0; uint32_t *o = (uint32_t *)out;
    for (int i = 0; i < LDR_MAX; i++) tr[i] = S->m[i].ref;
    if (--tr[mi] <= 0) stack[sp++] = mi;
    while (sp) {
        int i = stack[--sp];
        ldr_mod_t *m = &S->m[i];
        if (m->state == LS_READY && m->entry && !m->imageonly && n < max) {
            o[n * 4 + 0] = (uint32_t)m->base; o[n * 4 + 1] = (uint32_t)(m->base >> 32);
            o[n * 4 + 2] = (uint32_t)m->entry; o[n * 4 + 3] = (uint32_t)(m->entry >> 32);
            n++;
        }
        for (int j = 0; j < LDR_MAX; j++)
            if ((m->deps & (1u << j)) && !S->m[j].fixed && --tr[j] <= 0 && sp < LDR_MAX * 2 - 1) stack[sp++] = j;
    }
    return n;
}

/* mode 0: by name (NULL = the executable)   1: module containing address `v`   2: path of module `v` into buf */
int64_t LdrSysQuery(uint32_t mode, const char *name, uint64_t v, uint64_t buf, uint64_t cap) {
    if (ldr_enter()) return -E_INVAL;
    if (mode == 0) {
        if (!name) return (int64_t)S->m[0].base;
        char stem[64];
        if (ldr_norm(name, stem, sizeof stem)) return -E_INVAL;
        int i = ldr_find(stem);
        return i < 0 ? -E_NOMOD : (int64_t)S->m[i].base;
    }
    if (mode == 1) {
        for (int i = 0; i < LDR_MAX; i++)
            if (S->m[i].state != LS_FREE && v >= S->m[i].base && v < S->m[i].base + S->m[i].size) return (int64_t)S->m[i].base;
        return -E_NOMOD;
    }
    if (mode == 2) {
        int i = ldr_find_base(v);
        if (i < 0) return -E_NOMOD;
        size_t n = strlen(S->m[i].path);
        if (!cap || !vmm_user_ok(L_cr3, buf, cap, 1)) return -E_INVAL;
        size_t take = n < cap - 1 ? n : cap - 1;
        memcpy((void *)buf, S->m[i].path, take); ((char *)buf)[take] = 0;
        return (int64_t)n;
    }
    return -E_INVAL;
}
