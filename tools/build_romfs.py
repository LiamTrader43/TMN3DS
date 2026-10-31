"""Build TMN3DS's game data from the player's own copy of Teenage Mutant Ninja Turtles: Shredder's Revenge (the Steam
PC version): every step from the game's install to the folder the 3DS reads (sdmc:/3ds/TMN3DS/), in order. First
TMNTExtract exports what the port needs from the game (into a work folder), then the tools/pack_*.py scripts pack it
for the 3DS.

Usage:
    py tools/build_romfs.py <gameDir> <outDir> [--work <dir>] [--from <step>] [--only <step>] [--list] [--log <file>]

The jobs run in their own processes, several at once (as many as the cores and the free memory allow).

outDir gets the data (copy its contents to the SD card's /3ds/TMN3DS/). The work folder (default: <outDir>/../
TMN3DS_work) keeps the exported data between runs; --from / --only restart at or run a single step (--list shows them).

Needs: TMNTExtract (tools/TMNTExtract, built: dotnet build -c Release), Python 3 with numpy and Pillow, tex3ds
(devkitPro), ffmpeg (FFMPEG, or on PATH) and tools/dspadpcm/dspadpcm.exe. tools/extractor_gui.py runs this with a
window.
"""
import concurrent.futures
import json
import os
import runpy
import shutil
import subprocess
import sys
import threading
import time

# The pack scripts: here, or (a release, tools/release/make_release.py's) in the app's bundle
TOOLS = os.path.join(sys._MEIPASS, "tools") if getattr(sys, "frozen", False) else os.path.dirname(os.path.abspath(__file__))
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)

if os.name == "nt" and getattr(sys, "frozen", False):
    # (every program the packers start (tex3ds, ffmpeg, dspadpcm) without a console window of its own: from the Data
    # Builder, a windowed app with no console, each would open one)
    class _NoWindowPopen(subprocess.Popen):
        def __init__(self, *args, **kwargs):
            kwargs["creationflags"] = kwargs.get("creationflags", 0) | subprocess.CREATE_NO_WINDOW
            super().__init__(*args, **kwargs)

    subprocess.Popen = _NoWindowPopen



def memory_available_gb():
    """The memory free for the jobs (Windows; elsewhere a guess)"""
    if os.name == "nt":
        import ctypes

        class Status(ctypes.Structure):
            _fields_ = [("length", ctypes.c_uint32), ("load", ctypes.c_uint32), ("total", ctypes.c_uint64),
                        ("avail", ctypes.c_uint64), ("pageTotal", ctypes.c_uint64), ("pageAvail", ctypes.c_uint64),
                        ("virtTotal", ctypes.c_uint64), ("virtAvail", ctypes.c_uint64), ("extAvail", ctypes.c_uint64)]

        st = Status()
        st.length = ctypes.sizeof(Status)
        if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(st)):
            return st.avail / 1073741824
    return 8.0


# How many jobs at once: by the cores, and the memory each kind of job takes (TMNTExtract loads the game's content:
# about 0.6 GB; a packer about 0.5 GB)
CORES = os.cpu_count() or 4
EXPORT_WORKERS = max(2, min(CORES // 2, int(memory_available_gb() / 0.6), 8))
PACK_WORKERS = max(2, min(CORES, int(memory_available_gb() / 0.5), 16))


def script_command(script, args):
    """The command running a pack script: Python on it, or (a release) the app itself, --run-script"""
    if getattr(sys, "frozen", False):
        return [sys.executable, "--run-script", script] + args
    return [sys.executable, os.path.join(TOOLS, script)] + args


def run_script(argv):
    """--run-script <script> args...: a pack script run here, as its own program (a release's jobs)"""
    if getattr(sys, "frozen", False) and os.name == "nt" and sys.stdout is None:
        # (a windowed app has no sys.stdout: the pipes its parent gave it)
        import ctypes
        import msvcrt
        for n, name in ((-11, "stdout"), (-12, "stderr")):
            h = ctypes.windll.kernel32.GetStdHandle(n)
            if h and h != -1:
                setattr(sys, name, open(msvcrt.open_osfhandle(h, 0), "w", encoding="utf-8", errors="replace",
                                        buffering=1))
    sys.argv = [os.path.join(TOOLS, argv[0])] + argv[1:]
    runpy.run_path(sys.argv[0], run_name="__main__")


# What the port reads of the game's, by TMNTExtract's names
FONTS = ["AverageJoe", "BigAppleEmboss", "BigAppleOutline", "HamatoYoshiOutline", "NutshellNewsEmboss",
         "NutshellNewsOutline"]
MENUS = ["MainMenu", "CharacterSelect", "GameOver", "HUD", "CompletionHUD", "TitleCard", "GrabReaction",
         "SavingHUD", "SpecialAttackReminder", "Popup", "Credits", "WorldMap", "SideMission", "HowToPlayBG",
         "HowToPlayFG"]
# tools/pack_menu.py's arguments: each menu, only the top-level controls the port shows (Out=Name: a part on its own)
MENU_PACKS = ["MainMenu:Background,Header,MainMenuGroup,DifficultyGroup,OptionsGroup,StartGameGroup,ResetGameGroup,Portrait,TitleScreen", "CharacterSelect",
              "GameOver:MainMenuBackground,Shredder,Header,ContinueGroup,GameOverGroup", "HUD:Panel0,BossName1,BossName2,BalloonMiniGameTitle,ChallengeUpdateGroup,PowerLevelUpStripe",
              "Pause=HUD:PauseMenu", "Popup", "CompletionHUD",
              "TitleCard:" + ",".join("Stage_%02d" % n for n in range(1, 17)) + ",Header", "GrabReaction",
              "SpecialAttackReminder", "WorldMap:Overlay,AcceptGroup", "SideMission", "HowToPlayBG", "HowToPlayFG"]
CHARACTERS = ["Leo", "Michelangelo", "Raphael", "Donatello", "April", "Splinter", "Casey", "Usagi", "Karai", "Mondo",
              "Mona"]
MOVES = ["Walk", "Run", "Jump", "SuperJump", "Backflip", "Roundoff", "Attack", "ComboAttack", "BackKick", "Grab",
         "ShoulderThrow", "FlingToss", "FlingSlam", "HeavySwing", "RisingKick", "DiveKick", "ShoulderBash",
         "SomersaultSlice", "FlyingKick", "SlidingKick", "EscapeRoll", "WakeupRoll", "SpecialAttack", "SuperDiveKick",
         "SuperFlyingKick", "Taunt", "RadicalMode", "CheerUp", "Reanimate", "SandwichAttack", "TubularSpin",
         "HomerunSwing"]
# The How To Play's scene (GameSettings.GameContextHowToPlay)
HOW_TO_PLAY_SCENE = "2d\\Level\\Scene2d\\HowToPlay"
# ...and the sounds Player's code plays by name in it (a downed player's stun loop, radical mode's start and blast)
HOW_TO_PLAY_SOUNDS = ["Player_KnockdownStun_Loop", "VO\\RadicalModeActivate", "Player_RadicalBlast"]
# Story mode's side missions: their NPCs (WorldMapSideMissionWaypoint.NPCName) and the collectibles they ask for
SIDE_MISSION_NPCS = ["Burne", "Irma", "PunkFrog", "Vernon", "NeutrinoKid"]
SIDE_MISSION_COLLECTIBLES = ["Headline", "SecretDiary", "DisgustingBug", "VHSTape", "CrystalShard"]
# Story mode's strings (TMNTExtract story writes them into story.json with the power levels and challenges)
STORY_STRINGS = ["mnuChallengeInProgress", "mnuChallengeCompleted", "mnuChallengeFailed", "mnuPowerLevelUp",
                 "mnuPowerLevelUpHPreward", "mnuPowerLevelUpNinjaPowerreward", "mnuPowerLevelUpLifereward",
                 "mnuPowerLevelUpAirSpecial", "mnuPowerLevelUpAirSpecialDesc", "mnuPowerLevelUpBackflipSpecial",
                 "mnuPowerLevelUpBackflipSpecialDesc", "mnuPowerLevelUpRadicalMode", "mnuPowerLevelUpRadicalModeDesc",
                 "mnuStoryMode", "mnuContinue", "mnuNewGame", "mnuArcadeMode"]

# The game's strings (LocIDs) the port shows, by the file TMNTExtract writes them to
STRINGS = {
    "FrontendStrings": ["chr" + c for c in CHARACTERS] + [
        "mnuPressAnyButton", "mnuTitleLegal", "mnuSelectCharacter", "mnuPressToJoin", "mnuEasy", "mnuNormal", "mnuHard",
        "mnuContinueTitle", "mnuGameOver", "mnuContinueContinue", "mnuContinueAbandon", "mnuContinueRemainingContinues",
        "mnuArcadeMode", "mnuExit"],
    "PauseStrings": [
        "mnuPaused", "mnuResume", "mnuOptions", "mnuMoveList", "mnuReturnToMainMenu", "mnuReturnToMainMenuWarning",
        "pauseTime", "mnuFilterDifficulty", "optnMasterVolume", "mnuMusicVolume", "mnuSoundVolume", "mnuVoiceOverVolume",
        "optnShakingEffects", "mnuOn", "mnuOff", "mnuMoveTeamAttackDetail", "mnuConfirm", "mnuBack"] + [
        "mnuMove" + m + k for m in MOVES for k in ("Name", "Details", "ExtraInfo")],
    "GameStrings": ["txtManholeMessage" + c for c in CHARACTERS],
    # The How To Play's: its HUD's texts and notes, its hold to skip, each sequence's controls
    "HowToPlayStrings": ["mnuHowToPlay", "mnuHowToProgress", "mnuHowToConsumesNinjaPower", "mnuHowToReplenishesNinjaPower",
                         "mnuHowToCostsHealthPoints", "mnuHowToReceivesHealthPoints", "mnuHowToRequiresNinjaPower",
                         "mnuHowToUnlockedAtPowerLevel", "mnuHowToBreaksEnemyGuard", "mnuHoldToSkip"] +
                        ["mnuHowToControlsSequence%d" % n for n in range(1, 22)],
    # Story mode's menus: the main menu's, the pause menu's and the game over's
    "StoryStrings": ["mnuStoryMode", "mnuContinue", "mnuNewGame", "mnuStartGame", "mnuReturnToMap", "mnuGameOverRetry",
                     "mnuGameOverGoToMap", "mnuGameOverSelectHero", "mnuGameOverQuitToMenu", "mnuResetStoryPrompt",
                     "mnuChallenges", "mnuCollectibles", "mnuWorldMap", "mnuResetStory", "mnuResetStoryAndCharacters",
                     "lvlEpisodeNumber", "mnuBestTime", "mapPan", "mapTurtleLair", "mnuConfirmExitWorldMap",
                     "mnuSideMission", "mnuResetPowerLevelsPrompt", "mnuChallengeInProgress", "mnuChallengeCompleted",
                     "mnuChallengeFailed"] + ["lvlEpisodeName%02d" % n for n in range(1, 17)] +
                    # (the side missions': the world map's overview and reveals, SideMissionMenu's; its labels' text
                    # comes with the menu)
                    ["mnuNPC%sSideMission%s" % (n, k) for n in SIDE_MISSION_NPCS
                     for k in ("Title", "Desc", "CompletedDesc", "Overview", "RevealDesc", "ReadyDesc")] +
                    ["mnuNPC%sNamePlural" % c for c in SIDE_MISSION_COLLECTIBLES] +
                    ["mnuFormatScore", "mnuRewardGainPoints"],
}
# The menus' sound bank: the sounds their code plays (the menus' moves and the characters' and the title's lines)
MENU_SOUNDS = ["Menus\\CharacterSelection_Confirm", "Menus\\CharacterSelection_Move", "Menus\\MainMenu_Back",
               "Menus\\MainMenu_Confirm", "Menus\\MainMenu_Move", "VO\\Leo\\CharacterSelect", "VO\\TitlePressStart",
               "VO\\TitleScreen"] + ["VO\\%s\\Selected" % c for c in CHARACTERS] + [
               "VO\\%s\\GameOver" % c for c in ("Leo", "Michelangelo", "Raphael", "Donatello")]
# The world map's own bank: the side mission menu's sounds (its NPCs' lines: SideMissionMenu.FindAndPlayVO finds
# Rasputin's for the Punk Frogs, Dask's for the Neutrino kids)
SIDE_MISSION_SOUNDS = ["Menus\\SideMissionComplete"] + [
    "VO\\%s\\Sidequest%s" % (n, k) for n in ("Burne", "Irma", "Rasputin", "Vernon", "Dask") for k in ("Intro", "Complete")]
MENU_MUSIC = ["MISC_Character_Select_Loop:MISC_Character_Select_Intro", "MISC_Menu_Loop:MISC_Menu_Intro", "MISC_Continue",
              "MISC_Game_Over", "MISC_World_Map_Normal", "MISC_World_Map_Dimm_X",
              "MISC_Side_Mission_Loop:MISC_Side_Mission_Intro",
              "MISC_How_To_Play_Loop:MISC_How_To_Play_Intro"]


class BuildError(Exception):
    pass


def console(line):
    """The log on the console (sys.__stdout__: the packers' output is redirected into the log itself)"""
    sys.__stdout__.write(line + "\n")
    sys.__stdout__.flush()


class Build:
    """One run: where things are, and where its output goes (log: a function taking a line)."""

    def __init__(self, game_dir, out_dir, work_dir=None, log=console, cancel=None):
        self.game = os.path.abspath(game_dir)
        self.out = os.path.abspath(out_dir)
        self.work = os.path.abspath(work_dir or os.path.join(os.path.dirname(self.out), "TMN3DS_work"))
        self.log = log
        self.cancel = cancel or threading.Event()
        self.on_jobs = None  # (done, total): the running step's jobs (run sets it for its progress)

    def ext(self, *parts):
        return os.path.join(self.work, *parts)

    def check_cancel(self):
        if self.cancel.is_set():
            raise BuildError("cancelled")

    # ---- Running the tools: jobs (TMNTExtract commands, pack scripts), each its own process, several at once ----

    def extract_job(self, label, *args, env=None):
        """TMNTExtract <gameDir> args... (its paths absolute Windows ones: it can't write to relative ones)"""
        return {"label": label, "cmd": [find_tool("TMNTExtract")[0], self.game] + [str(x) for x in args], "env": env or {}}

    def pack_job(self, label, script, *args, env=None, cost=1):
        """One of tools/pack_*.py (cost: how long it runs, roughly: the longest start first)"""
        return {"label": label, "cmd": script_command(script, [str(x) for x in args]),
                "env": dict({"TMN_EXTRACTED": self.work}, **(env or {})), "cost": cost}

    def run_job(self, job, procs):
        """A job's process, its output into the log (each line labelled); an error message if it failed"""
        if self.cancel.is_set():
            return "cancelled"
        p = subprocess.Popen(job["cmd"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                             errors="replace", env=dict(os.environ, **job["env"]),
                             creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        procs.add(p)
        tail = []
        try:
            for line in p.stdout:
                line = line.rstrip()
                # (FNA's device lines and stack traces' frames: noise)
                if not line or line.startswith(("FNA3D", "D3D11", "   at ")):
                    continue
                tail = (tail + [line])[-3:]
                self.log("[%s] %s" % (job["label"], line))
            code = p.wait()
        finally:
            procs.discard(p)
        if self.cancel.is_set():
            return "cancelled"
        return None if code == 0 else "%s failed (exit %d): %s" % (job["label"], code, " / ".join(tail))

    def parallel(self, jobs, workers):
        """Runs the jobs, `workers` at a time (the costliest first); BuildError with what failed, after the rest"""
        jobs = sorted(jobs, key=lambda j: -j.get("cost", 1))
        procs, failed, done = set(), [], [0]
        lock = threading.Lock()

        def one(job):
            err = self.run_job(job, procs)
            with lock:
                done[0] += 1
                if err:
                    failed.append(err)
                if self.on_jobs:
                    self.on_jobs(done[0], len(jobs))

        watcher_stop = threading.Event()

        def watch_cancel():  # (Cancel: every running process stopped at once)
            while not watcher_stop.wait(0.2):
                if self.cancel.is_set():
                    for p in list(procs):
                        try:
                            p.kill()
                        except OSError:
                            pass
                    return

        threading.Thread(target=watch_cancel, daemon=True).start()
        try:
            with concurrent.futures.ThreadPoolExecutor(max(1, workers)) as pool:
                list(pool.map(one, jobs))
        finally:
            watcher_stop.set()
        self.check_cancel()
        if failed:
            raise BuildError("%d job(s) failed: %s" % (len(failed), "; ".join(failed[:3])))

    # ---- What's been exported ----

    def stage_list(self):
        return [s for s in json.load(open(self.ext("stagelist.json"), encoding="utf-8")) if s["Index"] > 0]

    def level_parts(self, n, folder="level"):
        """A stage's level export: its first room's file and its other rooms' (folder level_story: story mode's)"""
        name = "Stage_%02d" % n
        parts = [self.ext(folder, name + ".json")]
        k = 2
        while os.path.exists(self.ext(folder, "%s_part%d.json" % (name, k))):
            parts.append(self.ext(folder, "%s_part%d.json" % (name, k)))
            k += 1
        return parts

    def cutscenes(self):
        """The standalone cutscenes (name, the game's path): the story's, each stage's ending, the characters'"""
        out = [("StoryIntro", "Cutscenes\\StoryIntro"), ("PizzaParty", "Cutscenes\\PizzaParty")]
        for s in self.stage_list():
            if s["GeneralEnding"]:
                out.append((s["GeneralEnding"].split("\\")[-1], s["GeneralEnding"]))
            if s["HasCharacterSpecificEnding"]:
                n = s["Index"]
                out += [("Stage%02d_CharacterEnding_%s" % (n, c),
                         "Cutscenes\\Stage%02d\\Ending\\Stage%02d_CharacterEnding_%s" % (n, n, c)) for c in CHARACTERS]
        return out


# ---- The tools it needs ----

def bundled_dirs():
    """Where a release keeps its tools: bin/ beside the app (or this script), then tools/ in the repo"""
    base = os.path.dirname(sys.executable) if getattr(sys, "frozen", False) else TOOLS
    return [os.path.join(base, "bin"), base]


def find_tool(name):
    """(path, how it was found) of TMNTExtract, tex3ds, ffmpeg or dspadpcm; path None if missing."""
    exe = name + ".exe" if os.name == "nt" else name
    candidates = [os.path.join(d, exe) for d in bundled_dirs()] + [os.path.join(d, name, exe) for d in bundled_dirs()]
    if name == "TMNTExtract":
        candidates.append(os.path.join(TOOLS, "TMNTExtract", "bin", "Release", "net8.0", exe))
    elif name == "tex3ds":
        for root in (os.environ.get("DEVKITPRO", ""), r"C:\devkitPro", "/opt/devkitpro"):
            candidates.append(os.path.join(root, "tools", "bin", exe))
    elif name == "ffmpeg" and os.environ.get("FFMPEG"):
        candidates.insert(0, os.environ["FFMPEG"])
    elif name == "dspadpcm":
        candidates.append(os.path.join(TOOLS, "dspadpcm", exe))
    for c in candidates:
        if c and os.path.isfile(c):
            return c, c
    found = shutil.which(name)
    return (found, found) if found else (None, "not found")


def check_tools(log=print):
    """Each tool and Python module it needs: False if one's missing."""
    ok = True
    for name, why in (("TMNTExtract", "exports the game's data"), ("tex3ds", "makes the 3DS textures (devkitPro)"),
                      ("ffmpeg", "converts the sounds"), ("dspadpcm", "encodes the sounds for the 3DS")):
        path, how = find_tool(name)
        log("%-12s %s" % (name, how if path else "MISSING: " + why))
        ok &= path is not None
    for module in ("numpy", "PIL"):
        try:
            __import__(module)
            log("%-12s ok" % module)
        except ImportError:
            log("%-12s MISSING: py -m pip install %s" % (module, "Pillow" if module == "PIL" else module))
            ok = False
    return ok


def use_tools():
    """The tools where the packers look for them (FFMPEG, TEX3DS, DSPADPCM)."""
    for name, var in (("ffmpeg", "FFMPEG"), ("tex3ds", "TEX3DS"), ("dspadpcm", "DSPADPCM")):
        path, _ = find_tool(name)
        if path:
            os.environ[var] = path


def check_game(game_dir):
    """An error message if game_dir isn't a Shredder's Revenge install, else None"""
    for f in ("TMNT.exe", "ParisEngine.dll", os.path.join("Content", "StageData", "StagesData.zpbn")):
        if not os.path.exists(os.path.join(game_dir, f)):
            return "%s isn't a Shredder's Revenge install (no %s)." % (game_dir, f)
    return None


# ---- The steps ----

def step_export(b):
    # The lists the rest is planned from, then everything else at once
    b.parallel([b.extract_job("stage list", "stagelist", b.ext("stagelist.json")),
                b.extract_job("intros", "intros", b.ext("intros.json")),
                b.extract_job("sound list", "sounds", b.ext("audio", "sounds.json")),
                b.extract_job("story", "story", b.ext("story.json"), *STORY_STRINGS)], EXPORT_WORKERS)
    jobs = [b.extract_job("animations", "anims", b.ext("anims")),
            b.extract_job("stages", "stages", b.ext("stages")),
            b.extract_job("credits", "credits", b.ext("credits.json"))]
    jobs[0]["cost"], jobs[1]["cost"] = 20, 5
    for st in b.stage_list():
        n = st["Index"]
        for k in range(len(st["ScenePaths"])):
            name = "Stage_%02d%s.json" % (n, "" if k == 0 else "_part%d" % (k + 1))
            jobs.append(dict(b.extract_job(name[:-5], "level", n, b.ext("level", name), k), cost=8))
            # (story mode's: the level as a story game starts it, its own objects in, the arcade's out)
            jobs.append(dict(b.extract_job(name[:-5] + " story", "level", n, b.ext("level_story", name), k,
                                           env={"SCNSTORY": "1"}), cost=8))
    # The story mode's world map: its scene (for pack_stages) and its waypoints, paths and zones (for pack_worldmap)
    jobs.append(b.extract_job("world map", "worldmap", b.ext("worldmap")))
    # The How To Play's scene: as a level (its sequences, their enemies, the players' pools) and as a stage
    jobs.append(dict(b.extract_job("how to play", "level", "howtoplay", b.ext("level", "HowToPlay.json")), cost=8))
    jobs.append(b.extract_job("how to play stage", "sceneobjects", HOW_TO_PLAY_SCENE, b.ext("howtoplay"), "howtoplay.json"))
    jobs += [b.extract_job(f, "font", f, b.ext("fonts", f + ".json")) for f in FONTS]
    jobs += [b.extract_job(m, "menu", "Menu\\Project\\" + m, b.ext("menu", m + ".json")) for m in MENUS]
    jobs += [b.extract_job(name, "strings", b.ext("menu", name + ".json"), *ids) for name, ids in STRINGS.items()]
    jobs += [b.extract_job(name, "cutscene", path, b.ext("cutscenes", name + ".json")) for name, path in b.cutscenes()]
    # (the characters' movement and attack values: TMNTExtract's player trace, PLYVALUES, a short run each)
    trace = b.ext("player_trace")
    os.makedirs(trace, exist_ok=True)
    jobs.append(dict(b.extract_job("characters", "player", trace,
                                   env={"PLYVALUES": b.ext("characters"), "PLYSTAGES": "Stage_01"}), cost=10))
    b.parallel(jobs, EXPORT_WORKERS)
    shutil.rmtree(trace, ignore_errors=True)


def merged_level(b, n, folder="level"):
    """A stage's level, its rooms' objects, pools and cutscenes as one (the sounds it needs): the first room's file,
    or a merged copy in the work folder (folder level_story: story mode's)"""
    parts = b.level_parts(n, folder)
    if len(parts) == 1:
        return parts[0]
    merged = json.load(open(parts[0], encoding="utf-8"))
    for p in parts[1:]:
        d = json.load(open(p, encoding="utf-8"))
        merged["objects"] += d["objects"]
        merged["pools"] += d["pools"]
        merged.setdefault("cutscenes", {}).update(d.get("cutscenes") or {})
        for k, v in (d.get("characterInfo") or {}).items():
            merged.setdefault("characterInfo", {}).setdefault(k, v)
    path = b.ext(folder, "Stage_%02d_merged.json.tmp" % n)
    json.dump(merged, open(path, "w", encoding="utf-8"))
    return path


def step_pack(b):
    """The animations and the stages in shards, each stage's sounds and music, the menus: all at once"""
    jobs = []
    shards = PACK_WORKERS * 3  # (more shards than workers: the big sets even out)
    for i in range(shards):
        jobs.append(b.pack_job("anims %d/%d" % (i + 1, shards), "pack_anims.py", b.game, b.ext("anims"), b.out,
                               "--shard", "%d/%d" % (i, shards), cost=6))
    for i in range(shards):
        jobs.append(b.pack_job("stages %d/%d" % (i + 1, shards), "pack_stages.py", b.game, b.ext("stages"), b.out,
                               "--shard", "%d/%d" % (i, shards), cost=3))
    # Each stage's own bank and music (the characters' banks with the first), every encoding kept in the cache
    cache = b.ext("audio", "cache")
    scenes = os.path.join(b.ext("stages"), "2d", "Level", "Scene2d", "Stage")
    for i, st in enumerate(b.stage_list()):
        n = st["Index"]
        name = "Stage_%02d" % n
        first = sorted(f for f in os.listdir(os.path.join(scenes, name)) if f.endswith(".json"))[0]
        env = {"STAGE_JSON": os.path.join(scenes, name, first), "SOUND_CACHE": cache,
               "STORY_LEVEL_JSON": merged_level(b, n, "level_story")}
        if i > 0:
            env["SKIP_CHARACTER_BANKS"] = "1"
        if st["IsLastLevel"]:  # (the last stage ends with the story ending and the pizza party: their sounds with it)
            env["EXTRA_CUTSCENES"] = "StoryEnding,PizzaParty"
        jobs.append(b.pack_job("sounds " + name, "pack_sounds.py", b.game, b.out, merged_level(b, n), name, env=env,
                               cost=30 if i == 0 else 4))
    # The story intro's bank (and the credits' music); the menus' bank and music
    jobs.append(b.pack_job("sounds Story", "pack_story_audio.py", b.game, b.out, "Story", "StoryIntro",
                           env={"SOUND_CACHE": cache}, cost=4))
    jobs.append(b.pack_job("sounds Menu", "pack_story_audio.py", b.game, b.out, "Menu", cost=4,
                           env={"SOUND_CACHE": cache, "EXTRA_SOUNDS": ",".join(MENU_SOUNDS),
                                "EXTRA_MUSIC": ",".join(MENU_MUSIC), "NO_CREDITS": "1"}))
    # The port's wake-up voice lines (the characters' character select lines: audio.c's WAKE_BANK)
    jobs.append(b.pack_job("sounds Wake", "pack_story_audio.py", b.game, b.out, "Wake", cost=2,
                           env={"SOUND_CACHE": cache, "EXTRA_SOUNDS": ",".join("VO\\%s\\Selected" % c for c in CHARACTERS),
                                "NO_CREDITS": "1"}))
    # The opening video and its sound, and the logo screen's picture and sounds before it
    jobs.append(b.pack_job("opening video", "pack_video.py", b.game, b.out, cost=4, env={"SOUND_CACHE": cache}))
    jobs.append(b.pack_job("logos", "pack_logos.py", b.game, b.out, cost=1, env={"SOUND_CACHE": cache}))
    # The world map: its scene as a stage (stage/WorldMap.stg), its objects (worldmap.txt)
    jobs.append(b.pack_job("world map stage", "pack_stages.py", b.game, b.ext("worldmap"), b.out, "Scene2d", cost=2))
    jobs.append(b.pack_job("world map", "pack_worldmap.py", b.ext("worldmap", "worldmap.json"), b.out))
    # The How To Play's scene as a stage (stage/HowToPlay.stg: its background is its HUD's menu)
    jobs.append(b.pack_job("how to play stage", "pack_stages.py", b.game, b.ext("howtoplay"), b.out, "Scene2d"))
    # ...and its own bank (its enemies' and objects' sounds: its characters' are their banks; and those Player's code
    # plays by name in its co-op and radical mode sequences)
    jobs.append(b.pack_job("sounds HowToPlay", "pack_sounds.py", b.game, b.out, b.ext("level", "HowToPlay.json"),
                           "HowToPlay", env={"SOUND_CACHE": cache, "SKIP_CHARACTER_BANKS": "1",
                                             "EXTRA_SOUNDS": ",".join(HOW_TO_PLAY_SOUNDS)}, cost=3))
    jobs.append(b.pack_job("sounds SideMission", "pack_story_audio.py", b.game, b.out, "SideMission", cost=2,
                           env={"SOUND_CACHE": cache, "EXTRA_SOUNDS": ",".join(SIDE_MISSION_SOUNDS), "NO_CREDITS": "1"}))
    jobs += [b.pack_job("fonts", "pack_fonts.py", b.game, b.ext("fonts"), b.out, *FONTS),
             b.pack_job("menus", "pack_menu.py", b.ext("menu"), b.out, *MENU_PACKS),
             b.pack_job("buttons", "pack_buttons.py", b.game, b.out, b.ext("fonts")),
             b.pack_job("frontend", "pack_frontend.py", b.work, b.out),
             b.pack_job("cutscenes", "pack_cutscene.py", b.ext("cutscenes"), b.out, *[n for n, _ in b.cutscenes()]),
             b.pack_job("credits", "pack_credits.py", b.work, b.out)]
    try:
        b.parallel(jobs, PACK_WORKERS)
    finally:
        for d in ("level", "level_story"):
            for f in os.listdir(b.ext(d)):
                if f.endswith("_merged.json.tmp"):
                    os.remove(b.ext(d, f))


def step_levels(b):
    """The levels' own copies of shared sets (after the animations), then the levels and the rest"""
    b.parallel([b.pack_job("prop sets", "pack_prop_subsets.py", b.game, b.ext("anims"), b.out, b.ext("level")),
                b.pack_job("level sets", "pack_level_subsets.py", b.game, b.ext("anims"), b.out)], 2)
    os.makedirs(os.path.join(b.out, "level"), exist_ok=True)
    jobs = []
    for st in b.stage_list():
        parts = b.level_parts(st["Index"])
        jobs.append(b.pack_job("level %d" % st["Index"], "pack_level.py", parts[0],
                               os.path.join(b.out, "level", "Stage_%02d.lvl" % st["Index"]), *parts[1:]))
        story = b.level_parts(st["Index"], "level_story")
        jobs.append(b.pack_job("story level %d" % st["Index"], "pack_level.py", story[0],
                               os.path.join(b.out, "level", "Stage_%02d_story.lvl" % st["Index"]), *story[1:]))
    jobs.append(b.pack_job("how to play level", "pack_level.py", b.ext("level", "HowToPlay.json"),
                           os.path.join(b.out, "level", "HowToPlay.lvl")))
    jobs += [b.pack_job("attacks", "pack_attacks.py", b.ext("level", "Stage_01.json"), os.path.join(b.out, "attacks.bin")),
             b.pack_job("characters", "pack_characters.py", b.ext("characters"), b.out),
             b.pack_job("stage list", "pack_stagelist.py", b.ext("stagelist.json"), b.out)]
    b.parallel(jobs, PACK_WORKERS)


STEPS = [
    ("export", "Export the game's data", step_export),
    ("pack", "Pack the animations, stages, sounds and menus", step_pack),
    ("levels", "Pack the levels", step_levels),
]


def run(b, first=None, only=None, progress=None):
    """Runs the steps (from `first`, or just `only`); progress(index, count, title) before each."""
    keys = [k for k, _, _ in STEPS]
    for k in (first, only):
        if k and k not in keys:
            raise BuildError("no step %r (steps: %s)" % (k, ", ".join(keys)))
    err = check_game(b.game)
    if err:
        raise BuildError(err)
    use_tools()
    steps = [s for s in STEPS if (not only or s[0] == only)]
    if first:
        steps = steps[keys.index(first):]
    os.makedirs(b.out, exist_ok=True)
    # (TMNTExtract writes into folders that are there)
    for d in ("audio", "level", "level_story", "worldmap", "howtoplay", "menu", "fonts", "cutscenes", "characters"):
        os.makedirs(b.ext(d), exist_ok=True)
    started = time.time()
    b.log("(%d jobs at once exporting, %d packing)" % (EXPORT_WORKERS, PACK_WORKERS))
    for i, (key, title, fn) in enumerate(steps):
        if progress:
            progress(i, len(steps), title)
            # (within the step: its jobs done)
            b.on_jobs = lambda done, total, i=i, title=title: progress(i + done / max(total, 1), len(steps),
                                                                        "%s (%d/%d)" % (title, done, total))
        b.log("==== %s" % title)
        t = time.time()
        fn(b)
        b.log("==== %s: %.0f s" % (title, time.time() - t))
    b.log("==== All done in %d min %02d s" % divmod(int(time.time() - started), 60))
    if progress:
        progress(len(steps), len(steps), "Done")


def main(argv=None):
    """The command line (argv: its arguments; --log FILE: the log to a file, as the Data Builder's --build has it)"""
    args = list(sys.argv[1:] if argv is None else argv)
    opts = {}
    for flag in ("--work", "--from", "--only", "--log"):
        if flag in args:
            i = args.index(flag)
            opts[flag] = args[i + 1]
            del args[i:i + 2]
    log = console
    if opts.get("--log"):
        f = open(opts["--log"], "w", encoding="utf-8")

        def log(line):
            f.write(line + "\n")
            f.flush()
    if "--list" in args:
        for k, title, _ in STEPS:
            log("%-12s %s" % (k, title))
        return 0
    if len(args) != 2:
        log(__doc__)
        return 2
    if not check_tools(log):
        log("Some tools are missing (above).")
        return 1
    b = Build(args[0], args[1], opts.get("--work"), log=log)
    try:
        run(b, opts.get("--from"), opts.get("--only"))
    except BuildError as e:
        log("Failed: %s" % e)
        return 1
    log("Done: copy %s's contents to the SD card's /3ds/TMN3DS/." % b.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
