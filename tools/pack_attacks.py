"""Packs the game's attack list (from a level export, extracted/level/*.json) into romfs tmn3ds/attacks.bin:
"TATK", version, count, then LvlAttack records (include/level_format.h) in the game's list order.

  py tools/pack_attacks.py extracted/level/Stage_01.json romfs/attacks.bin
"""
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import level_format as lf

ATK_MAGIC = 0x4B544154  # "TATK"
ATK_VERSION = 1


def attack_index(level):
    return {name: i for i, name in enumerate(level["attacks"])}


def pack_attacks(level):
    index = attack_index(level)
    out = b""
    for name, a in level["attacks"].items():
        values = dict(a["props"])
        values["@class"] = a["class"]
        out += lf.pack(lf.ATTACK_FIELDS, values, index)
    return out, index


def main():
    src, dst = sys.argv[1], sys.argv[2]
    level = json.load(open(src, encoding="utf-8"))
    body, index = pack_attacks(level)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    with open(dst, "wb") as f:
        f.write(struct.pack("<III", ATK_MAGIC, ATK_VERSION, len(index)))
        f.write(body)
    print(f"{dst}: {len(index)} attacks, {len(body) // len(index)} bytes each")


if __name__ == "__main__":
    main()
