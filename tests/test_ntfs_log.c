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
    p32(a+16,47);p16(a+20,0xD0);p16(a+22,0x30);p64(a+24,1024u*1024u);p32(a+32,0);p16(a+36,0x30);p16(a+38,0x80);p32(a+40,7);
    uint8_t*c=a+0x30;p64(c,0x800);p64(c+8,0x900);p16(c+16,NTFS_LOG_NO_CLIENT);p16(c+18,NTFS_LOG_NO_CLIENT);p16(c+20,1);p32(c+28,8);memcpy(c+32,"N\0T\0F\0S\0",8);
}
static void make_record(uint8_t*p,uint32_t tx,uint64_t lsn,uint64_t prev){
    memset(p,0,64);p64(p,lsn);p64(p+8,prev);p64(p+16,0);p32(p+24,4);p16(p+28,1);p16(p+30,0);p32(p+32,1);p32(p+36,tx);p16(p+40,0);memcpy(p+48,"DATA",4);
}
int main(void){
    uint8_t restart[4096];NTFS_LOG_RESTART_INFO ri;make_restart(restart);
    need(NtfsLogParseRestartPage(restart,sizeof restart,512,&ri)==0,"valid restart page");
    need(ri.current_lsn==0x1000&&ri.ntfs_client_index==0&&ri.ntfs_restart_lsn==0x900,"restart LSN and NTFS client");
    need(ri.clean&&ri.file_size==1024u*1024u&&ri.record_header_length==0x30,"restart parameters");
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
    puts("NTFS LOG STRUCTURAL TEST PASS");
    return 0;
}
