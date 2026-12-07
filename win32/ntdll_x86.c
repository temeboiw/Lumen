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
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xC0000008u)
#define K32_THREAD_HANDLE_TAG 0x70000000u
#define K32_THREAD_HANDLE_MASK 0x0FFFFFFFu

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
EXPORT NTSTATUS NtClose(HANDLE h){
    if ((h & 0xF0000000u) == K32_THREAD_HANDLE_TAG) {
        int32_t r=sc(SYS_THREAD_CLOSE,h & K32_THREAD_HANDLE_MASK,0,0);
        return r==0?STATUS_SUCCESS:STATUS_INVALID_HANDLE;
    }
    return STATUS_SUCCESS;
}
EXPORT NTSTATUS NtWaitForSingleObject(HANDLE h,BOOL alertable,const int64_t *timeout){
    (void)alertable;
    if ((h & 0xF0000000u) == K32_THREAD_HANDLE_TAG) {
        uint32_t ms=timeout?nt_timeout_ms(*timeout):0xFFFFFFFFu;
        int32_t r=sc(SYS_THREAD_WAIT,h & K32_THREAD_HANDLE_MASK,ms,0);
        return r==0?STATUS_SUCCESS:(r==-2?STATUS_TIMEOUT:STATUS_INVALID_HANDLE);
    }
    return STATUS_NOT_IMPLEMENTED;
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
/* x86 NT exception ABI: the TEB's first field is the linked SEH chain. */
typedef struct { DWORD code,flags,nested_record,address,parameter_count,information[15]; } X86_EXCEPTION_RECORD;
typedef struct {
    DWORD flags,debug[6]; uint8_t float_save[112];
    DWORD seg_gs,seg_fs,seg_es,seg_ds;
    DWORD edi,esi,ebx,edx,ecx,eax,ebp,eip,seg_cs,eflags,esp,seg_ss;
    uint8_t extended[512];
} X86_CONTEXT;
typedef struct { DWORD previous,handler; } X86_SEH_FRAME;
typedef int (__attribute__((cdecl)) *X86_SEH_HANDLER)(X86_EXCEPTION_RECORD *,X86_SEH_FRAME *,X86_CONTEXT *,void *);
static DWORD x86_fs_read(DWORD off){DWORD v;__asm__ volatile("movl %%fs:(%1),%0":"=r"(v):"r"(off));return v;}
/* MSVC x86 /GS C++ thunk receives the establisher EBP, not the FS node. */
static int x86_is_cpp_handler(DWORD handler){
    if(handler<0x10000u||handler>=0x70000000u)return 0;
    const volatile uint8_t *h=(const volatile uint8_t *)(uintptr_t)handler;
    int gs8=h[0]==0x90&&h[1]==0x90&&h[2]==0x8B&&h[3]==0x54&&h[4]==0x24&&
            h[5]==0x08&&h[6]==0x8D&&h[7]==0x42&&h[8]==0x0C&&h[9]==0x8B&&
            h[10]==0x4A&&(h[11]==0xD4||h[11]==0xF4)&&
            ((h[12]==0x33&&h[13]==0xC8)||(h[12]==0x31&&h[13]==0xC1))&&
            h[14]==0xE8&&h[19]==0xB8&&h[24]==0xE9;
    int gs32=h[0]==0x90&&h[1]==0x90&&h[2]==0x8B&&h[3]==0x54&&h[4]==0x24&&
             h[5]==0x08&&h[6]==0x8D&&h[7]==0x42&&h[8]==0x0C&&h[9]==0x8B&&
             h[10]==0x8A&&(h[14]&0x80)&&
             ((h[15]==0x33&&h[16]==0xC8)||(h[15]==0x31&&h[16]==0xC1))&&
             h[17]==0xE8&&h[22]==0xB8&&h[27]==0xE9;
    int plain=h[0]==0xB8&&h[5]==0xE9;
    return (gs8||gs32)?1:(plain?2:0);
}
EXPORT BOOL RtlDispatchException(X86_EXCEPTION_RECORD *rec,X86_CONTEXT *ctx){
    if(!rec||!ctx)return 0;
    DWORD frame=x86_fs_read(0),limit=x86_fs_read(8),base=x86_fs_read(4),last=0,nested=0;
    for(uint32_t depth=0;depth<128&&frame!=0xFFFFFFFFu;depth++){
        if((frame&3u)||frame<limit||base<8u||frame>base-8u||frame<=last)return 0;
        if(frame==nested){nested=0;rec->flags&=~0x10u;}
        X86_SEH_FRAME *f=(X86_SEH_FRAME *)(uintptr_t)frame;
        DWORD next=f->previous,handler=f->handler;
        if(!handler||(next!=0xFFFFFFFFu&&(next<=frame||next>base-8u)))return 0;
        DWORD dispatcher_frame=frame;
        int cpp_gs=x86_is_cpp_handler(handler);
        if(cpp_gs&&frame>base-20u)return 0;
        /* Ordinary SEH handlers receive the registration node. Only the
           recognized non-GS C++ thunk expects the EBP establisher. */
        void *establisher=(void *)(uintptr_t)(cpp_gs==2?frame+12u:frame);
        int d=((X86_SEH_HANDLER)(uintptr_t)handler)(rec,establisher,ctx,&dispatcher_frame);
        if(d==0)return (rec->flags&1u)?0:1;
        if(d==2){
            if((dispatcher_frame&3u)||dispatcher_frame<limit||dispatcher_frame>base-8u)return 0;
            if(!nested||nested<dispatcher_frame)nested=dispatcher_frame;
            rec->flags|=0x10u;
        }else if(d!=1)return 0;
        last=frame;frame=next;
    }
    return 0;
}
EXPORT void RtlRaiseException(X86_EXCEPTION_RECORD *rec){
    if(!rec)sc(SYS_EXIT,STATUS_INVALID_PARAMETER,0,0);
    X86_CONTEXT ctx;zero(&ctx,sizeof ctx);ctx.flags=0x00010007u;
    DWORD frame=(DWORD)(uintptr_t)__builtin_frame_address(0);
    ctx.ebp=*(volatile DWORD *)(uintptr_t)frame;
    ctx.eip=*(volatile DWORD *)(uintptr_t)(frame+4u);
    ctx.esp=frame+12u; /* return address plus one stdcall argument */
    __asm__ volatile("pushfl; popl %0":"=m"(ctx.eflags));
    uint16_t cs,ss,ds,es,fs,gs;
    __asm__ volatile("movw %%cs,%0":"=r"(cs));
    __asm__ volatile("movw %%ss,%0":"=r"(ss));
    __asm__ volatile("movw %%ds,%0":"=r"(ds));
    __asm__ volatile("movw %%es,%0":"=r"(es));
    __asm__ volatile("movw %%fs,%0":"=r"(fs));
    __asm__ volatile("movw %%gs,%0":"=r"(gs));
    ctx.seg_cs=cs;ctx.seg_ss=ss;ctx.seg_ds=ds;ctx.seg_es=es;ctx.seg_fs=fs;ctx.seg_gs=gs;
    __asm__ volatile("movl %%edi,%0;movl %%esi,%1;movl %%ebx,%2;movl %%edx,%3;movl %%ecx,%4;movl %%eax,%5"
        :"=m"(ctx.edi),"=m"(ctx.esi),"=m"(ctx.ebx),"=m"(ctx.edx),"=m"(ctx.ecx),"=m"(ctx.eax)::"memory");
    if(RtlDispatchException(rec,&ctx))return;
    sc(SYS_EXIT,rec->code,0,0);for(;;){}
}
#if defined(__i386__)
/* RtlUnwind(TargetFrame, TargetIp, ...) does not continue inside the target
   frame's function. It resumes the *caller of RtlUnwind* with its own EBP and
   its post-return ESP (stdcall args popped), at EIP=TargetIp and EAX=ReturnValue.
   MSVC's UnwindNestedFrames relies on this: TargetIp is a label inside the very
   function that called RtlUnwind, and its locals are addressed through its EBP. */
static __attribute__((naked,noreturn)) void x86_unwind_resume(DWORD ip,DWORD value,DWORD ebx,DWORD esi,DWORD edi,DWORD ebp,DWORD esp) {
    __asm__ volatile(
        "movl 4(%esp),%ecx\n"         /* TargetIp */
        "movl 8(%esp),%eax\n"         /* RtlUnwind return value */
        "movl 12(%esp),%ebx\n"        /* caller's nonvolatile EBX */
        "movl 16(%esp),%esi\n"        /* caller's nonvolatile ESI */
        "movl 20(%esp),%edi\n"        /* caller's nonvolatile EDI */
        "movl 24(%esp),%ebp\n"        /* caller's EBP */
        "movl 28(%esp),%edx\n"        /* caller's ESP after the stdcall return */
        "movl %edx,%esp\n"
        "jmp *%ecx\n");
}
#endif

EXPORT void RtlUnwind(void *target_frame,void *target_ip,
                       X86_EXCEPTION_RECORD *rec,void *return_value){
    DWORD resume_ebx,resume_esi,resume_edi;
    __asm__ volatile("movl %%ebx,%0;movl %%esi,%1;movl %%edi,%2"
        :"=m"(resume_ebx),"=m"(resume_esi),"=m"(resume_edi)::"memory");
    DWORD frame=x86_fs_read(0),target=(DWORD)(uintptr_t)target_frame;
    DWORD limit=x86_fs_read(8),base=x86_fs_read(4);
    X86_EXCEPTION_RECORD local;X86_CONTEXT ctx;zero(&ctx,sizeof ctx);
    if(!rec){zero(&local,sizeof local);local.code=0xC0000026u;rec=&local;}
    rec->flags|=2u;
    if(!target)rec->flags|=4u;
    /* RtlUnwind is stdcall with four 32-bit arguments. Report the caller's
       post-return stack and frame, not this routine's temporary local stack. */
    DWORD unwind_frame=(DWORD)(uintptr_t)__builtin_frame_address(0);
    ctx.flags=0x00010007u;
    ctx.ebp=*(volatile DWORD *)(uintptr_t)unwind_frame;
    ctx.eip=*(volatile DWORD *)(uintptr_t)(unwind_frame+4u);
    ctx.esp=unwind_frame+24u;
    __asm__ volatile("pushfl; popl %0":"=m"(ctx.eflags));
    uint16_t cs,ss,ds,es,fs,gs;
    __asm__ volatile("movw %%cs,%0":"=r"(cs));
    __asm__ volatile("movw %%ss,%0":"=r"(ss));
    __asm__ volatile("movw %%ds,%0":"=r"(ds));
    __asm__ volatile("movw %%es,%0":"=r"(es));
    __asm__ volatile("movw %%fs,%0":"=r"(fs));
    __asm__ volatile("movw %%gs,%0":"=r"(gs));
    ctx.seg_cs=cs;ctx.seg_ss=ss;ctx.seg_ds=ds;ctx.seg_es=es;ctx.seg_fs=fs;ctx.seg_gs=gs;
    __asm__ volatile("movl %%edi,%0;movl %%esi,%1;movl %%ebx,%2;movl %%edx,%3;movl %%ecx,%4;movl %%eax,%5"
        :"=m"(ctx.edi),"=m"(ctx.esi),"=m"(ctx.ebx),"=m"(ctx.edx),"=m"(ctx.ecx),"=m"(ctx.eax)::"memory");
    DWORD resume_ebp=ctx.ebp,resume_esp=ctx.esp; /* caller's EBP and post-return ESP */
    DWORD target_node=target;int target_found=0;
    for(uint32_t depth=0;depth<128&&frame!=0xFFFFFFFFu;depth++){
        if((frame&3u)||frame<limit||base<8u||frame>base-8u)break;
        X86_SEH_FRAME *f=(X86_SEH_FRAME *)(uintptr_t)frame;
        DWORD next=f->previous,handler=f->handler,dispatcher_frame=frame;
        int cpp_gs=x86_is_cpp_handler(handler);
        if(cpp_gs&&frame>base-20u)break;
        if(target&&(frame==target||(cpp_gs&&frame+12u==target))){target_node=frame;target_found=1;break;}
        if(next!=0xFFFFFFFFu&&(next<=frame||next>base-8u))break;
        if(handler){
            /* Ordinary SEH handlers receive the registration node. Only the
           recognized non-GS C++ thunk expects the EBP establisher. */
        void *establisher=(void *)(uintptr_t)(cpp_gs==2?frame+12u:frame);
            int d=((X86_SEH_HANDLER)(uintptr_t)handler)(rec,establisher,&ctx,&dispatcher_frame);
            if(d==3){
                if((dispatcher_frame&3u)||dispatcher_frame<limit||dispatcher_frame>base-8u)break;
                frame=dispatcher_frame;f=(X86_SEH_FRAME *)(uintptr_t)frame;next=f->previous;
            }else if(d!=1){sc(SYS_EXIT,0xC0000026u,0,0);for(;;){}}
        }
        __asm__ volatile("movl %0,%%fs:0"::"r"(next):"memory");
        if(next==0xFFFFFFFFu||next<=frame){frame=next;break;}
        frame=next;
    }
    if(target&&!target_found){sc(SYS_EXIT,0xC0000026u,0,0);for(;;){}}
    if(target)__asm__ volatile("movl %0,%%fs:0"::"r"(target_node):"memory");
    else {DWORD sentinel=0xFFFFFFFFu;__asm__ volatile("movl %0,%%fs:0"::"r"(sentinel):"memory");}
    if(target_ip){
        if(!target){sc(SYS_EXIT,0xC0000026u,0,0);for(;;){}}
        x86_unwind_resume((DWORD)(uintptr_t)target_ip,(DWORD)(uintptr_t)return_value,resume_ebx,resume_esi,resume_edi,resume_ebp,resume_esp);
    }
}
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
