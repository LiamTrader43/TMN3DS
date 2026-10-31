"""Pack the story mode's world map (TMNTExtract worldmap: extracted/worldmap/worldmap.json) into romfs/worldmap.txt:
the waypoints, the path pieces between them, the path reveals and the camera zones, for worldmap.c. (Its scene, the
decorations, packs with the stages: pack_stages.py <gameDir> extracted/worldmap romfs gives stage/WorldMap.stg.)

Usage:
    py tools/pack_worldmap.py <worldmap.json> <romfsDir>

worldmap.txt, one object a line, tab separated, in the scene's order (the game goes through them in that order):
  W  kind (L level, S sector transition, V vehicle transition, M side mission), name, id (GUID, 32 hex digits), x, y,
     on Dimension X (0/1), unlock up, down, left, right (WorldMapWaypoint.UnlockType), stage name, destination's id (a
     sector transition's), markers (up to 4, "|" separated: set (romfs path), offset x, offset y, comma separated),
     cameo types needed (comma separated: a side mission's), collectible type, and a side mission's reward points, its
     reveal picture's set (romfs path) and the offset x, y of its "complete but not claimed" icon
  P  name, x, y, path type (WorldMapPathPiece.PathType), size, free form end x, y, path reveal object's name, use blimp
  R  name, set (romfs path), animation, x, y, render priority: the decorations the stage leaves out (not active at
     the start: the path reveals)
  Z  name, x, y, w, h: the camera's zones (Trigger3D, Zone offset by Position)
  V  speed, x, y, render priority: the vehicle
and from the stages' data (TMNTExtract story: story.json next to the worldmap folder), for the level overview, the
side missions and the Turtle Lair:
  T  stage name, its cameos and collectibles count, its index (StageData.Index), its episode number
  X  stage name, difficulty (0 easy, 1 normal, 2 hard), challenge id, title (English): the stage's challenges at each
     difficulty
  C  cameo id, cameo type    (the stage's, after its T line)
  K  collectible id, collectible type (SideMissionCollectible.SideMissionCollectibleType)    (the same)
  U  power level, its score cost, what it unlocks (English): PowerLevelList's
"""
import json
import os
import sys

UNLOCK = ["None", "Always", "OnUnlocked", "OnUnlockedNotHidden", "OnComplete", "OnCompleteAndForceUnlock", "OnUnlockU",
          "OnUnlockD", "OnUnlockL", "OnUnlockR"]
PATH = ["None", "CornerDL", "CornerDR", "CornerUL", "CornerUR", "StraigthUD", "StraigthLR", "FreeForm"]
KIND = {"WorldMapLevelWaypoint": "L", "WorldMapSectorTransitionWaypoint": "S", "WorldMapVehicleTransitionWaypoint": "V",
        "WorldMapSideMissionWaypoint": "M"}


def anim_path(game_path):
    """A game animation set path -> its packed set's romfs path"""
    if not game_path:
        return ""
    return "anim/" + game_path.replace("\\", "/").replace("2d/Animations/", "") + ".anm"


def guid(v):
    return (v or "").replace("?", "").replace("-", "").lower()


def num(v):
    return ("%d" % v) if float(v) == int(v) else ("%g" % v)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    doc = json.load(open(sys.argv[1], encoding="utf8"))
    lines = []
    for o in doc["objects"]:
        t, p = o["type"], o["props"]
        name = (p.get("GameObject") or "").lstrip("@")
        x, y = p["Position"][0], p["Position"][1]
        if t in KIND:
            unlocks = [str(UNLOCK.index(p.get("Unlock" + d, "None"))) for d in "UDLR"]
            markers = []
            for k in range(1, 5):
                path = anim_path(p.get("Marker%dAnimationSet" % k))
                off = p.get("Marker%dOffset" % k) or [-12, -12]
                if path:
                    markers.append("%s,%s,%s" % (path, num(off[0]), num(off[1])))
            icon = p.get("IconCompleteButNotClaimedOffset") or [0, 0]
            lines.append("\t".join(["W", KIND[t], name, guid(p.get("Id")), num(x), num(y),
                                    "1" if p.get("IsOnDimensionX") else "0"] + unlocks +
                                   [p.get("StageName") or "-", guid(p.get("DestinationWaypoint")) or "-",
                                    "|".join(markers) or "-",
                                    ",".join(p.get("NPCTypeNeeded") or []) or "-",
                                    p.get("CollectiblesTypeNeeded") or "-"] +
                                   ([str(p.get("RewardPoints") or 0), anim_path(p.get("RevealAnimationPath")) or "-",
                                     num(icon[0]), num(icon[1])]
                                    if t == "WorldMapSideMissionWaypoint" else ["0", "-", "0", "0"])))
        elif t == "WorldMapPathPiece":
            ff = p.get("FreeFormEndPosition") or [0, 0]
            lines.append("\t".join(["P", name, num(x), num(y), str(PATH.index(p["Path"])), str(p["Size"]), num(ff[0]),
                                    num(ff[1]), p.get("PathRevealObject") or "-", "1" if p.get("UseBlimp") else "0"]))
        elif t == "BasicAnimatedGameObject" and not p.get("StartActive", True):
            prio = p.get("InstanceRenderPriority") or p.get("ClassRenderPriority") or "Default"
            lines.append("\t".join(["R", name, anim_path(p["AnimationSet"]), p.get("CurrentAnimation") or "-", num(x),
                                    num(y), prio]))
        elif t == "Trigger3D":
            z = p["Zone"]
            lines.append("\t".join(["Z", name, str(int(x) + z[0]), str(int(y) + z[1]), str(z[2]), str(z[3])]))
        elif t == "WorldMapVehicle":
            prio = p.get("InstanceRenderPriority") or "Default"
            lines.append("\t".join(["V", num(p.get("Speed", 100)), num(x), num(y), prio]))
    story = json.load(open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(sys.argv[1]))), "story.json"),
                           encoding="utf8"))
    for st in story["stages"]:
        if st["debugOnly"]:
            continue
        lines.append("	".join(["T", st["name"], str(len(st["cameos"]) + len(st["collectibles"])), str(st["index"]),
                                str(st["episode"])]))
        for d, challenges in enumerate(st["challenges"]):
            lines += ["	".join(["X", st["name"], str(d), guid(c["id"]), c["title"].replace("	", " ")]) for c in challenges]
        lines += ["	".join(["C", guid(c["id"]), c["cameo"]]) for c in st["cameos"]]
        lines += ["	".join(["K", guid(c["id"]), c["collectible"]]) for c in st["collectibles"]]
    lines += ["	".join(["U", str(p["level"]), str(p["scoreCost"]), p["unlocks"]]) for p in story["powerLevels"]]
    out = os.path.join(sys.argv[2], "worldmap.txt")
    with open(out, "w", encoding="utf8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"{out}: {len(lines)} objects")


if __name__ == "__main__":
    main()
