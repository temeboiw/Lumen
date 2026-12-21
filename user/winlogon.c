/* winlogon.exe - interactive logon/session bootstrap; starts and supervises the desktop shell. */
#include "lumen.h"
int main(void) {
    printf("\x1b[38;2;125;207;255mwinlogon.exe\x1b[0m  Interactive session starting (pid %d)\n", getpid());
    for (;;) {
        int pid = spawn("explorer.exe");
        if (pid < 0) {
            printf("\x1b[91mwinlogon: cannot start explorer.exe (%d)\x1b[0m\n", pid);
            for (;;) sleep_ms(1000);
        }
        wait_pid(pid);
        sleep_ms(250);
    }
}
