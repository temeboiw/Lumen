/* LUMEN OS boot manager (bootmgfw.efi) - the "winload" of this OS.
 * Reads \Windows\System32\ntoskrnl.exe, hal.dll, bootvid.dll and the boot-start drivers listed in
 * config\bootdrivers.txt (all PE images), maps them into the higher half, applies base relocations,
 * resolves their import tables against each other, preloads the files listed in config\bootfiles.txt,
 * sets up a GOP framebuffer, exits boot services and enters ntoskrnl with a BootInfo pointer in RCX. */
#include "efi.h"
#include "../include/bootinfo.h"
#include "../include/pe.h"
#include "ntfs_ro.h"

#define PAGE 4096ULL
#define MB2  (2ULL * 1024 * 1024)

static EFI_SYSTEM_TABLE *ST;
static EFI_BOOT_SERVICES *BS;
static NTFS_RO_VOLUME ntfs_volume;

void *memset(void *d, int c, size_t n) { uint8_t *p = d; while (n--) *p++ = (uint8_t)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { uint8_t *p = d; const uint8_t *q = s; while (n--) *p++ = *q++; return d; }

static void say(const char *s) {
    CHAR16 buf[160]; int i = 0;
    while (*s) {
        if (*s == '\n') buf[i++] = '\r';
        buf[i++] = (CHAR16)(uint8_t)*s++;
        if (i >= 156) { buf[i] = 0; ST->ConOut->OutputString(ST->ConOut, buf); i = 0; }
    }
    buf[i] = 0; ST->ConOut->OutputString(ST->ConOut, buf);
}
static void sayhex(uint64_t v) {
    char b[19]; b[0] = '0'; b[1] = 'x';
    for (int i = 0; i < 16; i++) b[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 15];
    b[18] = 0; say(b);
}
static void die(const char *m) {
    ST->ConOut->SetAttribute(ST->ConOut, 0x0C);
    say("\nFATAL: "); say(m); say("\nSystem halted.\n");
    for (;;) BS->Stall(1000000);
}

static uint64_t alloc_pages(uint64_t n) {
    uint64_t a = 0;
    if (BS->AllocatePages(AllocateAnyPages, EfiLoaderData, n, &a)) die("out of memory");
    memset((void *)a, 0, n * PAGE);
    return a;
}

static EFI_GUID g_loaded = {0x5B1B31A1, 0x9562, 0x11d2, {0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static EFI_GUID g_sfs    = {0x964E5B22, 0x6459, 0x11D2, {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static EFI_GUID g_finfo  = {0x09576e92, 0x6d3f, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
static EFI_GUID g_gop    = {0x9042a9de, 0x23dc, 0x4a38, {0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a}};
static EFI_GUID g_acpi2  = {0x8868e871, 0xe4f1, 0x11d3, {0xbc, 0x22, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81}};
static EFI_GUID g_acpi1  = {0xeb9d2d30, 0x2d88, 0x11d3, {0x9a, 0x16, 0x00, 0x90, 0x27, 0x3f, 0xc9, 0x51}};

static int guid_eq(const EFI_GUID *a, const EFI_GUID *b) {
    const uint64_t *x = (const uint64_t *)a, *y = (const uint64_t *)b;
    return x[0] == y[0] && x[1] == y[1];
}

static uint8_t infobuf[512];

static char ntfs_map_data[65536];
static int ntfs_map_ready;
static int ntfs_path_equal(const char *a,const char *b) {
    for (;;) { char x=*a++,y=*b++; if(x=='/')x='\\'; if(y=='/')y='\\'; if(x>='A'&&x<='Z')x+=32; if(y>='A'&&y<='Z')y+=32; if(x!=y)return 0; if(!x)return 1; }
}
static void ntfs_load_map(void) {
    uint64_t rec=0,sz=0,got=0;
    if(NtfsRoLookup(&ntfs_volume,"LUMEN.MAP",&rec,&sz)!=EFI_SUCCESS||sz>=sizeof ntfs_map_data)die("NTFS LUMEN.MAP missing or too large");
    if(NtfsRoReadFile(&ntfs_volume,"LUMEN.MAP",0,ntfs_map_data,sz,&got)!=EFI_SUCCESS||got!=sz)die("cannot read NTFS LUMEN.MAP");
    ntfs_map_data[sz]=0;ntfs_map_ready=1;
}
static int ntfs_map_resolve(const char *path,char *flat,int cap) {
    if(ntfs_path_equal(path,"/LUMEN.MAP")) { const char*n="LUMEN.MAP";int i=0;while(n[i]&&i<cap-1){flat[i]=n[i];i++;}flat[i]=0;return 0; }
    if(!ntfs_map_ready)return -1;
    const char*p=ntfs_map_data;
    while(*p){char id[64],dest[160];int ni=0,nd=0;while(*p&&*p!='|'&&*p!='\n'&&*p!='\r'){if(ni<63)id[ni++]=*p;p++;}if(*p!='|'){while(*p&&*p!='\n')p++;if(*p)p++;continue;}p++;while(*p&&*p!='\n'&&*p!='\r'){if(nd<159)dest[nd++]=*p;p++;}while(*p=='\r'||*p=='\n')p++;id[ni]=0;dest[nd]=0;if(ntfs_path_equal(path,dest)){if(ni>=cap)return -1;for(int i=0;i<=ni;i++)flat[i]=id[i];return 0;}}
    return -1;
}

static int try_read_file(EFI_FILE_PROTOCOL *root, const char *path, uint64_t *phys, uint64_t *size, uint64_t *pages) {
    (void)root;
    char flat[64];
    if (ntfs_map_resolve(path, flat, sizeof flat)) return -1;
    uint64_t record = 0, fsz = 0;
    if (NtfsRoLookup(&ntfs_volume, flat, &record, &fsz) != EFI_SUCCESS) return -1;
    (void)record;
    uint64_t np = (fsz + PAGE - 1) / PAGE; if (!np) np = 1;
    uint64_t buf = alloc_pages(np), got = 0;
    if (NtfsRoReadFile(&ntfs_volume, flat, 0, (void *)buf, fsz, &got) != EFI_SUCCESS || got != fsz) {
        BS->FreePages(buf, np);
        die("NTFS file read failed");
    }
    *phys = buf; *size = fsz; *pages = np;
    return 0;
}
static void read_file(EFI_FILE_PROTOCOL *root, const char *path, uint64_t *phys, uint64_t *size, uint64_t *pages) {
    if (try_read_file(root, path, phys, size, pages)) { say("missing file: "); say(path); die(""); }
}
static size_t slen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static int sicmp(const char *a, const char *b) {
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return x - y;
        if (!x) return 0;
    }
}

/* ---- PE module loader ---- */
typedef struct { char name[32]; uint64_t file, fsize, fpages, off, va, size; uint8_t *img; int is_driver; } LMod;
static LMod mods[16]; static int nmods;

static IMAGE_NT_HEADERS64 *nt_of(const uint8_t *p) {
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER *)p;
    if (dh->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(p + dh->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_MACHINE_AMD64 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 0;
    return nt;
}
static void add_module(EFI_FILE_PROTOCOL *root, const char *path, int is_driver) {
    if (nmods >= 16) die("too many boot modules");
    LMod *m = &mods[nmods++];
    read_file(root, path, &m->file, &m->fsize, &m->fpages);
    const char *b = path; for (const char *p = path; *p; p++) if (*p == '\\' || *p == '/') b = p + 1;
    size_t l = slen(b); if (l > 31) l = 31;
    memcpy(m->name, b, l); m->name[l] = 0;
    m->is_driver = is_driver;
    IMAGE_NT_HEADERS64 *nt = nt_of((uint8_t *)m->file);
    if (!nt) { say("not a PE32+ x64 image: "); say(path); die(""); }
    m->size = (nt->OptionalHeader.SizeOfImage + 4095) & ~4095ULL;
}
static uint64_t find_export(const char *dll, const char *fn) {
    for (int i = 0; i < nmods; i++) {
        if (sicmp(mods[i].name, dll)) continue;
        uint8_t *img = mods[i].img;
        IMAGE_NT_HEADERS64 *nt = nt_of(img);
        IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        if (!dd->VirtualAddress) return 0;
        IMAGE_EXPORT_DIRECTORY *ex = (IMAGE_EXPORT_DIRECTORY *)(img + dd->VirtualAddress);
        uint32_t *names = (uint32_t *)(img + ex->AddressOfNames), *funcs = (uint32_t *)(img + ex->AddressOfFunctions);
        uint16_t *ords = (uint16_t *)(img + ex->AddressOfNameOrdinals);
        for (uint32_t k = 0; k < ex->NumberOfNames; k++) {
            const char *n = (const char *)(img + names[k]);
            size_t j = 0; while (n[j] && n[j] == fn[j]) j++;
            if (!n[j] && !fn[j]) return mods[i].va + funcs[ords[k]];
        }
        return 0;
    }
    return 0;
}
static void map_and_relocate(LMod *m) {
    IMAGE_NT_HEADERS64 *nt = nt_of((uint8_t *)m->file);
    uint8_t *src = (uint8_t *)m->file, *dst = m->img;
    memcpy(dst, src, nt->OptionalHeader.SizeOfHeaders);
    IMAGE_SECTION_HEADER *sh = (IMAGE_SECTION_HEADER *)((uint8_t *)&nt->OptionalHeader + nt->FileHeader.SizeOfOptionalHeader);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        uint32_t n = sh[i].SizeOfRawData < sh[i].VirtualSize || !sh[i].VirtualSize ? sh[i].SizeOfRawData : sh[i].VirtualSize;
        memcpy(dst + sh[i].VirtualAddress, src + sh[i].PointerToRawData, n);
    }
    /* relocations: delta between the load address and the preferred ImageBase */
    uint64_t delta = m->va - nt->OptionalHeader.ImageBase;
    IMAGE_DATA_DIRECTORY *rd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    uint32_t off = 0;
    while (rd->VirtualAddress && off + sizeof(IMAGE_BASE_RELOCATION) <= rd->Size) {
        IMAGE_BASE_RELOCATION *b = (IMAGE_BASE_RELOCATION *)(dst + rd->VirtualAddress + off);
        if (!b->SizeOfBlock) break;
        uint16_t *e = (uint16_t *)(b + 1);
        uint32_t cnt = (b->SizeOfBlock - sizeof *b) / 2;
        for (uint32_t k = 0; k < cnt; k++) {
            if ((e[k] >> 12) == IMAGE_REL_BASED_DIR64) *(uint64_t *)(dst + b->VirtualAddress + (e[k] & 0xFFF)) += delta;
        }
        off += b->SizeOfBlock;
    }
}
static void resolve_imports(LMod *m) {
    IMAGE_NT_HEADERS64 *nt = nt_of(m->img);
    IMAGE_DATA_DIRECTORY *id = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!id->VirtualAddress) return;
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(m->img + id->VirtualAddress); d->Name; d++) {
        const char *dll = (const char *)(m->img + d->Name);
        uint64_t *ilt = (uint64_t *)(m->img + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        uint64_t *iat = (uint64_t *)(m->img + d->FirstThunk);
        for (; *ilt; ilt++, iat++) {
            if (*ilt >> 63) die("import by ordinal is not supported");
            const char *fn = (const char *)(m->img + (uint32_t)*ilt + 2);
            uint64_t a = find_export(dll, fn);
            if (!a) { say("unresolved import: "); say(m->name); say(" -> "); say(dll); say("!"); say(fn); die(""); }
            *iat = a;
        }
    }
}
static int next_line(const char **p, char *out, int max) {
    const char *s = *p;
    for (;;) {
        while (*s == '\r' || *s == '\n' || *s == ' ' || *s == '\t') s++;
        if (!*s) { *p = s; return 0; }
        int n = 0;
        while (*s && *s != '\r' && *s != '\n') { if (n < max - 1) out[n++] = *s; s++; }
        while (n && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;
        out[n] = 0; *p = s;
        if (out[0] != '#' && out[0]) return 1;
    }
}
/* NVI2 contributes many per-locale resource files; 8 KiB truncated a path mid-name ("NVI"). */
static char listbuf[65536];
static uint64_t load_list(EFI_FILE_PROTOCOL *root, const char *path) {
    uint64_t ph, sz, pg;
    read_file(root, path, &ph, &sz, &pg);
    if (sz > sizeof listbuf - 1) sz = sizeof listbuf - 1;
    memcpy(listbuf, (void *)ph, sz); listbuf[sz] = 0;
    BS->FreePages(ph, pg);
    return sz;
}

static uint8_t *mmap_buf; static UINTN mmap_cap;
static EFI_STATUS get_map(UINTN *size, UINTN *key, UINTN *dsz) {
    UINT32 dv; *size = mmap_cap;
    return BS->GetMemoryMap(size, (EFI_MEMORY_DESCRIPTOR *)mmap_buf, key, dsz, &dv);
}

static uint32_t conv_type(uint32_t t) {
    switch (t) {
    case EfiConventionalMemory: case EfiBootServicesCode: case EfiBootServicesData: return MEM_USABLE;
    case EfiLoaderCode: case EfiLoaderData: return MEM_BOOTLOADER;
    case EfiACPIReclaimMemory: return MEM_ACPI_RECLAIM;
    case EfiACPIMemoryNVS: return MEM_ACPI_NVS;
    default: return MEM_RESERVED;
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st) {
    ST = st; BS = st->BootServices;
    BS->SetWatchdogTimer(0, 0, 0, NULL);
    ST->ConOut->ClearScreen(ST->ConOut);
    ST->ConOut->SetAttribute(ST->ConOut, 0x0B);
    say("LUMEN OS  //  Boot Manager (bootmgfw.efi)\n");
    ST->ConOut->SetAttribute(ST->ConOut, 0x07);

    EFI_STATUS ns = NtfsRoLocate(BS, &ntfs_volume);
    if (ns != EFI_SUCCESS) die("GPT NTFS system partition not found");
    if (NtfsRoInitializeMft(&ntfs_volume) != EFI_SUCCESS) die("NTFS MFT initialization failed");
    say("  NTFS system volume mounted read-only by EFI\n");
    ntfs_load_map();
    say("  NTFS system file map loaded\n");
    EFI_FILE_PROTOCOL *root = 0;

    /* ---- graphics: pick the largest <=1920x1080 32-bit mode ---- */
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop;
    if (BS->LocateProtocol(&g_gop, NULL, (void **)&gop)) die("no GOP framebuffer (UEFI graphics) found");
    uint32_t best = gop->Mode->Mode; uint64_t bestpx = 0;
    for (uint32_t i = 0; i < gop->Mode->MaxMode; i++) {
        UINTN sz; EFI_GOP_MODE_INFO *mi;
        if (gop->QueryMode(gop, i, &sz, &mi)) continue;
        if (mi->PixelFormat > 1) continue;
        if (mi->HorizontalResolution > 1920 || mi->VerticalResolution > 1080) continue;
        uint64_t px = (uint64_t)mi->HorizontalResolution * mi->VerticalResolution;
        if (px > bestpx) { bestpx = px; best = i; }
    }
    if (best != gop->Mode->Mode) gop->SetMode(gop, best);
    EFI_GOP_MODE_INFO *gi = gop->Mode->Info;
    uint64_t fb_phys = gop->Mode->FrameBufferBase;
    uint64_t fb_end = fb_phys + (uint64_t)gi->PixelsPerScanLine * 4 * gi->VerticalResolution;

    /* ---- boot-start modules: ntoskrnl.exe, hal.dll, bootvid.dll + drivers from bootdrivers.txt ---- */
    add_module(root, "\\Windows\\System32\\ntoskrnl.exe", 0);
    add_module(root, "\\Windows\\System32\\hal.dll", 0);
    add_module(root, "\\Windows\\System32\\bootvid.dll", 0);
    load_list(root, "\\Windows\\System32\\config\\bootdrivers.txt");
    {
        const char *p = listbuf; char line[64], path[128];
        const char *pre = "\\Windows\\System32\\drivers\\";
        while (next_line(&p, line, sizeof line)) {
            size_t pl = slen(pre); memcpy(path, pre, pl); size_t ll = slen(line); memcpy(path + pl, line, ll + 1);
            add_module(root, path, 1);
        }
    }
    uint64_t total = 0;
    for (int i = 0; i < nmods; i++) { mods[i].off = total; total += mods[i].size; }
    uint64_t nk = (total + MB2 - 1) / MB2;
    uint64_t kraw = alloc_pages((nk + 1) * (MB2 / PAGE));
    uint64_t kphys = (kraw + MB2 - 1) & ~(MB2 - 1);
    for (int i = 0; i < nmods; i++) { mods[i].va = KERNEL_VIRT_BASE + mods[i].off; mods[i].img = (uint8_t *)(kphys + mods[i].off); }
    for (int i = 0; i < nmods; i++) map_and_relocate(&mods[i]);
    for (int i = 0; i < nmods; i++) resolve_imports(&mods[i]);
    uint64_t entry = mods[0].va + nt_of(mods[0].img)->OptionalHeader.AddressOfEntryPoint;
    BootModule *bm = (BootModule *)alloc_pages(1);
    for (int i = 0; i < nmods; i++) {
        memcpy(bm[i].name, mods[i].name, 32);
        bm[i].base = mods[i].va; bm[i].size = mods[i].size;
        bm[i].entry = mods[i].va + nt_of(mods[i].img)->OptionalHeader.AddressOfEntryPoint;
        bm[i].is_driver = (uint32_t)mods[i].is_driver;
        BS->FreePages(mods[i].file, mods[i].fpages);
        say("  loaded "); say(mods[i].name); say("\n");
    }

    /* ---- files preloaded into the RAM disk (config\bootfiles.txt) ---- */
    load_list(root, "\\Windows\\System32\\config\\bootfiles.txt");
    BootFile *bf = (BootFile *)alloc_pages(8);
    uint64_t nfiles = 0;
    {
        const char *p = listbuf; char line[96];
        while (next_line(&p, line, sizeof line) && nfiles < 256) {
            uint64_t ph, sz, pg;
            read_file(root, line, &ph, &sz, &pg);
            size_t o = 0; if (line[0] != '\\' && line[0] != '/') bf[nfiles].path[o++] = '/';
            for (size_t i = 0; line[i] && o < 95; i++) bf[nfiles].path[o++] = line[i] == '\\' ? '/' : line[i];
            bf[nfiles].path[o] = 0; bf[nfiles].data_phys = ph; bf[nfiles].size = sz; nfiles++;
        }
    }
    say("  system files loaded\n");

    /* ---- ACPI RSDP ---- */
    uint64_t rsdp = 0;
    for (UINTN i = 0; i < ST->NumberOfTableEntries; i++) {
        EFI_CONFIGURATION_TABLE *ct = &ST->ConfigurationTable[i];
        if (guid_eq(&ct->VendorGuid, &g_acpi2)) { rsdp = (uint64_t)ct->VendorTable; break; }
        if (guid_eq(&ct->VendorGuid, &g_acpi1)) rsdp = (uint64_t)ct->VendorTable;
    }

    /* ---- memory map (preliminary: find top of physical memory) ---- */
    mmap_cap = 64 * PAGE;
    mmap_buf = (uint8_t *)alloc_pages(64);
    UINTN msz, mkey, dsz;
    if (get_map(&msz, &mkey, &dsz)) die("GetMemoryMap failed");
    uint64_t max_phys = 0;
    for (UINTN o = 0; o < msz; o += dsz) {
        EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)(mmap_buf + o);
        if (d->Type == EfiMemoryMappedIO || d->Type == EfiMemoryMappedIOPortSpace || d->Type == EfiPersistentMemory || d->Type == EfiPalCode) continue;
        uint64_t e = d->PhysicalStart + d->NumberOfPages * PAGE;
        if (e > max_phys) max_phys = e;
    }

    /* ---- page tables ---- */
    uint64_t top = max_phys; if (fb_end > top) top = fb_end; if (top < (4ULL << 30)) top = 4ULL << 30;
    uint64_t gb = (top + (1ULL << 30) - 1) >> 30; if (gb > 512) gb = 512;
    uint64_t tbl = alloc_pages(4 + gb);
    uint64_t *pml4 = (uint64_t *)tbl, *pdpt = pml4 + 512, *kpdpt = pml4 + 1024, *kpd = pml4 + 1536, *pds = pml4 + 2048;
    for (uint64_t g = 0; g < gb; g++) {
        pdpt[g] = (uint64_t)(pds + 512 * g) | 3;
        for (uint64_t i = 0; i < 512; i++) pds[512 * g + i] = ((g << 30) | (i << 21)) | 0x83;
    }
    pml4[0] = (uint64_t)pdpt | 3;     /* identity (used only until the kernel installs its own tables) */
    pml4[256] = (uint64_t)pdpt | 3;   /* higher-half direct map */
    pml4[511] = (uint64_t)kpdpt | 3;  /* kernel image at -2GB */
    kpdpt[510] = (uint64_t)kpd | 3;
    for (uint64_t i = 0; i < nk; i++) kpd[i] = (kphys + i * MB2) | 0x83;

    BootInfo *bi = (BootInfo *)alloc_pages(1);
    MemRegion *regions = (MemRegion *)alloc_pages(16);
    uint64_t rcap = 16 * PAGE / sizeof(MemRegion);

    say("  exiting boot services...\n");

    /* ---- final memory map + ExitBootServices (no allocations/prints in between) ---- */
    for (int tries = 0; tries < 8; tries++) {
        if (get_map(&msz, &mkey, &dsz)) die("GetMemoryMap failed");
        if (!BS->ExitBootServices(image, mkey)) goto exited;
    }
    die("ExitBootServices failed");
exited:
    __asm__ volatile("cli");
    uint64_t rc = 0;
    for (UINTN o = 0; o < msz; o += dsz) {
        EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)(mmap_buf + o);
        uint32_t t = conv_type(d->Type);
        uint64_t len = d->NumberOfPages * PAGE;
        if (rc && regions[rc - 1].type == t && regions[rc - 1].base + regions[rc - 1].length == d->PhysicalStart) {
            regions[rc - 1].length += len;
        } else if (rc < rcap) {
            regions[rc].base = d->PhysicalStart; regions[rc].length = len; regions[rc].type = t; regions[rc]._pad = 0; rc++;
        }
    }
    bi->magic = LUMEN_BOOT_MAGIC;
    bi->hhdm = HHDM_BASE;
    bi->fb_phys = fb_phys;
    bi->fb_width = gi->HorizontalResolution; bi->fb_height = gi->VerticalResolution;
    bi->fb_pitch = gi->PixelsPerScanLine * 4;
    bi->fb_format = (gi->PixelFormat == 0) ? 0 : 1;
    bi->mem_regions = HHDM_BASE + (uint64_t)regions; bi->mem_count = rc;
    bi->max_phys = max_phys;
    bi->kernel_phys = kphys; bi->kernel_size = nk * MB2;
    bi->modules = HHDM_BASE + (uint64_t)bm; bi->module_count = (uint64_t)nmods;
    bi->files = HHDM_BASE + (uint64_t)bf; bi->file_count = nfiles;
    bi->rsdp_phys = rsdp;

    uint64_t bi_virt = HHDM_BASE + (uint64_t)bi;
    __asm__ volatile("mov %0, %%cr3\n\t"
                     "mov %1, %%rcx\n\t"
                     "jmp *%2"
                     :: "r"(tbl), "r"(bi_virt), "r"(entry) : "rcx", "memory");
    for (;;) __asm__ volatile("hlt");
}
