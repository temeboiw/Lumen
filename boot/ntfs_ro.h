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
EFI_STATUS NtfsRoLocate(EFI_BOOT_SERVICES *bs, EFI_HANDLE image, NTFS_RO_VOLUME *out);
EFI_STATUS NtfsRoInitializeMft(NTFS_RO_VOLUME *v);
EFI_STATUS NtfsRoReadMftRecord(NTFS_RO_VOLUME *v, uint64_t record_number, void *output);
EFI_STATUS NtfsRoReadDataAttribute(NTFS_RO_VOLUME *v, const void *record, uint64_t offset, void *buffer, uint64_t length, uint64_t *read_bytes);

EFI_STATUS NtfsRoLookup(NTFS_RO_VOLUME *v, const char *path, uint64_t *record_number, uint64_t *file_size);
EFI_STATUS NtfsRoReadFile(NTFS_RO_VOLUME *v, const char *path, uint64_t offset, void *buffer, uint64_t length, uint64_t *read_bytes);

extern uint32_t NtfsRoScanStats[7];
extern uint32_t NtfsRoParentStats[9];
extern uint32_t NtfsRoProbeStats[6];
extern uint32_t NtfsRoMediaBytes[32];
