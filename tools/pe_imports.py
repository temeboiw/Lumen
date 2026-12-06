#!/usr/bin/env python3
"""tools/pe_imports.py - what Win32 API does a Windows program need, and how much of it does Lumen provide?

    python3 tools/pe_imports.py setup.exe                       # one file
    python3 tools/pe_imports.py C:\\nvidia-extracted            # a directory, recursively (.exe .dll .sys .ocx)
    python3 tools/pe_imports.py DIR --top 60 --json out.json    # more rows / machine-readable output

Reads only. Pure Python 3, no dependencies. Parses the normal import table and the delay-load import table of PE32 and PE32+
files. "Provided by Lumen" means: exported by one of the win32/*.def files in this repo (override with --defs).

Notes on what the numbers mean
  * Imports from API-set names (api-ms-win-*, ext-ms-win-*) are listed separately: modern programs (everything built against the
    UCRT) import through them, and Windows maps each API set to a real DLL via apisetschema. Lumen has no such map yet, so
    these count as "not provided" until a mapping exists; they show how much would be unlocked by one.
  * Imported-by-ordinal entries are shown as DLL!#N and are never "provided".
  * Static imports only: functions a program looks up at run time with GetProcAddress are invisible here.
  * Not tested here on real NVIDIA files (none available); tested on Lumen's own binaries and a synthetic multi-DLL exe."""
import os, re, struct, sys, json, glob, argparse, collections

EXTS = ('.exe', '.dll', '.sys', '.ocx', '.scr', '.cpl')

def parse_pe(data):
    """-> (is64, [(dll, func_or_#ordinal, delay_bool)]) ; raises ValueError for non-PE / damaged files"""
    if len(data) < 0x40 or data[:2] != b'MZ': raise ValueError('not a PE (no MZ)')
    lfanew = struct.unpack_from('<I', data, 0x3C)[0]
    if lfanew + 0x18 > len(data) or data[lfanew:lfanew + 4] != b'PE\0\0': raise ValueError('not a PE (no PE signature)')
    nsec, = struct.unpack_from('<H', data, lfanew + 6)
    optsz, = struct.unpack_from('<H', data, lfanew + 20)
    opt = lfanew + 24
    magic, = struct.unpack_from('<H', data, opt)
    if magic == 0x20B: is64, ddoff = True, opt + 112
    elif magic == 0x10B: is64, ddoff = False, opt + 96
    else: raise ValueError('unknown optional header magic 0x%x' % magic)
    ndd, = struct.unpack_from('<I', data, ddoff - 4)
    def dd(i):
        if i >= ndd or ddoff + 8 * i + 8 > len(data): return (0, 0)
        return struct.unpack_from('<II', data, ddoff + 8 * i)
    secs = []
    so = opt + optsz
    for i in range(nsec):
        n, vsz, va, rsz, rptr = struct.unpack_from('<8sIIII', data, so + 40 * i)
        secs.append((va, max(vsz, rsz), rptr, rsz))
    def off(rva):
        for va, sz, rptr, rsz in secs:
            if va <= rva < va + sz:
                o = rva - va + rptr
                if o < len(data): return o
        if rva < 0x1000 and rva < len(data): return rva
        raise ValueError('bad RVA 0x%x' % rva)
    def cstr(o):
        e = data.find(b'\0', o, o + 512)
        if e < 0: raise ValueError('unterminated string')
        return data[o:e].decode('latin-1')
    tsz = 8 if is64 else 4
    ordflag = 1 << (63 if is64 else 31)
    out = []
    def thunks(rva, dll, delay):
        o = off(rva)
        while o + tsz <= len(data):
            v, = struct.unpack_from('<Q' if is64 else '<I', data, o)
            if not v: break
            if v & ordflag: out.append((dll, '#%d' % (v & 0xFFFF), delay))
            else: out.append((dll, cstr(off(v & 0x7FFFFFFF) + 2), delay))
            o += tsz
    irva, isz = dd(1)
    if irva:
        o = off(irva)
        while o + 20 <= len(data):
            oft, ts, fc, name, ft = struct.unpack_from('<IIIII', data, o)
            if not name: break
            thunks(oft or ft, cstr(off(name)).lower(), False)
            o += 20
    drva, dsz = dd(13)
    if drva:
        o = off(drva)
        while o + 32 <= len(data):
            attrs, name, mod, iat, int_, bound, unload, ts = struct.unpack_from('<IIIIIIII', data, o)
            if not name: break
            if attrs & 1: thunks(int_, cstr(off(name)).lower(), True)
            o += 32
    return is64, out


def parse_exports(data):
    """-> [(ordinal, name_or_None, rva_or_forwarder)] for a PE32/PE32+ file"""
    if data[:2] != b'MZ': raise ValueError('not a PE (no MZ)')
    lfanew = struct.unpack_from('<I', data, 0x3C)[0]
    if data[lfanew:lfanew + 4] != b'PE\0\0': raise ValueError('not a PE (no PE signature)')
    nsec, = struct.unpack_from('<H', data, lfanew + 6); optsz, = struct.unpack_from('<H', data, lfanew + 20)
    opt = lfanew + 24; magic, = struct.unpack_from('<H', data, opt)
    ddoff = opt + (112 if magic == 0x20B else 96)
    erva, esz = struct.unpack_from('<II', data, ddoff)
    if not erva: return []
    secs = []
    for i in range(nsec):
        n, vsz, va, rsz, rptr = struct.unpack_from('<8sIIII', data, opt + optsz + 40 * i)
        secs.append((va, max(vsz, rsz), rptr))
    def off(rva):
        for va, sz, rptr in secs:
            if va <= rva < va + sz: return rva - va + rptr
        raise ValueError('bad RVA 0x%x' % rva)
    def cstr(o): return data[o:data.index(b'\0', o)].decode('latin-1')
    e = off(erva)
    base, nfun, nnam, afun, anam, aord = struct.unpack_from('<IIIIII', data, e + 16)
    names = {}
    for i in range(nnam):
        nrva, = struct.unpack_from('<I', data, off(anam) + 4 * i); o, = struct.unpack_from('<H', data, off(aord) + 2 * i)
        names[o] = cstr(off(nrva))
    out = []
    for i in range(nfun):
        rva, = struct.unpack_from('<I', data, off(afun) + 4 * i)
        if not rva: continue
        fwd = cstr(off(rva)) if erva <= rva < erva + esz else None
        out.append((base + i, names.get(i), fwd or rva))
    return out

def load_provided(def_paths):
    prov = collections.defaultdict(set)
    for p in def_paths:
        dll, in_exports = None, False
        for line in open(p, errors='replace'):
            t = line.split(';')[0].strip()
            if not t: continue
            u = t.upper()
            if u.startswith('LIBRARY'): dll = t.split(None, 1)[1].strip().strip('"').lower(); continue
            if u.startswith('EXPORTS'): in_exports = True; continue
            if in_exports and dll: prov[dll].add(t.split()[0].split('=')[0])
    return prov

def main():
    ap = argparse.ArgumentParser(description='Rank the Win32 imports of a program against what Lumen provides')
    ap.add_argument('paths', nargs='+', help='files and/or directories')
    ap.add_argument('--defs', nargs='*', default=None, help='.def files describing what Lumen provides (default: win32/*.def next to this tool)')
    ap.add_argument('--top', type=int, default=40, help='rows in the "most needed missing functions" list')
    ap.add_argument('--json', help='also write the full result as JSON')
    ap.add_argument('--exports', action='store_true', help='instead of imports, list the EXPORTS of each given DLL as ordinal<TAB>name')
    a = ap.parse_args()
    if a.exports:
        for f in a.paths:
            try:
                for o, n, r in parse_exports(open(f, 'rb').read()):
                    print('%d\t%s%s' % (o, n or '(no name)', '' if isinstance(r, int) else '  -> forwarded to ' + r))
            except (ValueError, struct.error, OSError) as ex:
                print('error: %s: %s' % (f, ex), file=sys.stderr); sys.exit(1)
        return

    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.join(here, '..')
    dirs = ['win32', 'kernel', 'hal', 'bootvid']                 # user-mode DLLs and the kernel/HAL/bootvid export lists
    defs = a.defs if a.defs is not None else [d for dd in dirs for d in glob.glob(os.path.join(root, dd, '*.def')) if not os.path.basename(d).startswith('bad')]
    prov = load_provided(defs)

    files, bad = [], []
    for p in a.paths:
        if os.path.isdir(p):
            for r, _d, fs in os.walk(p):
                files += [os.path.join(r, f) for f in fs if f.lower().endswith(EXTS)]
        elif os.path.isfile(p): files.append(p)
        else: bad.append(p)
    for p in bad:
        print('error: no such file or directory: %r' % p, file=sys.stderr)
        if re.match(r'^[A-Za-z]:[^\\/]', p):
            print('  hint: this looks like a Windows path whose backslashes were eaten by a Linux shell (C:\\nv\\setup.exe became C:nvsetup.exe).\n'
                  '  A Linux shell cannot see C:\\ at all. Either run this tool on the Windows machine (cmd: python tools\\pe_imports.py "C:\\nv\\setup.exe"),\n'
                  '  or copy the files into this environment first and pass a normal path such as ~/nv or "/path/with spaces/nv".', file=sys.stderr)
    if bad and not files: sys.exit(2)
    files.sort()

    perfile, skipped = {}, []
    need = collections.defaultdict(lambda: collections.defaultdict(set))      # dll -> func -> {files}
    for f in files:
        try:
            is64, imps = parse_pe(open(f, 'rb').read())
        except (ValueError, struct.error, OSError) as e:
            skipped.append((f, str(e))); continue
        perfile[f] = {'pe32plus': is64, 'imports': len(imps)}
        for dll, fn, delay in imps: need[dll][fn].add(f)

    if not perfile:
        print('nothing analysed: %d file(s) found, none were readable PE files%s' % (len(files), ''.join('\n  skipped %s: %s' % (f, e) for f, e in skipped[:5])), file=sys.stderr)
        sys.exit(1)
    def is_apiset(d): return d.startswith('api-ms-win-') or d.startswith('ext-ms-win-')
    print('analysed %d PE file(s)%s; Lumen provides %d function(s) across %s' % (
        len(perfile), (', skipped %d' % len(skipped)) if skipped else '', sum(len(v) for v in prov.values()), ', '.join(sorted(prov)) or 'no DLLs'))
    for f, e in skipped[:5]: print('  skipped %s: %s' % (f, e))
    print()
    print('%-44s %9s %9s %9s' % ('imported DLL', 'functions', 'provided', 'missing'))
    rows, total_f, total_p = [], 0, 0
    for dll in sorted(need, key=lambda d: -len(need[d])):
        fs = need[dll]
        have = sum(1 for fn in fs if fn in prov.get(dll, ()))
        total_f += len(fs); total_p += have
        rows.append((dll, len(fs), have))
    for dll, n, have in rows[:60]:
        print('%-44s %9d %9d %9d%s' % (dll[:44], n, have, n - have, '   (API set)' if is_apiset(dll) else ('' if dll in prov else '   (no such DLL in Lumen)')))
    if len(rows) > 60: print('  ... %d more DLLs' % (len(rows) - 60))
    print('\nTOTAL: %d distinct imported functions, %d provided by Lumen, %d missing (%.1f%% covered)' % (
        total_f, total_p, total_f - total_p, (100.0 * total_p / total_f) if total_f else 100.0))
    nap = sum(len(need[d]) for d in need if is_apiset(d))
    if nap: print('       %d of the missing functions come through API-set DLLs that Lumen cannot map yet' % nap)

    miss = [(len(fl), dll, fn) for dll, fs in need.items() for fn, fl in fs.items() if fn not in prov.get(dll, ())]
    miss.sort(key=lambda t: (-t[0], t[1], t[2]))
    if miss:
        print('\nmost needed missing functions (by number of files importing them):')
        for n, dll, fn in miss[:a.top]: print('  %4d  %s!%s' % (n, dll, fn))
    if a.json:
        json.dump({'files': perfile, 'skipped': skipped, 'provided': {k: sorted(v) for k, v in prov.items()},
                   'imports': {d: {fn: sorted(fl) for fn, fl in fs.items()} for d, fs in need.items()}}, open(a.json, 'w'), indent=1)
        print('\nwrote', a.json)

if __name__ == '__main__':
    main()
