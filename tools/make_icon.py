"""Make the 3DS icon (48x48 PNG) from the game's own icon, the one in its TMNT.exe. The PNG is build output (never
committed: it's the game's art); the Makefile runs this when it's missing.

Usage:
    py tools/make_icon.py <gameDir> <out.png>
"""
import io
import os
import struct
import sys

from PIL import Image

RT_ICON, RT_GROUP_ICON = 3, 14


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


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    game_dir, out = sys.argv[1:3]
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
    icon = Image.open(io.BytesIO(bytes(ico)))
    # The largest one, scaled down to the 3DS's 48x48.
    sizes = sorted(icon.info.get("sizes", {icon.size}), key=lambda s: s[0] * s[1])
    icon.size = sizes[-1]
    img = icon.convert("RGBA")
    if img.size != (48, 48):
        img = img.resize((48, 48), Image.LANCZOS)
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    img.save(out)
    print(f"{out}: from TMNT.exe's {sizes[-1][0]}x{sizes[-1][1]} icon")


if __name__ == "__main__":
    main()
