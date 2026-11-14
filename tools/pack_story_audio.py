"""Pack the sounds and music of the cutscenes the game plays on their own outside a stage (the story intro, the story
ending, the characters' endings, the pizza party: extracted/cutscenes/<Name>.json) and of the credits, for
source/ending.c and source/credits.c:

  sound/<Bank>.bnk     the cutscenes' sounds (their sound actions and their animations' sound messages)
  music/<Track>.mus    the music they play (each with the intro named beside it), and the credits' (Credits_Medley)

sounds.bin (every sound's definition) comes from tools/pack_sounds.py; run it first.

Usage:
    py tools/pack_story_audio.py <gameDir> <romfsDir> <Bank> [Name...]

Environment: EXTRA_SOUNDS=a,b (more sounds or groups for the bank: the menus' code plays them), EXTRA_MUSIC=Song[:Intro],...
(more music), NO_CREDITS=1 (not the credits' music).
"""
import json
import os
import sys
import tempfile

import numpy as np

import pack_sounds as ps

CREDITS_MUSIC = "Credits_Medley"  # CreditsMenu.Reset
# (the exported game data: extracted/ in the repo, or TMN_EXTRACTED's, as tools/build_romfs.py sets it)
EXTRACTED = os.environ.get("TMN_EXTRACTED") or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "extracted")


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    game_dir, romfs_dir, bank = sys.argv[1:4]
    snd = json.load(open(os.path.join(EXTRACTED, "audio", "sounds.json"), encoding="utf-8"))
    sounds, groups = snd["sounds"], snd["groups"]
    for i, s in enumerate(sounds):
        s["index"] = i
    sounds_by = {s["id"].lower(): s for s in sounds}
    groups_by = {g["id"].lower(): g for g in groups}
    cutscenes = [json.load(open(os.path.join(EXTRACTED, "cutscenes", n + ".json"), encoding="utf-8"))
                 for n in sys.argv[4:]]
    # Their sounds: as a level's cutscenes' (find_sound_names reads the animation sets' messages too)
    level = {"cutscenes": cutscenes, "objects": [], "pools": []}
    names = set(sounds_by) | set(groups_by)
    found = ps.find_sound_names(level, os.path.join(EXTRACTED, "anims"), names)["level"]
    found -= set(ps.CODE_SOUNDS)  # (the stages' code sounds: their banks have them)
    found |= {n for n in os.environ.get("EXTRA_SOUNDS", "").split(",") if n and n.lower() in names}
    ids = ps.expand(found, sounds_by, groups_by)
    pack = open(os.path.join(game_dir, "Content", "Audio", "SFXPack.pbn"), "rb")
    music_dir = os.path.join(game_dir, "Content", "Audio", "Music")
    tracks = {os.path.splitext(f)[0].lower(): os.path.join(music_dir, f) for f in os.listdir(music_dir)
              if f.endswith(".ogg")}
    with tempfile.TemporaryDirectory() as tmp:
        entries = []
        for i in sorted(ids):
            s = sounds[i]
            if s["packSize"] <= 0:
                continue
            pack.seek(s["packOffset"])
            pcm = np.frombuffer(pack.read(s["packSize"]), "<i2").reshape(-1, 2)
            looping = s["loopType"] != "NoLoop"
            if (pcm[:, 0] == pcm[:, 1]).all():
                n, d = ps.encode_mono(pcm[:, 0], tmp, looping)
                entries.append((i, n, [d]))
            else:
                n0, d0 = ps.encode_mono(np.ascontiguousarray(pcm[:, 0]), tmp, looping)
                n1, d1 = ps.encode_mono(np.ascontiguousarray(pcm[:, 1]), tmp, looping)
                entries.append((i, min(n0, n1), [d0, d1]))
        os.makedirs(os.path.join(romfs_dir, "sound"), exist_ok=True)
        size = ps.write_bank(os.path.join(romfs_dir, "sound", bank + ".bnk"), entries)
        print(f"sound/{bank}.bnk: {len(entries)} sounds, {size / 1048576:.2f} MB", flush=True)
        # Music: the PlayMusic actions' songs, each with its intro
        pairs = {}
        for cs in cutscenes:
            for ch in cs["Chapters"]:
                for a in ch["Actions"]:
                    if a["$type"] == "PlayMusicCutsceneAction" and a.get("Music"):
                        intro = a.get("IntroMusic") or ""
                        if a["Music"] not in pairs or intro:
                            pairs[a["Music"]] = intro
        if not os.environ.get("NO_CREDITS"):
            pairs.setdefault(CREDITS_MUSIC, "")
        for m in filter(None, os.environ.get("EXTRA_MUSIC", "").split(",")):
            song, _, intro = m.partition(":")
            pairs[song] = intro
        os.makedirs(os.path.join(romfs_dir, "music"), exist_ok=True)
        for song, intro in sorted(pairs.items()):
            if song.lower() not in tracks:
                print(f"music/{song}: not in the game's music", flush=True)
                continue
            size, n_intro, n_loop = ps.write_music(os.path.join(romfs_dir, "music", song + ".mus"),
                                                   tracks[intro.lower()] if intro else None, tracks[song.lower()], tmp)
            print(f"music/{song}.mus: {n_intro / ps.RATE:.0f} s intro ({intro or 'none'}) + {n_loop / ps.RATE:.0f} s, "
                  f"{size / 1048576:.2f} MB", flush=True)
            remix = ps.write_remix(romfs_dir, music_dir, song, intro, tmp)
            if remix:
                print(f"music/Remix/{song}.mus: {remix[0] / 1048576:.2f} MB", flush=True)


if __name__ == "__main__":
    main()
