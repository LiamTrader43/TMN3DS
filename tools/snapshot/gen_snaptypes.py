"""The snapshot's type table (source/snapshot.h): where each type the snapshot copies holds pointers, read from a build's
debug information, so a joining 3DS can turn the host's pointers into its own.

    py tools/snapshot/gen_snaptypes.py <binary> <out.inc> [<dump tool>]

<binary> is a build with -g: the 3DS game (TMN3DS.elf, read with devkitARM's arm-none-eabi-readelf) or the PC scene test
(read with MinGW's objdump). The types are the ones the source registers: SNAP_ALLOC(count, Type), SNAP_STATIC(var, Type)
and SNAP_TYPE(Type) anywhere in source/ and tools/scene_test/, and every struct they hold by value. Each type's entries
are runs of pointers (or of structs with pointers) at an offset; pointers in a union are only "maybe" pointers (the
other members share their bytes), translated only when they point into something the snapshot knows.

Run it again whenever a registered type changes: the game checks each registration's size against the table and stops
with a message when they differ.
"""
import os
import re
import subprocess
import sys
from collections import OrderedDict

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
REG_RE = re.compile(r"\b(?:SNAP_(?:STATIC|CALLOC|TRACK|TRACK_LINEAR|REALLOC|TYPE)|SCENE_OBJECTS_ALLOC)\s*\(")
BUILTIN = {"ptr", "raw", "T"}  # (snapshot.c's own: an array of pointers, plain data; T: the macros' own parameter)
ALIASES = {"bool": "_Bool"}  # (C's bool is a macro)

KIND_PTR, KIND_MAYBE = 1, 2


def last_argument(text, i):
    """The last top-level argument of the call whose "(" is at text[i - 1]"""
    depth, args, cur = 1, [], []
    while i < len(text) and depth:
        c = text[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
            if not depth:
                break
        if c == "," and depth == 1:
            args.append("".join(cur))
            cur = []
        else:
            cur.append(c)
        i += 1
    args.append("".join(cur))
    return args[-1].strip()


def registered_types():
    names = OrderedDict()
    sources = [os.path.join(ROOT, "source"), os.path.join(ROOT, "tools", "scene_test")]
    for d in sources:
        for f in sorted(os.listdir(d)):
            if not f.endswith((".c", ".h", ".inl")) or f.startswith("snaptypes") or f == "snapshot.h":
                continue
            text = open(os.path.join(d, f), encoding="utf-8", errors="replace").read()
            for m in REG_RE.finditer(text):
                n = last_argument(text, m.end())
                if re.fullmatch(r"(struct )?\w+", n) and n not in BUILTIN:
                    names[n] = True
    return list(names)


def dump(binary, tool):
    if not tool:
        if binary.lower().endswith(".elf"):
            tool = r"C:\devkitPro\devkitARM\bin\arm-none-eabi-readelf.exe"
        else:
            tool = r"C:\Program Files\JetBrains\CLion 2025.2.4\bin\mingw\bin\objdump.exe"
    args = [tool, "--debug-dump=info", binary] if "readelf" in tool else [tool, "--dwarf=info", binary]
    return subprocess.run(args, capture_output=True, text=True, errors="replace").stdout


DIE_RE = re.compile(r"^\s*<(\d+)><([0-9a-f]+)>: Abbrev Number: (\d+)(?: \((DW_TAG_\w+)\))?")
AT_RE = re.compile(r"^\s*<[0-9a-f]+>\s+(DW_AT_\w+)\s*:\s*(.*)$")


def parse(text):
    """DIEs by section offset: {tag, attrs, children}"""
    dies = {}
    stack = []
    cur = None
    ptr_size = 4
    for line in text.splitlines():
        if "Pointer Size:" in line:
            ptr_size = int(line.split(":")[1].strip())
            continue
        m = DIE_RE.match(line)
        if m:
            depth, off, tag = int(m.group(1)), int(m.group(2), 16), m.group(4)
            if not tag:  # (a null entry closes a children list)
                cur = None
                continue
            cur = {"tag": tag, "at": {}, "kids": [], "off": off, "ptr": ptr_size}
            dies[off] = cur
            del stack[depth:]
            if depth > 0 and len(stack) >= depth and stack[depth - 1] is not None:
                stack[depth - 1]["kids"].append(cur)
            while len(stack) < depth:
                stack.append(None)
            stack.append(cur)
            continue
        if cur is not None:
            a = AT_RE.match(line)
            if a:
                cur["at"][a.group(1)] = a.group(2).strip()
    return dies


def ref(v):
    m = re.search(r"<0x([0-9a-f]+)>", v or "")
    return int(m.group(1), 16) if m else None


def num(v):
    if v is None:
        return None
    m = re.search(r"DW_OP_plus_uconst: (\d+)", v)
    if m:
        return int(m.group(1))
    m = re.match(r"(0x[0-9a-f]+|-?\d+)", v)
    return int(m.group(1), 0) if m else None


def name_of(d):
    v = d["at"].get("DW_AT_name")
    if v is None:
        return None
    if "):" in v:  # ("(indirect string, offset: 0x..): name")
        v = v.split("):", 1)[1]
    return v.strip()


class Types:
    def __init__(self, dies):
        self.dies = dies
        self.by_name = {}  # typedef or tag name -> a complete DIE
        self.sizes = {}    # (and every size it has: two different types of one name can't be told apart)
        for d in dies.values():
            if d["tag"] == "DW_TAG_base_type" and name_of(d):
                self.by_name.setdefault(name_of(d), d)
            if d["tag"] in ("DW_TAG_typedef", "DW_TAG_structure_type", "DW_TAG_union_type"):
                n = name_of(d)
                if not n or "DW_AT_declaration" in d["at"]:
                    continue
                key = n if d["tag"] == "DW_TAG_typedef" else ("struct " if d["tag"] == "DW_TAG_structure_type" else "union ") + n
                self.by_name.setdefault(key, d)
                self.sizes.setdefault(key, set()).add(self.size(d) if d["tag"] != "DW_TAG_typedef" else None)
        self.table = OrderedDict()  # key -> {name, size, entries}
        self.order = []

    def strip(self, d):
        while d and d["tag"] in ("DW_TAG_typedef", "DW_TAG_const_type", "DW_TAG_volatile_type", "DW_TAG_restrict_type",
                                 "DW_TAG_atomic_type"):
            t = ref(d["at"].get("DW_AT_type"))
            d = self.dies.get(t) if t is not None else None
        if d and d["tag"] in ("DW_TAG_structure_type", "DW_TAG_union_type") and "DW_AT_declaration" in d["at"]:
            n = name_of(d)
            full = self.by_name.get(("struct " if d["tag"] == "DW_TAG_structure_type" else "union ") + (n or ""))
            if full:
                d = full
        return d

    def size(self, d):
        d = self.strip(d)
        if d is None:
            return 0
        if d["tag"] == "DW_TAG_pointer_type":
            return num(d["at"].get("DW_AT_byte_size")) or d["ptr"]
        if d["tag"] == "DW_TAG_array_type":
            n = 1
            for k in d["kids"]:
                if k["tag"] == "DW_TAG_subrange_type":
                    n *= self.count(k)
            return n * self.size(self.dies.get(ref(d["at"].get("DW_AT_type"))))
        return num(d["at"].get("DW_AT_byte_size")) or 0

    @staticmethod
    def count(sub):
        c = num(sub["at"].get("DW_AT_count"))
        if c is not None:
            return c
        u = num(sub["at"].get("DW_AT_upper_bound"))
        return u + 1 if u is not None else 0

    def is_data_pointer(self, d):
        d = self.strip(d)
        if not d or d["tag"] != "DW_TAG_pointer_type":
            return False
        t = ref(d["at"].get("DW_AT_type"))
        target = self.strip(self.dies.get(t)) if t is not None else None
        return not (target and target["tag"] == "DW_TAG_subroutine_type")  # (code: the same on every 3DS)

    def key(self, d):
        n = name_of(d)
        if n:
            return ("struct " if d["tag"] == "DW_TAG_structure_type" else "union ") + n
        # (anonymous: its layout)
        sig = [(name_of(k), num(k["at"].get("DW_AT_data_member_location")), self.size(self.dies.get(ref(k["at"].get("DW_AT_type")))))
               for k in d["kids"] if k["tag"] == "DW_TAG_member"]
        return "anon " + repr(sig)

    def compound(self, d, label):
        """The type table index of a struct or union (added with its entries), or -1 when it holds no pointers"""
        k = self.key(d)
        if k in self.table:
            return self.table[k]["index"]
        rec = {"name": label, "size": self.size(d), "entries": None, "index": len(self.order)}
        self.table[k] = rec
        self.order.append(rec)
        entries = []
        union = d["tag"] == "DW_TAG_union_type"
        for m in d["kids"]:
            if m["tag"] != "DW_TAG_member" or "DW_AT_bit_size" in m["at"]:
                continue
            off = num(m["at"].get("DW_AT_data_member_location")) or 0
            entries += self.member_entries(self.dies.get(ref(m["at"].get("DW_AT_type"))), off, union,
                                           label + "." + (name_of(m) or "?"))
        rec["entries"] = self.merge(entries)
        return rec["index"]

    def member_entries(self, t, off, maybe, label):
        t = self.strip(t)
        if t is None:
            return []
        kind = KIND_MAYBE if maybe else KIND_PTR
        if t["tag"] == "DW_TAG_pointer_type":
            return [(off, 1, 0, -1, kind)] if self.is_data_pointer(t) else []
        if t["tag"] in ("DW_TAG_structure_type", "DW_TAG_union_type"):
            sub = self.compound(t, label if not name_of(t) else name_of(t))
            if not self.order[sub]["entries"]:
                return []
            return [(off, 1, self.size(t), sub, kind)]
        if t["tag"] == "DW_TAG_array_type":
            n = 1
            for k in t["kids"]:
                if k["tag"] == "DW_TAG_subrange_type":
                    n *= self.count(k)
            el = self.strip(self.dies.get(ref(t["at"].get("DW_AT_type"))))
            if n == 0 or el is None:
                return []
            es = self.size(el)
            if el["tag"] == "DW_TAG_pointer_type":
                return [(off, n, es, -1, kind)] if self.is_data_pointer(el) else []
            if el["tag"] in ("DW_TAG_structure_type", "DW_TAG_union_type"):
                sub = self.compound(el, label if not name_of(el) else name_of(el))
                if not self.order[sub]["entries"]:
                    return []
                return [(off, n, es, sub, kind)]
            if el["tag"] == "DW_TAG_array_type":  # (more dimensions: inner rows one after another)
                inner = self.member_entries(el, 0, maybe, label)
                return [(off + i * es + e[0], e[1], e[2], e[3], e[4]) for i in range(n) for e in inner] if inner else []
        return []

    @staticmethod
    def merge(entries):
        # (a union's members at the same place: once; a "maybe" loses to a sure pointer)
        seen = OrderedDict()
        for e in sorted(entries):
            k = e[:4]
            if k in seen:
                seen[k] = min(seen[k], e[4])
            else:
                seen[k] = e[4]
        return [k + (v,) for k, v in seen.items()]


def main():
    binary, out = sys.argv[1], sys.argv[2]
    tool = sys.argv[3] if len(sys.argv) > 3 else None
    roots = os.environ["SNAP_ROOTS"].split(",") if os.environ.get("SNAP_ROOTS") else registered_types()
    dies = parse(dump(binary, tool))
    ty = Types(dies)
    missing = []
    root_index = OrderedDict()
    for r in roots:
        d = ty.by_name.get(ALIASES.get(r, r)) or ty.by_name.get("struct " + r)
        if d is not None and d["tag"] == "DW_TAG_typedef":
            sizes = {ty.size(x) for x in dies.values() if x["tag"] == "DW_TAG_typedef" and name_of(x) == r}
            if len(sizes) > 1:
                sys.exit("type %s has more than one definition (sizes %s): rename one" % (r, sorted(sizes)))
        s = ty.strip(d) if d else None
        if not s or s["tag"] not in ("DW_TAG_structure_type", "DW_TAG_union_type", "DW_TAG_base_type", "DW_TAG_enumeration_type",
                                     "DW_TAG_pointer_type"):
            missing.append(r)
            continue
        if s["tag"] in ("DW_TAG_structure_type", "DW_TAG_union_type"):
            i = ty.compound(s, r)
            root_index[r] = i
            ty.order[i]["name"] = r
        else:
            root_index[r] = ("scalar", ty.size(s), ty.is_data_pointer(s))
    if missing:  # (the other build's types: the game's or the PC test's own)
        print("not in %s (the other build's?): %s" % (os.path.basename(binary), ", ".join(missing)))
    lines = ["// Generated by tools/snapshot/gen_snaptypes.py from %s: the snapshot's types (see source/snapshot.h)."
             % os.path.basename(binary),
             "// Don't edit: run the script again when a registered type changes.", ""]
    for rec in ty.order:
        if rec["entries"]:
            lines.append("static const SnapPtr kP%d[] = { %s };" % (rec["index"], ", ".join(
                "{ %d, %d, %d, %d, %d }" % e for e in rec["entries"])))
    lines.append("")
    lines.append("const SnapType gSnapTypes[] = {")
    for rec in ty.order:
        n = len(rec["entries"] or [])
        lines.append('\t{ "%s", %d, %s, %d },' % (rec["name"].replace('"', "'")[:80], rec["size"],
                                                 "kP%d" % rec["index"] if n else "NULL", n))
    # (registered scalar types: no pointers, or one)
    for r, v in root_index.items():
        if isinstance(v, tuple):
            lines.append('\t{ "%s", %d, NULL, 0 },' % (r, v[1]))
    lines.append("};")
    lines.append("const int gSnapTypeCount = %d;" % (len(ty.order) + sum(isinstance(v, tuple) for v in root_index.values())))
    open(out, "w", newline="\n").write("\n".join(lines) + "\n")
    print("%s: %d registered types, %d with their nested ones, %d entries" % (
        out, len(roots), len(ty.order), sum(len(r["entries"] or []) for r in ty.order)))


if __name__ == "__main__":
    main()
