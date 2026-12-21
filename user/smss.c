/* smss.exe - materializes the NTFS Windows tree and starts winlogon. */
#include "lumen.h"

static int make_parents(char *path) {
    for (int i=1; path[i]; i++) if (path[i]=='/') {
        char save=path[i]; path[i]=0;
        if (sys_stat(path, &(dirent_t){0}) != 0 && sys_mkdir(path) != 0) { path[i]=save; return -1; }
        path[i]=save;
    }
    return 0;
}
static int copy_mapped(const char *id,const char *destination) {
    char src[64],dst[128]; int i=0,j=0;
    src[0]='/'; for (j=0;id[j]&&j<60;j++) src[j+1]=id[j]; src[j+1]=0;
    for (i=0;destination[i]&&i<126;i++) dst[i]=destination[i]=='\\' ? '/' : destination[i];
    dst[i]=0;
    if (i>=126 || make_parents(dst)) return -1;
    int in=sys_open(src,O_READ); if(in<0)return -1;
    (void)sys_unlink(dst);
    int out=sys_open(dst,O_WRITE|O_CREATE|O_TRUNC); if(out<0){sys_close(in);return -1;}
    char buf[4096]; int result=0;
    for (;;) {
        long long n=sys_read(in,buf,sizeof buf);
        if(n<0){result=-1;break;} if(!n)break;
        long long off=0;while(off<n){long long w=sys_fwrite(out,buf+off,n-off);if(w<=0){result=-1;break;}off+=w;}
        if(result)break;
    }
    sys_close(in);sys_close(out);return result;
}
static int materialize_windows(void) {
    int fd=sys_open("/LUMEN.MAP",O_READ);if(fd<0)return -1;
    char line[256];int n=0,result=0;
    for (;;) {
        char c;long long got=sys_read(fd,&c,1);
        if(got<0){result=-1;break;} if(!got){if(n){line[n]=0;char *sep=0;for(int i=0;i<n;i++)if(line[i]=='|'){sep=&line[i];break;}if(!sep){result=-1;break;}*sep++=0;if(copy_mapped(line,sep)){result=-1;break;}}break;}
        if(c=='\r')continue;
        if(c=='\n'){line[n]=0;if(n){char *sep=0;for(int i=0;i<n;i++)if(line[i]=='|'){sep=&line[i];break;}if(!sep){result=-1;break;}*sep++=0;if(copy_mapped(line,sep)){result=-1;break;}}n=0;continue;}
        if(n>=255){result=-1;break;}line[n++]=c;
    }
    sys_close(fd);return result;
}
int main(void) {
    if (materialize_windows() != 0) {
        printf("\x1b[91msmss: NTFS Windows tree materialization failed; refusing to start winlogon\x1b[0m\n");
        for (;;) sleep_ms(1000);
    }
    if (sys_stat("/Windows/Temp", &(dirent_t){0}) != 0) (void)sys_mkdir("/Windows/Temp");
    printf("\x1b[38;2;125;207;255msmss.exe\x1b[0m  Session Manager started (pid %d)\n", getpid());
    for (;;) {
        int pid=spawn("winlogon.exe");
        if(pid<0){printf("\x1b[91msmss: cannot start winlogon.exe (%d)\x1b[0m\n",pid);for(;;)sleep_ms(1000);}
        wait_pid(pid);sleep_ms(250);
    }
}
