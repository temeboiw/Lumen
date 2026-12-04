/* Imports a function kernel32.dll does not export: the loader must refuse to start this program. */
#include <stdint.h>
#define IMP __declspec(dllimport)
IMP void NoSuchFunction(void);
IMP __attribute__((noreturn)) void ExitProcess(uint32_t);
__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");
void w32main(void) { NoSuchFunction(); ExitProcess(0); }
