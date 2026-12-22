/* Read-only NTFS support for the UEFI boot manager: GPT, MFT, runlists,
 * resident/nonresident streams, and $I30 directory-index path traversal. */
#include "efi.h"
#include "ntfs_ro.h"

#define NTFS_MAX_SECTOR 4096u
#define GPT_ENTRY_SIZE 128u
#define GPT_MAX_ENTRIES 128u

static EFI_GUID g_block_io = {0x964e5b21,0x6459,0x11d2,{0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
static const uint8_t g_basic_data[16] = {0xA2,0xA0,0xD0,0xEB,0xE5,0xB9,0x33,0x44,0x87,0xC0,0x68,0xB6,0xB7,0x26,0x99,0xC7};



static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32); }
static int bytes_equal(const uint8_t *a, const uint8_t *b, uint32_t n) { for (uint32_t i=0;i<n;i++) if (a[i]!=b[i]) return 0; return 1; }
static uint32_t gpt_crc32(const uint8_t*p,uint32_t n){uint32_t c=0xFFFFFFFFu;while(n--){c^=*p++;for(uint32_t i=0;i<8;i++)c=(c>>1)^((0u-(c&1u))&0xEDB88320u);}return ~c;}


static EFI_HANDLE parent_disk_handle(EFI_BOOT_SERVICES *bs, EFI_HANDLE image) {
    static EFI_GUID loaded_guid = {0x5B1B31A1,0x9562,0x11D2,{0x8E,0x3F,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
    static EFI_GUID path_guid = {0x09576E91,0x6D3F,0x11D2,{0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
    EFI_LOADED_IMAGE_PROTOCOL *loaded = 0;
    EFI_DEVICE_PATH_NODE *dp = 0;
    if (bs->HandleProtocol(image, &loaded_guid, (void **)&loaded) != EFI_SUCCESS || !loaded) return 0;
    if (!loaded->DeviceHandle) return 0;
    if (bs->HandleProtocol(loaded->DeviceHandle, &path_guid, (void **)&dp) != EFI_SUCCESS || !dp) return 0;
    uint32_t pos = 0, parent_bytes = 0xFFFFFFFFu;
    while (pos + 4 <= 4096) {
        uint8_t *n = (uint8_t *)dp + pos;
        uint32_t len = (uint32_t)n[2] | ((uint32_t)n[3] << 8);
        if (len < 4 || pos + len > 4096) break;
        if (n[0] == 4 && n[1] == 1) { parent_bytes = pos; break; }
        if (n[0] == 0x7F) break;
        pos += len;
    }
    if (parent_bytes == 0xFFFFFFFFu || !parent_bytes) return 0;

    /* Ask UEFI to resolve the device-path prefix before the HD() node.
     * This is the standard way to obtain the whole-disk handle from an ESP
     * partition handle; firmware need not expose the parent in a handle scan. */
    uint8_t parent_path[4096];
    for (uint32_t i = 0; i < parent_bytes; i++) parent_path[i] = ((uint8_t *)dp)[i];
    parent_path[parent_bytes + 0] = 0x7F;
    parent_path[parent_bytes + 1] = 0xFF;
    parent_path[parent_bytes + 2] = 4;
    parent_path[parent_bytes + 3] = 0;
    void *remaining = parent_path;
    EFI_HANDLE located = 0;
    if (bs->LocateDevicePath &&
        bs->LocateDevicePath(&g_block_io, &remaining, &located) == EFI_SUCCESS && located) {
        EFI_BLOCK_IO *parent_io = 0;
        if (bs->HandleProtocol(located, &g_block_io, (void **)&parent_io) == EFI_SUCCESS &&
            parent_io && parent_io->Media && parent_io->Media->MediaPresent &&
            !parent_io->Media->LogicalPartition)
            return located;
    }
    EFI_HANDLE *paths = 0;
    UINTN count = 0;
    if (bs->LocateHandleBuffer(EFI_LOCATE_BY_PROTOCOL, &path_guid, 0, &count, &paths) != EFI_SUCCESS || !paths) return 0;
    EFI_HANDLE result = 0;
    for (UINTN i = 0; i < count && !result; i++) {
        EFI_DEVICE_PATH_NODE *candidate = 0;
        EFI_BLOCK_IO *io = 0;
        if (bs->HandleProtocol(paths[i], &path_guid, (void **)&candidate) != EFI_SUCCESS || !candidate) continue;
        uint32_t q = 0;
        while (q + 4 <= 4096) {
            uint8_t *n = (uint8_t *)candidate + q;
            uint32_t len = (uint32_t)n[2] | ((uint32_t)n[3] << 8);
            if (len < 4 || q + len > 4096) break;
            if (n[0] == 0x7F) break;
            q += len;
        }
        if (q != parent_bytes || ((uint8_t *)candidate)[q] != 0x7F || ((uint8_t *)candidate)[q+1] != 0xFF) continue;
        uint32_t j = 0;
        for (; j < parent_bytes; j++) if (((uint8_t *)candidate)[j] != ((uint8_t *)dp)[j]) break;
        if (j != parent_bytes) continue;
        if (bs->HandleProtocol(paths[i], &g_block_io, (void **)&io) != EFI_SUCCESS || !io || !io->Media || !io->Media->MediaPresent) continue;
        result = paths[i];
    }
    void (*free_pool)(void *) = (void (*)(void *))bs->FreePool;
    if (free_pool) free_pool(paths);
    return result;
}

static int disk_read(EFI_BLOCK_IO *io, uint64_t lba, uint32_t count, void *buffer) {
    if (!io || !io->Media || !io->Media->MediaPresent || !count || io->Media->BlockSize < 512 || io->Media->BlockSize > NTFS_MAX_SECTOR) return -1;
    if (lba > io->Media->LastBlock || (uint64_t)count - 1 > io->Media->LastBlock - lba) return -1;
    UINTN bytes = (UINTN)count * io->Media->BlockSize;
    return io->ReadBlocks(io, io->Media->MediaId, lba, bytes, buffer) == EFI_SUCCESS ? 0 : -1;
}

static int ntfs_geometry(EFI_BLOCK_IO *io, uint64_t first, uint64_t last, NTFS_RO_VOLUME *out) {
    uint8_t b[NTFS_MAX_SECTOR];
    if (last < first || disk_read(io, first, 1, b)) return -1;
    uint32_t bps = rd16(b + 11), spc = b[13];
    if (!bytes_equal(b + 3, (const uint8_t *)"NTFS    ", 8) || rd16(b + 510) != 0xAA55) return -1;
    if (bps != io->Media->BlockSize || (bps != 512 && bps != 4096) || !spc || (spc & (spc - 1)) || spc > 128) return -1;
    uint64_t sectors = rd64(b + 40), mft = rd64(b + 48), mirror = rd64(b + 56);
    if (!sectors || sectors > last - first + 1 || mft >= sectors || mirror >= sectors) return -1;
    int8_t fr = (int8_t)b[64], ir = (int8_t)b[68];
    if (!fr || fr < -31 || fr > 8 || !ir || ir < -31 || ir > 8) return -1;
    uint32_t cluster = bps * spc;
    uint32_t file_record = fr > 0 ? (uint32_t)fr * cluster : (1u << -fr);
    uint32_t index_record = ir > 0 ? (uint32_t)ir * cluster : (1u << -ir);
    if (file_record < 512 || file_record > 65536 || file_record % bps || index_record < 512 || index_record > 65536 || index_record % bps) return -1;
    out->block_io = io; out->first_lba = first; out->last_lba = last;
    out->bytes_per_sector = bps; out->sectors_per_cluster = spc; out->cluster_size = cluster;
    out->total_sectors = sectors; out->mft_lcn = mft; out->mftmirr_lcn = mirror;
    out->file_record_size = file_record; out->index_record_size = index_record;
    return 0;
}

/* Finds the NTFS system partition from either GPT header. Firmware may expose
 * the disk through a parent handle or only through partition handles. */
static int scan_gpt(EFI_BLOCK_IO *io, uint64_t header_lba, NTFS_RO_VOLUME *out) {
    uint8_t sector[NTFS_MAX_SECTOR], copy[NTFS_MAX_SECTOR];
    uint8_t entries[GPT_MAX_ENTRIES * GPT_ENTRY_SIZE];
    if (!io || !io->Media || !io->Media->MediaPresent ||
        (io->Media->BlockSize != 512 && io->Media->BlockSize != 4096) ||
        disk_read(io, header_lba, 1, sector) ||
        !bytes_equal(sector, (const uint8_t *)"EFI PART", 8)) return 0;
    uint32_t hs=rd32(sector+12), stored=rd32(sector+16);
    uint32_t es=rd32(sector+84), ec=rd32(sector+80);
    uint64_t current=rd64(sector+24), first_use=rd64(sector+40);
    uint64_t last_use=rd64(sector+48), entries_lba=rd64(sector+72);
    if (hs<92 || hs>io->Media->BlockSize || current!=header_lba ||
        first_use>last_use || last_use>io->Media->LastBlock ||
        es!=GPT_ENTRY_SIZE || !ec || ec>GPT_MAX_ENTRIES ||
        entries_lba>io->Media->LastBlock) return 0;
    for (uint32_t i=0;i<hs;i++) copy[i]=sector[i];
    for (uint32_t i=16;i<20;i++) copy[i]=0;
    if (gpt_crc32(copy,hs)!=stored) return 0;
    uint32_t bytes=ec*es, blocks=(bytes+io->Media->BlockSize-1)/io->Media->BlockSize;
    if (!blocks || entries_lba>io->Media->LastBlock ||
        blocks-1>io->Media->LastBlock-entries_lba ||
        disk_read(io,entries_lba,blocks,entries) ||
        gpt_crc32(entries,bytes)!=rd32(sector+88)) return 0;
    for (uint32_t i=0;i<ec;i++) {
        uint8_t *e=entries+i*GPT_ENTRY_SIZE;
        if (!bytes_equal(e,g_basic_data,16)) continue;
        uint64_t first=rd64(e+32),last=rd64(e+40);
        if (!first || last<first || first<first_use || last>last_use ||
            last>io->Media->LastBlock) continue;
        if (!ntfs_geometry(io,first,last,out)) return 1;
    }
    return 0;
}

/* Probe every Block I/O handle, including firmware's partition handles.
 * Primary and backup GPT are both checked; partition handles naturally fail
 * GPT validation and are skipped. */
EFI_STATUS NtfsRoLocate(EFI_BOOT_SERVICES *bs, EFI_HANDLE image, NTFS_RO_VOLUME *out, NTFS_RO_DIAGNOSTICS *diag) {
    if (!bs || !out) return EFI_ERR(2);
    if (diag) { diag->count=0; diag->parent_found=0; }
    EFI_HANDLE *handles=0; UINTN count=0;
    EFI_STATUS st=bs->LocateHandleBuffer(EFI_LOCATE_BY_PROTOCOL,&g_block_io,0,&count,&handles);
    if (st!=EFI_SUCCESS) return st;
    if (!handles || !count) return EFI_ERR(14);
    EFI_HANDLE parent=parent_disk_handle(bs,image);
    if (diag) diag->parent_found=parent?1u:0u;
    int found=0;
    for (UINTN h=0;h<count+(parent?1u:0u)&&!found;h++) {
        EFI_HANDLE candidate=parent&&h==0?parent:(parent?handles[h-1]:handles[h]);
        EFI_BLOCK_IO *io=0;
        if (bs->HandleProtocol(candidate,&g_block_io,(void**)&io)!=EFI_SUCCESS || !io) continue;
        NTFS_RO_DIAG_ENTRY *de=0;
        if (diag && diag->count<32) { de=&diag->entries[diag->count++]; de->media_present=io->Media&&io->Media->MediaPresent?1u:0u; de->logical_partition=io->Media&&io->Media->LogicalPartition?1u:0u; de->block_size=io->Media?io->Media->BlockSize:0; de->last_block=io->Media?io->Media->LastBlock:0; de->primary_gpt=0; de->backup_gpt=0; }
        if (!io->Media || !io->Media->MediaPresent) continue;
        if (scan_gpt(io,1,out)) { if(de)de->primary_gpt=1; out->disk_handle=candidate; found=1; break; }
        if (io->Media->LastBlock>1 && scan_gpt(io,io->Media->LastBlock,out)) { if(de)de->backup_gpt=1; out->disk_handle=candidate; found=1; break; }
    }
    void (*free_pool)(void*)=(void(*)(void*))bs->FreePool;
    if (free_pool) free_pool(handles);
    return found?EFI_SUCCESS:EFI_ERR(14);
}

static int ntfs_read_cluster(NTFS_RO_VOLUME*v,uint64_t lcn,uint32_t off,uint32_t len,uint8_t*out){uint64_t clusters=v->total_sectors/v->sectors_per_cluster;if(lcn>=clusters||off>v->cluster_size||len>v->cluster_size-off)return -1;uint8_t sec[4096];uint32_t done=0;while(done<len){uint64_t pos=(uint64_t)off+done;uint32_t in=pos%v->bytes_per_sector,take=v->bytes_per_sector-in;if(take>len-done)take=len-done;uint64_t lba=v->first_lba+lcn*v->sectors_per_cluster+pos/v->bytes_per_sector;if(disk_read(v->block_io,lba,1,sec))return -1;for(uint32_t i=0;i<take;i++)out[done+i]=sec[in+i];done+=take;}return 0;}
static int ntfs_fixup(NTFS_RO_VOLUME*v,uint8_t*r){uint32_t ns=v->file_record_size/v->bytes_per_sector;uint16_t u=rd16(r+4),c=rd16(r+6);if(!ns||ns>128||c!=ns+1||u<8||(uint32_t)u+c*2>v->file_record_size||rd32(r)!=0x454c4946u)return -1;uint16_t seq=rd16(r+u);for(uint32_t i=0;i<ns;i++){uint8_t*t=r+(i+1)*v->bytes_per_sector-2;if(rd16(t)!=seq)return -1;t[0]=r[u+2+i*2];t[1]=r[u+3+i*2];}uint32_t first=rd16(r+20),used=rd32(r+24),alloc=rd32(r+28);return first>=48&&first<used&&used<=alloc&&alloc<=v->file_record_size?0:-1;}
static int ntfs_map_run(const uint8_t*r,uint16_t n,uint64_t wanted,uint64_t*out){uint32_t p=0;uint64_t vcn=0;int64_t lcn=0;while(p<n&&r[p]){uint8_t h=r[p++],a=h&15,b=h>>4;if(!a||a>8||b>8||p+a+b>n)return -1;uint64_t count=0,raw=0;for(uint32_t i=0;i<a;i++)count|=(uint64_t)r[p+i]<<(i*8);p+=a;if(!count)return -1;if(b){for(uint32_t i=0;i<b;i++)raw|=(uint64_t)r[p+i]<<(i*8);if(b<8&&(r[p+b-1]&0x80))raw|=(~0ULL)<<(b*8);lcn+=(int64_t)raw;}p+=b;if(wanted>=vcn&&wanted-vcn<count){if(!b)return 1;if(lcn<0)return -1;*out=(uint64_t)lcn+wanted-vcn;return 0;}vcn+=count;}return -1;}
static int ntfs_read_runs(NTFS_RO_VOLUME*v,const uint8_t*r,uint16_t rn,uint64_t size,uint64_t off,uint8_t*out,uint64_t len){if(off>=size)return 0;if(len>size-off)len=size-off;uint64_t done=0;while(done<len){uint64_t pos=off+done,lcn=0;uint32_t co=pos%v->cluster_size,take=v->cluster_size-co;if(take>len-done)take=(uint32_t)(len-done);int m=ntfs_map_run(r,rn,pos/v->cluster_size,&lcn);if(m==1){for(uint32_t i=0;i<take;i++)out[done+i]=0;}else if(m||ntfs_read_cluster(v,lcn,co,take,out+done))return -1;done+=take;}return (int)done;}
static int ntfs_parse_mft(NTFS_RO_VOLUME*v){static uint8_t rec[65536];uint32_t done=0;while(done<v->file_record_size){uint32_t n=v->cluster_size;if(n>v->file_record_size-done)n=v->file_record_size-done;if(ntfs_read_cluster(v,v->mft_lcn+done/v->cluster_size,done%v->cluster_size,n,rec+done))return -1;done+=n;}if(ntfs_fixup(v,rec))return -1;uint32_t p=rd16(rec+20),used=rd32(rec+24);while(p+24<=used){uint32_t type=rd32(rec+p),len=rd32(rec+p+4);if(type==0xFFFFFFFFu)break;if(len<24||p+len>used)return -1;if(type==0x80&&rec[p+8]&&rec[p+9]==0){uint16_t ro=rd16(rec+p+32);if(ro<64||ro>=len||len-ro>sizeof v->mft_runs)return -1;uint32_t q=ro;while(q<len&&rec[p+q]){uint8_t h=rec[p+q++],a=h&15,b=h>>4;if(!a||a>8||b>8||q+a+b>len)return -1;q+=a+b;}if(q>=len||q-ro+1>sizeof v->mft_runs)return -1;v->mft_runs_size=(uint16_t)(q-ro+1);for(uint32_t i=0;i<v->mft_runs_size;i++)v->mft_runs[i]=rec[p+ro+i];v->mft_data_size=rd64(rec+p+48);return 0;}p+=len;}return -1;}
EFI_STATUS NtfsRoInitializeMft(NTFS_RO_VOLUME*v){return v&&v->block_io&&!ntfs_parse_mft(v)?EFI_SUCCESS:EFI_ERR(14);}
EFI_STATUS NtfsRoReadMftRecord(NTFS_RO_VOLUME*v,uint64_t index,void*out){if(!v||!out||!v->mft_runs_size||index>UINT64_MAX/v->file_record_size)return EFI_ERR(14);uint64_t pos=index*(uint64_t)v->file_record_size;uint32_t done=0;while(done<v->file_record_size){uint64_t lcn=0;uint32_t co=pos%v->cluster_size,n=v->cluster_size-co;if(n>v->file_record_size-done)n=v->file_record_size-done;int m=ntfs_map_run(v->mft_runs,v->mft_runs_size,pos/v->cluster_size,&lcn);if(m||ntfs_read_cluster(v,lcn,co,n,(uint8_t*)out+done))return EFI_ERR(14);done+=n;pos+=n;}if(ntfs_fixup(v,out)||!(rd16((uint8_t*)out+22)&1u))return EFI_ERR(14);return EFI_SUCCESS;}
EFI_STATUS NtfsRoReadDataAttribute(NTFS_RO_VOLUME*v,const void*record,uint64_t offset,void*buffer,uint64_t length,uint64_t*read_bytes){const uint8_t*r=record;if(!v||!r||(!buffer&&length)||!read_bytes)return EFI_ERR(2);*read_bytes=0;uint32_t used=rd32(r+24),p=rd16(r+20);if(used>v->file_record_size||p<48||p>=used)return EFI_ERR(14);while(p+24<=used){uint32_t type=rd32(r+p),len=rd32(r+p+4);if(type==0xFFFFFFFFu)break;if(len<24||p+len>used)return EFI_ERR(14);if(type==0x80&&r[p+9]==0){if(!r[p+8]){uint32_t sz=rd32(r+p+16);uint16_t vo=rd16(r+p+20);if(vo>len||sz>len-vo)return EFI_ERR(14);if(offset>=sz)return EFI_SUCCESS;if(length>sz-offset)length=sz-offset;for(uint64_t i=0;i<length;i++)((uint8_t*)buffer)[i]=r[p+vo+offset+i];*read_bytes=length;return EFI_SUCCESS;}if(len<64)return EFI_ERR(14);uint64_t sz=rd64(r+p+48);uint16_t ro=rd16(r+p+32);if(ro<64||ro>=len)return EFI_ERR(14);uint32_t q=ro;while(q<len&&r[p+q]){uint8_t h=r[p+q++],a=h&15,b=h>>4;if(!a||a>8||b>8||q+a+b>len)return EFI_ERR(14);q+=a+b;}if(q>=len||q-ro+1>2048)return EFI_ERR(14);uint8_t runs[2048];uint32_t rn=q-ro+1;for(uint32_t i=0;i<rn;i++)runs[i]=r[p+ro+i];int n=ntfs_read_runs(v,runs,(uint16_t)rn,sz,offset,buffer,length);if(n<0)return EFI_ERR(14);*read_bytes=(uint64_t)n;return EFI_SUCCESS;}p+=len;}return EFI_ERR(14);}

static int ntfs_name_eq(const uint8_t*k,uint16_t keylen,const char*name){if(keylen<66)return 0;uint8_t chars=k[64],ns=k[65];if(ns==2||(uint32_t)66+(uint32_t)chars*2>keylen)return 0;uint32_t i=0;for(;name[i]&&i<chars;i++){uint8_t c=(uint8_t)name[i];if(c>=0x80||rd16(k+66+i*2)!=(uint16_t)(c>='a'&&c<='z'?c-32:c))return 0;}return !name[i]&&i==chars;}
static int ntfs_attr_name(const uint8_t*a,uint32_t len,const char*name){uint8_t chars=a[9];uint16_t no=rd16(a+10);uint32_t n=0;while(name[n])n++;if(chars!=n||no>len||(uint32_t)chars*2>len-no)return 0;for(uint32_t i=0;i<n;i++){uint8_t c=(uint8_t)name[i];if(c>=0x80)return 0;if(rd16(a+no+i*2)!=(uint16_t)(c>='a'&&c<='z'?c-32:c))return 0;}return 1;}
static const uint8_t*ntfs_find_attr(const uint8_t*r,uint32_t used,uint32_t type,const char*name){uint32_t p=rd16(r+20);while(p+24<=used){uint32_t t=rd32(r+p),len=rd32(r+p+4);if(t==0xFFFFFFFFu)break;if(len<24||p+len>used)return 0;if(t==type&&ntfs_attr_name(r+p,len,name))return r+p;p+=len;}return 0;}
static int ntfs_attr_read(NTFS_RO_VOLUME*v,const uint8_t*a,uint64_t off,void*out,uint64_t len,uint64_t*total){uint32_t al=rd32(a+4);if(al<24)return -1;if(!a[8]){uint32_t n=rd32(a+16);uint16_t vo=rd16(a+20);if(vo>al||n>al-vo)return -1;*total=n;if(off>=n)return 0;if(len>n-off)len=n-off;for(uint64_t i=0;i<len;i++)((uint8_t*)out)[i]=a[vo+off+i];return (int)len;}if(al<64)return -1;uint16_t ro=rd16(a+32);if(ro<64||ro>=al)return -1;uint32_t q=ro;while(q<al&&a[q]){uint8_t h=a[q++],x=h&15,y=h>>4;if(!x||x>8||y>8||q+x+y>al)return -1;q+=x+y;}if(q>=al||q-ro+1>2048)return -1;uint8_t runs[2048];uint16_t rn=(uint16_t)(q-ro+1);for(uint16_t i=0;i<rn;i++)runs[i]=a[ro+i];*total=rd64(a+48);return ntfs_read_runs(v,runs,rn,*total,off,out,len);}
static int ntfs_index_scan(NTFS_RO_VOLUME*v,const uint8_t*data,uint32_t begin,uint32_t end,const char*name,uint64_t*ref){uint32_t p=begin;while(p+16<=end){uint16_t el=rd16(data+p+8),kl=rd16(data+p+10),flags=rd16(data+p+12);if(el<16||p+el>end||kl>el-16)return -1;if(!(flags&2u)&&ntfs_name_eq(data+p+16,kl,name)){*ref=rd64(data+p);return 1;}if(flags&2u)break;p+=el;}return 0;}
static int ntfs_find_child(NTFS_RO_VOLUME*v,uint64_t dir,const char*name,uint64_t*out){static uint8_t rec[65536],rootcopy[65536],bitmap[8192],block[65536];if(NtfsRoReadMftRecord(v,dir,rec)!=EFI_SUCCESS||!(rd16(rec+22)&2u))return -1;uint32_t used=rd32(rec+24);const uint8_t*root=ntfs_find_attr(rec,used,0x90,"$I30");if(!root)return -1;uint32_t rl=rd32(root+16);uint16_t ro=rd16(root+20);if(ro>rd32(root+4)||rl>rd32(root+4)-ro||rl<32)return -1;for(uint32_t i=0;i<rl;i++)rootcopy[i]=root[ro+i];uint32_t blocksize=rd32(rootcopy+8),eo=rd32(rootcopy+16),il=rd32(rootcopy+20),flags=rd32(rootcopy+28);if(blocksize<512||blocksize>65536||(blocksize&(blocksize-1))||eo>rl-16||il>rl-16||il<eo)return -1;int hit=ntfs_index_scan(v,rootcopy,16+eo,16+il,name,out);if(hit)return hit>0?0:-1;if(!(flags&1u))return -1;const uint8_t*ba=ntfs_find_attr(rec,used,0xB0,"$I30"),*ia=ntfs_find_attr(rec,used,0xA0,"$I30");if(!ba||!ia)return -1;uint64_t bsz=0,isz=0;if(ntfs_attr_read(v,ba,0,bitmap,sizeof bitmap,&bsz)<0||bsz>sizeof bitmap)return -1;uint8_t dummy=0;if(ntfs_attr_read(v,ia,0,&dummy,0,&isz)<0||!isz||isz%blocksize)return -1;uint64_t blocks=isz/blocksize;if(blocks>bsz*8)blocks=bsz*8;for(uint64_t i=0;i<blocks;i++){if(!(bitmap[i>>3]&(1u<<(i&7))))continue;uint64_t got=0;if(ntfs_attr_read(v,ia,i*blocksize,block,blocksize,&got)!=(int)blocksize||got<blocksize||rd32(block)!=0x58444E49u)return -1;uint32_t sectors=blocksize/v->bytes_per_sector;uint16_t usa=rd16(block+4),uc=rd16(block+6);if(!sectors||blocksize%v->bytes_per_sector||uc!=sectors+1||usa<24||(uint32_t)usa+uc*2>blocksize)return -1;uint16_t seq=rd16(block+usa);for(uint32_t j=0;j<sectors;j++){uint8_t*t=block+(j+1)*v->bytes_per_sector-2;if(rd16(t)!=seq)return -1;t[0]=block[usa+2+j*2];t[1]=block[usa+3+j*2];}uint32_t be=rd32(block+24),bl=rd32(block+28);if(be>blocksize-24||bl>blocksize-24||bl<be)return -1;hit=ntfs_index_scan(v,block,24+be,24+bl,name,out);if(hit)return hit>0?0:-1;}return -1;}
EFI_STATUS NtfsRoLookup(NTFS_RO_VOLUME*v,const char*path,uint64_t*record,uint64_t*size){if(!v||!path||!record||!size)return EFI_ERR(2);uint64_t dir=5;const char*p=path;while(*p=='/'||*p=='\\')p++;if(!*p){*record=5;*size=0;return EFI_SUCCESS;}while(*p){char part[128];uint32_t n=0;while(*p&&*p!='/'&&*p!='\\'){if(n+1>=sizeof part||(uint8_t)*p>=0x80)return EFI_ERR(14);part[n++]=*p++;}part[n]=0;while(*p=='/'||*p=='\\')p++;uint64_t ref=0;if(ntfs_find_child(v,dir,part,&ref))return EFI_ERR(14);uint64_t idx=ref&0x0000FFFFFFFFFFFFULL;uint16_t seq=(uint16_t)(ref>>48);static uint8_t rec[65536];if(NtfsRoReadMftRecord(v,idx,rec)!=EFI_SUCCESS||rd16(rec+16)!=seq)return EFI_ERR(14);dir=idx;if(*p&&!(rd16(rec+22)&2u))return EFI_ERR(14);if(!*p){uint32_t used=rd32(rec+24);const uint8_t*a=ntfs_find_attr(rec,used,0x80,"");if(!a){*size=0;}else if(!a[8])*size=rd32(a+16);else *size=rd64(a+48);*record=idx;return EFI_SUCCESS;}}return EFI_ERR(14);}
EFI_STATUS NtfsRoReadFile(NTFS_RO_VOLUME*v,const char*path,uint64_t offset,void*buffer,uint64_t length,uint64_t*read_bytes){if(!v||!path||(!buffer&&length)||!read_bytes)return EFI_ERR(2);uint64_t recno,size;*read_bytes=0;if(NtfsRoLookup(v,path,&recno,&size)!=EFI_SUCCESS)return EFI_ERR(14);static uint8_t rec[65536];if(NtfsRoReadMftRecord(v,recno,rec)!=EFI_SUCCESS)return EFI_ERR(14);const uint8_t*a=ntfs_find_attr(rec,rd32(rec+24),0x80,"");if(!a)return EFI_ERR(14);int n=ntfs_attr_read(v,a,offset,buffer,length,&size);if(n<0)return EFI_ERR(14);*read_bytes=(uint64_t)n;return EFI_SUCCESS;}
