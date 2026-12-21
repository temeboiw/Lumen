#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <ntfs-3g/volume.h>
#include <ntfs-3g/inode.h>
#include <ntfs-3g/dir.h>
#include <ntfs-3g/unistr.h>
#include <ntfs-3g/types.h>

static int create_one(ntfs_volume *vol,const char *path) {
    char parent[1024],name[256];size_t n=strlen(path);
    if(!n||n>=sizeof parent||path[0]!='/'){errno=EINVAL;fprintf(stderr,"ntfs-mkdir: invalid directory path '%s'\\n",path);return -1;}
    while(n>1&&path[n-1]=='/')n--;
    memcpy(parent,path,n);parent[n]=0;
    char *slash=strrchr(parent,'/');
    if(!slash||!slash[1]){errno=EINVAL;fprintf(stderr,"ntfs-mkdir: invalid final path component '%s'\\n",path);return -1;}
    if(strlen(slash+1)>=sizeof name){errno=ENAMETOOLONG;return -1;}
    strcpy(name,slash+1);*slash=0;if(!parent[0])strcpy(parent,"/");
    ntfs_inode *existing=ntfs_pathname_to_inode(vol,NULL,path);
    if(existing){ntfs_inode_close(existing);return 0;}
    ntfs_inode *dir=ntfs_pathname_to_inode(vol,NULL,parent);
    if(!dir){fprintf(stderr,"ntfs-mkdir: parent missing: %s\n",parent);return -1;}
    ntfschar *uname=NULL;int ulen=ntfs_mbstoucs(name,&uname);
    if(ulen<=0||ulen>255){if(uname)free(uname);ntfs_inode_close(dir);errno=EINVAL;fprintf(stderr,"ntfs-mkdir: UTF-16 conversion failed for '%s' (length %d)\\n",name,ulen);return -1;}
    ntfs_inode *created=ntfs_create(dir,const_cpu_to_le32(0),uname,(u8)ulen,S_IFDIR);
    free(uname);ntfs_inode_close(dir);
    if(!created){fprintf(stderr,"ntfs-mkdir: cannot create %s: %s\n",path,strerror(errno));return -1;}
    ntfs_inode_close(created);return 0;
}
static int ensure_dir(ntfs_volume *vol,const char *path) {
    char tmp[1024];size_t n=strlen(path);
    if(!n||n>=sizeof tmp||path[0]!='/'){errno=EINVAL;return -1;}
    memcpy(tmp,path,n+1);
    for(char *p=tmp+1;;p++)if(*p=='/'||!*p){char save=*p;*p=0;if(create_one(vol,tmp))return -1;*p=save;if(!save)break;}
    return 0;
}
int main(int argc,char **argv) {
    if(argc<3){fprintf(stderr,"usage: ntfs-mkdir NTFS-image /absolute/path [...]\n");return 2;}
    ntfs_volume *vol=ntfs_mount(argv[1],0);
    if(!vol){fprintf(stderr,"ntfs-mkdir: cannot open NTFS image %s: %s\n",argv[1],strerror(errno));return 1;}
    int rc=0;for(int i=2;i<argc;i++){fprintf(stderr,"ntfs-mkdir: ensuring %s\\n",argv[i]);if(ensure_dir(vol,argv[i])){fprintf(stderr,"ntfs-mkdir: failed on %s: %s (errno %d)\\n",argv[i],strerror(errno),errno);rc=1;break;}}
    if(ntfs_umount(vol,FALSE)&&!rc){fprintf(stderr,"ntfs-mkdir: unmount failed: %s (errno %d)\\n",strerror(errno),errno);rc=1;}return rc;
}
