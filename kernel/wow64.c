/* Lumen SysWOW64: bounded PE32 image inspection.
 *
 * The current process loader executes PE32+ only. This module establishes a
 * separate, width-correct parser for x86 PE32 images so the 32-bit path cannot
 * accidentally reinterpret PE32 fields as PE32+ values.
 */
#include "kernel.h"
#include "../include/wow64.h"

static int range_ok(uint64_t off, uint64_t len, uint64_t total) {
    return off <= total && len <= total - off;
}

static int power_of_two(uint32_t n) {
    return n && !(n & (n - 1));
}

wow64_image_kind_t Wow64InspectImage(const void *image, uint64_t file_size,
                                     wow64_image_info_t *info) {
    const uint8_t *b = (const uint8_t *)image;
    wow64_dos_header_t dos;
    wow64_file_header_t fh;
    wow64_optional_header_t oh;
    uint32_t sig;

    if (!image || file_size < sizeof dos) return WOW64_IMAGE_INVALID;
    memcpy(&dos, b, sizeof dos);
    if (dos.magic != WOW64_IMAGE_DOS_SIGNATURE ||
        !range_ok(dos.pe_offset, 4 + sizeof fh, file_size))
        return WOW64_IMAGE_INVALID;

    memcpy(&sig, b + dos.pe_offset, sizeof sig);
    if (sig != WOW64_IMAGE_NT_SIGNATURE) return WOW64_IMAGE_INVALID;
    memcpy(&fh, b + dos.pe_offset + 4, sizeof fh);

    if (fh.machine == 0x8664) return WOW64_IMAGE_PE32_PLUS;
    if (fh.machine != WOW64_IMAGE_MACHINE_I386 ||
        fh.sections == 0 || fh.sections > 96 ||
        fh.optional_size < sizeof oh ||
        !range_ok((uint64_t)dos.pe_offset + 4 + sizeof fh,
                  fh.optional_size, file_size))
        return WOW64_IMAGE_INVALID;

    memcpy(&oh, b + dos.pe_offset + 4 + sizeof fh, sizeof oh);
    if (oh.magic != WOW64_IMAGE_OPTIONAL32 ||
        !oh.image_base || oh.image_size < 4096 ||
        oh.image_size > 0x7FFF0000u ||
        oh.headers_size == 0 || oh.headers_size > oh.image_size ||
        oh.headers_size > file_size ||
        !power_of_two(oh.section_alignment) ||
        !power_of_two(oh.file_alignment) ||
        oh.entry_rva >= oh.image_size ||
        oh.directory_count > 16)
        return WOW64_IMAGE_INVALID;

    uint64_t shoff = (uint64_t)dos.pe_offset + 4 + sizeof fh + fh.optional_size;
    uint64_t shbytes = (uint64_t)fh.sections * sizeof(wow64_section_header_t);
    if (!range_ok(shoff, shbytes, file_size) ||
        shoff + shbytes > oh.headers_size)
        return WOW64_IMAGE_INVALID;

    const wow64_section_header_t *sh =
        (const wow64_section_header_t *)(b + shoff);
    for (uint16_t i = 0; i < fh.sections; i++) {
        uint64_t vend = (uint64_t)sh[i].virtual_address +
            (sh[i].virtual_size > sh[i].raw_size ?
             sh[i].virtual_size : sh[i].raw_size);
        if (vend > oh.image_size ||
            !range_ok(sh[i].raw_offset, sh[i].raw_size, file_size))
            return WOW64_IMAGE_INVALID;
        if (sh[i].raw_size && sh[i].raw_offset < oh.headers_size)
            return WOW64_IMAGE_INVALID;
    }

    if (info) {
        memset(info, 0, sizeof *info);
        info->image_base = oh.image_base;
        info->image_size = oh.image_size;
        info->headers_size = oh.headers_size;
        info->entry_rva = oh.entry_rva;
        info->section_alignment = oh.section_alignment;
        info->file_alignment = oh.file_alignment;
        info->section_count = fh.sections;
        info->characteristics = fh.characteristics;
        if (oh.directory_count > WOW64_IMAGE_DIRECTORY_IMPORT) {
            info->import_rva = oh.directories[WOW64_IMAGE_DIRECTORY_IMPORT].rva;
            info->import_size = oh.directories[WOW64_IMAGE_DIRECTORY_IMPORT].size;
        }
        if (oh.directory_count > WOW64_IMAGE_DIRECTORY_BASERELOC) {
            info->reloc_rva = oh.directories[WOW64_IMAGE_DIRECTORY_BASERELOC].rva;
            info->reloc_size = oh.directories[WOW64_IMAGE_DIRECTORY_BASERELOC].size;
        }
    }
    return WOW64_IMAGE_PE32;
}


static void wow64_copy_to_space(uint64_t cr3, uint64_t va,
                                const uint8_t *src, uint64_t n) {
    while (n) {
        uint64_t pa = vmm_virt_to_phys(cr3, va);
        uint64_t chunk = 4096 - (va & 0xFFF);
        if (!pa) return;
        if (chunk > n) chunk = n;
        memcpy((uint8_t *)P2V(pa), src, (size_t)chunk);
        va += chunk; src += chunk; n -= chunk;
    }
}

int Wow64MapImage(uint64_t cr3, const void *image, uint64_t file_size,
                  const wow64_image_info_t *info, uint64_t *entry) {
    if (!image || !info || !entry || !cr3 ||
        (info->characteristics & WOW64_IMAGE_FILE_DLL) ||
        info->image_base < 0x10000 ||
        (info->image_base & 0xFFF) ||
        (uint64_t)info->image_base + info->image_size > 0x80000000ULL)
        return -2;

    /* Windows setup programs normally import kernel32/user32/advapi32.
     * Do not start an image with unresolved IAT entries. */
    if (info->import_rva || info->import_size) return -5;

    wow64_dos_header_t dos;
    wow64_file_header_t fh;
    wow64_optional_header_t oh;
    memcpy(&dos, image, sizeof dos);
    memcpy(&fh, (const uint8_t *)image + dos.pe_offset + 4, sizeof fh);
    memcpy(&oh, (const uint8_t *)image + dos.pe_offset + 4 + sizeof fh, sizeof oh);

    uint64_t base = info->image_base;
    uint64_t image_end = base + info->image_size;
    uint64_t mapped_end = (image_end + 4095ULL) & ~4095ULL;
    for (uint64_t va = base; va < mapped_end; va += 4096)
        if (vmm_virt_to_phys(cr3, va)) return -2;

    uint64_t header_pages = (info->headers_size + 4095ULL) & ~4095ULL;
    for (uint64_t off = 0; off < header_pages; off += 4096) {
        uint64_t frame = pmm_alloc();
        if (!frame || vmm_map(cr3, base + off, frame, PTE_U | PTE_NX))
            return -4;
        memset(P2V(frame), 0, 4096);
        if (off < file_size) {
            uint64_t n = file_size - off;
            if (n > 4096) n = 4096;
            memcpy(P2V(frame), (const uint8_t *)image + off, (size_t)n);
        }
    }

    uint64_t shoff = (uint64_t)dos.pe_offset + 4 + sizeof fh + fh.optional_size;
    const wow64_section_header_t *sh =
        (const wow64_section_header_t *)((const uint8_t *)image + shoff);
    for (uint16_t i = 0; i < fh.sections; i++) {
        uint64_t va = base + sh[i].virtual_address;
        uint64_t size = sh[i].virtual_size > sh[i].raw_size ?
                        sh[i].virtual_size : sh[i].raw_size;
        if (!size) continue;
        if (va < base || va + size < va || va + size > image_end ||
            !range_ok(sh[i].raw_offset, sh[i].raw_size, file_size))
            return -2;
        uint64_t flags = PTE_U;
        if (sh[i].characteristics & WOW64_IMAGE_SCN_MEM_WRITE) flags |= PTE_W;
        if (!(sh[i].characteristics & WOW64_IMAGE_SCN_MEM_EXECUTE)) flags |= PTE_NX;
        uint64_t first = va & ~4095ULL;
        uint64_t last = (va + size + 4095ULL) & ~4095ULL;
        for (uint64_t pg = first; pg < last; pg += 4096) {
            if (vmm_virt_to_phys(cr3, pg)) continue;
            uint64_t frame = pmm_alloc();
            if (!frame || vmm_map(cr3, pg, frame, flags)) return -4;
            memset(P2V(frame), 0, 4096);
        }
        if (sh[i].raw_size)
            wow64_copy_to_space(cr3, va,
                (const uint8_t *)image + sh[i].raw_offset,
                sh[i].raw_size);
    }

    /* Preferred-base mapping means delta == 0. Relocation metadata is kept
     * for the next allocator step; no relocation writes are needed here. */
    *entry = base + info->entry_rva;
    (void)oh;
    return 0;
}
