import re, sys

def apply_patch(patch_path, root="."):
    text = open(patch_path, encoding="utf-8", newline="").read().replace("\r\n", "\n")
    files = re.split(r"(?m)^--- ", text)[1:]
    for chunk in files:
        header, _, body = chunk.partition("\n")
        plus, _, body = body.partition("\n")
        path = plus[4:].split("\t")[0].strip()
        if path.startswith("b/"):
            path = path[2:]
        full = f"{root}/{path}"
        src = open(full, encoding="utf-8", newline="").read().replace("\r\n", "\n").split("\n")
        out, pos = [], 0
        hunks = re.split(r"(?m)^(?=@@ )", body)
        for h in hunks:
            if not h.startswith("@@"):
                continue
            m = re.match(r"@@ -(\d+)(?:,\d+)? \+\d+(?:,\d+)? @@", h)
            start = int(m.group(1)) - 1
            lines = h.split("\n")[1:]
            if lines and lines[-1] == "":
                lines.pop()
            old = [l[1:] for l in lines if l[:1] in (" ", "-")]
            new = [l[1:] for l in lines if l[:1] in (" ", "+")]
            if src[start:start + len(old)] != old:
                sys.exit(f"Hunk does not match in {path} near line {start + 1}")
            out += src[pos:start] + new
            pos = start + len(old)
        out += src[pos:]
        open(full, "w", encoding="utf-8", newline="").write("\n".join(out))
        print("patched", path)

apply_patch(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else ".")
