/* Read-only NTFS boot-volume discovery. Phase 1 deliberately stops at a
 * validated GPT Microsoft Basic Data partition and NTFS geometry. Later
 * phases add MFT streams, directory traversal, and loader file reads. */
#include "efi.h"

#define NTFS_MAX_SECTOR 4096u
#define GPT_ENTRY_SIZE 128u
#define GPT_MAX_ENTRIES 128u

static EFI_GUID g_block_io = {0x964e5b21,0x6459,0x11d2,{0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
static const uint8_t g_basic_data[16] = {0xA2,0xA0,0xD0,0xEB,0xE5,0xB9,0x33,0x44,0x87,0xC0,0x68,0xB6,0xB7,0x26,0x99,0xC7};

typedef struct {
    EFI_HANDLE disk_handle;
    EFI_BLOCK_IO *block_io;
    uint64_t first_lba, last_lba;
    uint32_t bytes_per_sector, sectors_per_cluster;
    uint64_t total_sectors, mft_lcn, mftmirr_lcn;
    uint32_t cluster_size, file_record_size, index_record_size;
} NTFS_RO_VOLUME;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32); }
static int bytes_equal(const uint8_t *a, const uint8_t *b, uint32_t n) { for (uint32_t i=0;i<n;i++) if (a[i]!=b[i]) return 0; return 1; }

static int disk_read(EFI_BLOCK_IO *io, uint64_t lba, uint32_t count, void *buffer) {
    if (!io || !io->Media || !io->Media->MediaPresent || !count || io->Media->BlockSize < 512 || io->Media->BlockSize > NTFS_MAX_SECTOR) return -1;
    if (lba > io->Media->LastBlock || (uint64_t)count - 1 > io->Media->LastBlock - lba) return -1;
    UINTN bytes = (UINTN)count * io->Media->BlockSize;
    return io->ReadBlocks(io, io->Media->MediaId, lba, bytes, buffer) == EFI_SUCCESS ? 0 : -1;
}

static int ntfs_geometry(EFI_BLOCK_IO *io, uint64_t first, uint64_t last, NTFS_RO_VOLUME *out) {
    uint8_t b[NTFS_MAX_SECTOR];
    if (last < first || disk_read(io, first, 1, b)) return -1;
    uint32_t bps = rd16(b + 11), spc = b[13];
    if (!bytes_equal(b + 3, (const uint8_t *)"NTFS    ", 8) || rd16(b + 510) != 0xAA55) return -1;
    if (bps != io->Media->BlockSize || (bps != 512 && bps != 4096) || !spc || (spc & (spc - 1)) || spc > 128) return -1;
    uint64_t sectors = rd64(b + 40), mft = rd64(b + 48), mirror = rd64(b + 56);
    if (!sectors || sectors > last - first + 1 || mft >= sectors || mirror >= sectors) return -1;
    int8_t fr = (int8_t)b[64], ir = (int8_t)b[68];
    if (!fr || fr < -31 || fr > 8 || !ir || ir < -31 || ir > 8) return -1;
    uint32_t cluster = bps * spc;
    uint32_t file_record = fr > 0 ? (uint32_t)fr * cluster : (1u << -fr);
    uint32_t index_record = ir > 0 ? (uint32_t)ir * cluster : (1u << -ir);
    if (file_record < 512 || file_record > 65536 || file_record % bps || index_record < 512 || index_record > 65536 || index_record % bps) return -1;
    out->block_io = io; out->first_lba = first; out->last_lba = last;
    out->bytes_per_sector = bps; out->sectors_per_cluster = spc; out->cluster_size = cluster;
    out->total_sectors = sectors; out->mft_lcn = mft; out->mftmirr_lcn = mirror;
    out->file_record_size = file_record; out->index_record_size = index_record;
    return 0;
}

/* Finds a GPT Microsoft Basic Data partition with a valid NTFS boot sector.
 * Whole-disk Block I/O handles only: logical partition handles are skipped. */
EFI_STATUS NtfsRoLocate(NTFS_RO_VOLUME *out) {
    EFI_HANDLE *handles = 0; UINTN count = 0;
    EFI_STATUS st = BS->LocateHandleBuffer(EFI_LOCATE_BY_PROTOCOL, &g_block_io, 0, &count, &handles);
    if (st != EFI_SUCCESS || !handles || !count) return st;
    uint8_t sector[NTFS_MAX_SECTOR];
    uint8_t entries[GPT_MAX_ENTRIES * GPT_ENTRY_SIZE];
    int found = 0;
    for (UINTN h=0; h<count && !found; h++) {
        EFI_BLOCK_IO *io = 0;
        if (BS->HandleProtocol(handles[h], &g_block_io, (void **)&io) != EFI_SUCCESS || !io || !io->Media || io->Media->LogicalPartition || !io->Media->MediaPresent) continue;
        uint32_t bps = io->Media->BlockSize;
        if ((bps != 512 && bps != 4096) || disk_read(io, 1, 1, sector)) continue;
        if (!bytes_equal(sector, (const uint8_t *)"EFI PART", 8)) continue;
        uint32_t header_size = rd32(sector + 12), entry_size = rd32(sector + 84), entry_count = rd32(sector + 80);
        uint64_t entries_lba = rd64(sector + 72);
        if (header_size < 92 || header_size > bps || entry_size != GPT_ENTRY_SIZE || !entry_count || entry_count > GPT_MAX_ENTRIES || entries_lba > io->Media->LastBlock) continue;
        uint32_t per_read = (uint32_t)(sizeof entries / bps); if (!per_read) continue;
        uint32_t total_bytes = entry_count * GPT_ENTRY_SIZE, sectors = (total_bytes + bps - 1) / bps;
        if (sectors > sizeof entries / bps || entries_lba > io->Media->LastBlock || sectors - 1 > io->Media->LastBlock - entries_lba) continue;
        if (disk_read(io, entries_lba, sectors, entries)) continue;
        for (uint32_t i=0;i<entry_count;i++) {
            uint8_t *e = entries + i * GPT_ENTRY_SIZE;
            if (!bytes_equal(e, g_basic_data, 16)) continue;
            uint64_t first = rd64(e + 32), last = rd64(e + 40);
            if (!first || last < first || last > io->Media->LastBlock) continue;
            if (!ntfs_geometry(io, first, last, out)) {
                out->disk_handle = handles[h]; found = 1; break;
            }
        }
    }
    void (*free_pool)(void *) = (void (*)(void *))BS->FreePool;
    if (free_pool) free_pool(handles);
    return found ? EFI_SUCCESS : EFI_ERR(14);
}
