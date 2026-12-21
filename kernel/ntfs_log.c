/* Bounded NTFS $LogFile/LFS parser and transaction redo/undo planning engine. */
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
int NtfsLogLsnToOffset(uint64_t lsn,uint32_t seqbits,uint64_t size,uint64_t *offset){
    if(!offset||seqbits<3u||seqbits>63u||!size)return -1;
    uint32_t offbits=64u-seqbits;uint64_t mask=(1ULL<<offbits)-1u;uint64_t off=(lsn&mask)<<3;
    if(off>=size)return -1;*offset=off;return 0;
}
int NtfsLogParseRestartPage(const uint8_t *p,uint32_t length,uint32_t sector,NTFS_LOG_RESTART_INFO *o){
    if(!p||!o||length<512u||length>65536u||!log_power2(length)||!log_power2(sector)||length%sector||!log_equal(p,(const uint8_t*)"RSTR",4))return -1;
    uint32_t usa_off=log_u16(p+4),usa_count=log_u16(p+6);
    if(usa_off<0x20u||!log_usa_valid(p,length,sector,usa_off,usa_count))return -1;
    uint32_t system=log_u32(p+16),logpage=log_u32(p+20);
    uint16_t restart=log_u16(p+24),minor=log_u16(p+26),major=log_u16(p+28);
    if(system!=length||!log_power2(system)||!log_power2(logpage)||logpage<sector||logpage>65536u||
       (major<1u||major>2u)||(major==1u&&minor==0u)||restart<usa_off+usa_count*2u||(restart&7u)||restart>length-0x2Cu)return -1;
    const uint8_t *a=p+restart;
    uint16_t clients=log_u16(a+8),free_list=log_u16(a+10),in_use=log_u16(a+12),area_flags=log_u16(a+14);
    uint32_t seqbits=log_u32(a+16);uint16_t area_len=log_u16(a+20),client_off=log_u16(a+22);
    uint64_t file_size=log_u64(a+24);uint32_t last_len=log_u32(a+32);
    uint16_t rec_header=log_u16(a+36),data_off=log_u16(a+38);uint32_t revision=log_u32(a+40);
    uint32_t expected_seq=67u;for(uint64_t fs=file_size;fs>1u;fs>>=1)expected_seq--;if(seqbits!=expected_seq)return -1;
    if(!clients||clients>NTFS_LOG_MAX_CLIENTS||(free_list!=NTFS_LOG_NO_CLIENT&&free_list>=clients)||
       (in_use!=NTFS_LOG_NO_CLIENT&&in_use>=clients)||client_off<0x40u||(client_off&7u)||
       area_len<client_off||area_len>length-restart||clients>(area_len-client_off)/NTFS_LOG_CLIENT_RECORD_SIZE||restart>length-area_len||(area_flags&~3u)||
       !file_size||file_size<(uint64_t)system*2u||seqbits<3u||seqbits>63u||
       rec_header<0x30u||rec_header>256u||data_off<rec_header||data_off>=logpage)return -1;
    log_zero(o,(uint32_t)sizeof(*o));o->chkdsk_lsn=log_u64(p+8);o->system_page_size=system;o->log_page_size=logpage;
    o->restart_offset=restart;o->minor_version=minor;o->major_version=major;o->current_lsn=log_u64(a);
    o->log_clients=clients;o->client_free_list=free_list;o->client_in_use_list=in_use;o->flags=area_flags;
    o->seq_number_bits=seqbits;o->restart_area_length=area_len;o->client_array_offset=client_off;o->file_size=file_size;
    o->last_lsn_data_length=last_len;o->record_header_length=rec_header;o->log_page_data_offset=data_off;o->revision=revision;
    o->ntfs_client_index=UINT32_MAX;
    for(uint32_t i=0;i<clients;i++){
        const uint8_t *c=a+client_off+i*NTFS_LOG_CLIENT_RECORD_SIZE;uint32_t name_len=log_u32(c+28);
        if(name_len>128u||(name_len&1u)||((log_u16(c+16)!=NTFS_LOG_NO_CLIENT)&&log_u16(c+16)>=clients)||((log_u16(c+18)!=NTFS_LOG_NO_CLIENT)&&log_u16(c+18)>=clients))return -1;
        if(name_len>=8u&&name_len<=128u){
            static const uint8_t ntfs_name[8]={'N',0,'T',0,'F',0,'S',0};
            if(log_equal(c+32,ntfs_name,8)){if(o->ntfs_client_index!=UINT32_MAX)return -1;o->ntfs_client_index=i;o->ntfs_oldest_lsn=log_u64(c);o->ntfs_restart_lsn=log_u64(c+8);o->ntfs_client_sequence=log_u16(c+20);}
        }
    }
    o->client_count=clients;o->clean=(area_flags&NTFS_LOG_RESTART_CLEAN)!=0;
    if(in_use!=NTFS_LOG_NO_CLIENT&&o->ntfs_client_index==UINT32_MAX)return -1;
    return 0;
}
int NtfsLogParseRecordPage(const uint8_t *p,uint32_t length,uint32_t sector,NTFS_LOG_RECORD_PAGE_INFO *o){
    if(!p||!o||length<512u||length>65536u||!log_power2(length)||!log_equal(p,(const uint8_t*)"RCRD",4)||log_u16(p+4)<0x28u||!log_usa_valid(p,length,sector,log_u16(p+4),log_u16(p+6)))return -1;
    uint16_t next=log_u16(p+24),data_off=(uint16_t)((log_u16(p+4)+log_u16(p+6)*2u+7u)&~7u);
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


int NtfsLogValidateOperation(const NTFS_LOG_OPERATION *o){
    uint32_t header;
    if(!o||!o->lsn||o->redo_operation>NTFS_LOG_OP_MAX||o->undo_operation>NTFS_LOG_OP_MAX||o->lcns_follow>8u)return -1;
    header=0x20u+((o->lcns_follow?o->lcns_follow:1u)*8u);
    if(o->redo_operation==NTFS_LOG_OP_NOOP||o->redo_operation==NTFS_LOG_OP_COMPENSATION||o->redo_operation==NTFS_LOG_OP_PREPARE_TRANSACTION||o->redo_operation==NTFS_LOG_OP_COMMIT_TRANSACTION||o->redo_operation==NTFS_LOG_OP_FORGET_TRANSACTION||o->redo_operation==NTFS_LOG_OP_END_TOP_LEVEL||o->redo_operation==NTFS_LOG_OP_OPEN_NONRESIDENT_ATTRIBUTE||o->redo_operation==NTFS_LOG_OP_OPEN_ATTRIBUTE_TABLE_DUMP||o->redo_operation==NTFS_LOG_OP_ATTRIBUTE_NAMES_DUMP||o->redo_operation==NTFS_LOG_OP_DIRTY_PAGE_TABLE_DUMP||o->redo_operation==NTFS_LOG_OP_TRANSACTION_TABLE_DUMP)return o->undo_operation==NTFS_LOG_OP_NOOP?0:-1;
    if(o->redo_offset<header||o->undo_offset<header||o->redo_offset>o->client_data_length||o->redo_length>o->client_data_length-o->redo_offset||
       o->undo_offset>o->client_data_length||o->undo_length>o->client_data_length-o->undo_offset)return -1;
    if(o->redo_length&&!o->redo_operation)return -1;
    if(o->undo_length&&!o->undo_operation)return -1;
    return 0;
}
int NtfsLogDecodeOperation(const uint8_t *p,uint32_t length,const NTFS_LOG_RECORD_INFO *r,NTFS_LOG_OPERATION *o){
    if(!p||!r||!o||length<0x28u||length!=r->client_data_length||r->record_type!=1u)return -1;
    log_zero(o,(uint32_t)sizeof(*o));o->lsn=r->this_lsn;o->previous_lsn=r->client_previous_lsn;o->undo_next_lsn=r->client_undo_next_lsn;
    o->transaction_id=r->transaction_id;o->client_data=p;o->client_data_length=length;
    o->redo_operation=log_u16(p);o->undo_operation=log_u16(p+2);
    if(o->redo_operation>NTFS_LOG_OP_MAX||o->undo_operation>NTFS_LOG_OP_MAX)return -1;
    o->redo_offset=log_u16(p+4);o->redo_length=log_u16(p+6);o->undo_offset=log_u16(p+8);o->undo_length=log_u16(p+10);
    o->target_attribute=log_u16(p+12);o->lcns_follow=log_u16(p+14);o->record_offset=log_u16(p+16);
    o->attribute_offset=log_u16(p+18);o->cluster_offset=log_u16(p+20);o->target_vcn=log_u64(p+24);
    if(o->lcns_follow>8u||length<0x20u+(o->lcns_follow?o->lcns_follow:1u)*8u)return -1;
    for(uint32_t i=0;i<o->lcns_follow;i++)o->page_lcns[i]=log_u64(p+0x20u+i*8u);
    return NtfsLogValidateOperation(o);
}
static NTFS_LOG_TX_STATE *log_find_tx(NTFS_LOG_TX_STATE *s,uint32_t cap,uint32_t id){
    for(uint32_t i=0;i<cap;i++)if(s[i].used&&s[i].transaction_id==id)return &s[i];
    return 0;
}
int NtfsLogBuildTransactionStates(const NTFS_LOG_OPERATION *ops,uint32_t count,NTFS_LOG_TX_STATE *states,uint32_t cap,uint32_t *out_count){
    if((!ops&&count)||!states||!cap||cap>UINT32_MAX/(uint32_t)sizeof(*states)||!out_count)return -1;
    log_zero(states,cap*(uint32_t)sizeof(*states));*out_count=0;uint64_t prior=0;
    for(uint32_t i=0;i<count;i++){
        const NTFS_LOG_OPERATION *o=&ops[i];if(NtfsLogValidateOperation(o)||o->lsn<=prior)return -1;prior=o->lsn;
        if(!o->transaction_id)continue;
        NTFS_LOG_TX_STATE *t=log_find_tx(states,cap,o->transaction_id);
        if(!t){for(uint32_t j=0;j<cap;j++)if(!states[j].used){t=&states[j];break;}if(!t)return -1;t->used=1;t->transaction_id=o->transaction_id;(*out_count)++;}
        if(t->forgotten)return -1;
        if(o->redo_operation==NTFS_LOG_OP_PREPARE_TRANSACTION){if(t->prepared||t->committed)return -1;t->prepared=1;}
        else if(o->redo_operation==NTFS_LOG_OP_COMMIT_TRANSACTION){if(t->committed)return -1;t->committed=1;}
        else if(o->redo_operation==NTFS_LOG_OP_FORGET_TRANSACTION)t->forgotten=1;
        else if(t->committed&&o->redo_operation!=NTFS_LOG_OP_NOOP)return -1;
    }
    return 0;
}
int NtfsLogReplayOperations(const NTFS_LOG_OPERATION *ops,uint32_t count,NTFS_LOG_APPLY apply,void *context){
    if((!ops&&count)||!apply||count>65536u)return -1;
    NTFS_LOG_TX_STATE states[NTFS_LOG_MAX_TRANSACTIONS];uint32_t state_count=0;
    if(NtfsLogBuildTransactionStates(ops,count,states,NTFS_LOG_MAX_TRANSACTIONS,&state_count))return -1;
    /* Repeat history: redo every physical operation in LSN order, including CLRs. */
    for(uint32_t i=0;i<count;i++){
        const NTFS_LOG_OPERATION *o=&ops[i];
        if(o->redo_operation==NTFS_LOG_OP_NOOP||o->redo_operation==NTFS_LOG_OP_END_TOP_LEVEL||
           o->redo_operation==NTFS_LOG_OP_PREPARE_TRANSACTION||o->redo_operation==NTFS_LOG_OP_COMMIT_TRANSACTION||
           o->redo_operation==NTFS_LOG_OP_FORGET_TRANSACTION||
           (o->redo_operation>=NTFS_LOG_OP_OPEN_NONRESIDENT_ATTRIBUTE&&o->redo_operation<=NTFS_LOG_OP_TRANSACTION_TABLE_DUMP))continue;
        if(apply(context,o,0))return -1;
    }
    /* Undo loser transactions in reverse LSN order, honoring each CLR's undo-next LSN. */
    uint64_t skip_lsn[NTFS_LOG_MAX_TRANSACTIONS];log_zero(skip_lsn,sizeof(skip_lsn));
    for(uint32_t n=count;n>0;n--){
        const NTFS_LOG_OPERATION *o=&ops[n-1];
        NTFS_LOG_TX_STATE *t=o->transaction_id?log_find_tx(states,NTFS_LOG_MAX_TRANSACTIONS,o->transaction_id):0;
        uint32_t ti=t?(uint32_t)(t-states):NTFS_LOG_MAX_TRANSACTIONS;
        if(o->redo_operation==NTFS_LOG_OP_COMPENSATION){
            if(t&&!t->committed&&!t->forgotten)skip_lsn[ti]=o->undo_next_lsn?o->undo_next_lsn:UINT64_MAX;
            continue;
        }
        if(!t||t->committed||t->prepared||t->forgotten||o->undo_operation==NTFS_LOG_OP_NOOP||
           o->redo_operation==NTFS_LOG_OP_COMMIT_TRANSACTION||o->redo_operation==NTFS_LOG_OP_FORGET_TRANSACTION||
           (o->redo_operation>=NTFS_LOG_OP_OPEN_NONRESIDENT_ATTRIBUTE&&o->redo_operation<=NTFS_LOG_OP_TRANSACTION_TABLE_DUMP))continue;
        if(skip_lsn[ti]){
            if(skip_lsn[ti]==UINT64_MAX)continue;
            if(o->lsn==skip_lsn[ti]){skip_lsn[ti]=o->undo_next_lsn?o->undo_next_lsn:UINT64_MAX;continue;}
            if(o->lsn<skip_lsn[ti])return -1;
            continue;
        }
        if(apply(context,o,1))return -1;
    }
    for(uint32_t i=0;i<NTFS_LOG_MAX_TRANSACTIONS;i++)if(skip_lsn[i]&&skip_lsn[i]!=UINT64_MAX)return -1;
    return 0;
}


int NtfsLogReadCircular(NTFS_LOG_READ_AT read_at,void *context,uint64_t file_size,uint64_t data_start,uint64_t offset,uint32_t length,void *buffer){
    if(!read_at||(!buffer&&length)||data_start>=file_size||file_size-data_start<512u||offset<data_start||offset>=file_size)return -1;
    uint64_t ring=file_size-data_start;if(length>ring)return -1;
    uint8_t *out=(uint8_t*)buffer;uint64_t pos=offset;
    while(length){uint64_t available=file_size-pos;uint32_t take=length;if((uint64_t)take>available)take=(uint32_t)available;
        if(read_at(context,pos,out,take))return -1;out+=take;length-=take;pos+=take;if(pos==file_size)pos=data_start;}
    return 0;
}
int NtfsLogApplyUsaFixups(uint8_t *page,uint32_t length,uint32_t sector){
    if(!page||length<512u||length>65536u||!log_power2(length)||!log_power2(sector)||length%sector)return -1;
    if(!log_usa_valid(page,length,sector,log_u16(page+4),log_u16(page+6)))return -1;
    uint32_t off=log_u16(page+4),count=log_u16(page+6);
    for(uint32_t i=1;i<count;i++){uint16_t original=log_u16(page+off+i*2u);page[i*sector-2u]=(uint8_t)original;page[i*sector-1u]=(uint8_t)(original>>8);}
    return 0;
}
int NtfsLogAssembleRecordPages(const uint8_t *const *pages,const NTFS_LOG_RECORD_PAGE_INFO *infos,uint32_t page_count,uint32_t sector,uint16_t header_length,uint16_t clients,uint32_t first_offset,uint8_t *out,uint32_t capacity,uint32_t *out_length){
    if(!pages||!infos||!page_count||page_count>256u||!log_power2(sector)||header_length<0x30u||header_length>256u||!clients||!out||!out_length)return -1;
    *out_length=0;uint32_t copied=0,total=0;
    for(uint32_t i=0;i<page_count;i++){
        const uint8_t *p=pages[i];const NTFS_LOG_RECORD_PAGE_INFO *in=&infos[i];
        if(!p||in->page_count!=page_count||in->page_position!=i+1u||in->usa_count<2u)return -1;
        uint32_t page_length=(uint32_t)(in->usa_count-1u)*sector;
        uint32_t data=((uint32_t)in->usa_offset+(uint32_t)in->usa_count*2u+7u)&~7u;
        uint32_t begin=i?data:first_offset,end=in->next_record_offset;
        if(page_length<sector||page_length>65536u||begin<data||begin>end||end>page_length)return -1;
        uint32_t available=end-begin,used=0;
        while(available&&(!total||copied<total)){
            uint32_t take=available;
            if(!total&&take>header_length-copied)take=header_length-copied;
            if(total&&take>total-copied)take=total-copied;
            if(take>capacity-copied)return -1;
            for(uint32_t j=0;j<take;j++)out[copied+j]=p[begin+used+j];
            copied+=take;used+=take;available-=take;
            if(!total&&copied==header_length){uint32_t payload=log_u32(out+24);if(payload>65536u-header_length)return -1;total=(uint32_t)header_length+payload;if(total>capacity)return -1;}
        }
        if(total&&copied==total){NTFS_LOG_RECORD_INFO parsed;if(NtfsLogParseRecordHeader(out,total,header_length,clients,&parsed)||parsed.total_length!=total)return -1;*out_length=total;return 0;}
    }
    return -1;
}


int NtfsLogParseCheckpoint(const uint8_t *p,uint32_t n,NTFS_LOG_CHECKPOINT *o){
    if(!p||!o||n<NTFS_LOG_RESTART_DATA_SIZE)return -1;
    o->major_version=log_u32(p);o->minor_version=log_u32(p+4);o->checkpoint_lsn=log_u64(p+8);
    o->open_attr_lsn=log_u64(p+16);o->attr_names_lsn=log_u64(p+24);o->dirty_pages_lsn=log_u64(p+32);o->transaction_lsn=log_u64(p+40);
    o->open_attr_length=log_u32(p+48);o->attr_names_length=log_u32(p+52);o->dirty_pages_length=log_u32(p+56);o->transaction_length=log_u32(p+60);
    if(o->major_version>1u||o->minor_version>0xFFFFu)return -1;
    if((o->open_attr_length&&!o->open_attr_lsn)||(o->attr_names_length&&!o->attr_names_lsn)||
       (o->dirty_pages_length&&!o->dirty_pages_lsn)||(o->transaction_length&&!o->transaction_lsn))return -1;
    return 0;
}
int NtfsLogParseTableHeader(const uint8_t *p,uint32_t n,NTFS_LOG_TABLE_INFO *o){
    if(!p||!o||n<0x18u)return -1;
    o->entry_size=log_u16(p);o->used=log_u16(p+2);o->total=log_u16(p+4);
    o->free_goal=log_u32(p+12);o->first_free=log_u32(p+16);o->last_free=log_u32(p+20);
    uint64_t bytes=(uint64_t)0x18u+(uint64_t)o->used*o->entry_size;
    if(o->entry_size<4u||o->entry_size>4096u||o->total>o->used||bytes>n||
       o->entry_size+0x18u>n)return -1;
    uint32_t end=(uint32_t)bytes;
    if((o->first_free&& (o->first_free<0x18u||o->first_free>end-4u||(o->first_free-0x18u)%o->entry_size))||
       (o->last_free&&(o->last_free<0x18u||o->last_free>end-4u||(o->last_free-0x18u)%o->entry_size))||
       ((!o->first_free)!=( !o->last_free)))return -1;
    for(uint32_t i=0;i<o->used;i++){
        uint32_t next=log_u32(p+0x18u+i*o->entry_size);
        if(next!=0xFFFFFFFFu&&next&&
           (next<0x18u||next>end-4u||(next-0x18u)%o->entry_size))return -1;
    }
    uint32_t off=o->first_free,last=0,steps=0;
    while(off){
        if(++steps>o->used||off==0xFFFFFFFFu)return -1;
        uint32_t next=log_u32(p+off);
        if(next==0xFFFFFFFFu)return -1;
        last=off;off=next;
    }
    if(last!=o->last_free)return -1;
    return 0;
}
int NtfsLogParseOpenAttributeTableEx(const uint8_t*p,uint32_t n,uint32_t major,NTFS_LOG_TABLE_INFO*t,NTFS_LOG_OPEN_ATTRIBUTE*out,uint32_t cap,uint32_t*count){uint32_t min=major>=1u?0x28u:0x2Cu;if(!p||!t||!count||(!out&&cap)||NtfsLogParseTableHeader(p,n,t)||t->entry_size<min||t->used>cap)return -1;*count=0;for(uint32_t i=0;i<t->used;i++){const uint8_t*e=p+0x18u+i*t->entry_size;if(log_u32(e)!=0xFFFFFFFFu)continue;NTFS_LOG_OPEN_ATTRIBUTE*x=&out[(*count)++];x->slot_index=i;x->file_reference_low=log_u32(e+8);x->file_reference_high=log_u32(e+12);x->open_lsn=log_u64(e+16);x->flags=e[24];x->attribute_type=major>=1u?log_u32(e+4):log_u32(e+28);x->name_length=major>=1u?e[25]:e[32];if(x->name_length>255u||!x->attribute_type||!x->open_lsn)return -1;}return 0;}
int NtfsLogParseOpenAttributeTable(const uint8_t*p,uint32_t n,NTFS_LOG_TABLE_INFO*t,NTFS_LOG_OPEN_ATTRIBUTE*out,uint32_t cap,uint32_t*count){return NtfsLogParseOpenAttributeTableEx(p,n,0,t,out,cap,count);}
int NtfsLogParseDirtyPageTableEx(const uint8_t*p,uint32_t n,uint32_t major,NTFS_LOG_TABLE_INFO*t,NTFS_LOG_DIRTY_PAGE*out,uint32_t cap,uint32_t*count){uint32_t base=major>=1u?0x20u:0x24u;if(!p||!t||!count||(!out&&cap)||NtfsLogParseTableHeader(p,n,t)||t->entry_size<base||t->used>cap)return -1;*count=0;for(uint32_t i=0;i<t->used;i++){const uint8_t*e=p+0x18u+i*t->entry_size;if(log_u32(e)!=0xFFFFFFFFu)continue;NTFS_LOG_DIRTY_PAGE*x=&out[(*count)++];x->slot_index=i;x->target_attribute=log_u32(e+4);x->transfer_length=log_u32(e+8);x->lcn_count=log_u32(e+12);x->vcn=log_u64(e+(major>=1u?16u:20u));x->oldest_lsn=log_u64(e+(major>=1u?24u:28u));if(!x->transfer_length||!x->oldest_lsn||x->lcn_count>8u||base+x->lcn_count*8u>t->entry_size)return -1;for(uint32_t j=0;j<x->lcn_count;j++)x->page_lcns[j]=log_u64(e+base+j*8u);}return 0;}
int NtfsLogParseDirtyPageTable(const uint8_t*p,uint32_t n,NTFS_LOG_TABLE_INFO*t,NTFS_LOG_DIRTY_PAGE*out,uint32_t cap,uint32_t*count){return NtfsLogParseDirtyPageTableEx(p,n,0,t,out,cap,count);}
int NtfsLogParseTransactionTable(const uint8_t *p,uint32_t n,NTFS_LOG_TABLE_INFO *t,NTFS_LOG_TRANSACTION_ENTRY *out,uint32_t cap,uint32_t *count){
    if(!p||!t||!count||(!out&&cap)||NtfsLogParseTableHeader(p,n,t)||t->entry_size<0x28u||t->used>cap)return -1;
    *count=0;
    for(uint32_t i=0;i<t->used;i++){const uint8_t *e=p+0x18u+i*t->entry_size;if(log_u32(e)!=0xFFFFFFFFu)continue;
        NTFS_LOG_TRANSACTION_ENTRY *x=&out[(*count)++];x->transaction_id=i;x->state=e[4];x->first_lsn=log_u64(e+8);x->previous_lsn=log_u64(e+16);
        x->undo_next_lsn=log_u64(e+24);x->undo_records=log_u32(e+32);x->undo_length=log_u32(e+36);
        if(x->state>3u||!x->first_lsn)return -1;
    }return 0;
}

int NtfsLogSelectRedoLsn(uint64_t checkpoint,const NTFS_LOG_DIRTY_PAGE *dirty,uint32_t dirty_count,const NTFS_LOG_TRANSACTION_ENTRY *transactions,uint32_t transaction_count,uint64_t current,uint64_t *redo){
    if(!redo||(!dirty&&dirty_count)||(!transactions&&transaction_count)||!current||checkpoint>current)return -1;
    uint64_t selected=checkpoint?checkpoint:current;
    for(uint32_t i=0;i<dirty_count;i++){
        uint64_t lsn=dirty[i].oldest_lsn;
        if(!lsn||lsn>current)return -1;
        if(lsn<selected)selected=lsn;
    }
    for(uint32_t i=0;i<transaction_count;i++){
        uint64_t lsn=transactions[i].first_lsn;
        if(!lsn||lsn>current)return -1;
        if(lsn<selected)selected=lsn;
    }
    *redo=selected;return 0;
}
int NtfsLogExtractTableDump(const uint8_t *p,uint32_t length,const NTFS_LOG_RECORD_INFO *r,uint16_t expected,uint8_t *out,uint32_t capacity,uint32_t *out_length){
    if(!p||!r||!out||!out_length||r->record_type!=1u||r->client_data_length!=length||length<0x28u)return -1;
    uint16_t redo=log_u16(p),undo=log_u16(p+2),redo_off=log_u16(p+4),redo_len=log_u16(p+6),lcns=log_u16(p+14);
    uint32_t header=0x20u+((lcns?lcns:1u)*8u);
    if(redo!=expected||undo!=NTFS_LOG_OP_NOOP||lcns>8u||header>length||redo_off<header||redo_off>length)return -1;
    uint32_t available=length-redo_off;
    if(redo_len>available||redo_len<NTFS_LOG_RESTART_TABLE_HEADER||redo_len>capacity)return -1;
    if(available<NTFS_LOG_RESTART_TABLE_HEADER)return -1;
    uint32_t entry_size=log_u16(p+redo_off),used=log_u16(p+redo_off+2);
    if(entry_size<4u||entry_size>4096u||used>(redo_len-NTFS_LOG_RESTART_TABLE_HEADER)/entry_size)return -1;
    uint32_t table_bytes=NTFS_LOG_RESTART_TABLE_HEADER+used*entry_size;if(table_bytes>redo_len)return -1;
    for(uint32_t i=0;i<table_bytes;i++)out[i]=p[redo_off+i];
    *out_length=table_bytes;
    return 0;
}
int NtfsLogValidateAttributeNamesDump(const uint8_t *p,uint32_t length,uint32_t open_length,uint16_t entry_size,uint32_t *count){
    if(!p||!length||!open_length||entry_size<4u||!count)return -1;
    *count=0;uint32_t off=0;
    while(off+4u<=length){
        uint16_t target=log_u16(p+off),bytes=log_u16(p+off+2);
        if(!target){if(bytes)return -1;for(uint32_t z=off+4u;z<length;z++)if(p[z])return -1;return 0;}
        if((bytes&1u)||bytes>512u||bytes>length-off-4u||target<NTFS_LOG_RESTART_TABLE_HEADER||
           target>=open_length||(target-NTFS_LOG_RESTART_TABLE_HEADER)%entry_size)return -1;
        off+=4u+bytes;if(++(*count)>1024u)return -1;
    }
    return -1;
}
int NtfsLogReadRecord(NTFS_LOG_READ_AT read_at,void *context,uint64_t file_size,uint64_t data_start,uint64_t lsn,uint32_t sequence_bits,uint32_t page_size,uint32_t sector_size,uint16_t header_length,uint16_t client_count,uint8_t *page,uint32_t page_capacity,uint8_t *record,uint32_t record_capacity,uint32_t *record_length,NTFS_LOG_RECORD_INFO *record_info){
    uint64_t vbo,page_vbo;uint32_t page_off,done=0,total=0;NTFS_LOG_RECORD_PAGE_INFO pi;NTFS_LOG_RECORD_INFO ri;uint8_t header[256];uint32_t expected_pages=0;
    if(!read_at||!page||!record||!record_length||!record_info||record_capacity<0x30u||!log_power2(page_size)||page_capacity<page_size||
       !log_power2(sector_size)||page_size%sector_size||header_length<0x30u||header_length>sizeof(header)||
       !client_count||!file_size||data_start>=file_size||(file_size-data_start)%page_size)return -1;
    *record_length=0;
    if(NtfsLogLsnToOffset(lsn,sequence_bits,file_size,&vbo)||vbo<data_start||vbo>=file_size)return -1;
    page_vbo=vbo&~((uint64_t)page_size-1u);page_off=(uint32_t)(vbo&(page_size-1u));
    if(page_vbo<data_start||NtfsLogReadCircular(read_at,context,file_size,data_start,page_vbo,page_size,page)||
       NtfsLogApplyUsaFixups(page,page_size,sector_size)||NtfsLogParseRecordPage(page,page_size,sector_size,&pi))return -1;
    if(lsn>pi.last_lsn||pi.page_position!=1u||page_off<(((uint32_t)pi.usa_offset+(uint32_t)pi.usa_count*2u+7u)&~7u)||page_off>pi.next_record_offset||
       page_off>page_size-header_length)return -1;
    for(uint32_t i=0;i<header_length;i++)header[i]=page[page_off+i];
    uint32_t data_len=log_u32(header+24);
    if(data_len>record_capacity-header_length||data_len>0x100000u)return -1;
    total=header_length+data_len;
    if(NtfsLogParseRecordHeader(header,total,header_length,client_count,&ri)||ri.this_lsn!=lsn)return -1;
    expected_pages=pi.page_count;
    if(!(ri.flags&NTFS_LOG_RECORD_MULTIPAGE)&&expected_pages!=1u)return -1;
    if((ri.flags&NTFS_LOG_RECORD_MULTIPAGE)&&expected_pages<2u)return -1;
    if(total>record_capacity)return -1;
    for(uint32_t i=0;i<header_length;i++)record[i]=header[i];
    uint32_t start=page_off+header_length;
    uint32_t avail=pi.next_record_offset>start?pi.next_record_offset-start:0;
    uint32_t take=data_len<avail?data_len:avail;
    for(uint32_t i=0;i<take;i++)record[header_length+i]=page[start+i];
    done=take;
    if(done<data_len&&!(ri.flags&NTFS_LOG_RECORD_MULTIPAGE))return -1;
    for(uint32_t pos=2;done<data_len&&pos<=expected_pages;pos++){
        page_vbo+=page_size;if(page_vbo>=file_size)page_vbo=data_start;
        if(NtfsLogReadCircular(read_at,context,file_size,data_start,page_vbo,page_size,page)||
           NtfsLogApplyUsaFixups(page,page_size,sector_size)||NtfsLogParseRecordPage(page,page_size,sector_size,&pi))return -1;
        if(lsn>pi.last_lsn||pi.page_count!=expected_pages||pi.page_position!=pos)return -1;
        start=((uint32_t)pi.usa_offset+(uint32_t)pi.usa_count*2u+7u)&~7u;
        if(start>pi.next_record_offset||pi.next_record_offset>page_size)return -1;
        avail=pi.next_record_offset-start;take=data_len-done;if(take>avail)take=avail;
        if(!take)return -1;
        for(uint32_t i=0;i<take;i++)record[header_length+done+i]=page[start+i];
        done+=take;
        if(done==data_len&&(!(pi.flags&1u)||pi.last_end_lsn<lsn))return -1;
    }
    if(done!=data_len)return -1;
    if(expected_pages==1u&&(!(pi.flags&1u)||pi.last_end_lsn<lsn))return -1;
    if(NtfsLogParseRecordHeader(record,total,header_length,client_count,record_info))return -1;
    *record_length=total;return 0;
}
