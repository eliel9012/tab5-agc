#!/usr/bin/env python3
"""Compare the code (comments stripped) of two AGC source trees, following
MAIN.agc includes, and print the lines that differ."""
import difflib, re, sys
from pathlib import Path

def code_lines(root: Path, name="MAIN.agc"):
    out = []
    if not (root / name).exists():
        return [(name, f"<missing include {name}>")]
    for raw in (root / name).read_text(errors="replace").splitlines():
        line = raw.split("#", 1)[0].rstrip()
        if not line.strip():
            continue
        if line.startswith("$"):
            out += code_lines(root, line[1:].split()[0])
            continue
        out.append((name, " ".join(line.split())))
    return out

a, b = code_lines(Path(sys.argv[1])), code_lines(Path(sys.argv[2]))
sm = difflib.SequenceMatcher(a=[x[1] for x in a], b=[x[1] for x in b], autojunk=False)
n = 0
for op, i1, i2, j1, j2 in sm.get_opcodes():
    if op == "equal":
        continue
    n += 1
    print(f"--- {op}")
    for f, l in a[i1:i2][:6]: print(f"  - {f}: {l}")
    for f, l in b[j1:j2][:6]: print(f"  + {f}: {l}")
print(f"{len(a)} vs {len(b)} code lines, {n} hunks")
