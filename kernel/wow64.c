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
