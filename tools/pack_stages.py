"""Pack exported stage scenes into .stg files plus their image sheets (see include/stage_format.h).

Usage:
    py tools/pack_stages.py <gameDir> <stageJsonDir> <romfsDir> [filter...] [--shard i/N]

Static images are cut at 1:1 from the game's textures (honoring crop rectangles) and packed per stage.
Decorative animations play from per-stage copies of their animation sets holding only the animations
the stage uses (a prop often uses one animation of a large set), packed like pack_anims.py does from
the exported animation JSON next to the stage JSON (<stageJsonDir>/../anims).

The stage's sheets are index sheets with palettes of their own colors (sheets.py's Atlas palettize).

Where the stage's intro cutscene leaves the first player (TMNTExtract intros, <stageJsonDir>/../intros.json)
is added as an object of type "IntroPlayerStart"; see stage_format.h.
"""
import json
import os
import struct
import sys

import numpy as np

import xnb
from pack_anims import pack_set
from sheets import Atlas, Strings

FLIP_H, FLIP_V, TRANSLUCENT, START_OFF, RANDOM_FRAME = 1, 2, 4, 8, 16
SPEED_MODIFIER_TILES = (11, 12, 19, 20)  # CollisionMaskData.TILE_SPEED_MODIFIERS (physics.c speedModifier)


def decor_set_path(stage_rel, game_path):
    """Game animation set path -> the stage's own trimmed copy of it."""
    rel = game_path.replace("\\", "/").replace("2d/Animations/", "")
    return os.path.splitext(stage_rel)[0] + "_decor/" + rel + ".anm"


def pack_decor_sets(used, anim_json_dir, content_dir, romfs_dir):
    """Packs each set the stage's decorations use with only the animations they play.

    used: {packed path: (game set path, {lowercase animation names})}. The set's first animation is
    always kept first, since a decoration with no (or an unknown) animation name plays it.
    """
    tex_cache = {}
    for out_rel, (game_path, names) in used.items():
        src = os.path.join(anim_json_dir, game_path.replace("\\", "/") + ".json")
        doc = json.load(open(src, encoding="utf8"))
        anims = doc["animations"]
        doc["animations"] = [a for i, a in enumerate(anims) if i == 0 or a["name"].lower() in names]
        os.makedirs(os.path.dirname(os.path.join(romfs_dir, out_rel)), exist_ok=True)
        pack_set(doc, content_dir, romfs_dir, out_rel, tex_cache)


def strip_array(values, dtype):
    """A heightmap array as stage_format.h stores it: its distinct strips of 32 cells (none for an empty array)"""
    arr = np.array(values, dtype=dtype)
    if not arr.size:
        return struct.pack("<I", 0)
    n = -(-arr.size // 32)
    pad = np.zeros(n * 32, dtype)
    pad[:arr.size] = arr
    strips, place = np.unique(pad.reshape(n, 32), axis=0, return_inverse=True)
    if len(strips) > 0xFFFF:
        raise ValueError("heightmap: too many distinct strips")
    out = struct.pack("<I", len(strips)) + place.reshape(-1).astype("<u2").tobytes()
    out += bytes(-len(out) % 4)
    data = strips.astype(np.dtype(dtype).newbyteorder("<")).tobytes()
    return out + data + bytes(-len(data) % 4)


def pack_stage(doc, content_dir, romfs_dir, out_rel, anim_json_dir, intro):
    priorities = doc["priorities"]
    prio_index = {p["name"]: i for i, p in enumerate(priorities)}
    default_prio = prio_index["Default"]
    prio = lambda name: prio_index.get(name, default_prio)

    atlas = Atlas(palettize=True)
    textures = {}
    image_index = {}   # (texture, crop) -> image number
    image_pieces = []  # per image: (list of (key, x, y), w, h)
    for t in doc["textures"]:
        crop = tuple(int(v) for v in t["crop"])
        key = (t["texture"], crop)
        if key in image_index:
            continue
        if t["texture"] not in textures:
            path = os.path.join(content_dir, t["texture"].replace("\\", os.sep) + ".zxnb")
            textures[t["texture"]] = xnb.load_texture(path)
        tex = textures[t["texture"]]
        x, y, w, h = crop
        if w == 0 or h == 0:  # the engine treats an empty crop as the whole texture
            x, y, h, w = 0, 0, *tex.shape[:2]
        image_index[key] = len(image_pieces)
        image_pieces.append((atlas.add(tex[y:y + h, x:x + w], 0, 0), w, h))
    sheet_files = atlas.write(romfs_dir, os.path.splitext(out_rel)[0])

    strings = Strings()
    sheet_offs = [strings.add(s) for s in sheet_files]
    pieces, images = [], []
    for pcs, w, h in image_pieces:
        images.append((len(pieces), len(pcs), w, h))
        pieces += [atlas.piece(*p) for p in pcs]

    def flags(o, common):
        f = (FLIP_H if o.get("flipH") else 0) | (FLIP_V if o.get("flipV") else 0)
        f |= TRANSLUCENT if o.get("translucent") else 0
        f |= START_OFF if not common["startActive"] or not o.get("startVisible", True) else 0
        f |= RANDOM_FRAME if o.get("randomFrame") else 0
        return f

    sprites = []
    for t in doc["textures"]:
        c = t["common"]
        img = image_index[(t["texture"], tuple(int(v) for v in t["crop"]))]
        sprites.append((img, *c["pos"], *t["origin"], *t["parallax"], prio(c["priority"]), flags(t, c), 0, *t["color"]))

    anim_sets = []
    anims = []
    used = {}
    for a in doc["anims"]:
        c = a["common"]
        if not a["set"]:
            continue
        path = decor_set_path(out_rel, a["set"])
        if path not in anim_sets:
            anim_sets.append(path)
        used.setdefault(path, (a["set"], set()))[1].add(a["anim"].lower())
        anims.append((anim_sets.index(path), max(0, a["initialFrame"]), strings.add(a["anim"]), *c["pos"],
                      *a["parallax"], prio(c["priority"]), flags(a, c), palette_row(a, anim_json_dir) & 0xFF,
                      (named_texture(a, anim_json_dir) or 0) & 0xFF, *a["color"]))

    objects = [(strings.add(o["type"]), strings.add(o["name"]), *o["pos"], prio(o["priority"]),
                0 if o["startActive"] else START_OFF, 0) for o in doc["objects"]]
    if intro and intro.get("player0End"):
        objects.append((strings.add("IntroPlayerStart"), strings.add(intro["cutscene"]), *intro["player0End"],
                        default_prio, 0, 0))

    prio_recs = [(strings.add(p["name"]), 1 if p["background"] else 0) for p in priorities]
    anim_set_offs = [strings.add(p) for p in anim_sets]
    music, music_intro = strings.add(doc["music"]), strings.add(doc["musicIntro"])

    hm = doc.get("heightmap") or {"width": 0, "height": 0, "tileSize": 8, "heights": [], "flags": []}
    path = doc.get("cameraPath") or []
    w, h = (int(v) for v in doc["playfieldSize"])
    # Tile ids only matter for the speed-modifier (conveyor) tiles: without any, none (no memory)
    ids = list(hm.get("tileIds", [0] * len(hm["heights"])))
    has_ids = any(i in SPEED_MODIFIER_TILES for i in ids)
    out = bytearray(struct.pack("<IHHHHIIIIIIHH4BIIHHHHHH", 0x47545354, 5, len(sheet_files), len(prio_recs),
                                len(anim_sets), len(images), len(pieces), len(sprites), len(anims), len(objects),
                                len(strings.blob), w, h, *doc["backgroundColor"], music, music_intro,
                                hm["width"], hm["height"], hm["tileSize"], len(path), len(atlas.palettes), 0))
    for off in sheet_offs:
        out += struct.pack("<I", off)
    if atlas.palettes:
        for colors in atlas.palettes:
            table = np.zeros((256, 4), np.uint8)
            table[1:1 + len(colors)] = colors
            out += table.tobytes()
        groups = bytes(atlas.sheet_groups)
        out += groups + bytes(-len(groups) % 4)
    for p in prio_recs:
        out += struct.pack("<IB3x", *p)
    for off in anim_set_offs:
        out += struct.pack("<I", off)
    for i in images:
        out += struct.pack("<IHHHH", i[0], i[1], 0, i[2], i[3])
    for p in pieces:
        out += struct.pack("<HHHHHhhH", *p, 0)
    for s in sprites:
        out += struct.pack("<IfffffffBBH4B", *s)
    for a in anims:
        out += struct.pack("<HHIfffffBBBB4B", *a)
    for o in objects:
        out += struct.pack("<IIfffBBH", *o)
    cells = len(hm["heights"])
    out += strip_array(hm["heights"], np.int16)
    out += strip_array(hm["flags"], np.uint16)
    out += strip_array(hm.get("pitHeights", [0] * cells), np.int16)
    out += strip_array(hm.get("tileMasks", [0] * cells), np.uint16)
    out += strip_array(hm.get("tileMasksFlipped", [0] * cells), np.uint16)
    out += strip_array(ids if has_ids else [], np.uint8)
    for x, y in path:
        out += struct.pack("<ff", x, y)
    out += strings.blob
    os.makedirs(os.path.dirname(os.path.join(romfs_dir, out_rel)), exist_ok=True)
    with open(os.path.join(romfs_dir, out_rel), "wb") as f:
        f.write(out)
    pack_decor_sets(used, anim_json_dir, content_dir, romfs_dir)
    return len(sprites), len(anims), len(objects), len(sheet_files), atlas.pixels(), anim_sets


def take_shard(argv):
    """--shard i/N in argv (taken out): only every Nth of the sets, from the ith (several processes packing at once,
    as tools/build_romfs.py runs them); (0, 1) without it"""
    if "--shard" in argv:
        k = argv.index("--shard")
        i, n = (int(v) for v in argv[k + 1].split("/"))
        del argv[k:k + 2]
        return i, n
    return 0, 1


def named_texture(a, anim_json_dir):
    """BasicAnimatedGameObject.ResetPalette's CurrentPalette (PaletteID.GetPaletteID): the named texture's index in its
    set when the set has it (a multi-texture set's variant, a paletted one's row), else None"""
    name = a.get("paletteName")
    if name:
        p = os.path.join(anim_json_dir, *a["set"].replace("\\", "/").split("/")) + ".json"
        if os.path.exists(p):
            textures = json.load(open(p, encoding="utf-8")).get("textures") or []
            if name in textures:
                return textures.index(name)
    return None


def palette_row(a, anim_json_dir):
    """Its palette row: CurrentPalette's when it names one of its set's textures, else its ShaderPaletteIndex"""
    named = named_texture(a, anim_json_dir)
    return max(0, a["palette"]) if named is None else named


def main():
    shard, shards = take_shard(sys.argv)
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    game_dir, json_dir, romfs_dir = sys.argv[1:4]
    filters = [f.lower() for f in sys.argv[4:]]
    content_dir = os.path.join(game_dir, "Content")
    anim_json_dir = os.path.join(os.path.dirname(os.path.abspath(json_dir)), "anims")
    intros = json.load(open(os.path.join(os.path.dirname(os.path.abspath(json_dir)), "intros.json"), encoding="utf8"))
    failures = []
    count = 0
    for root, _, files in os.walk(json_dir):
        for name in sorted(files):
            path = os.path.join(root, name)
            rel = os.path.relpath(path, json_dir).replace("\\", "/")
            if not name.endswith(".json") or (filters and not any(f in rel.lower() for f in filters)):
                continue
            count += 1
            if (count - 1) % shards != shard:
                continue
            doc = json.load(open(path, encoding="utf8"))
            out_rel = "stage/" + rel[:-5].replace("2d/Level/Scene2d/", "") + ".stg"
            os.makedirs(os.path.dirname(os.path.join(romfs_dir, out_rel)), exist_ok=True)
            try:
                sprites, anims, objects, sheets, px, sets = pack_stage(doc, content_dir, romfs_dir, out_rel, anim_json_dir,
                                                                       intros.get(rel[:-5].replace("/", "\\")))
            except Exception as e:
                failures.append(out_rel)
                print(f"{out_rel}: ERROR {type(e).__name__}: {e}", flush=True)
                continue
            missing = [s for s in sets if not os.path.exists(os.path.join(romfs_dir, s))]
            print(f"{out_rel}: {sprites} sprites, {anims} anims, {objects} objects, {sheets} sheets, "
                  f"{px / 1e6:.2f} Mpx, {len(sets)} anim sets" + (f", MISSING {missing}" if missing else ""),
                  flush=True)
    if failures:
        sys.exit(f"{len(failures)} stage(s) failed: {', '.join(failures)}")


if __name__ == "__main__":
    main()
