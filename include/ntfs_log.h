#pragma once
#include <stdint.h>

#define NTFS_LOG_MAX_CLIENTS 64u
#define NTFS_LOG_MAX_TRANSACTIONS 128u
#define NTFS_LOG_CLIENT_RECORD_SIZE 0xA0u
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
    uint16_t ntfs_client_sequence;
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

typedef int (*NTFS_LOG_READ_AT)(void *context, uint64_t offset, void *buffer, uint32_t length);
int NtfsLogReadCircular(NTFS_LOG_READ_AT read_at, void *context, uint64_t file_size, uint64_t data_start, uint64_t offset, uint32_t length, void *buffer);
int NtfsLogApplyUsaFixups(uint8_t *page, uint32_t page_length, uint32_t sector_size);
int NtfsLogAssembleRecordPages(const uint8_t *const *pages, const NTFS_LOG_RECORD_PAGE_INFO *infos, uint32_t page_count, uint32_t sector_size, uint16_t record_header_length, uint16_t client_count, uint32_t first_offset, uint8_t *output, uint32_t capacity, uint32_t *output_length);
int NtfsLogLsnToOffset(uint64_t lsn, uint32_t sequence_bits, uint64_t log_file_size, uint64_t *offset);
int NtfsLogParseRestartPage(const uint8_t *page, uint32_t page_length, uint32_t sector_size, NTFS_LOG_RESTART_INFO *out);
int NtfsLogParseRecordPage(const uint8_t *page, uint32_t page_length, uint32_t sector_size, NTFS_LOG_RECORD_PAGE_INFO *out);
int NtfsLogParseRecordHeader(const uint8_t *record, uint32_t available, uint16_t header_length, uint16_t client_count, NTFS_LOG_RECORD_INFO *out);
void NtfsLogTrackerInitialize(NTFS_LOG_TRACKER *tracker);
int NtfsLogTrackRecord(NTFS_LOG_TRACKER *tracker, const NTFS_LOG_RECORD_INFO *record);

#define NTFS_LOG_OP_NOOP 0u
#define NTFS_LOG_OP_COMPENSATION 1u
#define NTFS_LOG_OP_INITIALIZE_FILE_RECORD 2u
#define NTFS_LOG_OP_DEALLOCATE_FILE_RECORD 3u
#define NTFS_LOG_OP_WRITE_END_FILE_RECORD 4u
#define NTFS_LOG_OP_CREATE_ATTRIBUTE 5u
#define NTFS_LOG_OP_DELETE_ATTRIBUTE 6u
#define NTFS_LOG_OP_UPDATE_RESIDENT_VALUE 7u
#define NTFS_LOG_OP_UPDATE_NONRESIDENT_VALUE 8u
#define NTFS_LOG_OP_UPDATE_MAPPING_PAIRS 9u
#define NTFS_LOG_OP_DELETE_DIRTY_CLUSTERS 10u
#define NTFS_LOG_OP_SET_ATTRIBUTE_SIZES 11u
#define NTFS_LOG_OP_ADD_INDEX_ROOT 12u
#define NTFS_LOG_OP_DELETE_INDEX_ROOT 13u
#define NTFS_LOG_OP_ADD_INDEX_ALLOCATION 14u
#define NTFS_LOG_OP_DELETE_INDEX_ALLOCATION 15u
#define NTFS_LOG_OP_WRITE_END_INDEX_BUFFER 16u
#define NTFS_LOG_OP_SET_INDEX_VCN_ROOT 17u
#define NTFS_LOG_OP_SET_INDEX_VCN_ALLOCATION 18u
#define NTFS_LOG_OP_UPDATE_FILENAME_ROOT 19u
#define NTFS_LOG_OP_UPDATE_FILENAME_ALLOCATION 20u
#define NTFS_LOG_OP_SET_BITMAP_BITS 21u
#define NTFS_LOG_OP_CLEAR_BITMAP_BITS 22u
#define NTFS_LOG_OP_HOTFIX 23u
#define NTFS_LOG_OP_END_TOP_LEVEL 24u
#define NTFS_LOG_OP_PREPARE_TRANSACTION 25u
#define NTFS_LOG_OP_COMMIT_TRANSACTION 26u
#define NTFS_LOG_OP_FORGET_TRANSACTION 27u
#define NTFS_LOG_OP_OPEN_NONRESIDENT_ATTRIBUTE 28u
#define NTFS_LOG_OP_OPEN_ATTRIBUTE_TABLE_DUMP 29u
#define NTFS_LOG_OP_ATTRIBUTE_NAMES_DUMP 30u
#define NTFS_LOG_OP_DIRTY_PAGE_TABLE_DUMP 31u
#define NTFS_LOG_OP_TRANSACTION_TABLE_DUMP 32u
#define NTFS_LOG_OP_UPDATE_RECORD_DATA_ROOT 33u
#define NTFS_LOG_OP_UPDATE_RECORD_DATA_ALLOCATION 34u
#define NTFS_LOG_OP_UPDATE_RELATIVE_DATA_IN_INDEX 35u
#define NTFS_LOG_OP_UPDATE_RELATIVE_DATA_IN_INDEX2 36u
#define NTFS_LOG_OP_ZERO_END_OF_FILE_RECORD 37u
#define NTFS_LOG_OP_MAX 37u

typedef struct {
    uint64_t lsn, previous_lsn, undo_next_lsn, target_vcn, target_file_reference;
    uint32_t transaction_id;
    uint16_t redo_operation, undo_operation, redo_offset, redo_length, undo_offset, undo_length, target_attribute;
    uint16_t lcns_follow, record_offset, attribute_offset, cluster_offset;
    uint64_t page_lcns[8];
    const uint8_t *client_data;
    uint32_t client_data_length;
} NTFS_LOG_OPERATION;

typedef struct {
    uint32_t transaction_id;
    uint8_t committed, forgotten, prepared, used;
} NTFS_LOG_TX_STATE;

/* Replay callbacks must be idempotent: rerunning a stopped recovery plan must be safe.
   undo==0 selects redo bytes; undo!=0 selects undo bytes. */
typedef int (*NTFS_LOG_APPLY)(void *context, const NTFS_LOG_OPERATION *operation, int undo);

int NtfsLogDecodeOperation(const uint8_t *client_data, uint32_t length, const NTFS_LOG_RECORD_INFO *record, NTFS_LOG_OPERATION *out);
int NtfsLogValidateOperation(const NTFS_LOG_OPERATION *operation);
int NtfsLogBuildTransactionStates(const NTFS_LOG_OPERATION *operations, uint32_t count, NTFS_LOG_TX_STATE *states, uint32_t capacity, uint32_t *state_count);
int NtfsLogReplayOperations(const NTFS_LOG_OPERATION *operations, uint32_t count, NTFS_LOG_APPLY apply, void *context);

#define NTFS_LOG_RESTART_DATA_SIZE 0x40u
#define NTFS_LOG_RESTART_TABLE_HEADER 0x18u
#define NTFS_LOG_TX_UNINITIALIZED 0u
#define NTFS_LOG_TX_ACTIVE 1u
#define NTFS_LOG_TX_PREPARED 2u
#define NTFS_LOG_TX_COMMITTED 3u
typedef struct { uint64_t checkpoint_lsn, open_attr_lsn, attr_names_lsn, dirty_pages_lsn, transaction_lsn; uint32_t open_attr_length, attr_names_length, dirty_pages_length, transaction_length, major_version, minor_version; } NTFS_LOG_CHECKPOINT;
typedef struct { uint16_t entry_size, used, total; uint32_t free_goal, first_free, last_free; } NTFS_LOG_TABLE_INFO;
typedef struct { uint32_t slot_index, file_reference_low, file_reference_high, attribute_type, name_length, flags; uint64_t open_lsn; } NTFS_LOG_OPEN_ATTRIBUTE;
typedef struct { uint32_t slot_index, target_attribute, transfer_length, lcn_count; uint64_t vcn, oldest_lsn, page_lcns[8]; } NTFS_LOG_DIRTY_PAGE;
typedef struct { uint32_t transaction_id, state, undo_records, undo_length; uint64_t first_lsn, previous_lsn, undo_next_lsn; } NTFS_LOG_TRANSACTION_ENTRY;
int NtfsLogParseCheckpoint(const uint8_t *data,uint32_t length,NTFS_LOG_CHECKPOINT *out);
int NtfsLogParseTableHeader(const uint8_t *data,uint32_t length,NTFS_LOG_TABLE_INFO *out);
int NtfsLogSelectRedoLsn(uint64_t checkpoint_lsn,const NTFS_LOG_DIRTY_PAGE *dirty_pages,uint32_t dirty_count,const NTFS_LOG_TRANSACTION_ENTRY *transactions,uint32_t transaction_count,uint64_t current_lsn,uint64_t *redo_lsn);
int NtfsLogParseOpenAttributeTableEx(const uint8_t *data,uint32_t length,uint32_t restart_major,NTFS_LOG_TABLE_INFO *table,NTFS_LOG_OPEN_ATTRIBUTE *entries,uint32_t capacity,uint32_t *count);
int NtfsLogParseOpenAttributeTable(const uint8_t *data,uint32_t length,NTFS_LOG_TABLE_INFO *table,NTFS_LOG_OPEN_ATTRIBUTE *entries,uint32_t capacity,uint32_t *count);
int NtfsLogParseDirtyPageTableEx(const uint8_t *data,uint32_t length,uint32_t restart_major,NTFS_LOG_TABLE_INFO *table,NTFS_LOG_DIRTY_PAGE *entries,uint32_t capacity,uint32_t *count);
int NtfsLogParseDirtyPageTable(const uint8_t *data,uint32_t length,NTFS_LOG_TABLE_INFO *table,NTFS_LOG_DIRTY_PAGE *entries,uint32_t capacity,uint32_t *count);
int NtfsLogParseTransactionTable(const uint8_t *data,uint32_t length,NTFS_LOG_TABLE_INFO *table,NTFS_LOG_TRANSACTION_ENTRY *entries,uint32_t capacity,uint32_t *count);
int NtfsLogExtractTableDump(const uint8_t *client_data,uint32_t length,const NTFS_LOG_RECORD_INFO *record,uint16_t expected_operation,uint8_t *output,uint32_t capacity,uint32_t *output_length);
int NtfsLogValidateAttributeNamesDump(const uint8_t *data,uint32_t length,uint32_t open_table_length,uint16_t open_entry_size,uint32_t *name_count);

int NtfsLogReadRecord(NTFS_LOG_READ_AT read_at,void *context,uint64_t file_size,uint64_t data_start,uint64_t lsn,uint32_t sequence_bits,uint32_t page_size,uint32_t sector_size,uint16_t record_header_length,uint16_t client_count,uint8_t *page_buffer,uint32_t page_capacity,uint8_t *record_buffer,uint32_t record_capacity,uint32_t *record_length,NTFS_LOG_RECORD_INFO *record_info);
