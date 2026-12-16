#!/bin/sh
# Host-side tests (plain clang, no kernel, no QEMU).   usage: sh tests/run.sh
set -e
cd "$(dirname "$0")/.."
CC=${CC:-clang}
mkdir -p build/tests
$CC -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -DLUMEN_HOST_TEST tests/test_nvprobe.c -o build/tests/test_nvprobe
./build/tests/test_nvprobe
$CC -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -DLUMEN_HOST_TEST tests/test_shell.c -o build/tests/test_shell
./build/tests/test_shell
