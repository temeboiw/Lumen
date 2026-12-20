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
    int valid, mft_valid, root_valid;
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
    memset(out,0,sizeof(*out));out->device_id=id;out->first_lba=start;out->last_lba=start+length-1;out->total_sectors=total;out->mft_lcn=mft;out->mftmirr_lcn=mirror;out->sector_size=bps;out->cluster_size=bps*spc;int8_t cr=(int8_t)b[64];if(cr==0||cr<-31)return -1;out->record_size=cr>0?(uint32_t)cr*out->cluster_size:(uint32_t)(1u<<(-cr));if(out->record_size<512||out->record_size>65536||out->record_size%bps)return -1;out->valid=1;return 0;
}
static uint64_t run_vcn_lcn(const uint8_t*r,uint16_t n,uint64_t wanted){
    uint16_t p=0;uint64_t vcn=0;int64_t lcn=0;
    while(p<n&&r[p]){uint8_t h=r[p++],a=h&15,b=h>>4;if(!a||a>8||b>8||p+a+b>n)return UINT64_MAX;
        uint64_t len=0,delta=0;for(uint8_t i=0;i<a;i++)len|=(uint64_t)r[p+i]<<(8*i);p+=a;
        if(b){for(uint8_t i=0;i<b;i++)delta|=(uint64_t)r[p+i]<<(8*i);if(b<8&&(r[p+b-1]&0x80))delta|=(~0ULL)<<(8*b);lcn+=(int64_t)delta;}p+=b;
        if(wanted>=vcn&&wanted-vcn<len)return b?(uint64_t)lcn+(wanted-vcn):UINT64_MAX;vcn+=len;
    }return UINT64_MAX;
}
static int read_mft_record(ntfs_volume_t*v,uint64_t index,uint8_t*out){
    if(!v->mft_valid||!v->mft_runs_len||index>UINT64_MAX/v->record_size)return -1;
    uint64_t pos=index*(uint64_t)v->record_size;uint32_t done=0;
    while(done<v->record_size){
        uint64_t vcn=pos/v->cluster_size,off=pos%v->cluster_size;
        uint64_t lcn=run_vcn_lcn(v->mft_runs,v->mft_runs_len,vcn);if(lcn==UINT64_MAX)return -1;
        uint32_t bytes=v->cluster_size-(uint32_t)off;if(bytes>v->record_size-done)bytes=v->record_size-done;
        if((off%v->sector_size)||(bytes%v->sector_size))return -1;
        uint64_t lba=v->first_lba+lcn*(v->cluster_size/v->sector_size)+off/v->sector_size;
        if(IoReadBlocks(v->device_id,lba,bytes/v->sector_size,out+done))return -1;
        done+=bytes;pos+=bytes;
    }
    uint32_t sectors=v->record_size/v->sector_size;if(!sectors||sectors>16||memcmp(out,"FILE",4))return -1;
    uint16_t usa=le16(out+4),count=le16(out+6);if(count!=sectors+1||usa<8||usa+(uint32_t)count*2>v->record_size)return -1;
    uint16_t seq=le16(out+usa);
    for(uint32_t i=0;i<sectors;i++){uint8_t*tail=out+(i+1)*v->sector_size-2;if(le16(tail)!=seq)return -1;memcpy(tail,out+usa+2*(i+1),2);}
    return 0;
}
static int parse_mft(ntfs_volume_t*v){
    uint8_t rec[65536];if(v->record_size>sizeof rec||read_mft_record(v,0,rec))return -1;
    uint32_t first=le32(rec+20),used=le32(rec+24);if(first<48||used>v->record_size||first>=used)return -1;
    uint32_t p=first;while(p+8<=used){uint32_t type=le32(rec+p);if(type==0xFFFFFFFFu)break;uint32_t len=le32(rec+p+4);if(len<24||p+len>used)return -1;
        if(type==0x80&&rec[p+8]){uint16_t ro=le16(rec+p+32);if(ro>=len||len-ro>256)return -1;uint32_t rl=0;while(rl<len-ro&&rl<256&&rec[p+ro+rl])rl++;if(rl>=len-ro||rl>=256)return -1;rl++;memcpy(v->mft_runs,rec+p+ro,rl);v->mft_runs_len=(uint16_t)rl;v->mft_valid=1;break;}p+=len;}
    if(!v->mft_valid)return -1;
    if(read_mft_record(v,5,rec))return -1;
    if(le32(rec+20)>=48&&le32(rec+24)<=v->record_size&&(le16(rec+22)&2))v->root_valid=1;
    return v->root_valid?0:-1;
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
        int mft_status=parse_mft(&volumes[slot]);
        DbgPrint("ntfs: disk %d partition LBA %llu: MFT %s, root directory %s\n",id,(unsigned long long)first,mft_status?"FAILED":"ready",volumes[slot].root_valid?"validated":"unavailable");
        found++;
    }
    return found;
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
