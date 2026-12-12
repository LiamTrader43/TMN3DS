"""Packs a stage's gameplay data (from TMNTExtract `level`, extracted/level/*.json) into a level file
(include/level_format.h): its objects in the game's scene order, enemy settings, camera blocks and their
waves, object groups and the global game settings. The file is LZ11 (tools/lz11.py: mostly zeros, a tenth of the size
to read; the game and tools/scene_test decode it, source/lz11.c).

  py tools/pack_level.py extracted/level/Stage_01.json romfs/level/Stage_01.lvl
"""
import json
import os
import struct
import sys
import time
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import level_format as lf
import lz11
import prop_subsets
# (the exported game data: extracted/ in the repo, or TMN_EXTRACTED's, as tools/build_romfs.py sets it)
EXTRACTED = os.environ.get("TMN_EXTRACTED") or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "extracted")
from pack_anims import effect_subset_path

ENEMY_ATTACKS = {
    # default, attack2, finisher, jumpKick, groundPound, counterPunch, melee (EnemySpawn and Foot*.Init)
    "FootSoldier": ["FootBasicAttack", "FootBasicAttack2", "FootBasicAttackFinisher", None, None, "FootCounterAttack",
                    "FootBasicAttack"],
    "FootShortMelee": ["FootShortMeleeAttack", None, None, None, None, None, "FootShortMeleeAttack"],
    "FootKatana": ["FootKatanaAttack", None, None, None, None, None, "FootKatanaAttack"],
    "FootThrower": [None, "FootBasicAttack2", "FootBasicAttackFinisher", None, None, None, "FootBasicAttack"],
    "FootBlocking": ["FootBlockingAttack", None, None, None, None, None, "FootBlockingAttack"],
    "FootAxe": ["FootAxeAttack", None, None, None, None, None, None],
    "RoadkillRodney": ["RoadkillRodneyMelee", None, None, None, None, None, None],
    "RoadkillRodneySurvival": ["RoadkillRodneyMelee", None, None, None, None, None, None],
    "FootMotorcycle": ["FootMotoAttack", None, None, None, None, None, None],
    "FootMotorcycleRider": ["FootBasicAttack", "FootBasicAttack2", "FootBasicAttackFinisher", None, None, "FootCounterAttack",
                            "FootBasicAttack"],
    "FootBoomerang": ["FootBoomerangThrow", "FootBasicAttack2", "FootBasicAttackFinisher", None, None, None, "FootBasicAttack"],
    "Bebop": ["BebopPunch", None, None, None, None, None, None],
    "Rocksteady": ["RocksteadyKick", None, None, None, None, None, None],
    "BuzzerLaser": ["BuzzerLaserAttack", None, None, None, None, None, None],
    "BuzzerDynamite": ["BuzzerDynamiteAttack", None, None, None, None, None, None],
    "FootJetpack": ["FootJetpackAttack", None, None, None, None, None, None],
    "FootBow": ["FootBowAttack", None, None, None, None, None, None],
    "FootWhip": ["FootWhipGrabAttack", None, None, None, None, None, "FootBasicAttack"],
    "RoadkillRodneyTurbo": ["RoadkillRodneyMelee", None, None, None, None, None, None],
    "Dirtbag": ["DirtbagShovelSlap", None, None, None, None, None, None],
    "Groundchuck": ["GroundchuckKick", None, None, None, None, None, None],
    "Tenderizer": ["TenderizerDefense", None, None, None, None, None, None],
    # (FootKunai.Reset: its default attack the kunai throw; its melee the basic attack)
    "FootKunai": ["FootKunaiThrow", "FootBasicAttack2", "FootBasicAttackFinisher", None, None, None, "FootBasicAttack"],
    # (JumperGrabber.Reset: its default attack its melee)
    "Mouser": ["MouserAttack", None, None, None, None, None, "MouserAttack"],
    "MotherMouser": ["MotherMouserAttack", None, None, None, None, None, "MotherMouserAttack"],
    "Rat": ["MouserAttack", None, None, None, None, None, "MouserAttack"],
    "PizzaMonster": ["PizzaMonsterAttack", None, None, None, None, None, "PizzaMonsterAttack"],
    "RatKing": ["RatKingSpiningKick", None, None, None, None, None, None],
    "Slash": ["SlashSpinningStrike", None, None, None, None, None, None],
    # (FootBallAndChain.Reset: its default attack its melee; Knucklehead.Init: the stomp both)
    "FootBallAndChain": ["FootBallAndChainAttack", None, None, None, None, None, "FootBallAndChainAttack"],
    "Knucklehead": ["KnuckleheadStompAttack", None, None, None, None, None, "KnuckleheadStompAttack"],
    "Tokka": ["TokkaSlash", None, None, None, None, None, None],
    "Rahzar": ["RahzarKick", None, None, None, None, None, None],
    "Tempestra": [None, None, None, None, None, None, None],
    # (FootSpear.Reset: its default attack its melee; FootLieutenant.Init: its own melee and counter over FootKatana's)
    "FootSpear": ["FootSpearAttack", None, None, None, None, None, "FootSpearAttack"],
    "FootLieutenant": ["FootLieutenantAttack", None, None, None, None, "FootLieutenantCounterAttack", "FootLieutenantAttack"],
    # (FootBaton.Init: a FootLieutenant with its own melee and counter)
    "FootBaton": ["FootBatonAttack", None, None, None, None, "FootBatonCounterAttack", "FootBatonAttack"],
    "FootBlimp": [None, None, None, None, None, None, None],
    "Wingnut": ["WingnutTornadoAttack", None, None, None, None, None, None],
    # (FootGuandao.Reset / FootArbalest.Reset / FootElite.Reset: the default attack; the melee their own)
    "FootGuandao": ["FootGuandaoAttack", None, None, None, None, None, "FootGuandaoAttack"],
    # (FootTorch.Init / FootHammer.Init: FootGuandaos with their own melee)
    "FootTorch": ["FootTorchAttack", None, None, None, None, None, "FootTorchAttack"],
    "FootHammer": ["FootHammerAttack", None, None, None, None, None, "FootHammerAttack"],
    "FootArbalest": ["FootArbalestShoot", None, None, None, None, None, "FootArbalestAttack"],
    "FootElite": ["FootEliteAttack", None, None, None, None, None, "FootEliteAttack"],
    "Leatherhead": ["LeatherheadTailSlap", None, None, None, None, None, None],
    # (MouserModel3.Init: its melee the default attack)
    "MouserModel3": ["MouserModel3Attack", None, None, None, None, None, "MouserModel3Attack"],
    "Metalhead": ["MetalheadSavateKick", None, None, None, None, None, None],
    # (Triceraton.Reset: its punch the default attack and its melee)
    "Triceraton": ["TriceratonPunch", None, None, None, None, None, "TriceratonPunch"],
    "TriceratonEnforcer": ["TriceratonPunch", None, None, None, None, None, "TriceratonPunch"],
    "Zorax": ["ZoraxPunch", None, None, None, None, None, None],
    # (Servibot.Reset: its shot the default attack)
    "Servibot": ["ServibotShoot", None, None, None, None, None, None],
    "Baxter": ["BaxterPunchGun", None, None, None, None, None, None],
    # (FootDynamite.Init: FootBasic's melee, its dynamite the default attack; StoneWarrior.Init: its punch and finisher;
    # StoneWarriorGrenadier.Reset: its grenade the default attack)
    "FootDynamite": ["FootDynamiteThrow", "FootBasicAttack2", "FootBasicAttackFinisher", None, None, None, "FootBasicAttack"],
    "StoneWarrior": ["StoneWarriorPunch", None, "StoneWarriorPunchFinisher", None, None, None, "StoneWarriorPunch"],
    "StoneWarriorGrenadier": ["StoneWarriorGrenadierThrow", None, "StoneWarriorPunchFinisher", None, None, None,
                              "StoneWarriorPunch"],
    "GeneralTraag": ["GeneralTraagSwing", None, None, None, None, None, None],
    "ChromeDome": ["ChromeDomeHandFire", None, None, None, None, None, None],
    "Krang": ["KrangStrongKick", None, None, None, None, None, None],
    "Shredder": ["ShredderSlash1", None, None, None, None, None, None],
    "StatueOfTyranny": [None, None, None, None, None, None, None],
    "SuperShredder": ["SuperShredderShadowCounter", None, None, None, None, None, None],
    "ParadoxShredder": ["ParadoxShredderStandardAttack", None, None, None, None, None, None],
    # (KrangTorso.Init: its beam the default attack and its melee)
    "KrangTorso": ["KrangBeamAttack", None, None, None, None, None, "KrangBeamAttack"],
}
# Enemy classes whose ShouldCheckSurvivalPickupDrop is false (their overrides)
NO_SURVIVAL_PICKUP_DROP = {"Boss", "FootMotorcycle", "JumperGrabber"}
BREAKABLE_TYPES = ("Breakable", "BalloonMiniGame", "MetalheadGroundDud", "Turret", "MovingTurret", "BreakableDeactivator",
                   "SuperShredderClone")
# (their classes, for pooled ones of a class no scene object has)
NO_DROP_FALLBACK = {"Mouser": ["JumperGrabber"], "MotherMouser": ["JumperGrabber"], "Rat": ["JumperGrabber"]}
# Player.StatusEffectTypes
STATUS_EFFECT_TYPES = ["Whirlwind", "InfiniteNinjaPower", "Mutation", "Vampire", "Brute", "AllIn", "Trickster", "UltraRad",
                       "Chef", "Rush", "Healthier", "Count"]
# Bosses' attacks (Bebop.Init): standard, charge, blast, laser frenzy
# (Rocksteady.Init: standard, charge, blast first, grenade rain, then blast mid and last)
BOSS_ATTACKS = {"Bebop": ["BebopPunch", "BebopTackle", "BebopBlast", "BebopLaserFrenzy", None, None],
                "Rocksteady": ["RocksteadyKick", "RocksteadyCharge", "RocksteadyBlastFirst", "RocksteadyGrenadeRain",
                               "RocksteadyBlastMid", "RocksteadyBlastLast"],
                "Tenderizer": ["TenderizerDefense", None, None, None, None, None],
                "Dirtbag": ["DirtbagShovelSlap", None, "DirtbagPoke", "DirtbagBlindingFlash", None, None],
                "Groundchuck": ["GroundchuckKick", "GroundchuckCharge", "GroundchuckRocketHorn", None, None, None],
                "RatKing": ["RatKingSpiningKick", "RatKingSwingingCharge", None, None, None, None],
                # (Tokka.Init: slash and spinning shell; Rahzar.Init: its kick, its burp as the blast;
                # Tempestra.Init: only its zap, as the blast)
                "Tokka": ["TokkaSlash", "TokkaSpinningShell", None, None, None, None],
                "Rahzar": ["RahzarKick", None, "RahzarBurp", None, None, None],
                "Tempestra": [None, None, "TempestraZap", None, None, None],
                # (Wingnut.Init: its tornado, its dive as the blast, its missile as the laser frenzy)
                "Wingnut": ["WingnutTornadoAttack", None, "WingnutDiveAttack", "WingnutMissileAttackProjectile", None, None],
                # (Leatherhead.Init: tail slap, big bite, its grab, whack-a-mole)
                "Leatherhead": ["LeatherheadTailSlap", "LeatherheadBigBite", "LeatherheadBigBiteGrab",
                                "LeatherheadWhackAMole", None, None],
                # (Metalhead.Init: its savate kick; the punch and the rain apart)
                "Metalhead": ["MetalheadSavateKick", None, None, "MetalheadMissileRain", None, None],
                # (Zorax.Init: its punch; the laser blast apart)
                "Zorax": ["ZoraxPunch", None, None, None, None, None],
                # (Baxter.Init: its punch gun; the quick fire apart)
                "Baxter": ["BaxterPunchGun", None, None, None, None, None],
                # (GeneralTraag.Init: its swing; the bazooka apart)
                "GeneralTraag": ["GeneralTraagSwing", None, None, None, None, None],
                # (ChromeDome.Init: its hand fire; the missiles and the punch apart)
                "ChromeDome": ["ChromeDomeHandFire", None, None, None, None, None],
                # (Slash.Init: his spinning strike; the rest apart)
                "Slash": ["SlashSpinningStrike", None, None, None, None, None],
                # (Krang.Init: his strong kick; the rocket punch apart)
                "Krang": ["KrangStrongKick", None, None, None, None, None],
                # (Shredder.Init: his first slash; the rest apart)
                "Shredder": ["ShredderSlash1", None, None, None, None, None],
                # (StatueOfTyranny.Init: its attacks apart)
                "StatueOfTyranny": [None, None, None, None, None, None],
                # (SuperShredder.Init: his shadow counter; the rest apart)
                "SuperShredder": ["SuperShredderShadowCounter", None, None, None, None, None],
                # (ParadoxShredder.Init: his standard attack; his combo's next ones apart)
                "ParadoxShredder": ["ParadoxShredderStandardAttack", None, None, None, None, None]}


def fx_anim_path(set_path):
    """An FX object's set: a character's own effects come from its effects-only subset (pack_anims.py)."""
    return effect_subset_path(set_path) or anim_path(set_path)


def anim_path(set_path):
    return "anim/" + set_path.replace("\\", "/").replace("2d/Animations/", "") + ".anm"


def merge_rooms(rooms):
    """A stage of several scenes (rooms, Stage.Init's): one level with each room's objects in turn (an object's "room",
    its references to others by name or in groups the room's own), the rest (pools, cutscenes, particles) the
    stage's. Group names are scoped to their room past the first."""
    level = rooms[0]
    level["rooms"] = []
    # (the strings: every room's, as each scene's exports only those its own objects use: Stage 7's Bebop & Rocksteady,
    # in its last room)
    strings = {}
    for room in rooms:
        strings.update(room.get("strings", {}))
    level["strings"] = strings
    objects, groups = [], {}
    for r, room in enumerate(rooms):
        level["rooms"].append({"scene": room["scene"], "first": len(objects), "count": len(room["objects"])})
        scope = (lambda n: n) if r == 0 else (lambda n, r=r: "%d|%s" % (r, n))
        for name, g in room["groups"].items():
            groups[scope(name)] = g
        for o in room["objects"]:
            o["room"] = r
            p = o["props"]
            for w in (p.get("Waves") or []) + (p.get("EndOfBlockActivation") or []):
                if w.get("Group"):
                    w["Group"] = scope(w["Group"])
            for sm in p.get("Summons") or []:
                if sm.get("SpawnGroup"):
                    sm["SpawnGroup"] = scope(sm["SpawnGroup"])
            if o["type"] in ("GeneralTraag", "ChromeDome") and p.get("SpawnGroup"):  # (its summons' group)
                p["SpawnGroup"] = scope(p["SpawnGroup"])
            objects.append(o)
        if r > 0:
            known = {pl["key"] for pl in level["pools"]}
            level["pools"] += [pl for pl in room["pools"] if pl["key"] not in known]
            for key in ("cutscenes", "particles"):
                for k, v in room.get(key, {}).items():
                    level.setdefault(key, {}).setdefault(k, v)
    level["objects"] = objects
    level["groups"] = groups
    return level


def main():
    # pack_level.py <level.json> <out.lvl> [<the stage's next rooms' json>...]
    src, dst = sys.argv[1], sys.argv[2]
    def without_spawned(lv):
        # (Pool objects already spawned when the level was exported, by its setup (a hazard's active particles):
        # the port spawns its own the same way.)
        lv["objects"] = [o for o in lv["objects"] if not o.get("pool")]
        return lv
    level = merge_rooms([without_spawned(json.load(open(f, encoding="utf-8"))) for f in [src] + sys.argv[3:]])
    attack_index = {name: i for i, name in enumerate(level["attacks"])}
    # The level's own copies of shared sets for its props (tools/prop_subsets.py), where they've been packed
    # (tools/pack_prop_subsets.py): {the set: its copy's romfs path}
    romfs_dir = os.path.dirname(os.path.dirname(os.path.abspath(dst)))
    anim_json_dir = os.path.join(EXTRACTED, "anims")
    rooms_raw = [json.load(open(f, encoding="utf-8")) for f in [src] + sys.argv[3:]]
    shared = prop_subsets.stage_object_sets(os.path.dirname(os.path.abspath(src)))
    prop_copies = {s: "anim/" + copy + ".anm"
                   for s, (copy, _) in prop_subsets.subsets_for(rooms_raw, shared, anim_json_dir).items()
                   if os.path.exists(os.path.join(romfs_dir, "anim", copy + ".anm"))}
    # Each room's stage file's anims by name (tools/TMNTExtract stages: where the stage file has each decoration)
    decor = [defaultdict(list) for _ in level["rooms"]]
    tex_decor = [defaultdict(list) for _ in level["rooms"]]  # (and its static images, the same way)
    tex_sprites = [[] for _ in level["rooms"]]  # (each room's static images in its stage file's order: its sprites')
    for r, rm in enumerate(level["rooms"]):
        path = os.path.join(EXTRACTED, "survival_stage" if level.get("survival") else "stages",
                            rm["scene"].replace("\\", "/") + ".json")
        if os.path.exists(path):
            doc = json.load(open(path, encoding="utf-8"))
            for a in doc["anims"]:
                if a["common"].get("name"):
                    decor[r][a["common"]["name"]].append(a["common"]["pos"])
            for t in doc["textures"]:
                if t["common"].get("name"):
                    tex_decor[r][t["common"]["name"]].append(t["common"]["pos"])
                tex_sprites[r].append((t["common"].get("name") or "", t["common"]["pos"]))

    def fade_colors(p, own):
        """An object's color and its triggered fade's (white by default); the port fades the alpha only"""
        c, t = p.get(own) or [255, 255, 255, 255], p.get("TriggeredColor") or [255, 255, 255, 255]
        assert c == t or (c[:3] == [255, 255, 255] and t[:3] == [255, 255, 255]), "a colored triggered fade isn't ported"
        return c, t

    def decor_pos(o, p, places_by_name=decor):
        """A BasicAnim's (or texture's) decoration's place: where its stage file has it (its own place if it's there,
        or no other)"""
        pos = p.get("InitialPosition") or p["Position"]
        places = places_by_name[o["room"]].get(p.get("Name") or "", [])
        return places[0] if len(places) == 1 and pos not in places else pos

    def stage_sprite(o, p):
        """The stage file's static image a TextureGameObject is: the one of its name at its decoration's place, else
        the first there (-1: none)"""
        dp = decor_pos(o, p, tex_decor)
        at = [i for i, (_, pos) in enumerate(tex_sprites[o["room"]]) if pos == dp]
        named = [i for i in at if tex_sprites[o["room"]][i][0] == (p.get("Name") or "")]
        return named[0] if named else at[0] if at else -1

    group_names = list(level["groups"])
    group_index = {name: i for i, name in enumerate(group_names)}

    objects, enemies, camblocks, waves, groups, members, pools, spawners = [], [], [], [], [], [], [], []
    end_blocks = []  # (CameraBlockTrigger.EndOfBlockActivation, as waves: group, startActive)
    equip_pairs, projectiles = [], []
    PROJECTILE_TYPES = ("Throwable", "Projectile", "SplinterSuperFlyingKick", "KaraiSuperFlyingKick",
                        "KaraiSpecialAttackProjectile", "Boomerang", "RahzarBurp", "MetalheadMissile",
                        "ChromeDomeMissile")
    breakables, triggers, bosses, pickups, coordinators, hazards = [], [], [], [], [], []
    autoscrolls, sequencers, arrangements, vehicle_spawners, static_hazards = [], [], [], [], []
    room_exits = []
    exotics = []
    how_to_play = []
    survival_portals = []
    # Cutscenes, their casts and their actions (every chapter's, in order).
    cutscenes, cutscene_casts, cutscene_actions, cutscene_players, cutscene_vos = [], [], [], [], []
    cutscene_index = {}
    for path, cs in level.get("cutscenes", {}).items():
        cutscene_index[path] = len(cutscenes)
        cast_index = {c["Id"]: i for i, c in enumerate(cs["Casting"])}
        actions = [a for ch in cs["Chapters"] for a in ch["Actions"]]
        values = dict(cs)
        values.update({"@firstCast": len(cutscene_casts), "@castCount": len(cs["Casting"]),
                       "@firstAction": len(cutscene_actions), "@actionCount": len(actions)})
        cutscenes.append(lf.pack(lf.CUTSCENE_FIELDS, values, attack_index))
        for c in cs["Casting"]:
            v = dict(c)
            v["@kind"] = lf.CUTSCENE_CAST_KINDS.index(c["$type"])
            v["@objectName"] = c.get("GameObjectName") or c["Name"]
            v["@animSet"] = anim_path(c["AnimationSet"]) if c.get("AnimationSet") else ""
            v["@text"] = level.get("strings", {}).get(c.get("TextID") or "", c.get("TextID") or "")  # its English text
            v["@font"] = c.get("Font") or ""
            v["@alignment"] = {"Left": 0, "Center": 1, "Centered": 1, "Right": 2}.get(c.get("Alignment"), 0) if isinstance(c.get("Alignment"), str) else 0
            cutscene_casts.append(lf.pack(lf.CUTSCENE_CAST_FIELDS, v, attack_index))
        for a in actions:
            v = dict(a)
            v["@kind"] = lf.CUTSCENE_ACTION_KINDS.index(lf.CUTSCENE_ACTION_ALIASES.get(a["$type"], a["$type"]))
            v["@cast"] = cast_index.get(a.get("Cast"), -1)
            tgt = a.get("TargetCastID") or a.get("SpawnTargetCastID")
            v["@targetCast"] = cast_index.get(tgt, -1) if tgt else -1
            v["@pos"] = a.get("Position") or a.get("Target") or a.get("SpawnTargetPosition") or [0, 0, 0]
            v["@easeType"] = lf.EASING_TYPES.index(a["EaseType"]) if "EaseType" in a else 0
            v["@easeDirection"] = lf.EASING_DIRECTIONS.index(a["EaseDirection"]) if "EaseDirection" in a else 0
            v["@animByName"] = bool(a.get("AnimationName"))
            v["@anim"] = a.get("AnimationName") or a.get("Animation") or ""
            v["@flag"] = a.get("IsVisible", a.get("IsFlipped", a.get("EnableCollisions", False)))
            v["@fadeOut"] = a.get("AlphaFadeType") == "Out" or a.get("FadeType") == "Out"
            v["@sound"] = a.get("SndID") or a.get("Music") or ""
            v["@firstVO"] = len(cutscene_vos)
            v["@voCount"] = len(a.get("VOs") or [])
            if a["$type"] == "PlayVoiceOverOnCharacter":
                assert a.get("Character"), "PlayVoiceOverOnCharacter on a random character isn't ported"
                a = dict(a, VOs=[{"Character": a["Character"], "Sound": "VO\\" + a["Character"] + "\\" + a["VO"]}])
                v["@voCount"] = 1
            for o in a.get("VOs") or []:
                cutscene_vos.append(lf.pack(lf.CUTSCENE_VO_FIELDS, o, attack_index))
            cutscene_actions.append(v)  # (packed once the pools are known: SpawnGameObject's)
    fxs, particle_fxs, basic_anims, textures = [], [], [], []
    FX_TYPES = ("FX", "ParticleFX")
    # Particle systems, flattened: projects, then their emitter instances, emitter patterns (with their particle
    # instances) and particle patterns.
    projects, emitter_instances, emitter_patterns, particle_instances, particle_patterns = [], [], [], [], []
    project_index = {}

    def anim_or_empty(path):
        return anim_path(path) if path else ""

    for path, proj in level.get("particles", {}).items():
        project_index[path] = len(projects)
        values = {"@firstEmitterInstance": len(emitter_instances), "@emitterInstanceCount": len(proj["EmitterInstances"]),
                  "@firstEmitterPattern": len(emitter_patterns), "@emitterPatternCount": len(proj["EmitterPatterns"]),
                  "@firstParticlePattern": len(particle_patterns), "@particlePatternCount": len(proj["ParticlePatterns"])}
        projects.append(lf.pack(lf.PARTICLE_PROJECT_FIELDS, values, attack_index))
        for ei in proj["EmitterInstances"]:
            emitter_instances.append(lf.pack(lf.EMITTER_INSTANCE_FIELDS, ei, attack_index))
        for ep in proj["EmitterPatterns"]:
            values = dict(ep)
            values["@firstParticleInstance"] = len(particle_instances)
            values["@particleInstanceCount"] = len(ep["ParticleInstances"])
            emitter_patterns.append(lf.pack(lf.EMITTER_PATTERN_FIELDS, values, attack_index))
            for pi in ep["ParticleInstances"]:
                particle_instances.append(lf.pack(lf.PARTICLE_INSTANCE_FIELDS, pi, attack_index))
        for pp in proj["ParticlePatterns"]:
            values = dict(pp)
            values["@animSet"] = anim_or_empty(pp["AnimationPath"])
            particle_patterns.append(lf.pack(lf.PARTICLE_PATTERN_FIELDS, values, attack_index))
    # Names and objects within a room (references are local to the object's room: its index there)
    name_indexes = [{} for _ in level["rooms"]]
    for i, o in enumerate(level["objects"]):
        rm = level["rooms"][o["room"]]
        name_indexes[o["room"]].setdefault(o["props"].get("Name"), i - rm["first"])
    # Pools (enemies, projectiles, effects...), after the scenes' objects.
    scene_count = len(level["objects"])
    type_bases = {o["type"]: o["baseTypes"] for o in level["objects"] if o.get("baseTypes")}
    by_id = {o["props"].get("Id"): i for i, o in enumerate(level["objects"])}
    pool_index, pooled = {}, []
    # GameObjectPoolManager.AddOwnedPool (RatKing.StateIntro: each player's own rats, for the stampede's bites; up to
    # the port's two players): a copy of its rat pool for each, named for the player
    for pl in list(level["pools"]):
        if pl["key"] == "Enemy\\Boss\\Rat" and any(o["type"] == "RatKing" for o in level["objects"]):
            for player in range(2):
                owned = []
                for i, o in enumerate(pl["objects"]):
                    c = json.loads(json.dumps(o))
                    c["props"]["Name"] = "POOLED_Player%d_Rat_%03d" % (player, i)
                    owned.append(c)
                level["pools"].append({"key": "Player%d:" % player + pl["key"], "objects": owned})
    # (Pickups and breakables only when something spawns them: a minigame's prize, a frog coaster's drops)
    spawned_items = {o["props"].get("PickupPath") for o in level["objects"] if o["type"] == "BalloonMiniGameCoordinator"}
    spawned_items |= {d["Path"] for o in level["objects"] if o["type"] == "LeatherheadFrogCoaster"
                      for d in o["props"].get("Drops") or []}
    spawned_items |= {o["props"].get("GroundDudPath") for pl in level["pools"] for o in pl["objects"]
                      if o["type"] == "MetalheadMissile"}
    if "survival" in level:  # (SurvivalManager.Init's pools: the chef's pickups, the crystal shards)
        spawned_items |= {"Survival\\ChefPickup", "Survival\\CrystalShardPickup"}
    if any(o["type"] == "ChromeDome" for o in level["objects"]):  # (ChromeDome.BarrelPath: the barrel he drops)
        spawned_items.add("Enemy\\Boss\\ChromeDomeBarrel")
    if any(o["type"] == "SuperShredder" for o in level["objects"]):  # (SuperShredder.Init: his turrets and their sparks)
        spawned_items |= {"Enemy\\Boss\\SuperShredderClone", "FX\\SuperShredderFireLinkParticle"}
    for pl in level["pools"]:
        if pl["key"] in spawned_items and pl["objects"]:
            pass
        elif pl["key"].startswith("SceneInstance:") and pl["objects"] and (pl["objects"][0]["type"] in BREAKABLE_TYPES or
                                                                           pl["objects"][0]["type"] == "Boulder"):
            pass  # (a camera block's repeated wave: copies of its breakables, a survival arena's turrets, its cars)
        elif not pl["objects"] or (pl["objects"][0]["type"] not in ENEMY_ATTACKS and pl["objects"][0]["type"] not in PROJECTILE_TYPES and
                                 pl["objects"][0]["type"] not in FX_TYPES and pl["objects"][0]["type"] != "AnimatedSpawner" and
                                 not (pl["objects"][0]["type"] == "Manhole" and "Boss" in pl["key"])):  # (Dirtbag's hole traps)
            continue
        key = pl["key"]
        # (The pools are the whole stage's: a scene instance pool of another scene's object isn't this scene's.)
        if key.startswith("SceneInstance:") and key[len("SceneInstance:"):] not in by_id:
            continue
        scene_obj, scene_room = -1, 0
        if key.startswith("SceneInstance:"):  # (its object: by its index in its own room)
            src_i = by_id[key[len("SceneInstance:"):]]
            scene_room = level["objects"][src_i]["room"]
            scene_obj = src_i - level["rooms"][scene_room]["first"]
            for o in pl["objects"]:
                o["room"] = scene_room
                o["copyOf"] = src_i  # (the scene object it's a copy of)
        pool_index[key] = len(pools)
        pools.append(lf.pack(lf.POOL_FIELDS, {"@key": key, "@firstObject": scene_count + len(pooled),
                                              "@count": len(pl["objects"]), "@sceneObject": scene_obj,
                                              "@sceneRoom": scene_room}, attack_index))
        pooled.extend(pl["objects"])

    # Scene2d.Init: objects in any GameMode group not named for the game's mode (the export's: arcade, or story mode's)
    # are removed. (The export ran it: they're mostly gone already, their members -1. Any left keep their slot here,
    # as nothing.)
    mode = level.get("gameMode", "Arcade")
    other_modes = set()
    for name, g in level["groups"].items():
        if g["type"] == "GameMode" and mode not in name:
            r = int(name.split("|")[0]) if "|" in name else 0
            other_modes.update(level["rooms"][r]["first"] + m for m in g["members"] if m >= 0)

    for oi, o in enumerate(level["objects"] + pooled):
        p = o["props"]
        name_index = name_indexes[o.get("room", 0)]
        kind, data = 0, -1
        if oi in other_modes:
            pass
        elif o["type"] in ENEMY_ATTACKS:
            kind, data = 1, len(enemies)
            values = dict(p)
            values["@kind"] = o["type"]
            values["@boss"] = -1
            values["@specialAttack"] = {"RoadkillRodney": "RoadkillRodneyLassoGrab", "RoadkillRodneyTurbo": "RoadkillRodneyLassoGrab",
                                        "RoadkillRodneySurvival": "RoadkillRodneyLassoGrab",
                                        "FootMotorcycle": "FootMotoExplosion", "FootWhip": "FootWhipGrabAttack"}.get(o["type"])
            values["@specialAttack2"] = {"RoadkillRodneyTurbo": "RoadkillRodneyTurboGrenadeDrop",
                                         "RoadkillRodneySurvival": "RoadkillRodneySurvivalRank2GrenadeDrop"}.get(o["type"])
            if o["type"] == "RoadkillRodneySurvival":
                values["@specialAttack3"] = "RoadkillRodneySurvivalRank3GrenadeDrop"
            if o["type"] == "FootKunai":
                values["@specialAttack"] = "FootKunaiThrow"
            if o["type"] in ("Mouser", "MotherMouser", "Rat"):  # (Mouser.Init / MotherMouser.Init)
                values["@specialAttack"] = "MouserCharge"
                values["@specialAttack2"] = "MotherMouserGrab" if o["type"] == "MotherMouser" else "MouserGrab"
                values["@specialAttack3"] = "RatKingPiedPiperSpawn" if o["type"] == "Rat" else None
            if o["type"] == "PizzaMonster":  # (PizzaMonster.Init: its stretched attack and its grab)
                values["@specialAttack"] = "PizzaMonsterStretchAttack"
                values["@specialAttack2"] = "PizzaMonsterGrab"
            if o["type"] == "FootBallAndChain":  # (its idle attack: the ball always hurts)
                values["@specialAttack"] = "FootBallAndChainIdle"
            if o["type"] == "FootSpear":  # (FootSpear.Init)
                values["@specialAttack"] = "FootSpearCharge"
                values["@specialAttack2"] = "FootSpearPoke"
                values["@specialAttack3"] = "FootSpearIdle"
            if o["type"] in ("FootGuandao", "FootHammer"):  # (its idle guandao always hurts; FootHammer's never does)
                values["@specialAttack3"] = "FootGuandaoIdle"
            if o["type"] == "FootTorch":  # (FootTorch.Init: its idle torch, the fire it leaves after a miss, its poke)
                values["@specialAttack3"] = "FootTorchIdle"
                values["@specialAttack"] = "FootTorchFireProjectile"
                values["@specialAttack2"] = "FootTorchPoke"
            if o["type"] == "FootBaton":  # (FootBaton.Init: the hit a blocked player takes)
                values["@specialAttack"] = "FootBatonBlockAttack"
            if o["type"] == "MouserModel3":  # (its grab and throw, the mousers it lets out)
                values["@specialAttack"] = "MouserModel3Grab"
                values["@specialAttack2"] = "MouserModel3Throw"
                values["@deathMouserPool"] = pool_index.get(p.get("DeathMouserSpawnPath") or "", -1)
            if o["type"] in ("StoneWarrior", "StoneWarriorGrenadier"):  # (StoneWarrior.Init: its charge)
                values["@specialAttack"] = "StoneWarriorCharge"
            if o["type"] in ("Triceraton", "TriceratonEnforcer"):  # (Triceraton.Init)
                values["@specialAttack"] = "TriceratonCharge"
                values["@specialAttack2"] = "TriceratonShoot"
                values["@specialAttack3"] = "TriceratonPoke"
                values["@specialAttack4"] = "TriceratonPokeTrigger"
            if o["type"] == "Zorax":  # (Zorax.Init: its horns)
                values["@specialAttack3"] = "ZoraxPoke"
                values["@specialAttack4"] = "ZoraxPokeTrigger"
            if o["type"] in ("TriceratonEnforcer", "Zorax"):  # (EnforcerShield.AnimationSetPath)
                values["@shieldAnimSet"] = anim_path("2d\\Animations\\Enemies\\Triceraton\\Shield\\Shield")
            if o["type"] == "FootElite":  # (FootElite.Init: its kunai throw)
                values["@specialAttack"] = "FootEliteKunaiThrow"
            if o["type"] == "FootBlimp":
                for axis in ("X", "Z"):
                    curve = p["IncomingCurve" + axis]
                    keys = curve["KeyCollection"]
                    assert len(keys) <= lf.CURVE_MAX_KEYS, "blimp curve: too many keys"
                    values[f"@blimpInCurve{axis}Count"] = len(keys)
                    values[f"@blimpInCurve{axis}PreLoop"] = curve["PreLoop"]
                    values[f"@blimpInCurve{axis}PostLoop"] = curve["PostLoop"]
                    values[f"@blimpInCurve{axis}"] = keys
                # (FootBlimp.Init: EnemySpawnPath1-5 join the list)
                spawns = list(p.get("EnemySpawns") or [])
                for k in range(1, 6):
                    if p.get(f"EnemySpawnPath{k}"):
                        spawns.append({"EnemySpawnPath": p[f"EnemySpawnPath{k}"], "DelayRange": [0.1, 0.25]})
                values["@blimpSpawnCount"] = len(spawns)
                values["@blimpSpawns"] = [{"@pool": pool_index.get(sp["EnemySpawnPath"], -1),
                                           "DelayRange": sp["DelayRange"]} for sp in spawns]
            if o["type"] == "Knucklehead":
                values["@specialAttack"] = "KnuckleheadDropAttack"
                values["@pilotPool"] = pool_index.get(p.get("PilotPath") or "", -1)
            if o["type"] == "KrangTorso":  # (KrangTorso.Init: its tornado; its owner, its beam's hazards)
                values["@specialAttack"] = "KrangTornadoAttack"
                values["@ktOwnerInstance"] = name_index.get(p.get("OwnerObjectName"), -1)
                values["@ktBeamHazardPool"] = pool_index.get(p.get("BeamHazardPath") or "", -1)
                values["@ktGrudgeHitCountNormal"] = p["GrudgeHitCountNormal"]
                values["@ktGrudgeHitCountEnraged"] = p["GrudgeHitCountEnraged"]
            if o["type"] == "MotherMouser":
                values["@mouserSpawnMaxInstances"] = p["MouserSpawnMaxInstances"]["Values"]  # (MultiplayerInt: 1 to 6 players)
                values["@mousersToSpawn"] = p["MousersToSpawn"]["Values"]
                values["@survivalLifetimeSpawnMaxInstances"] = p.get("SurvivalLifetimeSpawnMaxInstances", 20)
                values["@mouserSpawnPool"] = pool_index.get(p.get("MouserSpawnPath") or "", -1)
            values["@slideAnim"] = p.get("SlideAnim") or "MotorcycleFall"
            values["@riderPool"] = pool_index.get(p.get("RiderPath") or "", -1)
            lanes = p.get("LanesY") or []
            assert not lanes or p.get("AimAtPlayer"), "FootMotorcycle LanesY isn't ported"
            values["@laneCount"] = len(lanes)
            values["@spawnCoordinator"] = name_index.get(o.get("spawnCoordinator"), -1) if o.get("spawnCoordinator") else -1
            orig = level["objects"][o["copyOf"]] if "copyOf" in o else None
            values["@spawnCoordinatorCopyOf"] = (name_index.get(orig.get("spawnCoordinator"), -1)
                                                 if orig and orig.get("spawnCoordinator") else -1)
            values["@initialAnim"] = o.get("animatorAnim") or ""
            values["@rank2OverlayAnimSet"] = anim_or_empty(p.get("Rank2OverlayAnimationSet"))
            values["@rank3OverlayAnimSet"] = anim_or_empty(p.get("Rank3OverlayAnimationSet"))
            # (Enemy.ShouldCheckSurvivalPickupDrop: false for Boss, FootMotorcycle and JumperGrabber and theirs)
            # (a pool's object has no baseTypes in the export: those of a scene object of its class)
            bases = o.get("baseTypes") or type_bases.get(o["type"]) or NO_DROP_FALLBACK.get(o["type"], [])
            values["@checkSurvivalPickupDrop"] = not ({o["type"], *bases} & NO_SURVIVAL_PICKUP_DROP)
            if o["type"] in BOSS_ATTACKS:
                values["@boss"] = len(bosses)
                bv = dict(p)
                for n, a in zip(("@standardAttack", "@chargeAttack", "@blastAttack", "@laserFrenzyAttack",
                                 "@blastMidAttack", "@blastLastAttack"),
                                BOSS_ATTACKS[o["type"]]):
                    bv[n] = a
                sm = p.get("Summons") or []
                assert len(sm) <= 8, "too many boss summons"
                bv["@summonCount"] = len(sm)
                for i, s in enumerate(sm):
                    bv[f"@summonHPRatio{i}"] = s["HPRatio"]
                    bv[f"@summonCooldown{i}"] = s["SpawnCooldown"]
                    bv[f"@summonOnce{i}"] = s["SummonOnce"]
                    bv[f"@summonGroup{i}"] = group_index.get(s["SpawnGroup"], -1)
                for k in ("GrudgeHitCountNormal", "GrudgeHitCountEnraged", "GrudgeRememberDurationNormal",
                          "GrudgeRememberDurationEnraged"):
                    if k in p:  # (a BossHenchman's: not the statue's)
                        bv["@" + k[0].lower() + k[1:]] = p[k]["Values"]  # (MultiplayerInt/Float: 1 to 6 players)
                bv["@bossPostDeathWaitDuration"] = level["gameSettings"]["BossPostDeathWaitDuration"]
                bv["@blastFXAnimSet"] = anim_or_empty(p.get("BlastFXAnimationSet") or
                                                      (p.get("SpecialFXAnimationPath") if o["type"] == "Wingnut" else None))
                bv["@shouldChangeMusic"] = (o["type"] not in ("Krang", "Rahzar", "Tokka", "SuperShredder", "ParadoxShredder") and  # (their ShouldChangeMusic)
                                            not (o["type"] == "Shredder" and p.get("PoolObject")))
                if o["type"] == "RatKing":  # (RatKing.Init: its grab, swing and throw; its rat pools)
                    bv["@grabAnticAttack"] = "RatKingGrab"
                    bv["@grabSwingAroundAttack"] = "RatKingGrabSwingAroundAttack"
                    bv["@ratKingThrowAttack"] = "RatKingThrow"
                    bv["@playerSlidingKickAttack"] = "PlayerSlidingKick"
                    bv["@ratPool"] = pool_index.get(p.get("RatTemplatePath") or "", -1)
                    bv["@ratPiedPiperPool"] = pool_index.get(p.get("RatPiedPiperTemplatePath") or "", -1)
                    bv["@ratOwnedPool"] = pool_index.get("Player0:" + (p.get("RatTemplatePath") or ""), -1)
                    bv["@fluteNotesFXPath"] = "FX\\FluteNotes"
                    bv["@maxRatsSpawned"] = p["MaxRatsSpawned"]["Values"]  # (MultiplayerInt: 1 to 6 players)
                if o["type"] == "Tokka":  # (its spinning shell, as Groundchuck's bull charge)
                    bv["BullChargeTurnSpeedFactor"] = p["SpinningShellTurnSpeedFactor"]
                    bv["BullChargeSpeedY"] = p["SpinningShellSpeedY"]
                    bv["BullChargeDuration"] = p["SpinningShellDuration"]
                if o["type"] == "Tempestra":  # (its zap ring, the henchmen it brings in)
                    bv["@tokkaInstance"] = name_index.get(p.get("TokkaInstanceHandle"), -1)
                    bv["@rahzarInstance"] = name_index.get(p.get("RahzarInstanceHandle"), -1)
                if o["type"] == "GeneralTraag":
                    bv["@traagShootAttack"] = "GeneralTraagShoot"
                    bv["@traagSpawnGroup"] = group_index.get(p.get("SpawnGroup") or "", -1)
                    bv["@traagShieldPool"] = pool_index.get("Enemy\\Boss\\GeneralTraagShield", -1)
                if o["type"] == "Slash":  # (Slash.Init: his grab, swing and throws (the Rat King's fields); the rest)
                    bv["@grabAnticAttack"] = "SlashGrab"
                    bv["@grabSwingAroundAttack"] = "SlashGrabSwingAroundAttack"
                    bv["@ratKingThrowAttack"] = "SlashPlayerThrow"
                    bv["@playerSlidingKickAttack"] = "PlayerSlidingKick"
                    bv["SwingAnim"] = p.get("GrabSwingAnim") or "Tornadograbloop"
                    bv["SwingEndAnim"] = p.get("GrabSwingEndAnim") or "Tornadograbthrow"
                    bv["@slashShellDefenseAttack"] = "SlashShellDefenseAttack"
                    bv["@slashBoulderThrowAttack"] = "SlashBoulderThrowAttack"
                    bv["@slashSpikeFallAttack"] = "SlashSpikeProjectile"
                    bv["@slashThrowablePool"] = pool_index.get(p.get("ThrowablePath") or "Throwable\\SlashBoulder", -1)
                if o["type"] == "Shredder":  # (Shredder.Init: his attacks, the clones' pool and spots)
                    bv["@shSlash2Attack"] = "ShredderSlash2"
                    bv["@shSlash3Attack"] = "ShredderSlash3"
                    bv["@shSavateAttack"] = "ShredderLegendarySavate"
                    bv["@shSavateReboundAttack"] = "ShredderLegendarySavateRebound"
                    bv["@shThunderAttack"] = "ShredderThunderAttack"
                    bv["@shClonePool"] = pool_index.get(p.get("CloneActorPath") or "", -1)
                    col = p.get("CloneAuraFXColor") or [0, 0, 0, 255]
                    rgba = col[0] | (col[1] << 8) | (col[2] << 16) | (col[3] << 24)  # (RGBA, as a signed word)
                    bv["@shCloneAuraFXColor"] = rgba - (1 << 32) if rgba >= 1 << 31 else rgba
                    bv["@shIsClone"] = bool(p.get("PoolObject"))
                    # (the stage's CutsceneNodes named Clone..., in order; a clone has its creator's attack positions)
                    spots = [q["props"]["Position"] for q in level["objects"]
                             if q["type"] == "CutsceneNode" and (q["props"].get("Name") or "").startswith("Clone")]
                    assert len(spots) <= 4, "too many Shredder clone spots"
                    bv["@shCloneSpawnCount"] = len(spots)
                    for k, v in enumerate(spots):
                        bv[f"@shCloneSpawn{k}"] = v
                    if p.get("PoolObject"):
                        main = [q["props"] for q in level["objects"] if q["type"] == "Shredder"]
                        assert len(main) == 1, "a Shredder clone needs its one creator"
                        for k in ("AttackPositionTopLeft", "AttackPositionTopRight", "AttackPositionBottomLeft",
                                  "AttackPositionBottomRight"):
                            bv[k] = main[0][k]
                if o["type"] in ("SuperShredder", "ParadoxShredder"):  # (SuperShredder.Init)
                    paradox = o["type"] == "ParadoxShredder"  # (ParadoxShredder.Init: his own attacks)
                    bv["@ssBurstAttack"] = "ParadoxShredderBurstProjectile" if paradox else "SuperShredderBurstProjectile"
                    bv["@ssFireTrailAttack"] = "ParadoxShredderFireTrailProjectile" if paradox else "SuperShredderBurstProjectile"
                    bv["@psParadox"] = paradox
                    if paradox:
                        bv["@psComboAttack1Grudge"] = "ParadoxShredderStandardAttackGrudge"
                        bv["@psComboAttack2"] = "ParadoxShredderStandardAttack2"
                        bv["@psComboAttack3"] = "ParadoxShredderStandardAttack3"
                    bv["@ssMutagenAttack"] = "SuperShredderMutagen"
                    bv["@ssGrabAnticAttack"] = "SuperShredderGrab"
                    bv["@ssThrowAttack"] = "SuperShredderThrow"
                    bv["@ssAfterImagePool"] = pool_index.get(p.get("AfterImageFX") or "", -1)
                    bv["@ssClonePool"] = pool_index.get("Enemy\\Boss\\SuperShredderClone", -1)
                    bv["@ssParticlePool"] = pool_index.get("FX\\SuperShredderFireLinkParticle", -1)
                    bv["@ssCollisionBox"] = p.get("CollisionBox") or [0, 0, 0, 0]
                    spots = [q["props"]["Position"] for q in level["objects"]
                             if q["type"] == "CutsceneNode" and (q["props"].get("Name") or "").startswith("Clone") and
                             q.get("room", 0) == o.get("room", 0)]
                    assert len(spots) <= 4, "too many Super Shredder clone spots"
                    bv["@ssCloneSpawnCount"] = len(spots)
                    for k, v in enumerate(spots):
                        bv[f"@ssCloneSpawn{k}"] = v
                if o["type"] == "StatueOfTyranny":  # (StatueOfTyranny.Init)
                    bv["@stPoundWaveAttack"] = "StatuePoundWave"
                    bv["@stTiaraLaserAttack"] = "StatueTiaraLaser"
                    bv["@stMaraPalmsAttack"] = "StatueMaraPalms"
                    bv["@stBallisticScreamAttack"] = "StatueBallisticScream"
                    bv["@stMuzzleFlashPool"] = pool_index.get(p.get("MaraPalmsMuzzleFlashFXPath") or "", -1)
                    bv["@stKrangAnimSet"] = anim_or_empty(p.get("KrangAnimationPath"))
                    bv["@stAntennaAnimSet"] = anim_or_empty(p.get("AntennaAnimationPath"))
                    bv["@stSpecialFXAnimSet"] = anim_or_empty(p.get("SpecialFXAnimationPath"))
                if o["type"] == "Krang":
                    bv["@krangTorsoInstance"] = name_index.get(p.get("TorsoObjectName"), -1)
                    bv["@krangRocketPunchAttack"] = "KrangRocketPunch"
                if o["type"] == "ChromeDome":
                    bv["@cdMissileLaunchAttack"] = "ChromeDomeMissileLaunch"
                    bv["@cdPunchAttack"] = "ChromeDomeFirstPersonPunch"
                    bv["@cdSpawnGroup"] = group_index.get(p.get("SpawnGroup") or "", -1)
                    bv["@cdBarrelPool"] = pool_index.get("Enemy\\Boss\\ChromeDomeBarrel", -1)
                    bv["@cdPOVAnimSet"] = anim_path("2d\\Animations\\Bosses\\ChromeDome\\POV\\POV")
                if o["type"] == "Baxter":
                    bv["@bxShootAttack"] = "BaxterShoot"
                    bv["@bxMouserPool"] = pool_index.get(p.get("MouserTemplatePath") or "", -1)
                    bv["@bxShieldAnimSet"] = anim_path("2d\\Animations\\Bosses\\Baxter\\Shield\\Shield")
                if o["type"] == "Zorax":
                    bv["@zxLaserBlastAttack"] = "ZoraxLaserBlast"
                    bv["@stampedePool"] = pool_index.get(p.get("StampedePath") or "", -1)
                if o["type"] == "Metalhead":
                    bv["@mhPunchDiagonalAttack"] = "MetalheadExtendedPunchDiagonal"
                    bv["@mhPunchHorizontalAttack"] = "MetalheadExtendedPunchHorizontal"
                    bv["@mhMissileDudAttack"] = "MetalheadMissileRainDudProjectile"
                    bv["@mhShieldAttack"] = "MetalheadShield"
                if o["type"] == "Tenderizer":  # (Tenderizer.Init: no roll-over attack in the list, so its body's)
                    bv["@bodyAttack"] = "TenderizerBody"
                    bv["@machineGunAttack"] = "TenderizerMachineGun"
                    bv["@dynamiteAttack"] = "TenderizerDynamite"
                    bv["@rollOverAttack"] = "TenderizerRollAttack" if "TenderizerRollAttack" in attack_index else "TenderizerBody"
                bv["@hudName"] = level.get("strings", {}).get(p.get("HUDName") or "", "")
                bosses.append(lf.pack(lf.BOSS_FIELDS, bv, attack_index))
            values["AnimationSet"] = anim_path(p["AnimationSet"])
            values["@hasPreDeathFX"] = bool(p.get("PreDeathFXPath"))
            values["@hasDeathFX"] = bool(p.get("DeathFXPath"))
            values["@throwablePool"] = pool_index.get(p.get("ThrowablePath"), -1) if o["type"] == "FootThrower" else -1
            pairs = [x for x in (p.get("EquipmentAnimationPairs") or []) if x.get("IsValid")]
            values["@equipmentAnimSet"] = anim_path(p["EquipmentAnimationSet"]) if p.get("EquipmentAnimationSet") else ""
            values["@firstEquipPair"] = len(equip_pairs)
            values["@equipPairCount"] = len(pairs)
            for x in pairs:
                equip_pairs.append(struct.pack("<32s32s", x["StringA"].encode()[:31], x["StringB"].encode()[:31]))
            rec = lf.pack(lf.CHAR_FIELDS, values, attack_index) + lf.pack(lf.ENEMY_FIELDS, values, attack_index)
            names = ENEMY_ATTACKS[o["type"]][:]
            names[3], names[4] = "FootJumpKick", "FootGroundPound"
            if o["type"] == "FootBow" and p.get("UseParabolicAttack"):  # (FootBow.Init: an instance's choice)
                names[0] = "FootBowParabolicAttack"
            if o["type"] == "FootArbalest":  # (its ShootAttackName)
                names[0] = p.get("ShootAttackName") or names[0]
            rec += struct.pack("<7i", *[attack_index[n] if n else -1 for n in names])
            rec += struct.pack("<3i", attack_index["FootBasicSlammedOnOthers"], attack_index["FootBasicSuplexedOnOthers"],
                               attack_index["EnemyThrownOnOthers"])
            enemies.append(rec)
        elif o["type"] in ("CameraBlockTrigger", "SurvivalCameraBlockTrigger"):
            kind, data = 2, len(camblocks)
            values = dict(p)
            values["@firstWave"] = len(waves)
            values["@waveCount"] = len(p["Waves"])
            # (an intro wave: packed after the block's waves, introWave its index there; only survival's have one)
            values["@introWave"] = -1 if p["IntroWave"] is None else len(p["Waves"])
            values["@cameraBounceFactor"] = p.get("CameraBounceFactor", 1.0)
            values["@firstEndBlock"] = len(end_blocks)
            values["@endBlockCount"] = len(p["EndOfBlockActivation"])
            for e in p["EndOfBlockActivation"]:
                end_blocks.append(lf.pack(lf.WAVE_FIELDS, {"@group": group_index.get(e["Group"], -1), "StartActive": e["StartActive"],
                                                           "EnemyThresholdToNextWave": 0, "DelayToNextWave": 0,
                                                           "AvailableDifficulty": "All"}, attack_index))
            for w in p["Waves"] + ([p["IntroWave"]] if p["IntroWave"] is not None else []):
                wv = dict(w)
                wv["@group"] = group_index.get(w["Group"], -1)
                waves.append(lf.pack(lf.WAVE_FIELDS, wv, attack_index))
            camblocks.append(lf.pack(lf.CAMBLOCK_FIELDS, values, attack_index))
        elif o["type"] == "BeatEmUpCamera":
            kind = 3
        elif o["type"] == "PlayerSpawnPoint":
            kind, data = 4, p.get("PlayerIndex", 0)
        elif o["type"] == "Bumper":
            kind = 5
        elif o["type"] in PROJECTILE_TYPES:
            kind, data = 7, len(projectiles)
            values = dict(p)
            values["@isThrowable"] = o["type"] == "Throwable"
            assert not p.get("BlockWaveCompletion"), "Throwable.BlockWaveCompletion isn't ported"
            values["@projClass"] = {"SplinterSuperFlyingKick": 1, "KaraiSuperFlyingKick": 2,
                                    "KaraiSpecialAttackProjectile": 3, "Boomerang": 4, "RahzarBurp": 5,
                                    "MetalheadMissile": 6, "ChromeDomeMissile": 7}.get(o["type"], 0)
            values["@mhGroundDudPool"] = pool_index.get(p.get("GroundDudPath") or "", -1)
            values["@animSet"] = anim_path(p["AnimationSet"])
            values["@hasDeathFX"] = bool(p.get("DeathParticleFXPath"))
            values["@trailProject"] = project_index.get(p.get("TrailParticleSystemPath") or "", -1)
            values["@hasPostDeathFX"] = bool(p.get("PostDeathParticleFXPath"))
            projectiles.append(lf.pack(lf.PROJECTILE_FIELDS, values, attack_index))
        elif o["type"] in BREAKABLE_TYPES:
            kind, data = 8, len(breakables)
            values = dict(p)
            values["@isTurret"] = o["type"] in ("Turret", "MovingTurret")
            values["@isMovingTurret"] = o["type"] == "MovingTurret"
            values["@turretAttack"] = p.get("Attack") if o["type"] in ("Turret", "MovingTurret") else None
            targets = [name_index.get(t, -1) for t in (p.get("Targets") or [])] if o["type"] == "BreakableDeactivator" else []
            assert len(targets) <= 4, "too many deactivator targets"
            values["@deactivateCount"] = len(targets)
            values["@deactivateTargets"] = [{"@index": t} for t in targets]
            values["@isGroundDud"] = o["type"] == "MetalheadGroundDud"
            values["@isShredderClone"] = o["type"] == "SuperShredderClone"
            values["@cloneProjectileAttack"] = "SuperShredderTurretBlastProjectile" if o["type"] == "SuperShredderClone" else None
            values["@isBalloon"] = o["type"] == "BalloonMiniGame"
            values["@hasShadow"] = p.get("HasShadow", True)  # (Character.HasShadow; RemoveShadowEvent's default PostDeath)
            values["@removeShadowEvent"] = p.get("RemoveShadowEvent", "PostDeath")
            values["@shadowType"] = p.get("ShadowType", "LevelDefault")
            values["@animSet"] = anim_path(p["AnimationSet"])
            values["@hasPreDeathFX"] = bool(p.get("PreDeathFXPath"))
            values["@hasDeathFX"] = bool(p.get("DeathFXPath"))
            drop = p.get("PickupToDrop")
            values["@pickupToDrop"] = name_index.get(drop[1:], -1) if drop else -1
            values["@hasPickupPath"] = bool(p.get("PickupPath"))
            assert not p.get("PickupPath"), "Breakable PickupPath isn't ported"
            values["@deathTrigger"] = name_index.get(p.get("DeathTriggerHandle") or "", -1)
            breakables.append(lf.pack(lf.CHAR_FIELDS, values, attack_index) + lf.pack(lf.BREAKABLE_FIELDS, values, attack_index))
        elif o["type"] in ("BasicAnimatedGameObject", "BasicShadowAnimatedGameObject", "TriggerableBasicAnim",
                           "CutsceneTenderizer", "BasicSurvivalBackgroundObject"):
            kind, data = 12, len(basic_anims)
            values = dict(p)
            values["@animSet"] = (prop_copies.get(prop_subsets.set_rel(p.get("AnimationSet"))) or
                                  anim_or_empty(p.get("AnimationSet")))  # ("": none, an empty animator)
            values["@hasShadow"] = (o["type"] in ("BasicShadowAnimatedGameObject", "CutsceneTenderizer") and
                                    p.get("ShadowEnabled", True))
            values["@cutsceneTenderizer"] = o["type"] == "CutsceneTenderizer"
            values["@shadowDetectionZone"] = p.get("ShadowDetectionZone") or [-8, -8, 16, 16]
            values["@shadowFloorHeightOverride"] = p.get("ShadowFloorHeightOverride", -1)
            values["@isTriggerable"] = o["type"] == "TriggerableBasicAnim"
            values["@isSurvivalBackground"] = o["type"] == "BasicSurvivalBackgroundObject"
            values["@decorPos"] = decor_pos(o, p)
            values["AnimationColor"], values["TriggeredColor"] = fade_colors(p, "AnimationColor")
            basic_anims.append(lf.pack(lf.BASICANIM_FIELDS, values, attack_index))
        elif o["type"] == "TextureGameObject" and fade_colors(p, "TextureColor")[0] != fade_colors(p, "TextureColor")[1]:
            kind, data = 30, len(textures)
            values = dict(p)
            values["TextureColor"], values["TriggeredColor"] = fade_colors(p, "TextureColor")
            values["@stageSprite"] = stage_sprite(o, p)
            textures.append(lf.pack(lf.TEXTURE_FIELDS, values, attack_index))
        elif o["type"] == "TextureGameObject" and level.get("survival"):
            # A dimension's background picture: still no object of the port's (the stage draws it), but its data says
            # which stage sprite it is, for the arena's background group to show or hide (game_survival.inl)
            data = stage_sprite(o, p)
            assert data >= 0, "no stage sprite for the texture " + (p.get("Name") or "")
        elif o["type"] in lf.ENUMS["PickupKind"]:
            kind, data = 14, len(pickups)
            values = dict(p)
            values["@kind"] = o["type"]
            values["@animSet"] = anim_path(p["AnimationSet"])
            values["@partyPickupZone"] = p.get("PartyPickupZone") or p["ClassPickupZone"]
            values["@partyPickupDepth"] = p.get("PartyPickupDepth") or p["ClassPickupDepth"]
            values["@healAmount"] = p.get("HealAmount", -1)
            values["@partyHealAmount"] = p.get("PartyHealAmount", -1)
            values["@scoreReward"] = p.get("ScoreReward", 0)
            for key, default in (("UnopenedIdleAnim", "Idle"), ("OpenedIdleAnim", "Loop"), ("OpenedIdleSteamAnim", "LoopSteam"),
                                 ("OpeningAnim", "Open"), ("OpeningSteamAnim", "StartSteam")):
                values["@" + key[0].lower() + key[1:]] = p[key] if key in p else default
            values["@openBoxDetectionRadius"] = p.get("OpenBoxDetectionRadius", 0)
            # CharacterInfo.PickupVO: None, Pizza, NinjaPower, SuperPizza, Sushi
            values["@pickupVO"] = ["None", "Pizza", "NinjaPower", "SuperPizza", "Sushi"].index(p.get("PickupVO") or "None")
            values["@statusEffectType"] = STATUS_EFFECT_TYPES.index(p.get("StatusEffectType") or "Count")
            values["@hasShadow"] = (o["type"] == "FlyingPizza" and p.get("HasShadow", True)) or \
                                   (o["type"] == "CrystalShardPickup" and p.get("HasShadow", True)) or \
                                   (o["type"] == "CameoPickup" and p.get("HasShadow", True))  # (CameoPickup.RenderShadow)
            if o["type"] in ("CameoPickup", "SideMissionCollectible"):  # (story mode's)
                values["@storyId"] = p.get("Id") or ""
                values["@storyIdleAnim"] = p.get("IdleAnim", "Idle")
                values["@storyPickupAnim"] = p.get("PickupAnim", "Pickup")
                values["@storyPostPickupAnim"] = p.get("PostPickupAnim", "PostPickup")
                strings = level.get("strings", {})
                name = strings.get(p.get("UICelebrationName") or "", "")
                fmt = strings.get(p.get("UICelebrationMessage") or "mnuCollectibleFound", "{0}")
                values["@celebrationMessage"] = fmt.replace("{0}", name).encode("utf-8")[:63].decode("utf-8", "ignore")
            pickups.append(lf.pack(lf.PICKUP_FIELDS, values, attack_index))
        elif o["type"] in ("Hazard", "Boulder", "Manhole", "Billboard", "SelfTriggerHazard", "LavaPit", "ExpandableHazard"):
            kind, data = 16, len(hazards)
            values = dict(p)
            values["@isSelfTrigger"] = o["type"] == "SelfTriggerHazard"
            assert not p.get("TeleporTargetOnTrigger"), "SelfTriggerHazard.TeleporTargetOnTrigger isn't ported"
            values["@animSet"] = anim_or_empty(p.get("AnimationSet"))  # ("": none, ElectricHazard)
            values["@activeFXPool"] = pool_index.get(p.get("ActiveFXPath") or "", -1)
            values["@isBoulder"] = o["type"] == "Boulder"
            values["@isManhole"] = o["type"] in ("Manhole", "LavaPit")
            values["@isLavaPit"] = o["type"] == "LavaPit"
            values["@isExpandable"] = o["type"] == "ExpandableHazard"
            if o["type"] == "LavaPit":
                values["@overlayAnimSet"] = anim_path(p["OverlayAnimationSet"])
                values["@embersAnimSet"] = anim_path(p["EmbersOverlayAnimationSet"])
                values["@openAttack"] = p.get("OpenAttackName") or ""
            values["@isBillboard"] = o["type"] == "Billboard"
            values["@playWarningInAutoscroll"] = p.get("PlayWarningInAutoscroll", True)
            values["@renderPriority"] = p.get("InstanceRenderPriority") or p.get("ClassRenderPriority") or ""
            for k in ("WaitingAnimation", "ActiveAnimation", "DeathAnimation", "OffAnimation", "SpinOnAnimation",
                      "SpinOffAnimation"):
                values["@" + k[0].lower() + k[1:]] = p.get(k) or ""
            hazards.append(lf.pack(lf.HAZARD_FIELDS, values, attack_index))
        elif o["type"] == "AutoScrollController":
            kind, data = 17, len(autoscrolls)
            values = dict(p)
            layers = []
            for li in p.get("LayerInfos") or []:
                lv = dict(li)
                lv["@animSet"] = anim_path(li["AnimationSetPath"]) if li.get("AnimationSetPath") else ""
                layers.append(lv)
            values["@layerCount"] = len(layers)
            values["@layers"] = layers
            autoscrolls.append(lf.pack(lf.AUTOSCROLL_FIELDS, values, attack_index))
        elif o["type"] == "CameraBlockSequencer":
            kind, data = 18, len(sequencers)
            values = dict(p)
            blocks = [name_index[n.lstrip("@")] for n in p["CamBlocks"] if n.lstrip("@") in name_index]
            assert len(blocks) <= lf.SEQUENCER_MAX_BLOCKS, "too many sequenced camera blocks"
            values["@camBlockCount"] = len(blocks)
            for i, b in enumerate(blocks):
                values[f"@camBlock{i}"] = b
            sequencers.append(lf.pack(lf.SEQUENCER_FIELDS, values, attack_index))
        elif o["type"] in ("Thrower", "StaticHazard", "Laser", "BaxterLaser"):
            kind, data = 21, len(static_hazards)
            values = dict(p)
            values["@animSet"] = anim_path(p["AnimationSet"])
            values["@renderPriority"] = p.get("InstanceRenderPriority") or p.get("ClassRenderPriority") or ""
            values["@isThrower"] = o["type"] == "Thrower"
            values["@isLaser"] = o["type"] == "Laser"
            values["@isBaxterLaser"] = o["type"] == "BaxterLaser"
            values["@isFrenzy"] = "Frenzy" in (p.get("Name") or "")
            values["@targetSelection"] = {"Random": 0, "Nearest": 1}.get(p.get("TargetSelection"), 0)
            static_hazards.append(lf.pack(lf.STATIC_HAZARD_FIELDS, values, attack_index))
        elif o["type"] == "RoomExit":
            kind, data = 22, len(room_exits)
            values = dict(p)
            target = [r for r, rm in enumerate(level["rooms"]) if rm["scene"] == p["TargetScenePath"]]
            values["@targetRoom"] = target[0] if target else -1
            assert len(p["RoomExitSteps"]) <= lf.ROOM_EXIT_MAX_STEPS, "too many room exit steps"
            values["@stepCount"] = len(p["RoomExitSteps"])
            room_exits.append(lf.pack(lf.ROOM_EXIT_FIELDS, values, attack_index))
        elif o["type"] == "RoomEntrance":
            kind = 23
        elif o["type"] == "HowToPlaySequence":
            kind, data = 31, len(how_to_play)
            values = dict(p)
            values["@enemyGroup"] = group_index.get(p.get("EnemyGroup") or "", -1)
            events = []
            for e in p.get("Events") or []:
                ev = dict(e)
                target = e.get("PlayerMovementTargetName") or ""
                ev["@movementTarget"] = (-2 if target == "P1" else -3 if target == "P2" else
                                         name_index.get(target, -1) if target else -1)
                assert not target or ev["@movementTarget"] != -1, f"{p.get('Name')}: no movement target {target}"
                events.append(ev)
            assert len(events) <= lf.HOWTOPLAY_MAX_EVENTS and len(p.get("DisplayInputs") or []) <= lf.HOWTOPLAY_MAX_INPUTS
            values["Events"] = events
            values["@eventCount"] = len(events)
            values["@inputCount"] = len(p.get("DisplayInputs") or [])
            how_to_play.append(lf.pack(lf.HOWTOPLAY_SEQUENCE_FIELDS, values, attack_index))
        elif o["type"] == "VehicleSpawner":
            kind, data = 20, len(vehicle_spawners)
            vehicle_spawners.append(lf.pack(lf.VEHICLE_SPAWNER_FIELDS, dict(p), attack_index))
        elif o["type"] == "AutoScrollArrangement":
            kind, data = 19, len(arrangements)
            values = dict(p)
            values["@layerChangeCount"] = len(p.get("LayerChanges") or [])
            values["@layerChanges"] = p.get("LayerChanges") or []
            arrangements.append(lf.pack(lf.ARRANGEMENT_FIELDS, values, attack_index))
        elif o["type"] in ("LeatherheadTrap", "LeatherheadFrogCoaster", "VacuumPortal", "MouserFactory",
                           "SuperShredderFireLinkParticle"):
            kind, data = {"LeatherheadTrap": 25, "LeatherheadFrogCoaster": 26, "VacuumPortal": 27,
                          "MouserFactory": 28, "SuperShredderFireLinkParticle": 29}[o["type"]], len(exotics)
            values = dict(p)
            values["@animSet"] = anim_path(p["AnimationSet"])
            values["@renderPriority"] = p.get("InstanceRenderPriority") or p.get("ClassRenderPriority") or ""
            values["@mouserPool"] = pool_index.get(p.get("MouserSpawnPath") or "", -1)
            for k in ("OpenAnimation", "OpeningAnimation", "ClosingAnimation", "ClosedAnimation", "IdleAnim", "PreThrowAnim",
                      "ThrowAnim", "PostThrowAnim"):
                values["@" + k[0].lower() + k[1:].replace("Animation", "Anim")] = p.get(k) or ""
            drops = p.get("Drops") or []
            assert len(drops) <= lf.FROG_MAX_DROPS, "too many frog coaster drops"
            values["@dropCount"] = len(drops)
            values["@drops"] = [{"@pool": pool_index.get(dr["Path"], -1), "LoopCountRequirement": dr["LoopCountRequirement"],
                                 "HealthRatioRequirement": dr["HealthRatioRequirement"]} for dr in drops]
            exotics.append(lf.pack(lf.EXOTIC_FIELDS, values, attack_index))
        elif o["type"] == "BalloonMiniGameCoordinator":  # (its prize's pool as its data)
            kind, data = 24, pool_index.get(p.get("PickupPath") or "", -1)
        elif o["type"] == "AnimatedSpawnCoordinator":
            kind, data = 15, len(coordinators)
            values = dict(p)
            values["@animSet"] = anim_path(p["AnimationSet"])
            values["@renderPriority"] = p.get("InstanceRenderPriority") or p.get("ClassRenderPriority") or ""
            coordinators.append(lf.pack(lf.SPAWN_COORDINATOR_FIELDS, values, attack_index))
        elif o["type"] in ("SurvivalPortal", "SurvivalSpawnPortal"):
            kind, data = lf_kind("LVL_OBJ_SURVIVAL_PORTAL"), len(survival_portals)
            values = dict(p)
            values["@animSet"] = anim_path(p["AnimationSet"])
            values["@isSpawnPortal"] = o["type"] == "SurvivalSpawnPortal"
            survival_portals.append(lf.pack(lf.SURVIVAL_PORTAL_FIELDS, values, attack_index))
        elif o["type"] == "FX":
            kind, data = 10, len(fxs)
            values = dict(p)
            values["@animSet"] = fx_anim_path(p["AnimationSet"])
            values["@renderPriority"] = p.get("InstanceRenderPriority") or p.get("ClassRenderPriority") or ""
            fxs.append(lf.pack(lf.FX_FIELDS, values, attack_index))
        elif o["type"] == "ParticleFX":
            kind, data = 11, len(particle_fxs)
            values = dict(p)
            defs = [project_index[d["Path"]] for d in p["Definitions"] if d.get("Path")]
            assert len(defs) <= 4, "too many particle systems"
            values["@definitionCount"] = len(defs)
            for i in range(4):
                values[f"@project{i}"] = defs[i] if i < len(defs) else -1
            particle_fxs.append(lf.pack(lf.PARTICLEFX_FIELDS, values, attack_index))
        elif o["type"] == "Trigger3D":
            kind, data = 9, len(triggers)
            targets = [name_index[t] for t in p["Targets"] if t in name_index]
            assert len(targets) <= 8, "too many Trigger3D targets"
            triggers.append(struct.pack("<4i2fii8i", *[int(v) for v in p["Zone"]], *p["Depth"],
                                        1 if p["OnlyTriggerWhenVisibleOnScreen"] else 0, len(targets),
                                        *(targets + [-1] * (8 - len(targets)))))
        elif o["type"] == "CutscenePlayer":
            kind, data = 13, len(cutscene_players)
            values = dict(p)
            values["@cutscene"] = cutscene_index[p["CutscenePath"]]
            cutscene_players.append(lf.pack(lf.CUTSCENE_PLAYER_FIELDS, values, attack_index))
        elif o["type"] == "AnimatedSpawner":
            kind, data = 6, len(spawners)
            values = dict(p)
            values["@pool"] = pool_index[p["SpawneePath"]]
            # (its class's priority, BasicAnimatedGameObject, is no layer of the stage's: the default one)
            values["@renderPriority"] = p.get("InstanceRenderPriority") or ""
            values["AnimationSet"] = anim_path(p["AnimationSet"])
            values["@equipAnimSet"] = anim_or_empty(p.get("EquipmentAnimationSet"))
            values["@shadowEnabled"] = p.get("ShadowEnabled", False)
            values["@shadowDetectionZone"] = p.get("ShadowDetectionZone") or [-8, -8, 16, 16]
            values["@shadowFloorHeightOverride"] = p.get("ShadowFloorHeightOverride", -1)
            spawners.append(lf.pack(lf.SPAWNER_FIELDS, values, attack_index))
        pos = p.get("InitialPosition") or p["Position"]
        box = [int(v) for v in p["CollisionBox"]] if o["type"] == "Bumper" else [0, 0, 0, 0]
        flags = 0
        if o["type"] == "Bumper":
            flags = (1 if p.get("PermitAirEnemies") else 0) | (2 if p.get("DisableRepulseOnX") else 0) | (4 if p.get("DisableRepulseOnY") else 0) |                 (8 if p.get("PermitProjectiles") else 0)
        if oi >= scene_count:
            flags |= 0x100  # LVL_OBJ_POOLED
        objects.append(struct.pack("<32s64sii3fi4ii", o["type"].encode()[:31], (p.get("Name") or "").encode()[:63], kind, data,
                                   *pos, 1 if p.get("StartActive") else 0, *box, flags))
    for name in group_names:
        m = level["groups"][name]["members"]
        groups.append(struct.pack("<ii", len(members), len(m)))
        members.extend(m)

    # Stage.Init's rooms: each scene's objects, and its stage file
    rooms = [lf.pack(lf.ROOM_FIELDS, {"@firstObject": rm["first"], "@objectCount": rm["count"],
                                      "@stagePath": "stage/" + rm["scene"].replace("\\", "/").replace("2d/Level/Scene2d/", "") + ".stg",
                                      "@scenePath": rm["scene"]}, attack_index) for rm in level["rooms"]]

    settings_values = dict(level["gameSettings"])
    for k, v in level["engineSettings"].items():
        settings_values["E:" + k] = v
    settings_values["@lifeBarTrueMaxHP"] = level.get("lifeBarTrueMaxHP", 16)
    # Story mode's power levels (TMNTExtract story: story.json beside the level folder), in order from 1
    story_path = os.path.join(os.path.dirname(os.path.abspath(src)), "..", "story.json")
    if os.path.exists(story_path):
        levels = sorted(json.load(open(story_path, encoding="utf-8"))["powerLevels"], key=lambda x: x["level"])
        assert [x["level"] for x in levels] == list(range(1, len(levels) + 1)) and len(levels) <= 12
        settings_values["@powerLevelCount"] = len(levels)
        settings_values["@powerLevels"] = levels
        # (and the stage's challenges, each difficulty's, with the settings' string pairs they use)
        story = json.load(open(story_path, encoding="utf-8"))
        stage = next((s for s in story["stages"] if s["index"] == level.get("stage")), None)
        challenges, pairs = [], []
        gs = level["gameSettings"]

        def add_pair(kind, a, b):
            if (kind, a, b) not in pairs:
                pairs.append((kind, a, b))
        for d, lst in enumerate(stage["challenges"] if stage else []):
            for c in lst:
                challenges.append(dict(c, difficulty=d))
                if c["type"] == "DefeatEnemies":
                    for p in gs["DefeatChallengeEnemiesGroups"]:
                        if p["StringA"] == c["item1"]:
                            add_pair(0, p["StringA"], p["StringB"])
                    for p in gs["DefeatChallengeAttacksGroups"]:
                        if p["StringA"] == c["item2"]:
                            add_pair(1, p["StringA"], p["StringB"])
                elif c["type"] == "PerformActions":
                    for p in gs["DefeatChallengeAttacksGroups"]:
                        if p["StringA"] == c["item1"]:
                            add_pair(1, p["StringA"], p["StringB"])
                elif c["type"] in ("DefeatEnemiesUsingAttack", "HurtFrom"):
                    item = c["item2"] if c["type"] == "DefeatEnemiesUsingAttack" else c["item1"]
                    for h in gs["ChallengeHurtFromType"]:
                        a, _, b = h.partition(";")
                        if a == item:
                            add_pair(2, a, b)
        assert len(challenges) <= 9 and len(pairs) <= 192, (len(challenges), len(pairs))
        settings_values["@challengeCount"] = len(challenges)
        settings_values["@challenges"] = challenges
        settings_values["@challengePairCount"] = len(pairs)
        settings_values["@challengePairs"] = [{"kind": k, "a": a, "b": b} for k, a, b in pairs]

        def ui(sid):  # (their [action=...] codes kept: the HUD draws the port's buttons there, X the super attack, L the taunt)
            return story["strings"].get(sid, "").strip()
        for key, sid in (("HP", "mnuPowerLevelUpHPreward"), ("NP", "mnuPowerLevelUpNinjaPowerreward"),
                         ("Life", "mnuPowerLevelUpLifereward"), ("Air", "mnuPowerLevelUpAirSpecial"),
                         ("AirDesc", "mnuPowerLevelUpAirSpecialDesc"), ("Dodge", "mnuPowerLevelUpBackflipSpecial"),
                         ("DodgeDesc", "mnuPowerLevelUpBackflipSpecialDesc"), ("Radical", "mnuPowerLevelUpRadicalMode"),
                         ("RadicalDesc", "mnuPowerLevelUpRadicalModeDesc")):
            settings_values["@powerLevelUp" + key] = ui(sid)
    strings = level.get("strings", {})
    settings_values["@hudHitText"] = strings.get("hudHit", "Hit")
    settings_values["@hudHitsText"] = strings.get("hudHits", "Hits")
    settings_values["@scorePopupFormat"] = strings.get("mnuScorePopupFormat", "+{0} Pts.")
    settings_values["@infiniteNinjaPopupText"] = strings.get("mnuInfiniteNinjaPowerPopup", "Infinite Ninja Power!")
    settings = lf.pack(lf.SETTINGS_FIELDS, settings_values, attack_index)
    survival = pack_survival(level, group_index, pool_index, attack_index) if "survival" in level else b""

    players = b""
    for name, p in level["players"].items():
        values = dict(p)
        values["@hasPreDeathFX"] = bool(p.get("PreDeathFXPath"))
        values["@hasDeathFX"] = bool(p.get("DeathFXPath"))
        values["@hasCustomSlam"] = name in ("Karai", "Mona")  # (their HasCustomSlam overrides)
        info = level.get("characterInfo", {}).get(name, {})
        values["@internalName"] = info.get("InternalName", "")
        values["@infoShortName"] = level.get("strings", {}).get(info.get("ShortName") or "", "")
        values["@infoMenuStarAColor"] = info.get("MenuStarAColor", [255, 255, 255, 255])
        values["@infoSpawnIDBaseColor"] = info.get("PlayerSpawnIDBaseColor", [255, 255, 255, 255])
        values["@infoSpawnIDFlashColor"] = info.get("PlayerSpawnIDFlashColor", [255, 255, 255, 255])
        for k in ['ShoulderThrowSound', 'ComboFinisherSound', 'SpawnSound', 'TauntSound', 'KOSound', 'VictorySound', 'KnockDown', 'LevelIntroSound', 'NinjaPowerDepletedSound', 'ActivateTrap', 'PizzaPickupSound', 'NinjaPowerPizzaPickupSound', 'SuperPizzaPickupSound', 'SushiPickupSound', 'FallInManholeSound', 'BittenSound', 'SwangAroundSound', 'RevivingSound', 'CoopAttackSound', 'CoopAttackReplySound']:
            values["@info" + k] = info.get(k) or ""
        values["@superJumpFXAnimation"] = info.get("SuperJumpFXAnimation", "")
        values["@specialFlashColor"] = info.get("SpecialFlashColor", [0, 0, 255, 255])
        values["@specialTrailColor"] = info.get("SpecialTrailColor", [0, 0, 139, 255])
        values["@reviveFlash"] = info.get("ReviveFlash")
        values["@superJumpFlash"] = info.get("SuperJumpFlash")
        values["@whirlwindFlash"] = info.get("WhirlwindFlash")
        values["@infiniteNinjaPowerFlash"] = info.get("InfiniteNinjaPowerFlash")
        values["@ninjaPowerGainFlash"] = info.get("NinjaPowerGainFlash")
        for k, d in (("RadicalModeStartColor1", [64, 64, 225, 255]), ("RadicalModeStartColor2", [32, 32, 179, 255]),
                     ("RadicalModeStartColor3", [16, 16, 139, 255]), ("RadicalModeFlashBaseColor", [64, 64, 225, 255]),
                     ("RadicalModeTrailColor1", [64, 64, 225, 255]), ("RadicalModeTrailColor2", [32, 32, 179, 255]),
                     ("RadicalModeTrailColor3", [16, 16, 139, 255])):  # (CharacterInfo's defaults)
            values["@" + k[0].lower() + k[1:]] = info.get(k, d)
        values["@radicalModeFlashCycleDuration"] = info.get("RadicalModeFlashCycleDuration", 0.5)
        values["@radicalModeFlashIntensity"] = info.get("RadicalModeFlashIntensity", 0.6)
        values["@hasSuperDiveKickGroundImpact"] = name != "Mona"  # (Mona's HasSuperDiveKickGroundImpact override)
        players += struct.pack("<32s", name.encode()) + lf.pack(lf.CHAR_FIELDS, values, attack_index) +             lf.pack(lf.PLAYER_FIELDS, values, attack_index)

    for i, v in enumerate(cutscene_actions):
        v["@pool"] = pool_index.get(v.get("GameObjectPath") or "", -1)
        assert v["$type"] != "SpawnGameObjectCutsceneAction" or v["@pool"] >= 0, "SpawnGameObject: no pool"
        cutscene_actions[i] = lf.pack(lf.CUTSCENE_ACTION_FIELDS, v, attack_index)
    sections = [b"".join(objects), b"".join(enemies), b"".join(camblocks), b"".join(waves), b"".join(end_blocks),
                b"".join(groups), struct.pack(f"<{len(members)}i", *members), settings, players, b"".join(pools),
                b"".join(spawners), b"".join(equip_pairs), b"".join(projectiles), b"".join(breakables),
                b"".join(triggers), b"".join(fxs), b"".join(particle_fxs), b"".join(projects), b"".join(emitter_instances),
                b"".join(emitter_patterns), b"".join(particle_instances), b"".join(particle_patterns), b"".join(basic_anims),
                b"".join(cutscenes), b"".join(cutscene_casts), b"".join(cutscene_actions), b"".join(cutscene_players),
                b"".join(bosses), b"".join(pickups), b"".join(cutscene_vos), b"".join(coordinators), b"".join(hazards),
                b"".join(autoscrolls), b"".join(sequencers), b"".join(arrangements), b"".join(vehicle_spawners),
                b"".join(static_hazards), b"".join(rooms), b"".join(room_exits), b"".join(exotics), b"".join(textures),
                b"".join(how_to_play), b"".join(survival_portals), survival]
    header_size = 4 * 96
    offsets, pos = [], header_size
    for sec in sections:
        offsets.append(pos)
        pos += len(sec)
    hdr = struct.pack("<II", lf_magic(), lf.LVL_VERSION)
    hdr += struct.pack("<II", 0, 0)  # attacks live in attacks.bin
    hdr += struct.pack("<II", len(objects), offsets[0])
    hdr += struct.pack("<II", len(enemies), offsets[1])
    hdr += struct.pack("<II", len(camblocks), offsets[2])
    hdr += struct.pack("<II", len(waves), offsets[3])
    hdr += struct.pack("<II", len(end_blocks), offsets[4])
    hdr += struct.pack("<II", len(groups), offsets[5])
    hdr += struct.pack("<II", len(members), offsets[6])
    hdr += struct.pack("<I", offsets[7])
    hdr += struct.pack("<II", len(level["players"]), offsets[8])
    hdr += struct.pack("<II", len(pools), offsets[9])
    hdr += struct.pack("<II", len(spawners), offsets[10])
    hdr += struct.pack("<II", len(equip_pairs), offsets[11])
    hdr += struct.pack("<II", len(projectiles), offsets[12])
    hdr += struct.pack("<II", len(breakables), offsets[13])
    hdr += struct.pack("<II", len(triggers), offsets[14])
    for i, table in enumerate((fxs, particle_fxs, projects, emitter_instances, emitter_patterns, particle_instances,
                               particle_patterns, basic_anims, cutscenes, cutscene_casts, cutscene_actions,
                               cutscene_players, bosses, pickups, cutscene_vos)):
        hdr += struct.pack("<II", len(table), offsets[15 + i])
    hdr += struct.pack("<I", pos)
    hdr += struct.pack("<II", len(coordinators), offsets[30])
    hdr += struct.pack("<II", len(hazards), offsets[31])
    hdr += struct.pack("<II", len(autoscrolls), offsets[32])
    hdr += struct.pack("<II", len(sequencers), offsets[33])
    hdr += struct.pack("<II", len(arrangements), offsets[34])
    hdr += struct.pack("<II", len(vehicle_spawners), offsets[35])
    hdr += struct.pack("<II", len(static_hazards), offsets[36])
    hdr += struct.pack("<II", len(level["rooms"]), offsets[37])
    hdr += struct.pack("<II", len(room_exits), offsets[38])
    hdr += struct.pack("<II", len(exotics), offsets[39])
    hdr += struct.pack("<II", len(textures), offsets[40])
    hdr += struct.pack("<II", len(how_to_play), offsets[41])
    hdr += struct.pack("<II", len(survival_portals), offsets[42])
    hdr += struct.pack("<I", offsets[43] if survival else 0)
    hdr += bytes(header_size - len(hdr))
    assert len(hdr) == header_size
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    with open(dst, "wb") as f:  # (LZ11: the level is mostly zeros, a tenth of the size to read; source/lz11.c)
        f.write(lz11.compress(hdr + b"".join(sections)))
    print(f"{dst}: {len(objects)} objects, {len(enemies)} enemies, {len(camblocks)} camera blocks, {len(waves)} waves, "
          f"{len(groups)} groups, {len(pools)} pools ({len(pooled)} objects), {len(spawners)} spawners")
    write_title_cards(level, os.path.join(os.path.dirname(os.path.dirname(dst)), "menu", "TitleCards.txt"))


# GameContextManager._titleCardLocation: each stage's location
TITLE_CARD_LOCATIONS = ["ChannelSix", "Streets", "Broadway", "CentralPark", "Sewers", "CrystalPalace", "Rooftops",
                        "Skyline", "ConeyIsland", "SiliconAlley", "Museum", "Lab", "Balaraphon", "Asteroid", "Hideout",
                        "TimeSquare"]


def lf_kind(name):
    """A LvlObject kind's number by its LVL_OBJ_ name (in level_format.h's enum)"""
    header = lf.HEADER
    i = header.index("enum {\n\tLVL_OBJ_OTHER")
    names = [n.strip() for n in header[i + len("enum {"):header.index("};", i)].replace("\n", " ").replace("\t", " ").split(",")]
    return [n for n in names if n].index(name)


def pack_survival(level, group_index, pool_index, attack_index):
    """LvlSurvival: the dimension (TMNTExtract level survival:<name>'s "survival"), every dimension
    (extracted/survival/survival_data.json), the survival game settings"""
    sv = level["survival"]
    gs = level["gameSettings"]
    data = json.load(open(os.path.join(EXTRACTED, "survival", "survival_data.json"), encoding="utf-8"))
    dims = data["dimensions"]
    names = [d["Name"] for d in dims]
    values = dict(gs)
    values["@dimension"] = names.index(sv["dimension"]["Name"])
    values["@dimensionCount"] = len(dims)
    values["@dimensions"] = dims
    values["introCutscenePlayer"] = sv["introCutscenePlayer"]
    values["@introGroup"] = group_index.get("#Cutscene_SurvivalIntro", -1)
    cbs = []
    for c in sv["camBlocks"]:
        assert len(c["spawnPoints"]) <= 8 and len(c["portals"]) <= 4 and len(c["backgroundGroups"]) <= 8, c
        cbs.append({"camBlock": c["camBlock"], "zone": c["zone"], "spawnPortal": c["spawnPortal"],
                    "@spawnPointCount": len(c["spawnPoints"]), "@spawnPoints": [{"@index": x} for x in c["spawnPoints"]],
                    "@portalCount": len(c["portals"]), "@portals": [{"@index": x} for x in c["portals"]],
                    "@backgroundGroupCount": len(c["backgroundGroups"]),
                    "@backgroundGroups": [{"@index": group_index[g]} for g in c["backgroundGroups"]]})
    values["@camBlockCount"] = len(cbs)
    values["@camBlocks"] = cbs
    # (each wave's camera block: FindCameraBlockForWave, the first non-pool object named for it that is a camera block,
    # or a camera block sequencer (its first block))
    objs = level["objects"]
    waves = []
    for w in sv["waves"]:
        cb = -1
        for i, o in enumerate(objs):
            if o.get("pool") or not (o["props"].get("Name") or "").startswith(w["namePrefix"]):
                continue
            if o["type"] in ("CameraBlockTrigger", "SurvivalCameraBlockTrigger"):
                cb = i
                break
            if o["type"] == "CameraBlockSequencer":
                first = (o["props"].get("CamBlocks") or [None])[0]
                cb = next((k for k, q in enumerate(objs) if q["props"].get("Id") == (first or {}).get("Id")), -1) if first else -1
                break
        waves.append({"namePrefix": w["namePrefix"], "waveType": w["waveType"], "@camBlock": cb})
    values["@waveCount"] = len(waves)
    values["@waves"] = waves
    for r in (1, 2, 3):
        lst = gs[f"SurvivalSoloEnemyRank{r}WeightsPerLevel"]
        values[f"@rank{r}Weights"] = [{"v": x} for x in lst]
        values[f"@rank{r}WeightCount"] = len(lst)
        lst = gs[f"SurvivalTwoThreeEnemyRank{r}WeightsPerLevel"]
        assert len(lst) <= 12, lst
        values[f"@rank{r}Weights23"] = [{"v": x} for x in lst]
        values[f"@rank{r}WeightCount23"] = len(lst)
    values["@perkDurations"] = [{"v": x} for x in gs["SurvivalPerkDurations"]]
    values["@rewardWeights"] = [{"v": x} for x in gs["SurvivalRewardWeights"]]
    values["@modifierChance"] = [{"v": x} for x in gs["SurvivalModifierChance"]]
    values["@modifierChanceCount"] = len(gs["SurvivalModifierChance"])
    values["@crystalShardDropChance"] = [{"v": x} for x in gs["SurvivalCrystalShardDropChance"]]
    values["@chefPickupPool"] = pool_index.get(gs["SurvivalChefPickup"], -1)
    values["@crystalShardPickupPool"] = pool_index.get(gs["SurvivalCrystalShardPickup"], -1)
    # (the player mutations: their attacks by name, their sets)
    muts = []
    for m in data["mutations"]:
        mv = dict(m)
        mv["@animSet"] = anim_path(m["AnimationSetPath"])
        for n, k in [("standardAttack", "StandardAttackName"), ("standardMovingAttack", "StandardMovingAttackName"), ("standardAirAttack", "StandardAirAttackName"), ("standardAttackFinisher", "StandardAttackFinisherName"), ("standardMovingAttackFinisher", "StandardMovingAttackFinisherName"), ("sprintAttack", "SprintAttackName"), ("heavySwingAttack", "HeavySwingAttackName"), ("heavySwingAttackCharged", "HeavySwingAttackChargedName"), ("specialAttack", "SpecialAttackName"), ("diveAttack", "DiveAttack")]:
            mv["@" + n] = m.get(k) or None
        muts.append(mv)
    values["@mutations"] = muts
    values["@mutationCount"] = len(muts)
    unlock = {"None": 0, "ExtraNP": 1, "ExtraHP": 2, "ExtraLife": 3, "DimensionSkip": 4, "PaletteUnlock": 5}
    pls = [{"@type": unlock[p["Type"]], "@amount": p["Amount"], "@crystalRequirement": p["CrystalRequirement"]}
           for p in data["powerLevels"]]
    assert len(pls) <= 12, len(pls)
    values["@powerLevels"] = pls
    values["@powerLevelCount"] = len(pls)
    # (MainHUD's collapse controls, from the HUD menu)
    hud = json.load(open(os.path.join(EXTRACTED, "menu", "HUD.json"), encoding="utf-8"))
    ctl = {}
    def find_controls(o):
        if isinstance(o, dict):
            if o.get("Name") in ("SurvivalPortalCollapseHole", "SurvivalPortalCollapseOverlay"):
                ctl[o["Name"]] = o
            for v in o.values():
                find_controls(v)
        elif isinstance(o, list):
            for v in o:
                find_controls(v)
    find_controls(hud)
    hole, over = ctl["SurvivalPortalCollapseHole"], ctl["SurvivalPortalCollapseOverlay"]
    assert hole["AnimationPath"] == over["AnimationPath"]
    values["@collapseAnimSet"] = anim_path(hole["AnimationPath"])
    values["@collapseHoleAnim"] = hole["StartAnim"]
    values["@collapseOverlayAnim"] = over["StartAnim"]
    values["@mutationMorphFXPool"] = pool_index.get(gs.get("PlayerMutationMorphFXPath", "FX\\MutationFX"), -1)
    values["@bebopMutationBlastFXSet"] = anim_path("2d\\Animations\\Bosses\\Bebop\\GunProjectile\\GunProjectile")
    values["@strongWindsFXPool"] = pool_index.get(gs["SurvivalStrongWindsFX"], -1)
    values["@strongWindsIntroFXPool"] = pool_index.get(gs["SurvivalStrongWindsIntroFX"], -1)
    values["@lightmoteTrailPool"] = pool_index.get("FX\\SurvivalGameOverPlayerLightmoteTrail", -1)
    values["@crystalSpinTrailPool"] = pool_index.get("FX\\SurvivalCrystalSpinTrail", -1)
    values["@missileAttack"] = "SurvivalMissileAttackProjectile"
    values["@hudShardsIcon"] = sv["hudShardsIcon"]["position2D"]
    hi = sv["hudShardsIcon"]
    values["@hudCountDefaultSize"] = hi["countDefaultSize"]
    values["@hudLeftSideInitialX"] = hi["leftSideInitialX"]
    values["@hudIconInLeftSide"] = hi["iconInLeftSide"]
    cw = hi["charWidths"]
    values["@hudCharWidths"] = [cw[c] for c in "0123456789/"]
    return lf.pack(lf.SURVIVAL_FIELDS, values, attack_index)


def write_title_cards(level, path):
    """menu/TitleCards.txt, the stages' title cards (tab separated): "format", the episode number's format and the
    location's title; then per stage its number, episode name, location and title card voice line (each level's
    own, kept from the file for the others). Under a lock file: levels packed at once each add their own line."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    lock = path + ".lock"
    for _ in range(600):  # (up to a minute)
        try:
            fd = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
            break
        except FileExistsError:
            time.sleep(0.1)
    else:
        sys.exit("%s: still locked (%s)" % (path, lock))
    try:
        write_title_cards_locked(level, path)
    finally:
        os.close(fd)
        os.remove(lock)


def write_title_cards_locked(level, path):
    strings = level.get("strings", {})
    vos = {}
    if os.path.exists(path):
        for line in open(path, encoding="utf-8").read().splitlines():
            parts = line.split("\t")
            if len(parts) == 4 and parts[0].isdigit():
                vos[int(parts[0])] = parts[3]
    vos[int(level["stage"])] = level.get("titleCardVO") or ""
    lines = ["\t".join(["format", strings.get("lvlEpisodeNumber", "Episode {0}:"), strings.get("lvlLocation", "Location:")])]
    for n in range(1, 17):
        lines.append("\t".join([str(n), strings.get("lvlEpisodeName%02d" % n, ""),
                                strings.get("lvlLocation" + TITLE_CARD_LOCATIONS[n - 1], ""), vos.get(n, "")]))
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def lf_magic():
    return 0x4C564C54


if __name__ == "__main__":
    main()
