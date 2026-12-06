/* Lumen SysWOW64 PE32 loader.
 * Separate 32-bit parser, mapper, HIGHLOW relocator, import resolver and
 * process-environment bootstrap. No PE32+ structures are used here.
 */
#include "kernel.h"
#include "../include/wow64.h"

#define WOW_PAGE 4096ULL
#define WOW_DLL_MAX 8
#define WOW_DLL_BYTES (1u << 20)
#define WOW_IMPORT_ORDINAL 0x80000000u
#define WOW_IMAGE_DLL 0x2000u
#define WOW_IMAGE_REL_ABSOLUTE 0
#define WOW_IMAGE_REL_HIGHLOW 3
#define WOW_DIR_EXPORT 0
#define WOW_DIR_IMPORT 1
#define WOW_DIR_RELOC 5

#pragma pack(push, 1)
typedef struct { uint32_t characteristics, timestamp; uint16_t major, minor; uint32_t name, base, nfunc, nname, funcs, names, ords; } wow_export_dir_t;
typedef struct { uint32_t characteristics, timestamp, forwarder, name, first_thunk; } wow_import_t;
typedef struct { uint32_t page_rva, block_size; } wow_reloc_t;
typedef struct { uint16_t hint; char name[1]; } wow_import_name_t;
typedef struct { uint32_t length, max_length, buffer; } wow_unicode_t;
typedef struct { uint8_t reserved[16]; uint32_t image_base, image_size; uint8_t pad[32]; uint32_t process_heap; } wow_peb_min_t;
typedef struct { uint8_t pad0[0x18]; uint32_t self; uint8_t pad1[0x24]; uint32_t process_environment_block; uint8_t pad2[0x100]; } wow_teb_min_t;
#pragma pack(pop)

static int wow_range(uint64_t o, uint64_t n, uint64_t total) { return o <= total && n <= total - o; }
static int wow_pow2(uint32_t n) { return n && !(n & (n - 1)); }

static int wow_read_user(uint64_t cr3, uint64_t va, void *out, uint64_t n) {
    uint8_t *d = out;
    while (n) {
        uint64_t pa = vmm_virt_to_phys(cr3, va);
        if (!pa) return -1;
        uint64_t k = WOW_PAGE - (va & (WOW_PAGE - 1));
        if (k > n) k = n;
        memcpy(d, P2V(pa), (size_t)k);
        d += k; va += k; n -= k;
    }
    return 0;
}
static int wow_write_user(uint64_t cr3, uint64_t va, const void *in, uint64_t n) {
    const uint8_t *s = in;
    while (n) {
        uint64_t pa = vmm_virt_to_phys(cr3, va);
        if (!pa) return -1;
        uint64_t k = WOW_PAGE - (va & (WOW_PAGE - 1));
        if (k > n) k = n;
        memcpy(P2V(pa), s, (size_t)k);
        s += k; va += k; n -= k;
    }
    return 0;
}
static int wow_zero_user(uint64_t cr3, uint64_t va, uint64_t n) {
    static const uint8_t zero[256] = {0};
    while (n) { uint64_t k = n > sizeof zero ? sizeof zero : n; if (wow_write_user(cr3, va, zero, k)) return -1; va += k; n -= k; }
    return 0;
}
static int wow_map_pages(uint64_t cr3, uint64_t va, uint64_t size, uint64_t flags) {
    uint64_t first = va & ~(WOW_PAGE - 1), end = (va + size + WOW_PAGE - 1) & ~(WOW_PAGE - 1);
    if (end < va) return -1;
    for (uint64_t p = first; p < end; p += WOW_PAGE) {
        if (vmm_virt_to_phys(cr3, p)) continue;
        uint64_t frame = pmm_alloc();
        if (!frame || vmm_map(cr3, p, frame, flags)) return -1;
        memset(P2V(frame), 0, WOW_PAGE);
    }
    return 0;
}

wow64_image_kind_t Wow64InspectImage(const void *image, uint64_t file_size, wow64_image_info_t *info) {
    const uint8_t *b = image;
    wow64_dos_header_t dos;
    wow64_file_header_t fh;
    wow64_optional_header_t oh;
    uint32_t sig;
    if (!image || file_size < sizeof dos) return WOW64_IMAGE_INVALID;
    memcpy(&dos, b, sizeof dos);
    if (dos.magic != WOW64_IMAGE_DOS_SIGNATURE ||
        !wow_range(dos.pe_offset, 4 + sizeof fh, file_size)) return WOW64_IMAGE_INVALID;
    memcpy(&sig, b + dos.pe_offset, 4);
    if (sig != WOW64_IMAGE_NT_SIGNATURE) return WOW64_IMAGE_INVALID;
    memcpy(&fh, b + dos.pe_offset + 4, sizeof fh);
    if (fh.machine == 0x8664) return WOW64_IMAGE_PE32_PLUS;
    if (fh.machine != WOW64_IMAGE_MACHINE_I386 || !fh.sections || fh.sections > 96 ||
        fh.optional_size < sizeof oh ||
        !wow_range((uint64_t)dos.pe_offset + 4 + sizeof fh, fh.optional_size, file_size))
        return WOW64_IMAGE_INVALID;
    memcpy(&oh, b + dos.pe_offset + 4 + sizeof fh, sizeof oh);
    if (oh.magic != WOW64_IMAGE_OPTIONAL32 || oh.image_size < WOW_PAGE ||
        oh.image_size > 0x70000000u || !oh.headers_size || oh.headers_size > oh.image_size ||
        oh.headers_size > file_size || !wow_pow2(oh.section_alignment) ||
        !wow_pow2(oh.file_alignment) || oh.entry_rva >= oh.image_size ||
        oh.directory_count > 16) return WOW64_IMAGE_INVALID;
    uint64_t shoff = (uint64_t)dos.pe_offset + 4 + sizeof fh + fh.optional_size;
    uint64_t shsize = (uint64_t)fh.sections * sizeof(wow64_section_header_t);
    if (!wow_range(shoff, shsize, file_size) || shoff + shsize > oh.headers_size)
        return WOW64_IMAGE_INVALID;
    const wow64_section_header_t *sh = (const void *)(b + shoff);
    for (uint16_t i = 0; i < fh.sections; i++) {
        uint64_t vsize = sh[i].virtual_size > sh[i].raw_size ? sh[i].virtual_size : sh[i].raw_size;
        if ((uint64_t)sh[i].virtual_address + vsize > oh.image_size ||
            !wow_range(sh[i].raw_offset, sh[i].raw_size, file_size) ||
            (sh[i].raw_size && sh[i].raw_offset < oh.headers_size)) return WOW64_IMAGE_INVALID;
    }
    if (info) {
        memset(info, 0, sizeof *info);
        info->image_base = oh.image_base; info->image_size = oh.image_size;
        info->headers_size = oh.headers_size; info->entry_rva = oh.entry_rva;
        info->section_alignment = oh.section_alignment; info->file_alignment = oh.file_alignment;
        info->section_count = fh.sections; info->characteristics = fh.characteristics;
        if (oh.directory_count > WOW_DIR_EXPORT) { info->export_rva = oh.directories[WOW_DIR_EXPORT].rva; info->export_size = oh.directories[WOW_DIR_EXPORT].size; }
        if (oh.directory_count > WOW_DIR_IMPORT) { info->import_rva = oh.directories[WOW_DIR_IMPORT].rva; info->import_size = oh.directories[WOW_DIR_IMPORT].size; }
        if (oh.directory_count > WOW_DIR_RELOC) { info->reloc_rva = oh.directories[WOW_DIR_RELOC].rva; info->reloc_size = oh.directories[WOW_DIR_RELOC].size; }
    }
    return WOW64_IMAGE_PE32;
}

/* File RVA conversion is used only while parsing the original file buffer. */
static int wow_rva_file(const uint8_t *img, uint64_t fsz, uint32_t rva, uint32_t *off) {
    wow64_dos_header_t dos; wow64_file_header_t fh; wow64_optional_header_t oh;
    memcpy(&dos, img, sizeof dos); memcpy(&fh, img + dos.pe_offset + 4, sizeof fh);
    memcpy(&oh, img + dos.pe_offset + 4 + sizeof fh, sizeof oh);
    if (rva < oh.headers_size) { if (rva >= fsz) return -1; *off = rva; return 0; }
    uint64_t shoff = (uint64_t)dos.pe_offset + 4 + sizeof fh + fh.optional_size;
    const wow64_section_header_t *sh = (const void *)(img + shoff);
    for (uint16_t i = 0; i < fh.sections; i++) {
        uint32_t span = sh[i].virtual_size > sh[i].raw_size ? sh[i].virtual_size : sh[i].raw_size;
        if (rva >= sh[i].virtual_address && rva - sh[i].virtual_address < span) {
            uint64_t o = (uint64_t)sh[i].raw_offset + rva - sh[i].virtual_address;
            if (o >= fsz || o >= (uint64_t)sh[i].raw_offset + sh[i].raw_size) return -1;
            *off = (uint32_t)o; return 0;
        }
    }
    return -1;
}
static int wow_string_file(const uint8_t *img, uint64_t fsz, uint32_t rva, char *out, uint32_t cap) {
    uint32_t off;
    if (!cap || wow_rva_file(img, fsz, rva, &off)) return -1;
    for (uint32_t i = 0; i < cap; i++) {
        if ((uint64_t)off + i >= fsz) return -1;
        out[i] = (char)img[off + i];
        if (!out[i]) return 0;
    }
    out[cap - 1] = 0; return -1;
}
static int wow_name_eq(const char *a, const char *b) {
    while (*a && *b) { char x=*a++, y=*b++; if(x>='A'&&x<='Z')x+=32; if(y>='A'&&y<='Z')y+=32; if(x!=y)return 0; }
    return *a == *b;
}
static int wow_base_free(uint64_t cr3, uint32_t base, uint32_t size) {
    if (base < 0x10000 || (uint64_t)base + size >= 0x80000000ULL) return 0;
    for (uint64_t p = base & ~(WOW_PAGE - 1); p < (uint64_t)base + size; p += WOW_PAGE)
        if (vmm_virt_to_phys(cr3, p)) return 0;
    return 1;
}
static uint32_t wow_choose_base(uint64_t cr3, uint32_t preferred, uint32_t size) {
    if (wow_base_free(cr3, preferred, size)) return preferred;
    for (uint32_t b = 0x10000000u; (uint64_t)b + size < 0x78000000ULL; b += 0x01000000u)
        if (wow_base_free(cr3, b, size)) return b;
    return 0;
}

static int wow_apply_relocs(uint64_t cr3, const uint8_t *img, uint64_t fsz,
                            const wow64_image_info_t *info, uint32_t base) {
    int64_t delta = (int64_t)base - (int64_t)info->image_base;
    if (!delta) return 0;
    if (!info->reloc_rva || !info->reloc_size) return -1;
    uint32_t off;
    if (wow_rva_file(img, fsz, info->reloc_rva, &off)) return -1;
    uint64_t end = (uint64_t)off + info->reloc_size;
    if (end > fsz) return -1;
    while ((uint64_t)off + sizeof(wow_reloc_t) <= end) {
        wow_reloc_t block; memcpy(&block, img + off, sizeof block);
        if (block.block_size < sizeof block || (block.block_size & 1) ||
            (uint64_t)off + block.block_size > end) return -1;
        uint32_t count = (block.block_size - sizeof block) / 2;
        for (uint32_t i = 0; i < count; i++) {
            uint16_t item; memcpy(&item, img + off + sizeof block + i * 2, 2);
            uint16_t type = item >> 12, roff = item & 0xFFF;
            if (type == WOW_IMAGE_REL_ABSOLUTE) continue;
            if (type != WOW_IMAGE_REL_HIGHLOW || block.page_rva + roff + 4 > info->image_size) return -1;
            uint32_t va = base + block.page_rva + roff, value;
            if (wow_read_user(cr3, va, &value, 4)) return -1;
            value += (uint32_t)delta;
            if (wow_write_user(cr3, va, &value, 4)) return -1;
        }
        off += block.block_size;
    }
    return off == end ? 0 : -1;
}

static int wow_map_raw(uint64_t cr3, const uint8_t *img, uint64_t fsz,
                       const wow64_image_info_t *info, uint32_t *base_out) {
    wow64_dos_header_t dos; wow64_file_header_t fh;
    memcpy(&dos, img, sizeof dos); memcpy(&fh, img + dos.pe_offset + 4, sizeof fh);
    uint32_t base = wow_choose_base(cr3, info->image_base, info->image_size);
    if (!base) return -4;
    if (wow_map_pages(cr3, base, info->headers_size, PTE_U | PTE_NX)) return -4;
    uint32_t hcopy = info->headers_size;
    if (hcopy > fsz) return -2;
    if (wow_write_user(cr3, base, img, hcopy)) return -4;
    uint64_t shoff = (uint64_t)dos.pe_offset + 4 + sizeof fh + fh.optional_size;
    const wow64_section_header_t *sh = (const void *)(img + shoff);
    for (uint16_t i = 0; i < fh.sections; i++) {
        uint32_t span = sh[i].virtual_size > sh[i].raw_size ? sh[i].virtual_size : sh[i].raw_size;
        if (!span) continue;
        uint64_t va = (uint64_t)base + sh[i].virtual_address;
        if (va + span > (uint64_t)base + info->image_size ||
            !wow_range(sh[i].raw_offset, sh[i].raw_size, fsz)) return -2;
        uint64_t flags = PTE_U;
        if (sh[i].characteristics & WOW64_IMAGE_SCN_MEM_WRITE) flags |= PTE_W;
        if (!(sh[i].characteristics & WOW64_IMAGE_SCN_MEM_EXECUTE)) flags |= PTE_NX;
        if (wow_map_pages(cr3, va, span, flags)) return -4;
        if (sh[i].raw_size && wow_write_user(cr3, va, img + sh[i].raw_offset, sh[i].raw_size)) return -4;
    }
    if (wow_apply_relocs(cr3, img, fsz, info, base)) return -2;
    *base_out = base;
    return 0;
}

/* Per-process loader state; all DLL bytes are retained until import resolution completes. */
static uint8_t wow_dll_files[WOW_DLL_MAX][WOW_DLL_BYTES];
static struct { char name[64]; uint32_t base, size, entry; uint8_t state; } wow_dlls[WOW_DLL_MAX];
static int wow_dll_count;
static uint64_t wow_cr3;

static uint32_t wow_load_dll(const char *name, int depth);
static uint32_t wow_export(uint32_t base, const char *name, uint16_t ordinal, int by_ordinal, int depth);

static int wow_resolve_imports(uint32_t image_base, const uint8_t *img, uint64_t fsz,
                               const wow64_image_info_t *info, int depth) {
    if (!info->import_rva || !info->import_size) return 0;
    uint32_t off;
    if (wow_rva_file(img, fsz, info->import_rva, &off)) return -1;
    uint64_t end = (uint64_t)off + info->import_size;
    if (end > fsz) return -1;
    while ((uint64_t)off + sizeof(wow_import_t) <= end) {
        wow_import_t d; memcpy(&d, img + off, sizeof d);
        if (!d.name && !d.first_thunk) return 0;
        char dll[64];
        if (wow_string_file(img, fsz, d.name, dll, sizeof dll)) return -1;
        uint32_t dll_base = wow_load_dll(dll, depth + 1);
        if (!dll_base) return -1;
        uint32_t thunk_rva = d.characteristics ? d.characteristics : d.first_thunk;
        for (uint32_t i = 0; i < 65536; i++) {
            uint32_t thunk_off;
            if (wow_rva_file(img, fsz, thunk_rva + i * 4, &thunk_off)) return -1;
            uint32_t t; memcpy(&t, img + thunk_off, 4);
            if (!t) break;
            uint32_t addr;
            if (t & WOW_IMPORT_ORDINAL) addr = wow_export(dll_base, 0, (uint16_t)t, 1, depth + 1);
            else {
                uint32_t name_rva = t + 2, no;
                if (wow_rva_file(img, fsz, name_rva, &no)) return -1;
                char fn[128]; uint32_t j=0;
                while (j<sizeof fn-1 && (uint64_t)no+ j<fsz && img[no+j]) { fn[j]=(char)img[no+j]; j++; }
                if (!j || j == sizeof fn-1 || (uint64_t)no+j>=fsz) return -1;
                fn[j]=0; addr = wow_export(dll_base, fn, 0, 0, depth + 1);
            }
            if (!addr || wow_write_user(wow_cr3, (uint64_t)image_base + d.first_thunk + i*4, &addr, 4)) return -1;
            if (i == 65535) return -1;
        }
        off += sizeof d;
    }
    return -1;
}

static uint32_t wow_load_dll(const char *name, int depth) {
    if (depth > 8 || wow_dll_count >= WOW_DLL_MAX) return 0;
    for (int i=0;i<wow_dll_count;i++) if (wow_name_eq(wow_dlls[i].name,name)) return wow_dlls[i].base;
    int slot = wow_dll_count++;
    size_t n = strlen(name); if (!n || n >= sizeof wow_dlls[slot].name) return 0;
    memcpy(wow_dlls[slot].name,name,n+1);
    char path[128] = "/Windows/SysWOW64/";
    size_t p = strlen(path); if (p+n >= sizeof path) return 0;
    memcpy(path+p,name,n+1);
    long long fsz = vfs_read_all(path,wow_dll_files[slot],WOW_DLL_BYTES);
    if (fsz < 0) return 0;
    wow64_image_info_t info;
    if (Wow64InspectImage(wow_dll_files[slot],(uint64_t)fsz,&info)!=WOW64_IMAGE_PE32 ||
        !(info.characteristics & WOW_IMAGE_DLL)) return 0;
    uint32_t base;
    if (wow_map_raw(wow_cr3,wow_dll_files[slot],(uint64_t)fsz,&info,&base)) return 0;
    wow_dlls[slot].base=base; wow_dlls[slot].size=info.image_size;
    wow_dlls[slot].entry=base+info.entry_rva; wow_dlls[slot].state=1;
    if (wow_resolve_imports(base,wow_dll_files[slot],(uint64_t)fsz,&info,depth)) return 0;
    wow_dlls[slot].state=2;
    return base;
}

static uint32_t wow_export(uint32_t base, const char *name, uint16_t ordinal, int by_ordinal, int depth) {
    if (depth > 8) return 0;
    wow64_image_info_t *unused = 0; (void)unused;
    uint32_t lfanew, sig;
    if (wow_read_user(wow_cr3,base+0x3c,&lfanew,4) || lfanew>0x1000 ||
        wow_read_user(wow_cr3,base+lfanew,&sig,4) || sig!=WOW64_IMAGE_NT_SIGNATURE) return 0;
    wow64_file_header_t fh; wow64_optional_header_t oh;
    if (wow_read_user(wow_cr3,base+lfanew+4,&fh,sizeof fh) ||
        wow_read_user(wow_cr3,base+lfanew+4+sizeof fh,&oh,sizeof oh)) return 0;
    if (oh.directory_count<=WOW_DIR_EXPORT || !oh.directories[WOW_DIR_EXPORT].rva) return 0;
    uint32_t er=oh.directories[WOW_DIR_EXPORT].rva, es=oh.directories[WOW_DIR_EXPORT].size;
    wow_export_dir_t ex;
    if (wow_read_user(wow_cr3,(uint64_t)base+er,&ex,sizeof ex)) return 0;
    uint32_t idx=0;
    if (by_ordinal) { if (ordinal<ex.base || (uint32_t)(ordinal-ex.base)>=ex.nfunc) return 0; idx=ordinal-ex.base; }
    else {
        int found=0;
        for(uint32_t i=0;i<ex.nname && i<65536;i++) {
            uint32_t nr; uint16_t oi; char candidate[128];
            if(wow_read_user(wow_cr3,(uint64_t)base+ex.names+i*4,&nr,4) ||
               wow_read_user(wow_cr3,(uint64_t)base+ex.ords+i*2,&oi,2)) return 0;
            uint32_t j=0; for(;j<sizeof candidate-1;j++){ if(wow_read_user(wow_cr3,(uint64_t)base+nr+j,&candidate[j],1))return 0; if(!candidate[j])break; }
            if(j==sizeof candidate-1)return 0;
            if(!strcmp(candidate,name)){idx=oi;found=1;break;}
        }
        if(!found || idx>=ex.nfunc)return 0;
    }
    uint32_t frva;
    if(wow_read_user(wow_cr3,(uint64_t)base+ex.funcs+idx*4,&frva,4)||!frva)return 0;
    if(frva>=er && frva-er<es) {
        char forward[128]; uint32_t j=0;
        for(;j<sizeof forward-1;j++){if(wow_read_user(wow_cr3,(uint64_t)base+frva+j,&forward[j],1))return 0;if(!forward[j])break;}
        if(j==sizeof forward-1)return 0; forward[j]=0;
        char *dot=0; for(char *p=forward;*p;p++)if(*p=='.')dot=p;
        if(!dot)return 0; *dot++=0;
        size_t l=strlen(forward); if(l+5<sizeof forward){memcpy(forward+l,".dll",5);}
        uint32_t fbase=wow_load_dll(forward,depth+1); if(!fbase)return 0;
        if(*dot=='#'){uint32_t o=0;for(dot++;*dot>='0'&&*dot<='9';dot++)o=o*10+(*dot-'0');return wow_export(fbase,0,(uint16_t)o,1,depth+1);}
        return wow_export(fbase,dot,0,0,depth+1);
    }
    return base+frva;
}

int Wow64MapImage(uint64_t cr3, const void *image, uint64_t file_size,
                  const wow64_image_info_t *info, uint64_t *entry) {
    if (!image || !info || !entry || !cr3 || (info->characteristics & WOW_IMAGE_DLL)) return -2;
    wow_dll_count=0; wow_cr3=cr3;
    uint32_t base;
    int rc=wow_map_raw(cr3,image,file_size,info,&base);
    if(rc)return rc;
    if(wow_resolve_imports(base,image,file_size,info,0)) return -5;
    *entry=(uint64_t)base+info->entry_rva;
    return 0;
}

/* Build minimal x86 PEB/TEB and RTL_USER_PROCESS_PARAMETERS-compatible blocks.
 * These are intentionally minimal, not a complete Windows loader environment. */
int Wow64LoadProcess(uint64_t cr3, const void *image, uint64_t file_size,
                     const wow64_image_info_t *info, uint64_t *entry,
                     uint64_t *peb_out, uint64_t *teb_out) {
    int rc=Wow64MapImage(cr3,image,file_size,info,entry);
    if(rc)return rc;
    uint32_t peb=0x7FFE0000u, teb=0x7FFD0000u;
    if(!wow_base_free(cr3,peb,0x10000) || !wow_base_free(cr3,teb,0x10000)) return -4;
    if(wow_map_pages(cr3,peb,0x1000,PTE_U|PTE_W|PTE_NX) ||
       wow_map_pages(cr3,teb,0x1000,PTE_U|PTE_W|PTE_NX)) return -4;
    wow_peb_min_t p; memset(&p,0,sizeof p); p.image_base=(uint32_t)(*entry-info->entry_rva); p.image_size=info->image_size;
    wow_teb_min_t t; memset(&t,0,sizeof t); t.self=teb; t.process_environment_block=peb;
    if(wow_write_user(cr3,peb,&p,sizeof p)||wow_write_user(cr3,teb,&t,sizeof t))return -4;
    *peb_out=peb; *teb_out=teb;
    return 0;
}
