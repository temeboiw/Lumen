/* stornvme.sys - PCIe NVMe controller driver, polling queues and 4 KiB DMA buffer. */
#include "../include/ntddk.h"
#define NVME_CLASS 0x01
#define NVME_SUBCLASS 0x08
#define NVME_PROGIF 0x02
#define NVME_Q 16
#define NVME_BYTES 4096
#define NVME_TAG 0x454D564Eu
typedef struct { uint32_t cdw[16]; } NVME_CMD;
typedef struct { uint32_t result, reserved; uint16_t sq_head, sq_id, cid, status; } NVME_CQE;
typedef struct { volatile uint8_t *regs; uint64_t cap; uint32_t stride, timeout; NVME_CMD *asq,*iosq; NVME_CQE *acq,*iocq; uint64_t asqp,acqp,iosqp,iocqp; uint8_t *identify,*data; uint64_t identp,datap,nsze; uint32_t sector_size; uint16_t at,ah,it,ih,cid; uint8_t aph,iph; volatile uint32_t lock; int id,active; } NVME;
static NVME g_nvme;
static uint32_t nr(volatile uint8_t*p,uint32_t o){return *(volatile uint32_t*)(p+o);}
static uint64_t nr64(volatile uint8_t*p,uint32_t o){return (uint64_t)nr(p,o)|((uint64_t)nr(p,o+4)<<32);}
static void nw(volatile uint8_t*p,uint32_t o,uint32_t v){*(volatile uint32_t*)(p+o)=v;}
static void nw64(volatile uint8_t*p,uint32_t o,uint64_t v){nw(p,o,(uint32_t)v);nw(p,o+4,(uint32_t)(v>>32));}
static void doorbell(NVME*n,uint32_t q,int cq,uint32_t v){nw(n->regs,0x1000u+(2u*q+(cq?1u:0u))*n->stride,v);}
static int wait_ready(NVME*n,int ready){uint32_t loops=n->timeout?n->timeout*50000u:5000000u;if(loops>50000000u)loops=50000000u;while(loops--){if(((nr(n->regs,0x1C)&1u)!=0)==ready)return 0;__asm__ volatile("pause");}return -1;}
static int admin(NVME*n,NVME_CMD*c,uint64_t prp1,uint32_t*result){
 uint16_t cid=++n->cid;c->cdw[0]=(c->cdw[0]&0xFFFFu)|((uint32_t)cid<<16);c->cdw[6]=(uint32_t)prp1;c->cdw[7]=(uint32_t)(prp1>>32);
 memcpy(&n->asq[n->at],c,sizeof(*c));__atomic_thread_fence(__ATOMIC_RELEASE);n->at=(uint16_t)((n->at+1)%NVME_Q);doorbell(n,0,0,n->at);
 uint32_t spins=50000000;while(spins--){__atomic_thread_fence(__ATOMIC_ACQUIRE);NVME_CQE*e=&n->acq[n->ah];uint16_t st=e->status;if((st&1u)==n->aph){if(e->cid!=cid)return -1;if(result)*result=e->result;uint16_t sqh=e->sq_head;n->ah=(uint16_t)((n->ah+1)%NVME_Q);if(!n->ah)n->aph^=1;doorbell(n,0,1,n->ah);(void)sqh;return (st>>1)?-1:0;}__asm__ volatile("pause");}return -1;
}
static int io_cmd(NVME*n,uint8_t op,uint64_t lba,uint16_t count,int write){
 if(!n->active||!count||count>8||(op!=0x00&&(lba>=n->nsze||count>n->nsze-lba)))return -1;
 while(__atomic_test_and_set(&n->lock,__ATOMIC_ACQUIRE))__asm__ volatile("pause");
 NVME_CMD*c=&n->iosq[n->it];memset(c,0,sizeof(*c));uint16_t cid=++n->cid;c->cdw[0]=op|((uint32_t)cid<<16);c->cdw[1]=1;if(op!=0x00){c->cdw[6]=(uint32_t)n->datap;c->cdw[7]=(uint32_t)(n->datap>>32);c->cdw[10]=(uint32_t)lba;c->cdw[11]=(uint32_t)(lba>>32);c->cdw[12]=(uint32_t)(count-1);}
 __atomic_thread_fence(__ATOMIC_RELEASE);n->it=(uint16_t)((n->it+1)%NVME_Q);doorbell(n,1,0,n->it);
 uint32_t spins=100000000;int rc=-1;while(spins--){__atomic_thread_fence(__ATOMIC_ACQUIRE);NVME_CQE*e=&n->iocq[n->ih];uint16_t st=e->status;if((st&1u)==n->iph){if(e->cid==cid)rc=(st>>1)?-1:0;n->ih=(uint16_t)((n->ih+1)%NVME_Q);if(!n->ih)n->iph^=1;doorbell(n,1,1,n->ih);break;}__asm__ volatile("pause");}
 __atomic_clear(&n->lock,__ATOMIC_RELEASE);return rc;
}
static int nvme_read(void*ctx,uint64_t lba,uint32_t count,void*buf){NVME*n=ctx;if(!buf||!count||count>8)return -1;uint32_t done=0;while(done<count){uint16_t k=(uint16_t)((count-done)>8?8:count-done);if(io_cmd(n,0x02,lba+done,k,0))return -1;memcpy((uint8_t*)buf+(uint64_t)done*n->sector_size,n->data,(uint64_t)k*n->sector_size);done+=k;}return 0;}
static int nvme_write(void*ctx,uint64_t lba,uint32_t count,void*buf){NVME*n=ctx;if(!buf||!count||count>8)return -1;uint32_t done=0;while(done<count){uint16_t k=(uint16_t)((count-done)>8?8:count-done);memcpy(n->data,(uint8_t*)buf+(uint64_t)done*n->sector_size,(uint64_t)k*n->sector_size);if(io_cmd(n,0x01,lba+done,k,1))return -1;done+=k;}return 0;}
static int nvme_flush(void*ctx){NVME*n=ctx;return io_cmd(n,0x00,0,1,0);}
static int alloc_dma(void**v,uint64_t*p,uint64_t bytes){*v=MmAllocateContiguousMemory(bytes,0xFFFFFFFFULL,p);if(!*v||(*p&0xFFF))return -1;memset(*v,0,(size_t)bytes);return 0;}
static int nvme_start(const pci_info_t*p){
 NVME*n=&g_nvme;memset(n,0,sizeof(*n));if(!(p->bar[0].flags&PCI_BAR_VALID)||(p->bar[0].flags&PCI_BAR_IO)||p->bar[0].size<0x2000)return -1;
 PciEnableDevice(p,PCI_CMD_MEMORY|PCI_CMD_MASTER);n->regs=MmMapIoSpace(p->bar[0].base,p->bar[0].size,MM_NONCACHED);if(!n->regs)return -1;
 n->cap=nr64(n->regs,0);if(!(n->cap&0xFFFFu)||((n->cap>>48)&0xFu)!=0)return -1;uint32_t mqes=(uint32_t)(n->cap&0xFFFFu)+1u;if(mqes<NVME_Q)return -1;
 uint32_t dstrd=(uint32_t)((n->cap>>32)&0xFu);if(dstrd>8)return -1;n->stride=4u<<dstrd;n->timeout=(uint32_t)((n->cap>>24)&0xFFu)*500u;
 nw(n->regs,0x14,0);if(wait_ready(n,0))return -1;
 if(alloc_dma((void**)&n->asq,&n->asqp,4096)||alloc_dma((void**)&n->acq,&n->acqp,4096)||alloc_dma((void**)&n->iosq,&n->iosqp,4096)||alloc_dma((void**)&n->iocq,&n->iocqp,4096)||alloc_dma((void**)&n->identify,&n->identp,4096)||alloc_dma((void**)&n->data,&n->datap,4096))return -1;
 uint32_t aqa=((NVME_Q-1)<<16)|(NVME_Q-1);nw(n->regs,0x24,aqa);nw64(n->regs,0x28,n->asqp);nw64(n->regs,0x30,n->acqp);
 uint32_t cc=0;cc|=6u<<16;cc|=4u<<20;cc|=0u<<7;cc|=1u;nw(n->regs,0x14,cc);if(wait_ready(n,1))return -1;
 NVME_CMD c;memset(&c,0,sizeof(c));c.cdw[0]=0x06;c.cdw[10]=1;if(admin(n,&c,n->identp,0))return -1;
 memset(&c,0,sizeof(c));c.cdw[0]=0x06;c.cdw[1]=1;c.cdw[10]=0;if(admin(n,&c,n->identp,0))return -1;
 uint64_t nsze=*(uint64_t*)n->identify;uint8_t flbas=n->identify[26]&0x0F;if(flbas>15)return -1;uint8_t lbads=n->identify[130u+4u*flbas];if(lbads<9||lbads>12)return -1;n->sector_size=1u<<lbads;if(n->sector_size!=512)return -1;n->nsze=nsze;if(!nsze)return -1;
 /* Create I/O completion queue 1, then submission queue 1. */
 memset(&c,0,sizeof(c));c.cdw[0]=0x05;c.cdw[10]=((NVME_Q-1)<<16)|1u;c.cdw[11]=1u;if(admin(n,&c,n->iocqp,0))return -1;
 memset(&c,0,sizeof(c));c.cdw[0]=0x01;c.cdw[10]=((NVME_Q-1)<<16)|1u;c.cdw[11]=(1u<<16)|1u;if(admin(n,&c,n->iosqp,0))return -1;
 n->active=1;IO_BLOCK_DEVICE_INFO info;memset(&info,0,sizeof(info));info.SectorCount=n->nsze;info.SectorSize=n->sector_size;const char name[]="NVMe SSD";memcpy(info.Name,name,sizeof(name));n->id=IoRegisterBlockDevice(&info,nvme_read,nvme_write,nvme_flush,n);if(n->id<0){n->active=0;return -1;}
 uint8_t s[512];if(IoReadBlocks(n->id,1,1,s))DbgPrint("stornvme: sector read self-test FAILED\n");else DbgPrint("stornvme: sector read self-test PASS\n");
 DbgPrint("stornvme: registered NVMe namespace (%llu sectors)\n",(unsigned long long)n->nsze);return 0;
}
int DriverEntry(void){for(int i=0;i<PciGetDeviceCount();i++){const pci_info_t*p=PciGetDevice(i);if(p->class_code==NVME_CLASS&&p->subclass==NVME_SUBCLASS&&p->prog_if==NVME_PROGIF){if(!nvme_start(p))return 0;}}DbgPrint("stornvme: no supported NVMe controller found\n");return -1;}
