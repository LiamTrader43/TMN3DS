"""Pack exported animation sets into 3DS sprite sheets (.t3x) and .anm files (see include/anim_format.h).

Usage:
    py tools/pack_anims.py <gameDir> <animJsonDir> <romfsDir> [filter...] [--shard i/N]

Each animation set gets its own sheets so the runtime can load and unload it as a unit. Frames are cut
from the game's atlases at 1:1 scale, then trimmed, deduplicated, split and packed (see sheets.py).

Sets with a shader palette (characters) store the atlas red channel, which is a palette index, in L8
sheets plus the palette rows. Other sets' sheets become index sheets too, with palettes of their own colors (see
sheets.py's Atlas palettize). The runtime draws an index sheet through its palette (pal.c).
"""
import glob
import json
import math
import os
import re
import struct
import sys

import numpy as np

import xnb
from sheets import Atlas, Strings

# Effects drawn from a character's own set (FX objects whose AnimationSet is a player's: Donatello's and Usagi's
# super flying kick zip and sonic boom, Splinter's zip, which Casey's pool uses too). They're drawn in the effects
# palette row, not the player's, so from the whole set they'd load a second copy of every sheet; their animations
# get a small set of their own instead, <Name>FX.anm next to the character's (see effect_subset_path).
EFFECT_SUBSETS = {
    "2d/Animations/Players/Donatello/Donatello": ["SpecialflyingkickvfxZip", "SpecialflyingkickvfxSonicboom"],
    "2d/Animations/Players/Usagi/Usagi": ["SpecialflyingkickvfxZip", "SpecialflyingkickvfxSonicboom"],
    "2d/Animations/Players/Splinter/Splinter": ["SpecialFlyingKickvfxZip"],
}


# Sets each of whose animations is used alone (one per character): every animation gets sheets of its own, so
# loading one doesn't load the others'. The special attack's spark: one animation per character.
# The playable characters' animations of moves the port doesn't play (keep in step with game.c's
# unportedPlayerAnim): Radical Mode, and the co-op ones (reviving, the team attacks)
UNPORTED_PLAYER_ANIMS = re.compile(r"^(radicalmode|revive|sandwichattack|tubularspin|homerunswing)", re.I)

# Animations of a packed set that the only stage loading it whole never plays (the others load their own trimmed
# copies): their own sheets, after the others, flagged TANM_ANIM_APART so the preload leaves them out. Krang's:
# Stage 15 (its fight and cutscenes, both oracle recordings' plays, the level's and the stage's names) plays none
# of these; they're other stages' cutscene poses.
APART_ANIMS = {
    "anim/Bosses/Krang/Krang.anm": {
        "buzzercarry", "legscarry", "hoverdiscblabber", "hoverdiscteleport", "hoverdiscdiagonal", "unitglass",
        "unitglasslaughloop", "awake", "falling", "fallinghead", "legs", "torsoidle", "torsorun", "torsosurprised",
    },
}
TANM_ANIM_APART = 4

SHEET_PER_ANIM = {"2d/Animations/FX/Attack/Attack", "2d/Animations/Cutscene/BossBanners/BossBanners"}

# Animations cut their own way, per set: (its animations, lowercase; their cell (Atlas.add's: > 0 smaller cells than
# the rest, < 0 a fixed grid); a palette of their own). Survival backdrops, the most memory of their dimensions:
# - the winter bridge's snow: four quarters of the screen, 273 frames each, 3 colors, ~2% of its pixels visible: 16.7 M
#   sheet pixels in 16-pixel cells (L8, with the bridge's colors), 4.4 M in 8-pixel ones, on L4 sheets of their own
#   (the set 18.2 MB -> 2.8 MB of graphics memory; its pieces about 1 MB more of the heap, ~86 a frame instead of ~30);
# - the elevator's wall: 146 frames of 273 x 294, much alike: 32-pixel tiles, the same ones kept once (the set 16 MB
#   -> about 5 MB; ~90 pieces a frame).
SPARSE_ANIMS = {
    "anim/BG/Survival/Edo/BridgeWinter/BridgeWinter.anm": (
        {"snowtopleft", "snowtopright", "snowbottomleft", "snowbottomright"}, 8, True),
    "anim/BG/Survival/SciFi/Elevator/Elevator.anm": ({"scroll"}, -32, False),
}


def effect_subset_path(set_path):
    """The romfs path of a set's effects-only subset (None if it has none). set_path: the game's AnimationSet."""
    key = set_path.replace("\\", "/")
    if key not in EFFECT_SUBSETS:
        return None
    return "anim/" + key.replace("2d/Animations/", "") + "FX.anm"


def load_palette(src_dir, doc, textures):
    """Returns (palette, index textures) for a paletted set, with index 0 remapped to mean transparent."""
    palette = xnb.load_texture(os.path.join(src_dir, doc["palette"] + ".zxnb"))
    clear = (palette[..., 3] == 0).all(axis=0)  # indices transparent in every palette row
    if not clear.any():
        raise ValueError(f"{doc['source']}: palette has no transparent index")
    # Index 0 must mean transparent. A few palettes (e.g. M3) use another index for that, so swap.
    remap = np.arange(256, dtype=np.uint8)
    remap[clear[:256]] = 0
    if not clear[0]:
        swap = int(np.flatnonzero(clear)[0])
        remap[0] = swap
        palette = np.array(palette)
        palette[:, [0, swap]] = palette[:, [swap, 0]]
    return palette, [None if t is None else remap[t[..., 0]] for t in textures]


def pack_set(doc, content_dir, romfs_dir, out_rel, tex_cache, effects=False, keep=None):
    """Packs a set to romfs_dir/out_rel and its sheets.
    keep: the animations (lowercase names) a level's copy of a set is for: the others' frames go on sheets after
    theirs, flagged TANM_ANIM_APART (loaded only if they're ever drawn)."""
    src_dir = os.path.dirname(os.path.join(content_dir, doc["source"]))
    textures = []
    for name in doc["textures"]:
        path = os.path.join(src_dir, name + ".zxnb")
        if path not in tex_cache:
            tex_cache.clear()  # atlases are big; keep only the current set's
            tex_cache[path] = xnb.load_texture(path) if os.path.exists(path) else None
        textures.append(tex_cache[path])
    palette = None
    if doc["palette"]:
        palette, textures = load_palette(src_dir, doc, textures)
    base = max(1, doc["baseTextureCount"])
    variants = max(1, len(textures) // base)

    frames = [fr for anim in doc["animations"] for fr in anim["frames"]]
    # Effect sets load their sheets as their animations are first drawn (one effect often plays only a few of a
    # big set's animations): keep each animation's frames together.
    own_sheets = os.path.splitext(doc["source"].replace("\\", "/"))[0] in SHEET_PER_ANIM
    by_anim = effects or own_sheets or "/FX/" in doc["source"].replace("\\", "/")
    frame_group = [i for i, anim in enumerate(doc["animations"]) for _ in anim["frames"]]
    # A playable character's moves the port doesn't play (Radical Mode, the co-op ones: game.c's
    # unportedPlayerAnim, which leaves them out of the preload): their own sheets, after the others
    players = "/actor2d/player/" in doc["source"].replace("\\", "/").lower() or out_rel.startswith("anim/Players/")
    apart = APART_ANIMS.get(out_rel, set())
    rare_anim = [(players and bool(UNPORTED_PLAYER_ANIMS.match(anim["name"]))) or anim["name"].lower() in apart
                 or (keep is not None and anim["name"].lower() not in keep) for anim in doc["animations"]]
    rare = [rare_anim[i] for i, anim in enumerate(doc["animations"]) for _ in anim["frames"]]
    # (the others' frames added first: a piece they share stays on the others' sheets)
    order = sorted(range(len(frames)), key=lambda fi: rare[fi])
    sparse_names, sparse_cell, sparse_palette = SPARSE_ANIMS.get(out_rel, (set(), 0, False))
    sparse = [anim["name"].lower() in sparse_names for anim in doc["animations"] for _ in anim["frames"]]

    def layout(cell):
        atlas = Atlas(indexed=palette is not None, sheet_per_group=own_sheets, apart=(-1,), palettize=True)
        frame_pieces = [None] * (variants * len(frames))  # per (variant, frame): list of (key, offX, offY)
        for v in range(variants):
            for fi in order:
                fr = frames[fi]
                x, y, w, h = fr["rect"]
                ti = v * base + fr["tex"]
                tex = textures[ti] if ti < len(textures) else textures[0]
                pieces = []
                if w > 0 and h > 0 and tex is not None:
                    pieces = atlas.add(tex[y:y + h, x:x + w], round(fr["pos"][0]), round(fr["pos"][1]),
                                       -1 if rare[fi] else frame_group[fi] if by_anim else 0,
                                       sparse_cell if sparse[fi] else cell, 1 if sparse[fi] and sparse_palette else 0)
                frame_pieces[v * len(frames) + fi] = pieces
        return atlas, frame_pieces

    # Only a frame's visible 16-pixel cells are kept, as a few pieces per frame: effects are mostly empty space,
    # and characters and scenery need 30-90% less sheet space. (Whole frames when that packs smaller.)
    atlas, frame_pieces = layout(16 if by_anim else int(os.environ.get("ANIM_CELL", "16")))
    if not by_anim:
        whole = layout(0)
        if whole[0].sheet_area() < atlas.sheet_area():
            atlas, frame_pieces = whole
    # (Drop sheets left from an earlier packing of this set, which may have had more.)
    for old in glob.glob(glob.escape(os.path.join(romfs_dir, os.path.splitext(out_rel)[0])) + "_[0-9]*.t3x"):
        os.remove(old)
    sheet_files = atlas.write(romfs_dir, os.path.splitext(out_rel)[0])

    strings = Strings()
    sheet_offs = [strings.add(s) for s in sheet_files]
    pieces, frame_images = [], []
    for fp in frame_pieces:
        frame_images.append((len(pieces), len(fp)) if fp else (0xFFFFFFFF, 0))
        pieces += [atlas.piece(*p) for p in fp]

    anims, frame_recs, boxes, anchors, msgs = [], [], [], [], []
    for ai, anim in enumerate(doc["animations"]):
        flags = (1 if anim["cycleOnLastFrame"] else 0) | (2 if anim["freezeOnAllowedFrames"] else 0)
        flags |= TANM_ANIM_APART if rare_anim[ai] else 0
        anims.append((strings.add(anim["name"]), len(frame_recs), len(anim["frames"]), flags))
        for fr in anim["frames"]:
            # Some frames hold degenerate boxes (e.g. width -2^31); they can never intersect, so drop them.
            attack = [b for b in fr["attack"] if b["w"] > 0 and b["h"] > 0]
            vulnerable = [b for b in fr["vulnerable"] if b["w"] > 0 and b["h"] > 0]
            box_first = len(boxes)
            for b in attack + vulnerable:
                boxes.append((strings.add(b["name"]), b["x"], b["y"], b["w"], b["h"]))
            anchor_first = len(anchors)
            for a in fr["anchors"]:
                anchors.append((strings.add(a["name"]), a["x"], a["y"]))
            msg_first = len(msgs)
            for m in fr["messages"]:
                msgs.append((1 if m["kind"] == "sound" else 0, strings.add(m["data"])))
            rx, ry, rw, rh = fr["rect"]
            frame_recs.append((fr["duration"], box_first, anchor_first, msg_first, len(attack),
                               len(vulnerable), len(fr["anchors"]), len(fr["messages"]),
                               1 if fr["freezable"] else 0,
                               math.trunc(fr["pos"][0]), math.trunc(fr["pos"][1]), rw, rh))

    # The palettes as drawn: a character's rows (its sheets RGBA5551 once: each channel's top 5 bits, widened as the
    # GPU does; alpha on or off), else the set's own colors (sheets.py), index 0 clear. A row's translucent colors
    # (only the world map's player panels have any: their name's shading) keep their alpha, their color unpremultiplied
    # (XNA's content is premultiplied, the port blends straight alpha), exactly as sheets.py keeps translucent images.
    if palette is not None:
        rows = np.ascontiguousarray(palette[:, :256]).astype(np.uint8)
        table = np.zeros((rows.shape[0], 1, 256, 4), np.uint8)
        c5 = rows[..., :3] >> 3
        table[:, 0, :, :3] = c5 << 3 | c5 >> 2
        table[:, 0, :, 3] = np.where(rows[..., 3] > 0, 255, 0)
        a = rows[..., 3:4].astype(np.float64)
        partial = (a > 0) & (a < 255)
        straight = np.clip(np.round(rows[..., :3] * 255.0 / np.maximum(a, 1)), 0, 255).astype(np.uint8)
        table[:, 0, :, :3] = np.where(partial, straight, table[:, 0, :, :3])
        table[:, 0, :, 3] = np.where(partial[..., 0], rows[..., 3], table[:, 0, :, 3])
    elif atlas.palettes:
        table = np.zeros((1, len(atlas.palettes), 256, 4), np.uint8)
        for g, colors in enumerate(atlas.palettes):
            table[0, g, 1:1 + len(colors)] = colors
    else:
        table = None
    palette_groups = 0 if table is None else table.shape[1]
    palette_rows = 0 if palette is None else table.shape[0]  # (the set's own colors: the same in every row)
    out = bytearray(struct.pack("<IHHHHHHIIIIII", 0x4D4E4154, 3, len(sheet_files), palette_rows, palette_groups,
                                variants, len(anims), len(frame_recs), len(pieces), len(boxes), len(anchors), len(msgs),
                                len(strings.blob)))
    for off in sheet_offs:
        out += struct.pack("<I", off)
    if table is not None:
        out += table.tobytes()
        groups = bytes(atlas.sheet_groups)
        out += groups + bytes(-len(groups) % 4)
    for fi in frame_images:
        out += struct.pack("<IHH", fi[0], fi[1], 0)
    for a in anims:
        out += struct.pack("<IIHH", *a)
    for f in frame_recs:
        out += struct.pack("<fIIIBBBBHhhhhH", *f, 0)
    for p in pieces:
        out += struct.pack("<HHHHHhhH", *p, 0)
    for b in boxes:
        out += struct.pack("<Ihhhh", *b)
    for a in anchors:
        out += struct.pack("<Iff", *a)
    for m in msgs:
        out += struct.pack("<II", *m)
    out += strings.blob
    os.makedirs(os.path.dirname(os.path.join(romfs_dir, out_rel)), exist_ok=True)
    with open(os.path.join(romfs_dir, out_rel), "wb") as f:
        f.write(out)
    return len(frames), len(atlas.unique), len(sheet_files), atlas.pixels()


def take_shard(argv):
    """--shard i/N in argv (taken out): only every Nth of the sets, from the ith (several processes packing at once,
    as tools/build_romfs.py runs them); (0, 1) without it"""
    if "--shard" in argv:
        k = argv.index("--shard")
        i, n = (int(v) for v in argv[k + 1].split("/"))
        del argv[k:k + 2]
        return i, n
    return 0, 1


def main():
    shard, shards = take_shard(sys.argv)
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    game_dir, json_dir, romfs_dir = sys.argv[1:4]
    filters = [f.lower() for f in sys.argv[4:]]
    content_dir = os.path.join(game_dir, "Content")
    tex_cache = {}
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
            out_rel = "anim/" + rel[:-5].replace("2d/Animations/", "") + ".anm"
            os.makedirs(os.path.dirname(os.path.join(romfs_dir, out_rel)), exist_ok=True)
            try:
                frames, uniq, sheets, px = pack_set(doc, content_dir, romfs_dir, out_rel, tex_cache)
            except Exception as e:
                failures.append(out_rel)
                print(f"{out_rel}: ERROR {type(e).__name__}: {e}", flush=True)
                continue
            print(f"{out_rel}: {frames} frames, {uniq} unique pieces, {sheets} sheets, {px / 1e6:.2f} Mpx",
                  flush=True)
            subset = EFFECT_SUBSETS.get(rel[:-5])
            if subset:
                wanted = {n.lower() for n in subset}  # (animation names are looked up ignoring case)
                sub = dict(doc, animations=[a for a in doc["animations"] if a["name"].lower() in wanted])
                assert len(sub["animations"]) == len(subset), f"{rel}: missing effect animations"
                sub_rel = effect_subset_path(rel[:-5])
                frames, uniq, sheets, px = pack_set(sub, content_dir, romfs_dir, sub_rel, tex_cache, effects=True)
                print(f"{sub_rel}: {frames} frames, {uniq} unique pieces, {sheets} sheets, {px / 1e6:.2f} Mpx",
                      flush=True)
    if failures:
        sys.exit(f"{len(failures)} set(s) failed: {', '.join(failures)}")


if __name__ == "__main__":
    main()
