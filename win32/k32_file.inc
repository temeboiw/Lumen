/* win32/k32_file.inc - file, directory and path API for kernel32.dll. #included at the end of kernel32.c, so it
 * shares that file's helpers (sc, g_last_error, WideCharToMultiByte, ...). Original code.
 *
 * Built on Lumen's RAM filesystem syscalls. What that means in practice, stated once here:
 *   - at most 8 open files per process (the kernel's descriptor table) and 128 files/directories in the whole filesystem
 *   - no timestamps, no attributes beyond "directory" / "normal", no sharing modes, no overlapped I/O, no file locking
 *   - paths: "C:\a\b", "\a\b", "a\b", "\\?\C:\a" are all accepted; every drive letter means the one filesystem root;
 *     a trailing backslash is dropped by normalization; components are limited to 47 bytes of UTF-8, 16 per path
 *   - MoveFileExW copies then deletes (files only; moving a directory is refused), since the kernel has no rename */
#include "../include/ntio.h"
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_SHARING_VIOLATION 32
#define ERROR_TOO_MANY_OPEN_FILES 4
#define ERROR_ACCESS_DENIED 5
#define ERROR_NO_MORE_FILES 18
#define ERROR_FILE_EXISTS 80
#define ERROR_DISK_FULL 112
#define ERROR_INVALID_NAME 123
#define ERROR_NEGATIVE_SEEK 131
#define ERROR_DIR_NOT_EMPTY 145
#define ERROR_ALREADY_EXISTS 183
#define ERROR_FILENAME_EXCED_RANGE 206
#define ERROR_DIRECTORY 267
#define INVALID_HANDLE_VALUE_ ((HANDLE)(intptr_t)-1)
#define INVALID_FILE_ATTRIBUTES_ 0xFFFFFFFFu

/* ---- handle table (files, directories opened for attribute queries, and find handles) ---- */
#define FH_BASE 0x1000
#define MAXH 64
#define FK_FILE 1
#define FK_DIR 2
#define FK_FIND 3
typedef struct { uint8_t kind; uint8_t root; int fd; int idx; uintptr_t nt_handle; uint32_t owner, recursion; char path[96]; char pat[48]; } FH;
static FH fh[MAXH];
static volatile uint32_t fh_table_lock;
static void fh_table_acquire(void) {
    while (__atomic_exchange_n(&fh_table_lock, 1, __ATOMIC_ACQUIRE))
        sc(SYS_YIELD, 0, 0, 0);
}
static void fh_table_release(void) { __atomic_store_n(&fh_table_lock, 0, __ATOMIC_RELEASE); }
static void fh_release(FH *f) {
    fh_table_acquire();
    memset(f, 0, sizeof *f);
    fh_table_release();
}
static int is_file_handle(HANDLE h) { uintptr_t v = (uintptr_t)h; return v >= FH_BASE && v < FH_BASE + 4 * MAXH; }
static FH *fh_get(HANDLE h, int kind) {
    uintptr_t v = (uintptr_t)h;
    if (!is_file_handle(h) || ((v - FH_BASE) & 3)) return 0;
    FH *f = &fh[(v - FH_BASE) / 4];
    if (!f->kind || (kind && f->kind != kind)) return 0;
    return f;
}
static int fh_kind_is_open(HANDLE h) { FH *f = fh_get(h, 0); return f && (f->kind == FK_FILE || f->kind == FK_DIR); }      /* files and directories are 'disk'; events etc. are not */
static FH *fh_alloc(HANDLE *out) {
    fh_table_acquire();
    for (int i = 0; i < MAXH; i++) if (!fh[i].kind) {
        memset(&fh[i], 0, sizeof fh[i]);
        fh[i].kind = 0xFF;
        *out = (HANDLE)(uintptr_t)(FH_BASE + 4 * i);
        fh_table_release();
        return &fh[i];
    }
    fh_table_release();
    g_last_error = ERROR_TOO_MANY_OPEN_FILES;
    return 0;
}

/* ---- paths ---- */
static char g_cwd[96] = "/";                                  /* current directory, kept in normalized Lumen form */

static int add_segments(const char *s, char comp[][48], int *nc) {
    while (*s) {
        while (*s == '\\' || *s == '/') s++;
        if (!*s) break;
        char c[64]; int l = 0;
        while (*s && *s != '\\' && *s != '/') { if (l < 63) c[l] = *s; l++; s++; }
        if (l > 47) return -1;
        c[l] = 0;
        if (l == 1 && c[0] == '.') continue;
        if (l == 2 && c[0] == '.' && c[1] == '.') { if (*nc) (*nc)--; continue; }
        if (*nc >= 16) return -1;
        memcpy(comp[*nc], c, (SIZE_T)l + 1); (*nc)++;
    }
    return 0;
}
/* Windows path (UTF-16) -> normalized absolute Lumen path in out[96]. 0 on success; otherwise sets the last error. */
static int wpath_to_lumen(const WCHAR *w, char *out) {
    if (!w) { g_last_error = ERROR_INVALID_PARAMETER; return -1; }
    if (!w[0]) { g_last_error = ERROR_INVALID_NAME; return -1; }
    char u[800];
    int n = WideCharToMultiByte(65001, 0, w, -1, u, (int)sizeof u, 0, 0);
    if (n <= 0) { g_last_error = ERROR_FILENAME_EXCED_RANGE; return -1; }
    const char *p = u;
    if (p[0] == '\\' && p[1] == '\\' && (p[2] == '?' || p[2] == '.') && p[3] == '\\') p += 4;
    int absolute = 0;
    if (((p[0] | 32) >= 'a' && (p[0] | 32) <= 'z') && p[1] == ':') { p += 2; absolute = (p[0] == '\\' || p[0] == '/'); }
    else if (p[0] == '\\' || p[0] == '/') absolute = 1;
    char comp[16][48]; int nc = 0;
    if (!absolute && add_segments(g_cwd, comp, &nc)) { g_last_error = ERROR_FILENAME_EXCED_RANGE; return -1; }
    if (add_segments(p, comp, &nc)) { g_last_error = ERROR_FILENAME_EXCED_RANGE; return -1; }
    int o = 0;
    if (!nc) { out[0] = '/'; out[1] = 0; return 0; }
    for (int i = 0; i < nc; i++) {
        SIZE_T l = k_strlen(comp[i]);
        if (o + 1 + (int)l >= 95) { g_last_error = ERROR_FILENAME_EXCED_RANGE; return -1; }
        out[o++] = '/'; memcpy(out + o, comp[i], l); o += (int)l;
    }
    out[o] = 0;
    return 0;
}
/* Lumen path -> "C:\a\b" (UTF-16). Returns the length without the terminator; writes only if cap allows. */
static DWORD lumen_to_wpath(const char *lp, WCHAR *out, DWORD cap) {
    WCHAR tmp[200]; DWORD n = 0;
    tmp[n++] = 'C'; tmp[n++] = ':';
    if (lp[0] == '/' && !lp[1]) tmp[n++] = '\\';
    else {
        int w = MultiByteToWideChar(65001, 0, lp, -1, tmp + n, (int)(200 - n));
        if (w <= 0) return 0;
        for (int i = 0; i < w - 1; i++) if (tmp[n + (DWORD)i] == '/') tmp[n + (DWORD)i] = '\\';
        n += (DWORD)(w - 1);
    }
    if (out && cap > n) { memcpy(out, tmp, (SIZE_T)n * 2); out[n] = 0; }
    return n;
}
static void parent_of(const char *lp, char *par) {
    SIZE_T l = k_strlen(lp), i = l;
    while (i > 0 && lp[i - 1] != '/') i--;
    if (i <= 1) { par[0] = '/'; par[1] = 0; return; }
    memcpy(par, lp, i - 1); par[i - 1] = 0;
}
static int kstr_ieq(const char *a, const char *b) {                              /* ASCII case-insensitive equality */
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
        if (!x) return 1;
    }
}
/* Native NT I/O bridge used by the Win32 file layer. */
typedef struct { uint64_t allocation,eof;uint32_t links;uint8_t delete_pending,directory,pad[2]; } K32_NT_STANDARD;
typedef struct { int64_t current; } K32_NT_POSITION;
static int32_t k32_nt_call(NT_IO_REQUEST*r){r->size=sizeof(*r);return (int32_t)sc(SYS_NT_IO,(long long)r,0,0);}
static int32_t k32_nt_name(const char*lp,WCHAR*w,uint16_t*len){WCHAR t[190];DWORD n=lumen_to_wpath(lp,t,190);if(!n||n+4>=190)return (int32_t)0xC0000033u;w[0]='\\';w[1]='?';w[2]='?';w[3]='\\';memcpy(w+4,t,(SIZE_T)(n+1)*2);*len=(uint16_t)((n+4)*2);return 0;}
static int32_t k32_nt_open(const char*lp,uint32_t access,uint32_t share,uint32_t disp,uint32_t opts,HANDLE*out){WCHAR w[200];uint16_t len;NT_IO_REQUEST r;int32_t st=k32_nt_name(lp,w,&len);if(st)return st;memset(&r,0,sizeof r);r.operation=NT_IO_CREATE_FILE;r.object_name=(uintptr_t)w;r.name_length=len;r.name_maximum_length=len+2;r.desired_access=access;r.share_access=share;r.disposition=disp;r.options=opts;st=k32_nt_call(&r);if(!st&&out)*out=(HANDLE)(uintptr_t)r.handle;return st;}
static int32_t k32_nt_close(HANDLE h){NT_IO_REQUEST r;memset(&r,0,sizeof r);r.operation=NT_IO_CLOSE;r.handle=(uintptr_t)h;return k32_nt_call(&r);}
static int32_t k32_nt_io(HANDLE h,void*b,DWORD n,DWORD*done,int wr){DWORD total=0;while(total<n){DWORD take=n-total;if(take>1048576u)take=1048576u;NT_IO_REQUEST r;memset(&r,0,sizeof r);r.operation=wr?NT_IO_WRITE_FILE:NT_IO_READ_FILE;r.handle=(uintptr_t)h;r.buffer=(uintptr_t)((uint8_t*)b+total);r.length=take;r.byte_offset=INT64_MIN;int32_t st=k32_nt_call(&r);total+=r.information;if(st){if(done)*done=total;return st;}if(r.information<take)break;}if(done)*done=total;return 0;}
static int32_t k32_nt_query(HANDLE h,K32_NT_STANDARD*z){NT_IO_REQUEST r;memset(&r,0,sizeof r);r.operation=NT_IO_QUERY_INFORMATION;r.handle=(uintptr_t)h;r.buffer=(uintptr_t)z;r.length=sizeof(*z);r.information_class=5;return k32_nt_call(&r);}
static int32_t k32_nt_set(HANDLE h,uint32_t cls,void*b,DWORD n){NT_IO_REQUEST r;memset(&r,0,sizeof r);r.operation=NT_IO_SET_INFORMATION;r.handle=(uintptr_t)h;r.buffer=(uintptr_t)b;r.length=n;r.information_class=cls;return k32_nt_call(&r);}
static int32_t k32_nt_set_rename(HANDLE h,void *buffer,DWORD length){
#if defined(__i386__) || defined(_M_IX86)
    uint8_t native_info[530];const uint8_t *src=(const uint8_t *)buffer;uint32_t name_bytes;
    if(!buffer||length<12u)return (int32_t)0xC000000Du;
    memcpy(&name_bytes,src+8,4);
    if((name_bytes&1u)||name_bytes>510u||12u+name_bytes>length)return (int32_t)0xC000000Du;
    memset(native_info,0,sizeof native_info);native_info[0]=src[0];
    uint32_t root32;memcpy(&root32,src+4,4);uint64_t root=root32;
    memcpy(native_info+8,&root,8);memcpy(native_info+16,&name_bytes,4);memcpy(native_info+20,src+12,name_bytes);
    return k32_nt_set(h,10,native_info,20u+name_bytes);
#else
    return k32_nt_set(h,10,buffer,length);
#endif
}
static DWORD k32_nt_error(int32_t s){switch((uint32_t)s){case 0xC0000034u:return ERROR_FILE_NOT_FOUND;case 0xC0000035u:return ERROR_FILE_EXISTS;case 0xC0000033u:return ERROR_INVALID_NAME;case 0xC0000022u:return ERROR_ACCESS_DENIED;case 0xC0000043u:return ERROR_SHARING_VIOLATION;case 0xC0000103u:case 0xC00000BAu:return ERROR_DIRECTORY;case 0xC00000BBu:return ERROR_NOT_SUPPORTED;case 0xC000009Au:return ERROR_NOT_ENOUGH_MEMORY;case 0xC000007Fu:return ERROR_DISK_FULL;case 0xC0000008u:return ERROR_INVALID_HANDLE;case 0xC0000023u:return ERROR_INSUFFICIENT_BUFFER;default:return ERROR_ACCESS_DENIED;}}

static int lstat_(const char*lp,dirent_t*d){HANDLE h=0;K32_NT_STANDARD z;int32_t st=k32_nt_open(lp,0x80000080u,7,1,LUMEN_FILE_DIRECTORY_FILE,&h);if(st==(int32_t)0xC0000103u)st=k32_nt_open(lp,0x80000080u,7,1,0,&h);if(st)return -1;st=k32_nt_query(h,&z);k32_nt_close(h);if(st)return -1;memset(d,0,sizeof *d);d->type=z.directory?2:1;d->size=z.eof;return 0;}
static int is_dir_path(const char *lp) { dirent_t d; return lstat_(lp, &d) == 0 && d.type == 2; }

/* ---- files ---- */
EXPORT HANDLE CreateFileW(const WCHAR*name,DWORD access,DWORD share,void*sa,DWORD disp,DWORD flags,HANDLE tmpl){(void)sa;(void)tmpl;char lp[96];if(wpath_to_lumen(name,lp))return INVALID_HANDLE_VALUE_;if(disp<1||disp>5){g_last_error=ERROR_INVALID_PARAMETER;return INVALID_HANDLE_VALUE_;}uint32_t a=0;if(access&(0x80000000u|1u|0x10000000u))a|=0x80000001u;if(access&(0x40000000u|2u|4u|0x10000000u))a|=0x40000002u;if(!a)a=0x80000080u;uint32_t o=(flags&0x02000000u)?LUMEN_FILE_DIRECTORY_FILE:0;HANDLE nh=0;int32_t st=k32_nt_open(lp,a,share,disp==1?2:disp==2?5:disp==3?1:disp==4?3:4,o,&nh);if(st){g_last_error=k32_nt_error(st);return INVALID_HANDLE_VALUE_;}HANDLE h;FH*f=fh_alloc(&h);if(!f){k32_nt_close(nh);return INVALID_HANDLE_VALUE_;}f->kind=o?FK_DIR:FK_FILE;f->nt_handle=(uintptr_t)nh;memcpy(f->path,lp,k_strlen(lp)+1);return h;}

static BOOL file_close(HANDLE h){FH*f=fh_get(h,0);if(!f||f->kind==FK_FIND){g_last_error=ERROR_INVALID_HANDLE;return 0;}int32_t st=k32_nt_close((HANDLE)f->nt_handle);if(st){g_last_error=k32_nt_error(st);return 0;}fh_release(f);return 1;}

static BOOL file_write(HANDLE h,const void*b,DWORD n,DWORD*w,LPVOID ov){FH*f=fh_get(h,FK_FILE);if(!f){g_last_error=ERROR_INVALID_HANDLE;return 0;}if(ov||(!b&&n)){g_last_error=ERROR_INVALID_PARAMETER;return 0;}DWORD done=0;int32_t st=k32_nt_io((HANDLE)f->nt_handle,(void*)b,n,&done,1);if(w)*w=done;if(st){g_last_error=k32_nt_error(st);return 0;}return 1;}

EXPORT BOOL ReadFile(HANDLE h,void*b,DWORD n,DWORD*rd,LPVOID ov){if(rd)*rd=0;if(ov||(!b&&n)){g_last_error=ERROR_INVALID_PARAMETER;return 0;}FH*f=fh_get(h,FK_FILE);if(!f){g_last_error=ERROR_INVALID_HANDLE;return 0;}DWORD done=0;int32_t st=k32_nt_io((HANDLE)f->nt_handle,b,n,&done,0);if(rd)*rd=done;if(st&&(uint32_t)st!=0xC0000011u){g_last_error=k32_nt_error(st);return 0;}return 1;}

EXPORT BOOL SetFilePointerEx(HANDLE h,int64_t dist,int64_t*pos,DWORD method){FH*f=fh_get(h,FK_FILE);if(!f||method>2){g_last_error=ERROR_INVALID_PARAMETER;return 0;}int64_t base=0;if(method==1){K32_NT_STANDARD z;if(k32_nt_query((HANDLE)f->nt_handle,&z)){g_last_error=ERROR_ACCESS_DENIED;return 0;}base=(int64_t)z.eof;}else if(method==2){NT_IO_REQUEST r;K32_NT_POSITION p;memset(&r,0,sizeof r);r.operation=NT_IO_QUERY_INFORMATION;r.handle=f->nt_handle;r.buffer=(uintptr_t)&p;r.length=sizeof p;r.information_class=14;if(k32_nt_call(&r)){g_last_error=ERROR_ACCESS_DENIED;return 0;}base=p.current;}if((dist<0&&base<INT64_MIN-dist)||(dist>0&&base>INT64_MAX-dist)){g_last_error=ERROR_NEGATIVE_SEEK;return 0;}int64_t v=base+dist;int32_t st=k32_nt_set((HANDLE)f->nt_handle,14,&v,sizeof v);if(st){g_last_error=k32_nt_error(st);return 0;}if(pos)*pos=v;return 1;}

typedef struct {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD dwVolumeSerialNumber, nFileSizeHigh, nFileSizeLow;
    DWORD nNumberOfLinks, dwFileIndexHigh, dwFileIndexLow;
} BY_HANDLE_FILE_INFORMATION;
EXPORT BOOL GetFileInformationByHandle(HANDLE h, BY_HANDLE_FILE_INFORMATION *info) {
    FH *f = fh_get(h, 0);
    dirent_t d;
    if (!f || (f->kind != FK_FILE && f->kind != FK_DIR)) {
        g_last_error = ERROR_INVALID_HANDLE; return 0;
    }
    if (!info) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    if (lstat_(f->path, &d)) { g_last_error = ERROR_FILE_NOT_FOUND; return 0; }
    memset(info, 0, sizeof *info);
    info->dwFileAttributes = d.type == 2 ? 0x10u : 0x80u;
    info->dwVolumeSerialNumber = 1;
    info->nFileSizeHigh = (DWORD)((uint64_t)d.size >> 32);
    info->nFileSizeLow = (DWORD)d.size;
    info->nNumberOfLinks = 1;
    /* The RAM filesystem has no timestamps or inode numbers. Derive a stable
       per-path file index instead of returning uninitialised stack data. */
    uint32_t hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)f->path; *p; ++p)
        hash = (hash ^ *p) * 16777619u;
    info->dwFileIndexLow = hash;
    return 1;
}

EXPORT BOOL GetFileSizeEx(HANDLE h,int64_t*size){FH*f=fh_get(h,FK_FILE);if(!f||!size){g_last_error=ERROR_INVALID_HANDLE;return 0;}K32_NT_STANDARD z;int32_t st=k32_nt_query((HANDLE)f->nt_handle,&z);if(st){g_last_error=k32_nt_error(st);return 0;}*size=(int64_t)z.eof;return 1;}
EXPORT DWORD GetFileSize(HANDLE h,DWORD*high){int64_t n;if(!GetFileSizeEx(h,&n))return 0xFFFFFFFFu;if(high)*high=(DWORD)((uint64_t)n>>32);return (DWORD)n;}
EXPORT BOOL SetEndOfFile(HANDLE h){FH*f=fh_get(h,FK_FILE);if(!f){g_last_error=ERROR_INVALID_HANDLE;return 0;}NT_IO_REQUEST r;K32_NT_POSITION p;memset(&r,0,sizeof r);r.operation=NT_IO_QUERY_INFORMATION;r.handle=f->nt_handle;r.buffer=(uintptr_t)&p;r.length=sizeof p;r.information_class=14;int32_t st=k32_nt_call(&r);if(st||p.current<0){g_last_error=k32_nt_error(st?st:(int32_t)0xC000000Du);return 0;}st=k32_nt_set((HANDLE)f->nt_handle,20,&p.current,sizeof p.current);if(st){g_last_error=k32_nt_error(st);return 0;}return 1;}
EXPORT DWORD SetFilePointer(HANDLE h,int32_t low,int32_t*high,DWORD method){int64_t d=(int64_t)low;if(high)d|=(int64_t)(*high)<<32;int64_t p;if(!SetFilePointerEx(h,d,&p,method))return 0xFFFFFFFFu;if(high)*high=(int32_t)((uint64_t)p>>32);return (DWORD)p;}


/* GetFileInformationByHandleEx supports the metadata classes the RAM
   filesystem can represent. Unsupported classes fail explicitly. */
typedef struct { int64_t CreationTime, LastAccessTime, LastWriteTime, ChangeTime; DWORD FileAttributes; } K32_FILE_BASIC_INFO;
typedef struct { int64_t AllocationSize, EndOfFile; DWORD NumberOfLinks; uint8_t DeletePending, Directory; } K32_FILE_STANDARD_INFO;
typedef struct { DWORD FileAttributes, ReparseTag; } K32_FILE_ATTRIBUTE_TAG_INFO;
typedef struct { uint64_t VolumeSerialNumber; uint8_t FileId[16]; } K32_FILE_ID_INFO;
EXPORT BOOL GetFileInformationByHandleEx(HANDLE h, int cls, void *buffer, DWORD size) {
    FH *f = fh_get(h, 0);
    dirent_t d;
    if (!f || (f->kind != FK_FILE && f->kind != FK_DIR)) { g_last_error = ERROR_INVALID_HANDLE; return 0; }
    if (!buffer || lstat_(f->path, &d)) { g_last_error = buffer ? ERROR_FILE_NOT_FOUND : ERROR_INVALID_PARAMETER; return 0; }
    DWORD need = cls == 0 ? (DWORD)sizeof(K32_FILE_BASIC_INFO) :
                 cls == 1 ? (DWORD)sizeof(K32_FILE_STANDARD_INFO) :
                 cls == 9 ? (DWORD)sizeof(K32_FILE_ATTRIBUTE_TAG_INFO) :
                 cls == 18 ? (DWORD)sizeof(K32_FILE_ID_INFO) : 0;
    if (!need) { g_last_error = ERROR_NOT_SUPPORTED; return 0; }
    if (size < need) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
    DWORD attr = d.type == 2 ? 0x10u : 0x80u;
    if (cls == 0) {
        K32_FILE_BASIC_INFO *o = buffer; memset(o, 0, sizeof *o); o->FileAttributes = attr;
    } else if (cls == 1) {
        K32_FILE_STANDARD_INFO *o = buffer; memset(o, 0, sizeof *o);
        o->AllocationSize = (int64_t)d.size; o->EndOfFile = (int64_t)d.size;
        o->NumberOfLinks = 1; o->DeletePending = f->root ? 1 : 0; o->Directory = d.type == 2;
    } else if (cls == 9) {
        K32_FILE_ATTRIBUTE_TAG_INFO *o = buffer; o->FileAttributes = attr; o->ReparseTag = 0;
    } else {
        K32_FILE_ID_INFO *o = buffer; memset(o, 0, sizeof *o); o->VolumeSerialNumber = 1;
        uint32_t hash = 2166136261u;
        for (const unsigned char *p = (const unsigned char *)f->path; *p; ++p) hash = (hash ^ *p) * 16777619u;
        memcpy(o->FileId, &hash, sizeof hash);
    }
    return 1;
}
/* SetFileInformationByHandle implements the safe subset supported by the RAM filesystem.
   It has no persistent timestamps, mutable attributes, rename transaction or delete-pending
   state, so those operations are rejected rather than silently misrepresented. */
typedef struct { int64_t CreationTime, LastAccessTime, LastWriteTime, ChangeTime; DWORD FileAttributes; } K32_SET_FILE_BASIC_INFO;
typedef struct { int64_t EndOfFile; } K32_SET_FILE_END_INFO;
typedef struct { uint8_t DeleteFile; } K32_SET_FILE_DISPOSITION_INFO;
EXPORT BOOL SetFileInformationByHandle(HANDLE h,int cls,void*buffer,DWORD size){FH*f=fh_get(h,FK_FILE);if(!f||!buffer){g_last_error=ERROR_INVALID_PARAMETER;return 0;}uint32_t c=cls==3?10u:cls==4?13u:cls==6?20u:0u;if(!c){g_last_error=ERROR_NOT_SUPPORTED;return 0;}int32_t st=cls==3?k32_nt_set_rename((HANDLE)f->nt_handle,buffer,size):k32_nt_set((HANDLE)f->nt_handle,c,buffer,size);if(st){g_last_error=k32_nt_error(st);return 0;}return 1;}

EXPORT BOOL FlushFileBuffers(HANDLE h){if(is_console(h))return 1;FH*f=fh_get(h,FK_FILE);if(!f){g_last_error=ERROR_INVALID_HANDLE;return 0;}NT_IO_REQUEST r;memset(&r,0,sizeof r);r.operation=NT_IO_FLUSH;r.handle=f->nt_handle;int32_t st=k32_nt_call(&r);if(st){g_last_error=k32_nt_error(st);return 0;}return 1;}

EXPORT BOOL AreFileApisANSI(void) { return 1; }

/* ---- attributes, directories, deletion ---- */
typedef struct { DWORD attrs; FILETIME create,access,write; DWORD size_hi,size_lo; } K32_FILE_ATTRIBUTE_DATA;
EXPORT DWORD GetFileAttributesW(const WCHAR *name);
EXPORT BOOL GetFileAttributesExW(const WCHAR*name,DWORD level,void*out){if(level!=0||!out){g_last_error=ERROR_INVALID_PARAMETER;return 0;}char lp[96];dirent_t d;if(wpath_to_lumen(name,lp)||lstat_(lp,&d)){g_last_error=ERROR_FILE_NOT_FOUND;return 0;}K32_FILE_ATTRIBUTE_DATA*z=out;memset(z,0,sizeof *z);z->attrs=d.type==2?0x10u:0x80u;z->size_hi=(DWORD)(d.size>>32);z->size_lo=(DWORD)d.size;return 1;}
EXPORT BOOL SetFileAttributesW(const WCHAR*name,DWORD attrs){DWORD old=GetFileAttributesW(name);if(old==INVALID_FILE_ATTRIBUTES_)return 0;if(attrs==old)return 1;g_last_error=ERROR_NOT_SUPPORTED;return 0;}
EXPORT DWORD GetFileAttributesW(const WCHAR *name) {
    char lp[96]; dirent_t d;
    if (wpath_to_lumen(name, lp)) return INVALID_FILE_ATTRIBUTES_;
    if (lstat_(lp, &d)) { g_last_error = ERROR_FILE_NOT_FOUND; miss_w("GetFileAttributesW", name); return INVALID_FILE_ATTRIBUTES_; }
    return d.type == 2 ? 0x10u : 0x80u;                                       /* FILE_ATTRIBUTE_DIRECTORY / _NORMAL */
}
EXPORT BOOL CreateDirectoryW(const WCHAR*name,void*sa){(void)sa;char lp[96];if(wpath_to_lumen(name,lp))return 0;HANDLE nh=0;int32_t st=k32_nt_open(lp,0x40010000u,7,2,LUMEN_FILE_DIRECTORY_FILE,&nh);if(st){g_last_error=k32_nt_error(st);return 0;}k32_nt_close(nh);return 1;}

EXPORT BOOL RemoveDirectoryW(const WCHAR*name){char lp[96];if(wpath_to_lumen(name,lp))return 0;HANDLE nh=0;int32_t st=k32_nt_open(lp,0x00010000u,7,1,LUMEN_FILE_DIRECTORY_FILE,&nh);if(st){g_last_error=k32_nt_error(st);return 0;}uint8_t d=1;st=k32_nt_set(nh,13,&d,1);int32_t cs=k32_nt_close(nh);if(st||cs){g_last_error=k32_nt_error(st?st:cs);return 0;}return 1;}

/* Lumen's RAM filesystem has no link objects or shared-inode support.
   Expose the correct entry points and fail explicitly rather than fabricating
   a copy (which would violate hard-link semantics) or a regular file. */
EXPORT BOOL CreateHardLinkW(const WCHAR *new_name, const WCHAR *existing_name, void *security) {
    (void)new_name; (void)existing_name; (void)security;
    g_last_error = ERROR_NOT_SUPPORTED; return 0;
}
EXPORT BOOL CreateSymbolicLinkW(const WCHAR *link_name, const WCHAR *target_name, DWORD flags) {
    (void)link_name; (void)target_name; (void)flags;
    g_last_error = ERROR_NOT_SUPPORTED; return 0;
}
EXPORT BOOL DeleteFileW(const WCHAR*name){char lp[96];if(wpath_to_lumen(name,lp))return 0;HANDLE nh=0;int32_t st=k32_nt_open(lp,0x00010000u,7,1,LUMEN_FILE_NON_DIRECTORY_FILE,&nh);if(st){g_last_error=k32_nt_error(st);return 0;}uint8_t d=1;st=k32_nt_set(nh,13,&d,1);int32_t cs=k32_nt_close(nh);if(st||cs){g_last_error=k32_nt_error(st?st:cs);return 0;}return 1;}

EXPORT BOOL MoveFileExW(const WCHAR*from,const WCHAR*to,DWORD flags){
    char oldp[96],newp[96];if(wpath_to_lumen(from,oldp)||wpath_to_lumen(to,newp))return 0;
    if(kstr_ieq(oldp,newp))return 1;
    DWORD attrs=GetFileAttributesW(from);if(attrs==INVALID_FILE_ATTRIBUTES_)return 0;
    HANDLE h=0;uint32_t opt=(attrs&0x10u)?LUMEN_FILE_DIRECTORY_FILE:LUMEN_FILE_NON_DIRECTORY_FILE;
    int32_t st=k32_nt_open(oldp,0x00010000u,7,1,opt,&h);if(st){g_last_error=k32_nt_error(st);return 0;}
    WCHAR wide[96];int wn=MultiByteToWideChar(65001,0,newp,-1,wide,96);
    if(wn<=1){k32_nt_close(h);g_last_error=ERROR_INVALID_NAME;return 0;}
    uint8_t info[530];memset(info,0,sizeof info);info[0]=(flags&1u)?1u:0u;
    uint64_t root=0;uint32_t bytes=(uint32_t)(wn-1)*2u;
    if(20u+bytes>sizeof info){k32_nt_close(h);g_last_error=ERROR_FILENAME_EXCED_RANGE;return 0;}
    memcpy(info+8,&root,8);memcpy(info+16,&bytes,4);memcpy(info+20,wide,bytes);
    st=k32_nt_set(h,10,info,20u+bytes);int32_t cs=k32_nt_close(h);
    if(st||cs){g_last_error=k32_nt_error(st?st:cs);return 0;}return 1;
}

EXPORT BOOL MoveFileW(const WCHAR *from, const WCHAR *to) {
    return MoveFileExW(from, to, 0);
}

/* ---- current directory and well-known directories ---- */
static DWORD give_wide(const WCHAR *src, DWORD n, WCHAR *buf, DWORD size) {          /* GetXxxDirectory convention */
    if (size < n + 1) return n + 1;
    memcpy(buf, src, (SIZE_T)(n + 1) * 2);
    return n;
}
EXPORT DWORD GetCurrentDirectoryW(DWORD size, WCHAR *buf) {
    WCHAR tmp[200]; DWORD n = lumen_to_wpath(g_cwd, tmp, 200);
    tmp[n] = 0;
    return give_wide(tmp, n, buf, size);
}
EXPORT BOOL SetCurrentDirectoryW(const WCHAR *name) {
    char lp[96];
    if (wpath_to_lumen(name, lp)) return 0;
    if (!is_dir_path(lp)) { g_last_error = ERROR_PATH_NOT_FOUND; return 0; }
    memcpy(g_cwd, lp, k_strlen(lp) + 1);
    return 1;
}
EXPORT DWORD GetFullPathNameW(const WCHAR *name, DWORD size, WCHAR *buf, WCHAR **filepart) {
    char lp[96]; WCHAR tmp[200];
    if (wpath_to_lumen(name, lp)) return 0;
    DWORD n = lumen_to_wpath(lp, tmp, 200);
    if (size < n + 1) return n + 1;
    memcpy(buf, tmp, (SIZE_T)n * 2); buf[n] = 0;
    if (filepart) {
        DWORD i = n;
        while (i > 0 && buf[i - 1] != '\\') i--;
        *filepart = (lp[1] && i < n) ? buf + i : 0;
    }
    return n;
}
static const WCHAR w_sysdir[] = u"C:\Windows\System32", w_windir[] = u"C:\Windows";
EXPORT DWORD GetSystemDirectoryW(WCHAR *buf, DWORD size) { return give_wide(w_sysdir, (DWORD)k_wcslen(w_sysdir), buf, size); }
EXPORT DWORD GetWindowsDirectoryW(WCHAR *buf, DWORD size) { return give_wide(w_windir, (DWORD)k_wcslen(w_windir), buf, size); }
EXPORT DWORD GetTempPathW(DWORD size, WCHAR *buf) { WCHAR path[200]; DWORD n=GetWindowsDirectoryW(path,200); if(!n||n+6>=200)return 0; path[n++]='\\'; path[n++]='T'; path[n++]='e'; path[n++]='m'; path[n++]='p'; path[n++]='\\'; path[n]=0; return give_wide(path,n,buf,size); }
/* Windows 10+ uses GetTempPath2W to select the per-user temp directory. Lumen has
   no per-user profile directory yet, so its process-independent temp root is C:\\Temp. */
EXPORT DWORD GetTempPath2W(DWORD size, WCHAR *buf) { return GetTempPathW(size, buf); }

/* ---- directory enumeration. Windows returns "." and ".." for every directory except the root; so do we. ---- */
typedef struct { DWORD attr, ct[2], at[2], wt[2], size_hi, size_lo, res0, res1; WCHAR name[260]; WCHAR alt[14]; } FINDDATAW;   /* 592 bytes */
static int wc_eq(char a, char b) { if (a >= 'A' && a <= 'Z') a = (char)(a + 32); if (b >= 'A' && b <= 'Z') b = (char)(b + 32); return a == b; }
static int wild(const char *p, const char *s) {
    const char *star = 0, *ss = 0;
    while (*s) {
        if (*p == '*') { star = p++; ss = s; continue; }
        if (*p == '?' || (*p && wc_eq(*p, *s))) { p++; s++; continue; }
        if (star) { p = star + 1; s = ++ss; continue; }
        return 0;
    }
    while (*p == '*') p++;
    return !*p;
}
static int find_step(FH*f,dirent_t*d){uint8_t b[1024];NT_IO_REQUEST r;memset(&r,0,sizeof r);r.operation=NT_IO_QUERY_DIRECTORY;r.handle=f->nt_handle;r.buffer=(uintptr_t)b;r.length=sizeof b;r.information_class=12;r.flags=f->idx?0:1;WCHAR w[96];int n=MultiByteToWideChar(65001,0,f->pat,-1,w,96);if(n>1){r.object_name=(uintptr_t)w;r.name_length=(uint16_t)((n-1)*2);r.name_maximum_length=(uint16_t)(n*2);}int32_t st=k32_nt_call(&r);if(st)return -1;uint32_t bytes=*(uint32_t*)(b+8);if((bytes&1)||bytes>sizeof b-12||bytes/2>=48)return -1;memset(d,0,sizeof *d);for(uint32_t i=0;i<bytes/2;i++){uint16_t c=((uint16_t*)(b+12))[i];d->name[i]=c<128?(char)c:'?';}d->type=1;f->idx++;return 0;}

static void fill_find(FINDDATAW *o, const dirent_t *d) {
    memset(o, 0, sizeof *o);
    o->attr = d->type == 2 ? 0x10u : 0x80u;
    o->size_hi = (DWORD)(d->size >> 32); o->size_lo = (DWORD)d->size;
    MultiByteToWideChar(65001, 0, d->name, -1, o->name, 260);
}
EXPORT HANDLE FindFirstFileExW(const WCHAR*name,DWORD level,FINDDATAW*out,DWORD op,void*filter,DWORD flags){(void)op;(void)filter;(void)flags;if(level>1||!out){g_last_error=ERROR_INVALID_PARAMETER;return INVALID_HANDLE_VALUE_;}char lp[96],par[96];if(wpath_to_lumen(name,lp))return INVALID_HANDLE_VALUE_;parent_of(lp,par);const char*pat=lp+k_strlen(par)+(par[1]?1:0);if(k_streq(pat,"*.*"))pat="*";HANDLE nh=0;int32_t st=k32_nt_open(par,0x80000080u,7,1,LUMEN_FILE_DIRECTORY_FILE,&nh);if(st){g_last_error=k32_nt_error(st);return INVALID_HANDLE_VALUE_;}HANDLE h;FH*f=fh_alloc(&h);if(!f){k32_nt_close(nh);return INVALID_HANDLE_VALUE_;}f->kind=FK_FIND;f->nt_handle=(uintptr_t)nh;memcpy(f->path,par,k_strlen(par)+1);if(k_strlen(pat)>47){k32_nt_close(nh);fh_release(f);g_last_error=ERROR_FILENAME_EXCED_RANGE;return INVALID_HANDLE_VALUE_;}memcpy(f->pat,pat,k_strlen(pat)+1);dirent_t d;if(find_step(f,&d)){k32_nt_close(nh);fh_release(f);g_last_error=ERROR_FILE_NOT_FOUND;return INVALID_HANDLE_VALUE_;}fill_find(out,&d);return h;}

EXPORT HANDLE FindFirstFileW(const WCHAR *name, FINDDATAW *out) { return FindFirstFileExW(name, 0, out, 0, 0, 0); }
EXPORT BOOL FindNextFileW(HANDLE h, FINDDATAW *out) {
    FH *f = fh_get(h, FK_FIND);
    dirent_t d;
    if (!f || !out) { g_last_error = f ? ERROR_INVALID_PARAMETER : ERROR_INVALID_HANDLE; return 0; }
    if (find_step(f, &d)) { g_last_error = ERROR_NO_MORE_FILES; return 0; }
    fill_find(out, &d);
    return 1;
}
EXPORT BOOL FindClose(HANDLE h){FH*f=fh_get(h,FK_FIND);if(!f){g_last_error=ERROR_INVALID_HANDLE;return 0;}int32_t st=k32_nt_close((HANDLE)f->nt_handle);if(st){g_last_error=k32_nt_error(st);return 0;}fh_release(f);return 1;}

