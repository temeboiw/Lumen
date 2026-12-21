#include "kernel.h"

#define ST_SUCCESS                0x00000000u
#define ST_INVALID_PARAMETER      0xC000000Du
#define ST_INVALID_HANDLE         0xC0000008u
#define ST_ACCESS_DENIED          0xC0000022u
#define ST_NAME_NOT_FOUND         0xC0000034u
#define ST_NAME_COLLISION         0xC0000035u
#define ST_NAME_INVALID           0xC0000033u
#define ST_NOT_A_DIRECTORY        0xC0000103u
#define ST_FILE_IS_DIRECTORY      0xC00000BAu
#define ST_END_OF_FILE            0xC0000011u
#define ST_NOT_SUPPORTED          0xC00000BBu
#define ST_INSUFFICIENT_RESOURCES 0xC000009Au
#define ST_SHARING_VIOLATION      0xC0000043u
#define ST_DISK_FULL              0xC000007Fu

#define F_READ_DATA       0x00000001u
#define F_WRITE_DATA      0x00000002u
#define F_APPEND_DATA     0x00000004u
#define F_READ_ATTRIBUTES 0x00000080u
#define F_DELETE          0x00010000u
#define G_ALL             0x10000000u
#define G_WRITE           0x40000000u
#define G_READ            0x80000000u
#define F_SHARE_READ      0x00000001u
#define F_SHARE_WRITE     0x00000002u
#define F_SHARE_DELETE    0x00000004u
#define F_SUPERSEDE       0u
#define F_OPEN            1u
#define F_CREATE          2u
#define F_OPEN_IF         3u
#define F_OVERWRITE       4u
#define F_OVERWRITE_IF    5u
#define F_DIRECTORY       0x00000001u
#define F_NON_DIRECTORY   0x00000040u
#define F_SYNC_ALERT      0x00000010u
#define F_SYNC_NONALERT   0x00000020u
#define F_WRITE_THROUGH   0x00000002u
#define F_SEQUENTIAL      0x00000004u
#define F_RANDOM          0x00000800u
#define HANDLE_TAG        0x40000000u
#define HANDLE_TAG_MASK   0xC0000000u
#define HANDLE_GEN_MASK   0x01FFFFFFu
#define MAX_TRANSFER      (1024u * 1024u)

struct nt_file_object {
    uint32_t references, granted_access, share_access;
    proc_t *owner;
    int32_t fd;
    uint8_t used, directory, delete_pending;
    uint32_t directory_cursor;
    char path[96];
};
static nt_file_object_t file_objects[MAX_PROC * MAX_NT_HANDLES];
static int path_equal(const char *a,const char *b);

static int is_sep(char c) { return c=='/'||c=='\\'; }
static int prefix_ci(const char *s,const char *p) {
    while (*p) {
        char a=*s++,b=*p++;
        if (a>='A'&&a<='Z') a=(char)(a+32);
        if (b>='A'&&b<='Z') b=(char)(b+32);
        if (a!=b) return 0;
    }
    return 1;
}
static int normalize(const char *in,char out[96]) {
    char parts[16][48]; unsigned count=0; const char *p=in;
    if (prefix_ci(p,"\\??\\")) p+=4;
    else if (prefix_ci(p,"\\DosDevices\\")) p+=12;
    else if (prefix_ci(p,"\\\\?\\")) p+=4;
    if (((p[0]>='A'&&p[0]<='Z')||(p[0]>='a'&&p[0]<='z'))&&p[1]==':') p+=2;
    while (*p) {
        while (is_sep(*p)) p++;
        if (!*p) break;
        char part[48]; unsigned n=0;
        while (*p&&!is_sep(*p)) { if (n>=47) return -1; part[n++]=*p++; }
        part[n]=0;
        if (!strcmp(part,".")) continue;
        if (!strcmp(part,"..")) { if (count) count--; continue; }
        if (!n||count>=16) return -1;
        memcpy(parts[count++],part,n+1);
    }
    unsigned at=0; out[at++]='/';
    for (unsigned i=0;i<count;i++) {
        unsigned n=(unsigned)strlen(parts[i]);
        if (at+n+(i+1<count?1u:0u)>=96) return -1;
        memcpy(out+at,parts[i],n); at+=n;
        if (i+1<count) out[at++]='/';
    }
    out[at]=0; return 0;
}
static nt_file_object_t *lookup(proc_t *p,uint64_t value) {
    uint32_t h=(uint32_t)value;
    if ((value>>32)||(h&HANDLE_TAG_MASK)!=HANDLE_TAG) return 0;
    uint32_t slot=h&31u,gen=(h>>5)&HANDLE_GEN_MASK;
    if (!gen) return 0;
    nt_file_handle_t *entry=&p->nt_handles[slot];
    if (!entry->used||entry->generation!=gen||!entry->object||!entry->object->used) return 0;
    return entry->object;
}
static int object_reference(nt_file_object_t *o) {
    if (!o||!o->used||o->references==UINT32_MAX) return 0;
    o->references++; return 1;
}
static void object_dereference(nt_file_object_t *o) {
    if (!o||!o->used||!o->references) return;
    if (--o->references) return;
    if (o->fd>=0&&o->owner) vfs_close(o->owner,o->fd);
    if (o->delete_pending&&o->owner) {
        int other=0;
        for(uint32_t i=0;i<MAX_PROC*MAX_NT_HANDLES;i++)
            if(file_objects[i].used&&(&file_objects[i]!=o)&&path_equal(file_objects[i].path,o->path)){other=1;break;}
        if(!other)vfs_unlink(o->path);
    }
    memset(o,0,sizeof *o);
}
static uint64_t allocate(proc_t *p,const char *path,int fd,int directory,uint32_t access,uint32_t share) {
    uint32_t slot=MAX_NT_HANDLES; nt_file_object_t *o=0;
    for (uint32_t i=0;i<MAX_NT_HANDLES;i++) if (!p->nt_handles[i].used) { slot=i; break; }
    if (slot==MAX_NT_HANDLES) return 0;
    for (uint32_t i=0;i<MAX_PROC*MAX_NT_HANDLES;i++) if (!file_objects[i].used) { o=&file_objects[i]; break; }
    if (!o) return 0;
    nt_file_handle_t *entry=&p->nt_handles[slot];
    uint32_t gen=(entry->generation+1u)&HANDLE_GEN_MASK;
    if (!gen) gen=1;
    memset(o,0,sizeof *o); o->references=1; o->owner=p; o->fd=fd;
    o->granted_access=access; o->share_access=share; o->used=1;
    o->directory=(uint8_t)directory; memcpy(o->path,path,strlen(path)+1);
    entry->generation=gen; entry->object=o; entry->used=1;
    return (uint64_t)(HANDLE_TAG|(gen<<5)|slot);
}
static uint32_t close_handle(proc_t *p,uint64_t h) {
    uint32_t v=(uint32_t)h;
    if ((h>>32)||(v&HANDLE_TAG_MASK)!=HANDLE_TAG) return ST_INVALID_HANDLE;
    uint32_t slot=v&31u,gen=(v>>5)&HANDLE_GEN_MASK;
    nt_file_handle_t *entry=&p->nt_handles[slot];
    if (!gen||!entry->used||entry->generation!=gen||!entry->object) return ST_INVALID_HANDLE;
    nt_file_object_t *o=entry->object;
    entry->used=0; entry->object=0;
    object_dereference(o);
    return ST_SUCCESS;
}
void NtIoCloseProcess(proc_t *p) {
    if (!p) return;
    for (uint32_t i=0;i<MAX_NT_HANDLES;i++) if (p->nt_handles[i].used) {
        uint32_t h=HANDLE_TAG|(p->nt_handles[i].generation<<5)|i;
        close_handle(p,h);
    }
}
static int utf8_next(const char **text,uint32_t *cp) {
    const uint8_t *s=(const uint8_t *)*text;uint32_t c=s[0],n;
    if(c<0x80u){*cp=c;n=1;}
    else if(c>=0xC2u&&c<=0xDFu){*cp=c&0x1Fu;n=2;}
    else if(c>=0xE0u&&c<=0xEFu){*cp=c&0x0Fu;n=3;}
    else if(c>=0xF0u&&c<=0xF4u){*cp=c&7u;n=4;}
    else return -1;
    for(uint32_t i=1;i<n;i++){if((s[i]&0xC0u)!=0x80u)return -1;*cp=(*cp<<6)|(s[i]&0x3Fu);}
    if((n==2&&*cp<0x80u)||(n==3&&*cp<0x800u)||(n==4&&*cp<0x10000u)||
       *cp>0x10FFFFu||(*cp>=0xD800u&&*cp<=0xDFFFu))return -1;
    *text+=(int)n;return 0;
}
static uint32_t fold_char(uint32_t c) {
    if(c>='A'&&c<='Z')return c+32u;
    if((c>=0x00C0u&&c<=0x00D6u)||(c>=0x00D8u&&c<=0x00DEu))return c+32u;
    if(c>=0x0391u&&c<=0x03ABu&&c!=0x03A2u)return c+32u;
    if(c>=0x0410u&&c<=0x042Fu)return c+32u;
    return c;
}
static int path_equal(const char *a,const char *b) {
    while(*a&&*b){uint32_t x,y;if(utf8_next(&a,&x)||utf8_next(&b,&y))return 0;if(fold_char(x)!=fold_char(y))return 0;}
    return !*a&&!*b;
}
static int share_ok(const char *path,uint32_t access,uint32_t share) {
    uint32_t rd=(access&(F_READ_DATA|G_READ|G_ALL))!=0;
    uint32_t wr=(access&(F_WRITE_DATA|F_APPEND_DATA|G_WRITE|G_ALL))!=0;
    uint32_t del=(access&F_DELETE)!=0;
    for (uint32_t pi=0;pi<MAX_PROC;pi++) for (uint32_t i=0;i<MAX_NT_HANDLES;i++) {
        nt_file_handle_t *entry=&procs[pi].nt_handles[i];
        nt_file_object_t *o=entry->used?entry->object:0;
        if (!o||!o->used||!path_equal(o->path,path)) continue;
        uint32_t oldrd=(o->granted_access&(F_READ_DATA|G_READ|G_ALL))!=0;
        uint32_t oldwr=(o->granted_access&(F_WRITE_DATA|F_APPEND_DATA|G_WRITE|G_ALL))!=0;
        uint32_t olddel=(o->granted_access&F_DELETE)!=0;
        if ((oldrd&&!(share&F_SHARE_READ))||(oldwr&&!(share&F_SHARE_WRITE))||
            (olddel&&!(share&F_SHARE_DELETE))||(rd&&!(o->share_access&F_SHARE_READ))||
            (wr&&!(o->share_access&F_SHARE_WRITE))||(del&&!(o->share_access&F_SHARE_DELETE))) return 0;
    }
    return 1;
}
static uint32_t resolve_path(proc_t *p,uint64_t root,const char *name,char out[96]) {
    char joined[192];
    int absolute=is_sep(name[0])||
        (((name[0]>='A'&&name[0]<='Z')||(name[0]>='a'&&name[0]<='z'))&&name[1]==':');
    if (!absolute&&root) {
        nt_file_object_t *r=lookup(p,root);
        if (!r) return ST_INVALID_HANDLE;
        if (!object_reference(r)) return ST_INVALID_HANDLE;
        if (!r->directory) { object_dereference(r); return ST_NOT_A_DIRECTORY; }
        size_t a=strlen(r->path),b=strlen(name);
        if (a+b+2>sizeof joined) { object_dereference(r); return ST_NAME_INVALID; }
        memcpy(joined,r->path,a);
        if (a>1) joined[a++]='/';
        memcpy(joined+a,name,b+1);
        object_dereference(r);
        return normalize(joined,out)?ST_NAME_INVALID:ST_SUCCESS;
    }
    return normalize(name,out)?ST_NAME_INVALID:ST_SUCCESS;
}
static uint32_t create_path(proc_t *p,const char *path,uint32_t access,uint32_t share,
                            uint32_t disposition,uint32_t options,uint64_t *handle,uint32_t *information) {
    const uint32_t supported=F_DIRECTORY|F_NON_DIRECTORY|F_SYNC_ALERT|F_SYNC_NONALERT|
        F_WRITE_THROUGH|F_SEQUENTIAL|F_RANDOM;
    if (disposition>F_OVERWRITE_IF||(options&~supported)) return ST_INVALID_PARAMETER;
    int want_dir=(options&F_DIRECTORY)!=0;
    if (want_dir&&(options&F_NON_DIRECTORY)) return ST_INVALID_PARAMETER;
    dirent_t de; int exists=vfs_stat(path,&de)==0;
    if (exists&&disposition==F_CREATE) return ST_NAME_COLLISION;
    if (!exists&&(disposition==F_OPEN||disposition==F_OVERWRITE)) return ST_NAME_NOT_FOUND;
    if (exists&&want_dir&&de.type!=2) return ST_NOT_A_DIRECTORY;
    if (exists&&!want_dir&&de.type==2) return ST_FILE_IS_DIRECTORY;
    if (!exists&&want_dir) {
        if (vfs_mkdir(path)) return ST_ACCESS_DENIED;
    } else if (!exists&&!(access&(F_WRITE_DATA|F_APPEND_DATA|G_WRITE|G_ALL))) {
        return ST_ACCESS_DENIED;
    }
    if (!share_ok(path,access,share)) return ST_SHARING_VIOLATION;
    int fd=-1;
    if (!want_dir) {
        int flags=0;
        if (access&(F_READ_DATA|G_READ|G_ALL)) flags|=O_READ;
        if (access&(F_WRITE_DATA|F_APPEND_DATA|G_WRITE|G_ALL)) flags|=O_WRITE;
        if (!flags) flags=O_READ;
        if ((access&F_APPEND_DATA)&&!(access&F_WRITE_DATA)) flags|=O_APPEND;
        if (!exists) flags|=O_CREATE;
        if (exists&&(disposition==F_SUPERSEDE||disposition==F_OVERWRITE||disposition==F_OVERWRITE_IF)) flags|=O_TRUNC;
        fd=vfs_open(p,path,flags);
        if (fd<0) return exists&&(flags&O_TRUNC)?ST_NOT_SUPPORTED:ST_ACCESS_DENIED;
    }
    uint64_t h=allocate(p,path,fd,want_dir,access,share);
    if (!h) { if (fd>=0) vfs_close(p,fd); if (!exists) vfs_unlink(path); return ST_INSUFFICIENT_RESOURCES; }
    *handle=h;
    *information=!exists?2u:(disposition==F_SUPERSEDE?0u:
        ((disposition==F_OVERWRITE||disposition==F_OVERWRITE_IF)?3u:1u));
    return ST_SUCCESS;
}
static uint32_t transfer(proc_t *p,uint64_t h,void *buffer,uint64_t length,
                         int64_t offset,int write,int user,uint32_t *information) {
    nt_file_object_t *o=lookup(p,h);
    if (!o) return ST_INVALID_HANDLE;
    if (o->directory||o->fd<0) return ST_FILE_IS_DIRECTORY;
    if (length>MAX_TRANSFER||(!buffer&&length)) return ST_INVALID_PARAMETER;
    uint32_t required=write?(F_WRITE_DATA|F_APPEND_DATA|G_WRITE|G_ALL):(F_READ_DATA|G_READ|G_ALL);
    if (!(o->granted_access&required)) return ST_ACCESS_DENIED;
    if (user&&length&&!vmm_user_ok(p->cr3,(uint64_t)(uintptr_t)buffer,length,write?0:1))
        return ST_INVALID_PARAMETER;
    if (offset!=INT64_MIN&&vfs_seek(o->owner,o->fd,(long long)offset,0)<0) return ST_INVALID_PARAMETER;
    long long n=write?vfs_write(o->owner,o->fd,buffer,length):vfs_read(o->owner,o->fd,buffer,length);
    if (n<0) return ST_DISK_FULL;
    *information=(uint32_t)n;
    if (!write&&length&&n==0) return ST_END_OF_FILE;
    return ST_SUCCESS;
}
static uint32_t copy_name(proc_t *p,const NT_IO_REQUEST *r,char name[256]) {
    if (!r->object_name||!r->name_length||(r->name_length&1u)||r->name_length>510u||
        r->name_maximum_length<r->name_length||
        !vmm_user_ok(p->cr3,r->object_name,r->name_length,0)) return ST_INVALID_PARAMETER;
    uint32_t chars=r->name_length/2,out=0;
    for (uint32_t i=0;i<chars;i++) {
        uint16_t w; memcpy(&w,(const void *)(uintptr_t)(r->object_name+i*2),2);
        uint32_t cp=w;
        if (w>=0xD800u&&w<=0xDBFFu) {
            if (++i>=chars) return ST_NAME_INVALID;
            uint16_t lo; memcpy(&lo,(const void *)(uintptr_t)(r->object_name+i*2),2);
            if (lo<0xDC00u||lo>0xDFFFu) return ST_NAME_INVALID;
            cp=0x10000u+(((uint32_t)w-0xD800u)<<10)+(lo-0xDC00u);
        } else if (w>=0xDC00u&&w<=0xDFFFu) return ST_NAME_INVALID;
        if (!cp) return ST_NAME_INVALID;
        char enc[4]; uint32_t n;
        if (cp<0x80u) { enc[0]=(char)cp; n=1; }
        else if (cp<0x800u) { enc[0]=(char)(0xC0u|(cp>>6)); enc[1]=(char)(0x80u|(cp&0x3Fu)); n=2; }
        else if (cp<0x10000u) { enc[0]=(char)(0xE0u|(cp>>12)); enc[1]=(char)(0x80u|((cp>>6)&0x3Fu)); enc[2]=(char)(0x80u|(cp&0x3Fu)); n=3; }
        else { enc[0]=(char)(0xF0u|(cp>>18)); enc[1]=(char)(0x80u|((cp>>12)&0x3Fu)); enc[2]=(char)(0x80u|((cp>>6)&0x3Fu)); enc[3]=(char)(0x80u|(cp&0x3Fu)); n=4; }
        if (out+n>=256u) return ST_NAME_INVALID;
        memcpy(name+out,enc,n); out+=n;
    }
    name[out]=0;
    return ST_SUCCESS;
}
static int ntio_wildcard_match(const char *pattern,const char *name) {
    const char *star=0,*retry=0;
    while(*name){
        if(*pattern=='?'||(*pattern&&
           ((pattern[0]>='A'&&pattern[0]<='Z'?pattern[0]+32:pattern[0])==
            (name[0]>='A'&&name[0]<='Z'?name[0]+32:name[0])))){
            pattern++;name++;continue;
        }
        if(*pattern=='*'){star=pattern++;retry=name;continue;}
        if(star){pattern=star+1;name=++retry;continue;}
        return 0;
    }
    while(*pattern=='*')pattern++;
    return !*pattern;
}
static int ntio_utf8_to_utf16(const char *s,uint16_t out[48]) {
    uint32_t n=0;
    while(*s){
        const uint8_t *p=(const uint8_t *)s;uint32_t c=p[0],bytes;
        if(c<0x80u){bytes=1;}
        else if(c>=0xC2u&&c<=0xDFu){c&=0x1Fu;bytes=2;}
        else if(c>=0xE0u&&c<=0xEFu){c&=0x0Fu;bytes=3;}
        else if(c>=0xF0u&&c<=0xF4u){c&=7u;bytes=4;}
        else return -1;
        for(uint32_t i=1;i<bytes;i++){if((p[i]&0xC0u)!=0x80u)return -1;c=(c<<6)|(p[i]&0x3Fu);}
        if((bytes==2&&c<0x80u)||(bytes==3&&c<0x800u)||(bytes==4&&c<0x10000u)||
           c>0x10FFFFu||(c>=0xD800u&&c<=0xDFFFu))return -1;
        if(c<=0xFFFFu){if(n>=48)return -1;out[n++]=(uint16_t)c;}
        else{if(n+2>48)return -1;c-=0x10000u;out[n++]=(uint16_t)(0xD800u+(c>>10));out[n++]=(uint16_t)(0xDC00u+(c&0x3FFu));}
        s+=bytes;
    }
    return (int)n;
}
int64_t NtIoSystemService(uint64_t user_request) {
    if (!current||!user_request||!vmm_user_ok(current->cr3,user_request,sizeof(NT_IO_REQUEST),1))
        return (int64_t)(int32_t)ST_INVALID_PARAMETER;
    NT_IO_REQUEST r; memcpy(&r,(const void *)(uintptr_t)user_request,sizeof r);
    uint32_t status=ST_INVALID_PARAMETER;
    r.information=0;
    if (r.size!=sizeof r) return (int64_t)(int32_t)status;
    if (r.operation==NT_IO_CREATE_FILE||r.operation==NT_IO_OPEN_FILE) {
        r.handle=0;
        char name[256],path[96]; status=copy_name(current,&r,name);
        if (status==ST_SUCCESS) status=resolve_path(current,r.root_directory,name,path);
        if (status==ST_SUCCESS) {
            uint32_t disp=r.operation==NT_IO_OPEN_FILE?F_OPEN:r.disposition;
            status=create_path(current,path,r.desired_access,r.share_access,disp,r.options,
                               &r.handle,&r.information);
        }
    } else if (r.operation==NT_IO_READ_FILE||r.operation==NT_IO_WRITE_FILE) {
        status=transfer(current,r.handle,(void *)(uintptr_t)r.buffer,r.length,r.byte_offset,
                        r.operation==NT_IO_WRITE_FILE,1,&r.information);
    } else if (r.operation==NT_IO_QUERY_DIRECTORY) {
        nt_file_object_t *o=lookup(current,r.handle);
        if (!o) status=ST_INVALID_HANDLE;
        else if (!o->directory) status=ST_NOT_A_DIRECTORY;
        else if (r.information_class!=12u||!r.buffer||r.length<12u||r.length>65536u||
                 !vmm_user_ok(current->cr3,r.buffer,r.length,1)) status=ST_INVALID_PARAMETER;
        else {
            if (r.flags&1u) o->directory_cursor=0;
            char filter[256]={0};
            if (r.name_length) status=copy_name(current,&r,filter);
            else status=ST_SUCCESS;
            dirent_t de;int found=0;
            while(status==ST_SUCCESS){
                if(vfs_readdir(o->path,(int)o->directory_cursor,&de)){status=0x80000006u;break;}
                o->directory_cursor++;
                if(!r.name_length||ntio_wildcard_match(filter,de.name)){found=1;break;}
            }
            if(found) {
                o->directory_cursor--;
                uint16_t name16[48];int chars=ntio_utf8_to_utf16(de.name,name16);
                uint32_t need=chars<0?0u:12u+(uint32_t)chars*2u;
                if (chars<0) status=ST_NAME_INVALID;
                else if (need>r.length) status=0xC0000023u;
                else {
                    uint8_t *dst=(uint8_t *)(uintptr_t)r.buffer;
                    uint32_t next=0,index=o->directory_cursor,bytes=(uint32_t)chars*2u;
                    memcpy(dst,&next,4); memcpy(dst+4,&index,4); memcpy(dst+8,&bytes,4);
                    memcpy(dst+12,name16,bytes);
                    o->directory_cursor++; r.information=need; status=ST_SUCCESS;
                }
            }
        }
    } else if (r.operation==NT_IO_QUERY_INFORMATION) {
        nt_file_object_t *o=lookup(current,r.handle);
        dirent_t de;
        if (!o) status=ST_INVALID_HANDLE;
        else if (!r.buffer||r.length>65536u||!vmm_user_ok(current->cr3,r.buffer,r.length,1)||vfs_stat(o->path,&de)) status=ST_INVALID_PARAMETER;
        else if (r.information_class==4u&&r.length>=40u) {
            uint8_t *dst=(uint8_t *)(uintptr_t)r.buffer; memset(dst,0,40);
            uint32_t attrs=de.type==2u?0x10u:0x80u; memcpy(dst+32,&attrs,4);
            r.information=40; status=ST_SUCCESS;
        } else if (r.information_class==5u&&r.length>=24u) {
            uint8_t *dst=(uint8_t *)(uintptr_t)r.buffer; memset(dst,0,24);
            uint64_t size=de.size; uint32_t links=1; uint8_t directory=(uint8_t)(de.type==2u);
            memcpy(dst,&size,8); memcpy(dst+8,&size,8); memcpy(dst+16,&links,4); dst[21]=directory;
            r.information=24; status=ST_SUCCESS;
        } else if (r.information_class==14u&&r.length>=8u&&!o->directory&&o->fd>=0) {
            int64_t pos=vfs_seek(o->owner,o->fd,0,1);
            if(pos<0) status=ST_INVALID_PARAMETER;
            else {memcpy((void *)(uintptr_t)r.buffer,&pos,8);r.information=8;status=ST_SUCCESS;}
        } else status=0xC0000004u;
    } else if (r.operation==NT_IO_SET_INFORMATION) {
        nt_file_object_t *o=lookup(current,r.handle);
        if (!o) status=ST_INVALID_HANDLE;
        else if (r.information_class==13u&&r.length>=1u&&r.buffer&&
                 vmm_user_ok(current->cr3,r.buffer,1,0)) {
            uint8_t remove=*(const uint8_t *)(uintptr_t)r.buffer;
            if (!(o->granted_access&F_DELETE)) status=ST_ACCESS_DENIED;
            else {
                int share_okay=1;
                if(remove)for(uint32_t pi=0;pi<MAX_PROC;pi++)for(uint32_t hi=0;hi<MAX_NT_HANDLES;hi++){
                    nt_file_handle_t *entry=&procs[pi].nt_handles[hi];
                    nt_file_object_t *other=entry->used?entry->object:0;
                    if(other&&other->used&&path_equal(other->path,o->path)&&!(other->share_access&F_SHARE_DELETE))share_okay=0;
                }
                if(!share_okay)status=ST_SHARING_VIOLATION;
                else{
                    for(uint32_t i=0;i<MAX_PROC*MAX_NT_HANDLES;i++)
                        if(file_objects[i].used&&path_equal(file_objects[i].path,o->path))file_objects[i].delete_pending=remove?1u:0u;
                    status=ST_SUCCESS;
                }
            }
        } else if (o->fd>=0&&r.information_class==14u&&r.length>=8u&&r.buffer&&
                   vmm_user_ok(current->cr3,r.buffer,8,0)) {
            int64_t pos;memcpy(&pos,(const void *)(uintptr_t)r.buffer,8);
            status=vfs_seek(o->owner,o->fd,(long long)pos,0)<0?ST_INVALID_PARAMETER:ST_SUCCESS;
        } else if (o->fd>=0&&r.information_class==20u&&r.length>=8u&&r.buffer&&
                   vmm_user_ok(current->cr3,r.buffer,8,0)&&
                   (o->granted_access&(F_WRITE_DATA|G_WRITE|G_ALL))) {
            int64_t eof;memcpy(&eof,(const void *)(uintptr_t)r.buffer,8);
            if(eof<0||o->directory)status=ST_INVALID_PARAMETER;
            else status=vfs_set_eof(o->path,(uint64_t)eof)?ST_NOT_SUPPORTED:ST_SUCCESS;
        } else if (r.information_class==10u&&r.buffer&&r.length>=12u&&r.length<=65536u&&
                   vmm_user_ok(current->cr3,r.buffer,r.length,0)&&(o->granted_access&F_DELETE)) {
            uintptr_t root=0;uint32_t name_bytes=0;uint32_t root_off=sizeof(uintptr_t)==8?8u:4u;
            uint32_t len_off=root_off+(uint32_t)sizeof(uintptr_t),name_off=len_off+4u;
            if(r.length<name_off)status=ST_INVALID_PARAMETER;
            else {
                uint8_t *src=(uint8_t *)(uintptr_t)r.buffer;memcpy(&root,src+root_off,sizeof root);memcpy(&name_bytes,src+len_off,4);
                NT_IO_REQUEST nr;memset(&nr,0,sizeof nr);nr.object_name=r.buffer+name_off;nr.name_length=(uint16_t)name_bytes;nr.name_maximum_length=(uint16_t)name_bytes;
                char target_name[256],target_path[96];status=(name_bytes&1u)||name_bytes>510u||name_off+name_bytes>r.length?ST_INVALID_PARAMETER:copy_name(current,&nr,target_name);
                if(status==ST_SUCCESS)status=resolve_path(current,root,target_name,target_path);
                if(status==ST_SUCCESS&&src[0]){
                    dirent_t target_info;if(!vfs_stat(target_path,&target_info)){
                        for(uint32_t pi=0;pi<MAX_PROC&&status==ST_SUCCESS;pi++)for(uint32_t hi=0;hi<MAX_NT_HANDLES;hi++){
                            nt_file_handle_t *entry=&procs[pi].nt_handles[hi];nt_file_object_t *other=entry->used?entry->object:0;
                            if(other&&other!=o&&other->used&&path_equal(other->path,target_path)){status=ST_SHARING_VIOLATION;break;}
                        }
                    }
                }
                if(status==ST_SUCCESS&&o->delete_pending)status=ST_ACCESS_DENIED;
                if(status==ST_SUCCESS){
                    char old_path[96];memcpy(old_path,o->path,strlen(o->path)+1);
                    if(vfs_rename(old_path,target_path,src[0]?1:0))status=ST_ACCESS_DENIED;
                    else{for(uint32_t i=0;i<MAX_PROC*MAX_NT_HANDLES;i++)if(file_objects[i].used&&path_equal(file_objects[i].path,old_path))memcpy(file_objects[i].path,target_path,strlen(target_path)+1);status=ST_SUCCESS;}
                }
            }
        } else status=ST_NOT_SUPPORTED;
    } else if (r.operation==NT_IO_FLUSH) {
        status=lookup(current,r.handle)?ST_SUCCESS:ST_INVALID_HANDLE;
    } else if (r.operation==NT_IO_CLOSE) status=close_handle(current,r.handle);
    if(r.operation==NT_IO_SET_INFORMATION&&r.information_class==10u&&status!=ST_SUCCESS)DbgPrint("ntio: rename request rejected status=%08x handle=%llx buffer=%llx length=%llu\n",status,(unsigned long long)r.handle,(unsigned long long)r.buffer,(unsigned long long)r.length);
    r.status=status;
    memcpy((void *)(uintptr_t)user_request,&r,sizeof r);
    return (int64_t)(int32_t)status;
}
int NtIoRunSelfTest(void) {
    static const char payload[]="LUMEN NT I/O PHASE 1";
    char check[sizeof payload],path[96];
    uint64_t h=0,h2=0,dir=0,stale=0; uint32_t info=0,tests=0;
    const uint32_t rw=F_READ_DATA|F_WRITE_DATA;
    uint32_t s=create_path(current,"/Windows/Temp/.ntio-phase1.tmp",rw,
        F_SHARE_READ|F_SHARE_WRITE|F_SHARE_DELETE,F_CREATE,0,&h,&info);
    if (s!=ST_SUCCESS) return -1;
    tests++;
    if (transfer(current,h,(void *)payload,sizeof payload,0,1,0,&info)!=ST_SUCCESS||info!=sizeof payload) goto fail;
    tests++;
    if (transfer(current,h,check,sizeof check,0,0,0,&info)!=ST_SUCCESS||
        info!=sizeof check||memcmp(check,payload,sizeof payload)) goto fail;
    tests++;
    if (create_path(current,"/Windows/Temp/.ntio-missing.tmp",rw,0,F_OPEN,0,&h2,&info)!=ST_NAME_NOT_FOUND) goto fail;
    tests++;
    if (create_path(current,"/Windows/Temp/.ntio-phase1.tmp",rw,0,F_CREATE,0,&h2,&info)!=ST_NAME_COLLISION) goto fail;
    tests++;
    stale=h;
    if (close_handle(current,h)!=ST_SUCCESS) return -1;
    h=0; tests++;
    if (close_handle(current,stale)!=ST_INVALID_HANDLE) return -1;
    tests++;
    if (create_path(current,"/Windows/Temp/.ntio-phase1.tmp",rw,
        F_SHARE_READ|F_SHARE_WRITE,F_OPEN,0,&h,&info)!=ST_SUCCESS) goto fail;
    tests++;
    if (create_path(current,"/Windows/Temp/.ntio-phase1.tmp",F_WRITE_DATA,
        F_SHARE_READ,F_OPEN,0,&h2,&info)!=ST_SHARING_VIOLATION) goto fail;
    tests++;
    if (close_handle(current,h)!=ST_SUCCESS) return -1;
    h=0; tests++;
    if (create_path(current,"/Windows/Temp/.ntio-phase1.tmp",rw,
        F_SHARE_READ|F_SHARE_WRITE,F_OVERWRITE,0,&h,&info)!=ST_SUCCESS) goto fail;
    tests++;
    if (transfer(current,h,check,1,0,0,0,&info)!=ST_END_OF_FILE) goto fail;
    tests++;
    if (close_handle(current,h)!=ST_SUCCESS) return -1;
    h=0; tests++;
    if (create_path(current,"/Windows/Temp",F_READ_DATA,
        F_SHARE_READ|F_SHARE_WRITE|F_SHARE_DELETE,F_OPEN,F_DIRECTORY,&dir,&info)!=ST_SUCCESS) goto fail;
    tests++;
    if (resolve_path(current,dir,".ntio-relative.tmp",path)!=ST_SUCCESS) goto fail;
    if (create_path(current,path,rw,F_SHARE_READ|F_SHARE_WRITE,F_CREATE,0,&h2,&info)!=ST_SUCCESS) goto fail;
    tests++;
    if (close_handle(current,h2)!=ST_SUCCESS) return -1;
    h2=0;
    if (vfs_unlink(path)) return -1;
    if (close_handle(current,dir)!=ST_SUCCESS) return -1;
    dir=0; tests++;
    if (normalize("\\??\\C:\\Windows\\Temp\\.ntio-prefix.tmp",path)) goto fail;
    if (strcmp(path,"/Windows/Temp/.ntio-prefix.tmp")) goto fail;
    tests++;
    if (vfs_unlink("/Windows/Temp/.ntio-phase1.tmp")) return -1;
    DbgPrint("ntio: native file-object self-test PASS (%u checks)\n",tests);
    return (int)tests;
fail:
    if (h) close_handle(current,h);
    if (h2) close_handle(current,h2);
    if (dir) close_handle(current,dir);
    vfs_unlink("/Windows/Temp/.ntio-phase1.tmp");
    vfs_unlink("/Windows/Temp/.ntio-relative.tmp");
    DbgPrint("ntio: native file-object self-test FAILED after %u checks (status=%08x)\n",tests,s);
    return -1;
}
