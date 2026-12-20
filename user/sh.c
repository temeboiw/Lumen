/* cmd.exe - console Command Prompt. The interpreter itself is shcore.c (shared with the desktop's Command Prompt);
 * this file only does the line editing, the prompt and waiting for programs on the console. */
#include "shcore.h"

#define HIST 16
static char hist[HIST][SH_MAXLINE + 1];
static int hist_n;
static char filebuf[4096];

static void prompt(void) {
    char wp[100]; sh_winpath(wp, sizeof wp);
    printf("\x1b[38;2;224;175;104m%s\x1b[0m\x1b[38;2;158;206;106m>\x1b[0m ", wp);
}
static void redraw(const char *buf, int len, int pos) {
    printf("\r"); prompt(); write(buf, len); printf("\x1b[K");
    if (len - pos > 0) printf("\x1b[%dD", len - pos);
}

static void read_line(char *buf) {
    int len = 0, pos = 0, h = hist_n;
    buf[0] = 0;
    for (;;) {
        int k = readkey();
        if (k == '\n') { printf("\n"); break; }
        if (k == 3) { printf("^C\n"); len = 0; buf[0] = 0; break; }
        if (k == 12) { clear_screen(); redraw(buf, len, pos); continue; }
        if (k == '\b') { if (pos > 0) { memmove(buf + pos - 1, buf + pos, len - pos); pos--; len--; redraw(buf, len, pos); } }
        else if (k == KEY_DEL) { if (pos < len) { memmove(buf + pos, buf + pos + 1, len - pos - 1); len--; redraw(buf, len, pos); } }
        else if (k == KEY_LEFT) { if (pos > 0) { pos--; printf("\x1b[D"); } }
        else if (k == KEY_RIGHT) { if (pos < len) { pos++; printf("\x1b[C"); } }
        else if (k == KEY_HOME) { pos = 0; redraw(buf, len, pos); }
        else if (k == KEY_END) { pos = len; redraw(buf, len, pos); }
        else if (k == KEY_UP || k == KEY_DOWN) {
            int nh = h + (k == KEY_UP ? -1 : 1);
            if (nh < 0 || nh > hist_n || (hist_n - nh) > HIST) continue;
            h = nh;
            if (h == hist_n) { len = 0; buf[0] = 0; }
            else { len = (int)strlen(hist[h % HIST]); memcpy(buf, hist[h % HIST], len + 1); }
            pos = len; redraw(buf, len, pos);
        }
        else if (k >= 32 && k < 127 && len < SH_MAXLINE) {
            memmove(buf + pos + 1, buf + pos, len - pos + 1); buf[pos++] = (char)k; len++; buf[len] = 0;
            if (pos == len) { char c = (char)k; write(&c, 1); } else redraw(buf, len, pos);
        }
    }
    buf[len] = 0;
}

static void con_out(const char *s, long long n) { write(s, n); }
static void con_clear(void) { clear_screen(); }

/* Keep the console responsive while a child runs; Ctrl+C terminates that child. */
static int wait_console_child(int pid){
    int interrupted=0;
    for(;;){
        int found=0,zombie=0;psinfo_t p;
        for(int i=0;ps_get(i,&p)==0;i++)if(p.pid==pid){found=1;if(p.state==3)zombie=1;break;}
        if(!found||zombie)return wait_pid(pid);
        int key=pollkey();
        if(key==3&&!interrupted){printf("^C\\n");kill_pid(pid,1);interrupted=1;}
        sleep_ms(10);
    }
}

int main(void) {
    char line[SH_MAXLINE + 2];
    static const sh_io_t io = { con_out, con_clear, 0, 0 };
    sh_init(&io);
    int fd = sys_open("C:\\readme.txt", O_READ);
    if (fd >= 0) { long long n; while ((n = sys_read(fd, filebuf, sizeof filebuf)) > 0) write(filebuf, n); sys_close(fd); }
    printf("\n");
    for (;;) {
        prompt();
        read_line(line);
        char *s = line; while (*s == ' ') s++;
        if (!*s) continue;
        if (hist_n == 0 || strcmp(hist[(hist_n - 1) % HIST], s)) { memcpy(hist[hist_n % HIST], s, strlen(s) + 1); hist_n++; }

        int arg = 0;
        switch (sh_exec(s, &arg)) {
        case SH_SPAWNED: {
            int code = wait_console_child(arg);
            sh_finish();
            if (code) printf("\x1b[90m[exit %d]\x1b[0m\n", code);
            break; }
        case SH_SLEEP: sh_finish(); sleep_ms((unsigned)arg); break;
        case SH_EXIT: exit(arg);
        default: break;
        }
    }
}