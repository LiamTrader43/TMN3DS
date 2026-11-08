"""Pack the menus' copies of the heroes' player sets: romfs/anim/Players/<P>/<P>__Menu.anm and its sheets, each with
only the animations the Crystal Collection's hero sprite plays (CrystalCollectionMenu: Idle, Idlewait). A whole
player set is about 3 MB of sheets; a copy is small enough for the menus to load all of them before the title, so
moving through the heroes reads nothing from the SD card. Run it after tools/pack_anims.py.

Usage:
    py tools/pack_menu_subsets.py <gameDir> <animJsonDir> <romfsDir>
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pack_anims  # noqa: E402

MENU_ANIMS = ("Idle", "Idlewait")


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    game_dir, json_dir, romfs_dir = sys.argv[1:4]
    content_dir = os.path.join(game_dir, "Content")
    players = os.path.join(json_dir, "2d", "Animations", "Players")
    tex_cache = {}
    for name in sorted(os.listdir(players)):
        src = os.path.join(players, name, name + ".json")
        # (a hero's set packed: tools/pack_anims.py leaves out the DLC heroes whose files are missing)
        if not os.path.exists(src) or not os.path.exists(os.path.join(romfs_dir, "anim", "Players", name, name + ".anm")):
            continue
        doc = json.load(open(src, encoding="utf-8"))
        wanted = {a.lower() for a in MENU_ANIMS}
        sub = dict(doc, animations=[a for a in doc["animations"] if a["name"].lower() in wanted])
        out_rel = f"anim/Players/{name}/{name}__Menu.anm"
        frames, uniq, sheets, px = pack_anims.pack_set(sub, content_dir, romfs_dir, out_rel, tex_cache)
        print(f"{out_rel}: {len(sub['animations'])}/{len(doc['animations'])} animations, {frames} frames, "
              f"{sheets} sheets, {px / 1e6:.2f} Mpx", flush=True)


if __name__ == "__main__":
    main()
