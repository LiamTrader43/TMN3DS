"""Reads TSCN scene traces written by TMNTExtract `scene` (SceneTrace.Recorder)."""
import lzma
import os
import struct


def open_trace(path):
    """A recording, or its xz-compressed copy (<path>.xz, as extracted/scene keeps them)"""
    if not os.path.exists(path) and os.path.exists(path + ".xz"):
        return lzma.open(path + ".xz", "rb")
    return open(path, "rb")


def read_string(f):
    # .NET BinaryWriter string: 7-bit encoded length, then UTF-8.
    n, shift = 0, 0
    while True:
        b = f.read(1)[0]
        n |= (b & 0x7F) << shift
        shift += 7
        if not b & 0x80:
            break
    return f.read(n).decode("utf-8")


def load(path):
    with open_trace(path) as f:
        magic, version = struct.unpack("<Ii", f.read(8))
        assert magic == 0x4E435354, "not a TSCN file"
        spawn = struct.unpack("<3f", f.read(12))
        nframes = struct.unpack("<i", f.read(4))[0]
        rows = []
        for _ in range(nframes):
            n = struct.unpack("<i", f.read(4))[0]
            rows.append(struct.unpack(f"<{n}f", f.read(4 * n)))
        ntypes = struct.unpack("<i", f.read(4))[0]
        types = [read_string(f) for _ in range(ntypes)]
    return version, spawn, rows, types


CHAR_FIELDS = ["id", "active", "x", "y", "z", "sx", "sy", "sz", "state", "anim", "frame", "flip", "hp", "attackState"]


def frames(path):
    """Yields (frame, header dict, [char dicts]) for a v1 trace."""
    version, spawn, rows, types = load(path)
    for i, r in enumerate(rows):
        head = dict(zip(["ax", "ay", "dx", "dy", "apx", "apy", "dpx", "dpy", "held", "pressed", "camx", "camy", "draws", "nchars"], r[:14]))
        chars = []
        n = int(head["nchars"])
        k = len(CHAR_FIELDS)
        for c in range(n):
            d = dict(zip(CHAR_FIELDS, r[14 + c * k: 14 + (c + 1) * k]))
            d["type"] = types[int(d["id"])]
            chars.append(d)
        yield i, head, chars


def load_rng(path):
    """Reads a TRNG draw log: returns ([(frame, site, value)], [site names])."""
    with open_trace(path) as f:
        magic, version = struct.unpack("<Ii", f.read(8))
        assert magic == 0x474E5254, "not a TRNG file"
        draws = []
        while True:
            fr = struct.unpack("<i", f.read(4))[0]
            if fr == -1:
                break
            site, value = struct.unpack("<iI", f.read(8))
            draws.append((fr, site, value))
        n = struct.unpack("<i", f.read(4))[0]
        sites = [read_string(f) for _ in range(n)]
    return draws, sites


HEAD2 = ["ax", "ay", "dx", "dy", "apx", "apy", "dpx", "dpy", "held", "pressed", "camx", "camy", "pathRatio", "camBlock",
         "cutscene", "freeze", "draws"]
CHAR2 = ["id", "active", "x", "y", "z", "sx", "sy", "sz", "mx", "my", "mz", "accx", "accy", "accz", "state", "spawnState",
         "anim", "frame", "flip", "hp", "attackState", "paused", "frozen", "body", "mask", "localTimer", "target", "slot",
         "visible", "delay"]


def frames2(path):
    """Yields (frame, header, [blocks], [chars]) for a v2 trace."""
    version, spawn, rows, types = load(path)
    assert version == 2
    for i, r in enumerate(rows):
        head = dict(zip(HEAD2, r[:len(HEAD2)]))
        k = len(HEAD2)
        nb = int(r[k]); k += 1
        blocks = []
        for _ in range(nb):
            b = dict(zip(["id", "state", "wave", "content"], r[k:k + 4])); k += 4
            b["name"] = types[int(b["id"])]
            blocks.append(b)
        nc = int(r[k]); k += 1
        chars = []
        for _ in range(nc):
            c = dict(zip(CHAR2, r[k:k + len(CHAR2)])); k += len(CHAR2)
            c["type"] = types[int(c["id"])]
            chars.append(c)
        yield i, head, blocks, chars


CHAR3 = CHAR2 + ["index"]


def frames3(path):
    """Yields (frame, header, [blocks], [wave objects], [chars]) for a v3 trace."""
    version, spawn, rows, types = load(path)
    assert version == 3
    for i, r in enumerate(rows):
        head = dict(zip(HEAD2, r[:len(HEAD2)]))
        k = len(HEAD2)
        nb = int(r[k]); k += 1
        blocks = []
        for _ in range(nb):
            b = dict(zip(["id", "state", "wave", "content"], r[k:k + 4])); k += 4
            b["name"] = types[int(b["id"])]
            blocks.append(b)
        nw = int(r[k]); k += 1
        wave = []
        for _ in range(nw):
            wave.append(dict(zip(["index", "active", "blocking"], r[k:k + 3]))); k += 3
        nc = int(r[k]); k += 1
        chars = []
        for _ in range(nc):
            c = dict(zip(CHAR3, r[k:k + len(CHAR3)])); k += len(CHAR3)
            c["type"] = types[int(c["id"])]
            chars.append(c)
        yield i, head, blocks, wave, chars
