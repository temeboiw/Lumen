/* smss.exe - Session Manager starts winlogon and keeps the interactive session alive. */
#include "lumen.h"
int main(void) {
    /* Create the system-wide Windows temporary directory on the mounted C: volume. */
    if (sys_stat("/Windows", &(dirent_t){0}) != 0) (void)sys_mkdir("/Windows");
    if (sys_stat("/Windows/Temp", &(dirent_t){0}) != 0) (void)sys_mkdir("/Windows/Temp");
    printf("\x1b[38;2;125;207;255msmss.exe\x1b[0m  Session Manager started (pid %d)\n", getpid());
    for (;;) {
        int pid = spawn("winlogon.exe");
        if (pid < 0) {
            printf("\x1b[91msmss: cannot start winlogon.exe (%d)\x1b[0m\n", pid);
            for (;;) sleep_ms(1000);
        }
        wait_pid(pid);
        sleep_ms(250);
    }
}
