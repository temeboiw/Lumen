/* ntoskrnl.exe - common block-device registry and checked sector I/O. */
#include "kernel.h"

#define BLK_MAX_DEVICES 16
typedef struct {
    IO_BLOCK_DEVICE_INFO info;
    IO_BLOCK_TRANSFER read_fn, write_fn;
    IO_BLOCK_FLUSH flush_fn;
    void *context;
    uint32_t used, generation;
} BLK_DEVICE;

static BLK_DEVICE g_blk[BLK_MAX_DEVICES];
static volatile uint32_t g_blk_lock;
static int g_disk_class_ready;

static void blk_lock(void) {
    while (__atomic_test_and_set(&g_blk_lock, __ATOMIC_ACQUIRE)) __asm__ volatile("pause");
}
static void blk_unlock(void) { __atomic_clear(&g_blk_lock, __ATOMIC_RELEASE); }

int IoInitializeDiskClass(void) {
    blk_lock();
    g_disk_class_ready = 1;
    blk_unlock();
    DbgPrint("disk.sys: block-device class interface ready (max %u devices)\n", BLK_MAX_DEVICES);
    return 0;
}

int IoRegisterBlockDevice(const IO_BLOCK_DEVICE_INFO *info, IO_BLOCK_TRANSFER read_fn, IO_BLOCK_TRANSFER write_fn, IO_BLOCK_FLUSH flush_fn, void *context) {
    if (!info || !read_fn || !info->SectorCount) return -1;
    if (info->SectorSize != 512 && info->SectorSize != 4096) return -1;
    if (!(info->Flags & IO_BLOCK_READ_ONLY) && !write_fn) return -1;
    blk_lock();
    if (!g_disk_class_ready) { blk_unlock(); return -1; }
    for (int i = 0; i < BLK_MAX_DEVICES; i++) {
        if (g_blk[i].used) continue;
        memset(&g_blk[i], 0, sizeof(g_blk[i]));
        g_blk[i].info = *info;
        g_blk[i].info.Name[sizeof(g_blk[i].info.Name)-1] = 0;
        g_blk[i].read_fn = read_fn;
        g_blk[i].write_fn = write_fn;
        g_blk[i].flush_fn = flush_fn;
        g_blk[i].context = context;
        g_blk[i].used = 1;
        g_blk[i].generation++;
        blk_unlock();
        DbgPrint("disk.sys: registered %s: %llu sectors x %u bytes\n", g_blk[i].info.Name, (unsigned long long)info->SectorCount, info->SectorSize);
        return i + 1;
    }
    blk_unlock();
    return -1;
}

int IoUnregisterBlockDevice(int id) {
    if (id < 1 || id > BLK_MAX_DEVICES) return -1;
    blk_lock();
    BLK_DEVICE *d = &g_blk[id - 1];
    if (!d->used) { blk_unlock(); return -1; }
    d->used = 0; d->read_fn = 0; d->write_fn = 0; d->flush_fn = 0; d->context = 0;
    blk_unlock();
    return 0;
}

int IoGetBlockDeviceInfo(int id, IO_BLOCK_DEVICE_INFO *out) {
    if (id < 1 || id > BLK_MAX_DEVICES || !out) return -1;
    blk_lock();
    BLK_DEVICE *d = &g_blk[id - 1];
    if (!d->used) { blk_unlock(); return -1; }
    *out = d->info;
    blk_unlock();
    return 0;
}

int IoReadBlocks(int id, uint64_t lba, uint32_t count, void *buffer) {
    if (id < 1 || id > BLK_MAX_DEVICES || !count || !buffer) return -1;
    IO_BLOCK_TRANSFER fn; void *ctx; uint64_t sectors;
    blk_lock();
    BLK_DEVICE *d = &g_blk[id - 1];
    if (!d->used) { blk_unlock(); return -1; }
    sectors = d->info.SectorCount; fn = d->read_fn; ctx = d->context;
    blk_unlock();
    if (!fn || lba >= sectors || (uint64_t)count > sectors - lba) return -1;
    return fn(ctx, lba, count, buffer);
}

int IoWriteBlocks(int id, uint64_t lba, uint32_t count, const void *buffer) {
    if (id < 1 || id > BLK_MAX_DEVICES || !count || !buffer) return -1;
    IO_BLOCK_TRANSFER fn; void *ctx; uint64_t sectors; uint32_t flags;
    blk_lock();
    BLK_DEVICE *d = &g_blk[id - 1];
    if (!d->used) { blk_unlock(); return -1; }
    sectors = d->info.SectorCount; flags = d->info.Flags; fn = d->write_fn; ctx = d->context;
    blk_unlock();
    if ((flags & IO_BLOCK_READ_ONLY) || !fn || lba >= sectors || (uint64_t)count > sectors - lba) return -1;
    return fn(ctx, lba, count, (void *)buffer);
}

int IoFlushBlocks(int id) {
    if (id < 1 || id > BLK_MAX_DEVICES) return -1;
    IO_BLOCK_FLUSH fn; void *ctx; uint32_t flags;
    blk_lock(); BLK_DEVICE *d = &g_blk[id - 1];
    if (!d->used) { blk_unlock(); return -1; }
    flags = d->info.Flags; fn = d->flush_fn; ctx = d->context; blk_unlock();
    if ((flags & IO_BLOCK_READ_ONLY) || !fn) return -1;
    return fn(ctx);
}
