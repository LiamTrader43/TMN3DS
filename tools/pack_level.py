"""Packs a stage's gameplay data (from TMNTExtract `level`, extracted/level/*.json) into a level file
(include/level_format.h): its objects in the game's scene order, enemy settings, camera blocks and their
waves, object groups and the global game settings.

  py tools/pack_level.py extracted/level/Stage_01.json romfs/level/Stage_01.lvl
"""
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import level_format as lf
from pack_anims import effect_subset_path

ENEMY_ATTACKS = {
    # default, attack2, finisher, jumpKick, groundPound, counterPunch, melee (EnemySpawn and Foot*.Init)
    "FootSoldier": ["FootBasicAttack", "FootBasicAttack2", "FootBasicAttackFinisher", None, None, "FootCounterAttack",
                    "FootBasicAttack"],
    "FootShortMelee": ["FootShortMeleeAttack", None, None, None, None, None, "FootShortMeleeAttack"],
    "FootKatana": ["FootKatanaAttack", None, None, None, None, None, "FootKatanaAttack"],
    "FootThrower": [None, "FootBasicAttack2", "FootBasicAttackFinisher", None, None, None, "FootBasicAttack"],
    "FootBlocking": ["FootBlockingAttack", None, None, None, None, None, "FootBlockingAttack"],
    "Bebop": ["BebopPunch", None, None, None, None, None, None],
}
# Bosses' attacks (Bebop.Init): standard, charge, blast, laser frenzy
BOSS_ATTACKS = {"Bebop": ["BebopPunch", "BebopTackle", "BebopBlast", "BebopLaserFrenzy"]}


def fx_anim_path(set_path):
    """An FX object's set: a character's own effects come from its effects-only subset (pack_anims.py)."""
    return effect_subset_path(set_path) or anim_path(set_path)


def anim_path(set_path):
    return "anim/" + set_path.replace("\\", "/").replace("2d/Animations/", "") + ".anm"


def main():
    src, dst = sys.argv[1], sys.argv[2]
    level = json.load(open(src, encoding="utf-8"))
    attack_index = {name: i for i, name in enumerate(level["attacks"])}
    group_names = list(level["groups"])
    group_index = {name: i for i, name in enumerate(group_names)}

    objects, enemies, camblocks, waves, groups, members, pools, spawners = [], [], [], [], [], [], [], []
    equip_pairs, projectiles = [], []
    PROJECTILE_TYPES = ("Throwable", "Projectile", "SplinterSuperFlyingKick", "KaraiSuperFlyingKick",
                        "KaraiSpecialAttackProjectile")
    breakables, triggers, bosses, pickups = [], [], [], []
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
            v["@kind"] = lf.CUTSCENE_ACTION_KINDS.index(a["$type"])
            v["@cast"] = cast_index.get(a.get("Cast"), -1)
            tgt = a.get("TargetCastID") or a.get("SpawnTargetCastID")
            v["@targetCast"] = cast_index.get(tgt, -1) if tgt else -1
            v["@pos"] = a.get("Position") or a.get("Target") or a.get("SpawnTargetPosition") or [0, 0, 0]
            v["@easeType"] = lf.EASING_TYPES.index(a["EaseType"]) if "EaseType" in a else 0
            v["@easeDirection"] = lf.EASING_DIRECTIONS.index(a["EaseDirection"]) if "EaseDirection" in a else 0
            v["@animByName"] = bool(a.get("AnimationName"))
            v["@anim"] = a.get("AnimationName") or a.get("Animation") or ""
            v["@flag"] = a.get("IsVisible", a.get("IsFlipped", a.get("EnableCollisions", False)))
            v["@fadeOut"] = a.get("AlphaFadeType") == "Out"
            v["@sound"] = a.get("SndID") or a.get("Music") or ""
            v["@firstVO"] = len(cutscene_vos)
            v["@voCount"] = len(a.get("VOs") or [])
            for o in a.get("VOs") or []:
                cutscene_vos.append(lf.pack(lf.CUTSCENE_VO_FIELDS, o, attack_index))
            cutscene_actions.append(lf.pack(lf.CUTSCENE_ACTION_FIELDS, v, attack_index))
    fxs, particle_fxs, basic_anims = [], [], []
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
    name_index = {o["props"].get("Name"): i for i, o in enumerate(level["objects"])}
    # Enemy pools (the rest, projectiles and effects, aren't ported yet), after the scene's objects.
    scene_count = len(level["objects"])
    by_id = {o["props"].get("Id"): i for i, o in enumerate(level["objects"])}
    pool_index, pooled = {}, []
    for pl in level["pools"]:
        if not pl["objects"] or (pl["objects"][0]["type"] not in ENEMY_ATTACKS and pl["objects"][0]["type"] not in PROJECTILE_TYPES and
                                 pl["objects"][0]["type"] not in FX_TYPES):
            continue
        key = pl["key"]
        scene_obj = by_id[key[len("SceneInstance:"):]] if key.startswith("SceneInstance:") else -1
        pool_index[key] = len(pools)
        pools.append(lf.pack(lf.POOL_FIELDS, {"@key": key, "@firstObject": scene_count + len(pooled),
                                              "@count": len(pl["objects"]), "@sceneObject": scene_obj}, attack_index))
        pooled.extend(pl["objects"])

    # Scene2d.Init in an arcade game: objects in any GameMode group not named for it (story mode's) are removed.
    # (They keep their slot here, as nothing.)
    other_modes = set()
    for name, g in level["groups"].items():
        if g["type"] == "GameMode" and "Arcade" not in name:
            other_modes.update(g["members"])

    for oi, o in enumerate(level["objects"] + pooled):
        p = o["props"]
        kind, data = 0, -1
        if oi in other_modes:
            pass
        elif o["type"] in ENEMY_ATTACKS:
            kind, data = 1, len(enemies)
            values = dict(p)
            values["@kind"] = o["type"]
            values["@boss"] = -1
            if o["type"] in BOSS_ATTACKS:
                values["@boss"] = len(bosses)
                bv = dict(p)
                for n, a in zip(("@standardAttack", "@chargeAttack", "@blastAttack", "@laserFrenzyAttack"),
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
                    bv["@" + k[0].lower() + k[1:]] = p[k]["Values"][0]  # (MultiplayerInt/Float.Get: one player)
                bv["@bossPostDeathWaitDuration"] = level["gameSettings"]["BossPostDeathWaitDuration"]
                bv["@blastFXAnimSet"] = anim_or_empty(p.get("BlastFXAnimationSet"))
                bv["@shouldChangeMusic"] = o["type"] not in ("Krang", "Rahzar")  # (their ShouldChangeMusic)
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
            rec += struct.pack("<7i", *[attack_index[n] if n else -1 for n in names])
            rec += struct.pack("<3i", attack_index["FootBasicSlammedOnOthers"], attack_index["FootBasicSuplexedOnOthers"],
                               attack_index["EnemyThrownOnOthers"])
            enemies.append(rec)
        elif o["type"] == "CameraBlockTrigger":
            kind, data = 2, len(camblocks)
            values = dict(p)
            values["@firstWave"] = len(waves)
            values["@waveCount"] = len(p["Waves"])
            values["@introWave"] = -1 if p["IntroWave"] is None else 1 / 0  # (no intro waves on these stages)
            values["@firstEndBlock"] = 0
            values["@endBlockCount"] = len(p["EndOfBlockActivation"])
            assert not p["EndOfBlockActivation"], "end-of-block activations aren't supported yet"
            for w in p["Waves"]:
                wv = dict(w)
                wv["@group"] = group_index.get(w["Group"], -1)
                waves.append(lf.pack(lf.WAVE_FIELDS, wv, attack_index))
            camblocks.append(lf.pack(lf.CAMBLOCK_FIELDS, values, attack_index))
        elif o["type"] == "BeatEmUpCamera":
            kind = 3
        elif o["type"] == "PlayerSpawnPoint":
            kind = 4
        elif o["type"] == "Bumper":
            kind = 5
        elif o["type"] in PROJECTILE_TYPES:
            kind, data = 7, len(projectiles)
            values = dict(p)
            values["@isThrowable"] = o["type"] == "Throwable"
            values["@projClass"] = {"SplinterSuperFlyingKick": 1, "KaraiSuperFlyingKick": 2,
                                    "KaraiSpecialAttackProjectile": 3}.get(o["type"], 0)
            values["@animSet"] = anim_path(p["AnimationSet"])
            values["@hasDeathFX"] = bool(p.get("DeathParticleFXPath"))
            values["@trailProject"] = project_index.get(p.get("TrailParticleSystemPath") or "", -1)
            values["@hasPostDeathFX"] = bool(p.get("PostDeathParticleFXPath"))
            projectiles.append(lf.pack(lf.PROJECTILE_FIELDS, values, attack_index))
        elif o["type"] == "Breakable":
            kind, data = 8, len(breakables)
            values = dict(p)
            values["@animSet"] = anim_path(p["AnimationSet"])
            values["@hasPreDeathFX"] = bool(p.get("PreDeathFXPath"))
            values["@hasDeathFX"] = bool(p.get("DeathFXPath"))
            drop = p.get("PickupToDrop")
            values["@pickupToDrop"] = name_index.get(drop[1:], -1) if drop else -1
            values["@hasPickupPath"] = bool(p.get("PickupPath"))
            breakables.append(lf.pack(lf.CHAR_FIELDS, values, attack_index) + lf.pack(lf.BREAKABLE_FIELDS, values, attack_index))
        elif o["type"] in ("BasicAnimatedGameObject", "BasicShadowAnimatedGameObject", "TriggerableBasicAnim"):
            kind, data = 12, len(basic_anims)
            values = dict(p)
            values["@animSet"] = anim_path(p["AnimationSet"])
            values["@hasShadow"] = o["type"] == "BasicShadowAnimatedGameObject" and p.get("ShadowEnabled", True)
            values["@shadowDetectionZone"] = p.get("ShadowDetectionZone") or [-8, -8, 16, 16]
            values["@shadowFloorHeightOverride"] = p.get("ShadowFloorHeightOverride", -1)
            values["@isTriggerable"] = o["type"] == "TriggerableBasicAnim"
            basic_anims.append(lf.pack(lf.BASICANIM_FIELDS, values, attack_index))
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
            pickups.append(lf.pack(lf.PICKUP_FIELDS, values, attack_index))
        elif o["type"] == "FX":
            kind, data = 10, len(fxs)
            values = dict(p)
            values["@animSet"] = fx_anim_path(p["AnimationSet"])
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
            values["AnimationSet"] = anim_path(p["AnimationSet"])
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

    settings_values = dict(level["gameSettings"])
    for k, v in level["engineSettings"].items():
        settings_values["E:" + k] = v
    settings_values["@lifeBarTrueMaxHP"] = level.get("lifeBarTrueMaxHP", 16)
    strings = level.get("strings", {})
    settings_values["@hudHitText"] = strings.get("hudHit", "Hit")
    settings_values["@hudHitsText"] = strings.get("hudHits", "Hits")
    settings_values["@scorePopupFormat"] = strings.get("mnuScorePopupFormat", "+{0} Pts.")
    settings = lf.pack(lf.SETTINGS_FIELDS, settings_values, attack_index)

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
        for k in ['ShoulderThrowSound', 'ComboFinisherSound', 'SpawnSound', 'TauntSound', 'KOSound', 'VictorySound', 'KnockDown', 'LevelIntroSound', 'NinjaPowerDepletedSound', 'ActivateTrap', 'PizzaPickupSound', 'NinjaPowerPizzaPickupSound', 'SuperPizzaPickupSound', 'SushiPickupSound']:
            values["@info" + k] = info.get(k) or ""
        values["@superJumpFXAnimation"] = info.get("SuperJumpFXAnimation", "")
        values["@specialFlashColor"] = info.get("SpecialFlashColor", [0, 0, 255, 255])
        values["@specialTrailColor"] = info.get("SpecialTrailColor", [0, 0, 139, 255])
        values["@reviveFlash"] = info.get("ReviveFlash")
        values["@superJumpFlash"] = info.get("SuperJumpFlash")
        values["@hasSuperDiveKickGroundImpact"] = name != "Mona"  # (Mona's HasSuperDiveKickGroundImpact override)
        players += struct.pack("<32s", name.encode()) + lf.pack(lf.CHAR_FIELDS, values, attack_index) +             lf.pack(lf.PLAYER_FIELDS, values, attack_index)

    sections = [b"".join(objects), b"".join(enemies), b"".join(camblocks), b"".join(waves), b"",
                b"".join(groups), struct.pack(f"<{len(members)}i", *members), settings, players, b"".join(pools),
                b"".join(spawners), b"".join(equip_pairs), b"".join(projectiles), b"".join(breakables),
                b"".join(triggers), b"".join(fxs), b"".join(particle_fxs), b"".join(projects), b"".join(emitter_instances),
                b"".join(emitter_patterns), b"".join(particle_instances), b"".join(particle_patterns), b"".join(basic_anims),
                b"".join(cutscenes), b"".join(cutscene_casts), b"".join(cutscene_actions), b"".join(cutscene_players),
                b"".join(bosses), b"".join(pickups), b"".join(cutscene_vos)]
    header_size = 4 * 64
    offsets, pos = [], header_size
    for sec in sections:
        offsets.append(pos)
        pos += len(sec)
    hdr = struct.pack("<II", lf_magic(), 1)
    hdr += struct.pack("<II", 0, 0)  # attacks live in attacks.bin
    hdr += struct.pack("<II", len(objects), offsets[0])
    hdr += struct.pack("<II", len(enemies), offsets[1])
    hdr += struct.pack("<II", len(camblocks), offsets[2])
    hdr += struct.pack("<II", len(waves), offsets[3])
    hdr += struct.pack("<II", 0, offsets[4])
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
    assert len(hdr) == header_size
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    with open(dst, "wb") as f:
        f.write(hdr + b"".join(sections))
    print(f"{dst}: {len(objects)} objects, {len(enemies)} enemies, {len(camblocks)} camera blocks, {len(waves)} waves, "
          f"{len(groups)} groups, {len(pools)} pools ({len(pooled)} objects), {len(spawners)} spawners")
    write_title_cards(level, os.path.join(os.path.dirname(os.path.dirname(dst)), "menu", "TitleCards.txt"))


# GameContextManager._titleCardLocation: each stage's location
TITLE_CARD_LOCATIONS = ["ChannelSix", "Streets", "Broadway", "CentralPark", "Sewers", "CrystalPalace", "Rooftops",
                        "Skyline", "ConeyIsland", "SiliconAlley", "Museum", "Lab", "Balaraphon", "Asteroid", "Hideout",
                        "TimeSquare"]


def write_title_cards(level, path):
    """menu/TitleCards.txt, the stages' title cards (tab separated): "format", the episode number's format and the
    location's title; then per stage its number, episode name, location and title card voice line (each level's
    own, kept from the file for the others)."""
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
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def lf_magic():
    return 0x4C564C54


if __name__ == "__main__":
    main()
