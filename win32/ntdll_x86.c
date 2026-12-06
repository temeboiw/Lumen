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
/* Convert Windows 100-ns timeouts without 64-bit division: the
 * freestanding I386 link intentionally has no compiler-rt __aulldiv. */
static uint32_t nt_timeout_ms(int64_t value) {
    uint64_t n = value < 0 ? (uint64_t)(-(value + 1)) + 1u : (uint64_t)value;
    uint32_t remainder = 0, quotient = 0;
    int overflow = 0;
    for (int bit = 63; bit >= 0; --bit) {
        remainder = (remainder << 1) | (uint32_t)((n >> bit) & 1u);
        if (remainder >= 10000u) {
            remainder -= 10000u;
            if (bit >= 32) overflow = 1;
            else quotient |= (uint32_t)1u << bit;
        }
    }
    return overflow ? 0xFFFFFFFFu : quotient;
}
EXPORT NTSTATUS NtDelayExecution(BOOL alertable,const int64_t *interval){
    (void)alertable;if(!interval)return STATUS_INVALID_PARAMETER;
    sc(SYS_SLEEP,nt_timeout_ms(*interval),0,0);return STATUS_SUCCESS;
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
    (void)h;(void)alertable;if(timeout){sc(SYS_SLEEP,nt_timeout_ms(*timeout),0,0);return STATUS_TIMEOUT;}return STATUS_NOT_IMPLEMENTED;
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
static int wlower(WCHAR c){return c>='A'&&c<='Z'?c+32:c;}
static int weq(const WCHAR *a,const WCHAR *b){if(!a||!b)return 0;while(*a&&*b&&wlower(*a)==wlower(*b)){a++;b++;}return !*a&&!*b;}
EXPORT NTSTATUS LdrGetDllHandle(const WCHAR *path,ULONG *flags,const UNICODE_STRING *name,HANDLE *out){
    (void)path;(void)flags;if(!name||!out||!name->Buffer)return STATUS_INVALID_PARAMETER;
    uint32_t p=peb(),ldr=0,head,node;if(!p)return STATUS_INVALID_PARAMETER;
    copy(&ldr,(const void *)(uintptr_t)(p+0x0C),4);if(!ldr)return STATUS_INVALID_PARAMETER;
    head=ldr+0x0C;copy(&node,(const void *)(uintptr_t)head,4);
    for(uint32_t guard=0;node&&node!=head&&guard<32;guard++){
        uint32_t base=0,np=0;uint16_t len=0;
        copy(&base,(const void *)(uintptr_t)(node+0x18),4);
        copy(&len,(const void *)(uintptr_t)(node+0x2C),2);
        copy(&np,(const void *)(uintptr_t)(node+0x30),4);
        if(np&&len==name->Length&&len<256){WCHAR tmp[128];copy(tmp,(const void *)(uintptr_t)np,len);tmp[len/2]=0;
            if(weq(tmp,(const WCHAR *)(uintptr_t)name->Buffer)){*out=base;return STATUS_SUCCESS;}}
        copy(&node,(const void *)(uintptr_t)node,4);
    }
    return (NTSTATUS)0xC0000135u;
}
typedef struct { uint16_t Length, MaximumLength; uint32_t Buffer; } ANSI_STRING;
typedef struct { uint32_t characteristics,timestamp;uint16_t major,minor;uint32_t name,base,nfunc,nname,funcs,names,ords; } NTDLL_EXPORTS;
EXPORT NTSTATUS LdrGetProcedureAddress(HANDLE module,const ANSI_STRING *name,ULONG ordinal,void **out){
    if(!module||!out)return STATUS_INVALID_PARAMETER;
    uint32_t base=(uint32_t)module,lfanew=0,sig=0;
    copy(&lfanew,(const void *)(uintptr_t)(base+0x3C),4);
    if(lfanew>0x1000)return STATUS_INVALID_PARAMETER;
    copy(&sig,(const void *)(uintptr_t)(base+lfanew),4);if(sig!=0x4550)return STATUS_INVALID_PARAMETER;
    uint32_t erva=0;copy(&erva,(const void *)(uintptr_t)(base+lfanew+24+96),4);if(!erva)return (NTSTATUS)0xC0000139u;
    NTDLL_EXPORTS ex;copy(&ex,(const void *)(uintptr_t)(base+erva),sizeof ex);
    uint32_t idx=0;
    if(name&&name->Buffer&&name->Length){uint32_t names=base+ex.names,ords=base+ex.ords,found=0;
        for(uint32_t i=0;i<ex.nname&&i<65536;i++){uint32_t nr;uint16_t oi;copy(&nr,(const void *)(uintptr_t)(names+i*4),4);copy(&oi,(const void *)(uintptr_t)(ords+i*2),2);
            const char *a=(const char *)(uintptr_t)(base+nr),*b=(const char *)(uintptr_t)name->Buffer;uint32_t j=0;
            while(j<name->Length&&a[j]&&a[j]==b[j])j++;if(j==name->Length&&!a[j]){idx=oi;found=1;break;}}
        if(!found)return (NTSTATUS)0xC0000139u;
    }else{if(ordinal<ex.base||ordinal-ex.base>=ex.nfunc)return (NTSTATUS)0xC0000139u;idx=ordinal-ex.base;}
    uint32_t rva;copy(&rva,(const void *)(uintptr_t)(base+ex.funcs+idx*4),4);
    if(!rva)return (NTSTATUS)0xC0000139u;*out=(void *)(uintptr_t)(base+rva);return STATUS_SUCCESS;
}
EXPORT NTSTATUS LdrLoadDll(const WCHAR *path,ULONG *flags,const UNICODE_STRING *name,HANDLE *out){
    (void)path;(void)flags;(void)name;(void)out;return STATUS_NOT_IMPLEMENTED;
}
EXPORT NTSTATUS NtQuerySystemInformation(ULONG cls,void *out,ULONG len,ULONG *retlen){
    (void)cls;(void)out;(void)len;if(retlen)*retlen=0;return STATUS_NOT_IMPLEMENTED;
}
