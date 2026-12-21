/* smss.exe - Windows Session Manager entry point; the NTFS tree is created by mkdisk.sh. */
#include "lumen.h"

int main(void) {
    if (sys_stat("/Windows/System32", &(dirent_t){0}) != 0) {
        printf("\x1b[91msmss: required Windows directory is missing on C:\\Windows\\System32\x1b[0m\n");
        for (;;) sleep_ms(1000);
    }
    printf("\x1b[38;2;125;207;255msmss.exe\x1b[0m  Session Manager started (pid %d)\n", getpid());
    for (;;) {
        int pid=spawn("winlogon.exe");
        if(pid<0){printf("\x1b[91msmss: cannot start winlogon.exe (%d)\x1b[0m\n",pid);for(;;)sleep_ms(1000);}
        wait_pid(pid);
        sleep_ms(250);
    }
}
