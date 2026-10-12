"""Pack a standalone cutscene (extracted/cutscenes/<Name>.json from `TMNTExtract cutscene`: the ones the game plays on
their own, as the stages' endings) into romfs/cutscene/<Name>.txt for source/ending.c.

Usage:
    py tools/pack_cutscene.py <cutsceneJsonDir> <romfsDir> Name...

.txt (UTF-8, tab separated, a line each; text with its line breaks as "\n"): "skip", the hold-to-skip prompt; the
casts: "cast", name, animation set (romfs path), start animation, x, y, start visible (0/1), or "dialogcast" (a
DialogCutsceneCast), name, box width, height, text offset x, y, line offset x, y, centered (0/1), font, text speed,
text color (RRGGBBAA hex), drop shadow offset x, y, drop shadow color, x, y, start visible; then the actions in order:
kind, cast index (-1 for none), blocking (0/1), and per kind:
  music     song, intro, loop
  sfx       sound
  follow    the cast followed (-1: none)
  teleport  x, y
  ease      x, y, duration, easing type, easing direction (tools/level_format.py's EASING_TYPES / DIRECTIONS)
  fade      in/out, duration
  wait      duration
  visible   1/0
  anim      animation name, loop count (<= 0: once)
  alpha     alpha
  shake     min x, y, max x, y, shake time, duration
  dialog    duration, text
"""
import json
import os
import sys

import level_format as lf


def anim_path(p):
    if not p:
        return ""
    p = p.replace("\\", "/")
    if p.startswith("2d/Animations/"):
        p = p[len("2d/Animations/"):]
    return "anim/" + p + ".anm"


def esc(s):
    return (s or "").replace("\t", " ").replace("\r", "").replace("\n", "\\n")


def rgba(c):
    return "%02X%02X%02X%02X" % tuple(c)


def pack(json_dir, romfs_dir, name):
    cs = json.load(open(os.path.join(json_dir, name + ".json"), encoding="utf-8"))
    casts = cs["Casting"]
    strings = cs.get("strings") or {}
    index = {c["Id"]: i for i, c in enumerate(casts)}
    lines = [["skip", esc(strings.get("mnuHoldToSkip", ""))]]
    for c in casts:
        pos = c.get("Position") or [0, 0, 0]
        if c["$type"] == "DialogCutsceneCast":
            assert not c.get("BoxTexturePath") and not c.get("MoreArrowPath"), name
            lines.append(["dialogcast", c["Name"], str(c["BoxSize"][0]), str(c["BoxSize"][1]), str(c["TextOffset"][0]),
                          str(c["TextOffset"][1]), str(c["LineOffset"][0]), str(c["LineOffset"][1]),
                          "1" if c.get("CenterText") else "0", c["TextFont"], str(c["TextSpeed"]), rgba(c["TextColor"]),
                          str(c["DropShadowOffset"][0]), str(c["DropShadowOffset"][1]), rgba(c["DropShadowColor"]),
                          str(pos[0]), str(pos[1]), "1" if c.get("StartVisible", True) else "0"])
            continue
        assert c["$type"] == "AnimationCutsceneCast", c["$type"]
        lines.append(["cast", c["Name"], anim_path(c.get("AnimationSet")), c.get("StartAnimation") or "",
                      str(pos[0]), str(pos[1]), "1" if c.get("StartVisible", True) else "0"])
    for ch in cs["Chapters"]:
        for a in ch["Actions"]:
            t = a["$type"]
            head = [str(index.get(a.get("Cast"), -1)), "1" if a.get("IsBlocking") else "0"]
            if t == "PlayMusicCutsceneAction":
                lines.append(["music"] + head + [a.get("Music") or "", a.get("IntroMusic") or "",
                                                 "1" if a.get("Loop") else "0"])
            elif t == "PlaySFXCutsceneAction":
                lines.append(["sfx"] + head + [a.get("SndID") or ""])
            elif t == "SetFollowCastAction":
                lines.append(["follow"] + head + [str(index.get(a.get("FollowCast"), -1))])
            elif t == "TeleportCutsceneAction":
                p = a.get("Position") or [0, 0, 0]
                lines.append(["teleport"] + head + [str(p[0]), str(p[1])])
            elif t == "EasingTranslationAction":
                p = a.get("Target") or a.get("Position") or [0, 0, 0]
                lines.append(["ease"] + head + [str(p[0]), str(p[1]), str(a["Duration"]),
                                                str(lf.EASING_TYPES.index(a["EaseType"])),
                                                str(lf.EASING_DIRECTIONS.index(a["EaseDirection"]))])
            elif t == "ScreenFadeCutsceneAction":
                lines.append(["fade"] + head + [a["FadeType"].lower(), str(a["Duration"])])
            elif t == "WaitCutsceneAction":
                lines.append(["wait"] + head + [str(a["Duration"])])
            elif t == "SetVisibilityCutsceneAction":
                lines.append(["visible"] + head + ["1" if a["IsVisible"] else "0"])
            elif t == "PlayAnimationCutsceneAction":
                anim = a.get("AnimationName") or a.get("Animation") or ""
                lines.append(["anim"] + head + [anim, str(a.get("Loop", -1))])
            elif t == "SetAlphaCutsceneAction":
                lines.append(["alpha"] + head + [str(a["Alpha"])])
            elif t == "ShakeCutsceneAction":
                lines.append(["shake"] + head + [str(a["MinShake"][0]), str(a["MinShake"][1]), str(a["MaxShake"][0]),
                                                 str(a["MaxShake"][1]), str(a["ShakeTime"]), str(a["Duration"])])
            elif t == "DialogAction":
                assert not a.get("DialogSoundEnabled"), name
                lines.append(["dialog"] + head + [str(a["Duration"]), esc(strings.get(a["TextID"], ""))])
            else:
                raise SystemExit(f"{name}: {t} isn't supported")
    os.makedirs(os.path.join(romfs_dir, "cutscene"), exist_ok=True)
    with open(os.path.join(romfs_dir, "cutscene", name + ".txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("".join("\t".join(l) + "\n" for l in lines))
    print(f"cutscene/{name}.txt: {len(casts)} casts, {len(lines) - len(casts) - 1} actions")


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    for name in sys.argv[3:]:
        pack(sys.argv[1], sys.argv[2], name)


if __name__ == "__main__":
    main()
