/* ntfstest.exe - in-OS storage/VFS regression test. Safe writes restore the
 * exact byte read from disk; directory mutation checks are explicitly scoped
 * to the RAMFS API until NTFS create/unlink is exposed to user mode. */
#include "lumen.h"

static unsigned checks, failures, skipped;
static void check(int ok,const char *name){checks++;printf("%s: %s\n",ok?"PASS":"FAIL",name);if(!ok)failures++;}
static void skip(const char *name){skipped++;printf("SKIP: %s\n",name);}

int main(int argc,char **argv){
    (void)argc;(void)argv;
    puts_("Lumen NTFS / storage test suite\n");
    dirent_t entry;
    int count=0,files=0,dirs=0;
    for(int i=0;i<4096;i++){
        if(sys_readdir("/",i,&entry))break;
        count++;
        if(entry.type==1)files++;
        else if(entry.type==2)dirs++;
    }
    check(count>0,"root directory enumeration returns entries");
    printf("INFO: root entries=%d files=%d directories=%d\n",count,files,dirs);

    /* Find an existing regular file, read one byte, then write that same byte
       back at offset zero. This exercises the persistent NTFS write path
       without changing file contents. */
    int disk_read=0,disk_write=0;
    char chosen[96]={0};
    for(int i=0;i<4096;i++){
        if(sys_readdir("/",i,&entry))break;
        if(entry.type!=1||!entry.name[0])continue;
        if(snprintf(chosen,sizeof chosen,"/%s",entry.name)>=(int)sizeof chosen)continue;
        int fd=sys_open(chosen,O_READ);
        if(fd<0)continue;
        unsigned char byte=0;
        long long n=sys_read(fd,&byte,1);
        sys_close(fd);
        if(n!=1)continue;
        disk_read=1;
        fd=sys_open(chosen,O_WRITE);
        if(fd>=0){long long w=sys_fwrite(fd,&byte,1);sys_close(fd);if(w==1)disk_write=1;}
        if(disk_read)break;
    }
    check(disk_read,"read a byte from an existing persistent file");
    if(disk_read)printf("INFO: safe write fixture=%s\n",chosen);
    else skip("no readable regular file found on mounted NTFS volume");
    if(disk_read)check(disk_write,"write the unchanged byte back to the same NTFS file");
    else skip("persistent write requires a readable NTFS fixture");

    /* These operations currently target the in-memory VFS overlay, not NTFS.
       Keep the distinction visible so a PASS is never misreported as an
       on-disk index mutation test. */
    const char *probe="/.ntfstest-vfs-probe";
    int mk=sys_mkdir(probe)==0;
    check(mk,"create temporary VFS directory (RAMFS overlay)");
    if(mk)check(sys_unlink(probe)==0,"remove temporary VFS directory (RAMFS overlay)");
    else skip("RAMFS unlink probe depends on successful directory creation");

    check(sys_ntfs_index_test()==0,"NTFS $I30 insertion/deletion, B-tree split, reload, and cleanup");
    skip("NTFS persistent create/delete: not exposed by the current VFS API");

    printf("RESULT: checks=%u failures=%u skipped=%u\n",checks,failures,skipped);
    puts_(failures?"NTFSTEST FAIL\n":"NTFSTEST PASS (see SKIP lines)\n");
    return failures?1:0;
}
