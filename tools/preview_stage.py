"""Render a packed stage (.stg) to a PNG, reading only TMN3DS's packed data, to check the packers.

Usage:
    py tools/preview_stage.py <romfsDir> <stage .stg path relative to romfs> <out.png> [scale]

Needs the sheet PNGs, so pack with KEEP_PNG=1. Parallax is ignored (the whole stage is shown at once),
and animations show their first frame.
"""
import os
import struct
import sys

import numpy as np
from PIL import Image


def cstr(blob, off):
    return blob[off:blob.index(b"\0", off)].decode()


def read_stage(data):
    hdr = struct.unpack_from("<IHHHHIIIIIIHH4BIIHHHH", data, 0)
    (magic, ver, nsheet, nprio, nset, nimg, npiece, nspr, nanim, nobj, nstr, pw, ph, *rest) = hdr
    bg, music, intro = rest[:4], rest[4], rest[5]
    hm_w, hm_h, hm_tile, npath = rest[6:10]
    assert magic == 0x47545354 and ver == 3, "not a v3 .stg"
    o = 60
    take = lambda fmt, n: [struct.unpack_from(fmt, data, o + i * struct.calcsize(fmt)) for i in range(n)]
    sheets = take("<I", nsheet); o += 4 * nsheet
    prios = take("<IB3x", nprio); o += 8 * nprio
    sets = take("<I", nset); o += 4 * nset
    images = take("<IHHHH", nimg); o += 12 * nimg
    pieces = take("<HHHHHhhH", npiece); o += 16 * npiece
    sprites = take("<IfffffffBBH4B", nspr); o += 40 * nspr
    anims = take("<HHIfffffBBBB4B", nanim); o += 36 * nanim
    objects = take("<IIfffBBH", nobj); o += 24 * nobj
    heights = struct.unpack_from(f"<{hm_w * hm_h}h", data, o); o += 2 * hm_w * hm_h
    hm_flags = struct.unpack_from(f"<{hm_w * hm_h}H", data, o); o += 2 * hm_w * hm_h
    o += 3 * 2 * hm_w * hm_h  # pit heights, tile flags, flipped tile flags
    path = take("<ff", npath); o += 8 * npath
    strings = data[o:o + nstr]
    assert o + nstr == len(data), f"size mismatch {o + nstr} != {len(data)}"
    s = lambda off: cstr(strings, off)
    return dict(size=(pw, ph), bg=bg, music=s(music), intro=s(intro), sheets=[s(x[0]) for x in sheets],
                prios=[(s(p[0]), p[1]) for p in prios], sets=[s(x[0]) for x in sets], images=images,
                pieces=pieces, sprites=sprites, anims=[(a, s(a[2])) for a in anims], objects=[(s(o[0]), s(o[1]), o[2:5]) for o in objects],
                heightmap=(hm_w, hm_h, hm_tile, heights, hm_flags), path=path)


def read_anm_first_frames(romfs, rel):
    """Returns ({anim name: [(sheet img, piece)]}, sheet images) for frame 0 of each animation."""
    data = open(os.path.join(romfs, rel), "rb").read()
    (magic, ver, nsheet, prows, _, nvar, nanim, nframe, npiece, nbox, nanch, nmsg, nstr) = \
        struct.unpack_from("<IHHHHHHIIIIII", data, 0)
    o = 40
    sheet_offs = struct.unpack_from(f"<{nsheet}I", data, o); o += 4 * nsheet
    pal = np.frombuffer(data, np.uint8, prows * 1024, o).reshape(prows, 256, 4) if prows else None
    o += prows * 1024
    fimg = [struct.unpack_from("<IHH", data, o + 8 * i) for i in range(nvar * nframe)]; o += 8 * nvar * nframe
    anims = [struct.unpack_from("<IIHH", data, o + 12 * i) for i in range(nanim)]; o += 12 * nanim
    o += 32 * nframe
    pieces = [struct.unpack_from("<HHHHHhhH", data, o + 16 * i) for i in range(npiece)]; o += 16 * npiece
    o += 12 * nbox + 12 * nanch + 8 * nmsg
    strings = data[o:o + nstr]
    sheets = []
    for off in sheet_offs:
        img = np.array(Image.open(os.path.join(romfs, cstr(strings, off)[:-4] + ".png")).convert("RGBA"))
        sheets.append(pal[min(1, prows - 1)][img[..., 0]] if pal is not None else img)
    out = {}
    for name_off, first, count, _ in anims:
        pf, pc, _ = fimg[first]
        out[cstr(strings, name_off)] = [] if pf == 0xFFFFFFFF else pieces[pf:pf + pc]
    return out, sheets


def blit(canvas, img, x, y, flip_h=False):
    if flip_h:
        img = img[:, ::-1]
    h, w = img.shape[:2]
    x0, y0 = max(0, x), max(0, y)
    x1, y1 = min(canvas.shape[1], x + w), min(canvas.shape[0], y + h)
    if x1 <= x0 or y1 <= y0:
        return
    src = img[y0 - y:y1 - y, x0 - x:x1 - x].astype(np.float32) / 255
    dst = canvas[y0:y1, x0:x1]
    a = src[..., 3:4]
    dst[..., :3] = src[..., :3] * a + dst[..., :3] * (1 - a)


def main():
    romfs, stg_rel, out_png = sys.argv[1:4]
    scale = float(sys.argv[4]) if len(sys.argv) > 4 else 0.5
    st = read_stage(open(os.path.join(romfs, stg_rel), "rb").read())
    sheets = [np.array(Image.open(os.path.join(romfs, p[:-4] + ".png")).convert("RGBA")) for p in st["sheets"]]
    w, h = st["size"]
    canvas = np.zeros((h, w, 4), np.float32)
    canvas[..., :3] = np.array(st["bg"][:3]) / 255
    canvas[..., 3] = 1

    draws = []  # (priority, sort y, draw fn)
    for spr in st["sprites"]:
        img_i, x, y, z, ox, oy, _, _, prio, flags, _, *color = spr
        pf, pc, _, iw, ih = st["images"][img_i]
        left, top = round(x - ox), round(y - oy)

        def draw(pf=pf, pc=pc, iw=iw, left=left, top=top, flip=flags & 1):
            for s, sx, sy, pw_, ph_, offx, offy, _ in st["pieces"][pf:pf + pc]:
                px = iw - (offx + pw_) if flip else offx
                blit(canvas, sheets[s][sy:sy + ph_, sx:sx + pw_], left + px, top + offy, flip)
        draws.append((prio, y, draw))

    sets = {}
    for a, anim_name in st["anims"]:
        set_i, _, _, x, y, z, _, _, prio, flags, *_ = a
        path = st["sets"][set_i]
        if path not in sets:
            sets[path] = read_anm_first_frames(romfs, path) if os.path.exists(os.path.join(romfs, path)) else ({}, [])
        frames, asheets = sets[path]

        def draw(pieces=frames.get(anim_name, []), asheets=asheets, x=x, y=y, flip=flags & 1):
            for s, sx, sy, pw_, ph_, offx, offy, _ in pieces:
                px = round(x - offx - pw_) if flip else round(x + offx)
                blit(canvas, asheets[s][sy:sy + ph_, sx:sx + pw_], px, round(y + offy), flip)
        draws.append((prio, y, draw))

    for prio, _, draw in sorted(draws, key=lambda d: (d[0], d[1] if not st["prios"][d[0]][1] else 0)):
        draw()
    img = Image.fromarray((canvas * 255).astype(np.uint8))
    if scale != 1:
        img = img.resize((int(w * scale), int(h * scale)), Image.NEAREST)
    img.convert("RGB").save(out_png)
    print(f"{stg_rel}: {w}x{h}, {len(st['sprites'])} sprites, {len(st['anims'])} anims, music {st['music']}")


if __name__ == "__main__":
    main()
