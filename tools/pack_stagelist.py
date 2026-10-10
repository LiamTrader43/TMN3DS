"""Pack the game's stage list (extracted/stagelist.json from `TMNTExtract stagelist`) into romfs/stages.txt for
source/game.c's end of a stage (GameInfo.OnEndStage).

Usage:
    py tools/pack_stagelist.py <stagelist.json> <romfsDir>

stages.txt (UTF-8, tab separated, a line per stage): its number, its arcade successor's number (0: none, the
arcade's end), its general ending's cutscene name ("" for none), its character endings' prefix ("" for none: the
cutscene is the prefix plus the character's internal name), 1 if it's the last stage.
"""
import json
import os
import re
import sys


def stage_number(path):
    m = re.search(r"Stage_(\d+)", path or "")
    return int(m.group(1)) if m else 0


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    stages = json.load(open(sys.argv[1], encoding="utf-8"))
    lines = []
    for s in stages:
        number = s["Index"]
        if not s["ScenePaths"] or stage_number(s["ScenePaths"][0]) != number:
            continue  # (developer test stages)
        ending = s["GeneralEnding"].split("\\")[-1] if s["GeneralEnding"] else ""
        # StageData.GetCharacterEnding
        character = f"{s['Name']}_CharacterEnding_" if s["HasCharacterSpecificEnding"] else ""
        lines.append([str(number), str(stage_number(s["ArcadeNextScenePath"])), ending, character,
                      "1" if s["IsLastLevel"] else "0"])
    with open(os.path.join(sys.argv[2], "stages.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("".join("\t".join(l) + "\n" for l in lines))
    print(f"stages.txt: {len(lines)} stages")


if __name__ == "__main__":
    main()
