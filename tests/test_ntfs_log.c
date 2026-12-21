/* Host regression tests for bounded NTFS $LogFile structures. */
#include "../kernel/ntfs_log.c"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static void need(int ok,const char *name){if(!ok){fprintf(stderr,"NTFS log test failed: %s\n",name);exit(1);}}
static void p16(uint8_t*p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void p32(uint8_t*p,uint32_t v){for(int i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static void p64(uint8_t*p,uint64_t v){for(int i=0;i<8;i++)p[i]=(uint8_t)(v>>(8*i));}
static void fixup_page(uint8_t*p,uint32_t size,uint32_t usa){
    p16(p+4,(uint16_t)usa);p16(p+6,(uint16_t)(size/512u+1u));p16(p+usa,0xA55A);
    for(uint32_t i=1;i<=size/512u;i++)p16(p+i*512u-2u,0xA55A);
}
static void make_restart(uint8_t*p){
    memset(p,0,4096);memcpy(p,"RSTR",4);fixup_page(p,4096,0x30);
    p32(p+16,4096);p32(p+20,4096);p16(p+24,0x50);p16(p+26,1);p16(p+28,1);
    uint8_t*a=p+0x50;p64(a,0x1000);p16(a+8,1);p16(a+10,NTFS_LOG_NO_CLIENT);p16(a+12,0);p16(a+14,NTFS_LOG_RESTART_CLEAN);
    p32(a+16,47);p16(a+20,0x140);p16(a+22,0x40);p64(a+24,1024u*1024u);p32(a+32,0);p16(a+36,0x30);p16(a+38,0x80);p32(a+40,7);
    uint8_t*c=a+0x40;p64(c,0x800);p64(c+8,0x900);p16(c+16,NTFS_LOG_NO_CLIENT);p16(c+18,NTFS_LOG_NO_CLIENT);p16(c+20,1);p32(c+28,8);memcpy(c+32,"N\0T\0F\0S\0",8);
}
typedef struct { uint8_t bytes[64]; } memlog;
typedef struct { uint8_t bytes[65536]; } bigmemlog;
static int test_bigread(void *ctx,uint64_t off,void *dst,uint32_t n){bigmemlog*m=(bigmemlog*)ctx;if(off+n>sizeof m->bytes)return -1;memcpy(dst,m->bytes+off,n);return 0;}
static int test_memread(void *ctx,uint64_t off,void *dst,uint32_t n){memlog*m=(memlog*)ctx;if(off+n>sizeof m->bytes)return -1;memcpy(dst,m->bytes+off,n);return 0;}
static void make_record(uint8_t*p,uint32_t tx,uint64_t lsn,uint64_t prev){
    memset(p,0,64);p64(p,lsn);p64(p+8,prev);p64(p+16,0);p32(p+24,4);p16(p+28,1);p16(p+30,0);p32(p+32,1);p32(p+36,tx);p16(p+40,0);memcpy(p+48,"DATA",4);
}

typedef struct { uint32_t count; uint64_t lsn[16]; uint8_t undo[16]; } replay_trace;
static int trace_apply(void *ctx,const NTFS_LOG_OPERATION *o,int undo){
    replay_trace*t=(replay_trace*)ctx;if(t->count>=16)return -1;t->lsn[t->count]=o->lsn;t->undo[t->count]=(uint8_t)undo;t->count++;return 0;
}
static void make_op_data(uint8_t*p,uint16_t redo,uint16_t undo){
    memset(p,0,48);p16(p,redo);p16(p+2,undo);p16(p+4,40);p16(p+6,4);p16(p+8,44);p16(p+10,4);p16(p+12,0x80);
    p16(p+14,0);p16(p+16,0);p16(p+18,0);p16(p+20,0);p64(p+24,4);memcpy(p+40,"REDO",4);memcpy(p+44,"UNDO",4);
}
static void make_operation(NTFS_LOG_OPERATION*o,uint8_t*p,uint32_t tx,uint64_t lsn,uint16_t redo,uint16_t undo){
    NTFS_LOG_RECORD_INFO r;memset(&r,0,sizeof r);r.record_type=1;r.transaction_id=tx;r.this_lsn=lsn;r.client_data_length=48;
    make_op_data(p,redo,undo);need(NtfsLogDecodeOperation(p,48,&r,o)==0,"decode operation fixture");
}

int main(void){

    uint8_t checkpoint[64]={0};NTFS_LOG_CHECKPOINT ck;
    p32(checkpoint,1);p32(checkpoint+4,0);p64(checkpoint+8,0x1000);p64(checkpoint+16,0x1100);p64(checkpoint+24,0x1200);p64(checkpoint+32,0x1300);p64(checkpoint+40,0x1400);
    p32(checkpoint+48,0x48);p32(checkpoint+52,0x20);p32(checkpoint+56,0x28);p32(checkpoint+60,0x28);
    need(NtfsLogParseCheckpoint(checkpoint,sizeof checkpoint,&ck)==0&&ck.checkpoint_lsn==0x1000&&ck.dirty_pages_length==0x28,"parse NTFS checkpoint restart data");
    p64(checkpoint+16,0);need(NtfsLogParseCheckpoint(checkpoint,sizeof checkpoint,&ck)<0,"reject checkpoint dump without LSN");
    uint8_t tablebuf[256]={0};NTFS_LOG_TABLE_INFO ti;uint32_t parsed_count=0;
    p16(tablebuf,0x30);p16(tablebuf+2,1);p16(tablebuf+4,1);p32(tablebuf+0x18,0xFFFFFFFFu);p32(tablebuf+0x20,0x1234);p64(tablebuf+0x28,0x2000);p32(tablebuf+0x34,0x80);tablebuf[0x38]=3;
    NTFS_LOG_OPEN_ATTRIBUTE oa[2];need(NtfsLogParseOpenAttributeTable(tablebuf,0x48,&ti,oa,2,&parsed_count)==0&&parsed_count==1&&oa[0].slot_index==0&&oa[0].attribute_type==0x80&&oa[0].open_lsn==0x2000,"parse open attribute checkpoint table");
    memset(tablebuf,0,sizeof tablebuf);p16(tablebuf,0x30);p16(tablebuf+2,1);p16(tablebuf+4,1);p32(tablebuf+0x18,0xFFFFFFFFu);p32(tablebuf+0x1C,4);p32(tablebuf+0x20,4096);p32(tablebuf+0x24,1);p64(tablebuf+0x2C,8);p64(tablebuf+0x34,0x3000);p64(tablebuf+0x3C,1);
    NTFS_LOG_DIRTY_PAGE dp[2];need(NtfsLogParseDirtyPageTable(tablebuf,0x48,&ti,dp,2,&parsed_count)==0&&parsed_count==1&&dp[0].slot_index==0&&dp[0].oldest_lsn==0x3000&&dp[0].vcn==8&&dp[0].page_lcns[0]==1,"parse dirty page checkpoint table");
    memset(tablebuf,0,sizeof tablebuf);p16(tablebuf,0x28);p16(tablebuf+2,1);p16(tablebuf+4,1);p32(tablebuf+0x18,0xFFFFFFFFu);p32(tablebuf+0x1C,0x80);p32(tablebuf+0x20,0x5678);p64(tablebuf+0x28,0x5100);tablebuf[0x30]=1;tablebuf[0x31]=2;
    need(NtfsLogParseOpenAttributeTableEx(tablebuf,0x40,1,&ti,oa,2,&parsed_count)==0&&parsed_count==1&&oa[0].attribute_type==0x80&&oa[0].open_lsn==0x5100,"parse modern 0x28 open attribute entry");
    memset(tablebuf,0,sizeof tablebuf);p16(tablebuf,0x30);p16(tablebuf+2,1);p16(tablebuf+4,1);p32(tablebuf+0x18,0xFFFFFFFFu);p32(tablebuf+0x1C,4);p32(tablebuf+0x20,4096);p32(tablebuf+0x24,1);p64(tablebuf+0x28,0x20);p64(tablebuf+0x30,0x5200);p64(tablebuf+0x38,0x12345);
    need(NtfsLogParseDirtyPageTableEx(tablebuf,0x48,1,&ti,dp,2,&parsed_count)==0&&parsed_count==1&&dp[0].slot_index==0&&dp[0].vcn==0x20&&dp[0].oldest_lsn==0x5200&&dp[0].lcn_count==1&&dp[0].page_lcns[0]==0x12345,"parse modern dirty page entry offsets and LCN array");p32(tablebuf+0x24,2);need(NtfsLogParseDirtyPageTableEx(tablebuf,0x48,1,&ti,dp,2,&parsed_count)<0,"reject dirty-page LCN array beyond entry");
    memset(tablebuf,0,sizeof tablebuf);p16(tablebuf,0x28);p16(tablebuf+2,1);p16(tablebuf+4,1);p32(tablebuf+0x18,0xFFFFFFFFu);tablebuf[0x1C]=2;p64(tablebuf+0x20,0x4000);p64(tablebuf+0x28,0x3F00);p64(tablebuf+0x30,0x3E00);p32(tablebuf+0x38,2);p32(tablebuf+0x3C,64);
    NTFS_LOG_TRANSACTION_ENTRY te[2];need(NtfsLogParseTransactionTable(tablebuf,0x40,&ti,te,2,&parsed_count)==0&&parsed_count==1&&te[0].state==NTFS_LOG_TX_PREPARED&&te[0].undo_next_lsn==0x3E00,"parse transaction checkpoint table");
    p16(tablebuf+2,2);need(NtfsLogParseTransactionTable(tablebuf,0x40,&ti,te,2,&parsed_count)<0,"reject truncated transaction table");p16(tablebuf+2,1);tablebuf[0x1C]=4;need(NtfsLogParseTransactionTable(tablebuf,0x40,&ti,te,2,&parsed_count)<0,"reject unknown transaction state");

    NTFS_LOG_DIRTY_PAGE redo_dirty[2]={{0}};NTFS_LOG_TRANSACTION_ENTRY redo_tx[2]={{0}};uint64_t redo_lsn=0;
    redo_dirty[0].oldest_lsn=0x3500;redo_dirty[1].oldest_lsn=0x3300;redo_tx[0].first_lsn=0x3400;
    need(NtfsLogSelectRedoLsn(0x3600,redo_dirty,2,redo_tx,1,0x5000,&redo_lsn)==0&&redo_lsn==0x3300,"select earliest dirty-page redo LSN");
    redo_tx[0].first_lsn=0x6000;need(NtfsLogSelectRedoLsn(0x3600,redo_dirty,2,redo_tx,1,0x5000,&redo_lsn)<0,"reject transaction LSN beyond log end");
    uint8_t dump[128]={0},dump_out[128];uint32_t dump_len=0;NTFS_LOG_RECORD_INFO dump_info={0};
    dump_info.record_type=1;dump_info.client_data_length=64;dump_info.this_lsn=0x1800;
    p16(dump,NTFS_LOG_OP_OPEN_ATTRIBUTE_TABLE_DUMP);p16(dump+2,NTFS_LOG_OP_NOOP);p16(dump+4,40);p16(dump+6,24);
    p16(dump+40,0x30);p16(dump+42,0);p16(dump+44,0);
    need(NtfsLogExtractTableDump(dump,64,&dump_info,NTFS_LOG_OP_OPEN_ATTRIBUTE_TABLE_DUMP,dump_out,sizeof dump_out,&dump_len)==0&&dump_len==24,"extract checkpoint open-attribute dump");
    need(NtfsLogExtractTableDump(dump,64,&dump_info,NTFS_LOG_OP_DIRTY_PAGE_TABLE_DUMP,dump_out,sizeof dump_out,&dump_len)<0,"reject wrong checkpoint dump operation");
    p16(dump+6,23);need(NtfsLogExtractTableDump(dump,64,&dump_info,NTFS_LOG_OP_OPEN_ATTRIBUTE_TABLE_DUMP,dump_out,sizeof dump_out,&dump_len)<0,"reject table dump whose declared redo length truncates its table");
    uint8_t names[16]={0};p16(names,0x18);p16(names+2,4);p16(names+4,'T');p16(names+6,'E');p16(names+8,0);p16(names+10,0);
    uint32_t name_count=0;need(NtfsLogValidateAttributeNamesDump(names,12,0x48,0x30,&name_count)==0&&name_count==1,"validate checkpoint attribute-name list");
    p16(names,0x19);need(NtfsLogValidateAttributeNamesDump(names,12,0x48,0x30,&name_count)<0,"reject misaligned attribute-name table reference");
    uint8_t restart[4096];NTFS_LOG_RESTART_INFO ri;make_restart(restart);
    need(NtfsLogParseRestartPage(restart,sizeof restart,512,&ri)==0,"valid restart page");
    need(ri.current_lsn==0x1000&&ri.ntfs_client_index==0&&ri.ntfs_restart_lsn==0x900,"restart LSN and NTFS client");
    need(ri.clean&&ri.file_size==1024u*1024u&&ri.record_header_length==0x30,"restart parameters");
    need(NTFS_LOG_CLIENT_RECORD_SIZE==0xA0u,"LFS client record uses 0xA0-byte stride");
    memcpy(bad,restart,sizeof bad);p16(bad+0x50+20,0xD0);need(NtfsLogParseRestartPage(bad,sizeof bad,512,&ri)<0,"reject undersized client array");

    uint64_t logoff=0;need(NtfsLogLsnToOffset(0x1000,47,1024u*1024u,&logoff)==0&&logoff==0x8000,"LSN to circular log offset");need(NtfsLogLsnToOffset(0xFFFFFFFFFFFFFFFFULL,47,65536u,&logoff)<0,"reject out-of-range LSN offset");
    uint8_t bad[4096];memcpy(bad,restart,sizeof bad);p16(bad+511,0x1234);
    need(NtfsLogParseRestartPage(bad,sizeof bad,512,&ri)<0,"reject torn restart sector");
    memcpy(bad,restart,sizeof bad);p32(bad+16,2048);
    need(NtfsLogParseRestartPage(bad,sizeof bad,512,&ri)<0,"reject invalid system page size");
    memcpy(bad,restart,sizeof bad);p16(bad+0x50+22,0xFFFF);
    need(NtfsLogParseRestartPage(bad,sizeof bad,512,&ri)<0,"reject out-of-range client array");

    uint8_t page[4096]={0};memcpy(page,"RCRD",4);fixup_page(page,sizeof page,0x28);p64(page+8,0x2000);p32(page+16,1);p16(page+20,1);p16(page+22,1);p16(page+24,0x40);p64(page+32,0x2000);
    NTFS_LOG_RECORD_PAGE_INFO pi;need(NtfsLogParseRecordPage(page,sizeof page,512,&pi)==0,"valid record page");
    need(pi.page_count==1&&pi.page_position==1&&pi.next_record_offset==0x40,"record page fields");
    p16(page+24,0x20);need(NtfsLogParseRecordPage(page,sizeof page,512,&pi)<0,"reject record offset into USA");

    memlog ml;for(uint32_t i=0;i<64;i++)ml.bytes[i]=(uint8_t)i;
    uint8_t wrapped[12],too_big[49];
    need(NtfsLogReadCircular(test_memread,&ml,64,16,60,12,wrapped)==0,"circular log read wraps");
    need(wrapped[0]==60&&wrapped[3]==63&&wrapped[4]==16&&wrapped[11]==23,"circular read skips restart area");
    need(NtfsLogReadCircular(test_memread,&ml,64,16,60,49,too_big)<0,"reject oversized circular read");
    uint8_t fixed[4096]={0};memcpy(fixed,"RCRD",4);fixup_page(fixed,sizeof fixed,0x28);
    p16(fixed+0x2A,0x1111);p16(fixed+0x2C,0x2222);p16(fixed+0x2E,0x3333);
    need(NtfsLogApplyUsaFixups(fixed,sizeof fixed,512)==0,"apply USA fixups");
    need(fixed[510]==0x11&&fixed[511]==0x11&&fixed[1022]==0x22&&fixed[1023]==0x22,"restore sector trailers");
    uint8_t mp1[4096]={0},mp2[4096]={0},assembled[64],split_record[52];NTFS_LOG_RECORD_PAGE_INFO mpi[2];uint32_t assembled_len=0;
    memcpy(mp1,"RCRD",4);memcpy(mp2,"RCRD",4);fixup_page(mp1,4096,0x28);fixup_page(mp2,4096,0x28);
    p16(mp1+20,2);p16(mp1+22,1);p16(mp1+24,0x4A);p16(mp2+20,2);p16(mp2+22,2);p16(mp2+24,0x64);
    make_record(split_record,91,0x5100,0x5000);memcpy(mp1+0x40,split_record,10);memcpy(mp2+0x40,split_record+10,42);
    need(NtfsLogParseRecordPage(mp1,sizeof mp1,512,&mpi[0])==0&&NtfsLogParseRecordPage(mp2,sizeof mp2,512,&mpi[1])==0,"parse multipage descriptors");
    const uint8_t *mpages[2]={mp1,mp2};
    need(NtfsLogAssembleRecordPages(mpages,mpi,2,512,0x30,1,0x40,assembled,sizeof assembled,&assembled_len)==0&&assembled_len==52,"assemble multipage record");
    need(!memcmp(assembled,split_record,52),"multipage bytes match");
    p16(mp2+22,1);need(NtfsLogParseRecordPage(mp2,sizeof mp2,512,&mpi[1])==0&&NtfsLogAssembleRecordPages(mpages,mpi,2,512,0x30,1,0x40,assembled,sizeof assembled,&assembled_len)<0,"reject bad multipage sequence");


    bigmemlog disklog;memset(&disklog,0,sizeof disklog);uint8_t *diskpage=disklog.bytes+0x8000;
    memcpy(diskpage,"RCRD",4);p64(diskpage+8,0x1008);p32(diskpage+16,1);p16(diskpage+20,1);p16(diskpage+22,1);p16(diskpage+24,0x80);p64(diskpage+32,0x1008);
    make_record(diskpage+0x40,91,0x1008,0);fixup_page(diskpage,4096,0x28);
    uint8_t page_scratch[4096],record_out[128];uint32_t record_out_len=0;NTFS_LOG_RECORD_INFO read_info;
    need(NtfsLogReadRecord(test_bigread,&disklog,sizeof disklog.bytes,0x2000,0x1008,51,4096,512,0x30,1,page_scratch,sizeof page_scratch,record_out,sizeof record_out,&record_out_len,&read_info)==0,"read actual LFS record by LSN");
    need(record_out_len==52&&read_info.this_lsn==0x1008&&!memcmp(record_out+0x30,"DATA",4),"record reader returns validated client payload");


    memset(&disklog,0,sizeof disklog.bytes);uint8_t *first_page=disklog.bytes+0x8000,*second_page=disklog.bytes+0x9000;
    memcpy(first_page,"RCRD",4);p64(first_page+8,0x1008);p16(first_page+20,2);p16(first_page+22,1);p16(first_page+24,0x80);
    p64(first_page+32,0);p64(first_page+0x40,0x1008);p64(first_page+0x48,0);p64(first_page+0x50,0);p32(first_page+0x58,32);p16(first_page+0x5C,1);p16(first_page+0x5E,0);p32(first_page+0x60,1);p32(first_page+0x64,92);p16(first_page+0x68,1);
    for(uint32_t i=0;i<16;i++)first_page[0x70+i]=(uint8_t)i;
    memcpy(second_page,"RCRD",4);p64(second_page+8,0x1008);p32(second_page+16,1);p16(second_page+20,2);p16(second_page+22,2);p16(second_page+24,0x50);p64(second_page+32,0x1008);
    for(uint32_t i=0;i<16;i++)second_page[0x40+i]=(uint8_t)(i+16u);
    fixup_page(first_page,4096,0x28);fixup_page(second_page,4096,0x28);
    need(NtfsLogReadRecord(test_bigread,&disklog,sizeof disklog.bytes,0x2000,0x1008,51,4096,512,0x30,1,page_scratch,sizeof page_scratch,record_out,sizeof record_out,&record_out_len,&read_info)==0,"read multipage LFS record across log pages");
    need(record_out_len==0x50&&record_out[0x30]==0&&record_out[0x3F]==15&&record_out[0x40]==16&&record_out[0x4F]==31,"multipage record payload ordering");

    uint8_t raw[64];NTFS_LOG_RECORD_INFO r;make_record(raw,77,0x3000,0x2F00);
    need(NtfsLogParseRecordHeader(raw,sizeof raw,0x30,1,&r)==0,"valid LFS record header");
    need(r.transaction_id==77&&r.client_previous_lsn==0x2F00&&r.total_length==0x34,"record transaction metadata");
    need(NtfsLogParseRecordHeader(raw,0x31,0x30,1,&r)<0,"reject truncated record payload");
    p16(raw+30,1);need(NtfsLogParseRecordHeader(raw,sizeof raw,0x30,1,&r)<0,"reject invalid client index");

    NTFS_LOG_TRACKER tracker;NtfsLogTrackerInitialize(&tracker);make_record(raw,77,0x3000,0x2F00);
    need(NtfsLogParseRecordHeader(raw,sizeof raw,0x30,1,&r)==0&&NtfsLogTrackRecord(&tracker,&r)==0,"track first transaction record");
    make_record(raw,77,0x3100,0x3000);
    need(NtfsLogParseRecordHeader(raw,sizeof raw,0x30,1,&r)==0&&NtfsLogTrackRecord(&tracker,&r)==0,"track transaction continuation");
    need(tracker.transaction_count==1&&tracker.record_count==2&&tracker.transactions[0].first_lsn==0x3000&&tracker.transactions[0].last_lsn==0x3100,"transaction chain summary");
    need(NtfsLogTrackRecord(&tracker,&r)<0,"reject duplicate last LSN");
    NTFS_LOG_OPERATION ops[5];uint8_t payload[5][48];
    make_operation(&ops[0],payload[0],10,0x4000,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE);
    make_operation(&ops[1],payload[1],10,0x4100,NTFS_LOG_OP_COMMIT_TRANSACTION,NTFS_LOG_OP_NOOP);
    make_operation(&ops[2],payload[2],20,0x4200,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE);
    make_operation(&ops[3],payload[3],20,0x4300,NTFS_LOG_OP_NOOP,NTFS_LOG_OP_NOOP);
    make_operation(&ops[4],payload[4],30,0x4400,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE);
    NTFS_LOG_TX_STATE txs[8];uint32_t tx_count=0;
    need(NtfsLogBuildTransactionStates(ops,5,txs,8,&tx_count)==0&&tx_count==3,"reconstruct transaction states");
    replay_trace trace={0};
    need(NtfsLogReplayOperations(ops,5,trace_apply,&trace)==0,"redo all history and undo incomplete transactions");
    need(trace.count==5&&trace.lsn[0]==0x4000&&!trace.undo[0]&&trace.lsn[1]==0x4200&&!trace.undo[1]&&trace.lsn[2]==0x4400&&!trace.undo[2]&&trace.lsn[3]==0x4400&&trace.undo[3]&&trace.lsn[4]==0x4200&&trace.undo[4],"redo history forward and undo losers reverse");
    uint8_t comp_data[40]={0};p16(comp_data,NTFS_LOG_OP_COMPENSATION);p16(comp_data+2,NTFS_LOG_OP_NOOP);
    NTFS_LOG_RECORD_INFO cr={0};cr.record_type=1;cr.transaction_id=20;cr.this_lsn=0x4300;cr.client_undo_next_lsn=0;cr.client_data_length=40;
    NTFS_LOG_OPERATION comp;need(NtfsLogDecodeOperation(comp_data,40,&cr,&comp)==0,"decode compensation log record");
    ops[3]=comp;trace.count=0;
    need(NtfsLogReplayOperations(ops,5,trace_apply,&trace)==0,"redo compensation and continue undo");
    need(trace.count==5&&trace.lsn[2]==0x4300&&!trace.undo[2]&&trace.lsn[4]==0x4400&&trace.undo[4],"compensation record redo and undo-next chain");
    NTFS_LOG_OPERATION prepared_ops[2];uint8_t prepared_payload[2][48];make_operation(&prepared_ops[0],prepared_payload[0],51,0x6000,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE);make_operation(&prepared_ops[1],prepared_payload[1],51,0x6100,NTFS_LOG_OP_PREPARE_TRANSACTION,NTFS_LOG_OP_NOOP);trace.count=0;need(NtfsLogReplayOperations(prepared_ops,2,trace_apply,&trace)==0&&trace.count==1&&trace.lsn[0]==0x6000&&!trace.undo[0],"prepared transaction is not undone");
    uint8_t invalid_data[48];make_op_data(invalid_data,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE);
    p16(invalid_data+4,47);p16(invalid_data+6,4);NTFS_LOG_RECORD_INFO ir={0};ir.record_type=1;ir.transaction_id=1;ir.this_lsn=1;ir.client_data_length=48;
    need(NtfsLogDecodeOperation(invalid_data,48,&ir,&comp)<0,"reject operation data bounds");
    NTFS_LOG_OPERATION resolved[3];uint8_t resolved_data[3][48];
    make_operation(&resolved[0],resolved_data[0],40,0x5000,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE,NTFS_LOG_OP_UPDATE_RESIDENT_VALUE);
    make_operation(&resolved[1],resolved_data[1],40,0x5100,NTFS_LOG_OP_COMMIT_TRANSACTION,NTFS_LOG_OP_NOOP);
    make_operation(&resolved[2],resolved_data[2],40,0x5200,NTFS_LOG_OP_FORGET_TRANSACTION,NTFS_LOG_OP_NOOP);
    trace.count=0;need(NtfsLogReplayOperations(resolved,3,trace_apply,&trace)==0,"replay forgotten transaction");
    need(trace.count==1&&trace.lsn[0]==0x5000&&!trace.undo[0],"forgotten transaction is not undone");
    NTFS_LOG_OPERATION disorder[2]={ops[1],ops[0]};NTFS_LOG_TX_STATE disorder_state[4];uint32_t disorder_count=0;
    need(NtfsLogBuildTransactionStates(disorder,2,disorder_state,4,&disorder_count)<0,"reject non-monotonic LSN stream");
    puts("NTFS LOG RECOVERY ENGINE TEST PASS");
    return 0;
}
