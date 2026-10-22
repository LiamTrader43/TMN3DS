"""Per-level copies of shared animation sets for a level's props.

A boss's set (8 to 10 MB of sheets, its animations' frames spread over all of them) is also a cutscene puppet in other
stages, where it plays a few of its animations: loading it for those loads all of it. For such a prop the level gets
a copy of the set with only the animations it can play (anim/<set>__Stage_NN.anm, tools/pack_prop_subsets.py packs
them; tools/pack_level.py points the props at them). Same pixels, timings and events: the props play them by name.

A set is copied for a level only when:
- it's shared: level objects use it in more than one stage (a set only one stage uses stays as it is), and
- in that level only props use it (an enemy, a boss, an effect pool, a cutscene cast with its own set... using it
  there would load the whole set anyway; a copy beside it would only add to it).

A prop's animations: its current and trigger animations, its cutscene casts' start animations and every animation
their actions play (PlayAnimation, Hop's), and the set's first animation (what an animator without one shows).
"""
import glob
import json
import os
import re
from collections import defaultdict

PROP_TYPES = {"BasicAnimatedGameObject", "BasicShadowAnimatedGameObject", "TriggerableBasicAnim", "CutsceneTenderizer"}
ACTION_ANIM_KEYS = ("AnimationName", "Animation", "AnticAnim", "JumpAnim", "PeakAnim", "FallAnim", "LandAnim")
SET_PREFIX = "2d/Animations/"


def set_rel(path):
    """The game's AnimationSet path as the set's path under anim/ ("" if it isn't one)."""
    p = (path or "").replace("\\", "/")
    return p[len(SET_PREFIX):] if p.startswith(SET_PREFIX) else ""


def level_key(docs):
    return f"Stage_{int(docs[0]['stage']):02d}"


def stage_object_sets(level_dir):
    """{set: the stages whose level objects (and pools) use it}"""
    out = defaultdict(set)
    for f in glob.glob(os.path.join(level_dir, "Stage_*.json")):
        stage = re.match(r"Stage_(\d+)", os.path.basename(f)).group(1)
        d = json.load(open(f, encoding="utf-8"))
        objs = list(d["objects"]) + [o for p in d.get("pools", []) for o in p["objects"]]
        for o in objs:
            for v in o.get("props", {}).values():
                if isinstance(v, str) and set_rel(v):
                    out[set_rel(v)].add(stage)
    return out


def _all_set_refs(docs):
    """{set: how many times the level's data names it}"""
    refs = defaultdict(int)

    def walk(o):
        if isinstance(o, dict):
            for v in o.values():
                walk(v)
        elif isinstance(o, list):
            for v in o:
                walk(v)
        elif isinstance(o, str) and set_rel(o):
            refs[set_rel(o)] += 1
    for d in docs:
        walk(d)
    return refs


def _prop_anims(docs):
    """{object name: the animation names (lower case) its cutscene casts' starts and actions play}"""
    by_obj = defaultdict(set)
    for d in docs:
        for cs in d.get("cutscenes", {}).values():
            cast_obj = {}
            for c in cs["Casting"]:
                name = c.get("GameObjectName") or c.get("Name")
                cast_obj[c["Id"]] = name
                if c.get("StartAnimation"):
                    by_obj[name].add(c["StartAnimation"].lower())
            for ch in cs["Chapters"]:
                for a in ch["Actions"]:
                    name = cast_obj.get(a.get("Cast"))
                    if name:
                        for k in ACTION_ANIM_KEYS:
                            if a.get(k):
                                by_obj[name].add(a[k].lower())
    return by_obj


def subsets_for(docs, shared, anim_json_dir):
    """{set: (copy's set path under anim/, [animation names, the set's first one first, then in the set's order])}
    for one level (its rooms' JSONs)"""
    key = level_key(docs)
    refs = _all_set_refs(docs)
    by_obj = _prop_anims(docs)
    props = defaultdict(list)  # set -> its props
    for d in docs:
        for o in d["objects"]:
            if o["type"] in PROP_TYPES and set_rel(o["props"].get("AnimationSet")):
                props[set_rel(o["props"]["AnimationSet"])].append(o)
    out = {}
    for s, objs in props.items():
        if len(shared.get(s, ())) < 2 or refs[s] != len(objs):
            continue  # (one stage's own, or the level uses it beyond its props)
        doc_path = os.path.join(anim_json_dir, *(SET_PREFIX + s).split("/")) + ".json"
        if not os.path.exists(doc_path):
            continue
        names = [a["name"] for a in json.load(open(doc_path, encoding="utf-8"))["animations"]]
        if not names:
            continue
        wanted = {names[0].lower()}
        for o in objs:
            p = o["props"]
            wanted |= by_obj.get(p.get("Name"), set())
            for k in ("CurrentAnimation", "TriggerAnimation"):
                if p.get(k):
                    wanted.add(p[k].lower())
        keep = [n for n in names if n.lower() in wanted]
        if len(keep) >= len(names):
            continue  # (all of it anyway)
        out[s] = (f"{s}__{key}", keep)
    return out
