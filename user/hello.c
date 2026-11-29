#include "lumen.h"

int main(int argc, char **argv) {
    printf("\x1b[38;2;125;207;255mhello from ring 3!\x1b[0m  pid=%d  argc=%d\n", getpid(), argc);
    for (int i = 0; i < argc; i++) printf("  argv[%d] = \"%s\"\n", i, argv[i]);
    if (argc > 1 && !strcmp(argv[1], "crash")) {
        printf("\x1b[91mwriting to kernel memory from user mode...\x1b[0m\n");
        *(volatile uint64_t *)0xFFFF800000100000ULL = 1;
        printf("(not reached)\n");
    }
    if (argc > 1 && !strcmp(argv[1], "priv")) {
        printf("\x1b[91mexecuting a privileged instruction (cli)...\x1b[0m\n");
        __asm__ volatile("cli");
        printf("(not reached)\n");
    }
    return 0;
}
