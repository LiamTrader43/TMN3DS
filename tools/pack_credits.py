"""Pack the credits (the CreditsMenu: its menu's animated controls from extracted/menu/Credits.json, `TMNTExtract
menu Menu\\Project\\Credits`, and the CreditsData.TEAM list from extracted/credits.json, `TMNTExtract credits`) into
romfs/menu/Credits.txt for source/credits.c.

Usage:
    py tools/pack_credits.py <extractedDir> <romfsDir>

Credits.txt (UTF-8, tab separated, a line each; line breaks in text as "\\n"):
  anim     name, animation set (romfs path), start animation, x, y (the menu's animated controls, in drawing order,
           at their place on screen)
  credit   section start (0/1), category, then its names ("-" alone after the category: no names, which isn't an
           empty list)
  legal    its lines
"""
import json
import os
import sys


def anim_path(p):
    p = (p or "").replace("\\", "/")
    if p.startswith("2d/Animations/"):
        p = p[len("2d/Animations/"):]
    return "anim/" + p + ".anm" if p else ""


def esc(s):
    return (s or "").replace("\t", " ").replace("\r", "").replace("\n", "\\n")


def controls(o, ox, oy, out):
    x, y = ox + o["Position"][0], oy + o["Position"][1]
    if o["type"] == "AnimatedObjectControl":
        out.append(["anim", o["Name"], anim_path(o.get("AnimationPath")), o.get("StartAnim") or "", str(x), str(y)])
    for c in o.get("children") or []:
        controls(c, x, y, out)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    ext, romfs = sys.argv[1:3]
    lines = []
    for o in json.load(open(os.path.join(ext, "menu", "Credits.json"), encoding="utf-8")):
        controls(o, 0, 0, lines)
    team = json.load(open(os.path.join(ext, "credits.json"), encoding="utf-8"))
    for c in team:
        if "legal" in c:
            lines.append(["legal"] + [esc(l) for l in c["legal"]])
            continue
        names = c["names"]
        lines.append(["credit", "1" if c["sectionStart"] else "0", esc(c["category"])] +
                     (["-"] if names is None else [esc(n) for n in names]))
    os.makedirs(os.path.join(romfs, "menu"), exist_ok=True)
    with open(os.path.join(romfs, "menu", "Credits.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("".join("\t".join(l) + "\n" for l in lines))
    print(f"menu/Credits.txt: {sum(l[0] == 'anim' for l in lines)} animations, {len(team)} credits")


if __name__ == "__main__":
    main()
