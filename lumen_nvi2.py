#!/usr/bin/env python3
"""Lumen: stage directories from extras/ (e.g. extras/NVI2/) into C:\\Windows\\System32 and raise boot-file limits."""
import sys, os
for p in ('boot/loader.c','kernel/ramfs.c','build.sh','tools/mkiso.sh'):
    if not os.path.exists(p): sys.exit("run from the Lumen project root (missing %s)" % p)
def patch(path, old, new):
    s = open(path, encoding='utf-8').read()
    if new in s: return
    if s.count(old) != 1: sys.exit("anchor not found in %s: %s" % (path, old[:70]))
    open(path, 'w', encoding='utf-8', newline='\n').write(s.replace(old, new))

patch('boot/loader.c', 'static char listbuf[4096];', 'static char listbuf[8192];')
patch('boot/loader.c', 'while (next_line(&p, line, sizeof line) && nfiles < 64) {', 'while (next_line(&p, line, sizeof line) && nfiles < 160) {')
patch('boot/loader.c', 'BootFile *bf = (BootFile *)alloc_pages(2);', 'BootFile *bf = (BootFile *)alloc_pages(5);')
patch('kernel/ramfs.c', '#define RF_MAX 128', '#define RF_MAX 192')

patch('build.sh', '''# 5. boot volume image + ISO''',
'''# directories in extras/ (e.g. extras/NVI2/) are copied to \\\\Windows\\\\System32\\\\<dir> and every file inside is preloaded too
if [ -d extras ]; then
  find extras -mindepth 2 -type f 2>/dev/null | sort | while IFS= read -r f; do
    rel=${f#extras/}
    bp="\\\\Windows\\\\System32\\\\$(printf '%s' "$rel" | tr '/' '\\\\')"
    [ ${#bp} -gt 90 ] && echo "WARNING: $bp is longer than 90 characters; Lumen paths are limited to 95"
    sz=$(wc -c < "$f"); [ "$sz" -gt 8388608 ] && echo "WARNING: $f is $sz bytes; Lumen keeps at most 8388608 bytes per file"
    printf '%s\\n' "$bp" >> $B/config/bootfiles.txt
  done
fi

# 5. boot volume image + ISO''')

patch('tools/mkiso.sh', 'dd if=/dev/zero of=$IMG bs=1048576 count=16 2>/dev/null',
'''EXTRA_KB=$(du -sk extras 2>/dev/null | cut -f1); [ -n "$EXTRA_KB" ] || EXTRA_KB=0
IMG_MB=$(( 16 + EXTRA_KB / 512 + 8 ))              # room for everything in extras/ (twice: ESP copy + slack)
dd if=/dev/zero of=$IMG bs=1048576 count=$IMG_MB 2>/dev/null''')
patch('tools/mkiso.sh', '''for f in extras/*; do
  if [ -f "$f" ]; then mc "$f" $S/; fi
done''',
'''for f in extras/*; do
  if [ -f "$f" ]; then mc "$f" $S/; fi
  if [ -d "$f" ]; then mc -s "$f" $S/; fi
done''')
print("ok")
