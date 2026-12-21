#include <stdint.h>
typedef void* HANDLE;typedef uint32_t DWORD;typedef int BOOL;typedef uint16_t WCHAR;typedef int64_t LONGLONG;
#define IMP __declspec(dllimport)
#if defined(__i386__)
#define API __attribute__((stdcall))
__asm__(".text\n.globl _w32start\n_w32start:\n andl $-16,%esp\n subl $12,%esp\n call _w32main\n ud2\n");
#else
#define API
__asm__(".text\n.global w32start\nw32start:\n and $-16,%rsp\n sub $40,%rsp\n call w32main\n ud2\n");
#endif
IMP HANDLE API GetStdHandle(DWORD);IMP BOOL API WriteFile(HANDLE,const void*,DWORD,DWORD*,void*);IMP void API ExitProcess(DWORD);
IMP HANDLE API CreateFileW(const WCHAR*,DWORD,DWORD,void*,DWORD,DWORD,HANDLE);IMP BOOL API ReadFile(HANDLE,void*,DWORD,DWORD*,void*);IMP BOOL API CloseHandle(HANDLE);
IMP BOOL API SetFilePointerEx(HANDLE,LONGLONG,LONGLONG*,DWORD);IMP BOOL API GetFileSizeEx(HANDLE,LONGLONG*);IMP DWORD API GetFileAttributesW(const WCHAR*);IMP BOOL API GetFileAttributesExW(const WCHAR*,DWORD,void*);IMP BOOL API SetEndOfFile(HANDLE);
IMP BOOL API FlushFileBuffers(HANDLE);IMP BOOL API DeleteFileW(const WCHAR*);IMP HANDLE API FindFirstFileW(const WCHAR*,void*);IMP BOOL API FindNextFileW(HANDLE,void*);IMP BOOL API FindClose(HANDLE);
IMP BOOL API CreateDirectoryW(const WCHAR*,void*);IMP BOOL API RemoveDirectoryW(const WCHAR*);IMP BOOL API MoveFileW(const WCHAR*,const WCHAR*);
static HANDLE out;static void say(const char*s){DWORD n=0,w=0;while(s[n])n++;WriteFile(out,s,n,&w,0);}static int test(int ok,const char*n){say(ok?" PASS ":" FAIL ");say(n);say("\n");return !ok;}
typedef struct{DWORD attr,ct[2],at[2],wt[2],hi,lo,r0,r1;WCHAR name[260],alt[14];} FINDDATAW;
void w32main(void){out=GetStdHandle((DWORD)-11);say("k32filetest: Win32 file API via NT I/O\n");int f=0;static const WCHAR file[]=L"C:\\Windows\\Temp\\k32filetest.tmp";static const WCHAR pat[]=L"C:\\Windows\\Temp\\k32file*.tmp";static const WCHAR sub[]=L"C:\\Windows\\Temp\\k32filetest-dir";
HANDLE h=CreateFileW(file,0xC0000000u,7,0,2,0x80,0);f+=test((uintptr_t)h!=~(uintptr_t)0,"CreateFileW creates file");static const char data[]="Win32 through NT";DWORD n=0;f+=test(WriteFile(h,data,sizeof data,&n,0)&&n==sizeof data,"WriteFile writes");f+=test(FlushFileBuffers(h),"FlushFileBuffers");LONGLONG size=0;f+=test(GetFileSizeEx(h,&size)&&size==sizeof data,"GetFileSizeEx");uint8_t attr[36];f+=test(GetFileAttributesExW(file,0,attr),"GetFileAttributesExW");LONGLONG pos=0;f+=test(SetFilePointerEx(h,0,&pos,0)&&pos==0,"SetFilePointerEx");char back[sizeof data];f+=test(ReadFile(h,back,sizeof back,&n,0)&&n==sizeof back,"ReadFile reads");f+=test(SetFilePointerEx(h,0,&pos,0),"rewind before SetEndOfFile");f+=test(SetEndOfFile(h),"SetEndOfFile truncates through NT I/O");f+=test(GetFileSizeEx(h,&size)&&size==0,"truncated file size is zero");int same=1;for(unsigned i=0;i<sizeof data;i++)if(data[i]!=back[i])same=0;f+=test(same,"ReadFile data matches");f+=test(CloseHandle(h),"CloseHandle");f+=test((GetFileAttributesW(file)&0x80u)!=0,"GetFileAttributesW");FINDDATAW fd;HANDLE q=FindFirstFileW(pat,&fd);f+=test((uintptr_t)q!=~(uintptr_t)0,"FindFirstFileW");if((uintptr_t)q!=~(uintptr_t)0)f+=test(FindClose(q),"FindClose");f+=test(DeleteFileW(file),"DeleteFileW");f+=test(CreateDirectoryW(sub,0),"CreateDirectoryW");f+=test(RemoveDirectoryW(sub),"RemoveDirectoryW");
static const WCHAR pdir[]=L"C:\\LUMEN-PHASE4-DIR";static const WCHAR pfile[]=L"C:\\LUMEN-PHASE4-DIR\\SOURCE.TMP";static const WCHAR pnew[]=L"C:\\LUMEN-PHASE4-DIR\\RENAMED.TMP";
DeleteFileW(pnew);DeleteFileW(pfile);RemoveDirectoryW(pdir);
f+=test(CreateDirectoryW(pdir,0),"persistent NTFS CreateDirectoryW");HANDLE ph=CreateFileW(pfile,0xC0000000u,7,0,2,0x80,0);f+=test((uintptr_t)ph!=~(uintptr_t)0,"persistent NTFS CreateFileW");
static const char pdata[]="Lumen persistent NTFS phase four";static const char tail[]="TAIL";DWORD pn=0;f+=test(WriteFile(ph,pdata,sizeof pdata,&pn,0)&&pn==sizeof pdata,"persistent NTFS file growth and write");LONGLONG ppos=0;f+=test(SetFilePointerEx(ph,9000,&ppos,0)&&WriteFile(ph,tail,sizeof tail,&pn,0)&&pn==sizeof tail,"persistent multi-cluster growth");f+=test(GetFileSizeEx(ph,&size)&&size==9000+sizeof tail,"persistent NTFS extended size");f+=test(SetFilePointerEx(ph,16,&ppos,0)&&SetEndOfFile(ph),"persistent NTFS truncate");f+=test(GetFileSizeEx(ph,&size)&&size==16,"persistent NTFS truncated size");f+=test(FlushFileBuffers(ph),"persistent NTFS flush");f+=test(CloseHandle(ph),"persistent NTFS close");
f+=test(MoveFileW(pfile,pnew),"persistent NTFS rename");f+=test((GetFileAttributesW(pnew)&0x80u)!=0,"renamed NTFS file lookup");
ph=CreateFileW(pnew,0x80000000u,7,0,3,0x80,0);char pback[16];f+=test((uintptr_t)ph!=~(uintptr_t)0,"open renamed NTFS file");f+=test(ReadFile(ph,pback,sizeof pback,&pn,0)&&pn==sizeof pback,"read renamed NTFS data");int peq=1;for(unsigned i=0;i<sizeof pback;i++)if(pdata[i]!=pback[i])peq=0;f+=test(peq,"persistent NTFS data verified");f+=test(CloseHandle(ph),"close renamed NTFS file");
f+=test(DeleteFileW(pnew),"persistent NTFS DeleteFileW");f+=test(RemoveDirectoryW(pdir),"persistent NTFS RemoveDirectoryW");
say(f?"K32FILETEST FAIL\n":"K32FILETEST PASS\n");ExitProcess(f?1:0);}
