import os, struct, sys
out = sys.argv[1]
files = sys.argv[2:]
hdr = b"LUMFS1\0\0" + struct.pack("<II", len(files), 0)
off = len(hdr) + 64 * len(files)
ents, data = b"", b""
for f in files:
    d = open(f, "rb").read()
    name = os.path.basename(f).encode()
    assert len(name) < 48
    ents += name.ljust(48, b"\0") + struct.pack("<QQ", off + len(data), len(d))
    data += d + b"\0" * ((-len(d)) % 16)
open(out, "wb").write(hdr + ents + data)
print("initrd: %d files, %d bytes" % (len(files), len(hdr + ents + data)))
