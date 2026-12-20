/* disk.sys - Lumen disk-class driver. Controller miniports register through ntoskrnl's block I/O API. */
#include "../include/ntddk.h"

int DriverEntry(void) {
    int status = IoInitializeDiskClass();
    if (status) DbgPrint("disk.sys: failed to initialize block-device class (%d)\n", status);
    else DbgPrint("disk.sys: disk class initialized; awaiting storage miniports\n");
    return status;
}
