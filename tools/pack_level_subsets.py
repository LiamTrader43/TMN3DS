"""Pack every level's copies of the shared animation sets it draws only a few animations of (see
tools/level_subsets.py) into romfs/anim/level/<Stage_NN>/<set>.anm and their sheets, and each level's list of them,
anim/level/<Stage_NN>/sets.txt (game.c reads the level's copy of a set listed there in place of the set).

A copy is the whole set, animation for animation (the same frames, boxes, events and names), packed with the
level's animations first: their pieces fill the copy's first sheets, the others' go on sheets after them, flagged
TANM_ANIM_APART (drawn some day, they'd load then). The level loads only the first ones.

Usage:
    py tools/pack_level_subsets.py <gameDir> <animJsonDir> <romfsDir> [--shard i/N]

--shard i/N: only every Nth copy, from the ith (several processes packing at once, as tools/build_romfs.py runs them;
it empties anim/level/ first, and the first shard writes the lists).
"""
import json
import os
import shutil
import sys
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pack_anims  # noqa: E402
from level_subsets import LEVEL_ANIMS  # noqa: E402


def main():
    sharded = "--shard" in sys.argv
    shard, shards = pack_anims.take_shard(sys.argv)
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    game_dir, json_dir, romfs_dir = sys.argv[1:4]
    content_dir = os.path.join(game_dir, "Content")
    # (copies left from an earlier packing, which may have had others; sharded, the caller's done it)
    if not sharded:
        shutil.rmtree(os.path.join(romfs_dir, "anim", "level"), ignore_errors=True)
    copies = defaultdict(dict)  # set path -> {level: its animations (None: all)}
    for path, levels in LEVEL_ANIMS.items():
        if "__Stage_" not in path:  # (a prop copy: tools/pack_prop_subsets.py packs it in the same order)
            copies[path].update(levels)
    lists = defaultdict(list)
    tex_cache = {}
    count = 0
    for path, levels in sorted(copies.items()):
        rel = path[len("anim/"):-len(".anm")]
        doc = None
        for level, anims in sorted(levels.items()):
            lists[level].append(path)
            count += 1
            if (count - 1) % shards != shard:
                continue
            if doc is None:
                doc = json.load(open(os.path.join(json_dir, "2d", "Animations", *rel.split("/")) + ".json",
                                     encoding="utf-8"))
            out_rel = f"anim/level/{level}/{rel}.anm"
            frames, uniq, sheets, px = pack_anims.pack_set(doc, content_dir, romfs_dir, out_rel, tex_cache,
                                                           keep=set(anims) if anims else None)
            print(f"{out_rel}: {len(anims) if anims else 'all'}/{len(doc['animations'])} animations first, "
                  f"{sheets} sheets", flush=True)
    if shard != 0:
        return
    for level, paths in sorted(lists.items()):
        os.makedirs(os.path.join(romfs_dir, "anim", "level", level), exist_ok=True)
        with open(os.path.join(romfs_dir, "anim", "level", level, "sets.txt"), "w", encoding="utf-8",
                  newline="\n") as f:
            f.write("".join(p + "\n" for p in paths))


if __name__ == "__main__":
    main()
