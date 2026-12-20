/* shcore.c - the LUMEN command interpreter shared by cmd.exe and the desktop's Command Prompt. See shcore.h. */
#include "shcore.h"

#define C_RST  "\x1b[0m"
#define C_ERR  "\x1b[91m"
#define C_DIM  "\x1b[90m"
#define C_HEAD "\x1b[1;38;2;187;154;247m"
#define C_DIR  "\x1b[1;38;2;122;162;247m"
#define C_EXE  "\x1b[1;38;2;158;206;106m"
#define C_LIB  "\x1b[38;2;224;175;104m"

static sh_io_t io;
static char cwd[96] = "/Windows/System32";
static int rfd = -1;                 /* open "> file" target of the running command, or -1 */
static char filebuf[4096];

/* ---------- small helpers ---------- */
static int ieq(const char *a, const char *b) {            /* 1 = equal, ignoring ASCII case */
    for (;; a++, b++) {
        int x = (uint8_t)*a, y = (uint8_t)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
}
static int has_ext(const char *name, const char *ext) {
    size_t n = strlen(name), e = strlen(ext);
    return n >= e && ieq(name + n - e, ext);
}
static int is_number(const char *s) { if (!*s) return 0; for (; *s; s++) if (*s < '0' || *s > '9') return 0; return 1; }
static void copy_str(char *dst, size_t max, const char *src) {
    size_t n = strlen(src); if (n >= max) n = max - 1;
    memcpy(dst, src, n); dst[n] = 0;
}

const char *sh_cwd(void) { return cwd; }
void sh_winpath(char *out, int max) {                      /* /Windows/System32 -> C:\Windows\System32 */
    int o = 0; out[o++] = 'C'; out[o++] = ':';
    if (!strcmp(cwd, "/")) out[o++] = '\\';
    else for (const char *p = cwd; *p && o < max - 1; p++) out[o++] = *p == '/' ? '\\' : *p;
    out[o] = 0;
}
static void abspath(const char *arg, char *out) {
    char clean[160],tmp[200];size_t n=0;
    while(*arg==' '||*arg=='\t')arg++;
    if(*arg=='"'){
        arg++;
        while(*arg&&*arg!='"'&&n+1<sizeof clean)clean[n++]=*arg++;
    }else{
        while(*arg&&n+1<sizeof clean)clean[n++]=*arg++;
        while(n&&(clean[n-1]==' '||clean[n-1]=='\t'))n--;
    }
    clean[n]=0;
    if(clean[0]=='/'||clean[0]=='\\')snprintf(tmp,sizeof tmp,"%s",clean);
    else if(n>=2&&clean[1]==':')snprintf(tmp,sizeof tmp,"%s",clean);
    else snprintf(tmp,sizeof tmp,"%s/%s",cwd,clean);
    if(path_norm(tmp,out))snprintf(out,96,"/");
}
static int next_word(const char **cursor,char *out,size_t cap){
    const char*p=*cursor;while(*p==' '||*p=='\t')p++;
    if(!*p){*cursor=p;return 0;}
    size_t n=0;int quoted=0;
    if(*p=='"'){quoted=1;p++;}
    while(*p){
        if(quoted){if(*p=='"'){p++;break;}}
        else if(*p==' '||*p=='\t')break;
        if(n+1<cap)out[n++]=*p;
        p++;
    }
    out[n]=0;while(*p==' '||*p=='\t')p++;*cursor=p;return 1;
}

/* ---------- output ---------- */
void sh_emit(const char *s, long long n) {
    if (n <= 0) return;
    if (rfd >= 0) sys_fwrite(rfd, s, n);
    else if (io.out) io.out(s, n);
}
void sh_printf(const char *fmt, ...) {
    char b[1024]; va_list ap; va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (n >= (int)sizeof b) n = (int)sizeof b - 1;
    sh_emit(b, n);
}
void sh_finish(void) { if (rfd >= 0) { sys_close(rfd); rfd = -1; } }
void sh_init(const sh_io_t *i) { io = *i; rfd = -1; }

/* ---------- built-in commands ---------- */
static void cmd_help(void) {
    sh_printf(C_HEAD "Built-in commands" C_RST "  (classic Windows and Unix names both work)\n"
        "  dir|ls [dir]   cd|chdir <dir>   pwd   mkdir|md <dir>   rmdir|rd|rm|del <x>\n"
        "  type|cat <file>   copy|xcopy|cp <src> <dst>   move|mv|ren <src> <dst>\n"
        "  touch <file>   stat <file>   echo <text> [> file | >> file]   cls|clear\n"
        "  ps|tasklist|top   mem|free   taskkill <pid|name>   sleep <seconds>\n"
        "  where|which <program>   ver|uname   uptime   date|time   whoami   hostname\n"
        "  reboot   shutdown   exit\n"
        "  Network commands (ipconfig ping curl ssh ...) are not implemented yet.\n"
        C_HEAD "Programs" C_RST "  type a name or path; lookup uses the current directory then System32\n"
        "  explorer  systeminfo  hello [crash|priv]  plasma  stars  lspci  dxdiag  w32*.exe\n");
    if(io.desktop)sh_printf(C_HEAD "This window" C_RST "  Ctrl+C stops programs   Up/Down history   Ctrl+L clear\n"
        "  Home/End/Left/Right/Del edit the line\n");
    sh_printf("C: is persistent NTFS. Existing-file writes are limited; persistent create, truncate, delete and mkdir are not implemented yet.\n");
}

static void cmd_ls(const char *arg) {
    char p[96]; abspath(*arg ? arg : ".", p);
    dirent_t d; int n = 0;
    for (int i = 0; sys_readdir(p, i, &d) == 0; i++, n++) {
        if (d.type == 2) sh_printf("  " C_DIR "%-22s" C_RST " <DIR>\n", d.name);
        else sh_printf("  %s%-22s" C_RST " %8llu bytes\n",
                       has_ext(d.name, ".exe") ? C_EXE : (has_ext(d.name, ".dll") || has_ext(d.name, ".sys") ? C_LIB : "\x1b[37m"),
                       d.name, d.size);
    }
    if (!n) { dirent_t s; if (sys_stat(p, &s) || s.type != 2) sh_printf(C_ERR "ls: %s: not a directory" C_RST "\n", p); }
}
static void cmd_dir(const char *arg) {
    char p[96], wp[100]; abspath(*arg ? arg : ".", p);
    int o = 0; wp[o++] = 'C'; wp[o++] = ':';
    for (const char *q = p; *q && o < 98; q++) wp[o++] = *q == '/' ? '\\' : *q;
    wp[o] = 0;
    sh_printf(" Directory of %s\n\n", wp);
    dirent_t d; unsigned long long files = 0, bytes = 0; unsigned dirs = 0;
    for (int i = 0; sys_readdir(p, i, &d) == 0; i++) {
        if (d.type == 2) { sh_printf("%-22s <DIR>\n", d.name); dirs++; }
        else { sh_printf("%-22s %10llu bytes\n", d.name, d.size); files++; bytes += d.size; }
    }
    sh_printf(" %llu File(s)  %llu bytes\n %u Dir(s)\n", files, bytes, dirs);
}
static void cmd_cat(const char *f) {
    if (!*f) { sh_printf("usage: cat <file>\n"); return; }
    char p[96]; abspath(f, p);
    int fd = sys_open(p, O_READ);
    if (fd < 0) { sh_printf(C_ERR "cat: %s: cannot open" C_RST "\n", f); return; }
    long long n, last = '\n';
    while ((n = sys_read(fd, filebuf, sizeof filebuf)) > 0) { sh_emit(filebuf, n); last = filebuf[n - 1]; }
    if (last != '\n') sh_printf("\n");
    sys_close(fd);
}
static int split_two(const char *args,char *a,char *b){
    const char*p=args;char wa[160],wb[160];
    if(!next_word(&p,wa,sizeof wa)||!next_word(&p,wb,sizeof wb))return 0;
    abspath(wa,a);abspath(wb,b);return 1;
}
static void cmd_cp(const char *args) {
    char a[96], b[96];
    if (!split_two(args, a, b)) { sh_printf("usage: cp <src> <dst>\n"); return; }
    int in = sys_open(a, O_READ); if (in < 0) { sh_printf(C_ERR "cp: cannot read %s" C_RST "\n", a); return; }
    int out = sys_open(b, O_WRITE | O_CREATE | O_TRUNC); if (out < 0) { sh_printf(C_ERR "cp: cannot create or truncate %s (NTFS create/truncate is not implemented)" C_RST "\n", b); sys_close(in); return; }
    long long n; while ((n = sys_read(in, filebuf, sizeof filebuf)) > 0) sys_fwrite(out, filebuf, n);
    sys_close(in); sys_close(out);
}
static void cmd_mv(const char *args) {
    char a[96], b[96];
    if (!split_two(args, a, b)) { sh_printf("usage: mv <src> <dst>\n"); return; }
    int in = sys_open(a, O_READ), out = in < 0 ? -1 : sys_open(b, O_WRITE | O_CREATE | O_TRUNC);
    if (in < 0 || out < 0) { sh_printf(C_ERR "mv: cannot move %s" C_RST "\n", a); if (in >= 0) sys_close(in); return; }
    long long z; while ((z = sys_read(in, filebuf, sizeof filebuf)) > 0) sys_fwrite(out, filebuf, z);
    sys_close(in); sys_close(out);
    if(sys_unlink(a))sh_printf(C_ERR "move: destination copied, but source deletion is not supported for this file" C_RST "\n");
}
static void cmd_ps(void) {
    psinfo_t p; static const char *st[] = { "free", "run ", "wait", "zomb" };
    sh_printf("\x1b[1m  PID  PPID  STATE  CPU(ticks)  NAME" C_RST "\n");
    for (int i = 0; ps_get(i, &p) == 0; i++)
        sh_printf("  %3d  %4d  %s   %9lu  %s\n", p.pid, p.parent, st[p.state & 3], p.cpu_ticks, p.name);
}
static void cmd_stat(const char*arg){
    if(!*arg){sh_printf("usage: stat <path>\n");return;}
    char p[96];dirent_t d;abspath(arg,p);
    if(sys_stat(p,&d)){sh_printf(C_ERR "stat: %s: not found\n" C_RST,arg);return;}
    char wp[100];int o=0;wp[o++]='C';wp[o++]=':';
    for(const char*q=p;*q&&o<98;q++)wp[o++]=*q=='/'?'\\':*q;wp[o]=0;
    sh_printf("  %s\n  Type: %s\n  Size: %llu bytes\n",wp,d.type==2?"Directory":"File",(unsigned long long)d.size);
}
static void cmd_mem(void) {
    sysinfo_t s; sysinfo(&s);
    unsigned long long tot = s.mem_total_kb, fr = s.mem_free_kb, used = tot - fr;
    sh_printf("  total %lu MiB   used %lu MiB   free %lu MiB\n  [", tot / 1024, used / 1024, fr / 1024);
    int bar = (int)(used * 40 / (tot ? tot : 1));
    for (int i = 0; i < 40; i++) sh_printf(i < bar ? "\x1b[38;2;125;207;255m#" : "\x1b[90m-");
    sh_printf(C_RST "]\n");
}
static void cmd_where(const char *prog) {
    if (!*prog) { sh_printf("usage: where <program>\n"); return; }
    char q[96]; dirent_t d;
    snprintf(q, sizeof q, "/Windows/System32/%s", prog);
    if (!sys_stat(q, &d) && d.type != 2) { sh_printf("C:\\Windows\\System32\\%s\n", prog); return; }
    size_t n = strlen(q);
    if (n + 4 < sizeof q) {
        memcpy(q + n, ".exe", 5);
        if (!sys_stat(q, &d) && d.type != 2) { sh_printf("C:\\Windows\\System32\\%s.exe\n", prog); return; }
    }
    sh_printf("INFO: Could not find files for the given pattern(s).\n");
}

/* taskkill <pid> | /pid <pid> | /im <name> | <name>   (/f and /t are accepted and ignored) */
static void cmd_taskkill(const char *args) {
    char buf[SH_MAXLINE + 2]; copy_str(buf, sizeof buf, args);
    int pid = -1; const char *image = 0;
    char *tok[8]; int nt = 0;
    for (char *p = buf; *p && nt < 8;) {
        while (*p == ' ') p++;
        if (!*p) break;
        tok[nt++] = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = 0;
    }
    for (int i = 0; i < nt; i++) {
        if (ieq(tok[i], "/f") || ieq(tok[i], "/t")) continue;
        if (ieq(tok[i], "/pid") && i + 1 < nt && is_number(tok[i + 1])) { pid = atoi(tok[++i]); continue; }
        if (ieq(tok[i], "/im") && i + 1 < nt) { image = tok[++i]; continue; }
        if (is_number(tok[i])) pid = atoi(tok[i]); else image = tok[i];
    }
    if (pid < 0 && !image) { sh_printf("usage: taskkill <pid | name> [/f]\n"); return; }
    if (pid >= 0) {
        if (kill_pid(pid, 1) == 0) sh_printf("SUCCESS: Sent termination signal to the process with PID %d.\n", pid);
        else sh_printf(C_ERR "ERROR: the process with PID %d was not found or cannot be terminated." C_RST "\n", pid);
        return;
    }
    char want[40], want_exe[48];
    copy_str(want, sizeof want, image);
    snprintf(want_exe, sizeof want_exe, "%s.exe", want);
    int me = getpid(), killed = 0;
    psinfo_t p;
    for (int i = 0; ps_get(i, &p) == 0; i++) {
        if (p.pid == me || !(ieq(p.name, want) || ieq(p.name, want_exe))) continue;
        if (kill_pid(p.pid, 1) == 0) { sh_printf("SUCCESS: Sent termination signal to %s (PID %d).\n", p.name, p.pid); killed++; }
    }
    if (!killed) sh_printf(C_ERR "ERROR: the process \"%s\" was not found or cannot be terminated." C_RST "\n", want);
}

static const char *const network_cmds[] = {
    "ipconfig", "ping", "tracert", "traceroute", "pathping", "nslookup", "netstat", "route", "arp", "curl", "wget", "ftp",
    "tftp", "telnet", "ssh", "scp", "sftp", "net", "netsh", "bitsadmin", "getmac", "whois", "winhttp", "certutil",
    "ftp.exe", "telnet.exe", "dig", "host", "nc", "ncat", "socat", "ifconfig", "iwconfig", "iw", "nmcli", "resolvectl",
    "mtr", "tcpdump", "wireshark", "aria2c", "rsync", "rclone", "http", "https", "wget2" };
static const char *const unimplemented_cmds[] = {
    "attrib", "chkdsk", "sfc", "diskpart", "format", "label", "assoc", "ftype", "findstr", "fc", "comp", "sort", "tree" };
static int in_list(const char *cmd, const char *const *list, unsigned n) {
    for (unsigned i = 0; i < n; i++) if (ieq(cmd, list[i])) return 1;
    return 0;
}

enum { B_NO = 0, B_YES, B_SLEEP };
/* run a built-in command; B_NO if cmd_in is not one */
static int builtin(const char *cmd_in, const char *rest, int *ms) {
    char p[96];
    static const char *const al[][2] = { {"type","cat"}, {"copy","cp"}, {"xcopy","cp"}, {"move","mv"}, {"ren","mv"}, {"rename","mv"},
        {"more","cat"}, {"del","rm"}, {"erase","rm"}, {"rmdir","rm"}, {"rd","rm"}, {"md","mkdir"}, {"tasklist","ps"},
        {"chdir","cd"}, {"which","where"}, {"free","mem"}, {"uname","ver"}, {"time","date"} };
    const char *cmd = cmd_in;
    for (unsigned i = 0; i < sizeof al / sizeof *al; i++) if (!strcmp(cmd_in, al[i][0])) cmd = al[i][1];

    if (in_list(cmd, network_cmds, sizeof network_cmds / sizeof *network_cmds)) {
        sh_printf("%s: network support is not implemented in this build; this command is a stub.\n", cmd);
        return B_YES;
    }
    if (in_list(cmd, unimplemented_cmds, sizeof unimplemented_cmds / sizeof *unimplemented_cmds)) {
        sh_printf("%s: command is not implemented yet.\n", cmd);
        return B_YES;
    }
    if (!strcmp(cmd, "help")) cmd_help();
    else if (!strcmp(cmd, "where")) cmd_where(rest);
    else if (!strcmp(cmd, "whoami")) sh_printf("LUMEN\\SYSTEM\n");
    else if (!strcmp(cmd, "hostname")) sh_printf("LUMEN\n");
    else if (!strcmp(cmd, "top")) cmd_ps();
    else if (!strcmp(cmd, "true")) { }
    else if (!strcmp(cmd, "false")) sh_printf("false\n");
    else if (!strcmp(cmd, "dir")) cmd_dir(rest);
    else if (!strcmp(cmd, "ls")) cmd_ls(rest);
    else if (!strcmp(cmd, "cat")) cmd_cat(rest);
    else if (!strcmp(cmd, "cp")) cmd_cp(rest);
    else if (!strcmp(cmd, "mv")) cmd_mv(rest);
    else if (!strcmp(cmd, "echo")) sh_printf("%s\n", rest);
    else if (!strcmp(cmd, "ps")) cmd_ps();
    else if (!strcmp(cmd, "stat")) cmd_stat(rest);
    else if (!strcmp(cmd, "mem")) cmd_mem();
    else if (!strcmp(cmd, "taskkill")) cmd_taskkill(rest);
    else if (!strcmp(cmd, "pwd")) { char wp[100]; sh_winpath(wp, sizeof wp); sh_printf("%s\n", wp); }
    else if (!strcmp(cmd, "ver")) { sysinfo_t si; sysinfo(&si); sh_printf("\n[%s]\n", si.kernel); }
    else if (!strcmp(cmd, "uptime")) { unsigned long long t = ticks_ms() / 1000; sh_printf("up %lum %lus\n", t / 60, t % 60); }
    else if (!strcmp(cmd, "date")) { rtc_t t; get_time(&t); sh_printf("%04u-%02u-%02u %02u:%02u:%02u\n", t.year, t.month, t.day, t.hour, t.min, t.sec); }
    else if (!strcmp(cmd, "sleep")) {
        if (!is_number(rest)) { sh_printf("usage: sleep <seconds>\n"); return B_YES; }
        int s = atoi(rest); if (s > 3600) s = 3600;
        *ms = s * 1000; return B_SLEEP;
    }
    else if (!strcmp(cmd, "cd")) {
        abspath(*rest ? rest : "/", p);
        dirent_t d;
        if (sys_stat(p, &d) || d.type != 2) sh_printf(C_ERR "cd: %s: not a directory" C_RST "\n", rest);
        else memcpy(cwd, p, strlen(p) + 1);
    }
    else if (!strcmp(cmd, "mkdir")) { abspath(rest, p); if (!*rest || sys_mkdir(p)) sh_printf(C_ERR "mkdir: failed (NTFS directory creation is not implemented)" C_RST "\n"); }
    else if (!strcmp(cmd, "touch")) {
        abspath(rest, p); int fd = *rest ? sys_open(p, O_WRITE | O_CREATE) : -1;
        if (fd < 0) sh_printf(C_ERR "touch: failed (NTFS file creation is not implemented)" C_RST "\n"); else sys_close(fd);
    }
    else if (!strcmp(cmd, "rm")) { abspath(rest, p); if (!*rest || sys_unlink(p)) sh_printf(C_ERR "rm: failed (NTFS deletion is not implemented)" C_RST "\n"); }
    else return B_NO;
    return B_YES;
}

/* ---------- starting programs ---------- */
/* A name that exists in the current directory (or as a relative/absolute path) wins, as in cmd.exe; anything else is
 * left to the kernel, which tries the name as given, with ".exe", then in C:\Windows\System32. */
static int resolve_program(const char *name, char *out) {
    char p[96]; dirent_t d;
    abspath(name, p);
    if (!sys_stat(p, &d) && d.type != 2) { copy_str(out, 96, p); return 1; }
    size_t n = strlen(p);
    if (n + 4 < sizeof p) {
        memcpy(p + n, ".exe", 5);
        if (!sys_stat(p, &d) && d.type != 2) { copy_str(out, 96, p); return 1; }
    }
    return 0;
}
static const char *spawn_error(int code) {
    switch (code) {
    case -1: return "command not found";
    case -2: return "not a valid executable image";
    case -3: return "too many running processes";
    case -4: return "out of memory";
    case -6: return "an x86 (SysWOW64) image or one of its DLL imports could not be loaded";
    default: return "cannot execute";
    }
}

int sh_exec(const char *line, int *arg) {
    char s[SH_MAXLINE + 2];
    copy_str(s, sizeof s, line);
    char *p = s; while (*p == ' ') p++;
    if (!*p) return SH_DONE;
    sh_finish();
    int dummy; if (!arg) arg = &dummy;
    *arg = 0;

    /* output redirection: > file / >> file */
    char *redir=0;int append=0,quoted=0;char target[96]="";
    for(char*q=p;*q;q++){if(*q=='"')quoted=!quoted;else if(*q=='>'&&!quoted){redir=q;append=q[1]=='>';break;}}
    if (redir) {
        char *t = redir + 1 + append; while (*t == ' ') t++;
        size_t tl = strlen(t); while (tl && t[tl - 1] == ' ') t[--tl] = 0;
        *redir = 0;
        for (char *e = redir; e > p && e[-1] == ' '; e--) e[-1] = 0;
        if (!*t) { sh_printf(C_ERR "The syntax of the command is incorrect." C_RST "\n"); return SH_DONE; }
        abspath(t, target);
        if (!*p) return SH_DONE;
    }

    char name[96];const char*q=p;size_t cl=0;int command_quoted=0;
    if(*q=='"'){command_quoted=1;q++;}
    while(*q&&(command_quoted?*q!='"':*q!=' '&&*q!='\t')){if(cl+1<sizeof name)name[cl++]=*q;q++;}
    name[cl]=0;if(command_quoted&&*q=='"')q++;
    char *arg_s=(char*)q;while(*arg_s==' '||*arg_s=='\t')arg_s++;
    char *rest=arg_s;
    char cmd[96]; for (size_t i = 0; i <= cl; i++) cmd[i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
    if (cmd[0] == 'c' && cmd[1] == 'd' && (cmd[2] == '.' || cmd[2] == '\\' || cmd[2] == '/')) {   /* cd.. and cd\ */
        copy_str(cmd, sizeof cmd, "cd"); rest = p + 2;
    }

    if (!strcmp(cmd, "c:")) return SH_DONE;
    if (!strcmp(cmd, "clear") || !strcmp(cmd, "cls")) { if (io.clear) io.clear(); return SH_DONE; }
    if (!strcmp(cmd, "desk")) { copy_str(cmd, sizeof cmd, "explorer"); copy_str(name, sizeof name, "explorer"); }
    if (!strcmp(cmd, "sysinfo")) { copy_str(cmd, sizeof cmd, "systeminfo"); copy_str(name, sizeof name, "systeminfo"); }
    if (!strcmp(cmd, "exit") || !strcmp(cmd, "quit")) { *arg = atoi(rest); return SH_EXIT; }
    if (!strcmp(cmd, "reboot")) reboot();
    if (!strcmp(cmd, "shutdown") || !strcmp(cmd, "poweroff")) shutdown();
    if (io.desktop && (!strcmp(cmd, "explorer") || !strcmp(cmd, "explorer.exe"))) {
        sh_printf("The desktop is already running.\n"); return SH_DONE;
    }
    if (io.desktop && (!strcmp(cmd, "cmd") || !strcmp(cmd, "cmd.exe"))) {
        sh_printf("This window already is the Command Prompt.\n"); return SH_DONE;
    }

    if (redir) {
        rfd = sys_open(target, O_WRITE | O_CREATE | (append ? O_APPEND : O_TRUNC));
        if (rfd < 0) { rfd = -1; sh_printf(C_ERR "cannot open %s for writing" C_RST "\n", target); return SH_DONE; }
    }
    int ms = 0, h = builtin(cmd, rest, &ms);
    if (h == B_SLEEP) { sh_finish(); *arg = ms; return SH_SLEEP; }
    if (h == B_YES) { sh_finish(); return SH_DONE; }

    if (rfd >= 0 && !io.capture) sh_finish();                 /* a console frontend cannot route a program's output into the file */
    char path[96];const char*prog=resolve_program(name,path)?path:name;
    int has_space=0;for(const char*q=prog;*q;q++)if(*q==' '){has_space=1;break;}
    char full[256];
    if(has_space){
        if(*rest)snprintf(full,sizeof full,"\"%s\" %s",prog,rest);
        else snprintf(full,sizeof full,"\"%s\"",prog);
    }else{
        if(*rest)snprintf(full,sizeof full,"%s %s",prog,rest);
        else snprintf(full,sizeof full,"%s",prog);
    }
    int pid = spawn(full);
    if (pid < 0) {
        sh_printf(C_ERR "%s: %s" C_RST "\n", name, spawn_error(pid));
        sh_finish();
        return SH_DONE;
    }
    *arg = pid;
    return SH_SPAWNED;
}