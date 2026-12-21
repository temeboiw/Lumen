#pragma once
#include <stdint.h>

#define NTFS_LOG_MAX_CLIENTS 64u
#define NTFS_LOG_MAX_TRANSACTIONS 128u
#define NTFS_LOG_RESTART_CLEAN 0x0002u
#define NTFS_LOG_RECORD_MULTIPAGE 0x0001u
#define NTFS_LOG_NO_CLIENT 0xFFFFu

typedef struct {
    uint64_t chkdsk_lsn, current_lsn, file_size;
    uint32_t system_page_size, log_page_size, seq_number_bits, revision;
    uint16_t restart_offset, minor_version, major_version;
    uint16_t log_clients, client_free_list, client_in_use_list, flags;
    uint16_t restart_area_length, client_array_offset, record_header_length, log_page_data_offset;
    uint32_t last_lsn_data_length;
    uint32_t client_count;
    uint32_t ntfs_client_index;
    uint64_t ntfs_oldest_lsn, ntfs_restart_lsn;
    uint8_t clean;
} NTFS_LOG_RESTART_INFO;

typedef struct {
    uint64_t last_lsn, last_end_lsn;
    uint32_t flags;
    uint16_t page_count, page_position, next_record_offset, usa_offset, usa_count;
} NTFS_LOG_RECORD_PAGE_INFO;

typedef struct {
    uint64_t this_lsn, client_previous_lsn, client_undo_next_lsn;
    uint32_t client_data_length, transaction_id, record_type;
    uint16_t client_sequence, client_index, flags;
    uint32_t header_length, total_length;
} NTFS_LOG_RECORD_INFO;

typedef struct {
    uint32_t transaction_id, record_count;
    uint64_t first_lsn, last_lsn, previous_lsn, undo_next_lsn;
    uint8_t used;
} NTFS_LOG_TRANSACTION;

typedef struct {
    NTFS_LOG_TRANSACTION transactions[NTFS_LOG_MAX_TRANSACTIONS];
    uint32_t transaction_count, record_count;
} NTFS_LOG_TRACKER;

int NtfsLogParseRestartPage(const uint8_t *page, uint32_t page_length, uint32_t sector_size, NTFS_LOG_RESTART_INFO *out);
int NtfsLogParseRecordPage(const uint8_t *page, uint32_t page_length, uint32_t sector_size, NTFS_LOG_RECORD_PAGE_INFO *out);
int NtfsLogParseRecordHeader(const uint8_t *record, uint32_t available, uint16_t header_length, uint16_t client_count, NTFS_LOG_RECORD_INFO *out);
void NtfsLogTrackerInitialize(NTFS_LOG_TRACKER *tracker);
int NtfsLogTrackRecord(NTFS_LOG_TRACKER *tracker, const NTFS_LOG_RECORD_INFO *record);
