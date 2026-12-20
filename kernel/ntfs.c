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

static long long ntfs_write_attr_stream(ntfs_volume_t*,uint64_t,uint32_t,const char*,uint64_t,const uint8_t*,uint64_t);
static int ntfs_write_mft_record(ntfs_volume_t*,uint64_t,const uint8_t*);
static void ntfs_volume_lock(ntfs_volume_t*);
static void ntfs_volume_unlock(ntfs_volume_t*);
static int ntfs_bitmap_update(ntfs_volume_t*,uint64_t,int);
static int ntfs_cluster_is_metadata(ntfs_volume_t*,uint64_t);
/* Writable $I30 index engine. Mutations rebuild a sorted B-tree using
   copy-on-write INDEX_ALLOCATION blocks; the resident INDEX_ROOT is switched
   only after every replacement block is durable. */
#define NTFS_IX_MAX_ENTRIES 4096
#define NTFS_IX_KEY_MAX 576
#define NTFS_IX_MAX_BLOCKS 1024
#define NTFS_IX_ENTRY_MAX 608
typedef struct { uint16_t len,keylen; uint8_t bytes[NTFS_IX_ENTRY_MAX]; } ntfs_ix_entry_t;
typedef struct { uint64_t vcn; uint16_t max_entry,max_leaf_slot; } ntfs_ix_node_t;
static ntfs_ix_entry_t ntfs_ix_entries[NTFS_IX_MAX_ENTRIES];
static ntfs_ix_node_t ntfs_ix_nodes_a[NTFS_IX_MAX_BLOCKS],ntfs_ix_nodes_b[NTFS_IX_MAX_BLOCKS];
static uint8_t ntfs_ix_bitmap[8192],ntfs_ix_new_bitmap[8192],ntfs_ix_block[65536];
static uint16_t ntfs_ix_old_slots[NTFS_IX_MAX_BLOCKS],ntfs_ix_leaf_first[NTFS_IX_MAX_BLOCKS],ntfs_ix_leaf_count[NTFS_IX_MAX_BLOCKS];
static uint32_t ntfs_ix_count,ntfs_ix_old_count;
static uint8_t ntfs_ix_rec[65536],ntfs_ix_childrec[65536],ntfs_ix_rootdata[65536],ntfs_ix_rootentries[65536],ntfs_ix_builddata[65536],ntfs_ix_parentdata[65536];
static uint16_t ntfs_ix_upcase[65536];
static volatile uint32_t ntfs_ix_workspace_lock;
static void ix_put16(uint8_t*p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void ix_put32(uint8_t*p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static void ix_put64(uint8_t*p,uint64_t v){ix_put32(p,(uint32_t)v);ix_put32(p+4,(uint32_t)(v>>32));}
static uint32_t ix_align8(uint32_t n){return (n+7u)&~7u;}
static int ix_load_upcase(ntfs_volume_t*v){uint8_t rec[65536];if(v->record_size>sizeof rec||read_mft_record(v,10,rec))return -1;uint64_t ref=((uint64_t)le16(rec+16)<<48)|10ULL;return ntfs_read_record_data(v,ref,0,ntfs_ix_upcase,sizeof ntfs_ix_upcase)==(long long)sizeof ntfs_ix_upcase?0:-1;}
static int ix_name_compare(const uint8_t*a,const uint8_t*b){
    if(!a||!b)return 0;
    uint8_t an=a[64],bn=b[64];uint32_t n=an<bn?an:bn;
    for(uint32_t i=0;i<n;i++){uint16_t x=ntfs_ix_upcase[le16(a+66+i*2)],y=ntfs_ix_upcase[le16(b+66+i*2)];if(x!=y)return x<y?-1:1;}
    if(an!=bn)return an<bn?-1:1;
    return a[65]==b[65]?0:(a[65]<b[65]?-1:1);
}
static int ix_entry_compare(const ntfs_ix_entry_t*a,const ntfs_ix_entry_t*b){return ix_name_compare(a->bytes+16,b->bytes+16);}
static int ix_same_filename(const uint8_t*a,const uint8_t*b){if(a[64]!=b[64])return 0;for(uint32_t i=0;i<a[64];i++)if(ntfs_ix_upcase[le16(a+66+i*2)]!=ntfs_ix_upcase[le16(b+66+i*2)])return 0;return 1;}
static void ix_sort_entries(void){
    for(uint32_t i=1;i<ntfs_ix_count;i++){ntfs_ix_entry_t x=ntfs_ix_entries[i];uint32_t j=i;while(j&&ix_entry_compare(&ntfs_ix_entries[j-1],&x)>0){ntfs_ix_entries[j]=ntfs_ix_entries[j-1];j--;}ntfs_ix_entries[j]=x;}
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
    uint32_t used=le32(rec+24),first=le32(rec+20);if(first<48||used>v->record_size||first>=used)return -1;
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
    long long an=ntfs_read_attr_stream(v,rec,used,0xA0,"$I30",0,0,0,alloc_size);
    long long bn=ntfs_read_attr_stream(v,rec,used,0xB0,"$I30",0,0,0,bitmap_size);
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
    uint32_t q=64;if(bytes>block_size-q-16)return -1;if(bytes)memcpy(ntfs_ix_block+q,entries,bytes);q+=bytes;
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


#define NTFS_IX_INITIAL_BLOCKS 8
static int ix_create_initial_allocation(ntfs_volume_t*v,uint64_t dir,uint32_t block_size){
    if(!v||v->dirty||block_size!=v->cluster_size||block_size<512)return -1;
    uint64_t clusters[NTFS_IX_INITIAL_BLOCKS],total=v->total_sectors/(v->cluster_size/v->sector_size);uint32_t got=0;
    for(uint64_t c=16;c<total&&got<NTFS_IX_INITIAL_BLOCKS;c++){
        if(ntfs_cluster_is_metadata(v,c))continue;
        int used=ntfs_cluster_allocated(v,c);if(used<0){for(uint32_t j=0;j<got;j++)ntfs_bitmap_update(v,clusters[j],0);return -1;}if(used)continue;
        if(ntfs_bitmap_update(v,c,1)){for(uint32_t j=0;j<got;j++)ntfs_bitmap_update(v,clusters[j],0);return -1;}clusters[got++]=c;
    }
    if(got!=NTFS_IX_INITIAL_BLOCKS){for(uint32_t i=0;i<got;i++)ntfs_bitmap_update(v,clusters[i],0);return -1;}
    uint8_t mp[256];uint32_t ml=0;int64_t previous=0;
    for(uint32_t i=0;i<got;){
        uint32_t run=1;while(i+run<got&&clusters[i+run]==clusters[i]+run)run++;
        if(clusters[i]>INT64_MAX){for(uint32_t j=0;j<got;j++)ntfs_bitmap_update(v,clusters[j],0);return -1;}
        int64_t delta=(int64_t)clusters[i]-previous;mp[ml++]=0x11;mp[ml++]=(uint8_t)run;for(uint32_t b=0;b<8;b++)mp[ml++]=(uint8_t)((uint64_t)delta>>(8*b));previous=(int64_t)clusters[i];i+=run;
    }
    mp[ml++]=0;
    uint8_t alloc[512],bitmap[64];memset(alloc,0,sizeof alloc);memset(bitmap,0,sizeof bitmap);
    uint32_t alen=ix_align8(72+ml);if(alen>sizeof alloc){for(uint32_t i=0;i<got;i++)ntfs_bitmap_update(v,clusters[i],0);return -1;}
    ix_put32(alloc,0xA0);ix_put32(alloc+4,alen);alloc[8]=1;alloc[9]=4;ix_put16(alloc+10,64);ix_put64(alloc+16,0);ix_put64(alloc+24,got-1);ix_put16(alloc+32,72);
    ix_put64(alloc+40,(uint64_t)got*v->cluster_size);ix_put64(alloc+48,(uint64_t)got*block_size);ix_put64(alloc+56,(uint64_t)got*block_size);
    ix_put16(alloc+64,0x24);ix_put16(alloc+66,0x49);ix_put16(alloc+68,0x33);ix_put16(alloc+70,0x30);memcpy(alloc+72,mp,ml);
    ix_put32(bitmap,0xB0);ix_put32(bitmap+4,40);bitmap[9]=4;ix_put16(bitmap+10,24);ix_put32(bitmap+16,1);ix_put16(bitmap+20,32);ix_put16(bitmap+24,0x24);ix_put16(bitmap+26,0x49);ix_put16(bitmap+28,0x33);ix_put16(bitmap+30,0x30);bitmap[32]=0;
    uint32_t used=le32(ntfs_ix_rec+24),allocated=le32(ntfs_ix_rec+28);if(used<4||used>allocated){for(uint32_t i=0;i<got;i++)ntfs_bitmap_update(v,clusters[i],0);return -1;}
    uint16_t next_id=0;for(uint32_t p=le32(ntfs_ix_rec+20);p+8<=used;){uint32_t t=le32(ntfs_ix_rec+p),l=le32(ntfs_ix_rec+p+4);if(t==0xFFFFFFFFu)break;if(l<24||p+l>used){for(uint32_t i=0;i<got;i++)ntfs_bitmap_update(v,clusters[i],0);return -1;}uint16_t id=le16(ntfs_ix_rec+p+14);if(id>=next_id){if(id==0xFFFFu){for(uint32_t i=0;i<got;i++)ntfs_bitmap_update(v,clusters[i],0);return -1;}next_id=id+1;}p+=l;}
    if(next_id==0xFFFFu){for(uint32_t i=0;i<got;i++)ntfs_bitmap_update(v,clusters[i],0);return -1;}
    ix_put16(alloc+14,next_id);ix_put16(bitmap+14,(uint16_t)(next_id+1));
    uint32_t insert=used-4,extra=alen+40;if(extra>allocated-used){for(uint32_t i=0;i<got;i++)ntfs_bitmap_update(v,clusters[i],0);return -1;}
    memmove(ntfs_ix_rec+insert+extra,ntfs_ix_rec+insert,used-insert);memcpy(ntfs_ix_rec+insert,alloc,alen);memcpy(ntfs_ix_rec+insert+alen,bitmap,40);ix_put32(ntfs_ix_rec+24,used+extra);
    return ntfs_write_mft_record(v,dir&0x0000FFFFFFFFFFFFULL,ntfs_ix_rec);
}
static int ix_apply_mutation(uint64_t child,const uint8_t*key,uint32_t keylen,int remove){
    uint32_t found=UINT32_MAX;
    for(uint32_t i=0;i<ntfs_ix_count;i++)if(le64(ntfs_ix_entries[i].bytes)==child&&ntfs_ix_entries[i].keylen==keylen&&!memcmp(ntfs_ix_entries[i].bytes+16,key,keylen)){found=i;break;}
    if(remove){if(found==UINT32_MAX)return -1;for(uint32_t i=found+1;i<ntfs_ix_count;i++)ntfs_ix_entries[i-1]=ntfs_ix_entries[i];ntfs_ix_count--;return 0;}
    if(found!=UINT32_MAX)return -1;
    for(uint32_t i=0;i<ntfs_ix_count;i++)if(ix_same_filename(ntfs_ix_entries[i].bytes+16,key))return -1;
    uint8_t ent[NTFS_IX_ENTRY_MAX];uint32_t el=ix_align8(16+keylen);memset(ent,0,sizeof ent);ix_put64(ent,child);ix_put16(ent+8,(uint16_t)el);ix_put16(ent+10,(uint16_t)keylen);memcpy(ent+16,key,keylen);
    return ix_add_raw(ent,(uint16_t)el,(uint16_t)keylen);
}
static int ix_mutate(ntfs_volume_t*v,uint64_t dir,uint64_t child,int remove){
    if(v->dirty||v->record_size>sizeof ntfs_ix_rec)return -1;
    if((dir&0x0000FFFFFFFFFFFFULL)==5&&!(dir>>48)){if(read_mft_record(v,5,ntfs_ix_rec))return -1;dir=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;}
    if(read_checked_mft_reference(v,dir,ntfs_ix_rec)||read_checked_mft_reference(v,child,ntfs_ix_childrec))return -1;
    if(!(le16(ntfs_ix_rec+22)&2))return -1;
    uint32_t ra=0,rv=0,rvl=0,bs=0;uint64_t as=0,bms=0;
    if(ix_load(v,dir,ntfs_ix_rec,&ra,&rv,&rvl,&bs,&as,&bms)||ix_load_upcase(v))return -1;
    uint32_t used=le32(ntfs_ix_childrec+24),first=le32(ntfs_ix_childrec+20);if(first<48||used>v->record_size)return -1;
    uint8_t key[NTFS_IX_KEY_MAX];uint32_t keylen=0;int have=0;
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(ntfs_ix_childrec+p),al=le32(ntfs_ix_childrec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x30&&ntfs_ix_childrec[p+8]==0){uint32_t vl=le32(ntfs_ix_childrec+p+16);uint16_t vo=le16(ntfs_ix_childrec+p+20);if(vo>al||vl>al-vo)return -1;const uint8_t*k=ntfs_ix_childrec+p+vo;if(vl<66||vl>sizeof key||!k[64]||66u+(uint32_t)k[64]*2u>vl)continue;if((le64(k)&0x0000FFFFFFFFFFFFULL)==(dir&0x0000FFFFFFFFFFFFULL)){memcpy(key,k,vl);keylen=vl;have=1;break;}}
        p+=al;
    }
    if(!have||ix_apply_mutation(child,key,keylen,remove))return -1;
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
        if(ix_load(v,dir,ntfs_ix_rec,&ra,&rv,&rvl,&bs,&as,&bms)||!as||!bms||ix_apply_mutation(child,key,keylen,remove))return -1;
        ix_sort_entries();root_cap=le32(ntfs_ix_rec+28)-le32(ntfs_ix_rec+24)+le32(ntfs_ix_rec+ra+4)-64;
    }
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
    if(ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;
    if(read_checked_mft_reference(v,dir,ntfs_ix_rec))return -1;
    if(ix_replace_root(v,dir,ntfs_ix_rec,ra,rv,rvl,ntfs_ix_rootentries,rb,1,cur[node_count-1].vcn))return -1;
    for(uint32_t i=0;i<ntfs_ix_old_count;i++)ntfs_ix_new_bitmap[ntfs_ix_old_slots[i]>>3]&=(uint8_t)~(1u<<(ntfs_ix_old_slots[i]&7));
    if(ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;
    return 0;
}

int NtfsInsertDirectoryEntryRef(uint64_t directory_reference,uint64_t child_reference){
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));int r=ix_mutate(v,directory_reference,child_reference,0);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
}
int NtfsDeleteDirectoryEntryRef(uint64_t directory_reference,uint64_t child_reference){
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));int r=ix_mutate(v,directory_reference,child_reference,1);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
}

int NtfsInsertDirectoryEntry(const char*directory,const char*child){
    if(!directory||!child)return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));uint64_t d=0,c=0;int r=ntfs_find_path(v,directory,&d)||ntfs_find_path(v,child,&c)?-1:ix_mutate(v,d,c,0);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
}
int NtfsDeleteDirectoryEntry(const char*directory,const char*child){
    if(!directory||!child)return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));uint64_t d=0,c=0;int r=ntfs_find_path(v,directory,&d)||ntfs_find_path(v,child,&c)?-1:ix_mutate(v,d,c,1);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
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
);ix_put16(alloc+66,'I');ix_put16(alloc+68,'3');ix_put16(alloc+70,'0');memcpy(alloc+72,mp,ml);
    ix_put32(bitmap,0xB0);ix_put32(bitmap+4,40);bitmap[9]=4;ix_put16(bitmap+10,24);ix_put32(bitmap+16,1);ix_put16(bitmap+20,32);ix_put16(bitmap+24,'
    if(v->dirty||v->record_size>sizeof ntfs_ix_rec)return -1;
    if((dir&0x0000FFFFFFFFFFFFULL)==5&&!(dir>>48)){if(read_mft_record(v,5,ntfs_ix_rec))return -1;dir=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;}
    if(read_checked_mft_reference(v,dir,ntfs_ix_rec)||read_checked_mft_reference(v,child,ntfs_ix_childrec))return -1;
    if(!(le16(ntfs_ix_rec+22)&2))return -1;
    uint32_t ra=0,rv=0,rvl=0,bs=0;uint64_t as=0,bms=0;
    if(ix_load(v,dir,ntfs_ix_rec,&ra,&rv,&rvl,&bs,&as,&bms))return -1;
    if(ix_load_upcase(v))return -1;
    uint32_t used=le32(ntfs_ix_childrec+24),first=le32(ntfs_ix_childrec+20);if(first<48||used>v->record_size)return -1;
    uint8_t key[NTFS_IX_KEY_MAX];uint32_t keylen=0;int have=0;
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(ntfs_ix_childrec+p),al=le32(ntfs_ix_childrec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x30&&ntfs_ix_childrec[p+8]==0){uint32_t vl=le32(ntfs_ix_childrec+p+16);uint16_t vo=le16(ntfs_ix_childrec+p+20);if(vo>al||vl>al-vo)return -1;const uint8_t*k=ntfs_ix_childrec+p+vo;if(vl<66||vl>sizeof key||!k[64]||66u+(uint32_t)k[64]*2u>vl)continue;if((le64(k)&0x0000FFFFFFFFFFFFULL)==(dir&0x0000FFFFFFFFFFFFULL)){memcpy(key,k,vl);keylen=vl;have=1;break;}}
        p+=al;
    }
    if(!have)return -1;
    uint32_t found=UINT32_MAX;
    for(uint32_t i=0;i<ntfs_ix_count;i++)if(le64(ntfs_ix_entries[i].bytes)==child&&ntfs_ix_entries[i].keylen==keylen&&!memcmp(ntfs_ix_entries[i].bytes+16,key,keylen)){found=i;break;}
    if(remove){if(found==UINT32_MAX)return -1;for(uint32_t i=found+1;i<ntfs_ix_count;i++)ntfs_ix_entries[i-1]=ntfs_ix_entries[i];ntfs_ix_count--;}
    else{if(found!=UINT32_MAX)return -1;for(uint32_t i=0;i<ntfs_ix_count;i++)if(ix_same_filename(ntfs_ix_entries[i].bytes+16,key))return -1;uint8_t ent[NTFS_IX_ENTRY_MAX];uint32_t el=ix_align8(16+keylen);memset(ent,0,sizeof ent);ix_put64(ent,child);ix_put16(ent+8,(uint16_t)el);ix_put16(ent+10,(uint16_t)keylen);memcpy(ent+16,key,keylen);if(ix_add_raw(ent,(uint16_t)el,(uint16_t)keylen))return -1;}
    ix_sort_entries();
    uint32_t root_cap=le32(ntfs_ix_rec+28)-le32(ntfs_ix_rec+24)+le32(ntfs_ix_rec+ra+4)-64;
    uint32_t rootbytes=0;for(uint32_t i=0;i<ntfs_ix_count;i++){if(rootbytes+ntfs_ix_entries[i].len>sizeof ntfs_ix_rootdata)return -1;memcpy(ntfs_ix_rootdata+rootbytes,ntfs_ix_entries[i].bytes,ntfs_ix_entries[i].len);rootbytes+=ntfs_ix_entries[i].len;}
    int need_tree=rootbytes+16>root_cap;
    for(uint32_t i=1;i<ntfs_ix_count;i++)if(ix_entry_compare(&ntfs_ix_entries[i-1],&ntfs_ix_entries[i])>0)return -1;
    if(!need_tree){
        if(ix_replace_root(v,dir,ntfs_ix_rec,ra,rv,rvl,ntfs_ix_rootdata,rootbytes,0,0))return -1;
        /* The root now contains every key. Old allocation blocks are unreachable. */
        if(as&&bms){for(uint32_t i=0;i<ntfs_ix_old_count;i++)ntfs_ix_new_bitmap[ntfs_ix_old_slots[i]>>3]&=(uint8_t)~(1u<<(ntfs_ix_old_slots[i]&7));if(memcmp(ntfs_ix_bitmap,ntfs_ix_new_bitmap,(size_t)bms)&&ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;}
        return 0;
    }
    if(!as||!bms||!bs)return -1;
    /* Copy-on-write: old blocks stay allocated until the root switch succeeds. */
    uint32_t node_count=0,at=0;
    while(at<ntfs_ix_count){uint32_t bytes=0,start=at;while(at<ntfs_ix_count&&bytes+ntfs_ix_entries[at].len<=bs-80){bytes+=ntfs_ix_entries[at].len;at++;}if((at-start<2&&at!=ntfs_ix_count)||node_count>=NTFS_IX_MAX_BLOCKS)return -1;ntfs_ix_leaf_first[node_count]=(uint16_t)start;ntfs_ix_leaf_count[node_count]=(uint16_t)(at-start);node_count++;}
    uint32_t leafpos=0;for(uint32_t i=0;i<node_count;i++){if(ntfs_ix_leaf_first[i]!=leafpos)return -1;if(ix_write_leaf(v,dir,bs,as,bms,ntfs_ix_leaf_first[i],ntfs_ix_leaf_count[i],&ntfs_ix_nodes_a[i]))return -1;leafpos+=ntfs_ix_leaf_count[i];}if(leafpos!=ntfs_ix_count)return -1;
    ntfs_ix_node_t*cur=ntfs_ix_nodes_a,*next=ntfs_ix_nodes_b;
    while(node_count>1){
        uint32_t try_root=ix_make_internal_entries(cur,node_count,ntfs_ix_rootentries,root_cap>24?root_cap-24:0);
        if(try_root&&try_root+24<=root_cap)break;
        uint32_t nn=0,pos=0;
        while(pos<node_count){uint32_t cnt=ix_group_size(node_count,pos);if(cnt<2||nn>=NTFS_IX_MAX_BLOCKS||ix_write_parent(v,dir,bs,as,bms,cur+pos,cnt,&next[nn]))return -1;nn++;pos+=cnt;}
        ntfs_ix_node_t*tmp=cur;cur=next;next=tmp;node_count=nn;
    }
    uint32_t rb=node_count>1?ix_make_internal_entries(cur,node_count,ntfs_ix_rootentries,root_cap>24?root_cap-24:0):0;if(node_count>1&&!rb)return -1;
    /* Reserve new blocks in $I30:$BITMAP before publishing their references. */
    if(ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;
    if(read_checked_mft_reference(v,dir,ntfs_ix_rec))return -1;
    if(ix_replace_root(v,dir,ntfs_ix_rec,ra,rv,rvl,ntfs_ix_rootentries,rb,1,cur[node_count-1].vcn))return -1;
    /* Reclaim old blocks only after the new root is durable. */
    for(uint32_t i=0;i<ntfs_ix_old_count;i++)ntfs_ix_new_bitmap[ntfs_ix_old_slots[i]>>3]&=(uint8_t)~(1u<<(ntfs_ix_old_slots[i]&7));
    if(ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;
    return 0;
}

int NtfsInsertDirectoryEntryRef(uint64_t directory_reference,uint64_t child_reference){
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));int r=ix_mutate(v,directory_reference,child_reference,0);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
}
int NtfsDeleteDirectoryEntryRef(uint64_t directory_reference,uint64_t child_reference){
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));int r=ix_mutate(v,directory_reference,child_reference,1);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
}

int NtfsInsertDirectoryEntry(const char*directory,const char*child){
    if(!directory||!child)return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));uint64_t d=0,c=0;int r=ntfs_find_path(v,directory,&d)||ntfs_find_path(v,child,&c)?-1:ix_mutate(v,d,c,0);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
}
int NtfsDeleteDirectoryEntry(const char*directory,const char*child){
    if(!directory||!child)return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));uint64_t d=0,c=0;int r=ntfs_find_path(v,directory,&d)||ntfs_find_path(v,child,&c)?-1:ix_mutate(v,d,c,1);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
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
);ix_put16(bitmap+26,'I');ix_put16(bitmap+28,'3');ix_put16(bitmap+30,'0');bitmap[32]=0;
    uint32_t used=le32(ntfs_ix_rec+24),allocated=le32(ntfs_ix_rec+28);if(used<4||used>allocated){for(uint32_t i=0;i<got;i++)ntfs_bitmap_update(v,clusters[i],0);return -1;}
    uint16_t next_id=0;for(uint32_t p=le32(ntfs_ix_rec+20);p+8<=used;){uint32_t t=le32(ntfs_ix_rec+p),l=le32(ntfs_ix_rec+p+4);if(t==0xFFFFFFFFu)break;if(l<24||p+l>used)return -1;uint16_t id=le16(ntfs_ix_rec+p+14);if(id>=next_id){if(id==0xFFFFu)return -1;next_id=id+1;}p+=l;}
    if(next_id==0xFFFFu){for(uint32_t i=0;i<got;i++)ntfs_bitmap_update(v,clusters[i],0);return -1;}
    ix_put16(alloc+14,next_id);ix_put16(bitmap+14,(uint16_t)(next_id+1));
    uint32_t insert=used-4,extra=alen+40;if(extra>allocated-used){for(uint32_t i=0;i<got;i++)ntfs_bitmap_update(v,clusters[i],0);return -1;}
    memmove(ntfs_ix_rec+insert+extra,ntfs_ix_rec+insert,used-insert);memcpy(ntfs_ix_rec+insert,alloc,alen);memcpy(ntfs_ix_rec+insert+alen,bitmap,40);ix_put32(ntfs_ix_rec+24,used+extra);
    return ntfs_write_mft_record(v,dir&0x0000FFFFFFFFFFFFULL,ntfs_ix_rec);
}

static int ix_mutate(ntfs_volume_t*v,uint64_t dir,uint64_t child,int remove){
    if(v->dirty||v->record_size>sizeof ntfs_ix_rec)return -1;
    if((dir&0x0000FFFFFFFFFFFFULL)==5&&!(dir>>48)){if(read_mft_record(v,5,ntfs_ix_rec))return -1;dir=((uint64_t)le16(ntfs_ix_rec+16)<<48)|5ULL;}
    if(read_checked_mft_reference(v,dir,ntfs_ix_rec)||read_checked_mft_reference(v,child,ntfs_ix_childrec))return -1;
    if(!(le16(ntfs_ix_rec+22)&2))return -1;
    uint32_t ra=0,rv=0,rvl=0,bs=0;uint64_t as=0,bms=0;
    if(ix_load(v,dir,ntfs_ix_rec,&ra,&rv,&rvl,&bs,&as,&bms))return -1;
    if(ix_load_upcase(v))return -1;
    uint32_t used=le32(ntfs_ix_childrec+24),first=le32(ntfs_ix_childrec+20);if(first<48||used>v->record_size)return -1;
    uint8_t key[NTFS_IX_KEY_MAX];uint32_t keylen=0;int have=0;
    for(uint32_t p=first;p+24<=used;){uint32_t t=le32(ntfs_ix_childrec+p),al=le32(ntfs_ix_childrec+p+4);if(t==0xFFFFFFFFu)break;if(al<24||p+al>used)return -1;
        if(t==0x30&&ntfs_ix_childrec[p+8]==0){uint32_t vl=le32(ntfs_ix_childrec+p+16);uint16_t vo=le16(ntfs_ix_childrec+p+20);if(vo>al||vl>al-vo)return -1;const uint8_t*k=ntfs_ix_childrec+p+vo;if(vl<66||vl>sizeof key||!k[64]||66u+(uint32_t)k[64]*2u>vl)continue;if((le64(k)&0x0000FFFFFFFFFFFFULL)==(dir&0x0000FFFFFFFFFFFFULL)){memcpy(key,k,vl);keylen=vl;have=1;break;}}
        p+=al;
    }
    if(!have)return -1;
    uint32_t found=UINT32_MAX;
    for(uint32_t i=0;i<ntfs_ix_count;i++)if(le64(ntfs_ix_entries[i].bytes)==child&&ntfs_ix_entries[i].keylen==keylen&&!memcmp(ntfs_ix_entries[i].bytes+16,key,keylen)){found=i;break;}
    if(remove){if(found==UINT32_MAX)return -1;for(uint32_t i=found+1;i<ntfs_ix_count;i++)ntfs_ix_entries[i-1]=ntfs_ix_entries[i];ntfs_ix_count--;}
    else{if(found!=UINT32_MAX)return -1;for(uint32_t i=0;i<ntfs_ix_count;i++)if(ix_same_filename(ntfs_ix_entries[i].bytes+16,key))return -1;uint8_t ent[NTFS_IX_ENTRY_MAX];uint32_t el=ix_align8(16+keylen);memset(ent,0,sizeof ent);ix_put64(ent,child);ix_put16(ent+8,(uint16_t)el);ix_put16(ent+10,(uint16_t)keylen);memcpy(ent+16,key,keylen);if(ix_add_raw(ent,(uint16_t)el,(uint16_t)keylen))return -1;}
    ix_sort_entries();
    uint32_t root_cap=le32(ntfs_ix_rec+28)-le32(ntfs_ix_rec+24)+le32(ntfs_ix_rec+ra+4)-64;
    uint32_t rootbytes=0;for(uint32_t i=0;i<ntfs_ix_count;i++){if(rootbytes+ntfs_ix_entries[i].len>sizeof ntfs_ix_rootdata)return -1;memcpy(ntfs_ix_rootdata+rootbytes,ntfs_ix_entries[i].bytes,ntfs_ix_entries[i].len);rootbytes+=ntfs_ix_entries[i].len;}
    int need_tree=rootbytes+16>root_cap;
    for(uint32_t i=1;i<ntfs_ix_count;i++)if(ix_entry_compare(&ntfs_ix_entries[i-1],&ntfs_ix_entries[i])>0)return -1;
    if(!need_tree){
        if(ix_replace_root(v,dir,ntfs_ix_rec,ra,rv,rvl,ntfs_ix_rootdata,rootbytes,0,0))return -1;
        /* The root now contains every key. Old allocation blocks are unreachable. */
        if(as&&bms){for(uint32_t i=0;i<ntfs_ix_old_count;i++)ntfs_ix_new_bitmap[ntfs_ix_old_slots[i]>>3]&=(uint8_t)~(1u<<(ntfs_ix_old_slots[i]&7));if(memcmp(ntfs_ix_bitmap,ntfs_ix_new_bitmap,(size_t)bms)&&ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;}
        return 0;
    }
    if(!as||!bms||!bs)return -1;
    /* Copy-on-write: old blocks stay allocated until the root switch succeeds. */
    uint32_t node_count=0,at=0;
    while(at<ntfs_ix_count){uint32_t bytes=0,start=at;while(at<ntfs_ix_count&&bytes+ntfs_ix_entries[at].len<=bs-80){bytes+=ntfs_ix_entries[at].len;at++;}if((at-start<2&&at!=ntfs_ix_count)||node_count>=NTFS_IX_MAX_BLOCKS)return -1;ntfs_ix_leaf_first[node_count]=(uint16_t)start;ntfs_ix_leaf_count[node_count]=(uint16_t)(at-start);node_count++;}
    uint32_t leafpos=0;for(uint32_t i=0;i<node_count;i++){if(ntfs_ix_leaf_first[i]!=leafpos)return -1;if(ix_write_leaf(v,dir,bs,as,bms,ntfs_ix_leaf_first[i],ntfs_ix_leaf_count[i],&ntfs_ix_nodes_a[i]))return -1;leafpos+=ntfs_ix_leaf_count[i];}if(leafpos!=ntfs_ix_count)return -1;
    ntfs_ix_node_t*cur=ntfs_ix_nodes_a,*next=ntfs_ix_nodes_b;
    while(node_count>1){
        uint32_t try_root=ix_make_internal_entries(cur,node_count,ntfs_ix_rootentries,root_cap>24?root_cap-24:0);
        if(try_root&&try_root+24<=root_cap)break;
        uint32_t nn=0,pos=0;
        while(pos<node_count){uint32_t cnt=ix_group_size(node_count,pos);if(cnt<2||nn>=NTFS_IX_MAX_BLOCKS||ix_write_parent(v,dir,bs,as,bms,cur+pos,cnt,&next[nn]))return -1;nn++;pos+=cnt;}
        ntfs_ix_node_t*tmp=cur;cur=next;next=tmp;node_count=nn;
    }
    uint32_t rb=node_count>1?ix_make_internal_entries(cur,node_count,ntfs_ix_rootentries,root_cap>24?root_cap-24:0):0;if(node_count>1&&!rb)return -1;
    /* Reserve new blocks in $I30:$BITMAP before publishing their references. */
    if(ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;
    if(read_checked_mft_reference(v,dir,ntfs_ix_rec))return -1;
    if(ix_replace_root(v,dir,ntfs_ix_rec,ra,rv,rvl,ntfs_ix_rootentries,rb,1,cur[node_count-1].vcn))return -1;
    /* Reclaim old blocks only after the new root is durable. */
    for(uint32_t i=0;i<ntfs_ix_old_count;i++)ntfs_ix_new_bitmap[ntfs_ix_old_slots[i]>>3]&=(uint8_t)~(1u<<(ntfs_ix_old_slots[i]&7));
    if(ntfs_write_attr_stream(v,dir,0xB0,"$I30",0,ntfs_ix_new_bitmap,bms)!=(long long)bms)return -1;
    return 0;
}

int NtfsInsertDirectoryEntryRef(uint64_t directory_reference,uint64_t child_reference){
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));int r=ix_mutate(v,directory_reference,child_reference,0);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
}
int NtfsDeleteDirectoryEntryRef(uint64_t directory_reference,uint64_t child_reference){
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));int r=ix_mutate(v,directory_reference,child_reference,1);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
}

int NtfsInsertDirectoryEntry(const char*directory,const char*child){
    if(!directory||!child)return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));uint64_t d=0,c=0;int r=ntfs_find_path(v,directory,&d)||ntfs_find_path(v,child,&c)?-1:ix_mutate(v,d,c,0);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
}
int NtfsDeleteDirectoryEntry(const char*directory,const char*child){
    if(!directory||!child)return -1;
    for(uint32_t i=0;i<NTFS_MAX_VOLUMES;i++)if(volumes[i].valid&&volumes[i].root_valid&&!volumes[i].dirty){ntfs_volume_t*v=&volumes[i];ntfs_volume_lock(v);uint32_t expected;do{expected=0;}while(!__atomic_compare_exchange_n(&ntfs_ix_workspace_lock,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED));uint64_t d=0,c=0;int r=ntfs_find_path(v,directory,&d)||ntfs_find_path(v,child,&c)?-1:ix_mutate(v,d,c,1);__atomic_store_n(&ntfs_ix_workspace_lock,0,__ATOMIC_RELEASE);ntfs_volume_unlock(v);if(!r)return 0;}return -1;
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
