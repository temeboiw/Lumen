/* smss.exe - Session Manager: launch the interactive desktop and restart it if it exits. */
#include "lumen.h"

int main(void) {
    printf("\x1b[38;2;125;207;255msmss.exe\x1b[0m  Session Manager started (pid %d)\n", getpid());
    for (;;) {
        int pid = spawn("explorer.exe");
        if (pid < 0) {
            printf("\x1b[91msmss: cannot start explorer.exe (%d)\x1b[0m\n", pid);
            for (;;) sleep_ms(1000);
        }
        wait_pid(pid);
        sleep_ms(250);
    }
}
