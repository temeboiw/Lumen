#pragma once
#include "efi.h"
typedef struct {
    EFI_HANDLE disk_handle;
    EFI_BLOCK_IO *block_io;
    uint64_t first_lba, last_lba;
    uint32_t bytes_per_sector, sectors_per_cluster;
    uint64_t total_sectors, mft_lcn, mftmirr_lcn;
    uint32_t cluster_size, file_record_size, index_record_size;
    uint8_t mft_runs[2048]; uint16_t mft_runs_size;
    uint64_t mft_data_size;
} NTFS_RO_VOLUME;
typedef struct { uint32_t media_present, logical_partition, block_size; uint64_t last_block; uint32_t primary_gpt, backup_gpt; } NTFS_RO_DIAG_ENTRY;
typedef struct { uint32_t count, parent_found; NTFS_RO_DIAG_ENTRY entries[32]; } NTFS_RO_DIAGNOSTICS;
EFI_STATUS NtfsRoLocate(EFI_BOOT_SERVICES *bs, EFI_HANDLE image, NTFS_RO_VOLUME *out, NTFS_RO_DIAGNOSTICS *diag);
EFI_STATUS NtfsRoInitializeMft(NTFS_RO_VOLUME *v);
EFI_STATUS NtfsRoReadMftRecord(NTFS_RO_VOLUME *v, uint64_t record_number, void *output);
EFI_STATUS NtfsRoReadDataAttribute(NTFS_RO_VOLUME *v, const void *record, uint64_t offset, void *buffer, uint64_t length, uint64_t *read_bytes);

EFI_STATUS NtfsRoLookup(NTFS_RO_VOLUME *v, const char *path, uint64_t *record_number, uint64_t *file_size);
EFI_STATUS NtfsRoReadFile(NTFS_RO_VOLUME *v, const char *path, uint64_t offset, void *buffer, uint64_t length, uint64_t *read_bytes);

