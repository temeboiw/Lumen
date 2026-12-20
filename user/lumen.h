#pragma once
/* LUMEN OS userland runtime */
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "../include/abi.h"

long long lumen_syscall(long long n, long long a, long long b, long long c);
void exit(int code) __attribute__((noreturn));
long long write(const void *buf, long long len);
int  readkey(void);              /* blocking */
int  pollkey(void);              /* -1 if none */
void sleep_ms(unsigned ms);
unsigned long long ticks_ms(void);
int  spawn(const char *cmdline);
int  wait_pid(int pid);
int  getpid(void);
int  fs_list(int idx, char *name48, uint64_t *size);
long long fs_read(const char *name, void *buf, long long max);
uint32_t *fb_open(fbinfo_t *fi); /* maps the framebuffer, takes over the screen */
int  sysinfo(sysinfo_t *si);
void clear_screen(void);
int  ps_get(int idx, psinfo_t *p);
void reboot(void) __attribute__((noreturn));
void shutdown(void) __attribute__((noreturn));
int  get_time(rtc_t *t);
int  pci_info(int idx, pci_info_t *p);   /* returns device count, -1 past the end */
int  gfx_info(int idx, gfxinfo_t *g);    /* returns adapter count, -1 past the end */
int  gfx_present(const gfxpresent_t *p); /* 0 = presented through the display port, -1 = unavailable */
int  gfx_mode(gfxmode_t *m);             /* GFXMODE_ENUM / _SET / _RESTORE; 0 = ok, -1 = failed */
long long concap(int op, void *buf, long long n);   /* CONCAP_*: collect the output of this process's children (see abi.h) */
int  kill_pid(int pid, int code);        /* terminate another process; 0 = ok, -1 = refused / no such process */

int  sys_open(const char *path, int flags);
long long sys_read(int fd, void *buf, long long n);
long long sys_fwrite(int fd, const void *buf, long long n);
int  sys_close(int fd);
int  sys_unlink(const char *path);
int  sys_mkdir(const char *path);
int  sys_readdir(const char *path, int idx, dirent_t *d);
int  sys_stat(const char *path, dirent_t *d);
int  sys_ntfs_index_test(void);
int  mouse_get(mouse_t *m);
void *sbrk(long long n);
void *malloc(size_t n);
void *calloc(size_t n, size_t sz);
void *realloc(void *p, size_t n);
void free(void *p);
long long out_write(const void *buf, long long len);   /* console, or the redirected fd */
void set_stdout(int fd);                     /* -1 = console */
int  path_norm(const char *in, char *out);
int  printf(const char *fmt, ...);
int  snprintf(char *buf, size_t n, const char *fmt, ...);
int  vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
void puts_(const char *s);

void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
void *memmove(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
int atoi(const char *);

static inline uint32_t fb_rgb(const fbinfo_t *f, int r, int g, int b) {
    return f->format == 1 ? (uint32_t)((r << 16) | (g << 8) | b) : (uint32_t)((b << 16) | (g << 8) | r);
}