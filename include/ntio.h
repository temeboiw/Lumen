#pragma once
#include <stdint.h>
#include <stddef.h>

/* Pointer-width-correct NT user/kernel ABI structures shared by x64 and WOW64. */
typedef int32_t LUMEN_NTSTATUS;
typedef struct {
    uint16_t Length;
    uint16_t MaximumLength;
    uintptr_t Buffer;
} LUMEN_UNICODE_STRING;
typedef struct {
    uint32_t Length;
    uintptr_t RootDirectory;
    uintptr_t ObjectName;
    uint32_t Attributes;
    uintptr_t SecurityDescriptor;
    uintptr_t SecurityQualityOfService;
} LUMEN_OBJECT_ATTRIBUTES;
typedef struct {
    union {
        LUMEN_NTSTATUS Status;
        uintptr_t Pointer;
    };
    uintptr_t Information;
} LUMEN_IO_STATUS_BLOCK;

#define LUMEN_OBJ_CASE_INSENSITIVE 0x00000040u
#define LUMEN_FILE_SHARE_READ      0x00000001u
#define LUMEN_FILE_SHARE_WRITE     0x00000002u
#define LUMEN_FILE_SHARE_DELETE    0x00000004u
#define LUMEN_FILE_SUPERSEDE       0u
#define LUMEN_FILE_OPEN            1u
#define LUMEN_FILE_CREATE          2u
#define LUMEN_FILE_OPEN_IF         3u
#define LUMEN_FILE_OVERWRITE       4u
#define LUMEN_FILE_OVERWRITE_IF    5u
#define LUMEN_FILE_DIRECTORY_FILE  0x00000001u
#define LUMEN_FILE_NON_DIRECTORY_FILE 0x00000040u

#if UINTPTR_MAX == UINT64_MAX
_Static_assert(sizeof(LUMEN_UNICODE_STRING)==16, "x64 UNICODE_STRING ABI");
_Static_assert(sizeof(LUMEN_OBJECT_ATTRIBUTES)==48, "x64 OBJECT_ATTRIBUTES ABI");
_Static_assert(sizeof(LUMEN_IO_STATUS_BLOCK)==16, "x64 IO_STATUS_BLOCK ABI");
#elif UINTPTR_MAX == UINT32_MAX
_Static_assert(sizeof(LUMEN_UNICODE_STRING)==8, "x86 UNICODE_STRING ABI");
_Static_assert(sizeof(LUMEN_OBJECT_ATTRIBUTES)==24, "x86 OBJECT_ATTRIBUTES ABI");
_Static_assert(sizeof(LUMEN_IO_STATUS_BLOCK)==8, "x86 IO_STATUS_BLOCK ABI");
#else
#error Unsupported pointer width for NT ABI
#endif
