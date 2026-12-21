/* winlogon.exe - owns the interactive sign-in transition and desktop session. */
#include "lumen.h"
int main(void) {
    for (;;) {
        int key = readkey();
        if (key == 10 || key == 13) break;
    }
    clear_screen();
    for (;;) {
        int pid = spawn("explorer.exe");
        if (pid < 0) { sleep_ms(1000); continue; }
        wait_pid(pid);
        sleep_ms(250);
    }
}
