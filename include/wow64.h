#pragma once
/* Lumen SysWOW64 foundation: PE32 (x86) image metadata.
 *
 * This header deliberately keeps the 32-bit image ABI separate from pe.h's
 * PE32+ structures. A PE32 image must never be parsed through 64-bit thunk,
 * optional-header, or relocation structures.
 */
#include <stdint.h>
#define WOW64_THREAD_STACK_TOP 0x6F000000u
#define WOW64_THREAD_STACK_STRIDE 0x00801000u
#define WOW64_THREAD_TEB_BASE 0x7FF00000u
#define WOW64_THREAD_TEB_STRIDE 0x2000u
#define WOW64_THREAD_TLS_BASE 0x7FF60000u

#define WOW64_IMAGE_DOS_SIGNATURE 0x5A4D
#define WOW64_IMAGE_NT_SIGNATURE  0x00004550
#define WOW64_IMAGE_MACHINE_I386  0x014c
#define WOW64_IMAGE_OPTIONAL32    0x010b
#define WOW64_IMAGE_FILE_DLL      0x2000
#define WOW64_IMAGE_DIRECTORY_IMPORT 1
#define WOW64_IMAGE_DIRECTORY_BASERELOC 5
#define WOW64_IMAGE_SCN_MEM_EXECUTE 0x20000000u
#define WOW64_IMAGE_SCN_MEM_WRITE   0x80000000u
#define WOW64_IMAGE_REL_BASED_HIGHLOW 3

#pragma pack(push, 1)
typedef struct {
    uint16_t magic;
    uint8_t pad[58];
    uint32_t pe_offset;
} wow64_dos_header_t;

typedef struct {
    uint16_t machine, sections;
    uint32_t timestamp, symbols, symbol_count;
    uint16_t optional_size, characteristics;
} wow64_file_header_t;

typedef struct { uint32_t rva, size; } wow64_data_directory_t;

typedef struct {
    uint16_t magic;
    uint8_t linker_major, linker_minor;
    uint32_t code_size, initialized_size, uninitialized_size;
    uint32_t entry_rva, code_base, data_base;
    uint32_t image_base, section_alignment, file_alignment;
    uint16_t os_major, os_minor, image_major, image_minor;
    uint16_t subsystem_major, subsystem_minor;
    uint32_t win32_version, image_size, headers_size, checksum;
    uint16_t subsystem, dll_characteristics;
    uint32_t stack_reserve, stack_commit, heap_reserve, heap_commit;
    uint32_t loader_flags, directory_count;
    wow64_data_directory_t directories[16];
} wow64_optional_header_t;

typedef struct {
    uint32_t signature;
    wow64_file_header_t file;
    wow64_optional_header_t optional;
} wow64_nt_headers_t;

typedef struct {
    uint8_t name[8];
    uint32_t virtual_size, virtual_address, raw_size, raw_offset;
    uint32_t reloc_offset, line_offset;
    uint16_t reloc_count, line_count;
    uint32_t characteristics;
} wow64_section_header_t;

typedef struct {
    uint32_t original_thunk, timestamp, forwarder_chain, name, first_thunk;
} wow64_import_descriptor_t;

typedef struct { uint32_t page_rva, block_size; } wow64_reloc_block_t;
#pragma pack(pop)

typedef enum {
    WOW64_IMAGE_INVALID = -1,
    WOW64_IMAGE_PE32_PLUS = 0,
    WOW64_IMAGE_PE32 = 1
} wow64_image_kind_t;

typedef struct {
    uint32_t image_base;
    uint32_t image_size;
    uint32_t headers_size;
    uint32_t entry_rva;
    uint32_t section_alignment;
    uint32_t file_alignment;
    uint16_t section_count;
    uint16_t characteristics;
    uint32_t export_rva, export_size;
    uint32_t import_rva, import_size;
    uint32_t reloc_rva, reloc_size;
    uint32_t tls_rva, tls_size;
} wow64_image_info_t;

/* Returns PE32/PE32+ classification and fills info only for a valid PE32.
 * This is a bounded structural inspection API, not an executable mapper. */
wow64_image_kind_t Wow64InspectImage(const void *image, uint64_t file_size,
                                     wow64_image_info_t *info);

/* Map a PE32 image, apply HIGHLOW relocations, load static imports and patch
 * 32-bit IAT entries. Returns 0 and the mapped entry VA on success. */
int Wow64MapImage(uint64_t cr3, const void *image, uint64_t file_size,
                  const wow64_image_info_t *info, uint64_t *entry);
int Wow64LoadProcess(uint64_t cr3, const void *image, uint64_t file_size,
                     const wow64_image_info_t *info, uint64_t *entry,
                     const char *image_path, const char *command_line,
                     uint64_t *peb_out, uint64_t *teb_out);
struct proc;
/* i-th x86 DLL mapped while the current process image was loaded; 0 when i is out of range. */
int Wow64StaticModule(int index, const char **name, uint32_t *base, uint32_t *size, uint32_t *entry);
void Wow64CaptureTls(struct proc *process);
int Wow64RegisterDynamicTls(struct proc *process, uint32_t image_base, uint32_t image_size,
                            uint32_t tls_rva, uint32_t tls_size);
void Wow64UnregisterDynamicTls(struct proc *process, uint32_t index);
void Wow64SetTebClientId(uint64_t cr3, uint32_t teb, uint32_t pid, uint32_t tid);
int Wow64CreateThreadTeb(uint64_t cr3, uint32_t teb, uint32_t tls_vector,
                         uint32_t stack_base, uint32_t stack_top, struct proc *process,
                         uint32_t thread_id, uint32_t *tls_blocks, uint32_t *tls_sizes);
