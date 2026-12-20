/* Native x64 ntdll unwind primitives for Lumen.
 * Implements PE32+ exception-directory lookup and version-1 UNWIND_INFO.
 * This is the table-based foundation used by the x64 dispatcher.
 */
#include <stdint.h>
#include <stddef.h>
#include "../include/abi.h"
#include "../include/ntio.h"

typedef uint8_t U8;
typedef uint16_t U16;
typedef uint32_t U32;
typedef uint64_t U64;
typedef struct { U32 BeginAddress, EndAddress, UnwindData; } RUNTIME_FUNCTION;

/* Windows x64 CONTEXT through RIP. Floating-point state is not needed to
   perform integer/control-flow unwinding, but the complete ABI-sized tail
   keeps callers' CONTEXT storage compatible. */
typedef struct {
    U64 P1Home,P2Home,P3Home,P4Home,P5Home,P6Home;
    U32 ContextFlags,MxCsr;
    U16 SegCs,SegDs,SegEs,SegFs,SegGs,SegSs;
    U32 EFlags;
    U64 Dr0,Dr1,Dr2,Dr3,Dr6,Dr7;
    U64 Rax,Rcx,Rdx,Rbx,Rsp,Rbp,Rsi,Rdi;
    U64 R8,R9,R10,R11,R12,R13,R14,R15,Rip;
    U8 tail[976];
} X64_CONTEXT;

typedef struct {
    U64 ControlPc;
    U64 ImageBase;
    RUNTIME_FUNCTION *FunctionEntry;
    U64 EstablisherFrame;
    U64 TargetIp;
    U64 ContextRecord;
    U64 LanguageHandler;
    U64 HandlerData;
    U64 HistoryTable;
    U32 ScopeIndex;
    U32 Fill0;
} DISPATCHER_CONTEXT;

typedef struct { U32 ExceptionCode,ExceptionFlags; void *ExceptionRecord,*ExceptionAddress; U32 NumberParameters, __pad; U64 ExceptionInformation[15]; } EXCEPTION_RECORD;

#define EXCEPTION_UNWINDING 0x2u
#define EXCEPTION_EXIT_UNWIND 0x4u
#define UNW_FLAG_EHANDLER 1u
#define UNW_FLAG_UHANDLER 2u
#define UNW_FLAG_CHAININFO 4u
#define UWOP_PUSH_NONVOL 0u
#define UWOP_ALLOC_LARGE 1u
#define UWOP_ALLOC_SMALL 2u
#define UWOP_SET_FPREG 3u
#define UWOP_SAVE_NONVOL 4u
#define UWOP_SAVE_NONVOL_FAR 5u
#define UWOP_SAVE_XMM128 8u
#define UWOP_SAVE_XMM128_FAR 9u
#define UWOP_PUSH_MACHFRAME 10u

static void *copy_bytes(void *d,const void *s,size_t n){U8 *a=d;const U8 *b=s;while(n--)*a++=*b++;return d;}
static int image_headers(U64 base,U32 *size,U32 *exception_rva,U32 *exception_size){
    const U8 *p=(const U8 *)(uintptr_t)base;
    if(!base||*(const U16 *)p!=0x5A4D)return 0;
    U32 nt=*(const U32 *)(p+0x3c);
    if(nt>0x100000u||*(const U32 *)(p+nt)!=0x00004550u)return 0;
    const U8 *o=p+nt+24;
    if(*(const U16 *)o!=0x20b)return 0;
    *size=*(const U32 *)(o+56);
    U32 dirs=*(const U32 *)(o+108);
    if(dirs<=3)return 0;
    *exception_rva=*(const U32 *)(o+112+3*8);
    *exception_size=*(const U32 *)(o+112+3*8+4);
    return *size>=0x1000u&&*exception_rva&&*exception_size>=sizeof(RUNTIME_FUNCTION);
}
typedef struct { RUNTIME_FUNCTION *table; U32 count; U64 base; } DYNAMIC_TABLE;
static DYNAMIC_TABLE dynamic_tables[16];
static volatile U32 dynamic_lock;
static void lock_dynamic(void){while(__atomic_test_and_set(&dynamic_lock,__ATOMIC_ACQUIRE)){}}
static void unlock_dynamic(void){__atomic_clear(&dynamic_lock,__ATOMIC_RELEASE);}
__declspec(dllexport) int __cdecl RtlAddFunctionTable(RUNTIME_FUNCTION *table,U32 count,U64 base){
    if(!table||!count||count>0x100000u||!base)return 0;
    for(U32 i=0;i<count;i++){
        if(table[i].BeginAddress>=table[i].EndAddress||
           (i&&table[i-1].EndAddress>table[i].BeginAddress))return 0;
    }
    lock_dynamic();
    for(U32 i=0;i<16;i++)if(!dynamic_tables[i].table){
        dynamic_tables[i].table=table;dynamic_tables[i].count=count;dynamic_tables[i].base=base;
        unlock_dynamic();return 1;
    }
    unlock_dynamic();return 0;
}
__declspec(dllexport) int __cdecl RtlDeleteFunctionTable(RUNTIME_FUNCTION *table){
    if(!table)return 0;
    lock_dynamic();
    for(U32 i=0;i<16;i++)if(dynamic_tables[i].table==table){
        dynamic_tables[i].table=0;dynamic_tables[i].count=0;dynamic_tables[i].base=0;
        unlock_dynamic();return 1;
    }
    unlock_dynamic();return 0;
}
static U64 known_images[3];
extern char __ImageBase;
static void init_images(void){
    known_images[0]=0x140000000ULL;
    known_images[1]=0x180000000ULL; /* kernel32.dll is present for Win32 images */
    known_images[2]=(U64)(uintptr_t)&__ImageBase; /* this ntdll.dll */
}
static U64 find_image(U64 pc,U32 *size,U32 *pr,U32 *ps){
    init_images();
    for(U32 i=0;i<3;i++){
        U32 z=0,r=0,n=0;
        if(image_headers(known_images[i],&z,&r,&n)&&pc>=known_images[i]&&pc-known_images[i]<z){
            *size=z;*pr=r;*ps=n;return known_images[i];
        }
    }
    return 0;
}
__declspec(dllexport) RUNTIME_FUNCTION *__cdecl RtlLookupFunctionEntry(U64 pc,U64 *image_base,void *history){
    (void)history;
    lock_dynamic();
    for(U32 t=0;t<16;t++)if(dynamic_tables[t].table){
        DYNAMIC_TABLE *d=&dynamic_tables[t];
        if(pc>=d->base&&pc-d->base<=0xFFFFFFFFu){
            U32 rva=(U32)(pc-d->base),lo=0,hi=d->count;
            while(lo<hi){
                U32 mid=lo+(hi-lo)/2;RUNTIME_FUNCTION *f=&d->table[mid];
                if(rva<f->BeginAddress)hi=mid;
                else if(rva>=f->EndAddress)lo=mid+1;
                else {if(image_base)*image_base=d->base;RUNTIME_FUNCTION *found=f;unlock_dynamic();return found;}
            }
        }
    }
    unlock_dynamic();
    U32 size,rva,bytes;U64 base=find_image(pc,&size,&rva,&bytes);
    if(!base){if(image_base)*image_base=0;return 0;}
    U32 count=bytes/sizeof(RUNTIME_FUNCTION);
    RUNTIME_FUNCTION *table=(RUNTIME_FUNCTION *)(uintptr_t)(base+rva);
    U32 lo=0,hi=count;
    while(lo<hi){
        U32 mid=lo+(hi-lo)/2;RUNTIME_FUNCTION *f=&table[mid];
        if(pc-base<f->BeginAddress)hi=mid;
        else if(pc-base>=f->EndAddress)lo=mid+1;
        else {if(image_base)*image_base=base;return f;}
    }
    if(image_base)*image_base=base;
    return 0;
}
static U64 *reg_ptr(X64_CONTEXT *c,U32 r){
    switch(r&15u){
    case 0:return &c->Rax;case 1:return &c->Rcx;case 2:return &c->Rdx;case 3:return &c->Rbx;
    case 4:return &c->Rsp;case 5:return &c->Rbp;case 6:return &c->Rsi;case 7:return &c->Rdi;
    case 8:return &c->R8;case 9:return &c->R9;case 10:return &c->R10;case 11:return &c->R11;
    case 12:return &c->R12;case 13:return &c->R13;case 14:return &c->R14;default:return &c->R15;
    }
}
static U32 slot_u32(const U16 *codes,U32 i){return (U32)codes[i]|((U32)codes[i+1]<<16);}
static int unwind_one(U64 image,RUNTIME_FUNCTION *fn,U64 control,X64_CONTEXT *c,
                      U64 *est,U64 *handler_data,U64 *handler){
    if(!fn||fn->UnwindData==0)return 0;
    const U8 *ui=(const U8 *)(uintptr_t)(image+fn->UnwindData);
    if(control<image+fn->BeginAddress||control>=image+fn->EndAddress)return 0;
    U8 vf=ui[0],prolog=ui[1],count=ui[2],frame=ui[3];
    U8 version=vf&7u,flags=vf>>3;
    if(version!=1u||count>128u||(flags&UNW_FLAG_CHAININFO&&flags&3u))return 0;
    U64 estab=c->Rsp;
    if(frame&15u){U32 fr=frame&15u,off=(frame>>4)*16u;estab=*reg_ptr(c,fr)-off;}
    if(est)*est=estab;
    const U16 *codes=(const U16 *)(const void *)(ui+4);
    U32 pc_off=(control>=image? (U32)(control-image)-fn->BeginAddress:0xffffffffu);
    for(U32 i=0;i<count;){
        U16 code=codes[i];U8 off=(U8)code,op=(U8)(code>>8)&15u,info=(U8)(code>>12);
        if(pc_off<prolog&&off>pc_off){U32 n=(op==UWOP_ALLOC_LARGE&&info==1)?3:
             ((op==UWOP_ALLOC_LARGE||op==UWOP_SAVE_NONVOL||op==UWOP_SAVE_XMM128)?2:1);i+=n;continue;}
        U64 *rp=reg_ptr(c,info);
        switch(op){
        case UWOP_PUSH_NONVOL:*rp=*(U64 *)(uintptr_t)c->Rsp;c->Rsp+=8;i++;break;
        case UWOP_ALLOC_LARGE:
            if(info==0){c->Rsp+=(U64)codes[i+1]*8;i+=2;}
            else if(info==1){c->Rsp+=slot_u32(codes,i+1);i+=3;}else return 0;
            break;
        case UWOP_ALLOC_SMALL:c->Rsp+=(U64)info*8+8;i++;break;
        case UWOP_SET_FPREG:{U32 fr=frame&15u;if(!fr)return 0;c->Rsp=*reg_ptr(c,fr)-((U64)(frame>>4)*16u);i++;break;}
        case UWOP_SAVE_NONVOL:*rp=*(U64 *)(uintptr_t)(c->Rsp+(U64)codes[i+1]*8);i+=2;break;
        case UWOP_SAVE_NONVOL_FAR:*rp=*(U64 *)(uintptr_t)(c->Rsp+slot_u32(codes,i+1));i+=3;break;
        case UWOP_SAVE_XMM128:{
            U64 off=(U64)codes[i+1]*16u;
            copy_bytes(c->tail+0xA0u+(U32)info*16u,(const void *)(uintptr_t)(c->Rsp+off),16);
            i+=2;break;
        }
        case UWOP_SAVE_XMM128_FAR:{
            U64 off=slot_u32(codes,i+1);
            copy_bytes(c->tail+0xA0u+(U32)info*16u,(const void *)(uintptr_t)(c->Rsp+off),16);
            i+=3;break;
        }
        case UWOP_PUSH_MACHFRAME:{
            U64 sp=c->Rsp+(info?8u:0u);c->Rip=*(U64 *)(uintptr_t)sp;
            c->Rsp=*(U64 *)(uintptr_t)(sp+24u);i++;return 1;
        }
        default:return 0;
        }
    }
    if(flags&UNW_FLAG_CHAININFO){
        U32 aligned=(count+1u)&~1u;
        RUNTIME_FUNCTION *chain=(RUNTIME_FUNCTION *)(uintptr_t)(ui+4+aligned*2u);
        return unwind_one(image,chain,control,c,est,handler_data,handler);
    }
    if(flags&(UNW_FLAG_EHANDLER|UNW_FLAG_UHANDLER)){
        U32 aligned=(count+1u)&~1u;
        U32 rva=*(const U32 *)(const void *)(ui+4+aligned*2u);
        if(handler)*handler=image+rva;
        if(handler_data)*handler_data=(U64)(uintptr_t)(ui+4+aligned*2u+4);
    }else{if(handler)*handler=0;if(handler_data)*handler_data=0;}
    c->Rip=*(U64 *)(uintptr_t)c->Rsp;c->Rsp+=8;
    return 1;
}
__declspec(dllexport) void *__cdecl RtlVirtualUnwind(U32 type,U64 image,U64 pc,
    RUNTIME_FUNCTION *fn,X64_CONTEXT *ctx,U64 *handler_data,U64 *establisher,
    void *context_pointers){
    (void)type;(void)context_pointers;
    if(!ctx)return 0;
    if(!fn){
        if(handler_data)*handler_data=0;
        if(establisher)*establisher=ctx->Rsp;
        ctx->Rip=*(U64 *)(uintptr_t)ctx->Rsp;
        ctx->Rsp+=8;
        return 0;
    }
    if(!image)return 0;
    U64 h=0,hd=0,e=0;
    if(!unwind_one(image,fn,pc,ctx,&e,&hd,&h))return 0;
    if(handler_data)*handler_data=hd;
    if(establisher)*establisher=e;
    return (void *)(uintptr_t)h;
}
__declspec(dllexport) __attribute__((naked)) void RtlCaptureContext(X64_CONTEXT *ctx){
    __asm__ volatile(
      "mov %rax,0x78(%rcx)\n"
      "mov %rcx,0x80(%rcx)\n"
      "mov %rdx,0x88(%rcx)\n"
      "mov %rbx,0x90(%rcx)\n"
      "lea 8(%rsp),%rax; mov %rax,0x98(%rcx)\n"
      "mov %rbp,0xa0(%rcx)\n"
      "mov %rsi,0xa8(%rcx)\n"
      "mov %rdi,0xb0(%rcx)\n"
      "mov %r8,0xb8(%rcx)\n"
      "mov %r9,0xc0(%rcx)\n"
      "mov %r10,0xc8(%rcx)\n"
      "mov %r11,0xd0(%rcx)\n"
      "mov %r12,0xd8(%rcx)\n"
      "mov %r13,0xe0(%rcx)\n"
      "mov %r14,0xe8(%rcx)\n"
      "mov %r15,0xf0(%rcx)\n"
      "mov (%rsp),%rax; mov %rax,0xf8(%rcx)\n"
      "pushfq; popq 0x44(%rcx)\n"
      "movl $0x00100007,0x30(%rcx)\n"
      "movw %cs,%ax; movw %ax,0x38(%rcx)\n"
      "movw %ds,%ax; movw %ax,0x3a(%rcx)\n"
      "movw %es,%ax; movw %ax,0x3c(%rcx)\n"
      "movw %fs,%ax; movw %ax,0x3e(%rcx)\n"
      "movw %gs,%ax; movw %ax,0x40(%rcx)\n"
      "movw %ss,%ax; movw %ax,0x42(%rcx)\n"
      "ret\n");
}

/* run-time loader entry points (LdrLoadDll & co) */
#define LDRNT_EXPORT __declspec(dllexport)
#include "ldr_user.inc"
#include "ldr_nt.inc"


/* Native NT file services. All operations cross the kernel boundary through
   SYS_NT_IO; these entry points never translate into the legacy SYS_OPEN API. */
typedef int32_t NTSTATUS;
typedef uint32_t BOOL;
typedef uintptr_t HANDLE;
typedef uint32_t ULONG;
typedef struct { int64_t QuadPart; } LARGE_INTEGER;
typedef LUMEN_UNICODE_STRING UNICODE_STRING;
typedef LUMEN_OBJECT_ATTRIBUTES OBJECT_ATTRIBUTES;
typedef LUMEN_IO_STATUS_BLOCK IO_STATUS_BLOCK;
#define NTSTATUS_SUCCESS ((NTSTATUS)0)
#define NTSTATUS_NOT_IMPLEMENTED ((NTSTATUS)0xC0000002u)
static NTSTATUS nt_io_call(NT_IO_REQUEST *r,IO_STATUS_BLOCK *ios) {
    r->size=sizeof(*r);
    register uint64_t nr __asm__("rax")=SYS_NT_IO;
    register uint64_t arg __asm__("rdi")=(uint64_t)(uintptr_t)r;
    __asm__ volatile("syscall":"+a"(nr):"D"(arg):"rcx","r11","memory");
    NTSTATUS st=(NTSTATUS)(uint32_t)nr;
    if(ios){ios->Status=st;ios->Information=r->information;}
    return st;
}
__declspec(dllexport) NTSTATUS NtCreateFile(HANDLE *out,ULONG access,OBJECT_ATTRIBUTES *oa,
    IO_STATUS_BLOCK *ios,LARGE_INTEGER *allocation,ULONG attrs,ULONG share,ULONG disposition,
    ULONG options,void *ea,ULONG ea_len) {
    (void)allocation;(void)attrs;
    if(!out||!oa||oa->Length<sizeof(*oa)||!oa->ObjectName||!ios||ea||ea_len)return (NTSTATUS)0xC000000Du;
    *out=0;NT_IO_REQUEST r={0};r.operation=NT_IO_CREATE_FILE;
    UNICODE_STRING *u=(UNICODE_STRING *)(uintptr_t)oa->ObjectName;
    r.object_name=u->Buffer;r.name_length=u->Length;r.name_maximum_length=u->MaximumLength;
    r.root_directory=oa->RootDirectory;r.desired_access=access;r.share_access=share;
    r.disposition=disposition;r.options=options;
    NTSTATUS st=nt_io_call(&r,ios);if(st==0)*out=(HANDLE)r.handle;return st;
}
__declspec(dllexport) NTSTATUS NtOpenFile(HANDLE *out,ULONG access,OBJECT_ATTRIBUTES *oa,
    IO_STATUS_BLOCK *ios,ULONG share,ULONG options) {
    if(!out||!oa||oa->Length<sizeof(*oa)||!oa->ObjectName||!ios)return (NTSTATUS)0xC000000Du;
    *out=0;NT_IO_REQUEST r={0};r.operation=NT_IO_OPEN_FILE;
    UNICODE_STRING *u=(UNICODE_STRING *)(uintptr_t)oa->ObjectName;
    r.object_name=u->Buffer;r.name_length=u->Length;r.name_maximum_length=u->MaximumLength;
    r.root_directory=oa->RootDirectory;r.desired_access=access;r.share_access=share;r.options=options;
    NTSTATUS st=nt_io_call(&r,ios);if(st==0)*out=(HANDLE)r.handle;return st;
}
static NTSTATUS nt_transfer(HANDLE h,IO_STATUS_BLOCK *ios,void *buffer,ULONG length,
    LARGE_INTEGER *offset,uint32_t op) {
    if(!ios||(!buffer&&length))return (NTSTATUS)0xC000000Du;
    NT_IO_REQUEST r={0};r.operation=op;r.handle=h;r.buffer=(uintptr_t)buffer;
    r.length=length;r.byte_offset=offset?offset->QuadPart:INT64_MIN;
    return nt_io_call(&r,ios);
}
__declspec(dllexport) NTSTATUS NtReadFile(HANDLE h,HANDLE event,void *apc,void *ctx,
    IO_STATUS_BLOCK *ios,void *buffer,ULONG length,LARGE_INTEGER *offset,ULONG *key) {
    (void)apc;(void)ctx;(void)key;if(event)return NTSTATUS_NOT_IMPLEMENTED;
    return nt_transfer(h,ios,buffer,length,offset,NT_IO_READ_FILE);
}
__declspec(dllexport) NTSTATUS NtWriteFile(HANDLE h,HANDLE event,void *apc,void *ctx,
    IO_STATUS_BLOCK *ios,const void *buffer,ULONG length,LARGE_INTEGER *offset,ULONG *key) {
    (void)apc;(void)ctx;(void)key;if(event)return NTSTATUS_NOT_IMPLEMENTED;
    return nt_transfer(h,ios,(void *)buffer,length,offset,NT_IO_WRITE_FILE);
}
__declspec(dllexport) NTSTATUS NtQueryDirectoryFile(HANDLE h,HANDLE event,void *apc,void *ctx,
    IO_STATUS_BLOCK *ios,void *buffer,ULONG length,ULONG info_class,BOOL single,
    UNICODE_STRING *filter,BOOL restart) {
    (void)ctx;(void)single;
    if(event||apc||!ios||!buffer||info_class!=12u)return (NTSTATUS)0xC000000Du;
    NT_IO_REQUEST r={0};r.operation=NT_IO_QUERY_DIRECTORY;r.handle=h;r.buffer=(uintptr_t)buffer;
    r.length=length;r.information_class=info_class;r.flags=restart?1u:0u;
    if(filter){r.object_name=filter->Buffer;r.name_length=filter->Length;r.name_maximum_length=filter->MaximumLength;}
    return nt_io_call(&r,ios);
}
__declspec(dllexport) NTSTATUS NtQueryInformationFile(HANDLE h,IO_STATUS_BLOCK *ios,
    void *buffer,ULONG length,ULONG info_class) {
    if(!ios||!buffer)return (NTSTATUS)0xC000000Du;
    NT_IO_REQUEST r={0};r.operation=NT_IO_QUERY_INFORMATION;r.handle=h;r.buffer=(uintptr_t)buffer;
    r.length=length;r.information_class=info_class;
    return nt_io_call(&r,ios);
}
__declspec(dllexport) NTSTATUS NtSetInformationFile(HANDLE h,IO_STATUS_BLOCK *ios,
    void *buffer,ULONG length,ULONG info_class) {
    if(!ios||!buffer)return (NTSTATUS)0xC000000Du;
    NT_IO_REQUEST r={0};r.operation=NT_IO_SET_INFORMATION;r.handle=h;r.buffer=(uintptr_t)buffer;
    r.length=length;r.information_class=info_class;
    return nt_io_call(&r,ios);
}
__declspec(dllexport) NTSTATUS NtFlushBuffersFile(HANDLE h,IO_STATUS_BLOCK *ios) {
    NT_IO_REQUEST r={0};r.operation=NT_IO_FLUSH;r.handle=h;
    return nt_io_call(&r,ios);
}
__declspec(dllexport) NTSTATUS NtClose(HANDLE h) {
    if ((h&0xF0000000u)==0x70000000u) {
        register uint64_t nr __asm__("rax")=SYS_THREAD_CLOSE;
        register uint64_t arg __asm__("rdi")=(uint32_t)h&0x0FFFFFFFu;
        __asm__ volatile("syscall":"+a"(nr):"D"(arg):"rcx","r11","memory");
        return (int32_t)nr==0?0:(NTSTATUS)0xC0000008u;
    }
    NT_IO_REQUEST r={0};r.operation=NT_IO_CLOSE;r.handle=h;
    return nt_io_call(&r,0);
}
