"""Pack the game's sounds for a level into romfs/sound (from extracted/audio/sounds.json, `TMNTExtract sounds`, and
the game's Audio\\SFXPack.pbn and Audio\\Music):

  sound/sounds.bin       every sound's definition (all of them: the game's sound logic, cooldowns and random picks,
                         runs for sounds a level has no audio for too), the groups and the channels
  sound/<Level>.bnk      the level's sounds (its objects, enemies, scenery, cutscenes, settings) as DSP-ADPCM
  sound/<Char>.bnk       each player character's own sounds (its animations, voice, character info)
  music/<Track>.mus      the music the level plays, as stereo DSP-ADPCM streams

Sounds are 16-bit 48 kHz stereo in the game; here they're resampled to the 3DS DSP's rate (32728 Hz, soxr) and
DSP-ADPCM encoded (tools/dspadpcm), mono when both channels are the same.

Usage:
    py tools/pack_sounds.py <gameDir> <romfsDir> <level.json> [<levelName>]

Environment: SOUND_CACHE=<dir> (the encodings kept there and reused), SKIP_CHARACTER_BANKS=1 (only the level's bank),
ONLY_BANKS=Leonardo,... (only these characters' banks: no level bank, no music),
STAGE_JSON (the stage's scene: its music), EXTRA_CUTSCENES=A,B (cutscenes the level ends with: their sounds too),
STORY_LEVEL_JSON (the level's story mode export: its objects' sounds in the level's bank too, the story's own objects'),
EXTRA_SOUNDS=a,b (more sounds or groups for the level's bank: what code plays by name), SURVIVAL_DATA=<survival_data.json>
SURVIVAL_DIMENSION=<Name> (a survival dimension's level: its songs, SurvivalDimensionInfo.Music/MusicAlt and intros).

sounds.bin (little endian): "TSND", u32 soundCount, groupCount, channelCount, stringsSize; then
  channels: u32 name, f32 volume, i32 maxSounds, i32 playOnlyIfFree
  sounds:   u32 id, f32 volume (0-1), i32 poolSize, i32 loopType (0 no, 1 loop, 2 loop no interrupt), i32 cutOff
            (0 cut off, 1 no cut off, 2 mute until channel free), f32 pitchMin, pitchMax, i32 isVO, f32 cooldown,
            u32 samples48k (the game's length, 48 kHz), u8 channels[4] (channel indices, 255 none)
  groups:   u32 id, f32 cooldown, i32 chance, u32 firstMember, u32 memberCount
  members:  u32 sound index (each group's, in order)
  strings
.bnk: "TBNK", u32 count, then per entry: u32 sound index, u32 offset, u32 samples (32728 Hz), u8 channels, u8 pad[3];
      then per channel at offset: i16 coefs[16], i16 loopHist[2] (the decoder's history when a looping sound starts
      over), the frames (8 bytes per 14 samples); entries 4-byte aligned. (A looping sound's length is a whole number
      of frames, stretched by under a sample, so it loops without a gap.)
.mus: "TMUS", u32 introSamples, u32 loopSamples, u32 blockFrames, i16 coefs[2][16] (L, R: the intro's and the loop's),
      i16 loopHist[2][2] (each channel's history at the loop's start); then the intro's blocks, then the loop's: each
      block blockFrames ADPCM frames of L then of R (the last one padded). Both parts are whole frames long.
"""
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ENCODER = os.environ.get("DSPADPCM") or os.path.join(HERE, "dspadpcm", "dspadpcm.exe")
# (the exported game data: extracted/ in the repo, or TMN_EXTRACTED's, as tools/build_romfs.py sets it)
EXTRACTED = os.environ.get("TMN_EXTRACTED") or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "extracted")
FFMPEG = os.environ.get("FFMPEG", r"C:\ffmpeg-7.1-full_build\bin\ffmpeg.exe")
RATE = 32728
BLOCK_FRAMES = 1024  # a music block: 14336 samples (0.44 s) per channel

# Players' internal names (characterInfo keys, Player\ templates) to their animation folder (the bank's name).
CHARACTERS = {"Leo": "Leonardo", "Leonardo": "Leonardo", "Michelangelo": "Michelangelo", "Raphael": "Raphael",
              "Donatello": "Donatello", "April": "April", "Splinter": "Splinter", "Casey": "Casey", "Usagi": "Usagi",
              "Karai": "Karai", "Mondo": "Mondo", "Mona": "Mona"}

# Sounds the game's code plays by name (the port plays them as it ports each call).
CODE_SOUNDS = [
    "VO\\LevelComplete",  # CompletionHUD.StateActiveIdle
    "Boss_Dead",          # (Bebop's KO sound)
    "VO\\GoMessage",      # MainHUD.UpdateGoArrow
    "Object_GOSign",      # (the HUD's go arrow animation)
    "Menus\\MainMenu_Move",     # (the pause menu's options: MenuSounds.Select, the options list's move sound)
    "Menus\\MainMenu_Confirm",  # (the options list's confirm sound)
    "Menus\\CharacterSelection_Move",  # (a player joining a game as it goes: CharacterSelectionPanel's game mode)
    "VO\\RadicalModeActivate",  # Player.StateRadicalModeStart (story mode)
    "Player_RadicalBlast",      # (radical mode's FX animation, which the level's animations leave out)
    "Player_KnockdownStun_Loop",  # Player.StateDizzy, StateKnockdownStunned
]
# ...and the ones a character's own code plays (its bank's)
CHARACTER_CODE_SOUNDS = {
    "Karai": ["Karai_ElectricDecay",                # Karai.Tick: her lightning mode wearing off
              "Karai_Rising", "VO\\Karai\\IzunaDrop"],  # Karai.StateSlam: the Izuna Drop's start
}


def strings(o, out):
    if isinstance(o, dict):
        for v in o.values():
            strings(v, out)
    elif isinstance(o, list):
        for v in o:
            strings(v, out)
    elif isinstance(o, str):
        out.add(o)


def unused_pools(level):
    """The pools no one in the level can use: every level's pools hold every boss's projectiles and clones, and only
    the boss that fires them (its animation folder named by something outside the pools) uses them."""
    outside = set()
    for key, value in level.items():
        if key != "pools":
            strings(value, outside)
    outside = "\n".join(outside).replace("\\", "/")
    unused = []
    for p in level["pools"]:
        ss = set()
        strings(p, ss)
        bosses = {m.group(1) for s in ss for m in [re.match(r"2d/Animations/Bosses/([^/]+)/", s.replace("\\", "/"))] if m}
        if bosses and not any("Animations/Bosses/" + b + "/" in outside for b in bosses):
            unused.append(p)
    return unused


def find_sound_names(level, anim_dir, sound_names):
    """{bank: set of sound or group names} (bank: the level, or a character's animation folder)."""
    banks = {"level": set()}
    unused = unused_pools(level)
    level = dict(level, pools=[p for p in level["pools"] if not any(p is u for u in unused)])

    def add(bank, ss):
        banks.setdefault(bank, set()).update(s for s in ss if s.lower() in sound_names)

    for key, value in level.items():
        if key in ("objects", "pools", "characterInfo"):
            continue
        ss = set()
        strings(value, ss)
        add("level", ss)
    for name, info in (level.get("characterInfo") or {}).items():
        ss = set()
        strings(info, ss)
        add(CHARACTERS.get(name, "level"), ss)
    objs = list(level["objects"]) + [o for p in level["pools"] for o in p["objects"]]
    for o in objs:
        ss = set()
        strings(o, ss)
        add(CHARACTERS.get(o["type"], "level") if o["type"] in CHARACTERS else "level", ss)
    # Animation sets: the players' to their bank, the rest to the level's.
    sets = set()
    strings(level, sets)
    for s in sets:
        rel = s.replace("\\", "/")
        if not rel.startswith("2d/Animations/"):
            continue
        p = os.path.join(anim_dir, rel + ".json")
        if not os.path.exists(p):
            continue
        doc = json.load(open(p, encoding="utf-8"))
        names = {m["data"] for a in doc["animations"] for f in a["frames"] for m in f["messages"] if m["kind"] == "sound"}
        parts = rel.split("/")
        bank = parts[3] if parts[2] == "Players" and parts[3] in CHARACTERS.values() else "level"
        add(bank, names)
    add("level", CODE_SOUNDS)
    for name, ss in CHARACTER_CODE_SOUNDS.items():
        if name in banks:
            add(name, ss)
    # Sounds the code plays for what the level has (named in no data): a board's roll (Character.PostTick, by its
    # VehicleType), the Stage 9 frog coaster's riders' cheer (LeatherheadFrogCoaster.ROLLERCOASTER_SOUND)
    every = set()
    strings(level, every)
    if every & {"CheapskateFoot", "CheapskatePlayer"}:
        add("level", ["Object_CheapSkate_Roll"])
    if every & {"HoverCheapskateFoot", "HoverCheapskatePlayer"}:
        add("level", ["Object_FlyingSkate_Roll"])
    if any(o.get("type") == "LeatherheadFrogCoaster" for o in objs):
        add("level", ["VO\\RollerCoaster"])

    # The cutscene lines the port names from parts (PlayVoiceOverOnCharacter: VO\<Character>\<VO>, pack_level's alias)
    def composed_vo(o):
        if isinstance(o, dict):
            if o.get("$type") == "PlayVoiceOverOnCharacter" and o.get("Character") and o.get("VO"):
                add("level", ["VO\\%s\\%s" % (o["Character"], o["VO"])])
            for v in o.values():
                composed_vo(v)
        elif isinstance(o, list):
            for v in o:
                composed_vo(v)
    composed_vo(level)
    return banks


def expand(names, sounds_by, groups_by, seen=frozenset()):
    out = set()
    for n in names:
        k = n.lower()
        if k in groups_by:
            if k not in seen:  # (a group listing itself, as VO\Rahzar\KO does: its own sounds only)
                out |= expand(groups_by[k]["sounds"], sounds_by, groups_by, seen | {k})
        elif k in sounds_by:
            out.add(sounds_by[k]["index"])
    return out


def to_frames(x):
    """Stretch a signal (by under a sample) to a whole number of ADPCM frames, so it loops without a gap."""
    n = len(x)
    m = max(14, int(round(n / 14.0)) * 14)
    if m == n:
        return x
    t = np.linspace(0, n - 1, m)
    return np.round(np.interp(t, np.arange(n), x.astype(np.float64))).astype("<i2")


def encode_raw(x, tmp, coefs=None, hist=None):
    """int16 at RATE -> coefs + frames (the encoder's output); coefs: a coefs file to use; hist: (h1, h2)."""
    raw, dsp = os.path.join(tmp, "e.raw"), os.path.join(tmp, "e.dsp")
    np.ascontiguousarray(x, dtype="<i2").tofile(raw)
    cmd = [ENCODER]
    if coefs:
        cmd += ["-c", coefs]
    if hist:
        cmd += ["-h", str(int(hist[0])), str(int(hist[1]))]
    subprocess.run(cmd + [raw, dsp], check=True)
    return open(dsp, "rb").read()


def resample(pcm16, tmp, channels=1):
    """48 kHz int16 (mono, or interleaved stereo) -> RATE."""
    raw48, raw32 = os.path.join(tmp, "a48.raw"), os.path.join(tmp, "a32.raw")
    np.ascontiguousarray(pcm16, dtype="<i2").tofile(raw48)
    subprocess.run([FFMPEG, "-y", "-loglevel", "error", "-f", "s16le", "-ar", "48000", "-ac", str(channels), "-i", raw48,
                    "-af", "aresample=resampler=soxr:precision=28", "-ar", str(RATE), "-f", "s16le", raw32], check=True)
    out = np.fromfile(raw32, "<i2")
    return out.reshape(-1, channels) if channels > 1 else out


# SOUND_CACHE=<dir>: each sound's and song's encoding kept there, by what it's made from: packing another level (or
# the same one again) reuses it instead of running ffmpeg and the encoder again (tools/build_romfs.py sets it)
CACHE = os.environ.get("SOUND_CACHE")


def write_file(path, data):
    """The whole file at once, by a rename: another process packing at the same time never sees half of it"""
    tmp = "%s.%d.tmp" % (path, os.getpid())
    with open(tmp, "wb") as f:
        f.write(data)
    for attempt in range(100):
        try:
            os.replace(tmp, path)
            return
        except PermissionError:  # (another process replacing it this instant, or a virus scanner looking at it)
            time.sleep(0.05)
    os.replace(tmp, path)


def cached(key, make):
    """make() -> bytes, kept in SOUND_CACHE under key (when it's set). Several processes pack at once and often need the
    same sound (a boss's music, the shared sounds): one that finds it there reads it; the others make it and put it
    there only if it isn't yet (never over another's copy: on Windows, opening a file while another process replaces
    it fails, Errno 13, which stopped 1.0.1 builds). Same key, same bytes, so whichever copy is there will do."""
    if not CACHE:
        return make()
    path = os.path.join(CACHE, key)
    for attempt in range(50):
        try:
            with open(path, "rb") as f:
                return f.read()
        except FileNotFoundError:
            break
        except PermissionError:  # (a virus scanner looking at it this instant: tried again for a few seconds)
            time.sleep(0.1)
    data = make()  # (not there, or it couldn't be read: made here)
    os.makedirs(CACHE, exist_ok=True)
    tmp = "%s.%d.tmp" % (path, os.getpid())
    with open(tmp, "wb") as f:
        f.write(data)
    try:
        os.rename(tmp, path)  # (on Windows only if it isn't there yet)
    except OSError:  # (another process put it there first)
        try:
            os.remove(tmp)
        except OSError:
            pass
    return data


def encode_mono(pcm16, tmp, looping=False):
    """48 kHz mono int16 -> (samples at RATE, coefs + loop history + frames)."""
    pcm16 = np.ascontiguousarray(pcm16, dtype="<i2")
    key = "%s_%d.enc" % (hashlib.sha1(pcm16.tobytes()).hexdigest(), looping)
    data = cached(key, lambda: b"".join(struct.pack("<I", n) + d for n, d in [encode_mono_uncached(pcm16, tmp, looping)]))
    return struct.unpack_from("<I", data)[0], data[4:]


def encode_mono_uncached(pcm16, tmp, looping):
    x = resample(pcm16, tmp)
    if looping:
        x = to_frames(x)
        hist = (int(x[-1]), int(x[-2])) if len(x) >= 2 else (0, 0)
        d = encode_raw(x, tmp, hist=hist)
    else:
        hist = (0, 0)
        d = encode_raw(x, tmp)
    return len(x), d[:32] + struct.pack("<2h", *hist) + d[32:]


def write_bank(path, entries):
    out = bytearray(b"TBNK" + struct.pack("<I", len(entries)))
    table_size = len(entries) * 16
    data = bytearray()
    recs = []
    for index, samples, chans in entries:
        off = 8 + table_size + len(data)
        recs.append(struct.pack("<IIIB3x", index, off, samples, len(chans)))
        for c in chans:
            data += c
        while len(data) % 4:
            data += b"\0"
    for r in recs:
        out += r
    out += data
    write_file(path, bytes(out))
    return len(out)


def decode_ogg(ogg, tmp):
    raw = os.path.join(tmp, "m.raw")
    subprocess.run([FFMPEG, "-y", "-loglevel", "error", "-i", ogg, "-af", "aresample=resampler=soxr:precision=28",
                    "-ar", str(RATE), "-ac", "2", "-f", "s16le", raw], check=True)
    return np.fromfile(raw, "<i2").reshape(-1, 2)


def write_music(path, intro_ogg, loop_ogg, tmp):
    """A track (an optional intro, then its loop) as one stream: whole frames, one set of predictors per channel."""
    srcs = [f for f in (intro_ogg, loop_ogg) if f]

    def name(f):  # (a remix: named as such, its file's name the original's)
        remix = os.path.basename(os.path.dirname(f)).lower() == "remix"
        return ("Remix/" if remix else "") + os.path.basename(f)

    key = "%s.mus" % hashlib.sha1("|".join("%s:%d" % (name(f), os.path.getsize(f)) for f in srcs)
                                   .encode()).hexdigest()
    data = cached(key, lambda: make_music(intro_ogg, loop_ogg, tmp))
    write_file(path, data)
    n_intro, n_loop = struct.unpack_from("<II", data, 4)
    return len(data), n_intro, n_loop


def write_remix(romfs_dir, music_dir, song, intro, tmp):
    """The options' Track selection, Remix (AudioManager's music search path "Remix"): the song's remix as
    music/Remix/<song>.mus, with its intro's remix, when the game has it (Content/Audio/Music/Remix). None without."""
    remix_dir = os.path.join(music_dir, "Remix")
    if not os.path.isdir(remix_dir):
        return None
    files = {os.path.splitext(f)[0].lower(): os.path.join(remix_dir, f) for f in os.listdir(remix_dir)
             if f.endswith(".ogg")}
    loop = files.get(song.lower())
    if not loop:
        return None
    os.makedirs(os.path.join(romfs_dir, "music", "Remix"), exist_ok=True)
    return write_music(os.path.join(romfs_dir, "music", "Remix", song + ".mus"),
                       files.get(intro.lower()) if intro else None, loop, tmp)


def make_music(intro_ogg, loop_ogg, tmp):
    intro = decode_ogg(intro_ogg, tmp) if intro_ogg else None
    loop = decode_ogg(loop_ogg, tmp)
    parts, coefs, hists = [], [], []
    chans_intro, chans_loop = [], []
    for c in range(2):
        li = to_frames(np.ascontiguousarray(loop[:, c]))
        ii = to_frames(np.ascontiguousarray(intro[:, c])) if intro is not None else None
        # one set of predictors for both parts (the DSP's are per channel)
        both = np.concatenate([ii, li]) if ii is not None else li
        cfile, raw = os.path.join(tmp, "coefs.bin"), os.path.join(tmp, "both.raw")
        np.ascontiguousarray(both, dtype="<i2").tofile(raw)
        subprocess.run([ENCODER, "-a", raw, cfile], check=True)
        hist = (int(li[-1]), int(li[-2]))
        chans_loop.append(encode_raw(li, tmp, coefs=cfile, hist=hist)[32:])
        chans_intro.append(encode_raw(ii, tmp, coefs=cfile)[32:] if ii is not None else b"")
        coefs.append(open(cfile, "rb").read()[:32])
        hists.append(struct.pack("<2h", *hist))
        n_loop, n_intro = len(li), len(ii) if ii is not None else 0
    head = bytearray(b"TMUS" + struct.pack("<III", n_intro, n_loop, BLOCK_FRAMES))
    for c in range(2):
        head += coefs[c]
    for c in range(2):
        head += hists[c]
    body = bytearray()
    for chans in (chans_intro, chans_loop):
        nframes = len(chans[0]) // 8
        for b in range(0, nframes, BLOCK_FRAMES):
            for c in range(2):
                blk = chans[c][b * 8:(b + BLOCK_FRAMES) * 8]
                body += blk + b"\0" * (BLOCK_FRAMES * 8 - len(blk))
    return bytes(head + body)


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    game_dir, romfs_dir, level_json = sys.argv[1:4]
    level_name = sys.argv[4] if len(sys.argv) > 4 else os.path.splitext(os.path.basename(level_json))[0]
    snd = json.load(open(os.path.join(EXTRACTED, "audio", "sounds.json"), encoding="utf-8"))
    sounds, groups, channels = snd["sounds"], snd["groups"], snd["channels"]
    for i, s in enumerate(sounds):
        s["index"] = i
    sounds_by = {s["id"].lower(): s for s in sounds}
    groups_by = {g["id"].lower(): g for g in groups}
    os.makedirs(os.path.join(romfs_dir, "sound"), exist_ok=True)
    os.makedirs(os.path.join(romfs_dir, "music"), exist_ok=True)

    # sounds.bin
    strtab = bytearray()
    str_off = {}

    def sref(s):
        if s not in str_off:
            str_off[s] = len(strtab)
            strtab.extend(s.encode("utf-8") + b"\0")
        return str_off[s]

    chan_index = {c["name"]: i for i, c in enumerate(channels)}
    loops = {"NoLoop": 0, "Loop": 1, "LoopNoInterrupt": 2}
    cuts = {"CutOff": 0, "NoCutOff": 1, "MuteUntilChannelFree": 2}
    out = bytearray()
    for c in channels:
        out += struct.pack("<Ifii", sref(c["name"]), c["volume"] / 100.0, c["maxSounds"],
                           1 if c["playType"] == "PlayOnlyIfFree" else 0)
    for s in sounds:
        ch = [chan_index.get(n, 255) for n in s["channels"]][:4]
        ch += [255] * (4 - len(ch))
        out += struct.pack("<IfiiiffifI4B", sref(s["id"]), s["volume"] / 100.0, s["poolSize"], loops[s["loopType"]],
                           cuts[s["cutOffType"]], s["pitchMin"], s["pitchMax"], 1 if s["isVO"] else 0, s["cooldown"],
                           max(s["packSize"], 0) // 4, *ch)
    members = []
    for g in groups:
        idx = [sounds_by[n.lower()]["index"] for n in g["sounds"] if n.lower() in sounds_by]
        out += struct.pack("<IfiII", sref(g["id"]), g["cooldown"], g["chanceToPlay"], len(members), len(idx))
        members += idx
    for m in members:
        out += struct.pack("<I", m)
    head = b"TSND" + struct.pack("<IIII", len(sounds), len(groups), len(channels), len(strtab))
    write_file(os.path.join(romfs_dir, "sound", "sounds.bin"), bytes(head + out + strtab))

    # Banks
    level = json.load(open(level_json, encoding="utf-8"))
    # (and the stage's own cutscenes the game plays apart from it: its endings, extracted/cutscenes/StageNN_*.json)
    import glob
    stage_prefix = level_name.replace("_", "")
    level["standaloneCutscenes"] = [json.load(open(p, encoding="utf-8")) for p in
                                    sorted(glob.glob(os.path.join(EXTRACTED, "cutscenes", stage_prefix + "_*.json")))]
    # (EXTRA_CUTSCENES=A,B: other standalone cutscenes the level ends with, its bank preloading their sounds: the
    # last stage's story ending and pizza party)
    for n in filter(None, os.environ.get("EXTRA_CUTSCENES", "").split(",")):
        level["standaloneCutscenes"].append(json.load(open(os.path.join(EXTRACTED, "cutscenes", n + ".json"),
                                                           encoding="utf-8")))
    story_json = os.environ.get("STORY_LEVEL_JSON")
    if story_json:  # (one bank for both modes: the story's objects' sounds with the arcade's)
        story = json.load(open(story_json, encoding="utf-8"))
        level["objects"] = level["objects"] + story["objects"]
        level["pools"] = level["pools"] + story["pools"]
    # (a survival dimension's: its SurvivalDimensionInfo with the level, for its songs)
    if os.environ.get("SURVIVAL_DATA") and os.environ.get("SURVIVAL_DIMENSION"):
        sdata = json.load(open(os.environ["SURVIVAL_DATA"], encoding="utf-8"))
        level["survivalDimension"] = next((d for d in sdata["dimensions"] if d["Name"] == os.environ["SURVIVAL_DIMENSION"]), {})
        # (and the boss transformations, any of which a reward can give in any dimension: their animations' sounds,
        # their lines, Bebop's gun glow)
        level["survivalMutations"] = sdata["mutations"] + ["2d\\Animations\\Bosses\\Bebop\\GunProjectile\\GunProjectile"]
    names = set(sounds_by) | set(groups_by)
    banks = find_sound_names(level, os.path.join(EXTRACTED, "anims"), names)
    banks["level"] |= {n for n in os.environ.get("EXTRA_SOUNDS", "").split(",") if n and n.lower() in names}
    # (a character's bank leaves out only what every level's bank has, the code's sounds: the same banks whichever
    # level was packed last)
    level_set = expand([n for n in CODE_SOUNDS if n.lower() in names], sounds_by, groups_by)
    pack = open(os.path.join(game_dir, "Content", "Audio", "SFXPack.pbn"), "rb")
    with tempfile.TemporaryDirectory() as tmp:
        cache = {}

        def encode(index):
            if index not in cache:
                s = sounds[index]
                if s["packSize"] <= 0:
                    cache[index] = None
                else:
                    pack.seek(s["packOffset"])
                    pcm = np.frombuffer(pack.read(s["packSize"]), "<i2").reshape(-1, 2)
                    looping = s["loopType"] != "NoLoop"
                    if (pcm[:, 0] == pcm[:, 1]).all():
                        n, d = encode_mono(pcm[:, 0], tmp, looping)
                        cache[index] = (n, [d])
                    else:
                        n0, d0 = encode_mono(np.ascontiguousarray(pcm[:, 0]), tmp, looping)
                        n1, d1 = encode_mono(np.ascontiguousarray(pcm[:, 1]), tmp, looping)
                        cache[index] = (min(n0, n1), [d0, d1])
            return cache[index]

        only = [b for b in os.environ.get("ONLY_BANKS", "").split(",") if b]
        for bank, bnames in sorted(banks.items()):
            # (SKIP_CHARACTER_BANKS=1: only the level's bank, the characters' packed with another level; ONLY_BANKS=a,b:
            # only these characters' banks, another job packing the level's)
            if bank != "level" and os.environ.get("SKIP_CHARACTER_BANKS") or only and bank not in only:
                continue
            ids = expand(bnames, sounds_by, groups_by)
            if bank != "level":
                ids -= level_set
            entries = []
            for i in sorted(ids):
                e = encode(i)
                if e:
                    entries.append((i, e[0], e[1]))
            name = level_name if bank == "level" else bank
            size = write_bank(os.path.join(romfs_dir, "sound", name + ".bnk"), entries)
            print(f"sound/{name}.bnk: {len(entries)} sounds, {size / 1048576:.2f} MB", flush=True)
        if only:
            return

        # Music: the tracks the level names (its music, boss and cutscene tracks, the completion music)
        music_dir = os.path.join(game_dir, "Content", "Audio", "Music")
        tracks = {os.path.splitext(f)[0].lower(): os.path.join(music_dir, f) for f in os.listdir(music_dir)
                  if f.endswith(".ogg")}
        ss = set()
        strings(level, ss)
        stage_json = os.environ.get("STAGE_JSON")
        if stage_json:
            strings(json.load(open(stage_json, encoding="utf-8")), ss)
        stage = json.load(open(stage_json, encoding="utf-8")) if stage_json else {}
        # Each song with the intro the data names beside it (Music/MusicIntro, music/musicIntro, MusicLow/
        # MusicLowIntro, PlayMusic actions' Music/IntroMusic); songs named alone play alone.
        pairs = {}

        def find_pairs(o):
            if isinstance(o, dict):
                lower = {k.lower(): v for k, v in o.items()}
                for k, v in o.items():
                    if isinstance(v, str) and v.lower() in tracks and not k.lower().endswith("intro"):
                        intro = lower.get(k.lower() + "intro") or lower.get("intro" + k.lower()) or ""
                        if not (isinstance(intro, str) and intro.lower() in tracks):
                            intro = ""
                        if v not in pairs or intro:
                            pairs[v] = intro
                for v in o.values():
                    find_pairs(v)
            elif isinstance(o, list):
                for v in o:
                    find_pairs(v)

        find_pairs(level)
        # (the title card's jingle: GameContextManager plays it by name)
        if "misc_title_card" in tracks:
            pairs.setdefault("MISC_Title_Card", "")
        find_pairs(stage)
        if stage_json:
            # (the stage's own music, which the level starts: Scene2d.PlayMusic)
            with open(os.path.join(romfs_dir, "sound", level_name + ".txt"), "w", encoding="utf-8") as f:
                f.write("music=%s\nmusicIntro=%s\nskipGenericIntroVO=%d\n" % (
                    stage.get("music") or "", stage.get("musicIntro") or "", bool(level.get("skipGenericIntroVO"))))
        for song, intro in sorted(pairs.items()):
            size, n_intro, n_loop = write_music(os.path.join(romfs_dir, "music", song + ".mus"),
                                                tracks[intro.lower()] if intro else None, tracks[song.lower()], tmp)
            print(f"music/{song}.mus: {n_intro / RATE:.0f} s intro ({intro or 'none'}) + {n_loop / RATE:.0f} s, "
                  f"{size / 1048576:.2f} MB", flush=True)
            remix = write_remix(romfs_dir, music_dir, song, intro, tmp)
            if remix:
                print(f"music/Remix/{song}.mus: {remix[0] / 1048576:.2f} MB", flush=True)


if __name__ == "__main__":
    main()
