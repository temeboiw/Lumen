#!/usr/bin/env python3
"""tools/gen_k32_def.py - regenerate win32/kernel32.def from the EXPORT functions in win32/kernel32.c (so the two cannot drift).
    python3 tools/gen_k32_def.py          # rewrite win32/kernel32.def
    python3 tools/gen_k32_def.py --check  # exit 1 if the committed .def is stale"""
import re, sys, os
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
src = ''.join(open(os.path.join(root, 'win32', f)).read() + '\n' for f in ['kernel32.c', 'k32_file.inc', 'k32_obj.inc', 'k32_more.inc', 'k32_stubs.inc'] if os.path.exists(os.path.join(root, 'win32', f)))
names = set()
for line in src.splitlines():
    if not line.startswith('EXPORT '): continue
    line = re.sub(r'__attribute__\(\(.*?\)\)', '', line)
    m = re.search(r'([A-Za-z_][A-Za-z0-9_]*)\s*\(', line)
    if m: names.add(m.group(1))
text = 'LIBRARY kernel32.dll\nEXPORTS\n' + ''.join('    %s\n' % n for n in sorted(names))
dst = os.path.join(root, 'win32', 'kernel32.def')
if '--check' in sys.argv:
    cur = open(dst).read() if os.path.exists(dst) else ''
    print('kernel32.def is %s (%d exports)' % ('up to date' if cur == text else 'STALE', len(names)))
    sys.exit(0 if cur == text else 1)
open(dst, 'w', newline='\n').write(text)
print('wrote win32/kernel32.def with %d exports' % len(names))
