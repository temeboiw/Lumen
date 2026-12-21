#!/bin/sh
# Host-side tests (plain clang, no kernel, no QEMU).   usage: sh tests/run.sh
set -e
cd "$(dirname "$0")/.."
CC=${CC:-clang}
mkdir -p build/tests
$CC -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -DLUMEN_HOST_TEST tests/test_memory.c -o build/tests/test_memory
./build/tests/test_memory
$CC -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -DLUMEN_HOST_TEST tests/test_nvprobe.c -o build/tests/test_nvprobe
./build/tests/test_nvprobe
$CC -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -DLUMEN_HOST_TEST tests/test_shell.c -o build/tests/test_shell
./build/tests/test_shell

$CC -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -ffunction-sections -fdata-sections -Wl,--gc-sections -DLUMEN_HOST_TEST tests/test_ntfs_index.c -o build/tests/test_ntfs_index
./build/tests/test_ntfs_index
$CC -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -ffunction-sections -fdata-sections -Wl,--gc-sections -DLUMEN_HOST_TEST tests/test_ntfs_log.c -o build/tests/test_ntfs_log
./build/tests/test_ntfs_log
