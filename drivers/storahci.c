/* storahci.sys - polling AHCI SATA controller driver, 48-bit LBA DMA. */
#include "../include/ntddk.h"
#define AHCI_CLASS 0x01
#define AHCI_SUBCLASS 0x06
#define AHCI_PROGIF 0x01
#define HBA_CAP 0x00
#define HBA_PI 0x0C
#define PORT_BASE 0x100
#define PORT_STRIDE 0x80
#define P_CLB 0x00
#define P_CLBU 0x04
#define P_FB 0x08
#define P_FBU 0x0C
#define P_IS 0x10
#define P_IE 0x14
#define P_CMD 0x18
#define P_TFD 0x20
#define P_SIG 0x24
#define P_SSTS 0x28
#define P_SCTL 0x2C
#define P_SERR 0x30
#define P_CI 0x38
#define CMD_ST 1u
#define CMD_FRE 0x10u
#define CMD_FR 0x4000u
#define CMD_CR 0x8000u
#define ATA_IDENTIFY 0xEC
#define ATA_READ_DMA_EXT 0x25
#define ATA_WRITE_DMA_EXT 0x35
#define ATA_FLUSH_CACHE 0xE7
#define ATA_FLUSH_CACHE_EXT 0xEA
#define AHCI_DMA_BYTES 8192u
#define AHCI_TAG 0x48414349u
typedef struct { uint8_t cfl:5,a:1,w:1,p:1; uint8_t r; uint16_t prdtl; volatile uint32_t prdbc; uint32_t ctba,ctbau; uint32_t reserved[4]; } AHCI_CMD_HDR;
typedef struct { uint8_t fis[64]; uint8_t pad[0x40]; uint16_t flags; uint16_t prdbc; uint32_t reserved[2]; } AHCI_RX_FIS;
typedef struct { uint8_t cfis[64]; uint8_t acmd[16]; uint8_t reserved[48]; struct { uint32_t dba,dbau; uint32_t reserved; uint32_t dbc; } prdt[1]; } AHCI_CMD_TBL;
typedef struct { volatile uint8_t *hba,*port; AHCI_CMD_HDR *cl; AHCI_RX_FIS *fb; AHCI_CMD_TBL *ct; uint8_t *data; uint64_t clp,fbp,ctp,datap,sectors; volatile uint32_t lock; uint8_t flush_opcode; int id,active; } AHCI;
static AHCI g_ahci;
static uint32_t hr(volatile uint8_t*p,uint32_t o){return *(volatile uint32_t*)(p+o);}
static void hw(volatile uint8_t*p,uint32_t o,uint32_t v){*(volatile uint32_t*)(p+o)=v;}
static int wait_clear(volatile uint8_t*p,uint32_t off,uint32_t mask){for(uint32_t n=0;n<10000000;n++){if(!(hr(p,off)&mask))return 0;__asm__ volatile("pause");}return -1;}
static int stop_port(volatile uint8_t*p){uint32_t c=hr(p,P_CMD);hw(p,P_CMD,c&~(CMD_ST|CMD_FRE));if(wait_clear(p,P_CMD,CMD_CR|CMD_FR))return -1;return 0;}
static int start_port(volatile uint8_t*p){uint32_t c=hr(p,P_CMD);hw(p,P_CMD,c|CMD_FRE);hw(p,P_CMD,c|CMD_FRE|CMD_ST);return 0;}
static int command(AHCI*a,uint8_t op,uint64_t lba,uint16_t count,int write){
 if(!a->active||!count||count>8||(op!=ATA_IDENTIFY&&op!=ATA_FLUSH_CACHE&&op!=ATA_FLUSH_CACHE_EXT&&(lba>=a->sectors||count>a->sectors-lba)))return -1;
 while(__atomic_test_and_set(&a->lock,__ATOMIC_ACQUIRE))__asm__ volatile("pause");
 if(wait_clear(a->port,P_TFD,0x88)){__atomic_clear(&a->lock,__ATOMIC_RELEASE);return -1;}
 memset(a->ct,0,0x100);memset(a->cl,0,0x20);a->cl->cfl=5;a->cl->w=write?1:0;a->cl->prdtl=(op==ATA_FLUSH_CACHE||op==ATA_FLUSH_CACHE_EXT)?0:1;a->cl->ctba=(uint32_t)a->ctp;a->cl->ctbau=(uint32_t)(a->ctp>>32);
 uint8_t*f=a->ct->cfis;f[0]=0x27;f[1]=0x80;f[2]=op;f[4]=(uint8_t)lba;f[5]=(uint8_t)(lba>>8);f[6]=(uint8_t)(lba>>16);f[7]=0x40;f[8]=(uint8_t)(lba>>24);f[9]=(uint8_t)(lba>>32);f[10]=(uint8_t)(lba>>40);f[12]=(uint8_t)count;f[13]=(uint8_t)(count>>8);
 if(op!=ATA_FLUSH_CACHE&&op!=ATA_FLUSH_CACHE_EXT){a->ct->prdt[0].dba=(uint32_t)a->datap;a->ct->prdt[0].dbau=(uint32_t)(a->datap>>32);a->ct->prdt[0].dbc=(uint32_t)count*512u-1u;}
 if(write)__atomic_thread_fence(__ATOMIC_RELEASE);
 hw(a->port,P_IS,0xFFFFFFFFu);hw(a->port,P_CI,1);
 uint32_t n=100000000;while((hr(a->port,P_CI)&1)&&n--)__asm__ volatile("pause");
 int err=(hr(a->port,P_CI)&1)||(hr(a->port,P_TFD)&1)||(hr(a->port,P_IS)&0x40000000u);
 if(!err&&!write)__atomic_thread_fence(__ATOMIC_ACQUIRE);
 __atomic_clear(&a->lock,__ATOMIC_RELEASE);return err?-1:0;
}
static int ahci_read(void*ctx,uint64_t lba,uint32_t count,void*buf){AHCI*a=ctx;if(!buf||!count||count>8)return -1;uint32_t done=0;while(done<count){uint16_t n=(uint16_t)((count-done)>8?8:count-done);if(command(a,ATA_READ_DMA_EXT,lba+done,n,0))return -1;memcpy((uint8_t*)buf+done*512,a->data,n*512);done+=n;}return 0;}
static int ahci_write(void*ctx,uint64_t lba,uint32_t count,void*buf){AHCI*a=ctx;if(!buf||!count||count>8)return -1;uint32_t done=0;while(done<count){uint16_t n=(uint16_t)((count-done)>8?8:count-done);memcpy(a->data,(uint8_t*)buf+done*512,n*512);if(command(a,ATA_WRITE_DMA_EXT,lba+done,n,1))return -1;done+=n;}return 0;}
static int ahci_flush(void*ctx){AHCI*a=ctx;if(!a||!a->active||!a->flush_opcode)return -1;return command(a,a->flush_opcode,0,1,0);}
static int port_start(AHCI*a,uint32_t i){
 a->port=a->hba+PORT_BASE+i*PORT_STRIDE;volatile uint8_t*p=a->port;
 if((hr(p,P_SSTS)&0x0F)!=3||(hr(p,P_SSTS)&0xF00)!=0x100||hr(p,P_SIG)!=0x00000101)return -1;
 if(stop_port(p))return -1;
 uint64_t phys; a->cl=MmAllocateContiguousMemory(1024,0xFFFFFFFFULL,&phys);a->clp=phys;
 a->fb=MmAllocateContiguousMemory(256,0xFFFFFFFFULL,&phys);a->fbp=phys;
 a->ct=MmAllocateContiguousMemory(4096,0xFFFFFFFFULL,&phys);a->ctp=phys;
 a->data=MmAllocateContiguousMemory(AHCI_DMA_BYTES,0xFFFFFFFFULL,&phys);a->datap=phys;
 if(!a->cl||!a->fb||!a->ct||!a->data)return -1;
 memset(a->cl,0,1024);memset(a->fb,0,256);memset(a->ct,0,4096);memset(a->data,0,AHCI_DMA_BYTES);
 hw(p,P_CLB,(uint32_t)a->clp);hw(p,P_CLBU,(uint32_t)(a->clp>>32));hw(p,P_FB,(uint32_t)a->fbp);hw(p,P_FBU,(uint32_t)(a->fbp>>32));hw(p,P_IS,0xFFFFFFFFu);hw(p,P_SERR,0xFFFFFFFFu);hw(p,P_IE,0);
 start_port(p);a->active=1;
 /* IDENTIFY DEVICE: one 512-byte DMA transfer. */
 if(command(a,ATA_IDENTIFY,0,1,0))return -1;
 uint16_t*w=(uint16_t*)a->data;a->sectors=(uint64_t)w[100]|((uint64_t)w[101]<<16)|((uint64_t)w[102]<<32)|((uint64_t)w[103]<<48);
 a->flush_opcode=((w[83]&(1u<<10))!=0)?ATA_FLUSH_CACHE_EXT:((w[82]&(1u<<12))!=0?ATA_FLUSH_CACHE:0);return a->sectors?0:-1;
}
int DriverEntry(void){
 const pci_info_t*p=0;for(int i=0;i<PciGetDeviceCount();i++){const pci_info_t*x=PciGetDevice(i);if(x->class_code==AHCI_CLASS&&x->subclass==AHCI_SUBCLASS&&x->prog_if==AHCI_PROGIF){p=x;break;}}
 if(!p){DbgPrint("storahci: no AHCI controller found\n");return -1;}
 if(!(p->bar[5].flags&PCI_BAR_VALID)||p->bar[5].size<0x1100){DbgPrint("storahci: invalid ABAR\n");return -1;}
 AHCI*a=&g_ahci;memset(a,0,sizeof(*a));PciEnableDevice(p,PCI_CMD_MEMORY|PCI_CMD_MASTER);a->hba=MmMapIoSpace(p->bar[5].base,p->bar[5].size,MM_NONCACHED);if(!a->hba)return -1;
 uint32_t pi=hr(a->hba,HBA_PI);for(uint32_t i=0;i<32;i++)if(pi&(1u<<i)){if(!port_start(a,i))break;}
 if(!a->sectors){DbgPrint("storahci: no usable SATA disk\n");return -1;}
 a->active=1;IO_BLOCK_DEVICE_INFO info;memset(&info,0,sizeof(info));info.SectorCount=a->sectors;info.SectorSize=512;const char n[]="SATA Disk";memcpy(info.Name,n,sizeof(n));
 a->id=IoRegisterBlockDevice(&info,ahci_read,ahci_write,ahci_flush,a);if(a->id<0){a->active=0;return -1;}
 uint8_t s[512];if(IoReadBlocks(a->id,1,1,s))DbgPrint("storahci: sector read self-test FAILED\n");else DbgPrint("storahci: sector read self-test PASS\n");
 DbgPrint("storahci: registered SATA disk (%llu sectors)\n",(unsigned long long)a->sectors);return 0;
}