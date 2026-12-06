/* Lumen's freestanding I386 ntdll compatibility surface.
 * This is a deliberately small native runtime, not Microsoft's ntdll.
 */
#include <stdint.h>
#include <stddef.h>
#include "../include/abi.h"

typedef uint32_t ULONG, DWORD, BOOL, NTSTATUS, HANDLE, SIZE_T;
typedef uint16_t WCHAR, WORD;
typedef struct { WORD Length, MaximumLength; uint32_t Buffer; } UNICODE_STRING;
typedef struct { NTSTATUS ExitStatus; uint32_t PebBaseAddress, AffinityMask; int32_t BasePriority; uint32_t UniqueProcessId, InheritedFromUniqueProcessId; } PROCESS_BASIC_INFORMATION;
#define EXPORT __declspec(dllexport) __attribute__((stdcall))
#define STATUS_SUCCESS 0
#define STATUS_NOT_IMPLEMENTED ((NTSTATUS)0xC0000002u)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000Du)
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xC0000004u)
#define STATUS_TIMEOUT ((NTSTATUS)0x00000102u)

static int32_t sc(uint32_t n, uint32_t a, uint32_t b, uint32_t c) {
    uint32_t r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory", "cc");
    return (int32_t)r;
}
static void *copy(void *d,const void *s,SIZE_T n){uint8_t *a=d;const uint8_t*b=s;while(n--)*a++=*b++;return d;}
static void zero(void *d,SIZE_T n){uint8_t*a=d;while(n--)*a++=0;}
static uint32_t peb(void){uint32_t p=0;__asm__ volatile("movl %%fs:0x30,%0":"=r"(p));return p;}
static uint32_t teb(void){uint32_t p=0;__asm__ volatile("movl %%fs:0x18,%0":"=r"(p));return p;}

EXPORT uint32_t RtlGetCurrentPeb(void){return peb();}
EXPORT uint32_t RtlGetCurrentTeb(void){return teb();}
EXPORT void RtlInitUnicodeString(UNICODE_STRING *dst,const WCHAR *src){
    if(!dst)return;dst->Length=0;dst->MaximumLength=0;dst->Buffer=(uint32_t)(uintptr_t)src;
    if(src){uint32_t n=0;while(src[n]&&n<32766)n++;dst->Length=(WORD)(n*2);dst->MaximumLength=(WORD)((n+1)*2);}
}
EXPORT NTSTATUS RtlGetVersion(void *v){
    if(!v)return STATUS_INVALID_PARAMETER;
    uint32_t *p=v;
    if(p[0]<sizeof(uint32_t)*5)return STATUS_INFO_LENGTH_MISMATCH;
    p[1]=10;p[2]=0;p[3]=19045;p[4]=2;return STATUS_SUCCESS;
}
EXPORT NTSTATUS NtTerminateProcess(HANDLE process,NTSTATUS status){
    (void)process;sc(SYS_EXIT,(uint32_t)status,0,0);for(;;){}
}
EXPORT NTSTATUS NtDelayExecution(BOOL alertable,const int64_t *interval){
    (void)alertable;if(!interval)return STATUS_INVALID_PARAMETER;
    int64_t v=*interval;if(v<0)v=-v;
    uint32_t ms=(uint32_t)(v/10000);sc(SYS_SLEEP,ms,0,0);return STATUS_SUCCESS;
}
EXPORT NTSTATUS NtQueryInformationProcess(HANDLE process,ULONG cls,void *out,ULONG len,ULONG *retlen){
    (void)process;
    if(cls==0){
        if(!out||len<sizeof(PROCESS_BASIC_INFORMATION))return STATUS_INFO_LENGTH_MISMATCH;
        zero(out,sizeof(PROCESS_BASIC_INFORMATION));((PROCESS_BASIC_INFORMATION*)out)->PebBaseAddress=peb();
        ((PROCESS_BASIC_INFORMATION*)out)->UniqueProcessId=(uint32_t)sc(SYS_GETPID,0,0,0);
        if(retlen)*retlen=sizeof(PROCESS_BASIC_INFORMATION);return STATUS_SUCCESS;
    }
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT NTSTATUS NtClose(HANDLE h){(void)h;return STATUS_SUCCESS;}
EXPORT NTSTATUS NtWaitForSingleObject(HANDLE h,BOOL alertable,const int64_t *timeout){
    (void)h;(void)alertable;if(timeout){int64_t v=*timeout;if(v<0)v=-v;sc(SYS_SLEEP,(uint32_t)(v/10000),0,0);return STATUS_TIMEOUT;}return STATUS_NOT_IMPLEMENTED;
}
static uintptr_t heap_cursor,heap_end;
EXPORT void *RtlAllocateHeap(HANDLE heap,ULONG flags,SIZE_T size){
    (void)heap;size=(size+15)&~15u;if(!size)return 0;
    if(!heap_cursor||heap_cursor+size>heap_end){
        uint32_t need=(size<65536?65536:(size+4095)&~4095u);
        int32_t old=sc(SYS_SBRK,need,0,0);if(old<=0)return 0;
        heap_cursor=(uintptr_t)(uint32_t)old;heap_end=heap_cursor+need;
    }
    void *p=(void*)heap_cursor;heap_cursor+=size;if(flags&8)zero(p,size);return p;
}
EXPORT BOOL RtlFreeHeap(HANDLE heap,ULONG flags,void *p){(void)heap;(void)flags;(void)p;return 1;}
EXPORT NTSTATUS RtlEnterCriticalSection(void *cs){(void)cs;return STATUS_SUCCESS;}
EXPORT NTSTATUS RtlLeaveCriticalSection(void *cs){(void)cs;return STATUS_SUCCESS;}
EXPORT NTSTATUS RtlInitializeCriticalSection(void *cs){if(cs)zero(cs,24);return STATUS_SUCCESS;}
EXPORT void RtlRaiseStatus(NTSTATUS status){sc(SYS_EXIT,(uint32_t)status,0,0);for(;;){}}
EXPORT NTSTATUS NtQuerySystemInformation(ULONG cls,void *out,ULONG len,ULONG *retlen){
    (void)cls;(void)out;(void)len;if(retlen)*retlen=0;return STATUS_NOT_IMPLEMENTED;
}
