/* kernel/pe_imports.inc - user-mode DLL import support; #included by proc.c (needs its statics: pe_map_image, copy_to_space). */
/* ---------------- user-mode DLL imports (Win32 groundwork, milestone 1) ----------------
 * Scope: DLLs are mapped at their preferred base (linked /fixed, no relocations), found in \Windows\System32 (case-insensitive),
 * exports are resolved by name or ordinal, import thunks are patched in the new address space. NOT supported yet: relocations,
 * forwarded exports, DLLs that import other DLLs, DllMain/TLS callbacks, delay-load/bound imports. */
static uint8_t dll_buf[1 << 19];                       /* scratch for reading one DLL file at a time */
static struct { char name[32]; uint64_t base; } ldr_dll[8];
static int ldr_n;

static int rd_user(uint64_t cr3, uint64_t va, void *dst, uint64_t n) {
    uint8_t *d = dst;
    while (n) {
        uint64_t pa = vmm_virt_to_phys(cr3, va), chunk = 4096 - (va & 0xFFF);
        if (!pa) return -1;
        if (chunk > n) chunk = n;
        memcpy(d, (uint8_t *)P2V(pa), chunk);
        va += chunk; d += chunk; n -= chunk;
    }
    return 0;
}

static int rva2off(const IMAGE_NT_HEADERS64 *nt, uint64_t fsz, uint32_t rva, uint32_t *off) {
    if (rva < nt->OptionalHeader.SizeOfHeaders) { if (rva >= fsz) return -1; *off = rva; return 0; }
    const IMAGE_SECTION_HEADER *sh = (const IMAGE_SECTION_HEADER *)((const uint8_t *)&nt->OptionalHeader + nt->FileHeader.SizeOfOptionalHeader);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        uint32_t sz = sh[i].VirtualSize > sh[i].SizeOfRawData ? sh[i].VirtualSize : sh[i].SizeOfRawData;
        if (rva >= sh[i].VirtualAddress && rva < sh[i].VirtualAddress + sz) {
            uint64_t o = (uint64_t)rva - sh[i].VirtualAddress + sh[i].PointerToRawData;
            if (o >= fsz) return -1;
            *off = (uint32_t)o; return 0;
        }
    }
    return -1;
}

/* a NUL-terminated string inside the file buffer at off, at most 127 chars, entirely within the file */
static const char *img_str(const uint8_t *img, uint64_t fsz, uint32_t off) {
    for (uint32_t i = 0; i < 128; i++) { if (off + i >= fsz) return 0; if (!img[off + i]) return (const char *)img + off; }
    return 0;
}

/* exports of an already-mapped image (read straight from the user address space). 0 = not found / forwarded / malformed. */
static uint64_t export_lookup(uint64_t cr3, uint64_t base, const char *name, uint16_t ord, int by_ord) {
    uint32_t lfanew; IMAGE_NT_HEADERS64 nt;
    if (rd_user(cr3, base + 0x3C, &lfanew, 4) || lfanew > 0x1000 || rd_user(cr3, base + lfanew, &nt, sizeof nt)) return 0;
    IMAGE_DATA_DIRECTORY ed = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!ed.Size) return 0;
    IMAGE_EXPORT_DIRECTORY ex;
    if (rd_user(cr3, base + ed.VirtualAddress, &ex, sizeof ex)) return 0;
    uint32_t idx = 0;
    if (by_ord) {
        if (ord < ex.Base || ord - ex.Base >= ex.NumberOfFunctions) return 0;
        idx = ord - ex.Base;
    } else {
        int found = 0;
        for (uint32_t i = 0; i < ex.NumberOfNames && !found; i++) {
            uint32_t nrva; uint16_t o; char nb[64];
            if (rd_user(cr3, base + ex.AddressOfNames + 4 * i, &nrva, 4) || rd_user(cr3, base + ex.AddressOfNameOrdinals + 2 * i, &o, 2)) return 0;
            if (rd_user(cr3, base + nrva, nb, sizeof nb)) continue;
            nb[63] = 0;
            if (!strcmp(nb, name)) { idx = o; found = 1; }
        }
        if (!found || idx >= ex.NumberOfFunctions) return 0;
    }
    uint32_t frva;
    if (rd_user(cr3, base + ex.AddressOfFunctions + 4 * idx, &frva, 4) || !frva) return 0;
    if (frva >= ed.VirtualAddress && frva < ed.VirtualAddress + ed.Size) return 0;         /* forwarder: not supported yet */
    return base + frva;
}

static int pe_resolve_imports(uint64_t cr3, const uint8_t *img, uint64_t fsz, int depth);

static int dll_load(uint64_t cr3, const char *name, uint64_t *base_out, int depth) {
    for (int i = 0; i < ldr_n; i++) if (!kstricmp(ldr_dll[i].name, name)) { *base_out = ldr_dll[i].base; return 0; }
    if (ldr_n >= 8 || depth >= 1) { DbgPrint("loader: cannot load %s (too many DLLs / nested imports not supported)\n", name); return -2; }
    char path[64] = "/Windows/System32/"; size_t o = strlen(path), l = strlen(name);
    if (o + l >= sizeof path) return -2;
    memcpy(path + o, name, l + 1);
    long long sz = vfs_read_all(path, dll_buf, sizeof dll_buf);
    if (sz < 0) { DbgPrint("loader: DLL %s not found (or larger than %u KiB)\n", name, (unsigned)(sizeof dll_buf >> 10)); return -2; }
    uint64_t entry;
    int rc = pe_map_image(cr3, dll_buf, (uint64_t)sz, &entry, 1);
    if (rc) { DbgPrint("loader: %s is not a loadable DLL (rc=%d)\n", name, rc); return rc == -4 ? -4 : -2; }
    const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)(dll_buf + ((const IMAGE_DOS_HEADER *)dll_buf)->e_lfanew);
    uint64_t base = nt->OptionalHeader.ImageBase;
    if (nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size) {              /* DLL->DLL imports: later milestone */
        DbgPrint("loader: %s imports other DLLs (not supported yet)\n", name); return -2;
    }
    size_t k = strlen(name); if (k > 31) k = 31;
    memcpy(ldr_dll[ldr_n].name, name, k); ldr_dll[ldr_n].name[k] = 0; ldr_dll[ldr_n].base = base; ldr_n++;
    *base_out = base;
    return 0;
}

static int pe_resolve_imports(uint64_t cr3, const uint8_t *img, uint64_t fsz, int depth) {
    const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)(img + ((const IMAGE_DOS_HEADER *)img)->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.Size) return 0;
    uint64_t base = nt->OptionalHeader.ImageBase;
    uint32_t off;
    int bad = 0;                                           /* unresolved imports are all reported before the program is refused */
    if (rva2off(nt, fsz, dir.VirtualAddress, &off)) return -2;
    for (;; off += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        if ((uint64_t)off + sizeof(IMAGE_IMPORT_DESCRIPTOR) > fsz) return -2;
        IMAGE_IMPORT_DESCRIPTOR d; memcpy(&d, img + off, sizeof d);
        if (!d.Name) break;
        uint32_t no; const char *dn;
        if (rva2off(nt, fsz, d.Name, &no) || !(dn = img_str(img, fsz, no))) return -2;
        char lower[32]; size_t n = strlen(dn); if (n > 31) return -2;
        memcpy(lower, dn, n + 1);
        uint64_t dbase; int rc = dll_load(cr3, lower, &dbase, depth);
        if (rc) return rc;
        uint32_t lto;
        if (rva2off(nt, fsz, d.OriginalFirstThunk ? d.OriginalFirstThunk : d.FirstThunk, &lto)) return -2;
        for (uint32_t i = 0;; i++) {
            uint64_t ent;
            if ((uint64_t)lto + 8ULL * i + 8 > fsz) return -2;
            memcpy(&ent, img + lto + 8 * i, 8);
            if (!ent) break;
            uint64_t addr;
            if (ent >> 63) {
                addr = export_lookup(cr3, dbase, 0, (uint16_t)(ent & 0xFFFF), 1);
                if (!addr) { DbgPrint("loader: unresolved import %s!#%u\n", lower, (unsigned)(ent & 0xFFFF)); bad++; continue; }
            } else {
                uint32_t sno; const char *fn;
                if (rva2off(nt, fsz, (uint32_t)(ent & 0x7FFFFFFF), &sno) || !(fn = img_str(img, fsz, sno + 2))) return -2;
                addr = export_lookup(cr3, dbase, fn, 0, 0);
                if (!addr) { DbgPrint("loader: unresolved import %s!%s\n", lower, fn); bad++; continue; }
            }
            copy_to_space(cr3, base + d.FirstThunk + 8ULL * i, &addr, 8);
        }
    }
    if (bad) { DbgPrint("loader: %d unresolved import(s), refusing to start\n", bad); return -2; }
    return 0;
}

/* Map an executable and resolve its DLL imports. Returns 0 and the entry point, or <0. */
static int pe_map_user(uint64_t cr3, const uint8_t *img, uint64_t fsz, uint64_t *entry) {
    ldr_n = 0;
    int rc = pe_map_image(cr3, img, fsz, entry, 0);
    if (rc) return rc;
    return pe_resolve_imports(cr3, img, fsz, 0);
}
