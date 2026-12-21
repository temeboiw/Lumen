#pragma once
/* Driver SDK: the kernel-mode API a *.sys image can import from ntoskrnl.exe / hal.dll. */
#include <stdint.h>
#include <stddef.h>
#include "pci.h"

enum { MM_NONCACHED = 0, MM_WRITECOMBINED = 1, MM_CACHED = 2 };

int   DbgPrint(const char *fmt, ...);
int   IoConnectInterrupt(uint32_t irq, void (*fn)(void *), void *ctx);

/* non-paged pool */
void *ExAllocatePoolWithTag(uint64_t bytes, uint32_t tag);
void *ExAllocatePool(uint64_t bytes);
void *ExAllocatePoolZero(uint64_t bytes, uint32_t tag);
void  ExFreePool(void *p);
void  ExQueryPoolUsage(uint64_t *used, uint64_t *total);

/* memory manager: device memory, DMA, address translation */
void    *MmMapIoSpace(uint64_t phys, uint64_t bytes, uint32_t cache);
void     MmUnmapIoSpace(void *va, uint64_t bytes);
void    *MmAllocateContiguousMemory(uint64_t bytes, uint64_t max_phys, uint64_t *phys_out);
void     MmFreeContiguousMemory(void *va, uint64_t bytes);
uint64_t MmGetPhysicalAddress(void *va);

/* PCI bus */
int  PciGetDeviceCount(void);
const pci_info_t *PciGetDevice(int idx);
const pci_info_t *PciFindDevice(uint16_t vendor, uint16_t device, int index);   /* 0xFFFF = any */
const pci_info_t *PciFindClass(uint8_t cls, uint8_t sub, int index);            /* sub 0xFF = any */
uint32_t PciReadConfig(const pci_info_t *p, uint32_t off, uint32_t size);
void     PciWriteConfig(const pci_info_t *p, uint32_t off, uint32_t size, uint32_t val);
void     PciEnableDevice(const pci_info_t *p, uint32_t cmd_bits);               /* PCI_CMD_* */

/* busy-wait for at least `us` microseconds (hal.dll) */
void KeStallExecutionProcessor(uint32_t us);

/* runtime helpers exported by ntoskrnl.exe */
void  *memcpy(void *dst, const void *src, size_t n);
void  *memmove(void *dst, const void *src, size_t n);
void  *memset(void *dst, int c, size_t n);
int    memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int    strcmp(const char *a, const char *b);

/* Block-device interface. Controllers register sector-addressable devices;
 * disk.sys initializes the class layer and filesystem code uses these calls. */
#define IO_BLOCK_READ_ONLY 0x0001u
#define IO_BLOCK_REMOVABLE 0x0002u
typedef int (*IO_BLOCK_TRANSFER)(void *context, uint64_t lba, uint32_t count, void *buffer);
typedef int (*IO_BLOCK_FLUSH)(void *context);
typedef struct {
    uint64_t SectorCount;
    uint32_t SectorSize;
    uint32_t Flags;
    char     Name[32];
} IO_BLOCK_DEVICE_INFO;
int IoInitializeDiskClass(void);
int IoRegisterBlockDevice(const IO_BLOCK_DEVICE_INFO *info, IO_BLOCK_TRANSFER read_fn, IO_BLOCK_TRANSFER write_fn, IO_BLOCK_FLUSH flush_fn, void *context);
int IoUnregisterBlockDevice(int device_id);
int IoGetBlockDeviceInfo(int device_id, IO_BLOCK_DEVICE_INFO *info);
int IoReadBlocks(int device_id, uint64_t lba, uint32_t count, void *buffer);
int IoWriteBlocks(int device_id, uint64_t lba, uint32_t count, const void *buffer);
int IoFlushBlocks(int device_id);
