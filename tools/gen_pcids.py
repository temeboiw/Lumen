#!/usr/bin/env python3
"""tools/gen_pcids.py - regenerate include/pcids_gpu.h from the PCI ID Project database.

    python3 tools/gen_pcids.py /usr/share/hwdata/pci.ids            # rewrite include/pcids_gpu.h
    python3 tools/gen_pcids.py /usr/share/hwdata/pci.ids --check    # verify the committed header is up to date

Provenance and policy
  * The ONLY data source is pci.ids (https://pci-ids.ucw.cz/, package hwdata / pciutils). No ID is typed in by hand.
  * pci.ids gives a device NAME, not a family. A device is added to the table only when its pci.ids name contains a
    codename from the explicit rule lists below (e.g. "TU104" -> Turing, "Navi 21" -> RDNA 2). Devices whose name carries
    no recognised codename (for example a bare marketing name such as "HD Graphics 530") are NOT guessed at: they stay
    out of the table and dxdiag reports them as "vendor known, device not in table".
  * Chipset / audio / bridge parts that share a vendor ID with the GPUs (nForce, MCP*, IXP, SB*, RS*, ...) are not
    matched by any rule and therefore never appear.
  * dxdiag only looks a device up after the PCI class code says it is a display controller (class 0x03).
"""
import re, sys, os, gzip

NVIDIA_RULES = [
    (r'^(NV4[0-9]|NV5[0-9]|G7[0-9])\b',                          'Curie (GeForce 6/7)'),
    (r'^(G8[0-9]|G9[0-9]|GT2[0-9]{2})[A-Z]*\b',                  'Tesla (GeForce 8/9/200/300)'),
    (r'^GF[0-9]{3}[A-Z]*\b',                                     'Fermi'),
    (r'^GK[0-9]{3}[A-Z]*\b',                                     'Kepler'),
    (r'^GM[0-9]{3}[A-Z]*\b',                                     'Maxwell'),
    (r'^GP[0-9]{3}[A-Z]*\b',                                     'Pascal'),
    (r'^GV[0-9]{3}[A-Z]*\b',                                     'Volta'),
    (r'^TU[0-9]{3}[A-Z]*\b',                                     'Turing'),
    (r'^GA[0-9]{3}[A-Z]*\b',                                     'Ampere'),
    (r'^AD[0-9]{3}[A-Z]*\b',                                     'Ada Lovelace'),
    (r'^GH[0-9]{3}[A-Z]*\b',                                     'Hopper'),
    (r'^GB[0-9]{3}[A-Z]*\b',                                     'Blackwell'),
]
AMD_RULES = [
    (r'^(Navi (10|12|14))\b',                                    'RDNA 1'),
    (r'^(Navi (21|22|23|24))\b',                                 'RDNA 2'),
    (r'^(Navi (31|32|33))\b',                                    'RDNA 3'),
    (r'^(Navi (44|48))\b',                                       'RDNA 4'),
    (r'^Vega \d+\b',                                             'GCN 5 (Vega)'),
    (r'^(Ellesmere|Baffin|Lexa)\b',                              'GCN 4 (Polaris)'),
    (r'^(Tonga|Fiji|Iceland)\b',                                 'GCN 3'),
    (r'^(Bonaire|Hawaii|Kaveri|Kabini|Mullins)\b',               'GCN 2'),
    (r'^(Tahiti|Pitcairn|Cape Verde|Oland|Hainan)\b',            'GCN 1'),
    (r'^(Trinity|Richland|Wrestler|Sumo|Cedar|Redwood|Juniper|Cypress|Hemlock|Caicos|Turks|Barts|Cayman|Antilles)\b', 'TeraScale 2/3'),
    (r'^(R600|RV6[0-9]{2}|RV7[0-9]{2}|RS780|RS880)\b',           'TeraScale 1'),
    (r'^(R3[0-9]{2}|R4[0-9]{2}|RV3[0-9]{2}|RV4[0-9]{2}|R5[0-9]{2}|RV5[0-9]{2})\b', 'Radeon R300-R500 (legacy)'),
    (r'^(R100|RV100|RV200|R200|RV250|RV280)\b',                  'Radeon R100/R200 (legacy)'),
    (r'^(Rage|Mach64)\b',                                        'Rage/Mach64 (legacy)'),
]
INTEL_RULES = [
    (r'sandy ?bridge',                                           'Gen 6 (Sandy Bridge)'),
    (r'ivy ?bridge',                                             'Gen 7 (Ivy Bridge)'),
    (r'valley ?view|bay ?trail',                                 'Gen 7 (Bay Trail)'),
    (r'haswell',                                                 'Gen 7.5 (Haswell)'),
    (r'broadwell',                                               'Gen 8 (Broadwell)'),
    (r'cherry ?view|braswell|cherry ?trail',                     'Gen 8 (Cherry Trail/Braswell)'),
    (r'skylake',                                                 'Gen 9 (Skylake)'),
    (r'kaby ?lake',                                              'Gen 9.5 (Kaby Lake)'),
    (r'coffee ?lake|whiskey ?lake|amber ?lake|comet ?lake',      'Gen 9.5 (Coffee/Comet Lake)'),
    (r'apollo ?lake|gemini ?lake|broxton|geminilake',            'Gen 9 (Apollo/Gemini Lake)'),
    (r'ice ?lake|jasper ?lake|elkhart ?lake|lakefield',          'Gen 11'),
    (r'tiger ?lake|rocket ?lake|alder ?lake|raptor ?lake|\bdg1\b', 'Gen 12 (Xe-LP)'),
    (r'\bdg2\b|alchemist|arc a[0-9]{3}',                         'Xe-HPG (Arc Alchemist)'),
    (r'meteor ?lake',                                            'Xe-LPG (Meteor Lake)'),
]
INTEL_GFX_NAME = re.compile(r'graphics|\bgt[123]\b|iris|\barc\b|\bdg[12]\b|display|vga|video', re.I)
INTEL_EXCLUDE = re.compile(r'audio|hdmi|dp |management|mei|serial|usb|smbus|thermal|gna|ipu|camera|crypto|pcie|host bridge|chipset family', re.I)
# Parts that reuse a GPU codename but are other PCI functions of the same silicon (audio, USB-C, PCIe switch ports, NVSwitch, ...).
# They are never display controllers, so they must not appear in a display-controller table. Applied to every vendor.
GLOBAL_EXCLUDE = re.compile(r'audio|hdmi|high definition|hd audio|\busb\b|upstream port|downstream port|switch|bridge|\bi2c\b|smbus|'
                            r'serial|ethernet|pci express|\bpcie\b|encoder|decoder|multimedia|sensor|\bps?p\b|security|crypto|management', re.I)

VENDORS = [(0x8086, 'intel', INTEL_RULES, True), (0x1002, 'amd', AMD_RULES, False), (0x10DE, 'nvidia', NVIDIA_RULES, False)]

def parse(path):
    vend, dev, ver = {}, {}, ''
    cur = None
    opener = gzip.open if path.endswith('.gz') else open
    with opener(path, 'rt', encoding='utf-8', errors='replace') as source:
        lines = source.read().splitlines()
    for l in lines:
        if l.startswith('#\tVersion:'): ver = l.split(':', 1)[1].strip()
        if not l or l.startswith('#'): continue
        if l.startswith('C '): break
        if not l.startswith('\t'):
            m = re.match(r'([0-9a-f]{4})\s+(.*)', l)
            if m: cur = int(m.group(1), 16); vend[cur] = m.group(2)
        elif not l.startswith('\t\t') and cur is not None:
            m = re.match(r'\t([0-9a-f]{4})\s+(.*)', l)
            if m: dev[(cur, int(m.group(1), 16))] = m.group(2)
    return vend, dev, ver

def classify(vid, name, rules, intel):
    if GLOBAL_EXCLUDE.search(name): return None
    if intel and (not INTEL_GFX_NAME.search(name) or INTEL_EXCLUDE.search(name)): return None
    for rx, fam in rules:
        if re.search(rx, name, re.I): return fam
    return None

def generate(path):
    vend, dev, ver = parse(path)
    out = []
    out.append('#pragma once')
    out.append('/* GENERATED by tools/gen_pcids.py from pci.ids version %s - do not edit by hand.' % ver)
    out.append(' * Source: PCI ID Project, https://pci-ids.ucw.cz/ (hwdata / pciutils package).')
    out.append(' * Each entry maps a PCI device ID to a GPU family/generation. An ID is present ONLY if its pci.ids name contains a')
    out.append(' * codename listed in the rules at the top of tools/gen_pcids.py. Devices without a recognised codename are omitted')
    out.append(' * on purpose (reported as "vendor known, device not in table"). The table is a convenience for diagnostics: a hit')
    out.append(' * means "identified", never "a driver can control it". Not exhaustive; new silicon needs a regenerate. */')
    out.append('#include <stdint.h>')
    out.append('')
    fams, ents, stats = [], {}, {}
    for vid, tag, rules, intel in VENDORS:
        rows = []
        for (v, d), name in sorted(dev.items()):
            if v != vid: continue
            fam = classify(vid, name, rules, intel)
            if not fam: continue
            if fam not in fams: fams.append(fam)
            rows.append((d, fams.index(fam), name))
        ents[tag] = rows
        stats[tag] = (len(rows), sum(1 for (v, _d) in dev if v == vid))
    out.append('static const char *const pcid_family_names[] = {')
    for f in fams: out.append('    "%s",' % f)
    out.append('};')
    out.append('#define PCID_FAMILY_COUNT %d' % len(fams))
    out.append('')
    out.append('typedef struct { uint16_t device; uint16_t family; } pcid_gpu_ent_t;   /* sorted by device, unique */')
    out.append('')
    for vid, tag, rules, intel in VENDORS:
        out.append('/* vendor 0x%04X (%s): %d of %d pci.ids entries classified */' % (vid, vend[vid], stats[tag][0], stats[tag][1]))
        out.append('static const pcid_gpu_ent_t pcid_%s_tab[] = {' % tag)
        row = []
        for d, f, _n in ents[tag]:
            row.append('{0x%04X,%d}' % (d, f))
        for i in range(0, len(row), 8): out.append('    ' + ','.join(row[i:i+8]) + ',')
        out.append('};')
        out.append('#define PCID_%s_COUNT ((uint32_t)(sizeof pcid_%s_tab / sizeof pcid_%s_tab[0]))' % (tag.upper(), tag, tag))
        out.append('')
    return '\n'.join(out), stats, ents, dev, vend, ver

DEFAULT_PCI_IDS_PATHS = (
    '/usr/share/hwdata/pci.ids',
    '/usr/share/misc/pci.ids',
    '/usr/share/pci.ids',
    '/usr/local/share/pci.ids',
    '/usr/share/hwdata/pci.ids.gz',
    '/usr/share/misc/pci.ids.gz',
    '/usr/share/pci.ids.gz',
)


def resolve_pci_ids(requested):
    """Use the requested database, then try common distro locations."""
    if os.path.isfile(requested):
        return requested

    for candidate in DEFAULT_PCI_IDS_PATHS:
        if os.path.isfile(candidate):
            print('[info] %s not found; using %s' % (requested, candidate), file=sys.stderr)
            return candidate

    searched = ', '.join(DEFAULT_PCI_IDS_PATHS)
    print('[error] PCI ID database not found.', file=sys.stderr)
    print('[error] Requested: %s' % requested, file=sys.stderr)
    print('[error] Also searched: %s' % searched, file=sys.stderr)
    print('[hint] Debian/Ubuntu: apt-get update && apt-get install -y hwdata', file=sys.stderr)
    print('[hint] Then run: python3 tools/gen_pcids.py /usr/share/hwdata/pci.ids', file=sys.stderr)
    print('[hint] Or download pci.ids from https://pci-ids.ucw.cz/v2.2/pci.ids and pass its path.', file=sys.stderr)
    return None


if __name__ == '__main__':
    if len(sys.argv) < 2 or sys.argv[1].startswith('-'):
        print('Usage: python3 tools/gen_pcids.py PATH_TO_PCI_IDS [--check]')
        print('Common pci.ids locations are detected automatically if PATH_TO_PCI_IDS is missing.')
        sys.exit(0 if len(sys.argv) < 2 else 2)

    source = resolve_pci_ids(sys.argv[1])
    if source is None:
        sys.exit(2)

    try:
        text, stats, ents, dev, vend, ver = generate(source)
    except OSError as exc:
        print('[error] Could not read PCI ID database %s: %s' % (source, exc), file=sys.stderr)
        sys.exit(2)

    dst = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'include', 'pcids_gpu.h')
    if '--check' in sys.argv[2:]:
        cur = open(dst).read() if os.path.exists(dst) else ''
        print('pcids_gpu.h is %s (pci.ids %s)' % ('up to date' if cur.strip() == text.strip() else 'STALE', ver))
        sys.exit(0 if cur.strip() == text.strip() else 1)
    open(dst, 'w', newline='\\n').write(text + '\\n')
    print('pci.ids %s -> %s' % (ver, os.path.normpath(dst)))
    for t, (n, tot) in stats.items(): print('  %-7s %5d classified of %5d vendor entries' % (t, n, tot))
