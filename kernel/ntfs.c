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
    int valid, dirty, mft_valid, root_valid; volatile uint32_t write_lock;
} ntfs_volume_t;
static ntfs_volume_t volumes[NTFS_MAX_VOLUMES];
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
static int run_vcn_lcn_ex(const uint8_t*r,uint16_t n,uint64_t wanted,uint64_t*out){uint16_t p=0;uint64_t vcn=0;int64_t lcn=0;while(p<n&&r[p]){uint8_t h=r[p++],a=h&15,b=h>>4;if(!a||a>8||b>8||p+a+b>n)return -1;uint64_t len=0,raw=0;for(uint8_t i=0;i<a;i++)len|=(uint64_t)r[p+i]<<(8*i);p+=a;if(!len)return -1;if(b){for(uint8_t i=0;i<b;i++)raw|=(uint64_t)r[p+i]<<(8*i);if(b<8&&(r[p+b-1]&0x80))raw|=(~0ULL)<<(8*b);int64_t delta=(int64_t)raw;if((delta>0&&lcn>INT64_MAX-delta)||(delta<0&&lcn<INT64_MIN-delta))return -1;lcn+=delta;}p+=b;if(vcn>UINT64_MAX-len)return -1;if(wanted>=vcn&&wanted-vcn<len){if(!b)return 1;if(lcn<0||((uint64_t)lcn)>UINT64_MAX-(wanted-vcn))return -1;*out=(uint64_t)lcn+(wanted-vcn);return 0;}vcn+=len;}return -1;}
static int ntfs_read_cluster_bytes(ntfs_volume_t*v,uint64_t lcn,uint32_t offset,uint32_t length,uint8_t*out){
    if(lcn>=v->total_sectors/(v->cluster_size/v->sector_size)||offset>v->cluster_size||length>v->cluster_size-offset)return -1;
    uint8_t sector[4096];uint32_t done=0;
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
    uint8_t rec[65536];if(v->record_size>sizeof rec||read_mft_bootstrap_record(v,rec))return -1;
    uint32_t first=le32(rec+20),used=le32(rec+24);if(first<48||used>v->record_size||first>=used)return -1;
    uint32_t p=first;while(p+8<=used){uint32_t type=le32(rec+p);if(type==0xFFFFFFFFu)break;uint32_t len=le32(rec+p+4);if(len<24||p+len>used)return -1;
        if(type==0x80&&rec[p+8]){uint16_t ro=le16(rec+p+32);if(ro>=len||len-ro>256)return -1;uint32_t rl=0;while(rl<len-ro&&rl<256&&rec[p+ro+rl])rl++;if(rl>=len-ro||rl>=256)return -1;rl++;memcpy(v->mft_runs,rec+p+ro,rl);v->mft_runs_len=(uint16_t)rl;v->mft_valid=1;break;}p+=len;}
    if(!v->mft_valid)return -1;
    if(read_mft_record(v,5,rec))return -1;
    if(le32(rec+20)>=48&&le32(rec+24)<=v->record_size&&(le16(rec+22)&2))v->root_valid=1;
    if(!v->root_valid||ntfs_load_bitmap(v))return -1;
    uint64_t first_cluster;if(run_vcn_lcn_ex(v->mft_runs,v->mft_runs_len,0,&first_cluster)!=0)return -1;
    if(ntfs_cluster_allocated(v,first_cluster)!=1)return -1;
    uint64_t root_vcn=(5ULL*v->record_size)/v->cluster_size,root_cluster;
    if(run_vcn_lcn_ex(v->mft_runs,v->mft_runs_len,root_vcn,&root_cluster)!=0||ntfs_cluster_allocated(v,root_cluster)!=1)return -1;
    return 0;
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
    uint8_t rec[65536];if(read_mft_record(v,6,rec))return -1;
    v->bitmap_reference=((uint64_t)le16(rec+16)<<48)|6ULL;uint32_t first=le32(rec+20),used=le32(rec+24);if(first<48||used>v->record_size||first>=used)return -1;
    for(uint32_t p=first;p+24<=used;){uint32_t type=le32(rec+p),al=le32(rec+p+4);if(type==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(type==0x80&&rec[p+9]==0){if(!rec[p+8]){uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);if(vo>al||vl>al-vo)return -1;v->bitmap_size=vl;return -1;}
            if(al<64)return -1;uint16_t ro=le16(rec+p+32);if(ro>=al)return -1;uint16_t rl=0;while(ro+rl<al&&rec[p+ro+rl])rl++;if(ro+rl>=al||rl>=256)return -1;
            memcpy(v->bitmap_runs,rec+p+ro,rl+1);v->bitmap_runs_len=rl+1;v->bitmap_size=le64(rec+p+48);uint64_t clusters=v->total_sectors/(v->cluster_size/v->sector_size);if(!v->bitmap_size||clusters>UINT64_MAX-7||v->bitmap_size<(clusters+7)/8)return -1;uint64_t last_byte=(clusters-1)>>3,last_vcn=last_byte/v->cluster_size,last_lcn;if(run_vcn_lcn_ex(v->bitmap_runs,v->bitmap_runs_len,last_vcn,&last_lcn)!=0||last_lcn>=clusters)return -1;return 0;
        }p+=al;
    }return -1;
}
static int scan_gpt(int id,const IO_BLOCK_DEVICE_INFO*info,int base){
    uint8_t h[4096],entry[GPT_MAX_ENTRIES*GPT_ENTRY_BYTES];if(info->SectorSize>sizeof h||IoReadBlocks(id,GPT_HEADER_LBA,1,h))return 0;
    if(memcmp(h,"EFI PART",8))return 0;
    uint32_t hs=le32(h+12),stored=le32(h+16);if(hs<92||hs>info->SectorSize)return 0;
    uint8_t copy[4096];memcpy(copy,h,hs);memset(copy+16,0,4);if(ntfs_crc32(copy,hs)!=stored)return 0;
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
    uint32_t first=le32(rec+20);if(first<48||used>v->record_size||first>=used)return -1;
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(rec+p),al=le32(rec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==type&&ntfs_attr_name_is(rec+p,al,name)){
            uint64_t size; if(rec[p+8]==0){uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);if(vo>al||vl>al-vo)return -1;size=vl;if(stream_size)*stream_size=size;if(offset>=size)return 0;if(length>size-offset)length=size-offset;memcpy(buffer,rec+p+vo+offset,(size_t)length);return (long long)length;}
            if(al<64)return -1;size=le64(rec+p+48);if(stream_size)*stream_size=size;if(offset>=size)return 0;if(length>size-offset)length=size-offset;
            uint16_t ro=le16(rec+p+32);if(ro>=al)return -1;uint16_t rl=0;while(ro+rl<al&&rec[p+ro+rl])rl++;if(ro+rl>=al||rl>=256)return -1;rl++;
            uint64_t done=0;while(done<length){uint64_t pos=offset+done,vcn=pos/v->cluster_size,co=pos%v->cluster_size,lcn=0;int rs=run_vcn_lcn_ex(rec+p+ro,rl,vcn,&lcn);uint32_t take=v->cluster_size-(uint32_t)co;if(take>length-done)take=(uint32_t)(length-done);if(rs==1)memset((uint8_t*)buffer+done,0,take);else if(rs<0||ntfs_read_cluster_bytes(v,lcn,(uint32_t)co,take,(uint8_t*)buffer+done))return -1;done+=take;}return (long long)done;
        }p+=al;
    }return -1;
}
static int ntfs_index_entry_match(const uint8_t *entry,uint16_t el,uint16_t kl,const char*name,uint64_t*ref,dirent_t*out){
    if(kl<66||kl>el-16)return 0;const uint8_t*k=entry+16;uint8_t chars=k[64],ns=k[65];if((uint32_t)66+(uint32_t)chars*2>kl||!chars||ns==2)return 0;
    if(name){if(strlen(name)!=chars)return 0;for(uint32_t z=0;z<chars;z++){uint16_t wc=le16(k+66+z*2);char a=name[z];if(a>='A'&&a<='Z')a+=32;if(wc>='A'&&wc<='Z')wc+=32;if(wc!=(uint8_t)a)return 0;}}
    if(ref)*ref=le64(entry);if(out){memset(out,0,sizeof(*out));uint32_t flags=le32(k+56);int isdir=(flags&0x10000000u)!=0;uint32_t copy=chars>47?47:chars;for(uint32_t z=0;z<copy;z++){uint16_t wc=le16(k+66+z*2);out->name[z]=wc<128?(char)wc:'?';}out->size=isdir?0:le64(k+48);out->type=isdir?2u:1u;}return 1;
}
static int ntfs_index_entries(ntfs_volume_t*v,const uint8_t*rec,uint32_t used,const char*name,int wanted, uint64_t*outref,dirent_t*outdir){
    uint32_t first=le32(rec+20);if(first<48||used>v->record_size||first>=used)return -1;int found=0;
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(rec+p),al=le32(rec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x90&&rec[p+8]==0){uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);if(vo>al||vl>al-vo||vl<32)return -1;const uint8_t*root=rec+p+vo;uint32_t block_size=le32(root+8),eo=le32(root+16),il=le32(root+20),flags=le32(root+28);if(eo>vl-16||il>vl-16||il<eo||block_size<512||block_size>65536||(block_size&(block_size-1)))return -1;
            const uint8_t*ih=root+16;uint32_t q=16+eo,end=16+il;while(q+16<=end){uint16_t el=le16(root+q+8),kl=le16(root+q+10),fl=le16(root+q+12);if(el<16||q+el>end||kl>el-16)return -1;if(!(fl&2)&&ntfs_index_entry_match(root+q,el,kl,name,outref,outdir)){if(name)return 0;if(found++==wanted)return 0;}if(fl&2)break;q+=el;}
            if(!(flags&1u))return -1;
            uint8_t bitmap[8192];uint64_t bitmap_size=0;long long bn=ntfs_read_attr_stream(v,rec,used,0xB0,"$I30",0,bitmap,sizeof bitmap,&bitmap_size);if(bn<0||bitmap_size>sizeof bitmap)return -1;
            uint64_t alloc_size=0;if(ntfs_read_attr_stream(v,rec,used,0xA0,"$I30",0,0,0,&alloc_size)<0||!alloc_size||alloc_size%block_size)return -1;
            uint8_t block[65536];uint64_t blocks=alloc_size/block_size;if(blocks>bitmap_size*8)blocks=bitmap_size*8;
            for(uint64_t bi=0;bi<blocks;bi++){if(!(bitmap[bi>>3]&(1u<<(bi&7))))continue;uint64_t got=0;long long nr=ntfs_read_attr_stream(v,rec,used,0xA0,"$I30",bi*block_size,block,block_size,&got);if(nr!=(long long)block_size||got<block_size||memcmp(block,"INDX",4))return -1;
                uint16_t usa=le16(block+4),uc=le16(block+6);uint32_t sectors=block_size/v->sector_size;if(!sectors||block_size%v->sector_size||uc!=sectors+1||usa<24||usa+(uint32_t)uc*2>block_size)return -1;uint16_t seq=le16(block+usa);int fix=1;for(uint32_t si=0;si<sectors;si++){uint8_t*tail=block+(si+1)*v->sector_size-2;if(le16(tail)!=seq){fix=0;break;}memcpy(tail,block+usa+2*(si+1),2);}if(!fix)return -1;
                uint32_t be=le32(block+24),bl=le32(block+28);if(be>block_size-24||bl>block_size-24||bl<be)return -1;q=24+be;end=24+bl;while(q+16<=end){uint16_t el=le16(block+q+8),kl=le16(block+q+10),fl=le16(block+q+12);if(el<16||q+el>end||kl>el-16)return -1;if(!(fl&2)&&ntfs_index_entry_match(block+q,el,kl,name,outref,outdir)){if(name)return 0;if(found++==wanted)return 0;}if(fl&2)break;q+=el;}
            }return -1;
        }p+=al;
    }return -1;
}

/* Read the resident $I30 index root. Large-directory INDEX_ALLOCATION is not
   supported yet; entries are validated before their file references are used. */
static int ntfs_index_find(ntfs_volume_t*v,uint64_t dir,const char*name,uint64_t*out){
    uint8_t rec[65536];if(dir==5?read_mft_record(v,5,rec):read_checked_mft_reference(v,dir,rec))return -1;
    return ntfs_index_entries(v,rec,le32(rec+24),name,-1,out,0);
}
static int ntfs_find_path(ntfs_volume_t*v,const char*path,uint64_t*out){
    uint64_t dir=5;const char*p=path;while(*p=='/'||*p=='\\')p++;
    if(!*p){*out=5;return 0;}
    while(*p){char part[96];uint32_t n=0;while(*p&&*p!='/'&&*p!='\\'){if(n+1>=sizeof part)return -1;part[n++]=*p++;}part[n]=0;while(*p=='/'||*p=='\\')p++;
        uint64_t next;if(ntfs_index_find(v,dir,part,&next))return -1;dir=next;
        if(*p){uint8_t rec[65536];if(read_checked_mft_reference(v,dir,rec)||!(le16(rec+22)&2))return -1;}
    }
    *out=dir;return 0;
}
static long long ntfs_read_record_data(ntfs_volume_t*v,uint64_t reference,uint64_t offset,void*buffer,uint64_t length){
    uint8_t rec[65536];if(read_mft_reference(v,reference,rec))return -1;
    uint32_t first=le32(rec+20),used=le32(rec+24);if(first<48||used>v->record_size||first>=used)return -1;
    uint32_t p=first;while(p+24<=used){
        uint32_t type=le32(rec+p);if(type==0xFFFFFFFFu)break;uint32_t al=le32(rec+p+4);
        if(al<24||p+al>used)return -1;
        if(type==0x80&&rec[p+9]==0){
            uint64_t size=0;if(rec[p+8]==0){uint32_t vl=le32(rec+p+16);uint16_t vo=le16(rec+p+20);if(vo>al||vl>al-vo)return -1;size=vl;if(offset>=size)return 0;if(length>size-offset)length=size-offset;memcpy(buffer,rec+p+vo+offset,(size_t)length);return (long long)length;}
            if(al<64)return -1;size=le64(rec+p+48);if(offset>=size)return 0;if(length>size-offset)length=size-offset;
            uint16_t ro=le16(rec+p+32);if(ro>=al)return -1;uint16_t rl=0;while(ro+rl<al&&rec[p+ro+rl])rl++;if(ro+rl>=al||rl>256)return -1;
            uint64_t done=0;while(done<length){uint64_t pos=offset+done,vcn=pos/v->cluster_size,co=pos%v->cluster_size;uint64_t lcn=0;int run_status=run_vcn_lcn_ex(rec+p+ro,rl+1,vcn,&lcn);uint32_t take=v->cluster_size-(uint32_t)co;if(take>length-done)take=(uint32_t)(length-done);
                if(run_status==1){memset((uint8_t*)buffer+done,0,take);}else if(run_status<0||ntfs_read_cluster_bytes(v,lcn,(uint32_t)co,take,(uint8_t*)buffer+done))return -1;
                done+=take;
            }return (long long)done;
        }
        p+=al;
    }
    return -1;
}
int NtfsReadDirectory(const char*path,int index,dirent_t*out){
    if(!path||!out||index<0)return -1;
    for(uint32_t vi=0;vi<NTFS_MAX_VOLUMES;vi++)if(volumes[vi].valid&&volumes[vi].root_valid){ntfs_volume_t*v=&volumes[vi];uint64_t ref;if(ntfs_find_path(v,path,&ref))continue;uint8_t rec[65536];if(ref==5){if(read_mft_record(v,5,rec))return -1;}else if(read_checked_mft_reference(v,ref,rec))return -1;if(!(le16(rec+22)&2))return -1;
        if(ntfs_index_entries(v,rec,le32(rec+24),0,index,0,out)==0){uint64_t child;if(ntfs_index_find(v,ref,out->name,&child))return -1;uint8_t cr[65536];if(read_checked_mft_reference(v,child,cr))return -1;if(le16(cr+22)&2)out->type=2;return 0;}return -1;
    }return -1;
}
int NtfsGetFileInfo(const char*path,uint64_t*size,int*is_directory){
    if(!path||!size||!is_directory)return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid){uint64_t ref;if(ntfs_find_path(&volumes[i],path,&ref))continue;uint8_t rec[65536];int root=(ref==5);if(root?read_mft_record(&volumes[i],5,rec):read_checked_mft_reference(&volumes[i],ref,rec))return -1;
        *is_directory=(le16(rec+22)&2)!=0;*size=0;if(!*is_directory){uint32_t first=le32(rec+20),used=le32(rec+24);if(first<48||used>volumes[i].record_size||first>=used)return -1;for(uint32_t p=first;p+24<=used;){uint32_t type=le32(rec+p),al=le32(rec+p+4);if(type==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;if(type==0x80&&rec[p+9]==0){if(rec[p+8]){if(al<64)return -1;*size=le64(rec+p+48);}else{uint32_t vl=le32(rec+p+16),vo=le16(rec+p+20);if(vo>al||vl>al-vo)return -1;*size=vl;}break;}p+=al;}}
        return 0;
    }return -1;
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
    if(!v||v->dirty||(!buffer&&length)||!length)return length? -1:0;
    uint8_t rec[65536];if(v->record_size>sizeof rec||read_checked_mft_reference(v,reference,rec))return -1;
    uint32_t first=le32(rec+20),used=le32(rec+24);if(first<48||used>v->record_size||first>=used)return -1;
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
            uint16_t ro=le16(rec+p+32);if(ro>=al)return -1;uint16_t rl=0;
            while(ro+rl<al&&rec[p+ro+rl])rl++;if(ro+rl>=al||rl>=256)return -1;rl++;
            if(ntfs_set_volume_dirty(v,1))return -1;
            uint64_t done=0;
            while(done<length){
                uint64_t pos=offset+done,vcn=pos/v->cluster_size,co=pos%v->cluster_size,lcn=0;
                if(run_vcn_lcn_ex(rec+p+ro,rl,vcn,&lcn)!=0){v->dirty=1;return -1;}
                uint32_t take=v->cluster_size-(uint32_t)co;if(take>length-done)take=(uint32_t)(length-done);
                uint32_t part=0;
                while(part<take){
                    uint64_t bp=co+part;uint32_t in=(uint32_t)(bp%v->sector_size),n=v->sector_size-in;if(n>take-part)n=take-part;
                    uint64_t lba=v->first_lba+lcn*(v->cluster_size/v->sector_size)+bp/v->sector_size;
                    uint8_t sector[4096];if(v->sector_size>sizeof sector||IoReadBlocks(v->device_id,lba,1,sector)){v->dirty=1;return -1;}
                    memcpy(sector+in,buffer+done+part,n);if(IoWriteBlocks(v->device_id,lba,1,sector)){v->dirty=1;return -1;}part+=n;
                }
                done+=take;
            }
            if(ntfs_set_volume_dirty(v,0))return -1;
            return (long long)done;
        }
        p+=al;
    }
    return -1;
}
/* Persist an already-fixed-up FILE record back into the $MFT stream. USA
   fixups are rebuilt on a private copy so callers retain their parsed view. */
static int ntfs_write_mft_record(ntfs_volume_t*v,uint64_t index,const uint8_t*fixed){
    if(!v||v->dirty||!fixed||index>UINT64_MAX/v->record_size||v->record_size>65536)return -1;
    uint8_t raw[65536];memcpy(raw,fixed,v->record_size);
    uint32_t sectors=v->record_size/v->sector_size;if(!sectors||sectors>16||memcmp(raw,"FILE",4))return -1;
    uint16_t usa=le16(raw+4),count=le16(raw+6);if(count!=sectors+1||usa<48||usa+(uint32_t)count*2>v->record_size)return -1;
    uint16_t seq=(uint16_t)(le16(raw+usa)+1u);if(!seq)seq=1;raw[usa]=(uint8_t)seq;raw[usa+1]=(uint8_t)(seq>>8);
    uint64_t pos=index*(uint64_t)v->record_size;uint32_t done=0;
    if(ntfs_set_volume_dirty(v,1))return -1;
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
    return ntfs_set_volume_dirty(v,0);
}
/* $MFT::$BITMAP owns record numbers. Allocation updates the bit before
   initializing the corresponding FILE record; a failed initialization leaves
   the bit allocated rather than exposing a partially initialized free slot. */
static long long ntfs_allocate_mft_record(ntfs_volume_t*v){
    if(!v||v->dirty)return -1;uint8_t mft[65536];if(read_mft_record(v,0,mft))return -1;
    uint64_t bitmap_size=0;if(ntfs_read_attr_stream(v,mft,le32(mft+24),0xB0,"",0,0,0,&bitmap_size)<0||!bitmap_size)return -1;
    uint64_t max_records=bitmap_size*8;if(max_records>0x0000FFFFFFFFFFFFULL)max_records=0x0000FFFFFFFFFFFFULL;
    uint64_t mft_ref=((uint64_t)le16(mft+16)<<48);
    for(uint64_t recno=24;recno<max_records;recno++){
        uint64_t byte=recno>>3;uint8_t value=0;
        if(ntfs_read_attr_stream(v,mft,le32(mft+24),0xB0,"",byte,&value,1,0)!=1)return -1;
        uint8_t mask=(uint8_t)(1u<<(recno&7));if(value&mask)continue;
        value|=mask;
        if(ntfs_write_attr_stream(v,mft_ref,0xB0,"",byte,&value,1)!=1)return -1;
        uint8_t fresh[65536];memset(fresh,0,v->record_size);memcpy(fresh,"FILE",4);
        uint32_t sectors=v->record_size/v->sector_size;uint16_t usa=48,count=(uint16_t)(sectors+1);
        uint32_t first=(uint32_t)((usa+(uint32_t)count*2+7u)&~7u);
        if(first+4>v->record_size)return -1;
        fresh[4]=(uint8_t)usa;fresh[5]=(uint8_t)(usa>>8);fresh[6]=(uint8_t)count;fresh[7]=(uint8_t)(count>>8);
        fresh[16]=1;fresh[20]=(uint8_t)first;fresh[21]=(uint8_t)(first>>8);fresh[22]=1;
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
    if(v->dirty||!buffer&&length||!length)return length? -1:0;
    uint8_t rec[65536];if(v->record_size>sizeof rec||read_checked_mft_reference(v,reference,rec))return -1;
    uint32_t first=le32(rec+20),used=le32(rec+24);if(first<48||used>v->record_size||first>=used)return -1;
    for(uint32_t p=first;p+24<=used;){
        uint32_t type=le32(rec+p),al=le32(rec+p+4);if(type==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(type==0x80&&rec[p+9]==0){
            if(rec[p+8]==0||al<64)return -1;
            uint16_t attr_flags=le16(rec+p+12);if(attr_flags&(0x0001u|0x4000u|0x8000u))return -1;
            uint64_t data_size=le64(rec+p+48),initialized=le64(rec+p+56);if(offset>data_size||length>data_size-offset||offset+length>initialized)return -1;
            uint16_t ro=le16(rec+p+32);if(ro>=al)return -1;uint16_t rl=0;while(ro+rl<al&&rec[p+ro+rl])rl++;if(ro+rl>=al||rl>=256)return -1;rl++;
            if(ntfs_set_volume_dirty(v,1))return -1;
            uint64_t done=0;while(done<length){
                uint64_t pos=offset+done,vcn=pos/v->cluster_size,co=pos%v->cluster_size,lcn=0;int m=run_vcn_lcn_ex(rec+p+ro,rl,vcn,&lcn);if(m!=0){v->dirty=1;return -1;}
                uint64_t byte_in_cluster=co;uint32_t take=v->cluster_size-(uint32_t)co;if(take>length-done)take=(uint32_t)(length-done);
                uint32_t part=0;while(part<take){
                    uint64_t bp=byte_in_cluster+part;uint32_t in=v->sector_size?(uint32_t)(bp%v->sector_size):0;uint32_t n=v->sector_size-in;if(n>take-part)n=take-part;
                    uint64_t lba=v->first_lba+lcn*(v->cluster_size/v->sector_size)+bp/v->sector_size;
                    uint8_t sector[4096];if(v->sector_size>sizeof sector||IoReadBlocks(v->device_id,lba,1,sector)){v->dirty=1;return -1;}
                    memcpy(sector+in,buffer+done+part,n);if(IoWriteBlocks(v->device_id,lba,1,sector)){v->dirty=1;return -1;}part+=n;
                }done+=take;
            }
            if(ntfs_set_volume_dirty(v,0))return -1;
            return (long long)done;
        }p+=al;
    }return -1;
}

static void ntfs_volume_lock(ntfs_volume_t*v){uint32_t expected;do{expected=0;if(!__atomic_compare_exchange_n(&v->write_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)){} }while(expected);}
static void ntfs_volume_unlock(ntfs_volume_t*v){__atomic_store_n(&v->write_lock,0,__ATOMIC_RELEASE);}
static int ntfs_bitmap_update(ntfs_volume_t*v,uint64_t cluster,int allocated){
    if(!v||v->dirty||cluster>=v->total_sectors/(v->cluster_size/v->sector_size))return -1;
    uint64_t byte=cluster>>3;uint8_t value=0;if(ntfs_read_record_data(v,v->bitmap_reference,byte,&value,1)!=1)return -1;
    uint8_t mask=(uint8_t)(1u<<(cluster&7));int was=(value&mask)!=0;if(was==allocated)return allocated?0:-1;
    if(allocated)value|=mask;else value&=(uint8_t)~mask;
    return ntfs_write_record_data(v,v->bitmap_reference,byte,&value,1)==1?0:-1;
}
static int ntfs_cluster_is_metadata(ntfs_volume_t*v,uint64_t cluster){
    uint64_t mft=0,mirror=0;if(run_vcn_lcn_ex(v->mft_runs,v->mft_runs_len,0,&mft)==0&&cluster==mft)return 1;
    if(cluster==v->mftmirr_lcn)return 1;
    for(uint64_t vc=0;vc<2;vc++){uint64_t l=0;if(run_vcn_lcn_ex(v->bitmap_runs,v->bitmap_runs_len,vc,&l)==0&&cluster==l)return 1;}
    return 0;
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
long long NtfsWriteFile(const char*path,uint64_t offset,const void*buffer,uint64_t length){
    if(!path||(!buffer&&length))return -1;if(!length)return 0;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){
        ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);
        long long result=-1;uint64_t ref=0;
        if(!v->dirty&&!ntfs_find_path(v,path,&ref))
            result=ntfs_write_record_data(v,ref,offset,(const uint8_t*)buffer,length);
        ntfs_volume_unlock(v);
        if(result>=0)return result;
    }return -1;
}
long long NtfsReadFile(const char*path,uint64_t offset,void*buffer,uint64_t length){
    if(!path||(!buffer&&length))return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid){
        uint64_t index;if(!ntfs_find_path(&volumes[i],path,&index))return ntfs_read_record_data(&volumes[i],index,offset,buffer,length);
    }
    return -1;
}

int NtfsInitializeVolumes(void){
    memset(volumes,0,sizeof(volumes));int total=0;
    for(int id=1;id<=16&&total<NTFS_MAX_VOLUMES;id++){
        IO_BLOCK_DEVICE_INFO info;if(IoGetBlockDeviceInfo(id,&info))continue;
        if(info.SectorSize!=512&&info.SectorSize!=4096)continue;
        total+=scan_gpt(id,&info,total);
    }
    if(!total)DbgPrint("ntfs: no valid GPT NTFS data volume found\n");
    else DbgPrint("ntfs: %d NTFS volume(s) discovered; MFT bootstrap completed where valid\n",total);
    return total;
}
