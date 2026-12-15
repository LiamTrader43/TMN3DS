"""The statics that differ between the host's run at its snapshot and the joining run right after taking it in (the PC
scene test's SCNSNAPDUMP=<dir> dumps: host.bin, join.bin): each one is either state the snapshot doesn't copy yet (register
it) or the run's own (the test's, a cache emptied after a restore, a value the next frames don't read).

    py tools/snapshot/staticdiff.py <exe> <dir>
"""
import os
import struct
import subprocess
import sys

NM = r"C:\Program Files\JetBrains\CLion 2025.2.4\bin\mingw\bin\nm.exe"


def dump(path):
    regions = {}
    b = open(path, "rb").read()
    p = 0
    while p < len(b):
        addr, size = struct.unpack_from("<QI", b, p)
        p += 12
        regions[addr] = b[p:p + size]
        p += size
    return regions


def symbols(exe):
    out = subprocess.run([NM, "-n", "--defined-only", exe], capture_output=True, text=True).stdout
    syms = []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] in "bBdD":
            syms.append((int(parts[0], 16), parts[2]))
    return syms


def main():
    exe, d = sys.argv[1], sys.argv[2]
    host, join = dump(os.path.join(d, "host.bin")), dump(os.path.join(d, "join.bin"))
    syms = symbols(exe)
    diffs = {}
    for base, hb in host.items():
        jb = join.get(base)
        if jb is None:
            continue
        for i in range(min(len(hb), len(jb))):
            if hb[i] != jb[i]:
                a = base + i
                # (the symbol at or before it)
                lo, hi = 0, len(syms) - 1
                best = None
                while lo <= hi:
                    m = (lo + hi) // 2
                    if syms[m][0] <= a:
                        best = m
                        lo = m + 1
                    else:
                        hi = m - 1
                name = syms[best][1] if best is not None else "?"
                diffs.setdefault(name, [0, a - syms[best][0] if best is not None else 0])[0] += 1
    for name, (n, first) in sorted(diffs.items(), key=lambda x: -x[1][0]):
        print("%-40s %7d bytes differ (first at +%d)" % (name, n, first))


if __name__ == "__main__":
    main()
