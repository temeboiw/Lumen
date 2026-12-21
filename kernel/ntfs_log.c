/* Bounded NTFS $LogFile/LFS structural parser. Recovery and replay are Phase 5.2/5.3. */
#include "../include/ntfs_log.h"

static uint16_t log_u16(const uint8_t *p){return (uint16_t)p[0]|((uint16_t)p[1]<<8);}
static uint32_t log_u32(const uint8_t *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static uint64_t log_u64(const uint8_t *p){return (uint64_t)log_u32(p)|((uint64_t)log_u32(p+4)<<32);}
static int log_power2(uint32_t n){return n>=512u&&(n&(n-1u))==0;}
static int log_equal(const uint8_t *a,const uint8_t *b,uint32_t n){for(uint32_t i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static void log_zero(void *p,uint32_t n){uint8_t *b=(uint8_t*)p;for(uint32_t i=0;i<n;i++)b[i]=0;}
static int log_usa_valid(const uint8_t *p,uint32_t length,uint32_t sector,uint32_t usa_off,uint32_t usa_count){
    if(!p||!log_power2(sector)||length<sector||length%sector||usa_count!=length/sector+1u||usa_off<8u||
       usa_off>length||usa_count>(length-usa_off)/2u)return 0;
    uint16_t seq=log_u16(p+usa_off);
    for(uint32_t i=1;i<usa_count;i++)if(log_u16(p+i*sector-2u)!=seq)return 0;
    return 1;
}
int NtfsLogParseRestartPage(const uint8_t *p,uint32_t length,uint32_t sector,NTFS_LOG_RESTART_INFO *o){
    if(!p||!o||length<512u||length>65536u||!log_power2(length)||!log_power2(sector)||length%sector||!log_equal(p,(const uint8_t*)"RSTR",4))return -1;
    uint32_t usa_off=log_u16(p+4),usa_count=log_u16(p+6);
    if(usa_off<0x20u||!log_usa_valid(p,length,sector,usa_off,usa_count))return -1;
    uint32_t system=log_u32(p+16),logpage=log_u32(p+20);
    uint16_t restart=log_u16(p+24),minor=log_u16(p+26),major=log_u16(p+28);
    if(system!=length||!log_power2(system)||!log_power2(logpage)||logpage<sector||logpage>65536u||
       (major!=1u)||(minor>1u)||restart<usa_off+usa_count*2u||(restart&7u)||restart>length-0x2Cu)return -1;
    const uint8_t *a=p+restart;
    uint16_t clients=log_u16(a+8),free_list=log_u16(a+10),in_use=log_u16(a+12),area_flags=log_u16(a+14);
    uint32_t seqbits=log_u32(a+16);uint16_t area_len=log_u16(a+20),client_off=log_u16(a+22);
    uint64_t file_size=log_u64(a+24);uint32_t last_len=log_u32(a+32);
    uint16_t rec_header=log_u16(a+36),data_off=log_u16(a+38);uint32_t revision=log_u32(a+40);
    if(!clients||clients>NTFS_LOG_MAX_CLIENTS||(free_list!=NTFS_LOG_NO_CLIENT&&free_list>=clients)||
       (in_use!=NTFS_LOG_NO_CLIENT&&in_use>=clients)||client_off<0x2Cu||(client_off&7u)||
       area_len<client_off||area_len>length-restart||clients>(area_len-client_off)/0xA0u||restart>length-area_len||(area_flags&~3u)||
       !file_size||file_size<(uint64_t)system*2u||seqbits<3u||seqbits>63u||
       rec_header<0x30u||rec_header>256u||data_off<rec_header||data_off>=logpage)return -1;
    log_zero(o,(uint32_t)sizeof(*o));o->chkdsk_lsn=log_u64(p+8);o->system_page_size=system;o->log_page_size=logpage;
    o->restart_offset=restart;o->minor_version=minor;o->major_version=major;o->current_lsn=log_u64(a);
    o->log_clients=clients;o->client_free_list=free_list;o->client_in_use_list=in_use;o->flags=area_flags;
    o->seq_number_bits=seqbits;o->restart_area_length=area_len;o->client_array_offset=client_off;o->file_size=file_size;
    o->last_lsn_data_length=last_len;o->record_header_length=rec_header;o->log_page_data_offset=data_off;o->revision=revision;
    o->ntfs_client_index=UINT32_MAX;
    for(uint32_t i=0;i<clients;i++){
        const uint8_t *c=a+client_off+i*0xA0u;uint32_t name_len=log_u32(c+28);
        if(name_len>128u||(name_len&1u)||((log_u16(c+16)!=NTFS_LOG_NO_CLIENT)&&log_u16(c+16)>=clients)||((log_u16(c+18)!=NTFS_LOG_NO_CLIENT)&&log_u16(c+18)>=clients))return -1;
        if(name_len>=8u&&name_len<=128u){
            static const uint8_t ntfs_name[8]={'N',0,'T',0,'F',0,'S',0};
            if(log_equal(c+32,ntfs_name,8)){if(o->ntfs_client_index!=UINT32_MAX)return -1;o->ntfs_client_index=i;o->ntfs_oldest_lsn=log_u64(c);o->ntfs_restart_lsn=log_u64(c+8);}
        }
    }
    o->client_count=clients;o->clean=(area_flags&NTFS_LOG_RESTART_CLEAN)!=0;
    if(in_use!=NTFS_LOG_NO_CLIENT&&o->ntfs_client_index==UINT32_MAX)return -1;
    return 0;
}
int NtfsLogParseRecordPage(const uint8_t *p,uint32_t length,uint32_t sector,NTFS_LOG_RECORD_PAGE_INFO *o){
    if(!p||!o||length<512u||length>65536u||!log_power2(length)||!log_equal(p,(const uint8_t*)"RCRD",4)||log_u16(p+4)<0x28u||!log_usa_valid(p,length,sector,log_u16(p+4),log_u16(p+6)))return -1;
    uint16_t next=log_u16(p+24),data_off=(uint16_t)(log_u16(p+4)+log_u16(p+6)*2u);
    if(next<data_off||next>length||(next&7u))return -1;
    o->usa_offset=log_u16(p+4);o->usa_count=log_u16(p+6);o->last_lsn=log_u64(p+8);o->flags=log_u32(p+16);
    o->page_count=log_u16(p+20);o->page_position=log_u16(p+22);o->next_record_offset=next;o->last_end_lsn=log_u64(p+32);
    if(!o->page_count||!o->page_position||o->page_position>o->page_count||(o->flags&~1u))return -1;
    return 0;
}
int NtfsLogParseRecordHeader(const uint8_t *p,uint32_t available,uint16_t header_length,uint16_t clients,NTFS_LOG_RECORD_INFO *o){
    if(!p||!o||header_length<0x30u||header_length>256u||available<header_length||!clients)return -1;
    uint32_t data_len=log_u32(p+24),type=log_u32(p+32);uint16_t client=log_u16(p+30),flags=log_u16(p+40);
    if(data_len>available-header_length||client>=clients||(type!=1u&&type!=2u)||(flags&~1u))return -1;
    o->this_lsn=log_u64(p);o->client_previous_lsn=log_u64(p+8);o->client_undo_next_lsn=log_u64(p+16);
    o->client_data_length=data_len;o->client_sequence=log_u16(p+28);o->client_index=client;o->record_type=type;
    o->transaction_id=log_u32(p+36);o->flags=flags;o->header_length=header_length;o->total_length=header_length+data_len;
    if(!o->this_lsn||(!o->transaction_id&&type==1u))return -1;
    return 0;
}
void NtfsLogTrackerInitialize(NTFS_LOG_TRACKER *t){if(t){uint8_t *p=(uint8_t*)t;for(uint32_t i=0;i<sizeof(*t);i++)p[i]=0;}}
int NtfsLogTrackRecord(NTFS_LOG_TRACKER *t,const NTFS_LOG_RECORD_INFO *r){
    if(!t||!r||!r->this_lsn||r->record_type!=1u||!r->transaction_id)return -1;
    NTFS_LOG_TRANSACTION *slot=0,*free_slot=0;
    for(uint32_t i=0;i<NTFS_LOG_MAX_TRANSACTIONS;i++){
        NTFS_LOG_TRANSACTION *x=&t->transactions[i];
        if(x->used&&x->transaction_id==r->transaction_id){slot=x;break;}
        if(!x->used&&!free_slot)free_slot=x;
    }
    if(!slot){if(!free_slot)return -1;slot=free_slot;slot->used=1;slot->transaction_id=r->transaction_id;slot->first_lsn=r->this_lsn;t->transaction_count++;}
    if(slot->last_lsn==r->this_lsn)return -1;
    slot->last_lsn=r->this_lsn;slot->previous_lsn=r->client_previous_lsn;slot->undo_next_lsn=r->client_undo_next_lsn;
    slot->record_count++;t->record_count++;return 0;
}
