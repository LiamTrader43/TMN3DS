"""Make the 3DS icon (icon.png, 48x48) from the game's own icon: Steam's (its client icon, 32x32, the best there
is), else the one in TMNT.exe (20x20). The Makefile uses icon.png when it's there (it's the game's art: never
committed).

Usage:
    py tools/make_icon.py <gameDir> <out.png> [steamDir]
"""
import io
import os
import re
import struct
import sys

from PIL import Image

RT_ICON, RT_GROUP_ICON = 3, 14
APP_ID = 1361510  # Shredder's Revenge on Steam


def resources(data):
    """{(type, id): bytes} of a PE file's resources (first language of each)."""
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[pe:pe + 4] == b"PE\0\0", "not a PE file"
    sections, opt_size = struct.unpack_from("<H12xH", data, pe + 6)
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    dirs = opt + (96 if magic == 0x10B else 112)
    rsrc_rva = struct.unpack_from("<I", data, dirs + 2 * 8)[0]
    sec = opt + opt_size
    table = [struct.unpack_from("<8xIIII", data, sec + 40 * i) for i in range(sections)]  # vsize, rva, rawsize, raw

    def offset(rva):
        for vsize, va, rawsize, raw in table:
            if va <= rva < va + max(vsize, rawsize):
                return raw + rva - va
        raise ValueError(f"rva {rva:x} not in a section")

    base = offset(rsrc_rva)

    def entries(off):
        named, ids = struct.unpack_from("<12xHH", data, base + off)
        for i in range(named + ids):
            name, target = struct.unpack_from("<II", data, base + off + 16 + 8 * i)
            yield name, target

    out = {}
    for rtype, t1 in entries(0):
        if not t1 & 0x80000000:
            continue
        for rid, t2 in entries(t1 & 0x7FFFFFFF):
            if not t2 & 0x80000000:
                continue
            for _, leaf in entries(t2 & 0x7FFFFFFF):
                rva, size = struct.unpack_from("<II", data, base + leaf)
                out.setdefault((rtype, rid), data[offset(rva):offset(rva) + size])
                break
    return out


def steam_icon(steam_dir):
    """Steam's client icon for the game (steam/games/<hash>.ico, the hash in its appinfo record), or None."""
    try:
        info = open(os.path.join(steam_dir, "appcache", "appinfo.vdf"), "rb").read()
        icons = set(f[:-4] for f in os.listdir(os.path.join(steam_dir, "steam", "games")) if f.endswith(".ico"))
    except OSError:
        return None
    key = struct.pack("<I", APP_ID)
    for m in re.finditer(re.escape(key), info):
        size = struct.unpack_from("<I", info, m.start() + 4)[0]
        block = info[m.start() + 8:m.start() + 8 + size]
        if not 0 < size < 1_000_000 or b"Shredder" not in block:
            continue
        for h in re.finditer(rb"[0-9a-f]{40}", block):
            if h.group().decode() in icons:
                return Image.open(os.path.join(steam_dir, "steam", "games", h.group().decode() + ".ico"))
    return None


def exe_icon(game_dir):
    data = open(os.path.join(game_dir, "TMNT.exe"), "rb").read()
    res = resources(data)
    groups = [v for (t, _), v in res.items() if t == RT_GROUP_ICON]
    assert groups, "TMNT.exe has no icon"
    group = groups[0]
    count = struct.unpack_from("<HHH", group, 0)[2]
    # GRPICONDIRENTRY: w, h, colors, reserved, planes, bpp, bytes, id. Rebuild an .ico of all of them for PIL.
    images = []
    for i in range(count):
        w, h, colors, _, planes, bpp, size, rid = struct.unpack_from("<BBBBHHIH", group, 6 + 14 * i)
        images.append((w, h, colors, planes, bpp, res[(RT_ICON, rid)]))
    ico = bytearray(struct.pack("<HHH", 0, 1, len(images)))
    offset = 6 + 16 * len(images)
    for w, h, colors, planes, bpp, blob in images:
        ico += struct.pack("<BBBBHHII", w, h, colors, 0, planes, bpp, len(blob), offset)
        offset += len(blob)
    for *_, blob in images:
        ico += blob
    return Image.open(io.BytesIO(bytes(ico)))


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    game_dir, out = sys.argv[1:3]
    steam_dir = sys.argv[3] if len(sys.argv) > 3 else r"C:\Program Files (x86)\Steam"
    icon, source = steam_icon(steam_dir), "Steam's"
    if icon is None:
        icon, source = exe_icon(game_dir), "TMNT.exe's"
    # Its largest size, scaled to the 3DS's 48x48.
    sizes = sorted(icon.info.get("sizes", {icon.size}), key=lambda s: s[0] * s[1])
    icon.size = sizes[-1]
    img = icon.convert("RGBA")
    if img.size != (48, 48):
        img = img.resize((48, 48), Image.LANCZOS)
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    img.save(out)
    print(f"{out}: from {source} {sizes[-1][0]}x{sizes[-1][1]} icon")


if __name__ == "__main__":
    main()
