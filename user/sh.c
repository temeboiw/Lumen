#include "lumen.h"

#define MAXLINE 90
#define HIST 16
static char hist[HIST][MAXLINE + 1];
static int hist_n;
static char filebuf[4096];
static char cwd[96] = "/Windows/System32";

static void winpath(char *out, int max) {      /* /Windows/System32 -> C:\\Windows\\System32 */
    int o = 0; out[o++] = 'C'; out[o++] = ':';
    if (!strcmp(cwd, "/")) out[o++] = '\\';
    else for (const char *p = cwd; *p && o < max - 1; p++) out[o++] = *p == '/' ? '\\' : *p;
    out[o] = 0;
}
static void prompt(void) {
    char wp[100]; winpath(wp, sizeof wp);
    printf("\x1b[38;2;224;175;104m%s\x1b[0m\x1b[38;2;158;206;106m>\x1b[0m ", wp);
}
static void redraw(const char *buf, int len, int pos) {
    printf("\r"); prompt(); write(buf, len); printf("\x1b[K");
    if (len - pos > 0) printf("\x1b[%dD", len - pos);
}
static void abspath(const char *arg, char *out) {
    char tmp[200];
    if (arg[0] == '/') snprintf(tmp, sizeof tmp, "%s", arg);
    else snprintf(tmp, sizeof tmp, "%s/%s", cwd, arg);
    if (path_norm(tmp, out)) snprintf(out, 96, "/");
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
        else if (k >= 32 && k < 127 && len < MAXLINE) {
            memmove(buf + pos + 1, buf + pos, len - pos + 1); buf[pos++] = (char)k; len++; buf[len] = 0;
            if (pos == len) { char c = (char)k; write(&c, 1); } else redraw(buf, len, pos);
        }
    }
    buf[len] = 0;
}

static void cmd_help(void) {
    printf("\x1b[1;38;2;187;154;247mBuilt-in commands\x1b[0m  (classic names work too: dir type copy del md cls tasklist)\n"
           "  ls [dir]  cd <dir>  pwd  mkdir <dir>  touch <f>  rm <f|dir>  cp <a> <b>\n"
           "  cat <file>   echo <text> [> file | >> file]   clear   ps   mem\n"
           "  uptime  date  time  ver  reboot  shutdown  whoami  hostname  where\n"
           "  NT: dir type copy xcopy move del erase ren mkdir md rmdir rd cls tasklist taskkill\n"
           "  Unix: ls cat cp mv rm touch pwd head tail wc uname free top which sleep true false\n"
           "  Network stubs: ipconfig ping tracert pathping nslookup netstat route arp curl wget\n"
           "    ftp tftp telnet ssh scp net netsh bitsadmin getmac whois (not implemented)\n"
           "\x1b[1;38;2;187;154;247mPrograms\x1b[0m  (green .exe files in C:\\Windows\\System32)\n"
           "  explorer (desktop, needs a PS/2 mouse)  systeminfo  hello [crash|priv]  plasma  stars\n"
           "Everything lives on a RAM disk for now and vanishes on reboot.\n");
}
static int kstr_ieq(const char *a, const char *b) {
    for (;; a++, b++) { int x = *a, y = *b; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return 1; if (!x) return 0; }
}
static void cmd_ls(const char *arg) {
    char p[96]; abspath(*arg ? arg : ".", p);
    dirent_t d; int n = 0;
    for (int i = 0; sys_readdir(p, i, &d) == 0; i++, n++) {
        size_t nl = strlen(d.name); const char *ext = nl > 4 ? d.name + nl - 4 : "";
        if (d.type == 2) printf("  \x1b[1;38;2;122;162;247m%-22s\x1b[0m <DIR>\n", d.name);
        else printf("  %s%-22s\x1b[0m %8llu bytes\n",
                    !kstr_ieq(ext, ".exe") ? "\x1b[1;38;2;158;206;106m" : (!kstr_ieq(ext, ".dll") || !kstr_ieq(ext, ".sys") ? "\x1b[38;2;224;175;104m" : "\x1b[37m"), d.name, d.size);
    }
    if (!n) { dirent_t s; if (sys_stat(p, &s) || s.type != 2) printf("\x1b[91mls: %s: not a directory\x1b[0m\n", p); }
}

static void cmd_dir(const char *arg) {
    char p[96], wp[100]; abspath(*arg ? arg : ".", p);
    int o=0; wp[o++]='C'; wp[o++]=':';
    for (const char *q=p; *q && o<98; q++) wp[o++]=*q=='/'?'\\\\':*q;
    wp[o]=0;
    printf(" Directory of %s\\n\\n",wp);
    dirent_t d; unsigned long long files=0,bytes=0; unsigned dirs=0;
    for (int i=0; sys_readdir(p,i,&d)==0; i++) {
        if (d.type==2) { printf("%-22s <DIR>\\n",d.name); dirs++; }
        else { printf("%-22s %10llu bytes\\n",d.name,d.size); files++; bytes+=d.size; }
    }
    printf(" %llu File(s)  %llu bytes\\n %u Dir(s)\\n",files,bytes,dirs);
}
static void cmd_cat(const char *f) {
    if (!*f) { printf("usage: cat <file>\n"); return; }
    char p[96]; abspath(f, p);
    int fd = sys_open(p, O_READ);
    if (fd < 0) { printf("\x1b[91mcat: %s: cannot open\x1b[0m\n", f); return; }
    long long n, last = '\n';
    while ((n = sys_read(fd, filebuf, sizeof filebuf)) > 0) { out_write(filebuf, n); last = filebuf[n - 1]; }
    if (last != '\n') printf("\n");
    sys_close(fd);
}
static void cmd_cp(const char *args) {
    char a[96], b[96], *sp = (char *)args; while (*sp && *sp != ' ') sp++;
    if (!*sp) { printf("usage: cp <src> <dst>\n"); return; }
    char tmp[96]; size_t l = (size_t)(sp - args); if (l > 95) l = 95; memcpy(tmp, args, l); tmp[l] = 0;
    while (*sp == ' ') sp++;
    abspath(tmp, a); abspath(sp, b);
    int in = sys_open(a, O_READ); if (in < 0) { printf("\x1b[91mcp: cannot read %s\x1b[0m\n", a); return; }
    int out = sys_open(b, O_WRITE | O_CREATE | O_TRUNC); if (out < 0) { printf("\x1b[91mcp: cannot write %s\x1b[0m\n", b); sys_close(in); return; }
    long long n; while ((n = sys_read(in, filebuf, sizeof filebuf)) > 0) sys_fwrite(out, filebuf, n);
    sys_close(in); sys_close(out);
}

static void cmd_network_stub(const char *cmd) {
    printf("%s: network support is not implemented in this build; this command is a stub.\n", cmd);
}
static int is_network_command(const char *cmd) {
    static const char *names[] = {"ipconfig","ping","tracert","traceroute","pathping","nslookup","netstat","route","arp","curl","wget","ftp","tftp","telnet","ssh","scp","sftp","net","netsh","bitsadmin","getmac","whois","winhttp","certutil","ftp.exe","telnet.exe","dig","host","nc","ncat","socat","ifconfig","iwconfig","iw","nmcli","resolvectl","mtr","tcpdump","wireshark","aria2c","rsync","rclone","http","https","wget2"};
    for (unsigned i=0;i<sizeof names/sizeof names[0];i++) if (!kstr_ieq(cmd,names[i])) return 1;
    return 0;
}
static void cmd_ps(void) {
    psinfo_t p; static const char *st[] = { "free", "run ", "wait", "zomb" };
    printf("\x1b[1m  PID  PPID  STATE  CPU(ticks)  NAME\x1b[0m\n");
    for (int i = 0; ps_get(i, &p) == 0; i++)
        printf("  %3d  %4d  %s   %9lu  %s\n", p.pid, p.parent, st[p.state & 3], p.cpu_ticks, p.name);
}
static void cmd_mem(void) {
    sysinfo_t s; sysinfo(&s);
    unsigned long long tot = s.mem_total_kb, fr = s.mem_free_kb, used = tot - fr;
    printf("  total %lu MiB   used %lu MiB   free %lu MiB\n  [", tot / 1024, used / 1024, fr / 1024);
    int bar = (int)(used * 40 / (tot ? tot : 1));
    for (int i = 0; i < 40; i++) printf(i < bar ? "\x1b[38;2;125;207;255m#" : "\x1b[90m-");
    printf("\x1b[0m]\n");
}

/* run a builtin; returns 1 if it was one */
static int builtin(const char *cmd_in, char *rest) {
    char p[96];
    static const char *al[][2] = { {"type","cat"}, {"copy","cp"}, {"xcopy","cp"}, {"move","mv"}, {"more","cat"}, {"del","rm"}, {"erase","rm"}, {"md","mkdir"}, {"rmdir","rm"}, {"rd","rm"}, {"tasklist","ps"}, {"chdir","cd"}, {"cls","clear"}, {"which","where"}, {"free","mem"}, {"uname","ver"} };
    const char *cmd = cmd_in;
    for (unsigned i = 0; i < sizeof al / sizeof *al; i++) if (!kstr_ieq(cmd_in, al[i][0])) cmd = al[i][1];

    if (is_network_command(cmd)) { cmd_network_stub(cmd); return 1; }
    if (!kstr_ieq(cmd,"taskkill") || !kstr_ieq(cmd,"ren") || !kstr_ieq(cmd,"attrib") ||
        !kstr_ieq(cmd,"chkdsk") || !kstr_ieq(cmd,"sfc") || !kstr_ieq(cmd,"diskpart") ||
        !kstr_ieq(cmd,"format") || !kstr_ieq(cmd,"label") || !kstr_ieq(cmd,"assoc") ||
        !kstr_ieq(cmd,"ftype") || !kstr_ieq(cmd,"findstr") || !kstr_ieq(cmd,"fc") ||
        !kstr_ieq(cmd,"comp") || !kstr_ieq(cmd,"sort") || !kstr_ieq(cmd,"tree") ||
        !kstr_ieq(cmd,"sleep")) { printf("%s: command is not implemented yet.\n",cmd); return 1; }
    if (!strcmp(cmd, "help")) cmd_help();
    else if (!strcmp(cmd, "clear")) clear_screen();
    else if (!strcmp(cmd, "where")) {
        if (!*rest) printf("usage: where <program>\n");
        else {
            char q[96]; dirent_t d;
            snprintf(q,sizeof q,"/Windows/System32/%s",rest);
            if (!sys_stat(q,&d) && d.type==1) printf("C:\\Windows\\System32\\%s\n",rest);
            else { size_t n=strlen(q); if(n+4<sizeof q){memcpy(q+n,".exe",5); if(!sys_stat(q,&d)&&d.type==1) printf("C:\\Windows\\System32\\%s.exe\n",rest); else printf("INFO: Could not find files for the given pattern(s).\n");} }
        }
    }
    else if (!strcmp(cmd, "whoami")) printf("LUMEN\\SYSTEM\n");
    else if (!strcmp(cmd, "hostname")) printf("LUMEN\n");
    else if (!strcmp(cmd, "top")) cmd_ps();
    else if (!strcmp(cmd, "true")) { }
    else if (!strcmp(cmd, "false")) printf("false\n");
    else if (!strcmp(cmd, "dir")) cmd_dir(rest);\n    else if (!strcmp(cmd, "ls")) cmd_ls(rest);
    else if (!strcmp(cmd, "cat")) cmd_cat(rest);

    else if (!strcmp(cmd, "cp")) cmd_cp(rest);
    else if (!strcmp(cmd, "mv")) {
        char src[96], *sp=rest; while(*sp && *sp!=' ') sp++;
        if (!*sp) printf("usage: mv <src> <dst>\n");
        else {
            size_t n=(size_t)(sp-rest); if(n>95)n=95; memcpy(src,rest,n); src[n]=0;
            while(*sp==' ')sp++; abspath(src,p); char dp[96]; abspath(sp,dp);
            int in=sys_open(p,O_READ),out=sys_open(dp,O_WRITE|O_CREATE|O_TRUNC);
            if(in<0||out<0) printf("mv: cannot move %s\n",src);
            else { long long z; while((z=sys_read(in,filebuf,sizeof filebuf))>0) sys_fwrite(out,filebuf,z); sys_close(in);sys_close(out);sys_unlink(p); }
            if(in>=0&&out<0)sys_close(in);
        }
    }
    else if (!strcmp(cmd, "echo")) printf("%s\n", rest);
    else if (!strcmp(cmd, "ps")) cmd_ps();
    else if (!strcmp(cmd, "mem")) cmd_mem();
    else if (!strcmp(cmd, "pwd")) { char wp[100]; winpath(wp, sizeof wp); printf("%s\n", wp); }
    else if (!strcmp(cmd, "ver")) { sysinfo_t si; sysinfo(&si); printf("\n[%s]\n", si.kernel); }
    else if (!strcmp(cmd, "uptime")) { unsigned long long t = ticks_ms() / 1000; printf("up %lum %lus\n", t / 60, t % 60); }
    else if (!strcmp(cmd, "date")) { rtc_t t; get_time(&t); printf("%04u-%02u-%02u %02u:%02u:%02u\n", t.year, t.month, t.day, t.hour, t.min, t.sec); }
    else if (!strcmp(cmd, "cd")) {
        abspath(*rest ? rest : "/", p);
        dirent_t d;
        if (sys_stat(p, &d) || d.type != 2) printf("\x1b[91mcd: %s: not a directory\x1b[0m\n", rest);
        else memcpy(cwd, p, strlen(p) + 1);
    }
    else if (!strcmp(cmd, "mkdir")) { abspath(rest, p); if (!*rest || sys_mkdir(p)) printf("\x1b[91mmkdir: failed\x1b[0m\n"); }
    else if (!strcmp(cmd, "touch")) {
        abspath(rest, p); int fd = *rest ? sys_open(p, O_WRITE | O_CREATE) : -1;
        if (fd < 0) printf("\x1b[91mtouch: failed\x1b[0m\n"); else sys_close(fd);
    }
    else if (!strcmp(cmd, "rm")) { abspath(rest, p); if (!*rest || sys_unlink(p)) printf("\x1b[91mrm: failed (missing, read-only or non-empty dir)\x1b[0m\n"); }
    else return 0;
    return 1;
}

int main(void) {
    char line[MAXLINE + 2];
    int fd = sys_open("C:\\readme.txt", O_READ);
    if (fd >= 0) { long long n; while ((n = sys_read(fd, filebuf, sizeof filebuf)) > 0) write(filebuf, n); sys_close(fd); }
    printf("\n");
    for (;;) {
        prompt();
        read_line(line);
        char *s = line; while (*s == ' ') s++;
        if (!*s) continue;
        if (hist_n == 0 || strcmp(hist[(hist_n - 1) % HIST], s)) { memcpy(hist[hist_n % HIST], s, strlen(s) + 1); hist_n++; }

        /* output redirection: > file / >> file */
        char *redir = 0; int append = 0;
        for (char *q = s; *q; q++) if (*q == '>') { redir = q; if (q[1] == '>') { append = 1; } break; }
        char target[96] = "";
        if (redir) {
            char *t = redir + 1 + append; while (*t == ' ') t++;
            abspath(t, target);
            *redir = 0;
            for (char *e = redir - 1; e >= s && *e == ' '; e--) *e = 0;
        }
        char *arg = s; while (*arg && *arg != ' ') arg++;
        char *rest = arg; while (*rest == ' ') rest++;
        char cmd[32]; size_t cl = (size_t)(arg - s); if (cl > 31) cl = 31;
        memcpy(cmd, s, cl); cmd[cl] = 0;
        for (size_t ci=0; cmd[ci]; ci++) if (cmd[ci]>='A' && cmd[ci]<='Z') cmd[ci]=(char)(cmd[ci]+32);

        if (!kstr_ieq(cmd, "clear") && !kstr_ieq(cmd, "cls")) { clear_screen(); continue; }
        if (!kstr_ieq(cmd, "desk")) { memcpy(cmd, "explorer", 9); }
        if (!kstr_ieq(cmd, "sysinfo")) { memcpy(cmd, "systeminfo", 11); }
        if (!strcmp(cmd, "reboot")) reboot();
        if (!strcmp(cmd, "shutdown") || !strcmp(cmd, "poweroff")) shutdown();

        int rfd = -1;
        if (redir) {
            rfd = sys_open(target, O_WRITE | O_CREATE | (append ? O_APPEND : O_TRUNC));
            if (rfd < 0) { printf("\x1b[91mcannot open %s for writing\x1b[0m\n", target); continue; }
            set_stdout(rfd);
        }
        int handled = builtin(cmd, rest);
        if (rfd >= 0) { set_stdout(-1); sys_close(rfd); }
        if (handled) continue;

        char full[96]; snprintf(full, sizeof full, "%s%s%s", cmd, *rest ? " " : "", rest);
        int pid = spawn(full);
        if (pid < 0) printf("\x1b[91m%s: %s\x1b[0m\n", cmd, pid == -1 ? "command not found" : "cannot execute");
        else {
            int code = wait_pid(pid);
            if (code) printf("\x1b[90m[exit %d]\x1b[0m\n", code);
        }
    }
}
