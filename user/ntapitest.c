#include <stdint.h>
typedef uintptr_t HANDLE; typedef uint16_t WCHAR; typedef uint32_t ULONG; typedef int32_t NTSTATUS;
typedef struct { uint16_t Length,MaximumLength; uintptr_t Buffer; } UNICODE_STRING;
typedef struct { uint32_t Length; uintptr_t RootDirectory,ObjectName; uint32_t Attributes; uintptr_t SecurityDescriptor,SecurityQualityOfService; } OBJECT_ATTRIBUTES;
typedef struct { union { NTSTATUS Status; uintptr_t Pointer; }; uintptr_t Information; } IO_STATUS_BLOCK;
typedef struct { int64_t QuadPart; } LARGE_INTEGER;
#define IMP __declspec(dllimport)
#if defined(__i386__)
#define NTAPI __attribute__((stdcall))
#else
#define NTAPI
#endif
IMP NTSTATUS NTAPI NtCreateFile(HANDLE*,ULONG,OBJECT_ATTRIBUTES*,IO_STATUS_BLOCK*,LARGE_INTEGER*,ULONG,ULONG,ULONG,ULONG,void*,ULONG);
IMP NTSTATUS NTAPI NtOpenFile(HANDLE*,ULONG,OBJECT_ATTRIBUTES*,IO_STATUS_BLOCK*,ULONG,ULONG);
IMP NTSTATUS NTAPI NtReadFile(HANDLE,HANDLE,void*,void*,IO_STATUS_BLOCK*,void*,ULONG,LARGE_INTEGER*,ULONG*);
IMP NTSTATUS NTAPI NtWriteFile(HANDLE,HANDLE,void*,void*,IO_STATUS_BLOCK*,const void*,ULONG,LARGE_INTEGER*,ULONG*);
IMP NTSTATUS NTAPI NtQueryDirectoryFile(HANDLE,HANDLE,void*,void*,IO_STATUS_BLOCK*,void*,ULONG,ULONG,uint32_t,UNICODE_STRING*,uint32_t);
IMP NTSTATUS NTAPI NtQueryInformationFile(HANDLE,IO_STATUS_BLOCK*,void*,ULONG,ULONG);
IMP NTSTATUS NTAPI NtSetInformationFile(HANDLE,IO_STATUS_BLOCK*,void*,ULONG,ULONG);
IMP NTSTATUS NTAPI NtFlushBuffersFile(HANDLE,IO_STATUS_BLOCK*);
IMP NTSTATUS NTAPI NtClose(HANDLE);
IMP HANDLE NTAPI GetStdHandle(ULONG); IMP int NTAPI WriteFile(HANDLE,const void*,ULONG,ULONG*,void*); IMP __attribute__((noreturn)) void NTAPI ExitProcess(ULONG);
#if defined(__i386__)
__asm__(".text\n.globl _w32start\n_w32start:\n andl $-16, %esp\n subl $12, %esp\n call _w32main\n ud2\n");
#else
__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");
#endif
static HANDLE out;
static void say(const char*s){ULONG n=0,w=0;while(s[n])n++;WriteFile(out,s,n,&w,0);}
static int check(int ok,const char*name){say(ok?"  PASS ":"  FAIL ");say(name);say("\n");return ok?0:1;}
static void init_name(UNICODE_STRING*u,const WCHAR*p,ULONG bytes){u->Length=(uint16_t)bytes;u->MaximumLength=(uint16_t)(bytes+2);u->Buffer=(uintptr_t)p;}
static void init_oa(OBJECT_ATTRIBUTES*o,UNICODE_STRING*u,HANDLE root){o->Length=sizeof(*o);o->RootDirectory=root;o->ObjectName=(uintptr_t)u;o->Attributes=0x40;o->SecurityDescriptor=0;o->SecurityQualityOfService=0;}
void w32main(void){
    out=GetStdHandle((ULONG)-11);say("ntapitest: native NT I/O Phase 2\n");
    static const WCHAR dirpath[]=L"\\??\\C:\\Windows\\Temp";
    static const WCHAR filename[]=L"ntapitest.tmp";
    UNICODE_STRING du,fu;OBJECT_ATTRIBUTES doa,foa;IO_STATUS_BLOCK ios;
    init_name(&du,dirpath,(sizeof dirpath/sizeof dirpath[0]-1)*2);init_oa(&doa,&du,0);
    HANDLE dh=0,fh=0,oh=0;int fail=0;
    NTSTATUS st=NtCreateFile(&dh,0x80000000u,&doa,&ios,0,0,7,1,1,0,0);
    fail+=check(st==0&&dh!=0,"NtCreateFile opens directory with FILE_DIRECTORY_FILE");
    init_name(&fu,filename,(sizeof filename/sizeof filename[0]-1)*2);
    init_oa(&foa,&fu,dh);
    st=NtCreateFile(&fh,0xC0010002u,&foa,&ios,0,0,7,2,0,0,0);
    fail+=check(st==0&&fh!=0,"NtCreateFile creates a relative file");
    static const char payload[]="NT native IO";char back[sizeof payload];LARGE_INTEGER off={0};
    st=NtWriteFile(fh,0,0,0,&ios,payload,sizeof payload,&off,0);
    fail+=check(st==0&&ios.Information==sizeof payload,"NtWriteFile writes data");
    st=NtReadFile(fh,0,0,0,&ios,back,sizeof back,&off,0);
    int same=st==0&&ios.Information==sizeof payload;for(ULONG i=0;same&&i<sizeof payload;i++)if(back[i]!=payload[i])same=0;
    fail+=check(same,"NtReadFile returns identical data");
    uint8_t standard[24];st=NtQueryInformationFile(fh,&ios,standard,sizeof standard,5);
    uint64_t size=0;if(st==0)for(int i=7;i>=0;i--)size=(size<<8)|standard[8+i];
    fail+=check(st==0&&size==sizeof payload,"NtQueryInformationFile returns FileStandardInformation");
    fail+=check(NtFlushBuffersFile(fh,&ios)==0,"NtFlushBuffersFile succeeds");
    st=NtOpenFile(&oh,0x80000000u,&foa,&ios,7,0);
    fail+=check(st==0&&oh!=0,"NtOpenFile opens existing file");if(oh){NtClose(oh);oh=0;}
    WCHAR filterbuf[32];const WCHAR filter[]=L"ntapitest.tmp";for(ULONG i=0;i<sizeof filter/2;i++)filterbuf[i]=filter[i];
    UNICODE_STRING filteru;init_name(&filteru,filterbuf,(sizeof filter/2-1)*2);
    uint8_t entries[256];st=NtQueryDirectoryFile(dh,0,0,0,&ios,entries,sizeof entries,12,1,&filteru,1);
    fail+=check(st==0&&ios.Information>=12,"NtQueryDirectoryFile enumerates matching names");
    uint8_t disposition=1;st=NtSetInformationFile(fh,&ios,&disposition,1,13);
    fail+=check(st==0,"NtSetInformationFile marks file for deletion");
    fail+=check(NtClose(fh)==0,"NtClose closes and deletes file");fh=0;
    st=NtOpenFile(&oh,0x80000000u,&foa,&ios,7,0);
    fail+=check(st==0xC0000034u,"deleted file cannot be reopened");
    fail+=check(NtClose(dh)==0,"NtClose closes directory");dh=0;
    say(fail?"NTAPITEST FAIL\n":"NTAPITEST PASS\n");ExitProcess(fail?1:0);
}
