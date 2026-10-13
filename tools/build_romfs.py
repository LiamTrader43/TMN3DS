"""Build TMN3DS's game data from the player's own copy of Teenage Mutant Ninja Turtles: Shredder's Revenge (the Steam
PC version): every step from the game's install to the folder the 3DS reads (sdmc:/3ds/TMN3DS/), in order. First
TMNTExtract exports what the port needs from the game (into a work folder), then the tools/pack_*.py scripts pack it
for the 3DS.

Usage:
    py tools/build_romfs.py <gameDir> <outDir> [--work <dir>] [--from <step>] [--only <step>] [--list] [--log <file>]

outDir gets the data (copy its contents to the SD card's /3ds/TMN3DS/). The work folder (default: <outDir>/../
TMN3DS_work) keeps the exported data between runs; --from / --only restart at or run a single step (--list shows them).

Needs: TMNTExtract (tools/TMNTExtract, built: dotnet build -c Release), Python 3 with numpy and Pillow, tex3ds
(devkitPro), ffmpeg (FFMPEG, or on PATH) and tools/dspadpcm/dspadpcm.exe. tools/extractor_gui.py runs this with a
window.
"""
import contextlib
import glob
import io
import json
import os
import runpy
import shutil
import subprocess
import sys
import threading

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

# What the port reads of the game's, by TMNTExtract's names
FONTS = ["AverageJoe", "BigAppleEmboss", "BigAppleOutline", "HamatoYoshiOutline", "NutshellNewsEmboss",
         "NutshellNewsOutline"]
MENUS = ["MainMenu", "CharacterSelect", "GameOver", "HUD", "CompletionHUD", "TitleCard", "GrabReaction",
         "SavingHUD", "SpecialAttackReminder", "Popup", "Credits"]
# tools/pack_menu.py's arguments: each menu, only the top-level controls the port shows (Out=Name: a part on its own)
MENU_PACKS = ["MainMenu:Background,Header,DifficultyGroup,Portrait,TitleScreen", "CharacterSelect",
              "GameOver:MainMenuBackground,Shredder,Header,ContinueGroup,GameOverGroup", "HUD:Panel0,BossName1,BossName2",
              "Pause=HUD:PauseMenu", "Popup", "CompletionHUD",
              "TitleCard:" + ",".join("Stage_%02d" % n for n in range(1, 17)) + ",Header", "GrabReaction",
              "SpecialAttackReminder"]
CHARACTERS = ["Leo", "Michelangelo", "Raphael", "Donatello", "April", "Splinter", "Casey", "Usagi", "Karai", "Mondo",
              "Mona"]
MOVES = ["Walk", "Run", "Jump", "SuperJump", "Backflip", "Roundoff", "Attack", "ComboAttack", "BackKick", "Grab",
         "ShoulderThrow", "FlingToss", "FlingSlam", "HeavySwing", "RisingKick", "DiveKick", "ShoulderBash",
         "SomersaultSlice", "FlyingKick", "SlidingKick", "EscapeRoll", "WakeupRoll", "SpecialAttack", "SuperDiveKick",
         "SuperFlyingKick", "Taunt", "RadicalMode", "CheerUp", "Reanimate", "SandwichAttack", "TubularSpin",
         "HomerunSwing"]
# The game's strings (LocIDs) the port shows, by the file TMNTExtract writes them to
STRINGS = {
    "FrontendStrings": ["chr" + c for c in CHARACTERS] + [
        "mnuPressAnyButton", "mnuTitleLegal", "mnuSelectCharacter", "mnuPressToJoin", "mnuEasy", "mnuNormal", "mnuHard",
        "mnuContinueTitle", "mnuGameOver", "mnuContinueContinue", "mnuContinueAbandon", "mnuContinueRemainingContinues"],
    "PauseStrings": [
        "mnuPaused", "mnuResume", "mnuOptions", "mnuMoveList", "mnuReturnToMainMenu", "mnuReturnToMainMenuWarning",
        "pauseTime", "mnuFilterDifficulty", "optnMasterVolume", "mnuMusicVolume", "mnuSoundVolume", "mnuVoiceOverVolume",
        "optnShakingEffects", "mnuOn", "mnuOff", "mnuMoveTeamAttackDetail", "mnuConfirm", "mnuBack"] + [
        "mnuMove" + m + k for m in MOVES for k in ("Name", "Details", "ExtraInfo")],
    "GameStrings": ["txtManholeMessage" + c for c in CHARACTERS],
}
# The menus' sound bank: the sounds their code plays (the menus' moves and the characters' and the title's lines)
MENU_SOUNDS = ["Menus\\CharacterSelection_Confirm", "Menus\\CharacterSelection_Move", "Menus\\MainMenu_Back",
               "Menus\\MainMenu_Confirm", "Menus\\MainMenu_Move", "VO\\Leo\\CharacterSelect", "VO\\TitlePressStart",
               "VO\\TitleScreen"] + ["VO\\%s\\Selected" % c for c in CHARACTERS] + [
               "VO\\%s\\GameOver" % c for c in ("Leo", "Michelangelo", "Raphael", "Donatello")]
MENU_MUSIC = ["MISC_Character_Select_Loop:MISC_Character_Select_Intro", "MISC_Menu_Loop:MISC_Menu_Intro", "MISC_Continue",
              "MISC_Game_Over"]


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

    def ext(self, *parts):
        return os.path.join(self.work, *parts)

    def check_cancel(self):
        if self.cancel.is_set():
            raise BuildError("cancelled")

    # ---- Running the tools ----

    def run_exe(self, args, env=None):
        """An external program, its output to the log line by line."""
        self.check_cancel()
        p = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(os.environ, **(env or {})),
                             text=True, encoding="utf-8", errors="replace",
                             creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        tail = []
        for line in p.stdout:
            line = line.rstrip()
            # (FNA's device lines and stack traces' frames: noise)
            if not line or line.startswith(("FNA3D", "D3D11", "   at ")):
                continue
            tail = (tail + [line])[-20:]
            self.log(line)
            if self.cancel.is_set():
                p.kill()
        if p.wait() != 0:
            raise BuildError("%s failed (exit %d): %s" % (os.path.basename(args[0]), p.returncode, " / ".join(tail[-3:])))
        self.check_cancel()

    def extract(self, *args, env=None):
        """TMNTExtract <gameDir> args... (its paths absolute Windows ones: it can't write to relative ones)"""
        self.run_exe([find_tool("TMNTExtract")[0], self.game] + list(args), env)

    def pack(self, script, *args, env=None):
        """One of tools/pack_*.py, run here (its sys.argv, environment and output redirected)."""
        self.check_cancel()
        # (the tools' modules imported afresh: they read the environment as they load)
        for name, m in list(sys.modules.items()):
            if os.path.dirname(os.path.abspath(getattr(m, "__file__", None) or "")) == TOOLS and name != __name__:
                del sys.modules[name]
        argv, environ = sys.argv, dict(os.environ)
        os.environ.update({"TMN_EXTRACTED": self.work, **(env or {})})
        sys.argv = [os.path.join(TOOLS, script)] + [str(a) for a in args]
        out = LineWriter(self.log)
        try:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
                runpy.run_path(sys.argv[0], run_name="__main__")
        except SystemExit as e:
            if e.code not in (None, 0):
                raise BuildError("%s failed: %s" % (script, e.code))
        finally:
            out.flush()
            sys.argv = argv
            os.environ.clear()
            os.environ.update(environ)
        self.check_cancel()

    # ---- What's been exported ----

    def stage_list(self):
        return [s for s in json.load(open(self.ext("stagelist.json"), encoding="utf-8")) if s["Index"] > 0]

    def level_parts(self, n):
        name = "Stage_%02d" % n
        parts = [self.ext("level", name + ".json")]
        k = 2
        while os.path.exists(self.ext("level", "%s_part%d.json" % (name, k))):
            parts.append(self.ext("level", "%s_part%d.json" % (name, k)))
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


class LineWriter(io.TextIOBase):
    """A text stream sending each line it gets to `log`."""

    def __init__(self, log):
        self.log, self.buf = log, ""

    def write(self, s):
        self.buf += s
        while "\n" in self.buf:
            line, self.buf = self.buf.split("\n", 1)
            if line.strip():
                self.log(line.rstrip())
        return len(s)

    def flush(self):
        if self.buf.strip():
            self.log(self.buf.rstrip())
        self.buf = ""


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

def step_export_lists(b):
    b.extract("stagelist", b.ext("stagelist.json"))
    b.extract("intros", b.ext("intros.json"))
    b.extract("sounds", b.ext("audio", "sounds.json"))


def step_export_anims(b):
    b.extract("anims", b.ext("anims"))


def step_export_stages(b):
    b.extract("stages", b.ext("stages"))


def step_export_levels(b):
    os.makedirs(b.ext("level"), exist_ok=True)
    for s in b.stage_list():
        n = s["Index"]
        for k in range(len(s["ScenePaths"])):
            name = "Stage_%02d%s.json" % (n, "" if k == 0 else "_part%d" % (k + 1))
            b.log("level %d, scene %d -> %s" % (n, k + 1, name))
            b.extract("level", str(n), b.ext("level", name), str(k))


def step_export_menus(b):
    os.makedirs(b.ext("menu"), exist_ok=True)
    os.makedirs(b.ext("fonts"), exist_ok=True)
    for f in FONTS:
        b.extract("font", f, b.ext("fonts", f + ".json"))
    for m in MENUS:
        b.extract("menu", "Menu\\Project\\" + m, b.ext("menu", m + ".json"))
    for name, ids in STRINGS.items():
        b.extract("strings", b.ext("menu", name + ".json"), *ids)


def step_export_cutscenes(b):
    os.makedirs(b.ext("cutscenes"), exist_ok=True)
    for name, path in b.cutscenes():
        b.extract("cutscene", path, b.ext("cutscenes", name + ".json"))
    b.extract("credits", b.ext("credits.json"))


def step_export_characters(b):
    # (the characters' movement and attack values: TMNTExtract's player trace, PLYVALUES, a short run each)
    os.makedirs(b.ext("characters"), exist_ok=True)
    trace = b.ext("player_trace")
    os.makedirs(trace, exist_ok=True)
    b.extract("player", trace, env={"PLYVALUES": b.ext("characters"), "PLYSTAGES": "Stage_01"})
    shutil.rmtree(trace, ignore_errors=True)


def step_pack_anims(b):
    b.pack("pack_anims.py", b.game, b.ext("anims"), b.out)
    b.pack("pack_prop_subsets.py", b.game, b.ext("anims"), b.out, b.ext("level"))


def step_pack_stages(b):
    b.pack("pack_stages.py", b.game, b.ext("stages"), b.out)


def step_pack_levels(b):
    os.makedirs(os.path.join(b.out, "level"), exist_ok=True)
    for s in b.stage_list():
        parts = b.level_parts(s["Index"])
        b.pack("pack_level.py", parts[0], os.path.join(b.out, "level", "Stage_%02d.lvl" % s["Index"]), *parts[1:])
    b.pack("pack_attacks.py", b.ext("level", "Stage_01.json"), os.path.join(b.out, "attacks.bin"))
    b.pack("pack_characters.py", b.ext("characters"), b.out)
    b.pack("pack_stagelist.py", b.ext("stagelist.json"), b.out)


def step_pack_menus(b):
    b.pack("pack_fonts.py", b.game, b.ext("fonts"), b.out, *FONTS)
    b.pack("pack_menu.py", b.ext("menu"), b.out, *MENU_PACKS)
    b.pack("pack_buttons.py", b.game, b.out, b.ext("fonts"))
    b.pack("pack_frontend.py", b.work, b.out)
    b.pack("pack_cutscene.py", b.ext("cutscenes"), b.out, *[n for n, _ in b.cutscenes()])
    b.pack("pack_credits.py", b.work, b.out)


def step_pack_audio(b):
    # Each stage's own bank and music (its rooms' levels as one), the characters' banks with them
    scenes = os.path.join(b.ext("stages"), "2d", "Level", "Scene2d", "Stage")
    for s in b.stage_list():
        n = s["Index"]
        name = "Stage_%02d" % n
        parts = b.level_parts(n)
        level = parts[0]
        if len(parts) > 1:  # (the rooms' objects, pools and cutscenes together)
            merged = json.load(open(parts[0], encoding="utf-8"))
            for p in parts[1:]:
                d = json.load(open(p, encoding="utf-8"))
                merged["objects"] += d["objects"]
                merged["pools"] += d["pools"]
                merged.setdefault("cutscenes", {}).update(d.get("cutscenes") or {})
                for k, v in (d.get("characterInfo") or {}).items():
                    merged.setdefault("characterInfo", {}).setdefault(k, v)
            level = b.ext("level", name + "_merged.json.tmp")
            json.dump(merged, open(level, "w", encoding="utf-8"))
        first = sorted(f for f in os.listdir(os.path.join(scenes, name)) if f.endswith(".json"))[0]
        env = {"STAGE_JSON": os.path.join(scenes, name, first)}
        if s["IsLastLevel"]:  # (the last stage ends with the story ending and the pizza party: their sounds with it)
            env["EXTRA_CUTSCENES"] = "StoryEnding,PizzaParty"
        b.log("== %s" % name)
        b.pack("pack_sounds.py", b.game, b.out, level, name, env=env)
        if level != parts[0]:
            os.remove(level)
    # The story intro's bank (and the credits' music); the menus' bank and music
    b.pack("pack_story_audio.py", b.game, b.out, "Story", "StoryIntro")
    b.pack("pack_story_audio.py", b.game, b.out, "Menu",
           env={"EXTRA_SOUNDS": ",".join(MENU_SOUNDS), "EXTRA_MUSIC": ",".join(MENU_MUSIC), "NO_CREDITS": "1"})


STEPS = [
    ("lists", "Export the stage list, intros and sound list", step_export_lists),
    ("anims", "Export the animations", step_export_anims),
    ("stages", "Export the stages", step_export_stages),
    ("levels", "Export the levels", step_export_levels),
    ("menus", "Export the menus, fonts and text", step_export_menus),
    ("cutscenes", "Export the cutscenes and credits", step_export_cutscenes),
    ("characters", "Export the characters' values", step_export_characters),
    ("pack-anims", "Pack the animations", step_pack_anims),
    ("pack-stages", "Pack the stages", step_pack_stages),
    ("pack-levels", "Pack the levels and characters", step_pack_levels),
    ("pack-menus", "Pack the menus, fonts, cutscenes and credits", step_pack_menus),
    ("pack-audio", "Pack the sounds and music", step_pack_audio),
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
    for d in ("audio", "level", "menu", "fonts", "cutscenes", "characters"):
        os.makedirs(b.ext(d), exist_ok=True)
    for i, (key, title, fn) in enumerate(steps):
        if progress:
            progress(i, len(steps), title)
        b.log("==== %s" % title)
        fn(b)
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
