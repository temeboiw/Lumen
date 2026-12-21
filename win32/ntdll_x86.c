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

#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034u)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xC0000035u)
#define STATUS_NOT_A_DIRECTORY ((NTSTATUS)0xC0000103u)
#define STATUS_NO_MORE_FILES ((NTSTATUS)0x80000006u)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023u)
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022u)
#define STATUS_NOT_IMPLEMENTED ((NTSTATUS)0xC0000002u)
#define NT_FILE_TAG 0x40000000u
typedef struct { ULONG Length; HANDLE RootDirectory; UNICODE_STRING *ObjectName; ULONG Attributes; uint32_t SecurityDescriptor, SecurityQualityOfService; } OBJECT_ATTRIBUTES_X86;
typedef struct { union { NTSTATUS Status; uint32_t Pointer; }; uint32_t Information; } IO_STATUS_BLOCK_X86;
typedef struct { int64_t QuadPart; } LARGE_INTEGER_X86;
typedef struct { uint32_t NextEntryOffset, FileIndex, FileNameLength; WCHAR FileName[1]; } FILE_NAMES_INFORMATION_X86;
static NTSTATUS nt_io_call(NT_IO_REQUEST *r,IO_STATUS_BLOCK_X86 *ios) {
    r->size=sizeof(*r);
    int32_t result=sc(SYS_NT_IO,(uint32_t)(uintptr_t)r,0,0);
    if(ios){ios->Status=(NTSTATUS)r->status;ios->Information=r->information;}
    return (NTSTATUS)result;
}
EXPORT NTSTATUS NtCreateFile(HANDLE *out,ULONG access,OBJECT_ATTRIBUTES_X86 *oa,IO_STATUS_BLOCK_X86 *ios,
                              LARGE_INTEGER_X86 *allocation,ULONG attrs,ULONG share,ULONG disposition,ULONG options,
                              void *ea,ULONG ea_len) {
    (void)allocation;(void)attrs;
    if(!out||!oa||oa->Length<sizeof(*oa)||!oa->ObjectName||!ios||ea||ea_len)return STATUS_INVALID_PARAMETER;
    *out=0;NT_IO_REQUEST r;zero(&r,sizeof r);r.operation=NT_IO_CREATE_FILE;
    r.object_name=(uint32_t)(uintptr_t)oa->ObjectName->Buffer;
    r.name_length=oa->ObjectName->Length;r.name_maximum_length=oa->ObjectName->MaximumLength;
    r.desired_access=access;r.share_access=share;r.disposition=disposition;r.options=options;
    r.root_directory=oa->RootDirectory;
    NTSTATUS st=nt_io_call(&r,ios);if(st==0)*out=(HANDLE)r.handle;return st;
}
EXPORT NTSTATUS NtOpenFile(HANDLE *out,ULONG access,OBJECT_ATTRIBUTES_X86 *oa,IO_STATUS_BLOCK_X86 *ios,ULONG share,ULONG options) {
    if(!out||!oa||oa->Length<sizeof(*oa)||!oa->ObjectName||!ios)return STATUS_INVALID_PARAMETER;
    *out=0;NT_IO_REQUEST r;zero(&r,sizeof r);r.operation=NT_IO_OPEN_FILE;
    r.object_name=(uint32_t)(uintptr_t)oa->ObjectName->Buffer;r.name_length=oa->ObjectName->Length;
    r.name_maximum_length=oa->ObjectName->MaximumLength;r.root_directory=oa->RootDirectory;
    r.desired_access=access;r.share_access=share;r.options=options;
    NTSTATUS st=nt_io_call(&r,ios);if(st==0)*out=(HANDLE)r.handle;return st;
}
static NTSTATUS nt_transfer(HANDLE h,IO_STATUS_BLOCK_X86 *ios,void *buffer,ULONG length,LARGE_INTEGER_X86 *offset,uint32_t op) {
    if(!ios||(!buffer&&length))return STATUS_INVALID_PARAMETER;
    NT_IO_REQUEST r;zero(&r,sizeof r);r.operation=op;r.handle=h;r.buffer=(uint32_t)(uintptr_t)buffer;
    r.length=length;r.byte_offset=offset?offset->QuadPart:INT64_MIN;
    return nt_io_call(&r,ios);
}
EXPORT NTSTATUS NtReadFile(HANDLE h,HANDLE event,void *apc,void *ctx,IO_STATUS_BLOCK_X86 *ios,void *buffer,ULONG length,LARGE_INTEGER_X86 *offset,ULONG *key) {
    (void)apc;(void)ctx;(void)key;if(event)return STATUS_NOT_IMPLEMENTED;
    return nt_transfer(h,ios,buffer,length,offset,NT_IO_READ_FILE);
}
EXPORT NTSTATUS NtWriteFile(HANDLE h,HANDLE event,void *apc,void *ctx,IO_STATUS_BLOCK_X86 *ios,const void *buffer,ULONG length,LARGE_INTEGER_X86 *offset,ULONG *key) {
    (void)apc;(void)ctx;(void)key;if(event)return STATUS_NOT_IMPLEMENTED;
    return nt_transfer(h,ios,(void *)buffer,length,offset,NT_IO_WRITE_FILE);
}
EXPORT NTSTATUS NtQueryDirectoryFile(HANDLE h,HANDLE event,void *apc,void *ctx,IO_STATUS_BLOCK_X86 *ios,
                                      void *buffer,ULONG length,ULONG info_class,BOOL single,
                                      UNICODE_STRING *filter,BOOL restart) {
    (void)ctx;(void)single;
    if(event||apc||!ios||!buffer||info_class!=12u)return STATUS_INVALID_PARAMETER;
    NT_IO_REQUEST r;zero(&r,sizeof r);r.operation=NT_IO_QUERY_DIRECTORY;r.handle=h;
    r.buffer=(uint32_t)(uintptr_t)buffer;r.length=length;r.information_class=info_class;r.flags=restart?1u:0u;
    if(filter){r.object_name=filter->Buffer;r.name_length=filter->Length;r.name_maximum_length=filter->MaximumLength;}
    return nt_io_call(&r,ios);
}
EXPORT NTSTATUS NtQueryInformationFile(HANDLE h,IO_STATUS_BLOCK_X86 *ios,void *buffer,ULONG length,ULONG info_class) {
    if(!ios||!buffer)return STATUS_INVALID_PARAMETER;
    NT_IO_REQUEST r;zero(&r,sizeof r);r.operation=NT_IO_QUERY_INFORMATION;r.handle=h;
    r.buffer=(uint32_t)(uintptr_t)buffer;r.length=length;r.information_class=info_class;
    return nt_io_call(&r,ios);
}
EXPORT NTSTATUS NtSetInformationFile(HANDLE h,IO_STATUS_BLOCK_X86 *ios,void *buffer,ULONG length,ULONG info_class) {
    if(!ios||!buffer)return STATUS_INVALID_PARAMETER;
    NT_IO_REQUEST r;zero(&r,sizeof r);r.operation=NT_IO_SET_INFORMATION;r.handle=h;
    if(info_class==10u){
        /* FILE_RENAME_INFORMATION is pointer-sized: WOW64 callers supply the
           32-bit layout (RootDirectory@4, FileNameLength@8, name@12), while
           the x64 kernel NT I/O manager consumes the native layout
           (RootDirectory@8, FileNameLength@16, name@20). Marshal it instead
           of forwarding the x86 buffer unchanged. */
        uint8_t native_info[530];uint32_t root32=0,name_bytes=0;
        if(length<12u||length>522u)return STATUS_INVALID_PARAMETER;
        const uint8_t *src=(const uint8_t *)buffer;
        name_bytes=*(const uint32_t *)(const void *)(src+8);
        if((name_bytes&1u)||name_bytes>510u||12u+name_bytes>length)return STATUS_INVALID_PARAMETER;
        zero(native_info,sizeof native_info);
        native_info[0]=src[0];
        root32=*(const uint32_t *)(const void *)(src+4);
        *(uint64_t *)(void *)(native_info+8)=(uint64_t)root32;
        *(uint32_t *)(void *)(native_info+16)=name_bytes;
        for(uint32_t i=0;i<name_bytes;i++)native_info[20+i]=src[12+i];
        r.buffer=(uint32_t)(uintptr_t)native_info;r.length=20u+name_bytes;
    }else{
        r.buffer=(uint32_t)(uintptr_t)buffer;r.length=length;
    }
    r.information_class=info_class;
    return nt_io_call(&r,ios);
}
EXPORT NTSTATUS NtFlushBuffersFile(HANDLE h,IO_STATUS_BLOCK_X86 *ios) {
    NT_IO_REQUEST r;zero(&r,sizeof r);r.operation=NT_IO_FLUSH;r.handle=h;
    return nt_io_call(&r,ios);
}
EXPORT NTSTATUS NtClose(HANDLE h){
    if ((h & 0xF0000000u) == K32_THREAD_HANDLE_TAG) {
        int32_t r=sc(SYS_THREAD_CLOSE,h & K32_THREAD_HANDLE_MASK,0,0);
        return r==0?STATUS_SUCCESS:STATUS_INVALID_HANDLE;
    }
    if ((h & 0xF0000000u) == NT_FILE_TAG) {
        NT_IO_REQUEST r;zero(&r,sizeof r);r.operation=NT_IO_CLOSE;r.handle=h;
        return nt_io_call(&r,0);
    }
    return STATUS_INVALID_HANDLE;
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
#define LDRNT_EXPORT __declspec(dllexport) __attribute__((stdcall))
#include "ldr_user.inc"
#include "ldr_nt.inc"
/* Registry key handles are owned by advapi32's in-memory registry, which ntdll cannot see. Report that
 * honestly instead of leaving the export missing (callers such as NVIDIA's setup.exe call it unchecked). */
EXPORT NTSTATUS NtQueryKey(HANDLE key,ULONG cls,void *out,ULONG len,ULONG *retlen){
    (void)key;(void)cls;(void)out;(void)len;if(retlen)*retlen=0;return STATUS_NOT_IMPLEMENTED;
}
EXPORT NTSTATUS NtQuerySystemInformation(ULONG cls,void *out,ULONG len,ULONG *retlen){
    (void)cls;(void)out;(void)len;if(retlen)*retlen=0;return STATUS_NOT_IMPLEMENTED;
}
