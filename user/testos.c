/* testos.exe: Win32 API memory-manager regression test for Lumen. */
#include <stdint.h>
#include <stddef.h>

typedef void *HANDLE;
typedef uint32_t DWORD;
typedef uintptr_t SIZE_T;
typedef int BOOL;
typedef void *LPVOID;
#define IMP __declspec(dllimport)
#define MEM_COMMIT 0x1000u
#define MEM_RESERVE 0x2000u
#define PAGE_READWRITE 0x04u
#define MEM_DECOMMIT 0x4000u

typedef struct {
    uint16_t arch, reserved;
    DWORD page_size;
    uintptr_t min_address, max_address, affinity_mask;
    DWORD processors, processor_type, allocation_granularity;
    uint16_t level, revision;
} SYSTEM_INFO;

IMP HANDLE GetStdHandle(DWORD);
IMP BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
IMP __attribute__((noreturn)) void ExitProcess(DWORD);
IMP DWORD GetLastError(void);
IMP void GetSystemInfo(SYSTEM_INFO *);
IMP LPVOID VirtualAlloc(LPVOID, SIZE_T, DWORD, DWORD);
IMP BOOL VirtualFree(LPVOID, SIZE_T, DWORD);
IMP HANDLE GetProcessHeap(void);
IMP LPVOID HeapAlloc(HANDLE, DWORD, SIZE_T);
IMP SIZE_T HeapSize(HANDLE, DWORD, const void *);
IMP BOOL HeapFree(HANDLE, DWORD, LPVOID);

__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");

static HANDLE output;
static DWORD checks, failures;
static void put(const char *s) { DWORD n=0,w=0; while(s[n])n++; WriteFile(output,s,n,&w,0); }
static void putn(uint32_t v) { char b[16]; int i=15; b[i]=0; do{b[--i]=(char)('0'+v%10);v/=10;}while(v);put(b+i); }
static void check(int ok,const char *name) { checks++; if(!ok){failures++;put("FAIL: ");put(name);put(" last-error=");putn(GetLastError());put("\n");} }

void w32main(void) {
    output=GetStdHandle((DWORD)-11);
    put("testos.exe - Lumen MM v2 Win32 memory test\n");
    SYSTEM_INFO si; GetSystemInfo(&si);
    check(si.page_size==4096,"GetSystemInfo page size is 4096");
    check(si.allocation_granularity==65536,"allocation granularity is 64 KiB");
    check(si.processors==1,"single-processor kernel contract");

    uint8_t *a=(uint8_t *)VirtualAlloc(0,256u*1024u,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    uint8_t *b=(uint8_t *)VirtualAlloc(0,96u*1024u,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    check(a!=0 && b!=0,"VirtualAlloc returns two committed regions");
    check(a && (((uintptr_t)a&4095u)==0),"first region is page aligned");
    check(b && (((uintptr_t)b&4095u)==0),"second region is page aligned");
    check(a && b && (a+256u*1024u<=b || b+96u*1024u<=a),"allocations do not overlap");
    if(a) {
        for(uint32_t p=0;p<256u*1024u;p+=4096u){a[p]=(uint8_t)(p>>12);a[p+4095u]=(uint8_t)~(p>>12);}
        int good=1; for(uint32_t p=0;p<256u*1024u;p+=4096u) if(a[p]!=(uint8_t)(p>>12)||a[p+4095u]!=(uint8_t)~(p>>12)){good=0;break;}
        check(good,"every allocated page is independently writable and readable");
    }
    if(b) {
        for(uint32_t i=0;i<96u*1024u;i++) b[i]=(uint8_t)(i*13u+7u);
        int good=1; for(uint32_t i=0;i<96u*1024u;i++) if(b[i]!=(uint8_t)(i*13u+7u)){good=0;break;}
        check(good,"second region retains its contents");
    }

    check(a && VirtualFree(a,256u*1024u,MEM_DECOMMIT),"VirtualFree decommits the first region and returns its pages");
    check(a && !VirtualFree(a,4096u,MEM_DECOMMIT) && GetLastError()==87,"double decommit is rejected");
    check(b && VirtualFree(b,96u*1024u,MEM_DECOMMIT),"VirtualFree decommits the second region");

    HANDLE heap=GetProcessHeap();
    uint8_t *h=(uint8_t *)HeapAlloc(heap,0,32768);
    check(heap!=0 && h!=0,"HeapAlloc allocates from process heap");
    if(h) {
        int zero=1; for(uint32_t i=0;i<32768;i++) if(h[i]){zero=0;break;}
        check(zero,"HEAP_ZERO_MEMORY clears allocation");
        for(uint32_t i=0;i<32768;i++) h[i]=(uint8_t)(i^0xA5u);
        int good=1; for(uint32_t i=0;i<32768;i++) if(h[i]!=(uint8_t)(i^0xA5u)){good=0;break;}
        check(good,"heap allocation survives full-buffer read/write");
        check(HeapSize(heap,0,h)>=32768,"HeapSize reports the allocation size");
        check(HeapFree(heap,0,h),"HeapFree accepts a valid heap allocation");
    }
    check(HeapAlloc((HANDLE)(uintptr_t)0xBAD,0,64)==0,"invalid heap handle is rejected");
    put("checks=");putn(checks);put(" failures=");putn(failures);put("\n");
    put(failures?"TESTOS MM TEST FAIL\n":"TESTOS MM TEST PASS\n");
    ExitProcess(failures?1:0);
}
