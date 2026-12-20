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
    uint32_t sector_size, cluster_size;
    int valid;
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
    memset(out,0,sizeof(*out));out->device_id=id;out->first_lba=start;out->last_lba=start+length-1;out->total_sectors=total;out->mft_lcn=mft;out->mftmirr_lcn=mirror;out->sector_size=bps;out->cluster_size=bps*spc;out->valid=1;return 0;
}
static int scan_gpt(int id,const IO_BLOCK_DEVICE_INFO*info){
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
        volumes[found++]=v;
        DbgPrint("ntfs: validated volume on disk %d, partition LBA %llu-%llu, %llu sectors, cluster %u bytes\n",id,(unsigned long long)first,(unsigned long long)last,(unsigned long long)v.total_sectors,v.cluster_size);
    }
    return found;
}
int NtfsInitializeVolumes(void){
    memset(volumes,0,sizeof(volumes));int total=0;
    for(int id=1;id<=16&&total<NTFS_MAX_VOLUMES;id++){
        IO_BLOCK_DEVICE_INFO info;if(IoGetBlockDeviceInfo(id,&info))continue;
        if(info.SectorSize!=512&&info.SectorSize!=4096)continue;
        total+=scan_gpt(id,&info);
    }
    if(!total)DbgPrint("ntfs: no valid GPT NTFS data volume found\n");
    else DbgPrint("ntfs: %d NTFS volume(s) validated; file-system read/write mounting is not enabled yet\n",total);
    return total;
}
