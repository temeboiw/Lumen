/* Win32 kernel-thread integration test. Run from the Lumen command prompt: w32thread.exe */
#include <stdint.h>
typedef void *HANDLE;
typedef uint32_t DWORD;
typedef int BOOL;
typedef uintptr_t SIZE_T;
typedef void *LPVOID;
#define IMP __declspec(dllimport)
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 0x102u
#define WAIT_FAILED 0xFFFFFFFFu
#define ERROR_INVALID_HANDLE 6u

typedef struct {
    void *DebugInfo;
    int32_t LockCount, RecursionCount;
    HANDLE OwningThread, LockSemaphore;
    uintptr_t SpinCount;
} CRITSEC;

IMP HANDLE GetStdHandle(DWORD);
IMP BOOL WriteFile(HANDLE,const void *,DWORD,DWORD *,void *);
IMP __attribute__((noreturn)) void ExitProcess(DWORD);
IMP DWORD GetLastError(void);
IMP void SetLastError(DWORD);
IMP DWORD GetCurrentThreadId(void);
IMP DWORD GetThreadId(HANDLE);
IMP HANDLE CreateThread(void *,SIZE_T,DWORD (*)(LPVOID),LPVOID,DWORD,DWORD *);
IMP DWORD WaitForSingleObject(HANDLE,DWORD);
IMP BOOL GetExitCodeThread(HANDLE,DWORD *);
IMP BOOL CloseHandle(HANDLE);
IMP DWORD TlsAlloc(void);
IMP BOOL TlsFree(DWORD);
IMP LPVOID TlsGetValue(DWORD);
IMP BOOL TlsSetValue(DWORD,LPVOID);
IMP DWORD FlsAlloc(void (*)(void *));
IMP BOOL FlsFree(DWORD);
IMP BOOL FlsSetValue(DWORD,LPVOID);
IMP void InitializeCriticalSection(CRITSEC *);
IMP void EnterCriticalSection(CRITSEC *);
IMP void LeaveCriticalSection(CRITSEC *);
IMP HANDLE CreateMutexW(void *,BOOL,const uint16_t *);
IMP BOOL ReleaseMutex(HANDLE);
IMP HANDLE CreateEventW(void *,BOOL,BOOL,const uint16_t *);
IMP BOOL SetEvent(HANDLE);
IMP void Sleep(DWORD);

__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");

static HANDLE out, mutex, event;
static CRITSEC cs;
static DWORD tls_index, fls_index;
static volatile uint32_t counter, fls_calls, failures;
static volatile uint32_t diag[24];
static void fail_at(uint32_t n) { __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED); if(n<24)__atomic_add_fetch(&diag[n],1,__ATOMIC_RELAXED); }
#define CHECK(n,expr) do { if(!(expr)) fail_at(n); } while(0)

static void put(const char *s) {
    DWORD n=0,w=0; while(s[n])n++; WriteFile(out,s,n,&w,0);
}
static void putu(uint32_t v) {
    char b[16]; int i=15; b[i]=0; do{b[--i]=(char)('0'+v%10);v/=10;}while(v); put(b+i);
}
static void fls_destructor(void *p) { if(p) __atomic_add_fetch(&fls_calls,1,__ATOMIC_RELAXED); }

static DWORD worker(LPVOID arg) {
    DWORD id=GetCurrentThreadId();
    CHECK(1,id!=0);
    CHECK(2,TlsSetValue(tls_index,arg));
    CHECK(3,TlsGetValue(tls_index)==arg);
    CHECK(4,FlsSetValue(fls_index,arg));
    CHECK(5,WaitForSingleObject(mutex,5000)==WAIT_OBJECT_0);
    EnterCriticalSection(&cs);
    for(uint32_t i=0;i<1000;i++) __atomic_add_fetch(&counter,1,__ATOMIC_RELAXED);
    LeaveCriticalSection(&cs);
    CHECK(6,ReleaseMutex(mutex));
    if(arg==(LPVOID)(uintptr_t)1) CHECK(7,SetEvent(event));
    Sleep(2);
    CHECK(8,TlsGetValue(tls_index)==arg);
    return 0;
}

void w32main(void) {
    out=GetStdHandle((DWORD)-11);
    put("Lumen Phase 1 thread test\n");
    tls_index=TlsAlloc(); fls_index=FlsAlloc(fls_destructor);
    InitializeCriticalSection(&cs);
    mutex=CreateMutexW(0,0,0);
    event=CreateEventW(0,1,0,0);
    CHECK(9,tls_index!=0xFFFFFFFFu && fls_index!=0xFFFFFFFFu && mutex && event);
    CHECK(10,TlsSetValue(tls_index,(LPVOID)(uintptr_t)0x1111));
    CHECK(11,WaitForSingleObject(mutex,0)==WAIT_OBJECT_0);

    DWORD id1=0,id2=0;
    HANDLE t1=CreateThread(0,0,worker,(LPVOID)(uintptr_t)1,0,&id1);
    HANDLE t2=CreateThread(0,0,worker,(LPVOID)(uintptr_t)2,0,&id2);
    CHECK(12,t1 && t2 && id1 && id2 && id1!=id2);
    Sleep(10);
    CHECK(13,ReleaseMutex(mutex));
    CHECK(14,WaitForSingleObject(event,5000)==WAIT_OBJECT_0);
    CHECK(15,!t1 || WaitForSingleObject(t1,5000)==WAIT_OBJECT_0);
    CHECK(16,!t2 || WaitForSingleObject(t2,5000)==WAIT_OBJECT_0);
    DWORD e1=0xFFFFFFFFu,e2=0xFFFFFFFFu;
    CHECK(17,!t1 || (GetExitCodeThread(t1,&e1)&&e1==0));
    CHECK(18,!t2 || (GetExitCodeThread(t2,&e2)&&e2==0));
    CHECK(19,!t1 || GetThreadId(t1)==id1);
    CHECK(20,!t2 || GetThreadId(t2)==id2);
    CHECK(21,TlsGetValue(tls_index)==(LPVOID)(uintptr_t)0x1111);
    CHECK(22,counter==2000);
    CHECK(23,fls_calls==2);

    if(t1) CloseHandle(t1);
    if(t2) CloseHandle(t2);
    if(t1) { SetLastError(0); CHECK(23,GetThreadId(t1)==0 && GetLastError()==ERROR_INVALID_HANDLE); }
    CHECK(23,TlsFree(tls_index)&&FlsFree(fls_index));
    CloseHandle(event); CloseHandle(mutex);

    put("threads=");putu((t1?1:0)+(t2?1:0));
    put(" counter=");putu(counter);
    put(" fls_destructors=");putu(fls_calls);
    put(" failures=");putu(failures);put("\n");
    for(DWORD i=1;i<24;i++) if(diag[i]) { put("  check ");putu(i);put("=");putu(diag[i]);put("\n"); }
    put(failures?"PHASE 1 THREAD TEST FAIL\n":"PHASE 1 THREAD TEST PASS\n");
    ExitProcess(failures?1:0);
}
