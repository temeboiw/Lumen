/* Native x64 table-based unwind regression. Run: w64unwind.exe */
#include <stdint.h>
typedef uint8_t U8; typedef uint16_t U16; typedef uint32_t U32; typedef uint64_t U64;
typedef void *HANDLE;
#define IMP __declspec(dllimport)
typedef struct { U32 BeginAddress,EndAddress,UnwindData; } RUNTIME_FUNCTION;
typedef struct {
 U64 P1Home,P2Home,P3Home,P4Home,P5Home,P6Home;
 U32 ContextFlags,MxCsr; U16 SegCs,SegDs,SegEs,SegFs,SegGs,SegSs; U32 EFlags;
 U64 Dr0,Dr1,Dr2,Dr3,Dr6,Dr7;
 U64 Rax,Rcx,Rdx,Rbx,Rsp,Rbp,Rsi,Rdi,R8,R9,R10,R11,R12,R13,R14,R15,Rip;
 U8 tail[976];
} CONTEXT;
IMP void *RtlVirtualUnwind(U32,U64,U64,RUNTIME_FUNCTION *,CONTEXT *,U64 *,U64 *,void *);
IMP void RtlCaptureContext(CONTEXT *);
IMP int RtlAddFunctionTable(RUNTIME_FUNCTION *,U32,U64);
IMP int RtlDeleteFunctionTable(RUNTIME_FUNCTION *);
IMP RUNTIME_FUNCTION *RtlLookupFunctionEntry(U64,U64 *,void *);
IMP HANDLE GetStdHandle(U32);
IMP int WriteFile(HANDLE,const void *,U32,U32 *,void *);
IMP __attribute__((noreturn)) void ExitProcess(U32);
static void put(const char *s){U32 n=0;while(s[n])n++;WriteFile(GetStdHandle((U32)-11),s,n,&n,0);}
__attribute__((noinline,used)) static U64 unwind_lookup_probe(U64 a){volatile U64 frame[4];frame[0]=a;frame[1]=a+1;frame[2]=a+2;frame[3]=a+3;return frame[0]+frame[3];}
static struct { U8 pad[0x100]; RUNTIME_FUNCTION fn; U32 align; U8 unwind[16]; } image;
static U64 stack[8];
static CONTEXT c,leaf,captured;
static U64 leaf_stack[2];
static RUNTIME_FUNCTION dyn,overlap[2];
static U64 original_rsp,est,hd,static_base,dyn_base,found_base;
static int ok,added;
void w32start(void){
 image.fn.BeginAddress=0x1000;image.fn.EndAddress=0x1100;
 image.fn.UnwindData=(U32)((U8 *)image.unwind-(U8 *)&image);
 /* Version 1, two unwind slots: ALLOC_SMALL(32), then PUSH_NONVOL(RBX). */
 image.unwind[0]=1;image.unwind[1]=5;image.unwind[2]=2;image.unwind[3]=0;
 image.unwind[4]=5;image.unwind[5]=0x32;
 image.unwind[6]=1;image.unwind[7]=0x30;
 stack[4]=0x1122334455667788ULL;stack[5]=0x140001234ULL;
 c.Rsp=(U64)(uintptr_t)&stack[0];U64 original_rsp=c.Rsp,est=0,hd=~(U64)0;
 void *h=RtlVirtualUnwind(0,(U64)(uintptr_t)&image,(U64)(uintptr_t)&image+0x1005,
                         &image.fn,&c,&hd,&est,0);
 ok=!h&&hd==0&&est==original_rsp&&c.Rbx==0x1122334455667788ULL&&
        c.Rip==stack[5]&&c.Rsp==(U64)(uintptr_t)&stack[6];
 leaf_stack[0]=0x140005678ULL;
 leaf.Rsp=(U64)(uintptr_t)&leaf_stack[0];hd=~(U64)0;est=0;
 void *lh=RtlVirtualUnwind(0,0,0,0,&leaf,&hd,&est,0);
 ok=ok&&!lh&&hd==0&&est==(U64)(uintptr_t)&leaf_stack[0]&&
    leaf.Rip==leaf_stack[0]&&leaf.Rsp==(U64)(uintptr_t)&leaf_stack[1];
 static_base=0;
 RUNTIME_FUNCTION *static_fn=RtlLookupFunctionEntry((U64)(uintptr_t)&unwind_lookup_probe,&static_base,0);
 ok=ok&&static_fn&&static_base==0x140000000ULL;
 dyn.BeginAddress=0x1000;dyn.EndAddress=0x2000;dyn.UnwindData=0;
 dyn_base=(U64)(uintptr_t)&unwind_lookup_probe-0x1000;found_base=0;
 int added=RtlAddFunctionTable(&dyn,1,dyn_base);
 RUNTIME_FUNCTION *found=added?RtlLookupFunctionEntry((U64)(uintptr_t)&unwind_lookup_probe,&found_base,0):0;
 ok=ok&&added&&found==&dyn&&found_base==dyn_base&&RtlDeleteFunctionTable(&dyn);
 overlap[0].BeginAddress=0x1000;overlap[0].EndAddress=0x2000;overlap[1].BeginAddress=0x1fff;overlap[1].EndAddress=0x3000;
 ok=ok&&!RtlAddFunctionTable(overlap,2,dyn_base)&&!RtlAddFunctionTable(0,1,dyn_base);
 RtlCaptureContext(&captured);
 ok=ok&&captured.Rip!=0&&captured.Rsp!=0&&captured.ContextFlags==0x00100007u;
 put(ok?"X64 UNWIND METADATA TEST PASS\n":"X64 UNWIND METADATA TEST FAIL\n");
 ExitProcess(ok?0:1);
}
