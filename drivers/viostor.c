/* viostor.sys - VirtIO PCI 1.x block-device miniport.
 * One serialized DMA request queue; supports sector reads and writes with a bounce buffer.
 */
#include "../include/ntddk.h"

#define VIRTIO_VENDOR 0x1AF4
#define VIRTIO_BLK_MODERN 0x1042
#define VIRTIO_BLK_TRANS  0x1001
#define VIRTIO_PCI_CAP    0x09
#define VIRTIO_CAP_COMMON 1
#define VIRTIO_CAP_NOTIFY 2
#define VIRTIO_CAP_DEVICE 4
#define VIRTIO_F_RO       5
#define VIRTIO_F_FLUSH    9
#define VIRTIO_F_VERSION1 32
#define VIRTIO_STATUS_ACK 1
#define VIRTIO_STATUS_DRV 2
#define VIRTIO_STATUS_OK  8
#define VIRTIO_DESC_NEXT  1
#define VIRTIO_DESC_WRITE 2
#define DMA_BYTES 8192
#define QUEUE_SIZE 8
#define VIO_TAG 0x6F69564Cu

typedef struct { uint64_t addr; uint32_t len; uint16_t flags, next; } VDESC;
typedef struct { uint16_t flags, idx; uint16_t ring[QUEUE_SIZE]; } VAVAIL;
typedef struct { uint32_t id, len; } VUSED_ELEM;
typedef struct { uint16_t flags, idx; VUSED_ELEM ring[QUEUE_SIZE]; } VUSED;
typedef struct { uint32_t type, reserved; uint64_t sector; } VREQ;

typedef struct {
    const pci_info_t *pci;
    volatile uint8_t *common, *notify, *device;
    uint32_t notify_off_multiplier;
    uint16_t qsize, avail_idx, last_used;
    volatile uint32_t io_lock;
    void *dma;
    uint64_t dma_phys, sectors;
    int device_id, read_only, flush_supported, active;
} VIO;

static VIO g_vio;

static uint8_t r8(volatile uint8_t *p, uint32_t o) { return *(volatile uint8_t *)(p + o); }
static uint16_t r16(volatile uint8_t *p, uint32_t o) { return *(volatile uint16_t *)(p + o); }
static uint32_t r32(volatile uint8_t *p, uint32_t o) { return *(volatile uint32_t *)(p + o); }
static uint64_t r64(volatile uint8_t *p, uint32_t o) { return (uint64_t)r32(p,o) | ((uint64_t)r32(p,o+4)<<32); }
static void w8(volatile uint8_t *p, uint32_t o, uint8_t v) { *(volatile uint8_t *)(p + o) = v; }
static void w16(volatile uint8_t *p, uint32_t o, uint16_t v) { *(volatile uint16_t *)(p + o) = v; }
static void w32(volatile uint8_t *p, uint32_t o, uint32_t v) { *(volatile uint32_t *)(p + o) = v; }

static int map_cap(const pci_info_t *p, uint8_t bar, uint32_t off, uint32_t len, volatile uint8_t **out) {
    if (bar >= 6 || !len) return -1;
    const pci_bar_t *b = &p->bar[bar];
    if ((b->flags & (PCI_BAR_VALID | PCI_BAR_IO)) != PCI_BAR_VALID || off > b->size || len > b->size - off) return -1;
    void *m = MmMapIoSpace(b->base + off, len, MM_NONCACHED);
    if (!m) return -1;
    *out = (volatile uint8_t *)m;
    return 0;
}

static int find_caps(VIO *v) {
    uint8_t ptr = v->pci->cap_ptr;
    uint32_t guard = 0;
    while (ptr >= 0x40 && ptr < 0xF8 && guard++ < 48) {
        uint8_t id = (uint8_t)PciReadConfig(v->pci, ptr, 1);
        uint8_t next = (uint8_t)PciReadConfig(v->pci, ptr + 1, 1);
        if (id == VIRTIO_PCI_CAP && PciReadConfig(v->pci, ptr + 2, 1) >= 16) {
            uint8_t type = (uint8_t)PciReadConfig(v->pci, ptr + 3, 1);
            uint8_t bar = (uint8_t)PciReadConfig(v->pci, ptr + 4, 1);
            uint32_t off = PciReadConfig(v->pci, ptr + 8, 4);
            uint32_t len = PciReadConfig(v->pci, ptr + 12, 4);
            if (type == VIRTIO_CAP_COMMON && !v->common) {
                if (len < 0x38 || map_cap(v->pci,bar,off,len,&v->common)) return -1;
            } else if (type == VIRTIO_CAP_NOTIFY && !v->notify) {
                uint8_t caplen = (uint8_t)PciReadConfig(v->pci,ptr+2,1);
                if (caplen < 20) return -1;
                v->notify_off_multiplier = PciReadConfig(v->pci,ptr+16,4);
                if (map_cap(v->pci,bar,off,len,&v->notify)) return -1;
            } else if (type == VIRTIO_CAP_DEVICE && !v->device) {
                if (len < 8 || map_cap(v->pci,bar,off,len,&v->device)) return -1;
            }
        }
        if (!next || next == ptr) break;
        ptr = next;
    }
    return v->common && v->notify && v->device ? 0 : -1;
}

static VDESC *descs(VIO *v) { return (VDESC *)v->dma; }
static VAVAIL *avail(VIO *v) { return (VAVAIL *)((uint8_t *)v->dma + 128); }
static VUSED *used(VIO *v) { return (VUSED *)((uint8_t *)v->dma + 4096); }
static VREQ *request(VIO *v) { return (VREQ *)((uint8_t *)v->dma + 512); }
static uint8_t *bounce(VIO *v) { return (uint8_t *)v->dma + 1024; }

static int vio_io(VIO *v, uint64_t lba, uint32_t count, void *buffer, int write) {
    if (!v || !v->active || !buffer || !count || count > 6 || lba >= v->sectors || count > v->sectors-lba || (write && v->read_only)) return -1;
    while (__atomic_test_and_set(&v->io_lock, __ATOMIC_ACQUIRE)) __asm__ volatile("pause");
    uint32_t bytes = count * 512u;
    if (write) memcpy(bounce(v),buffer,bytes);
    VREQ *h=request(v); h->type=write?1u:0u; h->reserved=0; h->sector=lba;
    /* Keep the device-written status byte outside the 16-byte request header. */
    uint8_t *status=(uint8_t *)v->dma+528; *status=0xFF;
    VDESC *d=descs(v);
    d[0].addr=v->dma_phys+512; d[0].len=16; d[0].flags=VIRTIO_DESC_NEXT; d[0].next=1;
    d[1].addr=v->dma_phys+1024; d[1].len=bytes; d[1].flags=VIRTIO_DESC_NEXT|(write?0:VIRTIO_DESC_WRITE); d[1].next=2;
    d[2].addr=v->dma_phys+528; d[2].len=1; d[2].flags=VIRTIO_DESC_WRITE; d[2].next=0;
    VAVAIL *a=avail(v); VUSED *u=used(v);
    uint16_t old=v->avail_idx, slot=(uint16_t)(old%v->qsize);
    a->ring[slot]=0;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    v->avail_idx=(uint16_t)(old+1); a->idx=v->avail_idx;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (a->ring[slot]!=0 || a->idx!=(uint16_t)(old+1) || v->qsize<3 || v->qsize>QUEUE_SIZE) {
        DbgPrint("viostor: queue memory validation failed q=%u old=%u slot=%u head=%u avail=%u dma=%llx desc=%llx avail=%llx used=%llx\n",
            v->qsize,old,slot,a->ring[slot],a->idx,(unsigned long long)v->dma_phys,
            (unsigned long long)v->dma_phys,(unsigned long long)(v->dma_phys+128),
            (unsigned long long)(v->dma_phys+4096));
        __atomic_clear(&v->io_lock, __ATOMIC_RELEASE); return -1;
    }
    static int queue_trace_once;
    if (!__atomic_exchange_n(&queue_trace_once,1,__ATOMIC_RELAXED))
        DbgPrint("viostor: queue q=%u dma=%llx desc=%llx avail=%llx used=%llx first_head=%u\n",
            v->qsize,(unsigned long long)v->dma_phys,(unsigned long long)v->dma_phys,
            (unsigned long long)(v->dma_phys+128),(unsigned long long)(v->dma_phys+4096),a->ring[slot]);
    uint16_t no=r16(v->common,0x1E);
    volatile uint16_t *notify=(volatile uint16_t *)(v->notify+(uint32_t)no*v->notify_off_multiplier);
    *notify=0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    uint32_t spin=100000000;
    while (u->idx==v->last_used && spin--) __asm__ volatile("pause");
    if (u->idx==v->last_used) { __atomic_clear(&v->io_lock, __ATOMIC_RELEASE); return -1; }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    v->last_used++;
    if (*status != 0) { __atomic_clear(&v->io_lock, __ATOMIC_RELEASE); return -1; }
    if (!write) memcpy(buffer,bounce(v),bytes);
    __atomic_clear(&v->io_lock, __ATOMIC_RELEASE);
    return 0;
}

static int vio_read(void *ctx,uint64_t lba,uint32_t count,void *buffer) { return vio_io((VIO *)ctx,lba,count,buffer,0); }
static int vio_write(void *ctx,uint64_t lba,uint32_t count,void *buffer) { return vio_io((VIO *)ctx,lba,count,buffer,1); }
static int vio_flush(void *ctx) {
    VIO *v=(VIO *)ctx; if(!v||!v->active||!v->flush_supported)return -1;
    while(__atomic_test_and_set(&v->io_lock,__ATOMIC_ACQUIRE)) __asm__ volatile("pause");
    VREQ *h=request(v); h->type=4u; h->reserved=0; h->sector=0;
    uint8_t *status=(uint8_t *)v->dma+528; *status=0xFF;
    VDESC *d=descs(v); d[0].addr=v->dma_phys+512; d[0].len=16; d[0].flags=VIRTIO_DESC_NEXT; d[0].next=1;
    d[1].addr=v->dma_phys+528; d[1].len=1; d[1].flags=VIRTIO_DESC_WRITE; d[1].next=0;
    VAVAIL *a=avail(v); VUSED *u=used(v); uint16_t old=v->avail_idx,slot=(uint16_t)(old%v->qsize);
    a->ring[slot]=0; __atomic_thread_fence(__ATOMIC_RELEASE); v->avail_idx=(uint16_t)(old+1); a->idx=v->avail_idx; __atomic_thread_fence(__ATOMIC_SEQ_CST);
    volatile uint16_t *notify=(volatile uint16_t *)(v->notify+(uint32_t)r16(v->common,0x1E)*v->notify_off_multiplier); *notify=0; __atomic_thread_fence(__ATOMIC_SEQ_CST);
    uint32_t spin=100000000; while(u->idx==v->last_used&&spin--) __asm__ volatile("pause");
    int rc=(u->idx==v->last_used||*status!=0)?-1:0; if(!rc)v->last_used++;
    __atomic_clear(&v->io_lock,__ATOMIC_RELEASE); return rc;
}

static int vio_start(const pci_info_t *p) {
    VIO *v=&g_vio; memset(v,0,sizeof(*v)); v->pci=p;
    PciEnableDevice(p,PCI_CMD_MEMORY|PCI_CMD_MASTER);
    if (find_caps(v)) { DbgPrint("viostor: %02x:%02x.%u missing VirtIO PCI capabilities\n",p->bus,p->dev,p->func); return -1; }
    w8(v->common,0x14,0);                         /* reset device */
    uint32_t wait=1000000; while (r8(v->common,0x14) && wait--) __asm__ volatile("pause"); if (r8(v->common,0x14)) return -1;
    w8(v->common,0x14,VIRTIO_STATUS_ACK|VIRTIO_STATUS_DRV);
    w32(v->common,0x00,0); uint32_t f0=r32(v->common,0x04);
    w32(v->common,0x00,1); uint32_t f1=r32(v->common,0x04);
    if (!(f1 & (1u << (VIRTIO_F_VERSION1-32)))) { DbgPrint("viostor: device lacks VERSION_1\n"); return -1; }
    w32(v->common,0x08,0); uint32_t accepted=(f0 & (1u<<VIRTIO_F_RO)) ? (1u<<VIRTIO_F_RO) : 0; v->flush_supported=(f0 & (1u<<VIRTIO_F_FLUSH))!=0; if(v->flush_supported)accepted|=(1u<<VIRTIO_F_FLUSH); w32(v->common,0x0C,accepted);
    w32(v->common,0x08,1); w32(v->common,0x0C,1u << (VIRTIO_F_VERSION1-32));
    w8(v->common,0x14,VIRTIO_STATUS_ACK|VIRTIO_STATUS_DRV|VIRTIO_STATUS_OK);
    if (!(r8(v->common,0x14)&VIRTIO_STATUS_OK)) return -1;
    v->read_only=(f0&(1u<<VIRTIO_F_RO))!=0;
    w16(v->common,0x16,0); v->qsize=r16(v->common,0x18);
    if (v->qsize<3) return -1;
    if (v->qsize>QUEUE_SIZE) v->qsize=QUEUE_SIZE;
    /* The device must be configured to the same queue size used by our ring
       allocations and modulo arithmetic. Merely clamping the local copy lets
       QEMU/device DMA use descriptors outside the allocated table. */
    w16(v->common,0x18,v->qsize);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (r16(v->common,0x18)!=v->qsize) return -1;
    v->dma=MmAllocateContiguousMemory(DMA_BYTES,0xFFFFFFFFULL,&v->dma_phys);
    if (!v->dma) return -1; memset(v->dma,0,DMA_BYTES);
    w32(v->common,0x20,(uint32_t)v->dma_phys);
    w32(v->common,0x24,(uint32_t)(v->dma_phys>>32));
    w32(v->common,0x28,(uint32_t)(v->dma_phys+128));
    w32(v->common,0x2C,(uint32_t)((v->dma_phys+128)>>32));
    w32(v->common,0x30,(uint32_t)(v->dma_phys+4096));
    w32(v->common,0x34,(uint32_t)((v->dma_phys+4096)>>32));
    w16(v->common,0x1C,1);
    if (!r16(v->common,0x1C)) return -1;
    v->sectors=r64(v->device,0);
    if (!v->sectors) return -1;
    v->active=1;
    IO_BLOCK_DEVICE_INFO info; memset(&info,0,sizeof(info));
    info.SectorCount=v->sectors; info.SectorSize=512;
    if (v->read_only) info.Flags|=IO_BLOCK_READ_ONLY;
    const char name[]="VirtIO Disk"; memcpy(info.Name,name,sizeof(name));
    w8(v->common,0x14,VIRTIO_STATUS_ACK|VIRTIO_STATUS_DRV|VIRTIO_STATUS_OK|4);
    if (!(r8(v->common,0x14)&4)) { v->active=0; return -1; }
    v->device_id=IoRegisterBlockDevice(&info,vio_read,v->read_only?0:vio_write,v->read_only?0:(v->flush_supported?vio_flush:0),v);
    if (v->device_id<0) { v->active=0; return -1; }
    uint8_t sector[512];
    if (IoReadBlocks(v->device_id,1,1,sector)) DbgPrint("viostor: sector read self-test FAILED\n");
    else if (!memcmp(sector,"EFI PART",8)) DbgPrint("viostor: sector read self-test PASS (GPT header)\n");
    else DbgPrint("viostor: sector read self-test PASS (non-GPT media)\n");
    DbgPrint("viostor: registered VirtIO disk %llu sectors (%s)\n",(unsigned long long)v->sectors,v->read_only?"read-only":"read/write");
    return 0;
}

int DriverEntry(void) {
    for (int i=0;i<PciGetDeviceCount();i++) {
        const pci_info_t *p=PciGetDevice(i);
        if (p->vendor!=VIRTIO_VENDOR || (p->device!=VIRTIO_BLK_MODERN && p->device!=VIRTIO_BLK_TRANS)) continue;
        if (!vio_start(p)) return 0;
    }
    DbgPrint("viostor: no supported VirtIO block controller found\n");
    return -1;
}
