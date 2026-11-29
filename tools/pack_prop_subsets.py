"""Pack every level's copies of shared animation sets for its props (see tools/prop_subsets.py) into
romfs/anim/<set>__Stage_NN.anm and its sheets. Run it after tools/pack_anims.py, then pack the levels again
(tools/pack_level.py points the props at the copies that exist).

Usage:
    py tools/pack_prop_subsets.py <gameDir> <animJsonDir> <romfsDir> [<levelJsonDir>] [--shard i/N]

levelJsonDir defaults to extracted/level. --shard i/N: only every Nth level's copies, from the ith (several processes
packing at once, as tools/build_romfs.py runs them).
"""
import glob
import json
import os
import re
import sys
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pack_anims  # noqa: E402
import prop_subsets  # noqa: E402
from level_subsets import LEVEL_ANIMS  # noqa: E402

# (the exported game data: extracted/ in the repo, or TMN_EXTRACTED's, as tools/build_romfs.py sets it)
EXTRACTED = os.environ.get("TMN_EXTRACTED") or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "extracted")


def main():
    shard, shards = pack_anims.take_shard(sys.argv)
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    game_dir, json_dir, romfs_dir = sys.argv[1:4]
    level_dir = sys.argv[4] if len(sys.argv) > 4 else os.path.join(EXTRACTED, "level")
    content_dir = os.path.join(game_dir, "Content")
    shared = prop_subsets.stage_object_sets(level_dir)
    levels = defaultdict(list)  # (a level's rooms: Stage_07, Stage_07_part2...)
    for f in sorted(glob.glob(os.path.join(level_dir, "Stage_*.json"))):
        levels[re.match(r"(Stage_\d+)", os.path.basename(f)).group(1)].append(f)
    tex_cache = {}
    for n, (key, files) in enumerate(sorted(levels.items())):
        if n % shards != shard:
            continue
        docs = [json.load(open(f, encoding="utf-8")) for f in files]
        for s, (copy, anims) in sorted(prop_subsets.subsets_for(docs, shared, json_dir).items()):
            doc = json.load(open(os.path.join(json_dir, *(prop_subsets.SET_PREFIX + s).split("/")) + ".json",
                                 encoding="utf-8"))
            wanted = {a.lower() for a in anims}
            sub = dict(doc, animations=[a for a in doc["animations"] if a["name"].lower() in wanted])
            out_rel = "anim/" + copy + ".anm"
            os.makedirs(os.path.dirname(os.path.join(romfs_dir, out_rel)), exist_ok=True)
            # (the animations the level draws of them first, as its copies of whole sets: tools/level_subsets.py)
            keep = LEVEL_ANIMS.get(out_rel, {}).get(key)
            frames, uniq, sheets, px = pack_anims.pack_set(sub, content_dir, romfs_dir, out_rel, tex_cache,
                                                           keep=set(keep) if keep else None)
            print(f"{out_rel}: {len(sub['animations'])}/{len(doc['animations'])} animations, {frames} frames, "
                  f"{sheets} sheets, {px / 1e6:.2f} Mpx", flush=True)


if __name__ == "__main__":
    main()
