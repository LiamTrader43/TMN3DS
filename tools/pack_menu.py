"""Pack a game menu (extracted/menu/<Name>.json from `TMNTExtract menu`) into romfs/menu/<Name>.mnu: its controls,
children flattened (their positions are already the screen's), with what drawing them needs.

Usage:
    py tools/pack_menu.py <menuJsonDir> <romfsDir> Name...

.mnu (little endian): "TMNU", u32 count, then per control (252 bytes): char name[32], type[24], font[24],
text[64] (English), overrideString[32]; f32 x, y, scale; i32 alignment (0 left, 1 centered, 2 right); u8 textColor[4],
outlineColor[4], innerOutlineColor[4], outerOutlineColor[4], textColor2[4], boxColor[4]; i32 box[4]; i32 visible;
f32 dropShadowOffset[2]; u8 dropShadowColor[4]; i32 parent (the control's index, -1: none; a hidden control hides its
children).
"""
import json
import os
import struct
import sys

ALIGN = {"Left": 0, "Centered": 1, "Center": 1, "Right": 2}


def s(v, n, field):
    b = (v or "").encode("utf-8")
    assert len(b) < n, f"{field}: {v!r} too long"
    return b + b"\0" * (n - len(b))


def rgba(v):
    return struct.pack("<4B", *(v or [0, 0, 0, 0]))


def flatten(o, out, parent=-1):
    index = len(out)
    out.append((o, parent))
    for c in o.get("children", []):
        flatten(c, out, index)


def text_of(o):
    t = o.get("Text") or o.get("Title")
    return t["text"] if isinstance(t, dict) else ""


def pack_menu(json_dir, romfs_dir, name):
    controls = []
    for o in json.load(open(os.path.join(json_dir, name + ".json"), encoding="utf-8")):
        flatten(o, controls)
    out = bytearray(b"TMNU" + struct.pack("<I", len(controls)))
    for o, parent in controls:
        pos = o.get("Position") or [0, 0, 0]
        align = o.get("TextAlignement") or o.get("Alignment") or "Left"
        rec = (s(o.get("Name"), 32, "name") + s(o["type"], 24, "type") + s(o.get("TextFont"), 24, "font") +
               s(text_of(o), 64, "text") + s(o.get("OverrideString"), 32, "override") +
               struct.pack("<3fi", pos[0], pos[1], o.get("Scale") or 1, ALIGN.get(align, 0)) +
               rgba(o.get("TextColor")) + rgba(o.get("OutlineColor")) + rgba(o.get("InnerOutlineColor")) +
               rgba(o.get("OuterOutlineColor")) + rgba(o.get("TextColor2", [255, 255, 255, 255])) + rgba(o.get("Color")) +
               struct.pack("<4i", *[int(v) for v in (o.get("Dimensions") or [0, 0, 0, 0])]) +
               struct.pack("<i", 1 if o.get("Visible", True) else 0) +
               struct.pack("<2f", *(o.get("DropShadowOffset") or [0, 0])) + rgba(o.get("DropShadowColor")) +
               struct.pack("<i", parent))
        assert len(rec) == 252
        out += rec
    os.makedirs(os.path.join(romfs_dir, "menu"), exist_ok=True)
    with open(os.path.join(romfs_dir, "menu", name + ".mnu"), "wb") as f:
        f.write(out)
    print(f"menu/{name}.mnu: {len(controls)} controls")


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    json_dir, romfs_dir = sys.argv[1:3]
    for name in sys.argv[3:]:
        pack_menu(json_dir, romfs_dir, name)


if __name__ == "__main__":
    main()
