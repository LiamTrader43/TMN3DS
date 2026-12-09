"""Pack what the title screen and the character select need besides their menus (menu/MainMenu.mnu,
menu/CharacterSelect.mnu from tools/pack_menu.py) into romfs/menu/Frontend.txt for source/frontend.c: the menus'
strings in English (extracted/menu/FrontendStrings.json, `TMNTExtract strings`) and each playable character's menu
info, in CharacterManager's order (the characterInfo of a level export, extracted/level/Stage_01.json).

Usage:
    py tools/pack_frontend.py <extractedDir> <romfsDir>

Frontend.txt (UTF-8, tab separated, a line each; line breaks in text as "\\n"):
  string     id, text
  character  internal name, animation project name (its anim/Players/<Name> folder), full name, menu color, star A
             color, star B color (RRGGBBAA hex), range, speed, throw stars, select sound, survival palettes 1-5, unlock
             condition (a stage completed: "Stage16"; "-" for none), DLC needed ("DimensionShellshock"; "-" for none)
  dialog     menu, control name, box width, height, text offset x, y, line offset x, y, centered (0/1) (the
             menus' DialogControls: what laying their text out needs)
  survivalpower    unlock type (SurvivalPowerLevelUnlockType: 1 ExtraNP, 2 ExtraHP, 3 ExtraLife, 4 DimensionSkip,
                   5 PaletteUnlock), amount, crystals needed, its text's id (SurvivalPowerLevelList, in its order)
  survivaldim      name, DimensionNumber (SurvivalDimensionList)
  survivalsettings GameSettings.SurvivalDimensionSkipLevelMax, SurvivalUnlockBannerShowDuration,
                   SurvivalResultsMenuCrystalCountSpeed
(from extracted/survival/survival_data.json and a dimension's export's gameSettings, when they're there). Survival's
strings (SurvivalStrings.json) also go to menu/SurvivalStrings.txt (id, text) for the survival HUD.
"""
import json
import os
import sys


def esc(s):
    return (s or "").replace("\t", " ").replace("\r", "").replace("\n", "\\n")


def hexc(c):
    return "%02X%02X%02X%02X" % tuple(c)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    ext, romfs = sys.argv[1:3]
    strings = json.load(open(os.path.join(ext, "menu", "FrontendStrings.json"), encoding="utf-8"))
    # (the pause menu's: its items, options, move list and popup, `TMNTExtract strings` into PauseStrings.json)
    # (and story mode's menus': StoryStrings.json; the How To Play's: HowToPlayStrings.json; the Turtle Lair's:
    # TurtleLairStrings.json)
    for extra in ("PauseStrings.json", "StoryStrings.json", "HowToPlayStrings.json", "TurtleLairStrings.json",
                  "SurvivalStrings.json"):
        path = os.path.join(ext, "menu", extra)
        if os.path.exists(path):
            strings.update(json.load(open(path, encoding="utf-8")))
    level = json.load(open(os.path.join(ext, "level", "Stage_01.json"), encoding="utf-8"))
    lines = [["string", k, esc(v)] for k, v in strings.items()]
    for name, c in level["characterInfo"].items():
        full = strings.get(c["FullName"])
        assert full, f"{name}: {c['FullName']} not in FrontendStrings.json"
        lines.append(["character", c["InternalName"], c["AnimationProjectName"], esc(full), hexc(c["MenuColor"]),
                      hexc(c["MenuStarAColor"]), hexc(c["MenuStarBColor"]), str(c["StatRange"]), str(c["StatSpeed"]),
                      str(c["StatThrow"]), c.get("SelectCharacterSound") or ""] +
                     [str(c["SurvivalPalette%d" % k]) for k in range(1, 6)] + [c.get("UnlockCondition") or "-"] +
                     [c.get("DLCRequirement") or "-"])
    def dialogs(menu, o, seen):
        if o["type"] == "DialogControl" and o["Name"] not in seen:
            seen.add(o["Name"])
            lines.append(["dialog", menu, o["Name"], str(o["BoxSize"][0]), str(o["BoxSize"][1]), str(o["TextOffset"][0]),
                          str(o["TextOffset"][1]), str(o["LineOffset"][0]), str(o["LineOffset"][1]),
                          "1" if o.get("CenterText") else "0"])
        for c in o.get("children") or []:
            dialogs(menu, c, seen)

    for menu in ("MainMenu", "CharacterSelect", "Popup", "WorldMap", "SideMission", "TurtleLair", "MultiplayerDash"):
        seen = set()
        for o in json.load(open(os.path.join(ext, "menu", menu + ".json"), encoding="utf-8")):
            dialogs(menu, o, seen)
    # (the pause menu's, HUD's PauseMenu: story mode's challenges)
    seen = set()
    for o in json.load(open(os.path.join(ext, "menu", "HUD.json"), encoding="utf-8")):
        if o.get("Name") == "PauseMenu":
            dialogs("Pause", o, seen)
    # Survival's power levels, dimensions and settings
    sdata_path = os.path.join(ext, "survival", "survival_data.json")
    if os.path.exists(sdata_path):
        sdata = json.load(open(sdata_path, encoding="utf-8"))
        types = {"ExtraNP": 1, "ExtraHP": 2, "ExtraLife": 3, "DimensionSkip": 4, "PaletteUnlock": 5}
        for pl in sdata["powerLevels"]:
            lines.append(["survivalpower", str(types.get(pl["Type"], 0)), str(pl["Amount"]), str(pl["CrystalRequirement"]),
                          pl.get("Unlocks") or ""])
        for d in sdata["dimensions"]:
            lines.append(["survivaldim", d["Name"], str(d.get("DimensionNumber", 0))])
        for d in sdata["dimensions"]:
            dim_json = os.path.join(ext, "survival", d["Name"] + ".json")
            if os.path.exists(dim_json):
                gs = json.load(open(dim_json, encoding="utf-8")).get("gameSettings") or {}
                lines.append(["survivalsettings", str(gs.get("SurvivalDimensionSkipLevelMax", 0)),
                              str(gs.get("SurvivalUnlockBannerShowDuration", 5)),
                              str(gs.get("SurvivalResultsMenuCrystalCountSpeed", 2.5))])
                break
    os.makedirs(os.path.join(romfs, "menu"), exist_ok=True)
    surv_strings = os.path.join(ext, "menu", "SurvivalStrings.json")
    if os.path.exists(surv_strings):
        with open(os.path.join(romfs, "menu", "SurvivalStrings.txt"), "w", encoding="utf-8", newline="\n") as f:
            f.write("".join(k + "\t" + esc(v) + "\n" for k, v in json.load(open(surv_strings, encoding="utf-8")).items()))
    with open(os.path.join(romfs, "menu", "Frontend.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("".join("\t".join(l) + "\n" for l in lines))
    # (the game's own strings, loaded with a stage: the speech bubbles' lines, `TMNTExtract strings` into
    # GameStrings.json) into menu/GameStrings.txt: id, text
    game = os.path.join(ext, "menu", "GameStrings.json")
    if os.path.exists(game):
        with open(os.path.join(romfs, "menu", "GameStrings.txt"), "w", encoding="utf-8", newline="\n") as f:
            f.write("".join(k + "\t" + esc(v) + "\n" for k, v in json.load(open(game, encoding="utf-8")).items()))
    print(f"menu/Frontend.txt: {len(strings)} strings, {len(level['characterInfo'])} characters")


if __name__ == "__main__":
    main()
