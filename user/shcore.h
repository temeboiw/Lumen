#pragma once
/* shcore - the one LUMEN command interpreter.
 *
 * cmd.exe (console) and the Command Prompt window of explorer.exe (desktop) both run this code, so a command that works
 * in one works in the other. The core owns the parsing, the current directory, output redirection, the built-in
 * commands and program start-up. A frontend owns the input line, the display and how it waits for a started program:
 *   cmd.exe   - console output, blocks in wait_pid()
 *   explorer  - draws into its terminal window and polls the program so the desktop keeps running (see desk.c)
 */
#include "lumen.h"

#define SH_MAXLINE 200

typedef struct {
    void (*out)(const char *s, long long n);   /* text sink; may contain ANSI SGR colour sequences */
    void (*clear)(void);                       /* "cls" */
    int capture;                               /* the frontend relays a started program's output with sh_emit() */
    int desktop;                               /* running inside explorer.exe: no nested explorer / cmd */
} sh_io_t;

enum {
    SH_DONE = 0,     /* finished (output already written to the sink or redirect target) */
    SH_SPAWNED,      /* *arg = pid of a started program; the frontend waits, then calls sh_finish() */
    SH_SLEEP,        /* *arg = milliseconds the frontend should wait ("sleep N") */
    SH_EXIT          /* "exit": *arg = exit code */
};

void sh_init(const sh_io_t *io);
int  sh_exec(const char *line, int *arg);
void sh_emit(const char *s, long long n);        /* text for the current command: goes to its "> file" target if it has one */
void sh_printf(const char *fmt, ...);
void sh_finish(void);                            /* the command is over: close its redirect target */
const char *sh_cwd(void);                        /* "/Windows/System32" */
void sh_winpath(char *out, int max);             /* "C:\Windows\System32" */
