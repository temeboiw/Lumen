#pragma once
/* Minimal self-contained UEFI definitions (no gnu-efi / EDK2 needed). */
#include <stdint.h>
#include <stddef.h>

#if defined(__x86_64__) && defined(__clang__)
#define EFIAPI __attribute__((ms_abi))
#else
#define EFIAPI
#endif

typedef uint64_t EFI_STATUS;
typedef uint64_t UINTN;
typedef uint16_t CHAR16;
typedef void *EFI_HANDLE;
typedef uint32_t UINT32;

#define EFI_ERR(x) (0x8000000000000000ULL | (x))
#define EFI_SUCCESS 0
#define EFI_BUFFER_TOO_SMALL EFI_ERR(5)

typedef struct { uint32_t d1; uint16_t d2, d3; uint8_t d4[8]; } EFI_GUID;

typedef struct { uint64_t Signature; uint32_t Revision, HeaderSize, CRC32, Reserved; } EFI_TABLE_HEADER;

typedef struct EFI_TEXT_OUT {
    void *Reset;
    EFI_STATUS (EFIAPI *OutputString)(struct EFI_TEXT_OUT *, CHAR16 *);
    void *TestString, *QueryMode, *SetMode;
    EFI_STATUS (EFIAPI *SetAttribute)(struct EFI_TEXT_OUT *, UINTN);
    EFI_STATUS (EFIAPI *ClearScreen)(struct EFI_TEXT_OUT *);
    void *SetCursorPosition, *EnableCursor, *Mode;
} EFI_TEXT_OUT;

typedef struct { uint32_t Type, Pad; uint64_t PhysicalStart, VirtualStart, NumberOfPages, Attribute; } EFI_MEMORY_DESCRIPTOR;

enum { AllocateAnyPages = 0, AllocateMaxAddress, AllocateAddress };
enum { EfiReservedMemoryType = 0, EfiLoaderCode, EfiLoaderData, EfiBootServicesCode, EfiBootServicesData,
       EfiRuntimeServicesCode, EfiRuntimeServicesData, EfiConventionalMemory, EfiUnusableMemory,
       EfiACPIReclaimMemory, EfiACPIMemoryNVS, EfiMemoryMappedIO, EfiMemoryMappedIOPortSpace, EfiPalCode,
       EfiPersistentMemory };

typedef struct {
    EFI_TABLE_HEADER Hdr;
    void *RaiseTPL, *RestoreTPL;
    EFI_STATUS (EFIAPI *AllocatePages)(int, int, UINTN, uint64_t *);
    EFI_STATUS (EFIAPI *FreePages)(uint64_t, UINTN);
    EFI_STATUS (EFIAPI *GetMemoryMap)(UINTN *, EFI_MEMORY_DESCRIPTOR *, UINTN *, UINTN *, UINT32 *);
    void *AllocatePool, *FreePool;
    void *CreateEvent, *SetTimer, *WaitForEvent, *SignalEvent, *CloseEvent, *CheckEvent;
    void *InstallProtocolInterface, *ReinstallProtocolInterface, *UninstallProtocolInterface;
    EFI_STATUS (EFIAPI *HandleProtocol)(EFI_HANDLE, EFI_GUID *, void **);
    void *Reserved, *RegisterProtocolNotify, *LocateHandle;
    EFI_STATUS (EFIAPI *LocateDevicePath)(EFI_GUID *, void **, EFI_HANDLE *);
    void *InstallConfigurationTable;
    void *LoadImage, *StartImage, *Exit, *UnloadImage;
    EFI_STATUS (EFIAPI *ExitBootServices)(EFI_HANDLE, UINTN);
    void *GetNextMonotonicCount;
    EFI_STATUS (EFIAPI *Stall)(UINTN);
    EFI_STATUS (EFIAPI *SetWatchdogTimer)(UINTN, uint64_t, UINTN, CHAR16 *);
    void *ConnectController, *DisconnectController, *OpenProtocol, *CloseProtocol, *OpenProtocolInformation;
    void *ProtocolsPerHandle; EFI_STATUS (EFIAPI *LocateHandleBuffer)(uint32_t, EFI_GUID *, void *, UINTN *, EFI_HANDLE **);
    EFI_STATUS (EFIAPI *LocateProtocol)(EFI_GUID *, void *, void **);
    void *InstallMultipleProtocolInterfaces, *UninstallMultipleProtocolInterfaces;
    void *CalculateCrc32, *CopyMem, *SetMem, *CreateEventEx;
} EFI_BOOT_SERVICES;

typedef struct { EFI_GUID VendorGuid; void *VendorTable; } EFI_CONFIGURATION_TABLE;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    CHAR16 *FirmwareVendor;
    uint32_t FirmwareRevision;
    EFI_HANDLE ConsoleInHandle; void *ConIn;
    EFI_HANDLE ConsoleOutHandle; EFI_TEXT_OUT *ConOut;
    EFI_HANDLE StandardErrorHandle; void *StdErr;
    void *RuntimeServices;
    EFI_BOOT_SERVICES *BootServices;
    UINTN NumberOfTableEntries;
    EFI_CONFIGURATION_TABLE *ConfigurationTable;
} EFI_SYSTEM_TABLE;

typedef struct {
    uint32_t Revision; uint32_t _pad;
    EFI_HANDLE ParentHandle; EFI_SYSTEM_TABLE *SystemTable; EFI_HANDLE DeviceHandle;
} EFI_LOADED_IMAGE_PROTOCOL;

typedef struct EFI_FILE_PROTOCOL {
    uint64_t Revision;
    EFI_STATUS (EFIAPI *Open)(struct EFI_FILE_PROTOCOL *, struct EFI_FILE_PROTOCOL **, CHAR16 *, uint64_t, uint64_t);
    EFI_STATUS (EFIAPI *Close)(struct EFI_FILE_PROTOCOL *);
    void *Delete;
    EFI_STATUS (EFIAPI *Read)(struct EFI_FILE_PROTOCOL *, UINTN *, void *);
    void *Write, *GetPosition, *SetPosition;
    EFI_STATUS (EFIAPI *GetInfo)(struct EFI_FILE_PROTOCOL *, EFI_GUID *, UINTN *, void *);
    void *SetInfo, *Flush;
} EFI_FILE_PROTOCOL;

typedef struct EFI_SFS {
    uint64_t Revision;
    EFI_STATUS (EFIAPI *OpenVolume)(struct EFI_SFS *, EFI_FILE_PROTOCOL **);
} EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;

typedef struct { uint64_t Size, FileSize, PhysicalSize; uint8_t Times[48]; uint64_t Attribute; CHAR16 FileName[1]; } EFI_FILE_INFO;


/* UEFI Block I/O and handle discovery used by the read-only NTFS boot path. */
typedef struct EFI_BLOCK_IO_MEDIA {
    uint32_t MediaId;
    uint8_t RemovableMedia, MediaPresent, LogicalPartition, ReadOnly, WriteCaching;
    uint32_t BlockSize, IoAlign;
    uint64_t LastBlock;
    uint64_t LowestAlignedLba;
    uint32_t LogicalBlocksPerPhysicalBlock, OptimalTransferLengthGranularity;
} EFI_BLOCK_IO_MEDIA;
typedef struct EFI_BLOCK_IO {
    uint64_t Revision;
    EFI_STATUS (EFIAPI *Reset)(struct EFI_BLOCK_IO *, uint8_t);
    EFI_STATUS (EFIAPI *ReadBlocks)(struct EFI_BLOCK_IO *, uint32_t, uint64_t, UINTN, void *);
    EFI_STATUS (EFIAPI *WriteBlocks)(struct EFI_BLOCK_IO *, uint32_t, uint64_t, UINTN, void *);
    EFI_STATUS (EFIAPI *FlushBlocks)(struct EFI_BLOCK_IO *);
    EFI_BLOCK_IO_MEDIA *Media;
} EFI_BLOCK_IO;
typedef EFI_STATUS (EFIAPI *EFI_LOCATE_HANDLE_BUFFER)(uint32_t, EFI_GUID *, void *, UINTN *, EFI_HANDLE **);
#define EFI_LOCATE_BY_PROTOCOL 2u

typedef struct { uint32_t Version, HorizontalResolution, VerticalResolution, PixelFormat; uint32_t PixelInfo[4]; uint32_t PixelsPerScanLine; } EFI_GOP_MODE_INFO;
typedef struct { uint32_t MaxMode, Mode; EFI_GOP_MODE_INFO *Info; UINTN SizeOfInfo; uint64_t FrameBufferBase; UINTN FrameBufferSize; } EFI_GOP_MODE;
typedef struct EFI_GOP {
    EFI_STATUS (EFIAPI *QueryMode)(struct EFI_GOP *, uint32_t, UINTN *, EFI_GOP_MODE_INFO **);
    EFI_STATUS (EFIAPI *SetMode)(struct EFI_GOP *, uint32_t);
    void *Blt;
    EFI_GOP_MODE *Mode;
} EFI_GRAPHICS_OUTPUT_PROTOCOL;

typedef struct { uint8_t Type, SubType, Length[2]; } EFI_DEVICE_PATH_NODE;

#if defined(__x86_64__)
_Static_assert(offsetof(EFI_BLOCK_IO, Media) == 40, "UEFI Block I/O Media offset");
_Static_assert(offsetof(EFI_BLOCK_IO_MEDIA, BlockSize) == 12, "UEFI media BlockSize offset");
_Static_assert(offsetof(EFI_BLOCK_IO_MEDIA, LastBlock) == 24, "UEFI media LastBlock offset");
#endif
