/* NTFS volume discovery: GPT partition scan and validated NTFS boot-sector mount metadata. */
#include "kernel.h"

#define GPT_HEADER_LBA 1u
#define GPT_ENTRY_BYTES 128u
#define GPT_MAX_ENTRIES 128u
#define GPT_BASIC_DATA_GUID_BYTES {0xA2,0xA0,0xD0,0xEB,0xE5,0xB9,0x33,0x44,0x87,0xC0,0x68,0xB6,0xB7,0x26,0x99,0xC7}
#define NTFS_MAX_VOLUMES 8

typedef struct {
    int device_id;
    uint64_t first_lba, last_lba, total_sectors, mft_lcn, mftmirr_lcn;
    uint32_t sector_size, cluster_size, record_size;
    uint8_t mft_runs[256]; uint16_t mft_runs_len;
    uint8_t bitmap_runs[256]; uint16_t bitmap_runs_len; uint64_t bitmap_size, bitmap_reference;
    uint16_t volume_flags;
    int valid, dirty, mft_valid, root_valid, write_transaction, write_transaction_modified; volatile uint32_t write_lock;
} ntfs_volume_t;
static ntfs_volume_t volumes[NTFS_MAX_VOLUMES];
/* First fully validated NTFS volume is the persistent C: backing store. */
static int ntfs_mount_index = -1;
int NtfsIsMounted(void) { return ntfs_mount_index >= 0 && ntfs_mount_index < NTFS_MAX_VOLUMES && volumes[ntfs_mount_index].valid && volumes[ntfs_mount_index].root_valid; }
static uint32_t ntfs_crc32(const uint8_t *p, size_t n) {
    uint32_t c=0xFFFFFFFFu;
    while(n--){c^=*p++;for(int i=0;i<8;i++)c=(c>>1)^((0u-(c&1u))&0xEDB88320u);}
    return ~c;
}
static uint16_t le16(const uint8_t*p){return (uint16_t)p[0]|((uint16_t)p[1]<<8);}
static uint32_t le32(const uint8_t*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static uint64_t le64(const uint8_t*p){return (uint64_t)le32(p)|((uint64_t)le32(p+4)<<32);}
static int read_span(int id,uint64_t lba,uint32_t count,uint32_t sector_size,void*buffer){uint32_t done=0;while(done<count){uint32_t n=count-done;if(n>4)n=4;if(IoReadBlocks(id,lba+done,n,(uint8_t*)buffer+(uint64_t)done*sector_size))return -1;done+=n;}return 0;}
static int ntfs_boot(int id,uint64_t start,uint64_t length,uint32_t disk_sector,ntfs_volume_t*out){
    uint8_t b[4096];if(disk_sector>sizeof b||IoReadBlocks(id,start,1,b))return -1;
    if(memcmp(b+3,"NTFS    ",8)||le16(b+510)!=0xAA55)return -1;
    uint32_t bps=le16(b+11);uint8_t spc=b[13];
    if((bps!=512&&bps!=4096)||bps!=disk_sector||!spc||(spc&(spc-1))||spc>128)return -1;
    uint64_t total=le64(b+40),mft=le64(b+48),mirror=le64(b+56);
    if(!total||total>length||mft>=total||mirror>=total)return -1;
    memset(out,0,sizeof(*out));out->device_id=id;out->volume_flags=le16(b+0xAA);out->dirty=(out->volume_flags&1u)!=0;out->first_lba=start;out->last_lba=start+length-1;out->total_sectors=total;out->mft_lcn=mft;out->mftmirr_lcn=mirror;out->sector_size=bps;out->cluster_size=bps*spc;int8_t cr=(int8_t)b[64];if(cr==0||cr<-31)return -1;out->record_size=cr>0?(uint32_t)cr*out->cluster_size:(uint32_t)(1u<<(-cr));if(out->record_size<512||out->record_size>65536||out->record_size%bps)return -1;out->valid=1;return 0;
}
static int ntfs_mapping_pairs_size(const uint8_t *pairs,uint32_t available,uint16_t *out){uint32_t p=0;while(p<available&&p<256){uint8_t h=pairs[p++];if(!h){*out=(uint16_t)p;return 0;}uint8_t run_bytes=h&15,delta_bytes=h>>4;if(!run_bytes||run_bytes>8||delta_bytes>8||p+(uint32_t)run_bytes+delta_bytes>available||p+(uint32_t)run_bytes+delta_bytes>256)return -1;p+=(uint32_t)run_bytes+delta_bytes;}return -1;}
static int run_vcn_lcn_ex(const uint8_t*r,uint16_t n,uint64_t wanted,uint64_t*out){uint16_t p=0;uint64_t vcn=0;int64_t lcn=0;while(p<n&&r[p]){uint8_t h=r[p++],a=h&15,b=h>>4;if(!a||a>8||b>8||p+a+b>n)return -1;uint64_t len=0,raw=0;for(uint8_t i=0;i<a;i++)len|=(uint64_t)r[p+i]<<(8*i);p+=a;if(!len)return -1;if(b){for(uint8_t i=0;i<b;i++)raw|=(uint64_t)r[p+i]<<(8*i);if(b<8&&(r[p+b-1]&0x80))raw|=(~0ULL)<<(8*b);int64_t delta=(int64_t)raw;if((delta>0&&lcn>INT64_MAX-delta)||(delta<0&&lcn<INT64_MIN-delta))return -1;lcn+=delta;}p+=b;if(vcn>UINT64_MAX-len)return -1;if(wanted>=vcn&&wanted-vcn<len){if(!b)return 1;if(lcn<0||((uint64_t)lcn)>UINT64_MAX-(wanted-vcn))return -1;*out=(uint64_t)lcn+(wanted-vcn);return 0;}vcn+=len;}return -1;}
static int ntfs_read_cluster_bytes(ntfs_volume_t*v,uint64_t lcn,uint32_t offset,uint32_t length,uint8_t*out){
    if(lcn>=v->total_sectors/(v->cluster_size/v->sector_size)||offset>v->cluster_size||length>v->cluster_size-offset)return -1;
    static uint8_t sector[4096];uint32_t done=0;
    while(done<length){uint64_t bytepos=(uint64_t)offset+done;uint32_t in_sector=(uint32_t)(bytepos%v->sector_size);uint32_t take=v->sector_size-in_sector;if(take>length-done)take=length-done;
        uint64_t lba=v->first_lba+lcn*(v->cluster_size/v->sector_size)+bytepos/v->sector_size;
        if(IoReadBlocks(v->device_id,lba,1,sector))return -1;memcpy(out+done,sector+in_sector,take);done+=take;
    }return 0;
}
static int read_mft_record(ntfs_volume_t*v,uint64_t index,uint8_t*out){
    if(!v->mft_valid||!v->mft_runs_len||index>UINT64_MAX/v->record_size)return -1;
    uint64_t pos=index*(uint64_t)v->record_size;uint32_t done=0;
    while(done<v->record_size){uint64_t vcn=pos/v->cluster_size,off=pos%v->cluster_size;uint64_t lcn;if(run_vcn_lcn_ex(v->mft_runs,v->mft_runs_len,vcn,&lcn)!=0)return -1;
        uint32_t bytes=v->cluster_size-(uint32_t)off;if(bytes>v->record_size-done)bytes=v->record_size-done;
        if(ntfs_read_cluster_bytes(v,lcn,(uint32_t)off,bytes,out+done))return -1;done+=bytes;pos+=bytes;
    }
    uint32_t sectors=v->record_size/v->sector_size;if(!sectors||sectors>16||memcmp(out,"FILE",4))return -1;
    uint16_t usa=le16(out+4),count=le16(out+6),flags=le16(out+22);
    uint32_t first_attr=le16(out+20),used=le32(out+24),allocated=le32(out+28);
    if(count!=sectors+1||usa<8||usa+(uint32_t)count*2>v->record_size||
       first_attr<48||first_attr>=used||used>v->record_size||
       allocated>v->record_size||used>allocated||!(flags&1u))return -1;
    uint16_t seq=le16(out+usa);for(uint32_t i=0;i<sectors;i++){uint8_t*tail=out+(i+1)*v->sector_size-2;if(le16(tail)!=seq)return -1;memcpy(tail,out+usa+2*(i+1),2);}return 0;
}
static int read_mft_reference(ntfs_volume_t*v,uint64_t reference,uint8_t*out){uint64_t index=reference&0x0000FFFFFFFFFFFFULL;if(read_mft_record(v,index,out))return -1;return le16(out+16)==(uint16_t)(reference>>48)?0:-1;}
static int read_mft_bootstrap_record(ntfs_volume_t*v,uint8_t*out){uint32_t done=0;uint64_t clusters=v->record_size/v->cluster_size;if(v->record_size%v->cluster_size)clusters++;if(v->mft_lcn>=v->total_sectors/(v->cluster_size/v->sector_size)||clusters>v->total_sectors/(v->cluster_size/v->sector_size)-v->mft_lcn)return -1;while(done<v->record_size){uint32_t take=v->cluster_size;if(take>v->record_size-done)take=v->record_size-done;if(ntfs_read_cluster_bytes(v,v->mft_lcn+done/v->cluster_size,done%v->cluster_size,take,out+done))return -1;done+=take;}uint32_t sectors=v->record_size/v->sector_size;if(!sectors||sectors>16||memcmp(out,"FILE",4))return -1;uint16_t usa=le16(out+4),count=le16(out+6);if(count!=sectors+1||usa<8||usa+(uint32_t)count*2>v->record_size)return -1;uint16_t seq=le16(out+usa);for(uint32_t i=0;i<sectors;i++){uint8_t*tail=out+(i+1)*v->sector_size-2;if(le16(tail)!=seq)return -1;memcpy(tail,out+usa+2*(i+1),2);}return 0;}
static int ntfs_cluster_allocated(ntfs_volume_t*v,uint64_t cluster);
static int ntfs_load_bitmap(ntfs_volume_t*v);
static int parse_mft(ntfs_volume_t*v){
    static uint8_t rec[65536];
    if(v->record_size>sizeof rec||read_mft_bootstrap_record(v,rec)){DbgPrint("ntfs: MFT bootstrap record read/fixup failed (LCN=%llu record=%u cluster=%u)\\n",(unsigned long long)v->mft_lcn,v->record_size,v->cluster_size);return -1;}
    uint32_t first=le16(rec+20),used=le32(rec+24);
    if(first<48||used>v->record_size||first>=used){DbgPrint("ntfs: MFT record 0 attribute bounds invalid (first=%u used=%u)\\n",first,used);return -1;}
    uint32_t p=first;while(p+8<=used){uint32_t type=le32(rec+p);if(type==0xFFFFFFFFu)break;uint32_t len=le32(rec+p+4);if(len<24||p+len>used){DbgPrint("ntfs: MFT record 0 attribute malformed at %u (type=%08x len=%u used=%u)\\n",p,type,len,used);return -1;}
        if(type==0x80&&rec[p+8]){uint16_t ro=le16(rec+p+32);if(ro>=len||len-ro>256){DbgPrint("ntfs: MFT runlist offset invalid (offset=%u attr=%u)\\n",ro,len);return -1;}uint16_t rl=0;if(ntfs_mapping_pairs_size(rec+p+ro,len-ro,&rl)){DbgPrint("ntfs: MFT runlist malformed/unterminated\\n");return -1;}memcpy(v->mft_runs,rec+p+ro,rl);v->mft_runs_len=(uint16_t)rl;v->mft_valid=1;break;}p+=len;}
    if(!v->mft_valid){DbgPrint("ntfs: MFT record 0 has no nonresident unnamed $DATA runlist\\n");return -1;}
    if(read_mft_record(v,5,rec)){DbgPrint("ntfs: failed to read/fixup MFT root record 5\\n");return -1;}
    if(le16(rec+20)>=48&&le32(rec+24)<=v->record_size&&(le16(rec+22)&2))v->root_valid=1;
    if(!v->root_valid){DbgPrint("ntfs: MFT record 5 is not a valid directory (flags=%04x first=%u used=%u)\\n",le16(rec+22),le16(rec+20),le32(rec+24));return -1;}
    v->root_valid=0;
    if(ntfs_load_bitmap(v)){DbgPrint("ntfs: failed to load $Bitmap (MFT record 6)\\n");return -1;}
    uint64_t first_cluster;
    if(run_vcn_lcn_ex(v->mft_runs,v->mft_runs_len,0,&first_cluster)!=0){DbgPrint("ntfs: MFT VCN 0 is not mapped\\n");return -1;}
    if(ntfs_cluster_allocated(v,first_cluster)!=1){DbgPrint("ntfs: MFT first cluster %llu is not marked allocated in $Bitmap\\n",(unsigned long long)first_cluster);return -1;}
    uint64_t root_vcn=(5ULL*v->record_size)/v->cluster_size,root_cluster;
    if(run_vcn_lcn_ex(v->mft_runs,v->mft_runs_len,root_vcn,&root_cluster)!=0){DbgPrint("ntfs: MFT VCN %llu for root record is not mapped\\n",(unsigned long long)root_vcn);return -1;}
    if(ntfs_cluster_allocated(v,root_cluster)!=1){DbgPrint("ntfs: root MFT cluster %llu is not marked allocated in $Bitmap\\n",(unsigned long long)root_cluster);return -1;}
    v->root_valid=1;return 0;
}
static long long ntfs_read_record_data(ntfs_volume_t*v,uint64_t reference,uint64_t offset,void*buffer,uint64_t length);
static int ntfs_cluster_allocated(ntfs_volume_t*v,uint64_t cluster){
    if(!v->bitmap_runs_len||cluster>=v->total_sectors/(v->cluster_size/v->sector_size))return -1;
    uint64_t byte=cluster>>3;if(byte>=v->bitmap_size)return -1;uint8_t value=0;
    long long n=ntfs_read_record_data(v,v->bitmap_reference,byte,&value,1);if(n!=1)return -1;
    return (value&(1u<<(cluster&7)))?1:0;
}
static int ntfs_validate_mft_record_allocation(ntfs_volume_t*v,uint64_t index){
    if(!v->bitmap_runs_len||index>UINT64_MAX/v->record_size)return -1;
    uint64_t pos=index*(uint64_t)v->record_size,remaining=v->record_size;
    while(remaining){uint64_t vcn=pos/v->cluster_size,off=pos%v->cluster_size,lcn;uint32_t take=v->cluster_size-(uint32_t)off;if(take>remaining)take=(uint32_t)remaining;
        if(run_vcn_lcn_ex(v->mft_runs,v->mft_runs_len,vcn,&lcn)!=0||ntfs_cluster_allocated(v,lcn)!=1)return -1;
        pos+=take;remaining-=take;
    }return 0;
}
static int read_checked_mft_reference(ntfs_volume_t*v,uint64_t reference,uint8_t*out){
    uint64_t index=reference&0x0000FFFFFFFFFFFFULL;
    if(ntfs_validate_mft_record_allocation(v,index))return -1;
    return read_mft_reference(v,reference,out);
}
static int ntfs_load_bitmap(ntfs_volume_t*v){
    static uint8_t rec[65536];
    if(read_mft_record(v,6,rec)){DbgPrint("ntfs: $Bitmap record 6 could not be read from $MFT\n");return -1;}
    v->bitmap_reference=((uint64_t)le16(rec+16)<<48)|6ULL;
    uint32_t first=le16(rec+20),used=le32(rec+24);
    if(first<48||used>v->record_size||first>=used){DbgPrint("ntfs: $Bitmap record header invalid (first=%u used=%u record=%u)\n",first,used,v->record_size);return -1;}
    for(uint32_t p=first;p+24<=used;){
        uint32_t type=le32(rec+p),al=le32(rec+p+4);
        if(type==0xFFFFFFFFu)break;
        if(al<24||p+al>used){DbgPrint("ntfs: $Bitmap record attribute malformed at %u (type=%08x len=%u used=%u)\n",p,type,al,used);return -1;}
        if(type==0x80&&rec[p+9]==0){
            if(!rec[p+8]){
                uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);
                if(vo>al||vl>al-vo){DbgPrint("ntfs: resident $Bitmap DATA bounds invalid (value=%u offset=%u attr=%u)\n",vl,vo,al);return -1;}
                v->bitmap_size=vl;
                DbgPrint("ntfs: $Bitmap DATA is resident (%u bytes); resident bitmap is unsupported\n",vl);
                return -1;
            }
            if(al<64){DbgPrint("ntfs: nonresident $Bitmap DATA header too short (%u)\n",al);return -1;}
            uint16_t ro=le16(rec+p+32);
            if(ro<64||ro>=al){DbgPrint("ntfs: $Bitmap runlist offset invalid (offset=%u attr=%u)\n",ro,al);return -1;}
            uint16_t rl=0;if(ntfs_mapping_pairs_size(rec+p+ro,al-ro,&rl)){DbgPrint("ntfs: $Bitmap runlist malformed/unterminated (offset=%u attr=%u)\\n",ro,al);return -1;}
            memcpy(v->bitmap_runs,rec+p+ro,rl);v->bitmap_runs_len=rl;
            v->bitmap_size=le64(rec+p+48);
            uint64_t clusters=v->total_sectors/(v->cluster_size/v->sector_size);
            if(!v->bitmap_size||clusters>UINT64_MAX-7||v->bitmap_size<(clusters+7)/8){DbgPrint("ntfs: $Bitmap stream size invalid (size=%llu required=%llu clusters=%llu)\n",(unsigned long long)v->bitmap_size,(unsigned long long)((clusters+7)/8),(unsigned long long)clusters);return -1;}
            /* Validate the bitmap range needed by mount, not its final logical
               cluster. NTFS may leave the stream tail unallocated; MFT/root
               allocation checks below read and validate their actual bitmap bits. */
            uint64_t first_lcn=0;
            int first_map=run_vcn_lcn_ex(v->bitmap_runs,v->bitmap_runs_len,0,&first_lcn);
            if(first_map!=0||first_lcn>=clusters){
                uint16_t lo=le16(rec+p+16),hi=(uint16_t)le16(rec+p+24);
                DbgPrint("ntfs: $Bitmap runlist debug: attr=%u mapoff=%u lowest=%u highest=%u bytes=%u\\n",al,ro,lo,hi,v->bitmap_runs_len);
                for(uint16_t z=0;z<v->bitmap_runs_len&&z<32;z++)DbgPrint("%02x ",v->bitmap_runs[z]);
                DbgPrint("\\n");
                return -1;
            }
            return 0;
        }
        p+=al;
    }
    DbgPrint("ntfs: MFT record 6 has no unnamed $DATA attribute (first=%u used=%u)\n",first,used);
    return -1;
}
static int scan_gpt(int id,const IO_BLOCK_DEVICE_INFO*info,int base){
    static uint8_t h[4096],entry[GPT_MAX_ENTRIES*GPT_ENTRY_BYTES];if(info->SectorSize>sizeof h||IoReadBlocks(id,GPT_HEADER_LBA,1,h))return 0;
    if(memcmp(h,"EFI PART",8))return 0;
    uint32_t hs=le32(h+12),stored=le32(h+16);if(hs<92||hs>info->SectorSize)return 0;
    static uint8_t copy[4096];memcpy(copy,h,hs);memset(copy+16,0,4);if(ntfs_crc32(copy,hs)!=stored)return 0;
    uint64_t table=le64(h+72);uint32_t count=le32(h+80),esz=le32(h+84),crc=le32(h+88);
    if(!count||count>GPT_MAX_ENTRIES||esz!=GPT_ENTRY_BYTES)return 0;
    uint32_t per=info->SectorSize/GPT_ENTRY_BYTES;uint32_t sectors=(count+per-1)/per;if((uint64_t)sectors*info->SectorSize>sizeof(entry))return 0;
    if(read_span(id,table,sectors,info->SectorSize,entry))return 0;
    if(ntfs_crc32(entry,(size_t)count*esz)!=crc)return 0;
    static const uint8_t basic[16]=GPT_BASIC_DATA_GUID_BYTES;
    int found=0;
    for(uint32_t i=0;i<count&&found<NTFS_MAX_VOLUMES;i++){
        uint8_t*e=entry+i*esz;if(memcmp(e,basic,16))continue;
        uint64_t first=le64(e+32),last=le64(e+40);if(first>last||last>=info->SectorCount)continue;
        ntfs_volume_t v;if(ntfs_boot(id,first,last-first+1,info->SectorSize,&v))continue;
        int slot=base+found;if(slot>=NTFS_MAX_VOLUMES)break;
        volumes[slot]=v;
        int mft_status=volumes[slot].dirty?-1:parse_mft(&volumes[slot]);
        DbgPrint("ntfs: disk %d partition LBA %llu: volume %s (flags=%04x), MFT %s, root directory %s\n",id,(unsigned long long)first,volumes[slot].dirty?"DIRTY - recovery required":"clean",volumes[slot].volume_flags,mft_status?"not mounted":"ready",volumes[slot].root_valid?"validated":"unavailable");
        found++;
    }
    return found;
}


static int ntfs_attr_name_is(const uint8_t *a,uint32_t al,const char *name){
    uint8_t nl=a[9];uint16_t no=le16(a+10);uint32_t want=(uint32_t)strlen(name);
    if(nl!=want||no>al||(uint32_t)nl*2>al-no)return 0;
    for(uint32_t i=0;i<want;i++)if(le16(a+no+i*2)!=(uint8_t)name[i])return 0;
    return 1;
}
static long long ntfs_read_attr_stream(ntfs_volume_t*v,const uint8_t*rec,uint32_t used,uint32_t type,const char*name,uint64_t offset,void*buffer,uint64_t length,uint64_t*stream_size){
    uint32_t first=le16(rec+20);if(first<48||used>v->record_size||first>=used)return -1;
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(rec+p),al=le32(rec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==type&&ntfs_attr_name_is(rec+p,al,name)){
            uint64_t size; if(rec[p+8]==0){uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);if(vo>al||vl>al-vo)return -1;size=vl;if(stream_size)*stream_size=size;if(offset>=size)return 0;if(length>size-offset)length=size-offset;memcpy(buffer,rec+p+vo+offset,(size_t)length);return (long long)length;}
            if(al<64)return -1;size=le64(rec+p+48);if(stream_size)*stream_size=size;if(offset>=size)return 0;if(length>size-offset)length=size-offset;
            uint16_t ro=le16(rec+p+32);if(ro>=al)return -1;uint16_t rl=0;if(ntfs_mapping_pairs_size(rec+p+ro,al-ro,&rl))return -1;
            uint64_t done=0;while(done<length){uint64_t pos=offset+done,vcn=pos/v->cluster_size,co=pos%v->cluster_size,lcn=0;int rs=run_vcn_lcn_ex(rec+p+ro,rl,vcn,&lcn);uint32_t take=v->cluster_size-(uint32_t)co;if(take>length-done)take=(uint32_t)(length-done);if(rs==1)memset((uint8_t*)buffer+done,0,take);else if(rs<0||ntfs_read_cluster_bytes(v,lcn,(uint32_t)co,take,(uint8_t*)buffer+done))return -1;done+=take;}return (long long)done;
        }p+=al;
    }return -1;
}
static int ntfs_utf8_next(const char **text,uint32_t *cp){
    const uint8_t *s=(const uint8_t *)*text;uint32_t c=s[0],n;
    if(c<0x80u){*cp=c;n=1;}
    else if(c>=0xC2u&&c<=0xDFu){*cp=c&0x1Fu;n=2;}
    else if(c>=0xE0u&&c<=0xEFu){*cp=c&0x0Fu;n=3;}
    else if(c>=0xF0u&&c<=0xF4u){*cp=c&7u;n=4;}
    else return -1;
    for(uint32_t i=1;i<n;i++){if((s[i]&0xC0u)!=0x80u)return -1;*cp=(*cp<<6)|(s[i]&0x3Fu);}
    if((n==2&&*cp<0x80u)||(n==3&&*cp<0x800u)||(n==4&&*cp<0x10000u)||*cp>0x10FFFFu||
       (*cp>=0xD800u&&*cp<=0xDFFFu))return -1;
    *text+=(int)n;return 0;
}
static uint32_t ntfs_fold_char(uint32_t c){
    if(c>='A'&&c<='Z')return c+32u;
    if((c>=0x00C0u&&c<=0x00D6u)||(c>=0x00D8u&&c<=0x00DEu))return c+32u;
    if(c>=0x0391u&&c<=0x03ABu&&c!=0x03A2u)return c+32u;
    if(c>=0x0410u&&c<=0x042Fu)return c+32u;
    return c;
}
static int ntfs_index_entry_match(const uint8_t *entry,uint16_t el,uint16_t kl,const char*name,uint64_t*ref,dirent_t*out){
    if(kl<66||kl>el-16)return 0;
    const uint8_t*k=entry+16;uint8_t chars=k[64],ns=k[65];
    if((uint32_t)66+(uint32_t)chars*2>kl||!chars||ns==2)return 0;
    if(name){
        const char *p=name;uint32_t units=0;
        while(*p){
            uint32_t cp;if(ntfs_utf8_next(&p,&cp))return 0;
            cp=ntfs_fold_char(cp);
            uint16_t u0,u1;uint32_t un=1;
            if(cp<=0xFFFFu)u0=(uint16_t)cp;
            else{cp-=0x10000u;u0=(uint16_t)(0xD800u+(cp>>10));u1=(uint16_t)(0xDC00u+(cp&0x3FFu));un=2;}
            if(units+un>chars)return 0;
            uint16_t d0=le16(k+66+units*2);
            if(ntfs_fold_char(d0)!=u0)return 0;
            if(un==2&&le16(k+66+(units+1)*2)!=u1)return 0;
            units+=un;
        }
        if(units!=chars)return 0;
    }
    if(ref)*ref=le64(entry);
    if(out){
        memset(out,0,sizeof(*out));uint32_t flags=le32(k+56);int isdir=(flags&0x10000000u)!=0;
        uint32_t at=0;
        for(uint32_t z=0;z<chars;z++){
            uint32_t cp=le16(k+66+z*2);
            if(cp>=0xD800u&&cp<=0xDBFFu&&z+1<chars){
                uint32_t lo=le16(k+66+(z+1)*2);
                if(lo>=0xDC00u&&lo<=0xDFFFu){cp=0x10000u+((cp-0xD800u)<<10)+(lo-0xDC00u);z++;}
            }
            char enc[4];uint32_t n;
            if(cp<0x80u){enc[0]=(char)cp;n=1;}
            else if(cp<0x800u){enc[0]=(char)(0xC0u|(cp>>6));enc[1]=(char)(0x80u|(cp&0x3Fu));n=2;}
            else if(cp<0x10000u){enc[0]=(char)(0xE0u|(cp>>12));enc[1]=(char)(0x80u|((cp>>6)&0x3Fu));enc[2]=(char)(0x80u|(cp&0x3Fu));n=3;}
            else{enc[0]=(char)(0xF0u|(cp>>18));enc[1]=(char)(0x80u|((cp>>12)&0x3Fu));enc[2]=(char)(0x80u|((cp>>6)&0x3Fu));enc[3]=(char)(0x80u|(cp&0x3Fu));n=4;}
            if(at+n>=sizeof out->name)break;
            memcpy(out->name+at,enc,n);at+=n;
        }
        out->size=isdir?0:le64(k+48);out->type=isdir?2u:1u;
    }
    return 1;
}
static int ntfs_find_path(ntfs_volume_t*v,const char*path,uint64_t*out);
#define NTFS_DIR_CACHE_MAX 4096u
static dirent_t ntfs_dir_cache[NTFS_DIR_CACHE_MAX];
static uint32_t ntfs_dir_cache_count;
static char ntfs_dir_cache_path[96];
static int ntfs_dir_cache_valid;
static volatile uint32_t ntfs_dir_cache_lock;

static int ntfs_index_entries(ntfs_volume_t*v,const uint8_t*rec,uint32_t used,const char*name,int wanted,uint64_t*outref,dirent_t*outdir){
    uint32_t first=le16(rec+20);
    if(first<48||used>v->record_size||first>=used)return -1;
    int found=0,collect=(name==0&&wanted==-2);
    for(uint32_t p=first;p+24<=used;){
        uint32_t t=le32(rec+p),al=le32(rec+p+4);
        if(t==0xFFFFFFFFu)break;
        if(al<24||p+al>used)return -1;
        if(t==0x90&&rec[p+8]==0){
            uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);
            if(vo>al||vl>al-vo||vl<32)return -1;
            const uint8_t*root=rec+p+vo;
            uint32_t block_size=le32(root+8),eo=le32(root+16),il=le32(root+20),flags=le32(root+28);
            if(eo>vl-16||il>vl-16||il<eo||block_size<512||block_size>65536||(block_size&(block_size-1)))return -1;
            uint32_t q=16+eo,end=16+il;
            while(q+16<=end){
                uint16_t el=le16(root+q+8),kl=le16(root+q+10),fl=le16(root+q+12);
                if(el<16||q+el>end||kl>el-16)return -1;
                if(!(fl&2u)){
                    if(collect){
                        dirent_t item;
                        if(ntfs_index_entry_match(root+q,el,kl,0,0,&item)){
                            if(ntfs_dir_cache_count>=NTFS_DIR_CACHE_MAX)return -1;
                            ntfs_dir_cache[ntfs_dir_cache_count++]=item;
                        }
                    }else if(ntfs_index_entry_match(root+q,el,kl,name,outref,outdir)){
                        if(name)return 0;
                        if(found++==wanted)return 0;
                    }
                }
                if(fl&2u)break;
                q+=el;
            }
            if(!(flags&1u))return collect?(int)ntfs_dir_cache_count:-1;
            static uint8_t bitmap[8192];uint64_t bitmap_size=0;
            long long bn=ntfs_read_attr_stream(v,rec,used,0xB0,"$I30",0,bitmap,sizeof bitmap,&bitmap_size);
            if(bn<0||bitmap_size>sizeof bitmap)return -1;
            uint64_t alloc_size=0;uint8_t size_probe=0;
            if(ntfs_read_attr_stream(v,rec,used,0xA0,"$I30",0,&size_probe,0,&alloc_size)<0||!alloc_size||alloc_size%block_size)return -1;
            static uint8_t block[65536];
            uint64_t blocks=alloc_size/block_size;
            if(blocks>bitmap_size*8)blocks=bitmap_size*8;
            for(uint64_t bi=0;bi<blocks;bi++){
                if(!(bitmap[bi>>3]&(1u<<(bi&7))))continue;
                uint64_t got=0;
                long long nr=ntfs_read_attr_stream(v,rec,used,0xA0,"$I30",bi*block_size,block,block_size,&got);
                if(nr!=(long long)block_size||got<block_size||memcmp(block,"INDX",4))return -1;
                uint16_t usa=le16(block+4),uc=le16(block+6);
                uint32_t sectors=block_size/v->sector_size;
                if(!sectors||block_size%v->sector_size||uc!=sectors+1||usa<24||usa+(uint32_t)uc*2>block_size)return -1;
                uint16_t seq=le16(block+usa);int fix=1;
                for(uint32_t si=0;si<sectors;si++){
                    uint8_t*tail=block+(si+1)*v->sector_size-2;
                    if(le16(tail)!=seq){fix=0;break;}
                    memcpy(tail,block+usa+2*(si+1),2);
                }
                if(!fix)return -1;
                uint32_t be=le32(block+24),bl=le32(block+28);
                if(be>block_size-24||bl>block_size-24||bl<be)return -1;
                q=24+be;end=24+bl;
                while(q+16<=end){
                    uint16_t el=le16(block+q+8),kl=le16(block+q+10),fl=le16(block+q+12);
                    if(el<16||q+el>end||kl>el-16)return -1;
                    if(!(fl&2u)){
                        if(collect){
                            dirent_t item;
                            if(ntfs_index_entry_match(block+q,el,kl,0,0,&item)){
                                if(ntfs_dir_cache_count>=NTFS_DIR_CACHE_MAX)return -1;
                                ntfs_dir_cache[ntfs_dir_cache_count++]=item;
                            }
                        }else if(ntfs_index_entry_match(block+q,el,kl,name,outref,outdir)){
                            if(name)return 0;
                            if(found++==wanted)return 0;
                        }
                    }
                    if(fl&2u)break;
                    q+=el;
                }
            }
            return collect?(int)ntfs_dir_cache_count:-1;
        }
        p+=al;
    }
    return collect?(int)ntfs_dir_cache_count:-1;
}

static int ntfs_directory_cache_load(ntfs_volume_t*v,const char*path){
    if(ntfs_dir_cache_valid&&!strcmp(ntfs_dir_cache_path,path))return 0;
    ntfs_dir_cache_valid=0;ntfs_dir_cache_count=0;
    DbgPrint("ntfs: readdir cache begin %s\n",path);
    uint64_t ref=0;
    if(ntfs_find_path(v,path,&ref)){DbgPrint("ntfs: readdir path lookup failed %s\n",path);return -1;}
    DbgPrint("ntfs: readdir path resolved ref=%llu\n",(unsigned long long)ref);
    static uint8_t rec[65536];
    if(ref==5?read_mft_record(v,5,rec):read_checked_mft_reference(v,ref,rec)){DbgPrint("ntfs: readdir MFT read failed\n");return -1;}
    if(!(le16(rec+22)&2u)){DbgPrint("ntfs: readdir target is not directory\n");return -1;}
    DbgPrint("ntfs: readdir collecting index\n");
    int n=ntfs_index_entries(v,rec,le32(rec+24),0,-2,0,0);
    DbgPrint("ntfs: readdir index collection returned %d\n",n);
    if(n<0||n>NTFS_DIR_CACHE_MAX){ntfs_dir_cache_count=0;return -1;}
    size_t len=strlen(path);if(len>=sizeof ntfs_dir_cache_path)return -1;
    memcpy(ntfs_dir_cache_path,path,len+1);ntfs_dir_cache_count=(uint32_t)n;ntfs_dir_cache_valid=1;
    return 0;
}


/* Read and validate $I30 root and allocated index blocks, including USA fixups. */
static int ntfs_index_find(ntfs_volume_t*v,uint64_t dir,const char*name,uint64_t*out){
    static uint8_t rec[65536];DbgPrint("ntfs: index lookup dir=%llu name=%s begin\n",(unsigned long long)dir,name);
    if(dir==5?read_mft_record(v,5,rec):read_checked_mft_reference(v,dir,rec)){DbgPrint("ntfs: index lookup MFT read failed\n");return -1;}
    int r=ntfs_index_entries(v,rec,le32(rec+24),name,-1,out,0);DbgPrint("ntfs: index lookup dir=%llu result=%d\n",(unsigned long long)dir,r);return r;
}
static int ntfs_find_path(ntfs_volume_t*v,const char*path,uint64_t*out){
    uint64_t dir=5;const char*p=path;while(*p=='/'||*p=='\\')p++;
    if(!*p){*out=5;return 0;}
    while(*p){char part[96];uint32_t n=0;while(*p&&*p!='/'&&*p!='\\'){if(n+1>=sizeof part)return -1;part[n++]=*p++;}part[n]=0;while(*p=='/'||*p=='\\')p++;
        uint64_t next;if(ntfs_index_find(v,dir,part,&next))return -1;dir=next;
        if(*p){static uint8_t rec[65536];if(read_checked_mft_reference(v,dir,rec)||!(le16(rec+22)&2))return -1;}
    }
    *out=dir;return 0;
}
static long long ntfs_read_record_data(ntfs_volume_t*v,uint64_t reference,uint64_t offset,void*buffer,uint64_t length){
    static uint8_t rec[65536];if(read_mft_reference(v,reference,rec))return -1;
    uint32_t first=le16(rec+20),used=le32(rec+24);if(first<48||used>v->record_size||first>=used)return -1;
    uint32_t p=first;while(p+24<=used){
        uint32_t type=le32(rec+p);if(type==0xFFFFFFFFu)break;uint32_t al=le32(rec+p+4);
        if(al<24||p+al>used)return -1;
        if(type==0x80&&rec[p+9]==0){
            uint64_t size=0;if(rec[p+8]==0){uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);if(vo>al||vl>al-vo)return -1;size=vl;if(offset>=size)return 0;if(length>size-offset)length=size-offset;memcpy(buffer,rec+p+vo+offset,(size_t)length);return (long long)length;}
            if(al<64)return -1;size=le64(rec+p+48);if(offset>=size)return 0;if(length>size-offset)length=size-offset;
            uint16_t ro=le16(rec+p+32);if(ro>=al)return -1;uint16_t rl=0;if(ntfs_mapping_pairs_size(rec+p+ro,al-ro,&rl))return -1;
            uint64_t done=0;while(done<length){uint64_t pos=offset+done,vcn=pos/v->cluster_size,co=pos%v->cluster_size;uint64_t lcn=0;int run_status=run_vcn_lcn_ex(rec+p+ro,rl,vcn,&lcn);uint32_t take=v->cluster_size-(uint32_t)co;if(take>length-done)take=(uint32_t)(length-done);
                if(run_status==1){memset((uint8_t*)buffer+done,0,take);}else if(run_status<0||ntfs_read_cluster_bytes(v,lcn,(uint32_t)co,take,(uint8_t*)buffer+done))return -1;
                done+=take;
            }return (long long)done;
        }
        p+=al;
    }
    return -1;
}

static long long ntfs_write_attr_stream(ntfs_volume_t*,uint64_t,uint32_t,const char*,uint64_t,const uint8_t*,uint64_t);
static int ntfs_write_mft_record(ntfs_volume_t*,uint64_t,const uint8_t*);
static void ntfs_volume_lock(ntfs_volume_t*);
static void ntfs_volume_unlock(ntfs_volume_t*);
static int ntfs_set_volume_dirty(ntfs_volume_t*,int);
static int ntfs_bitmap_update(ntfs_volume_t*,uint64_t,int);
static int ntfs_cluster_is_metadata(ntfs_volume_t*,uint64_t);
/* Writable $I30 index engine. Mutations serialize metadata writes, keep the
   volume dirty throughout the multi-write rebuild, and clear it only after the
   root, allocation bitmap, and index blocks are committed. */
#define NTFS_IX_MAX_ENTRIES 4096
#define NTFS_IX_KEY_MAX 576
#define NTFS_IX_MAX_BLOCKS 1024
#define NTFS_IX_ENTRY_MAX 608
typedef struct { uint16_t len,keylen; uint8_t bytes[NTFS_IX_ENTRY_MAX]; } ntfs_ix_entry_t;
typedef struct { uint64_t vcn; uint16_t max_entry,max_leaf_slot; } ntfs_ix_node_t;
typedef struct { uint64_t lcn,len; } ntfs_ix_run_t;
static ntfs_ix_entry_t ntfs_ix_entries[NTFS_IX_MAX_ENTRIES];
static ntfs_ix_node_t ntfs_ix_nodes_a[NTFS_IX_MAX_BLOCKS],ntfs_ix_nodes_b[NTFS_IX_MAX_BLOCKS];
static uint8_t ntfs_ix_bitmap[8192],ntfs_ix_new_bitmap[8192],ntfs_ix_block[65536];
static uint16_t ntfs_ix_old_slots[NTFS_IX_MAX_BLOCKS],ntfs_ix_leaf_first[NTFS_IX_MAX_BLOCKS],ntfs_ix_leaf_count[NTFS_IX_MAX_BLOCKS];
static uint32_t ntfs_ix_count,ntfs_ix_old_count;
static uint8_t ntfs_ix_rec[65536],ntfs_ix_childrec[65536],ntfs_ix_rootdata[65536],ntfs_ix_rootentries[65536],ntfs_ix_builddata[65536],ntfs_ix_parentdata[65536];
static uint16_t ntfs_ix_upcase[65536];
static ntfs_ix_run_t ntfs_ix_runs[NTFS_IX_MAX_BLOCKS];
static uint64_t ntfs_ix_new_clusters[NTFS_IX_MAX_BLOCKS];
static volatile uint32_t ntfs_ix_workspace_lock;
static void ix_put16(uint8_t*p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void ix_put32(uint8_t*p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static void ix_put64(uint8_t*p,uint64_t v){ix_put32(p,(uint32_t)v);ix_put32(p+4,(uint32_t)(v>>32));}
static uint32_t ix_align8(uint32_t n){return (n+7u)&~7u;}
static int ix_load_upcase(ntfs_volume_t*v){static uint8_t rec[65536];if(v->record_size>sizeof rec||read_mft_record(v,10,rec))return -1;uint64_t ref=((uint64_t)le16(rec+16)<<48)|10ULL;return ntfs_read_record_data(v,ref,0,ntfs_ix_upcase,sizeof ntfs_ix_upcase)==(long long)sizeof ntfs_ix_upcase?0:-1;}
static int ix_name_compare(const uint8_t*a,const uint8_t*b){
    if(!a||!b)return 0;
    uint8_t an=a[64],bn=b[64];uint32_t n=an<bn?an:bn;
    for(uint32_t i=0;i<n;i++){uint16_t x=ntfs_ix_upcase[le16(a+66+i*2)],y=ntfs_ix_upcase[le16(b+66+i*2)];if(x!=y)return x<y?-1:1;}
    if(an!=bn)return an<bn?-1:1;
    return a[65]==b[65]?0:(a[65]<b[65]?-1:1);
}
static int ix_entry_compare(const ntfs_ix_entry_t*a,const ntfs_ix_entry_t*b){return ix_name_compare(a->bytes+16,b->bytes+16);}
static int ix_same_filename(const uint8_t*a,const uint8_t*b){if(a[64]!=b[64])return 0;for(uint32_t i=0;i<a[64];i++)if(ntfs_ix_upcase[le16(a+66+i*2)]!=ntfs_ix_upcase[le16(b+66+i*2)])return 0;return 1;}
static void ix_swap_entries(uint32_t a,uint32_t b){if(a==b)return;ntfs_ix_entry_t t=ntfs_ix_entries[a];ntfs_ix_entries[a]=ntfs_ix_entries[b];ntfs_ix_entries[b]=t;}
static void ix_sift_entries(uint32_t root,uint32_t end){
    for(;;){uint32_t child=root*2+1;if(child>end)return;if(child+1<=end&&ix_entry_compare(&ntfs_ix_entries[child],&ntfs_ix_entries[child+1])<0)child++;if(ix_entry_compare(&ntfs_ix_entries[root],&ntfs_ix_entries[child])>=0)return;ix_swap_entries(root,child);root=child;}
}
static void ix_sort_entries(void){
    if(ntfs_ix_count<2)return;
    for(uint32_t start=(ntfs_ix_count-2)/2+1;start>0;){start--;ix_sift_entries(start,ntfs_ix_count-1);}
    for(uint32_t end=ntfs_ix_count-1;end>0;end--){ix_swap_entries(0,end);ix_sift_entries(0,end-1);}
}
static int ix_add_raw(const uint8_t*e,uint16_t el,uint16_t kl){
    if(ntfs_ix_count>=NTFS_IX_MAX_ENTRIES||kl<66||kl>NTFS_IX_KEY_MAX||el<16+kl)return -1;
    if(!((uint32_t)66+(uint32_t)e[16+64]*2<=kl)||!e[16+64])return -1;
    uint32_t n=ix_align8(16u+kl);if(n>NTFS_IX_ENTRY_MAX)return -1;
    ntfs_ix_entry_t*x=&ntfs_ix_entries[ntfs_ix_count++];memset(x,0,sizeof(*x));x->len=(uint16_t)n;x->keylen=kl;
    memcpy(x->bytes,e,16+kl);ix_put16(x->bytes+8,(uint16_t)n);ix_put16(x->bytes+10,kl);ix_put16(x->bytes+12,0);return 0;
}
static int ix_collect_node(const uint8_t*buf,uint32_t base,uint32_t end){
    uint32_t q=base;if(base>end)return -1;
    while(q+16<=end){
        uint16_t el=le16(buf+q+8),kl=le16(buf+q+10),fl=le16(buf+q+12);
        if(el<16||q+el>end||kl>el-16)return -1;
        if(fl&2u)return 0;
        uint32_t payload=16u+kl+((fl&1u)?8u:0u);if(payload>el)return -1;
        if(ix_add_raw(buf+q,el,kl))return -1;
        q+=el;
    }
    return -1;
}
static int ix_fix_block(ntfs_volume_t*v,uint8_t*b,uint32_t size){
    uint32_t sectors=size/v->sector_size;if(!sectors||size%v->sector_size)return -1;
    uint16_t usa=le16(b+4),cnt=le16(b+6);if(cnt!=sectors+1||usa<24||usa+(uint32_t)cnt*2>size)return -1;
    uint16_t seq=le16(b+usa);
    for(uint32_t i=0;i<sectors;i++){uint8_t*t=b+(i+1)*v->sector_size-2;if(le16(t)!=seq)return -1;memcpy(t,b+usa+2+i*2,2);}
    return 0;
}
static int ix_load(ntfs_volume_t*v,uint64_t dir,uint8_t*rec,uint32_t*root_attr,uint32_t*root_value,uint32_t*root_value_len,uint32_t*block_size,uint64_t*alloc_size,uint64_t*bitmap_size){
    uint32_t used=le32(rec+24),first=le16(rec+20);if(first<48||used>v->record_size||first>=used)return -1;
    *root_attr=*root_value=*root_value_len=0;*block_size=0;*alloc_size=*bitmap_size=0;ntfs_ix_count=ntfs_ix_old_count=0;
    uint32_t ap=first;
    while(ap+24<=used){uint32_t t=le32(rec+ap),al=le32(rec+ap+4);if(t==0xFFFFFFFFu)break;if(al<24||ap+al>used)return -1;
        if(t==0x90&&rec[ap+8]==0){uint32_t vl=le32(rec+ap+16);uint16_t vo=le16(rec+ap+20);if(rec[ap+8]||vo>al||vl>al-vo||vl<32)return -1;
            uint8_t*r=rec+ap+vo;*block_size=le32(r+8);if(*block_size<512||*block_size>65536||(*block_size&(*block_size-1)))return -1;
            uint32_t eo=le32(r+16),il=le32(r+20);if(eo<16||il<eo||16+il>vl)return -1;
            *root_attr=ap;*root_value=ap+vo;*root_value_len=vl;
            if(ix_collect_node(r,16+eo,16+il))return -1;
        }ap+=al;
    }
    if(!*root_attr)return -1;
    int has_children=(le32(rec+*root_value+28)&1u)!=0;
    uint8_t size_probe=0;
    long long an=ntfs_read_attr_stream(v,rec,used,0xA0,"$I30",0,&size_probe,0,alloc_size);
    long long bn=ntfs_read_attr_stream(v,rec,used,0xB0,"$I30",0,&size_probe,0,bitmap_size);
    if(an<0&&bn<0)return has_children?-1:0;
    if(an<0||bn<0||!*alloc_size||!*bitmap_size||*bitmap_size>sizeof(ntfs_ix_bitmap)||*alloc_size%*block_size||*block_size<v->cluster_size||*block_size%v->cluster_size)return -1;
    if(ntfs_read_attr_stream(v,rec,used,0xB0,"$I30",0,ntfs_ix_bitmap,*bitmap_size,bitmap_size)!=(long long)*bitmap_size)return -1;
    memcpy(ntfs_ix_new_bitmap,ntfs_ix_bitmap,(size_t)*bitmap_size);
    uint64_t slots=*alloc_size / *block_size;if(slots>*bitmap_size*8||slots>NTFS_IX_MAX_BLOCKS)return -1;
    for(uint64_t i=0;i<slots;i++)if(ntfs_ix_bitmap[i>>3]&(1u<<(i&7))){
        uint64_t got=0;long long n=ntfs_read_attr_stream(v,rec,used,0xA0,"$I30",i**block_size,ntfs_ix_block,*block_size,&got);
        if(n!=(long long)*block_size||got<*block_size||memcmp(ntfs_ix_block,"INDX",4)||ix_fix_block(v,ntfs_ix_block,*block_size))return -1;
        uint32_t eo=le32(ntfs_ix_block+24),il=le32(ntfs_ix_block+28);if(eo<16||il<eo||24+il>*block_size)return -1;
        if(has_children&&ix_collect_node(ntfs_ix_block,24+eo,24+il))return -1;
        if(ntfs_ix_old_count<NTFS_IX_MAX_BLOCKS)ntfs_ix_old_slots[ntfs_ix_old_count++]=(uint16_t)i;else return -1;
    }
    (void)dir;return 0;
}
static int ix_build_disk_node(ntfs_volume_t*v,uint64_t dir,uint32_t block_size,uint32_t slot,int internal,const uint8_t*entries,uint32_t bytes,uint64_t last_child){
    if(block_size>sizeof(ntfs_ix_block)||slot>=NTFS_IX_MAX_BLOCKS)return -1;
    memset(ntfs_ix_block,0,block_size);memcpy(ntfs_ix_block,"INDX",4);
    uint32_t sectors=block_size/v->sector_size;uint16_t usa=40,cnt=(uint16_t)(sectors+1);ix_put16(ntfs_ix_block+4,usa);ix_put16(ntfs_ix_block+6,cnt);
    uint64_t vcn=((uint64_t)slot*block_size)/v->cluster_size;ix_put64(ntfs_ix_block+16,vcn);
    uint32_t q=64;if(block_size<q+(internal?24u:16u)||bytes>block_size-q-(internal?24u:16u))return -1;if(bytes)memcpy(ntfs_ix_block+q,entries,bytes);q+=bytes;
    uint16_t endlen=(uint16_t)(internal?24:16);ix_put16(ntfs_ix_block+q+8,endlen);ix_put16(ntfs_ix_block+q+10,0);ix_put16(ntfs_ix_block+q+12,(uint16_t)(2u|(internal?1u:0u)));if(internal)ix_put64(ntfs_ix_block+q+16,last_child);q+=endlen;
    ix_put32(ntfs_ix_block+24,40);ix_put32(ntfs_ix_block+28,q-24);ix_put32(ntfs_ix_block+32,block_size-24);ix_put32(ntfs_ix_block+36,internal?1u:0u);
    uint16_t seq=1;ix_put16(ntfs_ix_block+usa,seq);
    for(uint32_t i=0;i<sectors;i++){uint8_t*t=ntfs_ix_block+(i+1)*v->sector_size-2;ix_put16(ntfs_ix_block+usa+2+i*2,le16(t));ix_put16(t,seq);}
    return ntfs_write_attr_stream(v,dir,0xA0,"$I30",(uint64_t)slot*block_size,ntfs_ix_block,block_size)==(long long)block_size?0:-1;
}
static uint32_t ix_make_internal_entries(const ntfs_ix_node_t*children,uint32_t count,uint8_t*out,uint32_t cap){
    uint32_t q=0;if(count<2)return 0;
    for(uint32_t i=0;i+1<count;i++){const ntfs_ix_entry_t*e=&ntfs_ix_entries[children[i].max_entry];uint32_t n=ix_align8(24u+e->keylen);if(q+n>cap)return 0;memset(out+q,0,n);memcpy(out+q,e->bytes,16+e->keylen);ix_put16(out+q+8,(uint16_t)n);ix_put16(out+q+10,e->keylen);ix_put16(out+q+12,1);ix_put64(out+q+n-8,children[i].vcn);q+=n;}
    return q;
}
static int ix_alloc_slot(ntfs_volume_t*v,uint64_t dir,uint32_t block_size,uint64_t alloc_size,uint64_t bitmap_size,uint32_t*slot){
    uint64_t n=alloc_size/block_size,limit=bitmap_size*8;if(n>limit)n=limit;if(n>NTFS_IX_MAX_BLOCKS)n=NTFS_IX_MAX_BLOCKS;
    for(uint32_t i=0;i<n;i++)if(!(ntfs_ix_new_bitmap[i>>3]&(1u<<(i&7)))){ntfs_ix_new_bitmap[i>>3]|=(uint8_t)(1u<<(i&7));*slot=i;return 0;}
    (void)v;(void)dir;return -1;
}
static int ix_write_leaf(ntfs_volume_t*v,uint64_t dir,uint32_t bs,uint64_t as,uint64_t bm,uint32_t first,uint32_t count,ntfs_ix_node_t*out){
    uint32_t q=0;for(uint32_t i=0;i<count;i++){ntfs_ix_entry_t*e=&ntfs_ix_entries[first+i];if(q+e->len>bs-80)return -1;memcpy(ntfs_ix_builddata+q,e->bytes,e->len);q+=e->len;}
    uint32_t slot;if(ix_alloc_slot(v,dir,bs,as,bm,&slot)||ix_build_disk_node(v,dir,bs,slot,0,ntfs_ix_builddata,q,0))return -1;
    out->vcn=((uint64_t)slot*bs)/v->cluster_size;out->max_entry=(uint16_t)(first+count-1);out->max_leaf_slot=(uint16_t)slot;return 0;
}
static int ix_remove_leaf_key(ntfs_volume_t*v,uint64_t dir,uint32_t bs,uint32_t slot,uint16_t key_index){
    if(read_mft_record(v,dir&0x0000FFFFFFFFFFFFULL,ntfs_ix_rec))return -1;
    uint64_t got=0;long long n=ntfs_read_attr_stream(v,ntfs_ix_rec,le32(ntfs_ix_rec+24),0xA0,"$I30",(uint64_t)slot*bs,ntfs_ix_block,bs,&got);
    if(n!=(long long)bs||got<bs||memcmp(ntfs_ix_block,"INDX",4)||ix_fix_block(v,ntfs_ix_block,bs))return -1;
    uint32_t eo=le32(ntfs_ix_block+24),il=le32(ntfs_ix_block+28),q=24+eo,end=24+il,used=0;int removed=0;if(le32(ntfs_ix_block+36)!=0||eo<16||il<eo||24+il>bs)return -1;
    while(q+16<=end){uint16_t el=le16(ntfs_ix_block+q+8),kl=le16(ntfs_ix_block+q+10),fl=le16(ntfs_ix_block+q+12);if(el<16||q+el>end||kl>el-16||(fl&1u))return -1;if(fl&2u)break;
        if(!removed&&le64(ntfs_ix_block+q)==le64(ntfs_ix_entries[key_index].bytes)&&kl==ntfs_ix_entries[key_index].keylen&&!memcmp(ntfs_ix_block+q+16,ntfs_ix_entries[key_index].bytes+16,kl)){removed=1;q+=el;continue;}
        if(used+el>bs-80)return -1;memcpy(ntfs_ix_builddata+used,ntfs_ix_block+q,el);used+=el;q+=el;
    }
    if(!removed)return -1;return ix_build_disk_node(v,dir,bs,slot,0,ntfs_ix_builddata,used,0);
}
static int ix_write_parent(ntfs_volume_t*v,uint64_t dir,uint32_t bs,uint64_t as,uint64_t bm,const ntfs_ix_node_t*children,uint32_t count,ntfs_ix_node_t*out){
    uint32_t q=ix_make_internal_entries(children,count,ntfs_ix_parentdata,bs-80);if(count<2||!q)return -1;
    /* A B-tree separator is promoted out of its left subtree, not duplicated. */
    for(uint32_t i=0;i+1<count;i++)if(ix_remove_leaf_key(v,dir,bs,children[i].max_leaf_slot,children[i].max_entry))return -1;
    uint32_t slot;if(ix_alloc_slot(v,dir,bs,as,bm,&slot)||ix_build_disk_node(v,dir,bs,slot,1,ntfs_ix_parentdata,q,children[count-1].vcn))return -1;
    out->vcn=((uint64_t)slot*bs)/v->cluster_size;out->max_entry=children[count-1].max_entry;out->max_leaf_slot=children[count-1].max_leaf_slot;return 0;
}
static uint32_t ix_group_size(uint32_t total,uint32_t pos){uint32_t left=total-pos,n=left>3?3:left;if(left-n==1)n--;return n;}
static int ix_replace_root(ntfs_volume_t*v,uint64_t dir,uint8_t*rec,uint32_t attr,uint32_t value,uint32_t old_value_len,const uint8_t*entries,uint32_t entry_bytes,int internal,uint64_t last_child){
    uint32_t old_al=le32(rec+attr+4),vo=le16(rec+attr+20),used=le32(rec+24),allocated=le32(rec+28);
    uint32_t new_vlen=32+entry_bytes+(internal?24:16),new_al=ix_align8(vo+new_vlen);
    if(attr+old_al>used||new_al>old_al+allocated-used)return -1;
    uint32_t tail=used-(attr+old_al);if(new_al!=old_al)memmove(rec+attr+new_al,rec+attr+old_al,tail);
    ix_put32(rec+attr+4,new_al);ix_put32(rec+attr+16,new_vlen);
    uint32_t saved_block_size=le32(rec+value+8);uint8_t saved_clusters=rec[value+12];uint8_t*r=rec+attr+vo;memset(r,0,new_vlen);(void)old_value_len;
    /* Preserve indexed attribute type, collation rule, block size and clusters/block. */
    ix_put32(r,0x30);ix_put32(r+4,1);ix_put32(r+8,saved_block_size);r[12]=saved_clusters;
    ix_put32(r+16,16);ix_put32(r+20,16+entry_bytes+(internal?24:16));ix_put32(r+24,16+entry_bytes+(internal?24:16));ix_put32(r+28,internal?1u:0u);
    if(entry_bytes)memcpy(r+32,entries,entry_bytes);
    uint32_t q=32+entry_bytes;ix_put16(r+q+8,(uint16_t)(internal?24:16));ix_put16(r+q+12,(uint16_t)(2u|(internal?1u:0u)));if(internal)ix_put64(r+q+16,last_child);
    ix_put32(rec+24,used-old_al+new_al);
    return ntfs_write_mft_record(v,dir&0x0000FFFFFFFFFFFFULL,rec);
}



static int ix_encode_runlist(const uint64_t*clusters,uint32_t count,uint8_t*out,uint32_t capacity,uint32_t*out_length){
    if(!clusters||!count||!out||!out_length)return -1;
    uint32_t used=0;int64_t previous=0;
    for(uint32_t i=0;i<count;){
        uint32_t run=1;while(i+run<count&&clusters[i+run]==clusters[i]+run)run++;
        if(clusters[i]>INT64_MAX||used+10>=capacity)return -1;
        int64_t delta=(int64_t)clusters[i]-previous;out[used++]=0x81;out[used++]=(uint8_t)run;
        for(uint32_t b=0;b<8;b++)out[used++]=(uint8_t)((uint64_t)delta>>(8*b));
        previous=(int64_t)clusters[i];i+=run;
    }
    if(used>=capacity)return -1;out[used++]=0;*out_length=used;return 0;
}
#define NTFS_IX_INITIAL_BLOCKS 128
#define NTFS_IX_FALLBACK_BLOCKS 16
static int ix_create_initial_allocation(ntfs_volume_t*v,uint64_t dir,uint32_t block_size){
    if(!v||(v->dirty&&!v->write_transaction)||block_size!=v->cluster_size||block_size<512)return -1;
    uint64_t clusters[NTFS_IX_INITIAL_BLOCKS],total=v->total_sectors/(v->cluster_size/v->sector_size);uint32_t got=0;
    uint64_t run_start=0;uint32_t run=0;
    for(uint64_t c=16;c<total;c++){
        int used=ntfs_cluster_is_metadata(v,c)?1:ntfs_cluster_allocated(v,c);if(used<0)return -1;
        if(used){run=0;continue;}if(!run)run_start=c;run++;
        if(run==NTFS_IX_INITIAL_BLOCKS){got=NTFS_IX_INITIAL_BLOCKS;for(uint32_t i=0;i<got;i++)clusters[i]=run_start+i;break;}
    }
    if(!got){
        for(uint64_t c=16;c<total&&got<NTFS_IX_FALLBACK_BLOCKS;c++){
            if(ntfs_cluster_is_metadata(v,c))continue;
            int used=ntfs_cluster_allocated(v,c);if(used<0)return -1;if(used)continue;
            clusters[got++]=c;
        }
    }
    if(got<NTFS_IX_FALLBACK_BLOCKS)return -1;
    uint8_t mp[256];uint32_t ml=0;if(ix_encode_runlist(clusters,got,mp,sizeof mp,&ml))return -1;
    uint32_t bitmap_bytes=(got+7)/8,bitmap_attr_len=ix_align8(32+bitmap_bytes);
    uint8_t alloc[512],bitmap[64];memset(alloc,0,sizeof alloc);memset(bitmap,0,sizeof bitmap);
    uint32_t alen=ix_align8(72+ml);if(alen>sizeof alloc)return -1;
    ix_put32(alloc,0xA0);ix_put32(alloc+4,alen);alloc[8]=1;alloc[9]=4;ix_put16(alloc+10,64);ix_put64(alloc+16,0);ix_put64(alloc+24,got-1);ix_put16(alloc+32,72);
    ix_put64(alloc+40,(uint64_t)got*v->cluster_size);ix_put64(alloc+48,(uint64_t)got*block_size);ix_put64(alloc+56,(uint64_t)got*block_size);
    ix_put16(alloc+64,0x24);ix_put16(alloc+66,0x49);ix_put16(alloc+68,0x33);ix_put16(alloc+70,0x30);memcpy(alloc+72,mp,ml);
    ix_put32(bitmap,0xB0);ix_put32(bitmap+4,bitmap_attr_len);bitmap[9]=4;ix_put16(bitmap+10,24);ix_put32(bitmap+16,bitmap_bytes);ix_put16(bitmap+20,32);ix_put16(bitmap+24,0x24);ix_put16(bitmap+26,0x49);ix_put16(bitmap+28,0x33);ix_put16(bitmap+30,0x30);
    uint32_t used=le32(ntfs_ix_rec+24),allocated=le32(ntfs_ix_rec+28);if(used<4||used>allocated)return -1;
    uint16_t next_id=0;for(uint32_t p=le16(ntfs_ix_rec+20);p+8<=used;){uint32_t t=le32(ntfs_ix_rec+p),l=le32(ntfs_ix_rec+p+4);if(t==0xFFFFFFFFu)break;if(l<24||p+l>used)return -1;uint16_t id=le16(ntfs_ix_rec+p+14);if(id>=next_id){if(id==0xFFFFu)return -1;next_id=id+1;}p+=l;}
    if(next_id==0xFFFFu)return -1;
    ix_put16(alloc+14,next_id);ix_put16(bitmap+14,(uint16_t)(next_id+1));
    uint32_t insert=used-4,extra=alen+bitmap_attr_len;if(extra>allocated-used)return -1;
    uint32_t marked=0;for(;marked<got;marked++)if(ntfs_bitmap_update(v,clusters[marked],1)){for(uint32_t j=0;j<marked;j++)ntfs_bitmap_update(v,clusters[j],0);return -1;}
    memmove(ntfs_ix_rec+insert+extra,ntfs_ix_rec+insert,used-insert);memcpy(ntfs_ix_rec+insert,alloc,alen);memcpy(ntfs_ix_rec+insert+alen,bitmap,bitmap_attr_len);ix_put32(ntfs_ix_rec+24,used+extra);
    return ntfs_write_mft_record(v,dir&0x0000FFFFFFFFFFFFULL,ntfs_ix_rec);
}

static int ix_apply_mutation(uint64_t child,const uint8_t*key,uint32_t keylen,int remove){
    uint32_t found=UINT32_MAX;
    for(uint32_t i=0;i<ntfs_ix_count;i++)if(le64(ntfs_ix_entries[i].bytes)==child&&ntfs_ix_entries[i].keylen==keylen&&!memcmp(ntfs_ix_entries[i].bytes+16,key,keylen)){found=i;break;}
    if(remove){if(found==UINT32_MAX)return -1;for(uint32_t i=found+1;i<ntfs_ix_count;i++)ntfs_ix_entries[i-1]=ntfs_ix_entries[i];ntfs_ix_count--;return 0;}
    if(found!=UINT32_MAX)return -1;
    for(uint32_t i=0;i<ntfs_ix_count;i++)if(le64(ntfs_ix_entries[i].bytes)!=child&&ix_same_filename(ntfs_ix_entries[i].bytes+16,key))return -1;
    uint8_t ent[NTFS_IX_ENTRY_MAX];uint32_t el=ix_align8(16+keylen);memset(ent,0,sizeof ent);ix_put64(ent,child);ix_put16(ent+8,(uint16_t)el);ix_put16(ent+10,(uint16_t)keylen);memcpy(ent+16,key,keylen);
    return ix_add_raw(ent,(uint16_t)el,(uint16_t)keylen);
}
static int ix_apply_file_names(uint64_t dir,uint64_t child,int remove){
    uint32_t used=le32(ntfs_ix_childrec+24),first=le16(ntfs_ix_childrec+20),count=0;
    if(first<48||used>65536)return -1;
    for(uint32_t p=first;p+24<=used;){
        uint32_t t=le32(ntfs_ix_childrec+p),al=le32(ntfs_ix_childrec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x30&&ntfs_ix_childrec[p+8]==0){
            uint32_t vl=le32(ntfs_ix_childrec+p+16);uint16_t vo=le16(ntfs_ix_childrec+p+20);
            if(vo>al||vl>al-vo)return -1;
            const uint8_t*k=ntfs_ix_childrec+p+vo;
            if(vl>=66&&vl<=NTFS_IX_KEY_MAX&&k[64]&&66u+(uint32_t)k[64]*2u<=vl&&le64(k)==dir){
                if(ix_apply_mutation(child,k,vl,remove))return -1;count++;
            }
        }
        p+=al;
    }
    return count?0:-1;
}

static int ix_find_named_attr(uint8_t*rec,uint32_t used,uint32_t type,const char*name,uint32_t*out){
    uint32_t first=le16(rec+20);for(uint32_t p=first;p+24<=used;){uint32_t t=le32(rec+p),al=le32(rec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;if(t==type&&ntfs_attr_name_is(rec+p,al,name)){*out=p;return 0;}p+=al;}return -1;
}
static int ix_resize_attr(uint8_t*rec,uint32_t*used,uint32_t attr,uint32_t new_length){
    uint32_t old=le32(rec+attr+4),allocated=le32(rec+28);if(old<24||attr+old>*used||new_length<24)return -1;
    if(new_length>old&&new_length-old>allocated-*used)return -1;
    memmove(rec+attr+new_length,rec+attr+old,*used-(attr+old));*used=*used-old+new_length;ix_put32(rec+attr+4,new_length);ix_put32(rec+24,*used);return 0;
}
static int ix_parse_allocation_runs(const uint8_t*attr,uint32_t attr_length,uint16_t*count,uint64_t*clusters){
    uint16_t ro=le16(attr+32);if(ro<64||ro>=attr_length)return -1;uint32_t p=ro;int64_t lcn=0;*count=0;*clusters=0;
    while(p<attr_length&&attr[p]){
        uint8_t h=attr[p++],a=h&15,b=h>>4;if(!a||a>8||b>8||p+a+b>attr_length)return -1;
        uint64_t len=0,raw=0;for(uint8_t i=0;i<a;i++)len|=(uint64_t)attr[p+i]<<(8*i);p+=a;if(!len)return -1;
        if(!b)return -1;for(uint8_t i=0;i<b;i++)raw|=(uint64_t)attr[p+i]<<(8*i);if(b<8&&(attr[p+b-1]&0x80))raw|=(~0ULL)<<(8*b);
        int64_t delta=(int64_t)raw;if((delta>0&&lcn>INT64_MAX-delta)||(delta<0&&lcn<INT64_MIN-delta))return -1;lcn+=delta;p+=b;if(lcn<0||*count>=NTFS_IX_MAX_BLOCKS||*clusters>UINT64_MAX-len)return -1;
        ntfs_ix_run_t*r=&ntfs_ix_runs[(*count)++];r->lcn=(uint64_t)lcn;r->len=len;*clusters+=len;
    }
    return p<attr_length&&attr[p]==0?0:-1;
}
static int ix_encode_allocation_runs(uint16_t count,uint8_t*out,uint32_t cap,uint32_t*out_length){
    uint32_t used=0;int64_t previous=0;
    for(uint16_t i=0;i<count;i++){
        uint64_t start=ntfs_ix_runs[i].lcn,remain=ntfs_ix_runs[i].len;
        while(remain){uint32_t part=remain>255?255:(uint32_t)remain;if(start>INT64_MAX||used+11>cap)return -1;int64_t delta=(int64_t)start-previous;out[used++]=0x81;out[used++]=(uint8_t)part;for(uint32_t b=0;b<8;b++)out[used++]=(uint8_t)((uint64_t)delta>>(8*b));previous=(int64_t)start;start+=part;remain-=part;}
    }
    if(used>=cap)return -1;out[used++]=0;*out_length=used;return 0;
}
static int ix_find_new_cluster(ntfs_volume_t*v,uint64_t start,const uint64_t*chosen,uint32_t chosen_count,uint64_t*result){
    uint64_t total=v->total_sectors/(v->cluster_size/v->sector_size);
    for(uint32_t pass=0;pass<2;pass++){uint64_t begin=pass?16:start,end=pass?start:total;for(uint64_t c=begin;c<end&&c<total;c++){int skip=0;for(uint32_t i=0;i<chosen_count;i++)if(chosen[i]==c){skip=1;break;}if(skip||ntfs_cluster_is_metadata(v,c))continue;int used=ntfs_cluster_allocated(v,c);if(used<0)return -1;if(!used){*result=c;return 0;}}}
    return -1;
}
static int ix_grow_allocation(ntfs_volume_t*v,uint64_t dir,uint32_t add_blocks,uint32_t block_size){
    if(!add_blocks||v->record_size>sizeof ntfs_ix_rec)return -1;
    if(add_blocks>NTFS_IX_MAX_BLOCKS)return -1;
    if(read_checked_mft_reference(v,dir,ntfs_ix_rec))return -1;
    uint32_t used=le32(ntfs_ix_rec+24),aa=0,ba=0;if(ix_find_named_attr(ntfs_ix_rec,used,0xA0,"$I30",&aa)||ix_find_named_attr(ntfs_ix_rec,used,0xB0,"$I30",&ba))return -1;
    uint32_t old_al=le32(ntfs_ix_rec+aa+4);uint64_t old_data=le64(ntfs_ix_rec+aa+48),old_blocks=old_data/block_size;if(!old_blocks||old_data%block_size||old_blocks+add_blocks>NTFS_IX_MAX_BLOCKS)return -1;
    uint16_t run_count=0;uint64_t run_clusters=0;if(ix_parse_allocation_runs(ntfs_ix_rec+aa,old_al,&run_count,&run_clusters)||run_clusters!=old_blocks)return -1;
    uint32_t old_bitmap_len=le32(ntfs_ix_rec+ba+16);uint16_t bitmap_vo=le16(ntfs_ix_rec+ba+20);if(ntfs_ix_rec[ba+8]||bitmap_vo>le32(ntfs_ix_rec+ba+4)||old_bitmap_len>le32(ntfs_ix_rec+ba+4)-bitmap_vo)return -1;
    uint32_t new_blocks=(uint32_t)old_blocks+add_blocks,new_bitmap_len=(new_blocks+7)/8;uint32_t got=0;
    uint64_t next_lcn=ntfs_ix_runs[run_count-1].lcn+ntfs_ix_runs[run_count-1].len;
    while(got<add_blocks){uint64_t c;if(ix_find_new_cluster(v,next_lcn,ntfs_ix_new_clusters,got,&c))return -1;ntfs_ix_new_clusters[got++]=c;next_lcn=c+1;}
    for(uint32_t i=0;i<got;i++){
        uint64_t c=ntfs_ix_new_clusters[i];if(run_count&&ntfs_ix_runs[run_count-1].lcn+ntfs_ix_runs[run_count-1].len==c)ntfs_ix_runs[run_count-1].len++;
        else{if(run_count>=NTFS_IX_MAX_BLOCKS)return -1;ntfs_ix_runs[run_count].lcn=c;ntfs_ix_runs[run_count].len=1;run_count++;}
    }
    static uint8_t mapping[16384];uint32_t mapping_len=0;if(ix_encode_allocation_runs(run_count,mapping,sizeof mapping,&mapping_len))return -1;
    uint16_t ro=le16(ntfs_ix_rec+aa+32);uint32_t new_al=ix_align8((uint32_t)ro+mapping_len);
    uint16_t bvo=le16(ntfs_ix_rec+ba+20);uint32_t new_bitmap_al=ix_align8((uint32_t)bvo+new_bitmap_len);
    int64_t extra=(int64_t)new_al-(int64_t)old_al+(int64_t)new_bitmap_al-(int64_t)le32(ntfs_ix_rec+ba+4);if(extra>(int64_t)(le32(ntfs_ix_rec+28)-used))return -1;
    uint32_t marked=0;for(;marked<got;marked++)if(ntfs_bitmap_update(v,ntfs_ix_new_clusters[marked],1)){for(uint32_t j=0;j<marked;j++)ntfs_bitmap_update(v,ntfs_ix_new_clusters[j],0);return -1;}
    if(ix_resize_attr(ntfs_ix_rec,&used,aa,new_al))return -1;
    memcpy(ntfs_ix_rec+aa+ro,mapping,mapping_len);ix_put64(ntfs_ix_rec+aa+24,new_blocks-1);ix_put64(ntfs_ix_rec+aa+40,(uint64_t)new_blocks*v->cluster_size);ix_put64(ntfs_ix_rec+aa+48,(uint64_t)new_blocks*block_size);ix_put64(ntfs_ix_rec+aa+56,(uint64_t)new_blocks*block_size);
    if(ix_find_named_attr(ntfs_ix_rec,used,0xB0,"$I30",&ba))return -1;
    if(ix_resize_attr(ntfs_ix_rec,&used,ba,new_bitmap_al))return -1;
    bvo=le16(ntfs_ix_rec+ba+20);ix_put32(ntfs_ix_rec+ba+16,new_bitmap_len);memcpy(ntfs_ix_rec+ba+bvo,ntfs_ix_new_bitmap,old_bitmap_len);memset(ntfs_ix_rec+ba+bvo+old_bitmap_len,0,new_bitmap_len-old_bitmap_len);
    return ntfs_write_mft_record(v,dir&0x0000FFFFFFFFFFFFULL,ntfs_ix_rec);
}
static uint32_t ix_required_blocks(uint32_t count,uint32_t block_size){
    uint32_t leaves=0,at=0;while(at<count){uint32_t bytes=0,start=at;while(at<count&&bytes+ntfs_ix_entries[at].len<=block_size-80){bytes+=ntfs_ix_entries[at].len;at++;}if(at==start)return NTFS_IX_MAX_BLOCKS+1;leaves++;}
    if(!leaves)return 0;uint32_t total=leaves,n=leaves;while(n>1){uint32_t groups=0,pos=0;while(pos<n){uint32_t g=ix_group_size(n,pos);if(g<2)return NTFS_IX_MAX_BLOCKS+1;groups++;pos+=g;}if(total>NTFS_IX_MAX_BLOCKS-groups)return NTFS_IX_MAX_BLOCKS+1;total+=groups;n=groups;}return total;
}

static int ix_mutate_body(ntfs_volume_t*v,uint64_t dir,uint64_t child,int remove){
    if((v->dirty&&!v->write_transaction)||v->record_size>sizeof ntfs_ix_rec)return -1;
    if((dir&0x0000FFFFFFFFFFFFULL)==5&&!(dir>>48)){if(read_mft_record(v,5,ntfs_ix_rec))return -1;dir=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;}
    if(read_checked_mft_reference(v,dir,ntfs_ix_rec)||read_checked_mft_reference(v,child,ntfs_ix_childrec))return -1;
    if(!(le16(ntfs_ix_rec+22)&2))return -1;
    uint32_t ra=0,rv=0,rvl=0,bs=0;uint64_t as=0,bms=0;
    if(ix_load(v,dir,ntfs_ix_rec,&ra,&rv,&rvl,&bs,&as,&bms)||ix_load_upcase(v))return -1;
    if(ix_apply_file_names(dir,child,remove))return -1;
    ix_sort_entries();
    uint32_t root_cap=le32(ntfs_ix_rec+28)-le32(ntfs_ix_rec+24)+le32(ntfs_ix_rec+ra+4)-64;
    uint32_t rootbytes=0;for(uint32_t i=0;i<ntfs_ix_count;i++){if(rootbytes+ntfs_ix_entries[i].len>sizeof ntfs_ix_rootdata)return -1;memcpy(ntfs_ix_rootdata+rootbytes,ntfs_ix_entries[i].bytes,ntfs_ix_entries[i].len);rootbytes+=ntfs_ix_entries[i].len;}
    int need_tree=rootbytes+16>root_cap;
    for(uint32_t i=1;i<ntfs_ix_count;i++)if(ix_entry_compare(&ntfs_ix_entries[i-1],&ntfs_ix_entries[i])>0)return -1;
    if(!need_tree){
        if(ix_replace_root(v,dir,ntfs_ix_rec,ra,rv,rvl,ntfs_ix_rootdata,rootbytes,0,0))return -1;
        if(as&&bms){for(uint32_t i=0;i<ntfs_ix_old_count;i++)ntfs_ix_new_bitmap[ntfs_ix_old_slots[i]>>3]&=(uint8_t)~(1u<<(ntfs_ix_old_slots[i]&7));if(memcmp(ntfs_ix_bitmap,ntfs_ix_new_bitmap,(size_t)bms)&&ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;}
        return 0;
    }
    if(!bs)return -1;
    if(!as||!bms){
        if(ix_create_initial_allocation(v,dir,bs)||read_checked_mft_reference(v,dir,ntfs_ix_rec))return -1;
        if(ix_load(v,dir,ntfs_ix_rec,&ra,&rv,&rvl,&bs,&as,&bms)||!as||!bms||ix_apply_file_names(dir,child,remove))return -1;
        ix_sort_entries();root_cap=le32(ntfs_ix_rec+28)-le32(ntfs_ix_rec+24)+le32(ntfs_ix_rec+ra+4)-64;
    }
    /* The whole operation is protected by the on-disk dirty flag. Reuse the old
       blocks in-place so a full index allocation can still be rebuilt. */
    uint32_t required_blocks=ix_required_blocks(ntfs_ix_count,bs),current_slots=(uint32_t)(as/bs);
    if(required_blocks>NTFS_IX_MAX_BLOCKS)return -1;
    if(required_blocks>current_slots){
        uint32_t add=required_blocks-current_slots;if(add<8)add=8;if(add>NTFS_IX_MAX_BLOCKS-current_slots)add=NTFS_IX_MAX_BLOCKS-current_slots;
        if(ix_grow_allocation(v,dir,add,bs)||read_checked_mft_reference(v,dir,ntfs_ix_rec)||ix_load(v,dir,ntfs_ix_rec,&ra,&rv,&rvl,&bs,&as,&bms)||ix_load_upcase(v)||ix_apply_file_names(dir,child,remove))return -1;
        ix_sort_entries();root_cap=le32(ntfs_ix_rec+28)-le32(ntfs_ix_rec+24)+le32(ntfs_ix_rec+ra+4)-64;
    }
    for(uint32_t i=0;i<ntfs_ix_old_count;i++)ntfs_ix_new_bitmap[ntfs_ix_old_slots[i]>>3]&=(uint8_t)~(1u<<(ntfs_ix_old_slots[i]&7));
    uint32_t node_count=0,at=0;
    while(at<ntfs_ix_count){uint32_t bytes=0,start=at;while(at<ntfs_ix_count&&bytes+ntfs_ix_entries[at].len<=bs-80){bytes+=ntfs_ix_entries[at].len;at++;}if((at-start<2&&at!=ntfs_ix_count)||node_count>=NTFS_IX_MAX_BLOCKS)return -1;ntfs_ix_leaf_first[node_count]=(uint16_t)start;ntfs_ix_leaf_count[node_count]=(uint16_t)(at-start);node_count++;}
    uint32_t leafpos=0;for(uint32_t i=0;i<node_count;i++){if(ntfs_ix_leaf_first[i]!=leafpos||ix_write_leaf(v,dir,bs,as,bms,ntfs_ix_leaf_first[i],ntfs_ix_leaf_count[i],&ntfs_ix_nodes_a[i]))return -1;leafpos+=ntfs_ix_leaf_count[i];}if(leafpos!=ntfs_ix_count)return -1;
    ntfs_ix_node_t*cur=ntfs_ix_nodes_a,*next=ntfs_ix_nodes_b;
    while(node_count>1){
        uint32_t try_root=ix_make_internal_entries(cur,node_count,ntfs_ix_rootentries,root_cap>24?root_cap-24:0);
        if(try_root&&try_root+24<=root_cap)break;
        uint32_t nn=0,pos=0;
        while(pos<node_count){uint32_t cnt=ix_group_size(node_count,pos);if(cnt<2||nn>=NTFS_IX_MAX_BLOCKS||ix_write_parent(v,dir,bs,as,bms,cur+pos,cnt,&next[nn]))return -1;nn++;pos+=cnt;}
        ntfs_ix_node_t*tmp=cur;cur=next;next=tmp;node_count=nn;
    }
    uint32_t rb=node_count>1?ix_make_internal_entries(cur,node_count,ntfs_ix_rootentries,root_cap>24?root_cap-24:0):0;if(node_count>1&&!rb)return -1;
    for(uint32_t i=0;i+1<node_count;i++)if(ix_remove_leaf_key(v,dir,bs,cur[i].max_leaf_slot,cur[i].max_entry))return -1;
    if(ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;
    if(read_checked_mft_reference(v,dir,ntfs_ix_rec))return -1;
    if(ix_replace_root(v,dir,ntfs_ix_rec,ra,rv,rvl,ntfs_ix_rootentries,rb,1,cur[node_count-1].vcn))return -1;
    if(ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;
    return 0;
}

static int ix_mutate(ntfs_volume_t*v,uint64_t dir,uint64_t child,int remove){
    if(!v||v->dirty||v->write_transaction)return -1;
    if(ntfs_set_volume_dirty(v,1))return -1;
    v->write_transaction=1;v->write_transaction_modified=0;
    int result=ix_mutate_body(v,dir,child,remove);
    int modified=v->write_transaction_modified;
    v->write_transaction=0;v->write_transaction_modified=0;
    if(result){if(!modified)ntfs_set_volume_dirty(v,0);return -1;}
    return ntfs_set_volume_dirty(v,0);
}

int NtfsInsertDirectoryEntryRef(uint64_t directory_reference,uint64_t child_reference){
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if((int)i==ntfs_mount_index&&volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));int r=ix_mutate(v,directory_reference,child_reference,0);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r){ntfs_dir_cache_valid=0;return 0;}}return -1;
}
int NtfsDeleteDirectoryEntryRef(uint64_t directory_reference,uint64_t child_reference){
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if((int)i==ntfs_mount_index&&volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));int r=ix_mutate(v,directory_reference,child_reference,1);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r){ntfs_dir_cache_valid=0;return 0;}}return -1;
}


static long long ntfs_allocate_mft_record(ntfs_volume_t*);
static int ntfs_free_mft_record(ntfs_volume_t*v,uint64_t recno){
    if(!v||v->dirty||v->write_transaction||recno<24||recno>0xFFFFFFFFULL)return -1;
    if(ntfs_set_volume_dirty(v,1))return -1;v->write_transaction=1;v->write_transaction_modified=0;
    if(read_mft_record(v,recno,ntfs_ix_childrec))goto fail;
    uint16_t seq=(uint16_t)(le16(ntfs_ix_childrec+16)+1);if(!seq)seq=1;ix_put16(ntfs_ix_childrec+16,seq);
    ix_put16(ntfs_ix_childrec+22,(uint16_t)(le16(ntfs_ix_childrec+22)&~1u));
    uint32_t first=le16(ntfs_ix_childrec+20);if(first<48||first+4>v->record_size)goto fail;
    ix_put32(ntfs_ix_childrec+24,first+4);ix_put32(ntfs_ix_childrec+first,0xFFFFFFFFu);
    if(ntfs_write_mft_record(v,recno,ntfs_ix_childrec))goto fail;
    if(read_mft_record(v,0,ntfs_ix_rec))goto fail;
    uint64_t mft_ref=(uint64_t)le16(ntfs_ix_rec+16)<<48,byte=recno>>3;uint8_t value=0;
    if(ntfs_read_attr_stream(v,ntfs_ix_rec,le32(ntfs_ix_rec+24),0xB0,"",byte,&value,1,0)!=1)goto fail;
    value&=(uint8_t)~(1u<<(recno&7));
    if(ntfs_write_attr_stream(v,mft_ref,0xB0,"",byte,&value,1)!=1)goto fail;
    v->write_transaction=0;v->write_transaction_modified=0;return ntfs_set_volume_dirty(v,0);
fail:
    v->write_transaction=0;v->write_transaction_modified=0;return -1;
}
static void ntfs_test_make_name(char name[16],uint64_t recno){
    static const char hex[]="0123456789ABCDEF";memcpy(name,"LIXT",4);
    for(uint32_t i=0;i<8;i++)name[4+i]=hex[(recno>>(28-i*4))&15];name[12]=0;
}
static int ntfs_test_make_file(ntfs_volume_t*v,uint64_t recno,uint64_t parent,const char*name,uint64_t*outref){
    if(read_mft_record(v,recno,ntfs_ix_childrec))return -1;
    uint32_t first=le16(ntfs_ix_childrec+20),used=le32(ntfs_ix_childrec+24),allocated=le32(ntfs_ix_childrec+28);
    uint32_t n=0;while(name[n]&&n<255)n++;if(!n||n>=255)return -1;
    uint32_t keylen=66+n*2,al=ix_align8(24+keylen);if(first<48||used!=first+4||first+al+4>allocated)return -1;
    uint8_t*a=ntfs_ix_childrec+first;memset(a,0,al+4);ix_put32(a,0x30);ix_put32(a+4,al);a[8]=0;a[9]=0;ix_put16(a+10,0);ix_put16(a+14,0);ix_put32(a+16,keylen);ix_put16(a+20,24);
    uint8_t*k=a+24;ix_put64(k,parent);ix_put32(k+56,0x80);k[64]=(uint8_t)n;k[65]=1;
    for(uint32_t i=0;i<n;i++)ix_put16(k+66+i*2,(uint8_t)name[i]);
    ix_put32(a+al,0xFFFFFFFFu);ix_put32(ntfs_ix_childrec+24,first+al+4);ix_put16(ntfs_ix_childrec+40,1);
    if(ntfs_write_mft_record(v,recno,ntfs_ix_childrec))return -1;
    *outref=((uint64_t)le16(ntfs_ix_childrec+16)<<48)|recno;return 0;
}
static long long ntfs_allocate_mft_record(ntfs_volume_t*);
int NtfsRunIndexSelfTest(void){
    enum{TEST_FILES=40};uint64_t recnos[TEST_FILES],refs[TEST_FILES],rootref=0;char names[TEST_FILES][16];uint32_t allocated=0;int result=-1;memset(refs,0,sizeof refs);
    ntfs_volume_t*v=0;for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){v=&volumes[i];break;}if(!v)return -1;
    ntfs_volume_lock(v);uint32_t expected=0;while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))expected=0;
    if(read_mft_record(v,5,ntfs_ix_rec))goto done;rootref=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;
    for(uint32_t i=0;i<TEST_FILES;i++){
        long long recno=ntfs_allocate_mft_record(v);if(recno<24)goto cleanup;
        recnos[allocated]=(uint64_t)recno;ntfs_test_make_name(names[allocated],recnos[allocated]);uint32_t slot=allocated++;
        if(ntfs_test_make_file(v,recnos[slot],rootref,names[slot],&refs[slot]))goto cleanup;
    }
    for(uint32_t i=0;i<TEST_FILES;i++)if(ix_mutate(v,rootref,refs[i],0))goto cleanup;
    if(read_checked_mft_reference(v,rootref,ntfs_ix_rec))goto cleanup;
    {uint32_t ra=0,rv=0,rvl=0,bs=0;uint64_t as=0,bms=0;if(ix_load(v,rootref,ntfs_ix_rec,&ra,&rv,&rvl,&bs,&as,&bms)||ix_load_upcase(v)||!as||!bms||!(le32(ntfs_ix_rec+rv+28)&1u))goto cleanup;
     for(uint32_t i=0;i<TEST_FILES;i++){uint32_t hits=0;for(uint32_t j=0;j<ntfs_ix_count;j++)if(le64(ntfs_ix_entries[j].bytes)==refs[i])hits++;if(hits!=1)goto cleanup;}}
    for(uint32_t i=0;i<TEST_FILES;i++)if(ix_mutate(v,rootref,refs[i],1))goto cleanup;
    if(read_checked_mft_reference(v,rootref,ntfs_ix_rec))goto cleanup;
    {uint32_t ra=0,rv=0,rvl=0,bs=0;uint64_t as=0,bms=0;if(ix_load(v,rootref,ntfs_ix_rec,&ra,&rv,&rvl,&bs,&as,&bms))goto cleanup;
     for(uint32_t i=0;i<TEST_FILES;i++){uint32_t hits=0;for(uint32_t j=0;j<ntfs_ix_count;j++)if(le64(ntfs_ix_entries[j].bytes)==refs[i])hits++;if(hits)goto cleanup;}}
    result=0;
cleanup:
    if(!v->dirty){
        if(result!=0)for(uint32_t i=0;i<allocated&&!v->dirty;i++)if(refs[i])ix_mutate(v,rootref,refs[i],1);
        if(!v->dirty&&read_checked_mft_reference(v,rootref,ntfs_ix_rec)==0){uint32_t ra=0,rv=0,rvl=0,bs=0;uint64_t as=0,bms=0;if(!ix_load(v,rootref,ntfs_ix_rec,&ra,&rv,&rvl,&bs,&as,&bms)){int absent=1;for(uint32_t i=0;i<allocated;i++)for(uint32_t j=0;j<ntfs_ix_count;j++)if(refs[i]&&le64(ntfs_ix_entries[j].bytes)==refs[i])absent=0;if(absent){for(uint32_t i=0;i<allocated;i++)if(ntfs_free_mft_record(v,recnos[i])){result=-1;break;}}else result=-1;}else result=-1;}else result=-1;
    }
done:
    __atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);return result;
}

int NtfsInsertDirectoryEntry(const char*directory,const char*child){
    if(!directory||!child)return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if((int)i==ntfs_mount_index&&volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));uint64_t d=0,c=0;int r=ntfs_find_path(v,directory,&d)||ntfs_find_path(v,child,&c)?-1:ix_mutate(v,d,c,0);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r){ntfs_dir_cache_valid=0;return 0;}}return -1;
}
int NtfsDeleteDirectoryEntry(const char*directory,const char*child){
    if(!directory||!child)return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if((int)i==ntfs_mount_index&&volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));uint64_t d=0,c=0;int r=ntfs_find_path(v,directory,&d)||ntfs_find_path(v,child,&c)?-1:ix_mutate(v,d,c,1);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r){ntfs_dir_cache_valid=0;return 0;}}return -1;
}

int NtfsGetDirectoryCount(const char*path,int*count){
    if(!path||!count)return -1;
    while(__atomic_test_and_set(&ntfs_dir_cache_lock,__ATOMIC_ACQUIRE)){}
    int result=-1;
    for(uint32_t vi=0;vi<NTFS_MAX_VOLUMES;vi++)if((int)vi==ntfs_mount_index&&volumes[vi].valid&&volumes[vi].root_valid){
        if(!ntfs_directory_cache_load(&volumes[vi],path)){*count=(int)ntfs_dir_cache_count;result=0;}
        break;
    }
    __atomic_clear(&ntfs_dir_cache_lock,__ATOMIC_RELEASE);
    return result;
}
int NtfsReadDirectory(const char*path,int index,dirent_t*out){
    if(!path||!out||index<0)return -1;
    while(__atomic_test_and_set(&ntfs_dir_cache_lock,__ATOMIC_ACQUIRE)){}
    int result=-1;
    for(uint32_t vi=0;vi<NTFS_MAX_VOLUMES;vi++)if((int)vi==ntfs_mount_index&&volumes[vi].valid&&volumes[vi].root_valid){
        if(!ntfs_directory_cache_load(&volumes[vi],path)&&index<(int)ntfs_dir_cache_count){*out=ntfs_dir_cache[index];result=0;}
        break;
    }
    __atomic_clear(&ntfs_dir_cache_lock,__ATOMIC_RELEASE);
    return result;
}
int NtfsGetFileInfo(const char*path,uint64_t*size,int*is_directory){
    if(!path||!size||!is_directory)return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++){
        if((int)i!=ntfs_mount_index||!volumes[i].valid||!volumes[i].root_valid)continue;
        uint64_t ref;
        if(ntfs_find_path(&volumes[i],path,&ref))continue;
        static uint8_t rec[65536];
        int root=(ref==5);
        if(root?read_mft_record(&volumes[i],5,rec):read_checked_mft_reference(&volumes[i],ref,rec))return -1;
        *is_directory=(le16(rec+22)&2)!=0;*size=0;
        if(!*is_directory){
            uint32_t first=le16(rec+20),used=le32(rec+24);
            if(first<48||used>volumes[i].record_size||first>=used)return -1;
            for(uint32_t p=first;p+24<=used;){
                uint32_t type=le32(rec+p),al=le32(rec+p+4);
                if(type==0xFFFFFFFFu)break;
                if(al<24||p+al>used)return -1;
                if(type==0x80&&rec[p+9]==0){
                    if(rec[p+8]){if(al<64)return -1;*size=le64(rec+p+48);}
                    else{uint32_t vl=le32(rec+p+16),vo=le16(rec+p+20);if(vo>al||vl>al-vo)return -1;*size=vl;}
                    break;
                }
                p+=al;
            }
        }
        return 0;
    }
    return -1;
}

static int ntfs_write_sector(ntfs_volume_t*v,uint64_t lba,const uint8_t*data){
    uint8_t sector[4096];if(v->sector_size>sizeof sector||IoReadBlocks(v->device_id,lba,1,sector))return -1;
    memcpy(sector,data,v->sector_size);return IoWriteBlocks(v->device_id,lba,1,sector);
}
static int ntfs_set_volume_dirty(ntfs_volume_t*v,int dirty){
    uint8_t b[4096];if(v->sector_size>sizeof b||IoReadBlocks(v->device_id,v->first_lba,1,b))return -1;
    uint16_t flags=le16(b+0xAA);if(dirty)flags|=1u;else flags&=(uint16_t)~1u;b[0xAA]=(uint8_t)flags;b[0xAB]=(uint8_t)(flags>>8);
    if(IoWriteBlocks(v->device_id,v->first_lba,1,b))return -1;v->volume_flags=flags;v->dirty=dirty;return 0;
}

static int ntfs_write_mft_record(ntfs_volume_t*v,uint64_t index,const uint8_t*fixed);
/* Write a logical NTFS stream through its existing mapping pairs. The caller
   serializes metadata updates with the volume lock. Only initialized,
   uncompressed, unencrypted, non-sparse streams are writable here. */
static long long ntfs_write_attr_stream(ntfs_volume_t*v,uint64_t reference,uint32_t wanted_type,const char*name,uint64_t offset,const uint8_t*buffer,uint64_t length){
    if(!v||(v->dirty&&!v->write_transaction)||(!buffer&&length)||!length)return length? -1:0;
    static uint8_t rec[65536];if(v->record_size>sizeof rec||read_checked_mft_reference(v,reference,rec))return -1;
    uint32_t first=le16(rec+20),used=le32(rec+24);if(first<48||used>v->record_size||first>=used)return -1;
    for(uint32_t p=first;p+24<=used;){
        uint32_t type=le32(rec+p),al=le32(rec+p+4);if(type==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(type==wanted_type&&ntfs_attr_name_is(rec+p,al,name)){
            if(!rec[p+8]){
                uint32_t value_len=le32(rec+p+16);uint16_t value_off=le16(rec+p+20);
                if(value_off>al||value_len>al-value_off||offset>value_len||length>value_len-offset)return -1;
                memcpy(rec+p+value_off+offset,buffer,(size_t)length);
                return ntfs_write_mft_record(v,reference&0x0000FFFFFFFFFFFFULL,rec)?-1:(long long)length;
            }
            if(al<64)return -1;
            uint16_t af=le16(rec+p+12);if(af&(0x0001u|0x4000u|0x8000u))return -1;
            uint64_t size=le64(rec+p+48),initialized=le64(rec+p+56);
            if(offset>size||length>size-offset||offset+length>initialized)return -1;
            uint16_t ro=le16(rec+p+32);if(ro>=al)return -1;uint16_t rl=0;if(ntfs_mapping_pairs_size(rec+p+ro,al-ro,&rl))return -1;
            if(!v->write_transaction&&ntfs_set_volume_dirty(v,1))return -1;
            if(v->write_transaction)v->write_transaction_modified=1;
            uint64_t done=0;
            while(done<length){
                uint64_t pos=offset+done,vcn=pos/v->cluster_size,co=pos%v->cluster_size,lcn=0;
                if(run_vcn_lcn_ex(rec+p+ro,rl,vcn,&lcn)!=0){v->dirty=1;return -1;}
                uint32_t take=v->cluster_size-(uint32_t)co;if(take>length-done)take=(uint32_t)(length-done);
                uint32_t part=0;
                while(part<take){
                    uint64_t bp=co+part;uint32_t in=(uint32_t)(bp%v->sector_size),n=v->sector_size-in;if(n>take-part)n=take-part;
                    uint64_t lba=v->first_lba+lcn*(v->cluster_size/v->sector_size)+bp/v->sector_size;
                    if(v->sector_size>sizeof sector||IoReadBlocks(v->device_id,lba,1,sector)){v->dirty=1;return -1;}
                    memcpy(sector+in,buffer+done+part,n);if(IoWriteBlocks(v->device_id,lba,1,sector)){v->dirty=1;return -1;}part+=n;
                }
                done+=take;
            }
            if(!v->write_transaction&&ntfs_set_volume_dirty(v,0))return -1;
            return (long long)done;
        }
        p+=al;
    }
    return -1;
}
/* Persist an already-fixed-up FILE record back into the $MFT stream. USA
   fixups are rebuilt on a private copy so callers retain their parsed view. */
static int ntfs_write_mft_record(ntfs_volume_t*v,uint64_t index,const uint8_t*fixed){
    if(!v||(v->dirty&&!v->write_transaction)||!fixed||index>UINT64_MAX/v->record_size||v->record_size>65536)return -1;
    static uint8_t raw[65536];memcpy(raw,fixed,v->record_size);
    uint32_t sectors=v->record_size/v->sector_size;if(!sectors||sectors>16||memcmp(raw,"FILE",4))return -1;
    uint16_t usa=le16(raw+4),count=le16(raw+6);if(count!=sectors+1||usa<48||usa+(uint32_t)count*2>v->record_size)return -1;
    uint16_t seq=(uint16_t)(le16(raw+usa)+1u);if(!seq)seq=1;raw[usa]=(uint8_t)seq;raw[usa+1]=(uint8_t)(seq>>8);
    uint64_t pos=index*(uint64_t)v->record_size;uint32_t done=0;
    if(!v->write_transaction&&ntfs_set_volume_dirty(v,1))return -1;
    if(v->write_transaction)v->write_transaction_modified=1;
    while(done<v->record_size){
        uint64_t vcn=pos/v->cluster_size,co=pos%v->cluster_size,lcn=0;
        if(run_vcn_lcn_ex(v->mft_runs,v->mft_runs_len,vcn,&lcn)!=0){v->dirty=1;return -1;}
        uint32_t take=v->cluster_size-(uint32_t)co;if(take>v->record_size-done)take=v->record_size-done;
        uint32_t part=0;
        while(part<take){
            uint64_t bp=co+part;uint32_t in=(uint32_t)(bp%v->sector_size),n=v->sector_size-in;if(n>take-part)n=take-part;
            uint64_t lba=v->first_lba+lcn*(v->cluster_size/v->sector_size)+bp/v->sector_size;
            uint8_t sector[4096];if(v->sector_size>sizeof sector||IoReadBlocks(v->device_id,lba,1,sector)){v->dirty=1;return -1;}
            uint64_t record_byte=(uint64_t)done+part;
            if(in==0&&n==v->sector_size&&record_byte%v->sector_size==0){
                uint32_t si=(uint32_t)(record_byte/v->sector_size);
                uint8_t*tail=raw+record_byte+v->sector_size-2;
                raw[usa+2+si*2]=tail[0];raw[usa+3+si*2]=tail[1];tail[0]=(uint8_t)seq;tail[1]=(uint8_t)(seq>>8);
            }
            memcpy(sector+in,raw+record_byte,n);if(IoWriteBlocks(v->device_id,lba,1,sector)){v->dirty=1;return -1;}part+=n;
        }
        done+=take;pos+=take;
    }
    return v->write_transaction?0:ntfs_set_volume_dirty(v,0);
}
/* $MFT::$BITMAP owns record numbers. Allocation updates the bit before
   initializing the corresponding FILE record; a failed initialization leaves
   the bit allocated rather than exposing a partially initialized free slot. */
static long long ntfs_allocate_mft_record(ntfs_volume_t*v){
    if(!v||(v->dirty&&!v->write_transaction))return -1;static uint8_t mft[65536],fresh[65536],old_record[65536];if(read_mft_record(v,0,mft))return -1;
    uint64_t bitmap_size=0;uint8_t size_probe=0;if(ntfs_read_attr_stream(v,mft,le32(mft+24),0xB0,"",0,&size_probe,0,&bitmap_size)<0||!bitmap_size)return -1;
    uint64_t max_records=bitmap_size*8;if(max_records>0xFFFFFFFFULL)max_records=0xFFFFFFFFULL;
    uint64_t mft_ref=((uint64_t)le16(mft+16)<<48);
    for(uint64_t recno=24;recno<max_records;recno++){
        uint64_t byte=recno>>3;uint8_t value=0;
        if(ntfs_read_attr_stream(v,mft,le32(mft+24),0xB0,"",byte,&value,1,0)!=1)return -1;
        uint8_t mask=(uint8_t)(1u<<(recno&7));if(value&mask)continue;
        value|=mask;
        if(ntfs_write_attr_stream(v,mft_ref,0xB0,"",byte,&value,1)!=1)return -1;
        uint16_t record_sequence=1;if(!read_mft_record(v,recno,old_record)){record_sequence=(uint16_t)(le16(old_record+16)+1);if(!record_sequence)record_sequence=1;}
        memset(fresh,0,v->record_size);memcpy(fresh,"FILE",4);
        uint32_t sectors=v->record_size/v->sector_size;uint16_t usa=48,count=(uint16_t)(sectors+1);
        uint32_t first=(uint32_t)((usa+(uint32_t)count*2+7u)&~7u);
        if(first+4>v->record_size)return -1;
        fresh[4]=(uint8_t)usa;fresh[5]=(uint8_t)(usa>>8);fresh[6]=(uint8_t)count;fresh[7]=(uint8_t)(count>>8);
        fresh[16]=(uint8_t)record_sequence;fresh[17]=(uint8_t)(record_sequence>>8);fresh[20]=(uint8_t)first;fresh[21]=(uint8_t)(first>>8);fresh[22]=1;
        uint32_t used=first+4,allocated=v->record_size;
        memcpy(fresh+24,&used,4);memcpy(fresh+28,&allocated,4);
        fresh[44]=(uint8_t)recno;fresh[45]=(uint8_t)(recno>>8);fresh[46]=(uint8_t)(recno>>16);fresh[47]=(uint8_t)(recno>>24);
        fresh[first]=0xFF;fresh[first+1]=0xFF;fresh[first+2]=0xFF;fresh[first+3]=0xFF;
        uint16_t seq=1;fresh[usa]=(uint8_t)seq;fresh[usa+1]=(uint8_t)(seq>>8);
        /* fresh is kept in the same fixed-up representation returned by
           read_mft_record: original sector-tail bytes are zero. The writer
           constructs the on-disk USA sequence and protected tails. */
        if(ntfs_write_mft_record(v,recno,fresh))return -1;
        return (long long)recno;
    }
    return -1;
}

static long long ntfs_write_record_data(ntfs_volume_t*v,uint64_t reference,uint64_t offset,const uint8_t*buffer,uint64_t length){
    if((v->dirty&&!v->write_transaction)||(!buffer&&length)||!length)return length? -1:0;
    static uint8_t rec[65536],sector[4096];if(v->record_size>sizeof rec||read_checked_mft_reference(v,reference,rec))return -1;
    uint32_t first=le16(rec+20),used=le32(rec+24);if(first<48||used>v->record_size||first>=used)return -1;
    for(uint32_t p=first;p+24<=used;){
        uint32_t type=le32(rec+p),al=le32(rec+p+4);if(type==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(type==0x80&&rec[p+9]==0){
            if(rec[p+8]==0||al<64)return -1;
            uint16_t attr_flags=le16(rec+p+12);if(attr_flags&(0x0001u|0x4000u|0x8000u))return -1;
            uint64_t data_size=le64(rec+p+48),initialized=le64(rec+p+56);if(offset>data_size||length>data_size-offset||offset+length>initialized)return -1;
            uint16_t ro=le16(rec+p+32);if(ro>=al)return -1;uint16_t rl=0;if(ntfs_mapping_pairs_size(rec+p+ro,al-ro,&rl))return -1;
            if(!v->write_transaction&&ntfs_set_volume_dirty(v,1))return -1;
            if(v->write_transaction)v->write_transaction_modified=1;
            uint64_t done=0;while(done<length){
                uint64_t pos=offset+done,vcn=pos/v->cluster_size,co=pos%v->cluster_size,lcn=0;int m=run_vcn_lcn_ex(rec+p+ro,rl,vcn,&lcn);if(m!=0){v->dirty=1;return -1;}
                uint64_t byte_in_cluster=co;uint32_t take=v->cluster_size-(uint32_t)co;if(take>length-done)take=(uint32_t)(length-done);
                uint32_t part=0;while(part<take){
                    uint64_t bp=byte_in_cluster+part;uint32_t in=v->sector_size?(uint32_t)(bp%v->sector_size):0;uint32_t n=v->sector_size-in;if(n>take-part)n=take-part;
                    uint64_t lba=v->first_lba+lcn*(v->cluster_size/v->sector_size)+bp/v->sector_size;
                    if(v->sector_size>sizeof sector||IoReadBlocks(v->device_id,lba,1,sector)){v->dirty=1;return -1;}
                    memcpy(sector+in,buffer+done+part,n);if(IoWriteBlocks(v->device_id,lba,1,sector)){v->dirty=1;return -1;}part+=n;
                }done+=take;
            }
            if(!v->write_transaction&&ntfs_set_volume_dirty(v,0))return -1;
            return (long long)done;
        }p+=al;
    }return -1;
}

static void ntfs_volume_lock(ntfs_volume_t*v){uint32_t expected;do{expected=0;if(!__atomic_compare_exchange_n(&v->write_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)){} }while(expected);}
static void ntfs_volume_unlock(ntfs_volume_t*v){__atomic_store_n(&v->write_lock,0,__ATOMIC_RELEASE);}
static int ntfs_bitmap_update(ntfs_volume_t*v,uint64_t cluster,int allocated){
    if(!v||(v->dirty&&!v->write_transaction)||cluster>=v->total_sectors/(v->cluster_size/v->sector_size))return -1;
    uint64_t byte=cluster>>3;uint8_t value=0;if(ntfs_read_record_data(v,v->bitmap_reference,byte,&value,1)!=1)return -1;
    uint8_t mask=(uint8_t)(1u<<(cluster&7));int was=(value&mask)!=0;if(was==allocated)return allocated?0:-1;
    if(allocated)value|=mask;else value&=(uint8_t)~mask;
    return ntfs_write_record_data(v,v->bitmap_reference,byte,&value,1)==1?0:-1;
}
static int ntfs_runlist_contains_lcn(const uint8_t*r,uint16_t n,uint64_t wanted){
    uint16_t p=0;int64_t lcn=0;
    while(p<n&&r[p]){uint8_t h=r[p++],a=h&15,b=h>>4;if(!a||a>8||b>8||p+a+b>n)return 0;uint64_t len=0,raw=0;for(uint8_t i=0;i<a;i++)len|=(uint64_t)r[p+i]<<(8*i);p+=a;if(!len)return 0;if(b){for(uint8_t i=0;i<b;i++)raw|=(uint64_t)r[p+i]<<(8*i);if(b<8&&(r[p+b-1]&0x80))raw|=(~0ULL)<<(8*b);int64_t d=(int64_t)raw;if((d>0&&lcn>INT64_MAX-d)||(d<0&&lcn<INT64_MIN-d))return 0;lcn+=d;if(lcn>=0&&wanted>=(uint64_t)lcn&&wanted-(uint64_t)lcn<len)return 1;}p+=b;
    }return 0;
}
static int ntfs_cluster_is_metadata(ntfs_volume_t*v,uint64_t cluster){
    if(ntfs_runlist_contains_lcn(v->mft_runs,v->mft_runs_len,cluster)||ntfs_runlist_contains_lcn(v->bitmap_runs,v->bitmap_runs_len,cluster))return 1;
    uint64_t mirror_clusters=((uint64_t)4*v->record_size+v->cluster_size-1)/v->cluster_size;
    return cluster>=v->mftmirr_lcn&&cluster-v->mftmirr_lcn<mirror_clusters;
}
static long long ntfs_allocate_cluster(ntfs_volume_t*v){
    if(!v||v->dirty||!v->bitmap_runs_len)return -1;ntfs_volume_lock(v);
    long long result=-1;uint64_t total=v->total_sectors/(v->cluster_size/v->sector_size);
    for(uint64_t c=16;c<total;c++){
        if(ntfs_cluster_is_metadata(v,c))continue;
        int a=ntfs_cluster_allocated(v,c);if(a<0)break;
        if(!a){if(!ntfs_bitmap_update(v,c,1))result=(long long)c;break;}
    }
    ntfs_volume_unlock(v);return result;
}
static int ntfs_free_cluster(ntfs_volume_t*v,uint64_t cluster){
    if(!v||v->dirty)return -1;ntfs_volume_lock(v);
    int result=(cluster<16||cluster>=v->total_sectors/(v->cluster_size/v->sector_size)||ntfs_cluster_is_metadata(v,cluster))?-1:ntfs_bitmap_update(v,cluster,0);
    ntfs_volume_unlock(v);return result;
}

static int ntfs_split_parent(const char*path,char parent[96],char name[96]){
    size_t n=strlen(path);if(!n||n>=96||path[0]!='/')return -1;
    int slash=-1;for(size_t i=0;i<n;i++)if(path[i]=='/')slash=(int)i;
    if(slash<0||(size_t)(n-slash-1)>=96||n==(size_t)slash+1)return -1;
    size_t pn=slash?((size_t)slash):1;memcpy(parent,path,pn);parent[pn]=0;
    memcpy(name,path+slash+1,n-(size_t)slash);return 0;
}
static int ntfs_encode_filename(const char*name,uint16_t*out,uint32_t*units){
    const char*p=name;uint32_t n=0;
    while(*p){uint32_t cp;if(ntfs_utf8_next(&p,&cp)||cp=='/'||cp=='\\'||cp==':'||cp=='*'||cp=='?'||cp=='"'||cp=='<'||cp=='>'||cp=='|')return -1;
        if(cp<=0xFFFFu){if(n>=255)return -1;out[n++]=(uint16_t)cp;}
        else{if(n+2>255)return -1;cp-=0x10000u;out[n++]=(uint16_t)(0xD800u+(cp>>10));out[n++]=(uint16_t)(0xDC00u+(cp&0x3FFu));}
    }
    if(!n||(name[0]=='.'&&(!name[1]||(name[1]=='.'&&!name[2]))))return -1;*units=n;return 0;
}
static int ntfs_build_new_record(ntfs_volume_t*v,uint64_t recno,uint64_t parent,const char*name,int directory,uint64_t*outref){
    static uint16_t wide[255];uint32_t units=0;if(ntfs_encode_filename(name,wide,&units))return -1;
    if(read_mft_record(v,recno,ntfs_ix_childrec))return -1;
    uint32_t first=le16(ntfs_ix_childrec+20),allocated=le32(ntfs_ix_childrec+28);
    uint32_t fn_value=66u+units*2u,fn_attr=ix_align8(24u+fn_value);
    uint32_t total=96u+fn_attr+24u+(directory?80u:0u)+4u;
    if(first<48||first>allocated||total>allocated-first)return -1;
    uint8_t*r=ntfs_ix_childrec;ix_put16(r+22,(uint16_t)(1u|(directory?2u:0u)));
    uint32_t p=first;
    memset(r+p,0,96);ix_put32(r+p,0x10);ix_put32(r+p+4,96);r[p+8]=0;ix_put32(r+p+16,72);ix_put16(r+p+20,24);ix_put32(r+p+24+32,directory?0x10u:0x80u);p+=96;
    memset(r+p,0,fn_attr);ix_put32(r+p,0x30);ix_put32(r+p+4,fn_attr);r[p+8]=0;ix_put32(r+p+16,fn_value);ix_put16(r+p+20,24);
    uint8_t*k=r+p+24;ix_put64(k,parent);ix_put32(k+56,directory?0x10u:0x80u);k[64]=(uint8_t)units;k[65]=1;
    for(uint32_t i=0;i<units;i++)ix_put16(k+66+i*2,wide[i]);p+=fn_attr;
    memset(r+p,0,24);ix_put32(r+p,0x80);ix_put32(r+p+4,24);r[p+8]=0;ix_put32(r+p+16,0);ix_put16(r+p+20,24);p+=24;
    if(directory){
        memset(r+p,0,80);ix_put32(r+p,0x90);ix_put32(r+p+4,80);r[p+8]=0;r[p+9]=4;ix_put16(r+p+10,24);ix_put32(r+p+16,48);ix_put16(r+p+20,32);
        ix_put16(r+p+24,0x0024u);ix_put16(r+p+26,0x0049u);ix_put16(r+p+28,0x0033u);ix_put16(r+p+30,0x0030u);
        uint8_t*x=r+p+32;ix_put32(x,0x30);ix_put32(x+4,1);ix_put32(x+8,v->cluster_size);x[12]=1;
        ix_put32(x+16,16);ix_put32(x+20,32);ix_put32(x+24,32);
        ix_put16(x+40,16);ix_put16(x+44,2);p+=80;
    }
    ix_put32(r+p,0xFFFFFFFFu);ix_put32(r+24,p+4);
    if(ntfs_write_mft_record(v,recno,r))return -1;
    *outref=((uint64_t)le16(r+16)<<48)|recno;return 0;
}
static int ntfs_free_mft_record_tx(ntfs_volume_t*v,uint64_t recno);
int NtfsCreatePath(const char*path,int directory){
    if(!path||!NtfsIsMounted())return -1;char parent[96],name[96];if(ntfs_split_parent(path,parent,name))return -1;
    ntfs_volume_t*v=&volumes[ntfs_mount_index];if(v->dirty)return -1;
    uint64_t parent_ref=0,existing=0;if(ntfs_find_path(v,parent,&parent_ref))return -1;
    if(ntfs_find_path(v,path,&existing)==0)return -1;
    if(parent_ref==5){if(read_mft_record(v,5,ntfs_ix_rec))return -1;parent_ref=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;}
    else if(read_checked_mft_reference(v,parent_ref,ntfs_ix_rec))return -1;
    if(!(le16(ntfs_ix_rec+22)&2u))return -1;
    ntfs_volume_lock(v);uint32_t expected=0;while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))expected=0;
    long long recno=-1;int result=-1,index_attempt=0,rollback_ok=0;
    if(!ntfs_set_volume_dirty(v,1)){
        v->write_transaction=1;v->write_transaction_modified=0;uint64_t child_ref=0;
        recno=ntfs_allocate_mft_record(v);
        if(recno>=24&&!ntfs_build_new_record(v,(uint64_t)recno,parent_ref,name,directory,&child_ref)){
            index_attempt=1;if(!ix_mutate_body(v,parent_ref,child_ref,0))result=0;
        }
        if(result&&recno>=24&&!index_attempt)rollback_ok=ntfs_free_mft_record_tx(v,(uint64_t)recno)==0;
        int modified=v->write_transaction_modified;v->write_transaction=0;v->write_transaction_modified=0;
        if(!result&&ntfs_set_volume_dirty(v,0))result=-1;
        else if(result&&(!modified||rollback_ok))ntfs_set_volume_dirty(v,0);
    }
    __atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);
    if(!result)ntfs_dir_cache_valid=0;return result;
}
static int ntfs_update_file_name(uint8_t*rec,uint64_t old_parent,const uint16_t*wide,uint32_t units,uint64_t new_parent){
    uint32_t used=le32(rec+24),first=le16(rec+20);
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(rec+p),al=le32(rec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x30&&rec[p+8]==0){uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);if(vo>al||vl>al-vo||vl<66)return -1;uint8_t*k=rec+p+vo;
            if(le64(k)==old_parent){
                uint32_t nv=66u+units*2u,na=ix_align8((uint32_t)vo+nv);
                if(ix_resize_attr(rec,&used,p,na))return -1;
                ix_put32(rec+p+16,nv);ix_put64(rec+p+vo,new_parent);k=rec+p+vo;k[64]=(uint8_t)units;
                for(uint32_t i=0;i<units;i++)ix_put16(k+66+i*2,wide[i]);
                return 0;
            }
        }p+=al;
    }return -1;
}
static int ntfs_free_mft_record_tx(ntfs_volume_t*v,uint64_t recno){
    if(!v||recno<24||recno>0xFFFFFFFFULL||read_mft_record(v,recno,ntfs_ix_childrec))return -1;
    uint16_t seq=(uint16_t)(le16(ntfs_ix_childrec+16)+1);if(!seq)seq=1;ix_put16(ntfs_ix_childrec+16,seq);
    ix_put16(ntfs_ix_childrec+22,(uint16_t)(le16(ntfs_ix_childrec+22)&~1u));
    uint32_t first=le16(ntfs_ix_childrec+20);if(first<48||first+4>v->record_size)return -1;
    ix_put32(ntfs_ix_childrec+24,first+4);ix_put32(ntfs_ix_childrec+first,0xFFFFFFFFu);
    if(ntfs_write_mft_record(v,recno,ntfs_ix_childrec)||read_mft_record(v,0,ntfs_ix_rec))return -1;
    uint64_t mft_ref=(uint64_t)le16(ntfs_ix_rec+16)<<48,byte=recno>>3;uint8_t value=0;
    if(ntfs_read_attr_stream(v,ntfs_ix_rec,le32(ntfs_ix_rec+24),0xB0,"",byte,&value,1,0)!=1)return -1;
    value&=(uint8_t)~(1u<<(recno&7));return ntfs_write_attr_stream(v,mft_ref,0xB0,"",byte,&value,1)==1?0:-1;
}
static int ntfs_free_stream_clusters_tx(ntfs_volume_t*v,const uint8_t*attr,uint32_t al){
    uint16_t p=le16(attr+32);int64_t lcn=0;uint64_t total=v->total_sectors/(v->cluster_size/v->sector_size);
    if(p<64||p>=al)return -1;
    while(p<al&&attr[p]){
        uint8_t h=attr[p++],a=h&15u,b=h>>4;if(!a||a>8||b>8||(uint32_t)p+a+b>al)return -1;
        uint64_t len=0,raw=0;for(uint8_t i=0;i<a;i++)len|=(uint64_t)attr[p+i]<<(8u*i);p=(uint16_t)(p+a);if(!len)return -1;
        if(b){for(uint8_t i=0;i<b;i++)raw|=(uint64_t)attr[p+i]<<(8u*i);if(b<8&&(attr[p+b-1]&0x80u))raw|=(~0ULL)<<(8u*b);int64_t delta=(int64_t)raw;if((delta>0&&lcn>INT64_MAX-delta)||(delta<0&&lcn<INT64_MIN-delta))return -1;lcn+=delta;if(lcn<0)return -1;
            if((uint64_t)lcn>=total||len>total-(uint64_t)lcn)return -1;
            for(uint64_t j=0;j<len;j++){uint64_t c=(uint64_t)lcn+j;if(ntfs_cluster_is_metadata(v,c)||ntfs_bitmap_update(v,c,0))return -1;}
        }
        p=(uint16_t)(p+b);
    }
    return p<al&&attr[p]==0?0:-1;
}
static int ntfs_free_file_clusters_tx(ntfs_volume_t*v,uint64_t ref){
    if(read_checked_mft_reference(v,ref,ntfs_ix_childrec))return -1;
    uint32_t first=le16(ntfs_ix_childrec+20),used=le32(ntfs_ix_childrec+24);
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(ntfs_ix_childrec+p),al=le32(ntfs_ix_childrec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if((t==0x80&&ntfs_ix_childrec[p+8])||
           ((t==0xA0||t==0xB0)&&ntfs_ix_childrec[p+8]&&ntfs_attr_name_is(ntfs_ix_childrec+p,al,"$I30"))){
            if(ntfs_free_stream_clusters_tx(v,ntfs_ix_childrec+p,al))return -1;
        }p+=al;
    }return 0;
}
int NtfsDeletePath(const char*path){
    if(!path||!NtfsIsMounted()||!strcmp(path,"/"))return -1;ntfs_volume_t*v=&volumes[ntfs_mount_index];if(v->dirty)return -1;
    char par[96],base[96];if(ntfs_split_parent(path,par,base))return -1;
    uint64_t child=0,parent=0;if(ntfs_find_path(v,path,&child)||ntfs_find_path(v,par,&parent))return -1;
    if(read_checked_mft_reference(v,child,ntfs_ix_childrec))return -1;
    int isdir=(le16(ntfs_ix_childrec+22)&2u)!=0;if(isdir){int count=0;if(NtfsGetDirectoryCount(path,&count)||count)return -1;}
    ntfs_volume_lock(v);uint32_t expected=0;while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))expected=0;
    int result=-1;if(!ntfs_set_volume_dirty(v,1)){v->write_transaction=1;v->write_transaction_modified=0;
        if(!ix_mutate_body(v,parent,child,1)&&!ntfs_free_file_clusters_tx(v,child)&&!ntfs_free_mft_record_tx(v,child&0x0000FFFFFFFFFFFFULL))result=0;
        int modified=v->write_transaction_modified;v->write_transaction=0;v->write_transaction_modified=0;
        if(!result){if(ntfs_set_volume_dirty(v,0))result=-1;}else if(!modified)ntfs_set_volume_dirty(v,0);
    }
    __atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!result)ntfs_dir_cache_valid=0;return result;
}
int NtfsRenamePath(const char*old_path,const char*new_path,int replace){
    if(!old_path||!new_path||!NtfsIsMounted()||!strcmp(old_path,"/")||!strcmp(new_path,"/"))return -1;
    ntfs_volume_t*v=&volumes[ntfs_mount_index];if(v->dirty)return -1;
    char old_parent_path[96],old_name[96],new_parent_path[96],new_name[96];
    if(ntfs_split_parent(old_path,old_parent_path,old_name)||ntfs_split_parent(new_path,new_parent_path,new_name))return -1;
    uint64_t child=0,old_parent=0,new_parent=0,collision=0;
    if(ntfs_find_path(v,old_path,&child)||ntfs_find_path(v,old_parent_path,&old_parent)||ntfs_find_path(v,new_parent_path,&new_parent))return -1;
    int have_target=!ntfs_find_path(v,new_path,&collision)&&collision!=child;
    if(have_target&&!replace)return -1;
    if(old_parent==5){if(read_mft_record(v,5,ntfs_ix_rec))return -1;old_parent=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;}
    if(new_parent==5){if(read_mft_record(v,5,ntfs_ix_rec))return -1;new_parent=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;}
    if(read_checked_mft_reference(v,new_parent,ntfs_ix_rec)||!(le16(ntfs_ix_rec+22)&2u)||
       read_checked_mft_reference(v,child,ntfs_ix_childrec))return -1;
    int source_dir=(le16(ntfs_ix_childrec+22)&2u)!=0;
    if(source_dir){size_t ol=strlen(old_path),nl=strlen(new_parent_path);int prefix=nl>=ol;for(size_t i=0;prefix&&i<ol;i++){char a=old_path[i],b=new_parent_path[i];if(a>='A'&&a<='Z')a=(char)(a+32);if(b>='A'&&b<='Z')b=(char)(b+32);if(a!=b)prefix=0;}if(prefix&&(nl==ol||new_parent_path[ol]=='/'))return -1;}
    if(have_target){
        if(read_checked_mft_reference(v,collision,ntfs_ix_rec))return -1;
        int target_dir=(le16(ntfs_ix_rec+22)&2u)!=0;if(target_dir!=source_dir)return -1;
        if(target_dir){int count=0;if(NtfsGetDirectoryCount(new_path,&count)||count)return -1;}
    }
    static uint16_t wide[255];uint32_t units=0;if(ntfs_encode_filename(new_name,wide,&units))return -1;
    ntfs_volume_lock(v);uint32_t expected=0;while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))expected=0;
    int result=-1;if(!ntfs_set_volume_dirty(v,1)){v->write_transaction=1;v->write_transaction_modified=0;
        int target_okay=!have_target||(!ix_mutate_body(v,new_parent,collision,1)&&!ntfs_free_file_clusters_tx(v,collision)&&!ntfs_free_mft_record_tx(v,collision&0x0000FFFFFFFFFFFFULL));
        if(target_okay&&!ix_mutate_body(v,old_parent,child,1)&&!read_checked_mft_reference(v,child,ntfs_ix_childrec)&&
           !ntfs_update_file_name(ntfs_ix_childrec,old_parent,wide,units,new_parent)&&
           !ntfs_write_mft_record(v,child&0x0000FFFFFFFFFFFFULL,ntfs_ix_childrec)&&
           !ix_mutate_body(v,new_parent,child,0))result=0;
        int modified=v->write_transaction_modified;v->write_transaction=0;v->write_transaction_modified=0;
        if(!result){if(ntfs_set_volume_dirty(v,0))result=-1;}else if(!modified)ntfs_set_volume_dirty(v,0);
    }
    __atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!result)ntfs_dir_cache_valid=0;return result;
}


static int ntfs_write_cluster_bytes(ntfs_volume_t*v,uint64_t lcn,uint32_t offset,const uint8_t*src,uint32_t length){
    static uint8_t sector[4096];uint32_t done=0;
    while(done<length){uint64_t pos=(uint64_t)offset+done;uint32_t in=(uint32_t)(pos%v->sector_size),take=v->sector_size-in;if(take>length-done)take=length-done;
        uint64_t lba=v->first_lba+lcn*(v->cluster_size/v->sector_size)+pos/v->sector_size;
        if(IoReadBlocks(v->device_id,lba,1,sector))return -1;memcpy(sector+in,src+done,take);
        if(IoWriteBlocks(v->device_id,lba,1,sector))return -1;done+=take;
    }return 0;
}
static int ntfs_zero_cluster(ntfs_volume_t*v,uint64_t lcn){
    static uint8_t zero[4096];memset(zero,0,sizeof zero);
    for(uint32_t off=0;off<v->cluster_size;off+=sizeof zero){uint32_t n=v->cluster_size-off;if(n>sizeof zero)n=sizeof zero;if(ntfs_write_cluster_bytes(v,lcn,off,zero,n))return -1;}return 0;
}
static int ntfs_set_record_size_tx(ntfs_volume_t*v,uint64_t ref,uint64_t new_size){
    static uint8_t rec[65536],resident[65536],zeros[512];
    if(read_checked_mft_reference(v,ref,rec))return -1;
    uint32_t first=le16(rec+20),used=le32(rec+24),data_attr=0,fn_attr=0;
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(rec+p),al=le32(rec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x80&&ntfs_attr_name_is(rec+p,al,""))data_attr=p;
        if(t==0x30&&rec[p+8]==0&&al>=90){uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);if(vo<=al&&vl>=66&&vl<=al-vo)fn_attr=p;}
        p+=al;
    }
    if(!data_attr||!fn_attr)return -1;
    uint32_t old_al=le32(rec+data_attr+4);int nonresident=rec[data_attr+8]!=0;
    uint64_t old_size=nonresident?le64(rec+data_attr+48):le32(rec+data_attr+16);
    uint64_t old_clusters=0;uint16_t run_count=0;
    if(nonresident){if(le16(rec+data_attr+12)&(0x0001u|0x4000u|0x8000u))return -1;uint64_t total=0;if(ix_parse_allocation_runs(rec+data_attr,old_al,&run_count,&total))return -1;old_clusters=total;}
    else{
        uint32_t vl=le32(rec+data_attr+16);uint16_t vo=le16(rec+data_attr+20);
        if(vo>old_al||vl>old_al-vo||vl>sizeof resident)return -1;
        memcpy(resident,rec+data_attr+vo,vl);
    }
    if(new_size==old_size&&nonresident)return 0;
    if(new_size>0x7FFFFFFFFFFFFFFFULL)return -1;
    uint64_t new_clusters=new_size?(new_size+v->cluster_size-1)/v->cluster_size:0;
    if(new_clusters>NTFS_IX_MAX_BLOCKS*255ULL)return -1;
    if(nonresident&&new_clusters<old_clusters){
        uint64_t keep=new_clusters;
        for(uint16_t i=0;i<run_count;i++){
            uint64_t retain=keep<ntfs_ix_runs[i].len?keep:ntfs_ix_runs[i].len;
            for(uint64_t j=retain;j<ntfs_ix_runs[i].len;j++)if(ntfs_bitmap_update(v,ntfs_ix_runs[i].lcn+j,0))return -1;
            ntfs_ix_runs[i].len=retain;keep-=retain;
        }
        uint16_t w=0;for(uint16_t i=0;i<run_count;i++)if(ntfs_ix_runs[i].len)ntfs_ix_runs[w++]=ntfs_ix_runs[i];run_count=w;
    }else if(nonresident&&new_clusters>old_clusters){
        uint64_t need=new_clusters-old_clusters,start=16;
        if(run_count)start=ntfs_ix_runs[run_count-1].lcn+ntfs_ix_runs[run_count-1].len;
        while(need){
            uint64_t c=0;if(ix_find_new_cluster(v,start,0,0,&c))return -1;
            if(ntfs_bitmap_update(v,c,1)||ntfs_zero_cluster(v,c))return -1;
            start=c+1;need--;
            if(run_count&&ntfs_ix_runs[run_count-1].lcn+ntfs_ix_runs[run_count-1].len==c)ntfs_ix_runs[run_count-1].len++;
            else{if(run_count>=NTFS_IX_MAX_BLOCKS)return -1;ntfs_ix_runs[run_count].lcn=c;ntfs_ix_runs[run_count].len=1;run_count++;}
        }
    }
    if(!nonresident&&new_clusters){
        uint64_t start=16;
        for(uint64_t allocated=0;allocated<new_clusters;allocated++){uint64_t c=0;if(ix_find_new_cluster(v,start,0,0,&c))return -1;
            if(ntfs_bitmap_update(v,c,1)||ntfs_zero_cluster(v,c))return -1;start=c+1;
            if(run_count&&ntfs_ix_runs[run_count-1].lcn+ntfs_ix_runs[run_count-1].len==c)ntfs_ix_runs[run_count-1].len++;
            else{if(run_count>=NTFS_IX_MAX_BLOCKS)return -1;ntfs_ix_runs[run_count].lcn=c;ntfs_ix_runs[run_count].len=1;run_count++;}
        }
    }
    uint8_t mapping[16384];uint32_t mapping_len=0;
    if(new_clusters&&ix_encode_allocation_runs(run_count,mapping,sizeof mapping,&mapping_len))return -1;
    if(!new_clusters){
        if(ix_resize_attr(rec,&used,data_attr,24))return -1;
        rec[data_attr+8]=0;ix_put32(rec+data_attr+16,0);ix_put16(rec+data_attr+20,24);
    }else{
        uint32_t mapoff=nonresident?le16(rec+data_attr+32):64u;
        uint32_t new_al=ix_align8(mapoff+mapping_len);
        if(ix_resize_attr(rec,&used,data_attr,new_al))return -1;
        rec[data_attr+8]=1;ix_put16(rec+data_attr+32,(uint16_t)mapoff);
        ix_put64(rec+data_attr+16,0);ix_put64(rec+data_attr+24,new_clusters-1);
        ix_put64(rec+data_attr+40,new_clusters*v->cluster_size);
        ix_put64(rec+data_attr+48,new_size);ix_put64(rec+data_attr+56,new_size);
        memcpy(rec+data_attr+mapoff,mapping,mapping_len);
    }
    /* Update the FILE_NAME key as well as $DATA so directory listings and
       index comparisons see the same logical file size. */
    used=le32(rec+24);for(uint32_t p=le16(rec+20);p+24<=used;){uint32_t t=le32(rec+p),al=le32(rec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x30&&rec[p+8]==0){uint16_t vo=le16(rec+p+20);uint32_t vl=le32(rec+p+16);if(vo<=al&&vl>=66&&vl<=al-vo){ix_put64(rec+p+vo+40,new_clusters*v->cluster_size);ix_put64(rec+p+vo+48,new_size);}}
        p+=al;
    }
    if(ntfs_write_mft_record(v,ref&0x0000FFFFFFFFFFFFULL,rec))return -1;
    if(!new_clusters)return 0;
    if(!nonresident&&old_size){uint64_t lcn=ntfs_ix_runs[0].lcn;uint64_t keep64=old_size<new_size?old_size:new_size;uint32_t keep=(uint32_t)(keep64<v->cluster_size?keep64:v->cluster_size);if(keep&&ntfs_write_cluster_bytes(v,lcn,0,resident,keep))return -1;}
    if(new_size>old_size){
        uint64_t pos=old_size;while(pos<new_size){uint32_t n=(uint32_t)(new_size-pos);if(n>sizeof zeros)n=sizeof zeros;memset(zeros,0,n);
            if(ntfs_write_record_data(v,ref,pos,zeros,n)!=(long long)n)return -1;pos+=n;}
    }
    return 0;
}
int NtfsSetEndOfFile(const char*path,uint64_t size){
    if(!path||!NtfsIsMounted())return -1;ntfs_volume_t*v=&volumes[ntfs_mount_index];if(v->dirty)return -1;
    uint64_t ref=0;if(ntfs_find_path(v,path,&ref))return -1;
    if(read_checked_mft_reference(v,ref,ntfs_ix_childrec)||(le16(ntfs_ix_childrec+22)&2u))return -1;
    uint64_t parent=0;uint32_t first=le16(ntfs_ix_childrec+20),used=le32(ntfs_ix_childrec+24);
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(ntfs_ix_childrec+p),al=le32(ntfs_ix_childrec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x30&&ntfs_ix_childrec[p+8]==0){uint16_t vo=le16(ntfs_ix_childrec+p+20);if(vo<=al&&le32(ntfs_ix_childrec+p+16)>=66){parent=le64(ntfs_ix_childrec+p+vo);break;}}p+=al;}
    if(!parent)return -1;
    ntfs_volume_lock(v);uint32_t expected=0;while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))expected=0;
    int result=-1;if(!ntfs_set_volume_dirty(v,1)){v->write_transaction=1;v->write_transaction_modified=0;
        if(!ix_mutate_body(v,parent,ref,1)&&!ntfs_set_record_size_tx(v,ref,size)&&!ix_mutate_body(v,parent,ref,0))result=0;
        int modified=v->write_transaction_modified;v->write_transaction=0;v->write_transaction_modified=0;
        if(!result){if(ntfs_set_volume_dirty(v,0))result=-1;}else if(!modified)ntfs_set_volume_dirty(v,0);
    }
    __atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!result)ntfs_dir_cache_valid=0;return result;
}

long long NtfsWriteFile(const char*path,uint64_t offset,const void*buffer,uint64_t length){
    if(!path||(!buffer&&length)||offset>UINT64_MAX-length)return -1;
    if(!length)return 0;
    uint64_t size=0;int directory=0,needs_promotion=0;uint64_t check_ref=0;
    if(NtfsGetFileInfo(path,&size,&directory)||directory)return -1;
    if(!ntfs_find_path(&volumes[ntfs_mount_index],path,&check_ref)&&!read_checked_mft_reference(&volumes[ntfs_mount_index],check_ref,ntfs_ix_childrec)){
        uint32_t first=le16(ntfs_ix_childrec+20),used=le32(ntfs_ix_childrec+24);
        for(uint32_t p=first;p+24<=used;){uint32_t t=le32(ntfs_ix_childrec+p),al=le32(ntfs_ix_childrec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)break;if(t==0x80&&ntfs_attr_name_is(ntfs_ix_childrec+p,al,"")){needs_promotion=ntfs_ix_childrec[p+8]==0;break;}p+=al;}
    }
    uint64_t end=offset+length;if((end>size||needs_promotion)&&vfs_set_eof(path,end>size?end:size))return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++){
        if((int)i!=ntfs_mount_index||!volumes[i].valid||!volumes[i].root_valid||volumes[i].dirty)continue;
        ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);
        long long result=-1;uint64_t ref=0;
        if(!v->dirty&&!ntfs_find_path(v,path,&ref))result=ntfs_write_record_data(v,ref,offset,(const uint8_t*)buffer,length);
        ntfs_volume_unlock(v);if(result>=0)return result;
    }
    return -1;
}
long long NtfsReadFile(const char*path,uint64_t offset,void*buffer,uint64_t length){
    if(!path||(!buffer&&length))return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if((int)i==ntfs_mount_index&&volumes[i].valid&&volumes[i].root_valid){
        uint64_t index;if(!ntfs_find_path(&volumes[i],path,&index))return ntfs_read_record_data(&volumes[i],index,offset,buffer,length);
    }
    return -1;
}

int NtfsInitializeVolumes(void){
    memset(volumes,0,sizeof(volumes));ntfs_mount_index=-1;int discovered=0;
    for(int id=1;id<=16&&discovered<NTFS_MAX_VOLUMES;id++){
        IO_BLOCK_DEVICE_INFO info;if(IoGetBlockDeviceInfo(id,&info))continue;
        if(info.SectorSize!=512&&info.SectorSize!=4096)continue;
        discovered+=scan_gpt(id,&info,discovered);
    }
    int mounted=0;
    for(int i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid){
        if(ntfs_mount_index<0)ntfs_mount_index=i;
        mounted++;
    }
    if(ntfs_mount_index>=0){ntfs_volume_t*v=&volumes[ntfs_mount_index];DbgPrint("ntfs: mounted persistent volume as C: (disk %d, LBA %llu, %llu sectors); %d additional validated volume(s) available\n",v->device_id,(unsigned long long)v->first_lba,(unsigned long long)v->total_sectors,mounted-1);}
    else if(!discovered)DbgPrint("ntfs: no valid GPT NTFS data volume found; C: remains boot RAM overlay only\n");
    else DbgPrint("ntfs: found %d NTFS partition(s), but none passed MFT/bitmap/root validation; refusing mount\n",discovered);
    return mounted;
}
);ix_put16(r+p+26,'I');ix_put16(r+p+28,'3');ix_put16(r+p+30,'0');
        uint8_t*x=r+p+32;ix_put32(x,0x30);ix_put32(x+4,1);ix_put32(x+8,v->cluster_size);x[12]=1;
        ix_put32(x+16,16);ix_put32(x+20,32);ix_put32(x+24,32);
        ix_put16(x+40,16);ix_put16(x+44,2);p+=80;
    }
    ix_put32(r+p,0xFFFFFFFFu);ix_put32(r+24,p+4);
    if(ntfs_write_mft_record(v,recno,r))return -1;
    *outref=((uint64_t)le16(r+16)<<48)|recno;return 0;
}
static int ntfs_free_mft_record_tx(ntfs_volume_t*v,uint64_t recno);
int NtfsCreatePath(const char*path,int directory){
    if(!path||!NtfsIsMounted())return -1;char parent[96],name[96];if(ntfs_split_parent(path,parent,name))return -1;
    ntfs_volume_t*v=&volumes[ntfs_mount_index];if(v->dirty)return -1;
    uint64_t parent_ref=0,existing=0;if(ntfs_find_path(v,parent,&parent_ref))return -1;
    if(ntfs_find_path(v,path,&existing)==0)return -1;
    if(parent_ref==5){if(read_mft_record(v,5,ntfs_ix_rec))return -1;parent_ref=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;}
    else if(read_checked_mft_reference(v,parent_ref,ntfs_ix_rec))return -1;
    if(!(le16(ntfs_ix_rec+22)&2u))return -1;
    ntfs_volume_lock(v);uint32_t expected=0;while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))expected=0;
    long long recno=-1;int result=-1,index_attempt=0,rollback_ok=0;
    if(!ntfs_set_volume_dirty(v,1)){
        v->write_transaction=1;v->write_transaction_modified=0;uint64_t child_ref=0;
        recno=ntfs_allocate_mft_record(v);
        if(recno>=24&&!ntfs_build_new_record(v,(uint64_t)recno,parent_ref,name,directory,&child_ref)){
            index_attempt=1;if(!ix_mutate_body(v,parent_ref,child_ref,0))result=0;
        }
        if(result&&recno>=24&&!index_attempt)rollback_ok=ntfs_free_mft_record_tx(v,(uint64_t)recno)==0;
        int modified=v->write_transaction_modified;v->write_transaction=0;v->write_transaction_modified=0;
        if(!result&&ntfs_set_volume_dirty(v,0))result=-1;
        else if(result&&(!modified||rollback_ok))ntfs_set_volume_dirty(v,0);
    }
    __atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);
    if(!result)ntfs_dir_cache_valid=0;return result;
}
static int ntfs_update_file_name(uint8_t*rec,uint64_t old_parent,const uint16_t*wide,uint32_t units,uint64_t new_parent){
    uint32_t used=le32(rec+24),first=le16(rec+20);
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(rec+p),al=le32(rec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x30&&rec[p+8]==0){uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);if(vo>al||vl>al-vo||vl<66)return -1;uint8_t*k=rec+p+vo;
            if(le64(k)==old_parent){
                uint32_t nv=66u+units*2u,na=ix_align8((uint32_t)vo+nv);
                if(ix_resize_attr(rec,&used,p,na))return -1;
                ix_put32(rec+p+16,nv);ix_put64(rec+p+vo,new_parent);k=rec+p+vo;k[64]=(uint8_t)units;
                for(uint32_t i=0;i<units;i++)ix_put16(k+66+i*2,wide[i]);
                return 0;
            }
        }p+=al;
    }return -1;
}
static int ntfs_free_mft_record_tx(ntfs_volume_t*v,uint64_t recno){
    if(!v||recno<24||recno>0xFFFFFFFFULL||read_mft_record(v,recno,ntfs_ix_childrec))return -1;
    uint16_t seq=(uint16_t)(le16(ntfs_ix_childrec+16)+1);if(!seq)seq=1;ix_put16(ntfs_ix_childrec+16,seq);
    ix_put16(ntfs_ix_childrec+22,(uint16_t)(le16(ntfs_ix_childrec+22)&~1u));
    uint32_t first=le16(ntfs_ix_childrec+20);if(first<48||first+4>v->record_size)return -1;
    ix_put32(ntfs_ix_childrec+24,first+4);ix_put32(ntfs_ix_childrec+first,0xFFFFFFFFu);
    if(ntfs_write_mft_record(v,recno,ntfs_ix_childrec)||read_mft_record(v,0,ntfs_ix_rec))return -1;
    uint64_t mft_ref=(uint64_t)le16(ntfs_ix_rec+16)<<48,byte=recno>>3;uint8_t value=0;
    if(ntfs_read_attr_stream(v,ntfs_ix_rec,le32(ntfs_ix_rec+24),0xB0,"",byte,&value,1,0)!=1)return -1;
    value&=(uint8_t)~(1u<<(recno&7));return ntfs_write_attr_stream(v,mft_ref,0xB0,"",byte,&value,1)==1?0:-1;
}
static int ntfs_free_stream_clusters_tx(ntfs_volume_t*v,const uint8_t*attr,uint32_t al){
    uint16_t p=le16(attr+32);int64_t lcn=0;uint64_t total=v->total_sectors/(v->cluster_size/v->sector_size);
    if(p<64||p>=al)return -1;
    while(p<al&&attr[p]){
        uint8_t h=attr[p++],a=h&15u,b=h>>4;if(!a||a>8||b>8||(uint32_t)p+a+b>al)return -1;
        uint64_t len=0,raw=0;for(uint8_t i=0;i<a;i++)len|=(uint64_t)attr[p+i]<<(8u*i);p=(uint16_t)(p+a);if(!len)return -1;
        if(b){for(uint8_t i=0;i<b;i++)raw|=(uint64_t)attr[p+i]<<(8u*i);if(b<8&&(attr[p+b-1]&0x80u))raw|=(~0ULL)<<(8u*b);int64_t delta=(int64_t)raw;if((delta>0&&lcn>INT64_MAX-delta)||(delta<0&&lcn<INT64_MIN-delta))return -1;lcn+=delta;if(lcn<0)return -1;
            if((uint64_t)lcn>=total||len>total-(uint64_t)lcn)return -1;
            for(uint64_t j=0;j<len;j++){uint64_t c=(uint64_t)lcn+j;if(ntfs_cluster_is_metadata(v,c)||ntfs_bitmap_update(v,c,0))return -1;}
        }
        p=(uint16_t)(p+b);
    }
    return p<al&&attr[p]==0?0:-1;
}
static int ntfs_free_file_clusters_tx(ntfs_volume_t*v,uint64_t ref){
    if(read_checked_mft_reference(v,ref,ntfs_ix_childrec))return -1;
    uint32_t first=le16(ntfs_ix_childrec+20),used=le32(ntfs_ix_childrec+24);
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(ntfs_ix_childrec+p),al=le32(ntfs_ix_childrec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if((t==0x80&&ntfs_ix_childrec[p+8])||
           ((t==0xA0||t==0xB0)&&ntfs_ix_childrec[p+8]&&ntfs_attr_name_is(ntfs_ix_childrec+p,al,"$I30"))){
            if(ntfs_free_stream_clusters_tx(v,ntfs_ix_childrec+p,al))return -1;
        }p+=al;
    }return 0;
}
int NtfsDeletePath(const char*path){
    if(!path||!NtfsIsMounted()||!strcmp(path,"/"))return -1;ntfs_volume_t*v=&volumes[ntfs_mount_index];if(v->dirty)return -1;
    char par[96],base[96];if(ntfs_split_parent(path,par,base))return -1;
    uint64_t child=0,parent=0;if(ntfs_find_path(v,path,&child)||ntfs_find_path(v,par,&parent))return -1;
    if(read_checked_mft_reference(v,child,ntfs_ix_childrec))return -1;
    int isdir=(le16(ntfs_ix_childrec+22)&2u)!=0;if(isdir){int count=0;if(NtfsGetDirectoryCount(path,&count)||count)return -1;}
    ntfs_volume_lock(v);uint32_t expected=0;while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))expected=0;
    int result=-1;if(!ntfs_set_volume_dirty(v,1)){v->write_transaction=1;v->write_transaction_modified=0;
        if(!ix_mutate_body(v,parent,child,1)&&!ntfs_free_file_clusters_tx(v,child)&&!ntfs_free_mft_record_tx(v,child&0x0000FFFFFFFFFFFFULL))result=0;
        int modified=v->write_transaction_modified;v->write_transaction=0;v->write_transaction_modified=0;
        if(!result){if(ntfs_set_volume_dirty(v,0))result=-1;}else if(!modified)ntfs_set_volume_dirty(v,0);
    }
    __atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!result)ntfs_dir_cache_valid=0;return result;
}
int NtfsRenamePath(const char*old_path,const char*new_path,int replace){
    if(!old_path||!new_path||!NtfsIsMounted()||!strcmp(old_path,"/")||!strcmp(new_path,"/"))return -1;
    ntfs_volume_t*v=&volumes[ntfs_mount_index];if(v->dirty)return -1;
    char old_parent_path[96],old_name[96],new_parent_path[96],new_name[96];
    if(ntfs_split_parent(old_path,old_parent_path,old_name)||ntfs_split_parent(new_path,new_parent_path,new_name))return -1;
    uint64_t child=0,old_parent=0,new_parent=0,collision=0;
    if(ntfs_find_path(v,old_path,&child)||ntfs_find_path(v,old_parent_path,&old_parent)||ntfs_find_path(v,new_parent_path,&new_parent))return -1;
    int have_target=!ntfs_find_path(v,new_path,&collision)&&collision!=child;
    if(have_target&&!replace)return -1;
    if(old_parent==5){if(read_mft_record(v,5,ntfs_ix_rec))return -1;old_parent=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;}
    if(new_parent==5){if(read_mft_record(v,5,ntfs_ix_rec))return -1;new_parent=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;}
    if(read_checked_mft_reference(v,new_parent,ntfs_ix_rec)||!(le16(ntfs_ix_rec+22)&2u)||
       read_checked_mft_reference(v,child,ntfs_ix_childrec))return -1;
    int source_dir=(le16(ntfs_ix_childrec+22)&2u)!=0;
    if(source_dir&&strlen(new_parent_path)>strlen(old_path)&&!strncmp(old_path,new_parent_path,strlen(old_path)))return -1;
    if(have_target){
        if(read_checked_mft_reference(v,collision,ntfs_ix_rec))return -1;
        int target_dir=(le16(ntfs_ix_rec+22)&2u)!=0;if(target_dir!=source_dir)return -1;
        if(target_dir){int count=0;if(NtfsGetDirectoryCount(new_path,&count)||count)return -1;}
    }
    static uint16_t wide[255];uint32_t units=0;if(ntfs_encode_filename(new_name,wide,&units))return -1;
    ntfs_volume_lock(v);uint32_t expected=0;while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))expected=0;
    int result=-1;if(!ntfs_set_volume_dirty(v,1)){v->write_transaction=1;v->write_transaction_modified=0;
        int target_okay=!have_target||(!ix_mutate_body(v,new_parent,collision,1)&&!ntfs_free_file_clusters_tx(v,collision)&&!ntfs_free_mft_record_tx(v,collision&0x0000FFFFFFFFFFFFULL));
        if(target_okay&&!ix_mutate_body(v,old_parent,child,1)&&!read_checked_mft_reference(v,child,ntfs_ix_childrec)&&
           !ntfs_update_file_name(ntfs_ix_childrec,old_parent,wide,units,new_parent)&&
           !ntfs_write_mft_record(v,child&0x0000FFFFFFFFFFFFULL,ntfs_ix_childrec)&&
           !ix_mutate_body(v,new_parent,child,0))result=0;
        int modified=v->write_transaction_modified;v->write_transaction=0;v->write_transaction_modified=0;
        if(!result){if(ntfs_set_volume_dirty(v,0))result=-1;}else if(!modified)ntfs_set_volume_dirty(v,0);
    }
    __atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!result)ntfs_dir_cache_valid=0;return result;
}


static int ntfs_write_cluster_bytes(ntfs_volume_t*v,uint64_t lcn,uint32_t offset,const uint8_t*src,uint32_t length){
    static uint8_t sector[4096];uint32_t done=0;
    while(done<length){uint64_t pos=(uint64_t)offset+done;uint32_t in=(uint32_t)(pos%v->sector_size),take=v->sector_size-in;if(take>length-done)take=length-done;
        uint64_t lba=v->first_lba+lcn*(v->cluster_size/v->sector_size)+pos/v->sector_size;
        if(IoReadBlocks(v->device_id,lba,1,sector))return -1;memcpy(sector+in,src+done,take);
        if(IoWriteBlocks(v->device_id,lba,1,sector))return -1;done+=take;
    }return 0;
}
static int ntfs_zero_cluster(ntfs_volume_t*v,uint64_t lcn){
    static uint8_t zero[4096];memset(zero,0,sizeof zero);
    for(uint32_t off=0;off<v->cluster_size;off+=sizeof zero){uint32_t n=v->cluster_size-off;if(n>sizeof zero)n=sizeof zero;if(ntfs_write_cluster_bytes(v,lcn,off,zero,n))return -1;}return 0;
}
static int ntfs_set_record_size_tx(ntfs_volume_t*v,uint64_t ref,uint64_t new_size){
    static uint8_t rec[65536],resident[65536],zeros[512];
    if(read_checked_mft_reference(v,ref,rec))return -1;
    uint32_t first=le16(rec+20),used=le32(rec+24),data_attr=0,fn_attr=0;
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(rec+p),al=le32(rec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x80&&ntfs_attr_name_is(rec+p,al,""))data_attr=p;
        if(t==0x30&&rec[p+8]==0&&al>=90){uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);if(vo<=al&&vl>=66&&vl<=al-vo)fn_attr=p;}
        p+=al;
    }
    if(!data_attr||!fn_attr)return -1;
    uint32_t old_al=le32(rec+data_attr+4);int nonresident=rec[data_attr+8]!=0;
    uint64_t old_size=nonresident?le64(rec+data_attr+48):le32(rec+data_attr+16);
    uint64_t old_clusters=0;uint16_t run_count=0;
    if(nonresident){if(le16(rec+data_attr+12)&(0x0001u|0x4000u|0x8000u))return -1;uint64_t total=0;if(ix_parse_allocation_runs(rec+data_attr,old_al,&run_count,&total))return -1;old_clusters=total;}
    else{
        uint32_t vl=le32(rec+data_attr+16);uint16_t vo=le16(rec+data_attr+20);
        if(vo>old_al||vl>old_al-vo||vl>sizeof resident)return -1;
        memcpy(resident,rec+data_attr+vo,vl);
    }
    if(new_size==old_size&&nonresident)return 0;
    if(new_size>0x7FFFFFFFFFFFFFFFULL)return -1;
    uint64_t new_clusters=new_size?(new_size+v->cluster_size-1)/v->cluster_size:0;
    if(new_clusters>NTFS_IX_MAX_BLOCKS*255ULL)return -1;
    if(nonresident&&new_clusters<old_clusters){
        uint64_t keep=new_clusters;
        for(uint16_t i=0;i<run_count;i++){
            uint64_t retain=keep<ntfs_ix_runs[i].len?keep:ntfs_ix_runs[i].len;
            for(uint64_t j=retain;j<ntfs_ix_runs[i].len;j++)if(ntfs_bitmap_update(v,ntfs_ix_runs[i].lcn+j,0))return -1;
            ntfs_ix_runs[i].len=retain;keep-=retain;
        }
        uint16_t w=0;for(uint16_t i=0;i<run_count;i++)if(ntfs_ix_runs[i].len)ntfs_ix_runs[w++]=ntfs_ix_runs[i];run_count=w;
    }else if(nonresident&&new_clusters>old_clusters){
        uint64_t need=new_clusters-old_clusters,start=16;
        if(run_count)start=ntfs_ix_runs[run_count-1].lcn+ntfs_ix_runs[run_count-1].len;
        while(need){
            uint64_t c=0;if(ix_find_new_cluster(v,start,0,0,&c))return -1;
            if(ntfs_bitmap_update(v,c,1)||ntfs_zero_cluster(v,c))return -1;
            start=c+1;need--;
            if(run_count&&ntfs_ix_runs[run_count-1].lcn+ntfs_ix_runs[run_count-1].len==c)ntfs_ix_runs[run_count-1].len++;
            else{if(run_count>=NTFS_IX_MAX_BLOCKS)return -1;ntfs_ix_runs[run_count].lcn=c;ntfs_ix_runs[run_count].len=1;run_count++;}
        }
    }
    if(!nonresident&&new_clusters){
        uint64_t start=16;
        for(uint64_t allocated=0;allocated<new_clusters;allocated++){uint64_t c=0;if(ix_find_new_cluster(v,start,0,0,&c))return -1;
            if(ntfs_bitmap_update(v,c,1)||ntfs_zero_cluster(v,c))return -1;start=c+1;
            if(run_count&&ntfs_ix_runs[run_count-1].lcn+ntfs_ix_runs[run_count-1].len==c)ntfs_ix_runs[run_count-1].len++;
            else{if(run_count>=NTFS_IX_MAX_BLOCKS)return -1;ntfs_ix_runs[run_count].lcn=c;ntfs_ix_runs[run_count].len=1;run_count++;}
        }
    }
    uint8_t mapping[16384];uint32_t mapping_len=0;
    if(new_clusters&&ix_encode_allocation_runs(run_count,mapping,sizeof mapping,&mapping_len))return -1;
    if(!new_clusters){
        if(ix_resize_attr(rec,&used,data_attr,24))return -1;
        rec[data_attr+8]=0;ix_put32(rec+data_attr+16,0);ix_put16(rec+data_attr+20,24);
    }else{
        uint32_t mapoff=nonresident?le16(rec+data_attr+32):64u;
        uint32_t new_al=ix_align8(mapoff+mapping_len);
        if(ix_resize_attr(rec,&used,data_attr,new_al))return -1;
        rec[data_attr+8]=1;ix_put16(rec+data_attr+32,(uint16_t)mapoff);
        ix_put64(rec+data_attr+16,0);ix_put64(rec+data_attr+24,new_clusters-1);
        ix_put64(rec+data_attr+40,new_clusters*v->cluster_size);
        ix_put64(rec+data_attr+48,new_size);ix_put64(rec+data_attr+56,new_size);
        memcpy(rec+data_attr+mapoff,mapping,mapping_len);
    }
    /* Update the FILE_NAME key as well as $DATA so directory listings and
       index comparisons see the same logical file size. */
    used=le32(rec+24);for(uint32_t p=le16(rec+20);p+24<=used;){uint32_t t=le32(rec+p),al=le32(rec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x30&&rec[p+8]==0){uint16_t vo=le16(rec+p+20);uint32_t vl=le32(rec+p+16);if(vo<=al&&vl>=66&&vl<=al-vo){ix_put64(rec+p+vo+40,new_clusters*v->cluster_size);ix_put64(rec+p+vo+48,new_size);}}
        p+=al;
    }
    if(ntfs_write_mft_record(v,ref&0x0000FFFFFFFFFFFFULL,rec))return -1;
    if(!new_clusters)return 0;
    if(!nonresident&&old_size){uint64_t lcn=ntfs_ix_runs[0].lcn;uint64_t keep64=old_size<new_size?old_size:new_size;uint32_t keep=(uint32_t)(keep64<v->cluster_size?keep64:v->cluster_size);if(keep&&ntfs_write_cluster_bytes(v,lcn,0,resident,keep))return -1;}
    if(new_size>old_size){
        uint64_t pos=old_size;while(pos<new_size){uint32_t n=(uint32_t)(new_size-pos);if(n>sizeof zeros)n=sizeof zeros;memset(zeros,0,n);
            if(ntfs_write_record_data(v,ref,pos,zeros,n)!=(long long)n)return -1;pos+=n;}
    }
    return 0;
}
int NtfsSetEndOfFile(const char*path,uint64_t size){
    if(!path||!NtfsIsMounted())return -1;ntfs_volume_t*v=&volumes[ntfs_mount_index];if(v->dirty)return -1;
    uint64_t ref=0;if(ntfs_find_path(v,path,&ref))return -1;
    if(read_checked_mft_reference(v,ref,ntfs_ix_childrec)||(le16(ntfs_ix_childrec+22)&2u))return -1;
    uint64_t parent=0;uint32_t first=le16(ntfs_ix_childrec+20),used=le32(ntfs_ix_childrec+24);
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(ntfs_ix_childrec+p),al=le32(ntfs_ix_childrec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x30&&ntfs_ix_childrec[p+8]==0){uint16_t vo=le16(ntfs_ix_childrec+p+20);if(vo<=al&&le32(ntfs_ix_childrec+p+16)>=66){parent=le64(ntfs_ix_childrec+p+vo);break;}}p+=al;}
    if(!parent)return -1;
    ntfs_volume_lock(v);uint32_t expected=0;while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))expected=0;
    int result=-1;if(!ntfs_set_volume_dirty(v,1)){v->write_transaction=1;v->write_transaction_modified=0;
        if(!ix_mutate_body(v,parent,ref,1)&&!ntfs_set_record_size_tx(v,ref,size)&&!ix_mutate_body(v,parent,ref,0))result=0;
        int modified=v->write_transaction_modified;v->write_transaction=0;v->write_transaction_modified=0;
        if(!result){if(ntfs_set_volume_dirty(v,0))result=-1;}else if(!modified)ntfs_set_volume_dirty(v,0);
    }
    __atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!result)ntfs_dir_cache_valid=0;return result;
}

long long NtfsWriteFile(const char*path,uint64_t offset,const void*buffer,uint64_t length){
    if(!path||(!buffer&&length)||offset>UINT64_MAX-length)return -1;
    if(!length)return 0;
    uint64_t size=0;int directory=0,needs_promotion=0;uint64_t check_ref=0;
    if(NtfsGetFileInfo(path,&size,&directory)||directory)return -1;
    if(!ntfs_find_path(&volumes[ntfs_mount_index],path,&check_ref)&&!read_checked_mft_reference(&volumes[ntfs_mount_index],check_ref,ntfs_ix_childrec)){
        uint32_t first=le16(ntfs_ix_childrec+20),used=le32(ntfs_ix_childrec+24);
        for(uint32_t p=first;p+24<=used;){uint32_t t=le32(ntfs_ix_childrec+p),al=le32(ntfs_ix_childrec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)break;if(t==0x80&&ntfs_attr_name_is(ntfs_ix_childrec+p,al,"")){needs_promotion=ntfs_ix_childrec[p+8]==0;break;}p+=al;}
    }
    uint64_t end=offset+length;if((end>size||needs_promotion)&&NtfsSetEndOfFile(path,end>size?end:size))return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++){
        if((int)i!=ntfs_mount_index||!volumes[i].valid||!volumes[i].root_valid||volumes[i].dirty)continue;
        ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);
        long long result=-1;uint64_t ref=0;
        if(!v->dirty&&!ntfs_find_path(v,path,&ref))result=ntfs_write_record_data(v,ref,offset,(const uint8_t*)buffer,length);
        ntfs_volume_unlock(v);if(result>=0)return result;
    }
    return -1;
}
long long NtfsReadFile(const char*path,uint64_t offset,void*buffer,uint64_t length){
    if(!path||(!buffer&&length))return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if((int)i==ntfs_mount_index&&volumes[i].valid&&volumes[i].root_valid){
        uint64_t index;if(!ntfs_find_path(&volumes[i],path,&index))return ntfs_read_record_data(&volumes[i],index,offset,buffer,length);
    }
    return -1;
}

int NtfsInitializeVolumes(void){
    memset(volumes,0,sizeof(volumes));ntfs_mount_index=-1;int discovered=0;
    for(int id=1;id<=16&&discovered<NTFS_MAX_VOLUMES;id++){
        IO_BLOCK_DEVICE_INFO info;if(IoGetBlockDeviceInfo(id,&info))continue;
        if(info.SectorSize!=512&&info.SectorSize!=4096)continue;
        discovered+=scan_gpt(id,&info,discovered);
    }
    int mounted=0;
    for(int i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid){
        if(ntfs_mount_index<0)ntfs_mount_index=i;
        mounted++;
    }
    if(ntfs_mount_index>=0){ntfs_volume_t*v=&volumes[ntfs_mount_index];DbgPrint("ntfs: mounted persistent volume as C: (disk %d, LBA %llu, %llu sectors); %d additional validated volume(s) available\n",v->device_id,(unsigned long long)v->first_lba,(unsigned long long)v->total_sectors,mounted-1);}
    else if(!discovered)DbgPrint("ntfs: no valid GPT NTFS data volume found; C: remains boot RAM overlay only\n");
    else DbgPrint("ntfs: found %d NTFS partition(s), but none passed MFT/bitmap/root validation; refusing mount\n",discovered);
    return mounted;
}
