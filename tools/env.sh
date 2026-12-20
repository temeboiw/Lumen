# tools/env.sh - toolchain discovery + sanity checks, sourced by build scripts.
# Written for plain Linux AND proot / proot-distro / Termux: no root, no mounts, no loop devices needed.
# Override any tool from the environment, e.g.:  CLANG=clang-18 LLD_LINK=lld-link-18 sh build.sh

: "${B:=build}"

die() { echo "build: error: $*" >&2; exit 1; }

# Parallel build steps: ( body ) & pjob $!   ...   pwait.  JOBS=n overrides the core count.
JOBS="${JOBS:-$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}"
PIDS=""; NPIDS=0
pwait() { _bad=0; for _p in $PIDS; do wait "$_p" || _bad=1; done; PIDS=""; NPIDS=0; [ "$_bad" = 0 ] || die "a parallel build step failed (see the errors above)"; }
pjob() { PIDS="$PIDS $1"; NPIDS=$((NPIDS + 1)); if [ "$NPIDS" -ge "$JOBS" ]; then pwait; fi; }

pkg_hint() {
    if command -v apt-get >/dev/null 2>&1; then echo "apt-get install -y clang lld mtools dosfstools ntfs-3g gdisk python3"
    elif command -v apk >/dev/null 2>&1; then echo "apk add clang lld mtools dosfstools ntfs-3g gptfdisk python3"
    elif command -v pacman >/dev/null 2>&1; then echo "pacman -S --needed clang lld mtools dosfstools ntfs-3g gptfdisk python"
    elif command -v dnf >/dev/null 2>&1; then echo "dnf install -y clang lld mtools dosfstools ntfs-3g gdisk python3"
    else echo "install clang, lld, mtools, dosfstools, ntfs-3g, gdisk and python3 with your package manager"; fi
}

# find_llvm NAME: plain name, then NAME-<version>, then /usr/lib/llvm-<version>/bin/NAME (Debian) and llvm<version> (Alpine)
find_llvm() {
    command -v "$1" 2>/dev/null && return 0
    for v in 25 24 23 22 21 20 19 18 17 16 15 14 13 12 11 10; do
        command -v "$1-$v" 2>/dev/null && return 0
        if [ -x "/usr/lib/llvm-$v/bin/$1" ]; then echo "/usr/lib/llvm-$v/bin/$1"; return 0; fi
        if [ -x "/usr/lib/llvm$v/bin/$1" ]; then echo "/usr/lib/llvm$v/bin/$1"; return 0; fi
    done
    return 1
}

# proot / Termux hygiene
case "$(pwd)" in
    /sdcard*|/storage/*|/data/media/*)
        echo "build: warning: building on Android shared storage ($(pwd)); permissions, symlinks and file locking are limited there." >&2
        echo "       If anything fails, move the repository into the proot home directory (e.g. ~/Lumen)." >&2 ;;
esac
export MTOOLS_SKIP_CHECK=1                      # mtools: don't reject odd image geometry
if [ ! -w "${TMPDIR:-/tmp}" ]; then             # some proot setups have no writable /tmp
    mkdir -p "$B/tmp" && TMPDIR="$(pwd)/$B/tmp" && export TMPDIR
fi

check_toolchain() {
    if [ "$LUMEN_TOOLCHAIN_OK" = 1 ]; then return 0; fi
    if [ -z "$CLANG" ]; then CLANG=$(find_llvm clang) || CLANG=""; fi
    [ -n "$CLANG" ] || die "clang not found. Install it with:  $(pkg_hint)"
    if [ -z "$LLD_LINK" ]; then
        LLD_LINK=$(find_llvm lld-link) || LLD_LINK=""
        if [ -z "$LLD_LINK" ]; then                 # only the multi-call 'lld' present: use its COFF flavor
            _l=$(find_llvm lld) || _l=""
            if [ -n "$_l" ]; then LLD_LINK="$_l -flavor link"; fi
        fi
    fi
    [ -n "$LLD_LINK" ] || die "lld-link not found. Install it with:  $(pkg_hint)"
    mkdir -p "$B"
    if ! printf 'int main(void){return 0;}\n' | $CLANG -target x86_64-unknown-windows -ffreestanding -x c -c -o "$B/.probe.o" - 2>"$B/.probe.log"; then
        cat "$B/.probe.log" >&2
        die "'$CLANG' cannot compile for x86_64-unknown-windows (it needs a clang built with the X86 target)"
    fi
    if ! $LLD_LINK /lib /machine:x64 /out:"$B/.probe.lib" "$B/.probe.o" >"$B/.probe.log" 2>&1; then
        cat "$B/.probe.log" >&2
        die "'$LLD_LINK' does not work as a COFF linker (lld-link /lib failed)"
    fi
    rm -f "$B/.probe.o" "$B/.probe.lib" "$B/.probe.log"
    export CLANG LLD_LINK
    LUMEN_TOOLCHAIN_OK=1; export LUMEN_TOOLCHAIN_OK
}

check_iso_tools() {
    if [ -z "$XORRISO" ]; then XORRISO=$(command -v xorriso || true); fi
    [ -n "$XORRISO" ] || die "xorriso not found. Install it with:  $(pkg_hint)"
    for t in mformat mmd mcopy; do
        command -v $t >/dev/null 2>&1 || die "$t (package mtools) not found. Install it with:  $(pkg_hint)"
    done
    export XORRISO
}
