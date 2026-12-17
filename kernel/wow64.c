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
typedef struct { uint32_t start, end, index, callbacks, zero_fill, characteristics; } wow_tls_directory_t;
typedef struct { uint16_t hint; char name[1]; } wow_import_name_t;
typedef struct { uint16_t length, max_length; uint32_t buffer; } wow_unicode_t;
typedef struct {
    uint8_t flags[4];
    uint32_t mutant, image_base, ldr, process_parameters, subsystem_data, process_heap;
    uint8_t pad[0x100 - 0x1C];
} wow_peb_min_t;
typedef struct {
    uint32_t exception_list, stack_base, stack_limit, subsystem_tib;
    uint32_t fiber_data, arbitrary_user, self, environment;
    uint32_t client_unique, client_pid, rpc_handle, tls_pointer, process_environment_block;
    uint8_t pad[0x100 - 0x34];
} wow_teb_min_t;
typedef struct { uint32_t flink, blink; } wow_list_t;
typedef struct {
    uint32_t length; uint8_t initialized, pad[3]; uint32_t ss_handle;
    wow_list_t load_order, memory_order, init_order;
} wow_ldr_data_t;
typedef struct {
    wow_list_t load_order, memory_order, init_order;
    uint32_t dll_base, entry_point, image_size;
    wow_unicode_t full_name, base_name;
    uint8_t pad[0x80 - 52];
} wow_ldr_entry_t;
typedef struct {
    uint32_t maximum_length, length, flags, debug_flags;
    uint32_t console_handle, console_flags, stdin_handle, stdout_handle, stderr_handle;
    wow_unicode_t current_directory; uint32_t current_directory_handle;
    wow_unicode_t dll_path, image_path, command_line;
    uint32_t environment;
    uint32_t starting_x, starting_y, count_x, count_y, count_chars_x, count_chars_y;
    uint32_t fill_attribute, window_flags, show_window;
} wow_process_parameters_t;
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
        if (oh.directory_count > 9) { info->tls_rva = oh.directories[9].rva; info->tls_size = oh.directories[9].size; }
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
static struct { char name[64]; uint32_t base, size, entry, tls_rva, tls_size; uint64_t file_size; uint8_t state; } wow_dlls[WOW_DLL_MAX];
#define WOW_TLS_CALLBACK_MAX 32u
static uint32_t wow_tls_callbacks[WOW_DLL_MAX + 1][WOW_TLS_CALLBACK_MAX];
static uint32_t wow_tls_callback_count[WOW_DLL_MAX + 1];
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
        if (!d.name || !d.first_thunk || d.name >= info->image_size ||
            d.first_thunk >= info->image_size) return -1;
        char dll[64];
        if (wow_string_file(img, fsz, d.name, dll, sizeof dll)) return -1;
        uint32_t dll_base = wow_load_dll(dll, depth + 1);
        if (!dll_base) return -1;
        uint32_t thunk_rva = d.characteristics ? d.characteristics : d.first_thunk;
        if (thunk_rva >= info->image_size) return -1;
        for (uint32_t i = 0; i < 65536; i++) {
            uint32_t thunk_off;
            if ((uint64_t)thunk_rva + (uint64_t)i*4 + 4 > info->image_size ||
                (uint64_t)d.first_thunk + (uint64_t)i*4 + 4 > info->image_size ||
                wow_rva_file(img, fsz, thunk_rva + i * 4, &thunk_off)) return -1;
            uint32_t t; memcpy(&t, img + thunk_off, 4);
            if (!t) break;
            uint32_t addr;
            char fn[128] = {0};
            if (t & WOW_IMPORT_ORDINAL) {
                addr = wow_export(dll_base, 0, (uint16_t)t, 1, depth + 1);
                if (addr) DbgPrint("WOW64 IMPORT: %s!#%u -> %08x\n",dll,(unsigned)(t&0xFFFFu),addr);
            } else {
                uint32_t name_rva = t + 2, no;
                if ((uint64_t)t + 3 > info->image_size ||
                    wow_rva_file(img, fsz, name_rva, &no)) return -1;
                uint32_t j=0;
                while (j<sizeof fn-1 && (uint64_t)no+ j<fsz && img[no+j]) { fn[j]=(char)img[no+j]; j++; }
                if (!j || j == sizeof fn-1 || (uint64_t)no+j>=fsz) return -1;
                fn[j]=0; addr = wow_export(dll_base, fn, 0, 0, depth + 1);
                if (addr) DbgPrint("WOW64 IMPORT: %s!%s -> %08x\n",dll,fn,addr);
            }
            if (!addr) {
                if (t & WOW_IMPORT_ORDINAL)
                    DbgPrint("SysWOW64: unresolved x86 import %s!ordinal %u (thunk=%08x lookup_rva=%08x index=%u)\n",
                             dll,(unsigned)(t & 0xFFFFu),t,thunk_rva+i*4,i);
                else
                    DbgPrint("SysWOW64: unresolved x86 import %s!%s (thunk=%08x name_rva=%08x lookup_rva=%08x index=%u)\n",
                             dll,fn,t,t+2,thunk_rva+i*4,i);
                return -1;
            }
            if ((uint64_t)d.first_thunk + (uint64_t)i*4 + 4 > info->image_size ||
                wow_write_user(wow_cr3, (uint64_t)image_base + d.first_thunk + i*4, &addr, 4)) return -1;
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
    if (fsz < 0) { DbgPrint("SysWOW64: missing or oversized DLL %s\n",path); return 0; }
    wow64_image_info_t info;
    if (Wow64InspectImage(wow_dll_files[slot],(uint64_t)fsz,&info)!=WOW64_IMAGE_PE32 ||
        !(info.characteristics & WOW_IMAGE_DLL)) return 0;
    uint32_t base;
    if (wow_map_raw(wow_cr3,wow_dll_files[slot],(uint64_t)fsz,&info,&base)) return 0;
    wow_dlls[slot].base=base; wow_dlls[slot].size=info.image_size;
    wow_dlls[slot].entry=base+info.entry_rva; wow_dlls[slot].tls_rva=info.tls_rva;
    wow_dlls[slot].tls_size=info.tls_size; wow_dlls[slot].file_size=(uint64_t)fsz; wow_dlls[slot].state=1;
    DbgPrint("WOW64 DLL: %s base=%08x size=%08x entry=%08x TLS=%08x/%08x file=%u\n",
             name,base,info.image_size,base+info.entry_rva,info.tls_rva,info.tls_size,(unsigned)fsz);
    if (wow_resolve_imports(base,wow_dll_files[slot],(uint64_t)fsz,&info,depth)) return 0;
    wow_dlls[slot].state=2;
    return base;
}

static uint32_t wow_loaded_image_size(uint32_t base) {
    for(int i=0;i<wow_dll_count;i++) if(wow_dlls[i].base==base) return wow_dlls[i].size;
    return 0;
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
    uint32_t image_size=wow_loaded_image_size(base);
    uint32_t er=oh.directories[WOW_DIR_EXPORT].rva, es=oh.directories[WOW_DIR_EXPORT].size;
    if(!image_size || (uint64_t)er+es>image_size) return 0;
    wow_export_dir_t ex;
    if (wow_read_user(wow_cr3,(uint64_t)base+er,&ex,sizeof ex) ||
        ex.nfunc>65536 || ex.nname>65536 ||
        (uint64_t)ex.funcs+(uint64_t)ex.nfunc*4>image_size ||
        (uint64_t)ex.names+(uint64_t)ex.nname*4>image_size ||
        (uint64_t)ex.ords+(uint64_t)ex.nname*2>image_size) return 0;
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
    if(frva>=image_size) return 0;
    if(frva>=er && frva-er<es) {
        char forward[128]; uint32_t j=0; int terminated=0;
        for(;j<sizeof forward-1 && (uint64_t)frva+j<image_size;j++){
            if(wow_read_user(wow_cr3,(uint64_t)base+frva+j,&forward[j],1))return 0;
            if(!forward[j]){terminated=1;break;}
        }
        if(!terminated)return 0;
        char *dot=0; for(char *p=forward;*p;p++)if(*p=='.')dot=p;
        if(!dot)return 0; *dot++=0;
        size_t l=strlen(forward);
        int has_dll = l>=4 && forward[l-4]=='.' &&
            (forward[l-3]=='d'||forward[l-3]=='D') &&
            (forward[l-2]=='l'||forward[l-2]=='L') &&
            (forward[l-1]=='l'||forward[l-1]=='L');
        if(!has_dll){if(l+5>=sizeof forward)return 0;memcpy(forward+l,".dll",5);}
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
    /* Every Windows process has an ntdll layer; this minimal I386 runtime
       supplies the PEB/TEB and core NT and RTL entrypoints used by the loader. */
    if(!wow_load_dll("ntdll.dll",0)) { DbgPrint("SysWOW64: required x86 ntdll.dll could not be loaded\n"); return -5; }
    uint32_t base;
    int rc=wow_map_raw(cr3,image,file_size,info,&base);
    if(rc)return rc;
    if(wow_resolve_imports(base,image,file_size,info,0)) { DbgPrint("SysWOW64: PE32 static import resolution failed\n"); return -5; }
    *entry=(uint64_t)base+info->entry_rva;
    return 0;
}

/* Build minimal x86 PEB/TEB and RTL_USER_PROCESS_PARAMETERS-compatible blocks.
 * These are intentionally minimal, not a complete Windows loader environment. */
static uint32_t wow_ascii_to_utf16(uint32_t dst, const char *s, uint32_t max_chars) {
    uint32_t n=0;
    while(s && s[n] && n+1<max_chars){uint16_t ch=(uint8_t)s[n];if(wow_write_user(wow_cr3,dst+n*2,&ch,2))return 0;n++;}
    uint16_t z=0; if(wow_write_user(wow_cr3,dst+n*2,&z,2))return 0;
    return n;
}
static void wow_link_lists(uint32_t base, uint32_t count, uint32_t offset, uint32_t head) {
    uint32_t first = count ? base + offset : head;
    uint32_t last = count ? base + (count-1)*sizeof(wow_ldr_entry_t) + offset : head;
    wow_list_t h={first,last}; wow_write_user(wow_cr3,head,&h,sizeof h);
    for(uint32_t i=0;i<count;i++){
        uint32_t node=base+i*sizeof(wow_ldr_entry_t)+offset;
        wow_list_t l={i+1<count?node+sizeof(wow_ldr_entry_t):head,
                      i?node-sizeof(wow_ldr_entry_t):head};
        wow_write_user(wow_cr3,node,&l,sizeof l);
    }
}
#define WOW_TLS_VECTOR 0x7FF70000u
#define WOW_TLS_SLOTS 64u
#define WOW_TLS_BLOCK_MAX (1u << 20)
#define WOW_TLS_ALLOC_BASE 0x70000000u
#define WOW_TLS_ALLOC_LIMIT 0x78000000u
#define WOW_TLS_ALLOC_STRIDE 0x00100000u
static uint32_t wow_tls_next_index;
static uint32_t wow_tls_next_base;
static uint32_t wow_tls_template[WOW_TLS_SLOTS];
static uint32_t wow_tls_sizes[WOW_TLS_SLOTS];

/* Keep static TLS away from the process heap: proc_spawn initializes brk at
   0x10000000, so allocating TLS there lets the first sbrk overwrite it. */
static uint32_t wow_tls_choose_base(uint64_t cr3, uint32_t size) {
    uint32_t base = wow_tls_next_base;
    while (base && (uint64_t)base + size < WOW_TLS_ALLOC_LIMIT) {
        if (wow_base_free(cr3, base, size)) {
            wow_tls_next_base = base + WOW_TLS_ALLOC_STRIDE;
            return base;
        }
        if (base > WOW_TLS_ALLOC_LIMIT - WOW_TLS_ALLOC_STRIDE) break;
        base += WOW_TLS_ALLOC_STRIDE;
    }
    return 0;
}

static int wow_tls_copy(uint64_t cr3, uint32_t dst, uint32_t src, uint32_t size) {
    uint8_t tmp[256];
    while (size) {
        uint32_t n = size > sizeof tmp ? sizeof tmp : size;
        if (wow_read_user(cr3, src, tmp, n) || wow_write_user(cr3, dst, tmp, n)) return -1;
        src += n; dst += n; size -= n;
    }
    return 0;
}

/* Materialize one module's PE32 static TLS template and publish its TLS index. */
static int wow_tls_add(uint64_t cr3, uint32_t image_base, uint32_t image_size,
                       uint32_t tls_rva, uint32_t tls_size, uint32_t module_slot) {
    if (!tls_rva || !tls_size) return 0;
    if (module_slot > WOW_DLL_MAX) return -1;
    if (tls_size < sizeof(wow_tls_directory_t) || wow_tls_next_index >= WOW_TLS_SLOTS) return -1;
    wow_tls_directory_t td;
    if (wow_read_user(cr3, (uint64_t)image_base + tls_rva, &td, sizeof td)) return -1;
    if ((td.start == 0) != (td.end == 0) ||
        (td.start && (td.start < image_base || td.end < td.start ||
         (uint64_t)td.end > (uint64_t)image_base + image_size)) ||
        !td.index || td.index < image_base ||
        (uint64_t)td.index + sizeof(uint32_t) > (uint64_t)image_base + image_size)
        return -1;
    /* AddressOfCallbacks is a VA in the mapped PE32 image. Capture the
       terminated callback list now; it will run from a user-mode thunk only
       after the TEB and process environment have been installed. */
    wow_tls_callback_count[module_slot] = 0;
    if (td.callbacks) {
        if (td.callbacks < image_base ||
            (uint64_t)td.callbacks + 4 > (uint64_t)image_base + image_size) return -1;
        int terminated = 0;
        for (uint32_t i = 0; i < WOW_TLS_CALLBACK_MAX; i++) {
            uint32_t callback;
            uint64_t slot_va = (uint64_t)td.callbacks + (uint64_t)i * 4;
            if (slot_va + 4 > (uint64_t)image_base + image_size ||
                wow_read_user(cr3, slot_va, &callback, sizeof callback)) return -1;
            if (!callback) { terminated = 1; break; }
            if (callback < image_base || callback >= (uint64_t)image_base + image_size)
                return -1;
            wow_tls_callbacks[module_slot][wow_tls_callback_count[module_slot]++] = callback;
        }
        if (!terminated) return -1;
    }
    uint32_t raw_size = td.end - td.start;
    uint64_t total64 = (uint64_t)raw_size + td.zero_fill;
    if (total64 > WOW_TLS_BLOCK_MAX) return -1;
    uint32_t total = total64 ? (uint32_t)total64 : 1;
    uint32_t alloc_size = (total + 4095u) & ~4095u;
    uint32_t block = wow_tls_choose_base(cr3, alloc_size);
    if (!block) return -1;
    if (wow_map_pages(cr3, block, alloc_size, PTE_U | PTE_W | PTE_NX)) {
        for (uint32_t off = 0; off < alloc_size; off += WOW_PAGE)
            if (vmm_virt_to_phys(cr3, block + off)) vmm_unmap(cr3, block + off);
        return -1;
    }
    if (raw_size && wow_tls_copy(cr3, block, td.start, raw_size)) {
        for (uint32_t off = 0; off < alloc_size; off += WOW_PAGE) vmm_unmap(cr3, block + off);
        return -1;
    }
    /* Preserve an immutable TLS template: later thread creation must not copy
       the main thread's already-mutated thread-local variables. */
    uint32_t template_block = wow_tls_choose_base(cr3, alloc_size);
    if (!template_block) {
        for (uint32_t off = 0; off < alloc_size; off += WOW_PAGE) vmm_unmap(cr3, block + off);
        return -1;
    }
    if (wow_map_pages(cr3, template_block, alloc_size, PTE_U | PTE_W | PTE_NX) ||
        wow_tls_copy(cr3, template_block, block, alloc_size)) {
        for (uint32_t off = 0; off < alloc_size; off += WOW_PAGE) {
            if (vmm_virt_to_phys(cr3, template_block + off)) vmm_unmap(cr3, template_block + off);
            if (vmm_virt_to_phys(cr3, block + off)) vmm_unmap(cr3, block + off);
        }
        return -1;
    }
    uint32_t src0 = 0, src1 = 0, dst0 = 0, dst1 = 0;
    if (raw_size >= 8) {
        if (wow_read_user(cr3, td.start, &src0, 4) ||
            wow_read_user(cr3, td.start + 4, &src1, 4) ||
            wow_read_user(cr3, block, &dst0, 4) ||
            wow_read_user(cr3, block + 4, &dst1, 4)) return -1;
        DbgPrint("WOWTLS COPY src=%08x:%08x dst=%08x:%08x raw=%u start=%08x block=%08x\n",
                 src1, src0, dst1, dst0, raw_size, td.start, block);
    }
    uint32_t index = wow_tls_next_index++;
    wow_tls_template[index] = template_block;
    wow_tls_sizes[index] = alloc_size;
    if (wow_write_user(cr3, td.index, &index, sizeof index) ||
        wow_write_user(cr3, WOW_TLS_VECTOR + index * 4u, &block, sizeof block)) return -1;
    return 0;
}

static int wow_tls_initialize(uint64_t cr3, uint32_t exe_base, uint32_t exe_size,
                              const wow64_image_info_t *exe_info) {
    wow_tls_next_index = 0;
    wow_tls_next_base = WOW_TLS_ALLOC_BASE;
    memset(wow_tls_template, 0, sizeof wow_tls_template);
    memset(wow_tls_sizes, 0, sizeof wow_tls_sizes);
    memset(wow_tls_callbacks, 0, sizeof wow_tls_callbacks);
    memset(wow_tls_callback_count, 0, sizeof wow_tls_callback_count);
    if (!wow_base_free(cr3, WOW_TLS_VECTOR, WOW_PAGE) ||
        wow_map_pages(cr3, WOW_TLS_VECTOR, WOW_PAGE, PTE_U | PTE_W | PTE_NX)) return -1;
    if (wow_tls_add(cr3, exe_base, exe_size, exe_info->tls_rva, exe_info->tls_size, 0)) return -1;
    for (int i = 0; i < wow_dll_count; i++)
        if (wow_tls_add(cr3, wow_dlls[i].base, wow_dlls[i].size,
                        wow_dlls[i].tls_rva, wow_dlls[i].tls_size, (uint32_t)i + 1)) return -1;
    return 0;
}
/* Build a tiny PE32 startup thunk. TLS callbacks use the x86 stdcall ABI:
   (DllHandle, DLL_PROCESS_ATTACH, Reserved). The thunk runs in user mode,
   after first_entry has installed the process's FS/TEB base. */
static int wow_tls_build_startup(uint64_t cr3, uint32_t exe_base, uint32_t real_entry,
                                 uint32_t *startup_entry) {
    uint8_t code[WOW_PAGE];
    uint32_t n = 0;
    uint32_t callbacks = 0;
    for (uint32_t i = 0; i <= (uint32_t)wow_dll_count; i++)
        callbacks += wow_tls_callback_count[i];
    if (!callbacks) { *startup_entry = real_entry; return 0; }
    if (!wow_base_free(cr3, 0x7FFA0000u, WOW_PAGE) ||
        wow_map_pages(cr3, 0x7FFA0000u, WOW_PAGE, PTE_U | PTE_W)) return -1;

    /* ntdll is loaded first. For the remaining DLLs, reverse discovery order
       so dependencies are initialized before the DLLs that import them. */
    for (uint32_t pass = 0; pass <= (uint32_t)wow_dll_count; pass++) {
        uint32_t slot;
        if (pass == 0) slot = 1; /* ntdll.dll */
        else if (pass < (uint32_t)wow_dll_count) slot = (uint32_t)wow_dll_count - pass + 1;
        else slot = 0; /* executable callbacks run after DLL callbacks */
        if (slot > (uint32_t)wow_dll_count) continue;
        uint32_t module_base = slot ? wow_dlls[slot - 1].base : exe_base;
        for (uint32_t j = 0; j < wow_tls_callback_count[slot]; j++) {
            uint32_t cb = wow_tls_callbacks[slot][j];
            if (n + 16 > sizeof code) return -1;
            code[n++] = 0x6A; code[n++] = 0x00;       /* push Reserved = NULL */
            code[n++] = 0x6A; code[n++] = 0x01;       /* push DLL_PROCESS_ATTACH */
            code[n++] = 0x68; memcpy(code + n, &module_base, 4); n += 4;
            code[n++] = 0xB8; memcpy(code + n, &cb, 4); n += 4;
            code[n++] = 0xFF; code[n++] = 0xD0;       /* call eax; stdcall pops args */
        }
    }
    if (n + 7 > sizeof code) return -1;
    code[n++] = 0xB8; memcpy(code + n, &real_entry, 4); n += 4;
    code[n++] = 0xFF; code[n++] = 0xE0;               /* jmp eax */
    if (wow_write_user(cr3, 0x7FFA0000u, code, n)) return -1;
    *startup_entry = 0x7FFA0000u;
    return 0;
}

int Wow64LoadProcess(uint64_t cr3, const void *image, uint64_t file_size,
                     const wow64_image_info_t *info, uint64_t *entry,
                     const char *image_path, const char *command_line,
                     uint64_t *peb_out, uint64_t *teb_out) {
    int rc=Wow64MapImage(cr3,image,file_size,info,entry);
    if(rc)return rc;
    uint32_t exe_base=(uint32_t)(*entry-info->entry_rva);
    if(wow_tls_initialize(cr3,exe_base,info->image_size,info)) { DbgPrint("SysWOW64: PE32 TLS initialization failed\n"); return -4; }
    uint32_t peb=0x7FFE0000u, teb=0x7FFD0000u, params=0x7FFC0000u;
    uint32_t strings=0x7FFB0000u, ldr=0x7FF90000u, entries=0x7FF91000u, heap=0x7FF80000u;
    if(!wow_base_free(cr3,peb,0x1000)||!wow_base_free(cr3,teb,0x2000)||
       !wow_base_free(cr3,params,0x1000)||!wow_base_free(cr3,strings,0x8000)||
       !wow_base_free(cr3,ldr,0x1000)||!wow_base_free(cr3,entries,0x1000)||
       !wow_base_free(cr3,heap,0x10000)) return -4;
    if(wow_map_pages(cr3,peb,0x1000,PTE_U|PTE_W|PTE_NX)||
       wow_map_pages(cr3,teb,0x2000,PTE_U|PTE_W|PTE_NX)||
       wow_map_pages(cr3,params,0x1000,PTE_U|PTE_W|PTE_NX)||
       wow_map_pages(cr3,strings,0x8000,PTE_U|PTE_W|PTE_NX)||
       wow_map_pages(cr3,ldr,0x1000,PTE_U|PTE_W|PTE_NX)||
       wow_map_pages(cr3,entries,0x1000,PTE_U|PTE_W|PTE_NX)||
       wow_map_pages(cr3,heap,0x10000,PTE_U|PTE_W|PTE_NX)) return -4;

    wow_peb_min_t p; memset(&p,0,sizeof p);
    p.image_base=(uint32_t)(*entry-info->entry_rva); p.ldr=ldr;
    p.process_parameters=params; p.process_heap=heap;
    wow_teb_min_t t; memset(&t,0,sizeof t);
    t.exception_list=0xFFFFFFFFu; /* NT_TIB.ExceptionList: end of the x86 SEH chain */
    t.stack_base=(uint32_t)USER_STACK_TOP;
    t.stack_limit=(uint32_t)(USER_STACK_TOP-USER_STACK_PAGES*WOW_PAGE);
    t.self=teb; t.tls_pointer=WOW_TLS_VECTOR; t.process_environment_block=peb;

    wow_process_parameters_t pp; memset(&pp,0,sizeof pp);
    pp.maximum_length=sizeof pp; pp.length=sizeof pp;
    pp.stdin_handle=3; pp.stdout_handle=7; pp.stderr_handle=11;
    uint32_t image_string=strings, cmd_string=strings+0x800;
    uint32_t cwd_string=strings+0x1000, dllpath_string=strings+0x1400;
    uint32_t image_chars=wow_ascii_to_utf16(image_string,image_path,512);
    uint32_t cmd_chars=wow_ascii_to_utf16(cmd_string,command_line,1024);
    uint32_t cwd_chars=wow_ascii_to_utf16(cwd_string,"C:\\Windows\\System32",256);
    uint32_t dll_chars=wow_ascii_to_utf16(dllpath_string,"C:\\Windows\\SysWOW64",256);
    if(!image_chars||!cmd_chars||!cwd_chars||!dll_chars)return -4;
    pp.current_directory.length=(uint16_t)(cwd_chars*2); pp.current_directory.max_length=(uint16_t)((cwd_chars+1)*2); pp.current_directory.buffer=cwd_string;
    pp.dll_path.length=(uint16_t)(dll_chars*2); pp.dll_path.max_length=(uint16_t)((dll_chars+1)*2); pp.dll_path.buffer=dllpath_string;
    pp.image_path.length=(uint16_t)(image_chars*2); pp.image_path.max_length=(uint16_t)((image_chars+1)*2); pp.image_path.buffer=image_string;
    pp.command_line.length=(uint16_t)(cmd_chars*2); pp.command_line.max_length=(uint16_t)((cmd_chars+1)*2); pp.command_line.buffer=cmd_string;
    pp.environment=strings+0x7000; /* empty double-NUL environment */
    uint32_t env[2]={0,0}; if(wow_write_user(cr3,pp.environment,env,sizeof env))return -4;

    /* PEB loader lists expose the EXE and every recursively mapped x86 DLL. */
    wow_ldr_data_t ld; memset(&ld,0,sizeof ld); ld.length=sizeof ld; ld.initialized=1;
    uint32_t modules=1+(uint32_t)wow_dll_count;
    if(modules>WOW_DLL_MAX+1) return -4;
    uint32_t name_cursor=strings+0x2000;
    const char *exe_name=image_path?image_path:"C:\\Windows\\System32\\program.exe";
    for(uint32_t i=0;i<modules;i++){
        wow_ldr_entry_t e; memset(&e,0,sizeof e);
        uint32_t base, ep, size; const char *modname;
        if(i==0){base=p.image_base;ep=(uint32_t)*entry;size=info->image_size;modname=exe_name;}
        else {base=wow_dlls[i-1].base;ep=wow_dlls[i-1].entry;size=wow_dlls[i-1].size;modname=wow_dlls[i-1].name;}
        e.dll_base=base; e.entry_point=ep; e.image_size=size;
        uint32_t full_chars=wow_ascii_to_utf16(name_cursor,modname,256);
        if(!full_chars)return -4;
        e.full_name.length=(uint16_t)(full_chars*2); e.full_name.max_length=(uint16_t)((full_chars+1)*2); e.full_name.buffer=name_cursor;
        name_cursor+=(full_chars+1)*2;
        const char *bn=modname; for(const char *q=modname;*q;q++)if(*q=='/'||*q=='\\')bn=q+1;
        uint32_t base_chars=wow_ascii_to_utf16(name_cursor,bn,128);
        if(!base_chars)return -4;
        e.base_name.length=(uint16_t)(base_chars*2); e.base_name.max_length=(uint16_t)((base_chars+1)*2); e.base_name.buffer=name_cursor;
        name_cursor+=(base_chars+1)*2;
        if(wow_write_user(cr3,entries+i*sizeof e,&e,sizeof e))return -4;
    }
    wow_link_lists(entries,modules,0,ldr+0x0C);
    wow_link_lists(entries,modules,8,ldr+0x14);
    wow_link_lists(entries,modules,16,ldr+0x1C);
    ld.load_order.flink=entries; ld.load_order.blink=entries+(modules-1)*sizeof(wow_ldr_entry_t);
    ld.memory_order=ld.load_order; ld.init_order=ld.load_order;
    if(wow_write_user(cr3,ldr,&ld,sizeof ld)||
       wow_write_user(cr3,peb,&p,sizeof p)||
       wow_write_user(cr3,teb,&t,sizeof t)||
       wow_write_user(cr3,params,&pp,sizeof pp))return -4;
    *peb_out=peb; *teb_out=teb;
    uint32_t startup_entry;
    if (wow_tls_build_startup(cr3, exe_base, (uint32_t)*entry, &startup_entry)) {
        DbgPrint("SysWOW64: TLS callback startup thunk creation failed\n");
        return -4;
    }
    *entry = startup_entry;
    return 0;
}

int Wow64StaticModule(int index, const char **name, uint32_t *base, uint32_t *size, uint32_t *entry) {
    if (index < 0 || index >= wow_dll_count || wow_dlls[index].state != 2) return 0;
    *name = wow_dlls[index].name; *base = wow_dlls[index].base; *size = wow_dlls[index].size; *entry = wow_dlls[index].entry;
    return 1;
}

/* Dynamic DLL static TLS: retain an immutable template and publish independent
   blocks to the process's primary thread and all extant WOW64 threads. */
static uint32_t wow_tls_dynamic_base(uint64_t cr3, uint32_t size) {
    for (uint32_t p = WOW_TLS_ALLOC_BASE; (uint64_t)p + size < WOW_TLS_ALLOC_LIMIT; p += WOW_TLS_ALLOC_STRIDE)
        if (wow_base_free(cr3, p, size)) return p;
    return 0;
}
int Wow64RegisterDynamicTls(proc_t *process, uint32_t image_base, uint32_t image_size,
                            uint32_t tls_rva, uint32_t tls_size) {
    if (!process || !process->wow64 || !tls_rva || !tls_size) return 0;
    if (process->wow_tls_count >= WOW_TLS_SLOTS || tls_size < sizeof(wow_tls_directory_t)) return -1;
    uint64_t cr3 = process->cr3;
    wow_tls_directory_t td;
    if (wow_read_user(cr3, (uint64_t)image_base + tls_rva, &td, sizeof td)) return -1;
    if ((td.start == 0) != (td.end == 0) ||
        (td.start && (td.start < image_base || td.end < td.start ||
         (uint64_t)td.end > (uint64_t)image_base + image_size)) ||
        !td.index || td.index < image_base ||
        (uint64_t)td.index + 4 > (uint64_t)image_base + image_size) return -1;
    if (td.callbacks) {
        if (td.callbacks < image_base || (uint64_t)td.callbacks + 4 > (uint64_t)image_base + image_size) return -1;
        int terminated = 0;
        for (uint32_t i = 0; i < WOW_TLS_CALLBACK_MAX; i++) {
            uint32_t callback;
            uint64_t va = (uint64_t)td.callbacks + (uint64_t)i * 4;
            if (va + 4 > (uint64_t)image_base + image_size ||
                wow_read_user(cr3, va, &callback, 4)) return -1;
            if (!callback) { terminated = 1; break; }
            if (callback < image_base || callback >= (uint64_t)image_base + image_size) return -1;
        }
        if (!terminated) return -1;
    }
    uint32_t raw = td.end - td.start;
    uint64_t total64 = (uint64_t)raw + td.zero_fill;
    if (total64 > WOW_TLS_BLOCK_MAX) return -1;
    uint32_t alloc = (uint32_t)((total64 ? total64 : 1) + 4095u) & ~4095u;
    uint32_t index = 0, templ = 0, main_block = 0;
    while (index < process->wow_tls_count && process->wow_tls_blocks[index]) index++;
    if (index >= WOW_TLS_SLOTS) return -1;
    uint32_t thread_blocks[MAX_THREADS] = {0}, zero = 0;
    templ = wow_tls_dynamic_base(cr3, alloc);
    if (!templ || wow_map_pages(cr3, templ, alloc, PTE_U | PTE_W | PTE_NX)) goto fail;
    if (raw && wow_tls_copy(cr3, templ, td.start, raw)) goto fail;
    main_block = wow_tls_dynamic_base(cr3, alloc);
    if (!main_block || wow_map_pages(cr3, main_block, alloc, PTE_U | PTE_W | PTE_NX) ||
        wow_tls_copy(cr3, main_block, templ, alloc)) goto fail;
    for (int i = 1; i < MAX_THREADS; i++) {
        thread_t *t = &threads[i];
        if (t->process != process || t->state == T_FREE || t->state == T_DEAD || !t->wow64_tls_vector) continue;
        uint32_t block = wow_tls_dynamic_base(cr3, alloc);
        if (!block) goto fail;
        thread_blocks[i] = block;
        if (wow_map_pages(cr3, block, alloc, PTE_U | PTE_W | PTE_NX) ||
            wow_tls_copy(cr3, block, templ, alloc) ||
            wow_write_user(cr3, (uint64_t)t->wow64_tls_vector + index * 4u, &block, 4)) goto fail;
    }
    if (wow_write_user(cr3, td.index, &index, 4) ||
        wow_write_user(cr3, WOW_TLS_VECTOR + index * 4u, &main_block, 4)) goto fail;
    process->wow_tls_blocks[index] = templ;
    process->wow_tls_sizes[index] = alloc;
    if (index == process->wow_tls_count) process->wow_tls_count++;
    for (int i = 1; i < MAX_THREADS; i++) if (thread_blocks[i]) {
        threads[i].wow_tls_blocks[index] = thread_blocks[i];
        threads[i].wow_tls_sizes[index] = alloc;
        threads[i].wow_tls_count = process->wow_tls_count;
    }
    return (int)index + 1;
fail:
    { uint32_t zero_index = 0; wow_write_user(cr3, td.index, &zero_index, 4); }
    for (int i = 1; i < MAX_THREADS; i++) if (thread_blocks[i]) {
        if (threads[i].wow64_tls_vector)
            wow_write_user(cr3, (uint64_t)threads[i].wow64_tls_vector + index * 4u, &zero, 4);
        for (uint32_t off = 0; off < alloc; off += WOW_PAGE)
            if (vmm_virt_to_phys(cr3, thread_blocks[i] + off)) vmm_unmap(cr3, thread_blocks[i] + off);
    }
    if (main_block) for (uint32_t off = 0; off < alloc; off += WOW_PAGE)
        if (vmm_virt_to_phys(cr3, main_block + off)) vmm_unmap(cr3, main_block + off);
    if (templ) for (uint32_t off = 0; off < alloc; off += WOW_PAGE)
        if (vmm_virt_to_phys(cr3, templ + off)) vmm_unmap(cr3, templ + off);
    return -1;
} 
void Wow64UnregisterDynamicTls(proc_t *process, uint32_t index) {
    if (!process || !process->wow64 || index >= process->wow_tls_count ||
        !process->wow_tls_blocks[index]) return;
    uint64_t cr3 = process->cr3;
    uint32_t size = process->wow_tls_sizes[index], block = 0;
    if (!wow_read_user(cr3, WOW_TLS_VECTOR + index * 4u, &block, 4) && block)
        for (uint32_t off = 0; off < size; off += WOW_PAGE)
            if (vmm_virt_to_phys(cr3, block + off)) vmm_unmap(cr3, block + off);
    { uint32_t zero = 0; wow_write_user(cr3, WOW_TLS_VECTOR + index * 4u, &zero, 4); }
    for (int i = 1; i < MAX_THREADS; i++) {
        thread_t *t = &threads[i];
        if (t->process != process || !t->wow_tls_blocks[index]) continue;
        block = t->wow_tls_blocks[index];
        for (uint32_t off = 0; off < t->wow_tls_sizes[index]; off += WOW_PAGE)
            if (vmm_virt_to_phys(cr3, block + off)) vmm_unmap(cr3, block + off);
        if (t->wow64_tls_vector) { uint32_t zero = 0; wow_write_user(cr3, (uint64_t)t->wow64_tls_vector + index * 4u, &zero, 4); }
        t->wow_tls_blocks[index] = 0; t->wow_tls_sizes[index] = 0;
    }
    block = process->wow_tls_blocks[index];
    for (uint32_t off = 0; off < size; off += WOW_PAGE)
        if (vmm_virt_to_phys(cr3, block + off)) vmm_unmap(cr3, block + off);
    process->wow_tls_blocks[index] = 0; process->wow_tls_sizes[index] = 0;
    while (process->wow_tls_count && !process->wow_tls_blocks[process->wow_tls_count - 1])
        process->wow_tls_count--;
    for (int i = 1; i < MAX_THREADS; i++)
        if (threads[i].process == process) threads[i].wow_tls_count = process->wow_tls_count;
}

void Wow64CaptureTls(proc_t *process) {
    if (!process) return;
    process->wow_tls_count = wow_tls_next_index;
    memcpy(process->wow_tls_blocks, wow_tls_template, sizeof wow_tls_template);
    memcpy(process->wow_tls_sizes, wow_tls_sizes, sizeof wow_tls_sizes);
}

int Wow64CreateThreadTeb(uint64_t cr3, uint32_t teb, uint32_t tls_vector,
                         uint32_t stack_base, uint32_t stack_top, proc_t *process,
                         uint32_t thread_id, uint32_t *tls_blocks, uint32_t *tls_sizes) {
    if (!cr3 || !teb || !tls_vector || !process || !process->wow64_peb ||
        teb >= 0x80000000u || tls_vector >= 0x80000000u ||
        !wow_base_free(cr3, teb, 2 * WOW_PAGE) ||
        !wow_base_free(cr3, tls_vector, WOW_PAGE)) return -1;
    uint32_t cloned[WOW_TLS_SLOTS] = {0};
    if (!tls_blocks || !tls_sizes) return -1;
    memset(tls_blocks, 0, WOW_TLS_SLOTS * sizeof(uint32_t));
    memset(tls_sizes, 0, WOW_TLS_SLOTS * sizeof(uint32_t));
    if (wow_map_pages(cr3, tls_vector, WOW_PAGE, PTE_U | PTE_W | PTE_NX) ||
        wow_map_pages(cr3, teb, 2 * WOW_PAGE, PTE_U | PTE_W | PTE_NX)) goto fail;
    for (uint32_t i = 0; i < process->wow_tls_count && i < WOW_TLS_SLOTS; i++) {
        uint32_t size = process->wow_tls_sizes[i], source = process->wow_tls_blocks[i];
        if (!size || !source) continue;
        uint32_t base = 0;
        for (uint32_t candidate = WOW_TLS_ALLOC_BASE;
             (uint64_t)candidate + size < WOW_TLS_ALLOC_LIMIT; candidate += WOW_PAGE) {
            if (wow_base_free(cr3, candidate, size)) { base = candidate; break; }
        }
        if (!base) goto fail;
        cloned[i] = base;
        if (wow_map_pages(cr3, base, size, PTE_U | PTE_W | PTE_NX)) goto fail;
        if (wow_tls_copy(cr3, base, source, size) ||
            wow_write_user(cr3, (uint64_t)tls_vector + i * 4u, &base, 4)) goto fail;
        tls_blocks[i] = base;
        tls_sizes[i] = size;
    }
    wow_teb_min_t t;
    memset(&t, 0, sizeof t);
    t.exception_list = 0xFFFFFFFFu;
    t.stack_base = stack_top;
    t.stack_limit = stack_base;
    t.self = teb;
    t.tls_pointer = tls_vector;
    t.process_environment_block = (uint32_t)process->wow64_peb;
    t.client_unique = thread_id;
    t.client_pid = (uint32_t)process->pid;
    if (wow_write_user(cr3, teb, &t, sizeof t)) goto fail;
    return 0;
fail:
    for (uint32_t j = 0; j < WOW_TLS_SLOTS; j++) if (cloned[j])
        for (uint32_t off = 0; off < process->wow_tls_sizes[j]; off += WOW_PAGE)
            vmm_unmap(cr3, cloned[j] + off);
    if (vmm_virt_to_phys(cr3, tls_vector)) vmm_unmap(cr3, tls_vector);
    for (uint64_t off = 0; off < 2 * WOW_PAGE; off += WOW_PAGE)
        if (vmm_virt_to_phys(cr3, (uint64_t)teb + off)) vmm_unmap(cr3, (uint64_t)teb + off);
    return -1;
}



void Wow64SetTebClientId(uint64_t cr3, uint32_t teb, uint32_t pid, uint32_t tid) {
    uint32_t ids[2] = { tid, pid };
    if (cr3 && teb) wow_write_user(cr3, (uint64_t)teb + 0x20, ids, sizeof ids);
}
