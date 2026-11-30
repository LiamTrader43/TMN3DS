"""Looks through a build's machine code for the instruction pattern behind the 1.0 work's Stage 15 console crash: a
multiply into a register, a VFP arithmetic instruction, then an integer instruction reading that register, a few
instructions apart. On the 3DS's ARM11 the integer instruction can read the register's old value there (the crash:
mul r3,r4,sl / vmla.f32 / add r6,r2,r3, sceneActors, build 26). Compilers make it rarely; a change can bring it back.

    py tools/release/scan_crash_pattern.py <app.elf | objdump -d output> [--window 4]

Lists every site with a VFP instruction between. Only the ones whose VFP instruction does arithmetic count (loads,
stores and moves, vldr/vstr/vmov..., didn't crash: dialogTick and startAction have them in every build since 1.0's
fix). Exit status 1 when one does: look at that function before releasing (the Stage 15 fix wrote the multiply and
the add as one mla)."""
import os
import re
import subprocess
import sys
import tempfile

LINE = re.compile(r"^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(\S+)\s*(.*)$")
FUNC = re.compile(r"^([0-9a-f]{8}) <(.+)>:$")
REG = {"sb": "r9", "sl": "r10", "fp": "r11", "ip": "r12", "sp": "r13", "lr": "r14", "pc": "r15"}
MUL = re.compile(r"^(mul|mla|mls|smull|umull|smlal|umlal|smul[bt][bt]|smulw[bt]|smla[bt][bt]|smlaw[bt]|smmul|smmla|"
                 r"smmls|smuad|smusd|smlad|smlsd|usad8|usada8)")
VFP_MEMORY = ("vldr", "vstr", "vldm", "vstm", "vpush", "vpop", "vmov", "vmrs", "vmsr")  # (no arithmetic)


def objdump():
    for root in (os.environ.get("DEVKITARM", ""), r"C:\devkitPro\devkitARM", "/opt/devkitpro/devkitARM"):
        p = os.path.join(root, "bin", "arm-none-eabi-objdump" + (".exe" if os.name == "nt" else ""))
        if root and os.path.isfile(p):
            return p
    sys.exit("arm-none-eabi-objdump not found (devkitARM)")


def regs(ops):
    found = re.findall(r"\b(r1[0-5]|r[0-9]|sb|sl|fp|ip|sp|lr|pc)\b", ops.split("@")[0].split(";")[0])
    return [REG.get(t, t) for t in found]


def scan(dis_path, window=4):
    """[(mul address, mul text, the VFP instruction, reader address, reader text, distance, function, risky)]"""
    insns, func = [], "?"
    for ln in open(dis_path, encoding="utf-8", errors="replace"):
        m = FUNC.match(ln.strip())
        if m:
            func = m.group(2)
            insns.append(None)
            continue
        m = LINE.match(ln)
        if not m:
            continue
        addr, _, mn, ops = m.groups()
        insns.append(None if mn.startswith(".") else (int(addr, 16), mn, ops, func))
    sites = []
    for i, ins in enumerate(insns):
        if not ins or not MUL.match(ins[1]):
            continue
        dests = regs(ins[2])[:2 if ins[1][:5] in ("smull", "umull", "smlal", "umlal") else 1]
        vfp = None
        for k in range(1, window + 1):
            if i + k >= len(insns) or not insns[i + k]:
                break
            a, mn, ops, f = insns[i + k]
            if mn[0] == "b" and not mn.startswith(("bic", "bfc", "bfi")):
                break  # (a branch: the pattern's over)
            if mn.startswith("v"):
                vfp = vfp or mn
                continue
            r = regs(ops)
            if not r:
                continue
            store = mn.startswith(("str", "stm", "push", "cmp", "cmn", "tst", "teq"))
            reads, writes = (r, []) if store else (r[1:], r[:1])
            if mn.startswith(("ldm", "pop")):
                reads, writes = r[:1], r[1:]
            if vfp and any(d in reads for d in dests):
                sites.append((ins[0], ins[1] + " " + ins[2], vfp, a, mn + " " + ops.split("@")[0].strip(), k, f,
                              not vfp.startswith(VFP_MEMORY)))
            dests = [d for d in dests if d not in writes]
            if not dests:
                break
    return sites


def scan_file(path, window=4):
    if path.endswith(".elf"):
        with tempfile.TemporaryDirectory() as tmp:
            dis = os.path.join(tmp, "app.dis")
            with open(dis, "w", encoding="utf-8") as f:
                subprocess.run([objdump(), "-d", path], stdout=f, check=True)
            return scan(dis, window)
    return scan(path, window)


def report(sites):
    risky = [s for s in sites if s[7]]
    print("crash pattern scan: %d site(s) with a VFP instruction between, %d with VFP arithmetic" % (len(sites), len(risky)))
    for s in sites:
        print("  %s %08x %-24s .. %-10s .. %08x %-28s (+%d)  %s" % ("RISKY" if s[7] else "ok   ", s[0], s[1], s[2], s[3], s[4],
                                                                 s[5], s[6]))
    return risky


if __name__ == "__main__":
    a = sys.argv[1:]
    window = int(a[a.index("--window") + 1]) if "--window" in a else 4
    sys.exit(1 if report(scan_file(a[0], window)) else 0)
