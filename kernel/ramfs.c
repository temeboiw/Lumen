/* Writable RAM disk (up to 128 nodes, 1 MiB per file). Populated at boot from the files the boot manager
 * preloaded (config\bootfiles.txt), so the tree looks like C:\Windows\System32\... Names are case-insensitive. */
#include "kernel.h"

#define RF_MAX 320
#define RF_PAGES 2048                       /* 8 MiB per file (was 1 MiB: larger boot files were silently cut) */
typedef struct { char path[96]; int type; uint64_t size; uint64_t pages[RF_PAGES]; } rnode_t;
static rnode_t nodes[RF_MAX];

static int is_sep(char c) { return c == '/' || c == '\\'; }
static int norm(const char *in, char *out) {
    char comp[16][48]; int nc = 0; const char *p = in;
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') p += 2;   /* drive letter */
    while (*p) {
        while (is_sep(*p)) p++;
        if (!*p) break;
        char c[48]; int l = 0;
        while (*p && !is_sep(*p)) { if (l < 47) c[l++] = *p; p++; }
        c[l] = 0;
        if (!strcmp(c, ".")) continue;
        if (!strcmp(c, "..")) { if (nc) nc--; continue; }
        if (nc >= 16) return -1;
        memcpy(comp[nc++], c, (size_t)l + 1);
    }
    int o = 0;
    if (!nc) { out[0] = '/'; out[1] = 0; return 0; }
    for (int i = 0; i < nc; i++) {
        size_t l = strlen(comp[i]);
        if (o + 1 + (int)l >= 95) return -1;
        out[o++] = '/'; memcpy(out + o, comp[i], l); o += (int)l;
    }
    out[o] = 0;
    return 0;
}
static int find(const char *path) {
    for (int i = 0; i < RF_MAX; i++) if (nodes[i].type && !kstricmp(nodes[i].path, path)) return i;
    return -1;
}
static int last_slash(const char *s) { int r = -1; for (int i = 0; s[i]; i++) if (s[i] == '/') r = i; return r; }
static int parent_ok(const char *path) {
    char par[96]; int ls = last_slash(path);
    if (ls <= 0) return 1;
    memcpy(par, path, (size_t)ls); par[ls] = 0;
    int i = find(par);
    return i >= 0 && nodes[i].type == 2;
}
static int ci_ncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) {
        int x = (uint8_t)*a, y = (uint8_t)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return x - y;
        if (!x) return 0;
    }
    return 0;
}
static int is_child(const char *np, const char *dir) {
    if (!strcmp(dir, "/")) return last_slash(np) == 0;
    size_t dl = strlen(dir);
    return !ci_ncmp(np, dir, dl) && np[dl] == '/' && last_slash(np) == (int)dl;
}
static void free_pages_of(rnode_t *n) {
    for (int i = 0; i < RF_PAGES; i++) if (n->pages[i]) { pmm_free(n->pages[i]); n->pages[i] = 0; }
    n->size = 0;
}
static int new_node(const char *path, int type) {
    if (strlen(path) >= 95 || !parent_ok(path)) return -1;
    for (int i = 0; i < RF_MAX; i++) if (!nodes[i].type) {
        memset(&nodes[i], 0, sizeof nodes[i]);
        memcpy(nodes[i].path, path, strlen(path) + 1); nodes[i].type = type; return i;
    }
    return -1;
}
static uint64_t node_write(int n, uint64_t pos, const uint8_t *buf, uint64_t len) {
    rnode_t *r = &nodes[n]; uint64_t done = 0;
    while (done < len) {
        uint64_t pg = pos >> 12, off = pos & 4095, ch = 4096 - off;
        if (pg >= RF_PAGES) break;
        if (ch > len - done) ch = len - done;
        if (!r->pages[pg]) { r->pages[pg] = pmm_alloc(); if (!r->pages[pg]) break; }
        memcpy((uint8_t *)P2V(r->pages[pg]) + off, buf + done, ch);
        pos += ch; done += ch;
        if (pos > r->size) r->size = pos;
    }
    return done;
}
static uint64_t node_read(int n, uint64_t pos, uint8_t *buf, uint64_t len) {
    rnode_t *r = &nodes[n];
    if (pos >= r->size) return 0;
    if (len > r->size - pos) len = r->size - pos;
    uint64_t done = 0;
    while (done < len) {
        uint64_t pg = pos >> 12, off = pos & 4095, ch = 4096 - off;
        if (ch > len - done) ch = len - done;
        if (r->pages[pg]) memcpy(buf + done, (uint8_t *)P2V(r->pages[pg]) + off, ch); else memset(buf + done, 0, ch);
        pos += ch; done += ch;
    }
    return done;
}

/* create C:\a\b\c style directory chains */
static int mkdir_p(const char *path) {
    char tmp[96]; size_t n = strlen(path); memcpy(tmp, path, n + 1);
    for (size_t i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == 0) {
            char c = tmp[i]; tmp[i] = 0;
            if (find(tmp) < 0 && new_node(tmp, 2) < 0) return -1;
            tmp[i] = c;
        }
    }
    return 0;
}
void vfs_init_boot(const BootInfo *bi) {
    const BootFile *f = (const BootFile *)bi->files;
    static const char *dirs[] = {
        "/", "/Windows", "/Windows/System32", "/Windows/System32/drivers", "/Windows/System32/config",
        "/Windows/SysWOW64", "/Windows/WinSxS", "/Windows/Fonts", "/Windows/Temp",
        "/Program Files", "/Program Files/Common Files", "/ProgramData",
        "/Users", "/Users/Default", "/Users/Public", "/Users/Public/Desktop",
        "/Users/Public/Documents", "/Users/Public/Downloads", "/Temp"
    };
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) mkdir_p(dirs[i]);
    for (uint64_t i = 0; i < bi->file_count; i++) {
        char p[96];
        if (norm(f[i].path, p)) continue;
        char par[96]; int ls = last_slash(p);
        if (ls > 0) { memcpy(par, p, (size_t)ls); par[ls] = 0; mkdir_p(par); }
        int n = find(p);
        if (n < 0) n = new_node(p, 1);
        if (n < 0) { DbgPrint("ramfs: no room for %s (the filesystem is full)\n", p); continue; }
        uint64_t kept = node_write(n, 0, (const uint8_t *)P2V(f[i].data_phys), f[i].size);
        if (kept < f[i].size) DbgPrint("ramfs: %s was cut: kept %u of %u KiB (per-file limit)\n", p, (unsigned)(kept >> 10), (unsigned)(f[i].size >> 10));
    }
}
long long vfs_read_all(const char *path, void *buf, uint64_t max) {
    char np[96];
    if (norm(path, np)) return -1;
    uint64_t disk_size; int disk_dir;
    if (!NtfsGetFileInfo(np, &disk_size, &disk_dir)) { if (disk_dir) return -1; if (disk_size > max) return -2; return NtfsReadFile(np, 0, buf, disk_size); }
    int n = find(np);
    if (n < 0 || nodes[n].type != 1) return -1;
    if (nodes[n].size > max) return -2;
    return (long long)node_read(n, 0, (uint8_t *)buf, nodes[n].size);
}

int vfs_open(proc_t *p, const char *path, int flags) {
    char np[96];
    if (norm(path, np)) return -1;
    int fd = -1;
    for (int i = 0; i < MAX_FD; i++) if (!p->fds[i].kind) { fd = i; break; }
    if (fd < 0) return -1;
    fd_t *f = &p->fds[fd];
    uint64_t disk_size = 0; int disk_dir = 0;
    if (!NtfsGetFileInfo(np, &disk_size, &disk_dir)) {
        if (disk_dir || !(flags & (O_READ|O_WRITE))) return -1;
        if ((flags & O_TRUNC) && (flags & O_WRITE)) { if (vfs_set_eof(np, 0)) return -1; disk_size = 0; }
        memset(f, 0, sizeof *f); f->kind = 2; f->size = disk_size; f->flags = flags; f->pos = (flags & O_APPEND) ? disk_size : 0; memcpy(f->path, np, strlen(np) + 1); return fd;
    }
    int n = find(np);
    if (n < 0 && (flags & O_CREATE) && (flags & O_WRITE)) {
        char parent[96];int ls=last_slash(np);if(ls<0)return -1;size_t pn=ls?((size_t)ls):1;memcpy(parent,np,pn);parent[pn]=0;
        uint64_t parent_size=0;int parent_dir=0;
        if(NtfsIsMounted()&&!NtfsGetFileInfo(parent,&parent_size,&parent_dir)&&parent_dir){
            if(NtfsCreatePath(np,0)||NtfsGetFileInfo(np,&disk_size,&disk_dir)||disk_dir)return -1;
            memset(f,0,sizeof *f);f->kind=2;f->size=disk_size;f->flags=flags;f->pos=(flags&O_APPEND)?disk_size:0;memcpy(f->path,np,strlen(np)+1);return fd;
        }
    }
    if (n >= 0) {
        if (nodes[n].type == 2) return -1;
        if ((flags & O_TRUNC) && (flags & O_WRITE)) free_pages_of(&nodes[n]);
    } else {
        if (!((flags & O_CREATE) && (flags & O_WRITE))) return -1;
        n = new_node(np, 1);
        if (n < 0) return -1;
    }
    f->kind = 1; f->node = n; f->pos = (flags & O_APPEND) ? nodes[n].size : 0; f->flags = flags;
    return fd;
}
int vfs_close(proc_t *p, int fd) {
    if (fd < 0 || fd >= MAX_FD || !p->fds[fd].kind) return -1;
    memset(&p->fds[fd], 0, sizeof(fd_t)); return 0;
}
long long vfs_read(proc_t *p, int fd, void *buf, uint64_t n) {
    if (fd < 0 || fd >= MAX_FD || !p->fds[fd].kind || !(p->fds[fd].flags & O_READ)) return -1;
    fd_t *f = &p->fds[fd];
    if (f->kind == 2) { long long got = NtfsReadFile(f->path, f->pos, buf, n); if (got > 0) f->pos += (uint64_t)got; return got; }
    uint64_t got = node_read(f->node, f->pos, (uint8_t *)buf, n);
    f->pos += got; return (long long)got;
}
long long vfs_write(proc_t *p, int fd, const void *buf, uint64_t n) {
    if (fd < 0 || fd >= MAX_FD || (p->fds[fd].kind != 1 && p->fds[fd].kind != 2) || !(p->fds[fd].flags & O_WRITE) || (!buf && n)) return -1;
    fd_t *f = &p->fds[fd];
    if (f->kind == 2) { if (f->flags & O_APPEND) f->pos = f->size; long long wrote = NtfsWriteFile(f->path, f->pos, buf, n); if (wrote > 0) { f->pos += (uint64_t)wrote; if (f->pos > f->size) f->size = f->pos; } return wrote; }
    if (f->flags & O_APPEND) f->pos = nodes[f->node].size;
    uint64_t done = node_write(f->node, f->pos, (const uint8_t *)buf, n);
    f->pos += done;
    return done || !n ? (long long)done : -1;
}
long long vfs_seek(proc_t *p, int fd, long long off, int whence) {
    if (fd < 0 || fd >= MAX_FD || (p->fds[fd].kind != 1 && p->fds[fd].kind != 2) || whence < 0 || whence > 2) return -1;
    fd_t *f = &p->fds[fd];
    uint64_t endsize = f->kind == 2 ? f->size : nodes[f->node].size;
    long long base = whence == 0 ? 0 : whence == 1 ? (long long)f->pos : (long long)endsize;
    long long np = base + off;
    if (off > (1LL << 40) || off < -(1LL << 40) || np < 0 || np > (1LL << 40)) return -1;      /* no negative positions; sane upper bound */
    f->pos = (uint64_t)np;
    return np;
}
int vfs_unlink(const char *path) {
    char np[96];uint64_t disk_size=0;int disk_dir=0;
    if (norm(path, np) || !strcmp(np, "/")) return -1;
    if(!NtfsGetFileInfo(np,&disk_size,&disk_dir))return NtfsDeletePath(np);
    int n = find(np);
    if (n < 0) return -1;
    if (nodes[n].type == 2)
        for (int i = 0; i < RF_MAX; i++) if (nodes[i].type && is_child(nodes[i].path, np)) return -1;
    free_pages_of(&nodes[n]); nodes[n].type = 0;
    return 0;
}
int vfs_rename(const char *old_path,const char *new_path,int replace) {
    char oldp[96],newp[96];uint64_t ds=0;int dd=0;
    if(norm(old_path,oldp)||norm(new_path,newp)||!strcmp(oldp,"/")||!strcmp(newp,"/"))return -1;
    if(!kstricmp(oldp,newp))return 0;
    dirent_t src,dst;if(vfs_stat(oldp,&src))return -1;
    int source_disk=NtfsGetFileInfo(oldp,&ds,&dd)==0;
    int exists=vfs_stat(newp,&dst)==0;if(exists&&src.type!=dst.type)return -1;if(exists&&!replace)return -1;
    if(source_disk){
        if(NtfsRenamePath(oldp,newp,replace))return -1;
        for(uint32_t pi=0;pi<MAX_PROC;pi++)for(uint32_t fi=0;fi<MAX_FD;fi++){fd_t*f=&procs[pi].fds[fi];if(f->kind==2&&!kstricmp(f->path,oldp))memcpy(f->path,newp,strlen(newp)+1);}
        return 0;
    }
    if(exists&&vfs_unlink(newp))return -1;
    int n=find(oldp);if(n<0)return -1;
    if(!parent_ok(newp))return -1;
    if(src.type==2&&strlen(newp)>strlen(oldp)&&!ci_ncmp(newp,oldp,strlen(oldp))&&newp[strlen(oldp)]=='/')return -1;
    size_t oldlen=strlen(oldp),newlen=strlen(newp);
    if(src.type==2){for(int i=0;i<RF_MAX;i++)if(nodes[i].type&&(!ci_ncmp(nodes[i].path,oldp,oldlen))&&(nodes[i].path[oldlen]=='/'||nodes[i].path[oldlen]==0)){size_t tail=strlen(nodes[i].path+oldlen);if(newlen+tail>=sizeof nodes[i].path)return -1;}}
    if(src.type==2){for(int i=0;i<RF_MAX;i++)if(nodes[i].type&&(!ci_ncmp(nodes[i].path,oldp,oldlen))&&(nodes[i].path[oldlen]=='/'||nodes[i].path[oldlen]==0)){char tmp[96];memcpy(tmp,newp,newlen);memcpy(tmp+newlen,nodes[i].path+oldlen,strlen(nodes[i].path+oldlen)+1);memcpy(nodes[i].path,tmp,strlen(tmp)+1);}}
    else{if(newlen>=sizeof nodes[n].path)return -1;memcpy(nodes[n].path,newp,newlen+1);}
    return 0;
}
int vfs_mkdir(const char *path) {
    char np[96];
    if (norm(path, np) || !strcmp(np, "/") || find(np) >= 0) return -1;
    uint64_t size=0;int isdir=0;if(!NtfsGetFileInfo(np,&size,&isdir))return -1;
    char parent[96];int ls=last_slash(np);if(ls<0)return -1;size_t pn=ls?((size_t)ls):1;memcpy(parent,np,pn);parent[pn]=0;
    if(NtfsIsMounted()&&!NtfsGetFileInfo(parent,&size,&isdir)&&isdir)return NtfsCreatePath(np,1);
    return new_node(np, 2) < 0 ? -1 : 0;
}
int vfs_set_eof(const char *path,uint64_t size) {
    char np[96];if(norm(path,np))return -1;
    uint64_t disk_size=0;int disk_dir=0;int disk=!NtfsGetFileInfo(np,&disk_size,&disk_dir);
    if(disk){if(disk_dir||NtfsSetEndOfFile(np,size))return -1;for(uint32_t pi=0;pi<MAX_PROC;pi++)for(uint32_t fi=0;fi<MAX_FD;fi++){fd_t*f=&procs[pi].fds[fi];if(f->kind==2&&!kstricmp(f->path,np))f->size=size;}return 0;}
    int n=find(np);if(n<0||nodes[n].type!=1||size>(uint64_t)RF_PAGES*4096)return -1;
    rnode_t*r=&nodes[n];if(size<r->size){uint64_t first=(size+4095)/4096;for(uint64_t i=first;i<RF_PAGES;i++)if(r->pages[i]){pmm_free(r->pages[i]);r->pages[i]=0;}}
    if(size<r->size&&(size&4095)&&r->pages[size>>12])memset((uint8_t*)P2V(r->pages[size>>12])+(size&4095),0,4096-(size&4095));
    r->size=size;for(uint32_t pi=0;pi<MAX_PROC;pi++)for(uint32_t fi=0;fi<MAX_FD;fi++){fd_t*f=&procs[pi].fds[fi];if(f->kind==1&&f->node==n)f->size=size;}return 0;
}
static void fill(dirent_t *o, const char *name, uint64_t size, uint32_t type) {
    size_t l = strlen(name); if (l > 47) l = 47;
    memset(o, 0, sizeof *o); memcpy(o->name, name, l); o->size = size; o->type = type;
}
int vfs_readdir(const char *path, int idx, dirent_t *out) {
    char np[96];if(norm(path,np)||idx<0||!out)return -1;
    int d=find(np),disk_count=0;
    int disk_directory=NtfsGetDirectoryCount(np,&disk_count)==0;
    if(strcmp(np,"/")){
        if(d>=0&&nodes[d].type!=2)return -1;
        if(!disk_directory){
            uint64_t z;int isdir;
            if(NtfsGetFileInfo(np,&z,&isdir)){if(d<0||nodes[d].type!=2)return -1;}
            else if(!isdir)return -1;
        }
    }
    if(disk_directory){
        if(idx<disk_count)return NtfsReadDirectory(np,idx,out);
        idx-=disk_count;
    }
    for(int i=0;i<RF_MAX;i++){
        if(!nodes[i].type||!is_child(nodes[i].path,np))continue;
        if(disk_directory){uint64_t disk_size;int disk_dir;if(!NtfsGetFileInfo(nodes[i].path,&disk_size,&disk_dir))continue;}
        if(idx--==0){fill(out,nodes[i].path+last_slash(nodes[i].path)+1,nodes[i].size,(uint32_t)nodes[i].type);return 0;}
    }
    return -1;
}
int vfs_stat(const char *path, dirent_t *out) {
    char np[96];
    if (norm(path, np)) return -1;
    if (!strcmp(np, "/")) { fill(out, "/", 0, 2); return 0; }
    uint64_t size; int dir;
    if (!NtfsGetFileInfo(np, &size, &dir)) { fill(out, np + last_slash(np) + 1, size, dir ? 2u : 1u); return 0; }
    int n = find(np);
    if (n < 0) return -1;
    fill(out, nodes[n].path + last_slash(nodes[n].path) + 1, nodes[n].size, (uint32_t)nodes[n].type);
    return 0;
}
