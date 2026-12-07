/* Phase 2 x86 C++ establisher and unwind ABI regression test. Run: w32eh.exe */
#include <stdint.h>
typedef uint32_t DWORD;
typedef void *HANDLE;
#define IMP __declspec(dllimport)
#define CDECL __attribute__((cdecl))
#define STDCALL __attribute__((stdcall))

typedef struct { DWORD previous, handler; } SEH_FRAME;
typedef struct {
    DWORD code, flags, nested_record, address, parameter_count;
    uintptr_t information[15];
} EXCEPTION_RECORD;
typedef struct { DWORD opaque[0xB5]; } CONTEXT;
static EXCEPTION_RECORD ntdll_record;
static CONTEXT ntdll_context;

IMP HANDLE STDCALL GetStdHandle(DWORD);
IMP int STDCALL WriteFile(HANDLE,const void *,DWORD,DWORD *,void *);
IMP void STDCALL RaiseException(DWORD,DWORD,DWORD,const uintptr_t *);
IMP void STDCALL RtlUnwind(void *,void *,EXCEPTION_RECORD *,void *);
IMP int STDCALL RtlDispatchException(EXCEPTION_RECORD *,CONTEXT *);
IMP __attribute__((noreturn)) void STDCALL ExitProcess(DWORD);

__asm__(".text\n.globl _w32start\n_w32start:\n andl $-16,%esp\n subl $12,%esp\n call _w32main\n ud2\n");

static volatile DWORD caught, unwind_calls, failures, expected_esp, expected_unwind_esp;
static volatile DWORD cpp_gs_seen, cpp_gs_unwind_seen, expected_establisher;
static volatile DWORD target_unwind_failure;
static volatile DWORD target_unwind_failure;
static HANDLE output;

static void put(const char *s) {
    DWORD n=0,w=0; while(s[n])n++;
    WriteFile(output,s,n,&w,0);
}
static DWORD fs_head(void) {
    DWORD v; __asm__ volatile("movl %%fs:0,%0":"=r"(v)); return v;
}
static void fs_set(DWORD v) {
    __asm__ volatile("movl %0,%%fs:0"::"r"(v):"memory");
}
__attribute__((used,noinline)) static void CDECL gs_cookie_probe(void) { }
__attribute__((used,noinline)) static int CDECL cpp_gs_probe_body(EXCEPTION_RECORD *rec,void *establisher,
                                   CONTEXT *context,DWORD *dispatcher) {
    (void)rec;(void)context;(void)dispatcher;
    if((DWORD)(uintptr_t)establisher!=expected_establisher)
        __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED);
    if(rec->flags&2u) {
        __atomic_add_fetch(&cpp_gs_unwind_seen,1,__ATOMIC_RELAXED);
        return 1; /* ExceptionContinueSearch during unwind */
    }
    __atomic_add_fetch(&cpp_gs_seen,1,__ATOMIC_RELAXED);
    return 0; /* ExceptionContinueExecution */
}
extern void cpp_gs_probe_handler(void);
extern void cpp_plain_probe_handler(void);
__asm__(
".text\n"
".globl _cpp_gs_probe_handler\n"
"_cpp_gs_probe_handler:\n"
"  nop\n"
"  nop\n"
"  movl 8(%esp),%edx\n"
"  leal 12(%edx),%eax\n"
"  movl -44(%edx),%ecx\n"
"  xorl %eax,%ecx\n"
"  call _gs_cookie_probe\n"
"  movl $0,%eax\n"
"  jmp _cpp_gs_probe_body\n"
".globl _cpp_plain_probe_handler\n"
"_cpp_plain_probe_handler:\n"
"  movl $0,%eax\n"
"  jmp _cpp_gs_probe_body\n"
);
static int CDECL test_handler(EXCEPTION_RECORD *rec,SEH_FRAME *frame,
                              CONTEXT *context,DWORD *dispatcher) {
    if(!context || ((const DWORD *)context)[49] !=
       ((rec->flags&2u) ? expected_unwind_esp : expected_esp))
        __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED);
    if(!dispatcher || *dispatcher!=(DWORD)(uintptr_t)frame) {
        __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED);
        return 0;
    }
    if(rec->flags&2u) {
        __atomic_add_fetch(&unwind_calls,1,__ATOMIC_RELAXED);
        return 1; /* ExceptionContinueSearch */
    }
    if(rec->code==0xE06D7363u && rec->parameter_count==3 &&
       rec->information[0]==0x19930520u) {
        __atomic_add_fetch(&caught,1,__ATOMIC_RELAXED);
        return 0; /* ExceptionContinueExecution */
    }
    return 1; /* ExceptionContinueSearch */
}
void invoke_unwind(void *frame,void *ip,void *value) {
    RtlUnwind(frame,ip,0,value);
}
extern int target_unwind_test(void);
__asm__(
".text\n"
".globl _target_unwind_test\n"
"_target_unwind_test:\n"
"  pushl %ebx\n"
"  pushl %esi\n"
"  pushl %edi\n"
"  pushl %ebp\n"
"  movl %esp,%ebp\n"
"  movl %ebp,_expected_establisher\n"
"  subl $16,%esp\n"
"  movl %fs:0,%eax\n"
"  movl %eax,-12(%ebp)\n"
"  movl $_cpp_gs_probe_handler,-8(%ebp)\n"
"  movl $-1,-4(%ebp)\n"
"  leal -16(%ebp),%ecx\n"
"  movl %ecx,-16(%ebp)\n"
"  leal -12(%ebp),%eax\n"
"  movl %eax,%fs:0\n"
"  addl $12,%eax\n"
"  movl $0x11223344,%ebx\n"
"  movl $0x22334455,%esi\n"
"  movl $0x33445566,%edi\n"
"  pushl $0x12345678\n"
"  pushl $.Ltarget_unwind_landing\n"
"  pushl %eax\n"
"  call _invoke_unwind\n"
"  ud2\n"
".Ltarget_unwind_landing:\n"
"  cmpl $0x12345678,%eax\n"
"  jne .Ltarget_unwind_fail_eax\n"
"  leal -16(%ebp),%ecx\n"
"  cmpl %ecx,%esp\n"
"  jne .Ltarget_unwind_fail_esp\n"
"  cmpl $0x11223344,%ebx\n"
"  jne .Ltarget_unwind_fail_ebx\n"
"  cmpl $0x22334455,%esi\n"
"  jne .Ltarget_unwind_fail_esi\n"
"  cmpl $0x33445566,%edi\n"
"  jne .Ltarget_unwind_fail_edi\n"
"  movl -12(%ebp),%eax\n"
"  movl %eax,%fs:0\n"
"  movl $1,%eax\n"
"  leave\n"
"  popl %edi\n"
"  popl %esi\n"
"  popl %ebx\n"
"  ret\n"
".Ltarget_unwind_fail_eax:\\n"
"  movl $1,_target_unwind_failure\\n"
"  jmp .Ltarget_unwind_fail_common\\n"
".Ltarget_unwind_fail_esp:\\n"
"  movl $2,_target_unwind_failure\\n"
"  jmp .Ltarget_unwind_fail_common\\n"
".Ltarget_unwind_fail_ebx:\\n"
"  movl $3,_target_unwind_failure\\n"
"  jmp .Ltarget_unwind_fail_common\\n"
".Ltarget_unwind_fail_esi:\\n"
"  movl $4,_target_unwind_failure\\n"
"  jmp .Ltarget_unwind_fail_common\\n"
".Ltarget_unwind_fail_edi:\\n"
"  movl $5,_target_unwind_failure\\n"
".Ltarget_unwind_fail_common:\\n"
"  movl -12(%ebp),%eax\n"
"  movl %eax,%fs:0\n"
"  xorl %eax,%eax\n"
"  leave\n"
"  popl %edi\n"
"  popl %esi\n"
"  popl %ebx\n"
"  ret\n"
);
void w32main(void) {
    output=GetStdHandle((DWORD)-11);
    DWORD previous=fs_head();
    SEH_FRAME frames[2];
    frames[0].previous=(DWORD)(uintptr_t)&frames[1];
    frames[0].handler=(DWORD)(uintptr_t)test_handler;
    frames[1].previous=previous;
    frames[1].handler=(DWORD)(uintptr_t)test_handler;
    fs_set((DWORD)(uintptr_t)&frames[0]);

    uintptr_t args[3]={0x19930520u,0x12345000u,0x23456000u};
    __asm__ volatile("movl %%esp,%0":"=r"(expected_esp));
    RaiseException(0xE06D7363u,0,3,args);
    if(caught!=1) __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED);

    __asm__ volatile("movl %%esp,%0":"=r"(expected_unwind_esp));
    RtlUnwind(&frames[1],0,0,0);
    if(unwind_calls!=1 || fs_head()!=(DWORD)(uintptr_t)&frames[1])
        __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED);
    fs_set(previous);
    DWORD checkpoint=failures;
    target_unwind_failure=0;
    if(!target_unwind_test()) {
        __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED);
        if(target_unwind_failure==1) put("FAIL: target unwind EAX\n");
        else if(target_unwind_failure==2) put("FAIL: target unwind ESP\n");
        else if(target_unwind_failure==3) put("FAIL: target unwind EBX\n");
        else if(target_unwind_failure==4) put("FAIL: target unwind ESI\n");
        else if(target_unwind_failure==5) put("FAIL: target unwind EDI\n");
        else put("FAIL: target unwind returned unexpectedly\n");
    }

    struct CPP_FRAME {
        DWORD saved_esp, previous, handler, state, saved_ebp;
    } cpp_frames[2];
    cpp_frames[0].saved_esp=0;
    cpp_frames[0].previous=(DWORD)(uintptr_t)&cpp_frames[1].previous;
    cpp_frames[0].handler=(DWORD)(uintptr_t)cpp_gs_probe_handler;
    cpp_frames[0].state=-1;
    cpp_frames[0].saved_ebp=0;
    cpp_frames[1].saved_esp=0;
    cpp_frames[1].previous=previous;
    cpp_frames[1].handler=(DWORD)(uintptr_t)cpp_plain_probe_handler;
    cpp_frames[1].state=-1;
    cpp_frames[1].saved_ebp=0;
    expected_establisher=(DWORD)(uintptr_t)&cpp_frames[0].saved_ebp;
    fs_set((DWORD)(uintptr_t)&cpp_frames[0].previous);
    checkpoint=failures;
    RaiseException(0xE1234567u,0,0,0);
    if(cpp_gs_seen!=1) __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED);
    if(failures!=checkpoint) put("FAIL: C++ RaiseException GS dispatch\\n");
    ntdll_record.code=0xE2345678u;
    cpp_gs_seen=0;
    checkpoint=failures;
    if(!RtlDispatchException(&ntdll_record,&ntdll_context)||cpp_gs_seen!=1)
        __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED);
    if(failures!=checkpoint) put("FAIL: ntdll RtlDispatchException GS frame\n");
    fs_set((DWORD)(uintptr_t)&cpp_frames[1].previous);
    expected_establisher=(DWORD)(uintptr_t)&cpp_frames[1].saved_ebp;
    cpp_gs_seen=0;
    if(!RtlDispatchException(&ntdll_record,&ntdll_context)||cpp_gs_seen!=1)
        __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED);
    if(cpp_gs_seen!=1) put("FAIL: plain C++ handler dispatch\n");
    fs_set((DWORD)(uintptr_t)&cpp_frames[0].previous);
    expected_establisher=(DWORD)(uintptr_t)&cpp_frames[0].saved_ebp;
    cpp_gs_unwind_seen=0;
    checkpoint=failures;
    RtlUnwind(&cpp_frames[1].saved_ebp,0,0,0);
    if(cpp_gs_unwind_seen!=1 ||
       fs_head()!=(DWORD)(uintptr_t)&cpp_frames[1].previous)
        __atomic_add_fetch(&failures,1,__ATOMIC_RELAXED);
    if(failures!=checkpoint) put("FAIL: C++ RtlUnwind target traversal\\n");
    fs_set(previous);

    put(failures?"PHASE 2 X86 C++ EH ABI TEST FAIL\n":"PHASE 2 X86 C++ EH ABI TEST PASS\n");
    ExitProcess(failures?1:0);
}
