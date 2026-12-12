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
(devkitPro), ffmpeg (FFMPEG, or on PATH) and tools/dspadpcm/dspadpcm.exe. The Data Builder (tools/databuilder, through
tools/builder_cli.py) runs this with a window.
"""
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



GB = 1073741824

if os.name == "nt":
    import ctypes
    from ctypes import wintypes

    class _MemoryStatus(ctypes.Structure):
        _fields_ = [("length", ctypes.c_uint32), ("load", ctypes.c_uint32), ("total", ctypes.c_uint64),
                    ("avail", ctypes.c_uint64), ("pageTotal", ctypes.c_uint64), ("pageAvail", ctypes.c_uint64),
                    ("virtTotal", ctypes.c_uint64), ("virtAvail", ctypes.c_uint64), ("extAvail", ctypes.c_uint64)]

    class _ProcessMemory(ctypes.Structure):
        _fields_ = [("cb", wintypes.DWORD), ("pageFaults", wintypes.DWORD), ("peakWorkingSet", ctypes.c_size_t),
                    ("workingSet", ctypes.c_size_t), ("quotaPeakPaged", ctypes.c_size_t),
                    ("quotaPaged", ctypes.c_size_t), ("quotaPeakNonPaged", ctypes.c_size_t),
                    ("quotaNonPaged", ctypes.c_size_t), ("pagefile", ctypes.c_size_t),
                    ("peakPagefile", ctypes.c_size_t)]

    _GetProcessMemoryInfo = ctypes.windll.kernel32.K32GetProcessMemoryInfo
    _GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD]


def memory_status_gb():
    """The PC's memory and what's free of it, GB (Windows; elsewhere a guess)"""
    if os.name == "nt":
        st = _MemoryStatus()
        st.length = ctypes.sizeof(st)
        if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(st)):
            return st.total / GB, st.avail / GB
    return 16.0, 8.0


def memory_available_gb():
    """The memory free for the jobs, GB"""
    return memory_status_gb()[1]


def memory_spare_gb():
    """The memory a build leaves for the rest of the PC, GB: MEMORY_SPARE_SHARE of it, MEMORY_SPARE_MIN_GB at least"""
    return max(MEMORY_SPARE_MIN_GB, memory_status_gb()[0] * MEMORY_SPARE_SHARE)


def process_memory_gb(p):
    """The memory a job's process (a Popen) takes now, GB: its working set (0 when it can't tell)"""
    if os.name == "nt" and p is not None:
        m = _ProcessMemory()
        m.cb = ctypes.sizeof(m)
        try:
            if _GetProcessMemoryInfo(int(p._handle), ctypes.byref(m), m.cb):
                return m.workingSet / GB
        except (AttributeError, OSError, ValueError):  # (the process gone: its handle closed)
            pass
    return 0.0


# How many jobs at once: up to these, as long as the memory they take (each job's "mem": about the most it was seen to
# take, in GB) fits, with the spare left for the rest of the PC (memory_spare_gb), both in what was free as the step
# started and in what's free as the job would start; one at least.
# (TMNTExtract's jobs that set up a scene or a menu take 1.3-2.3 GB, its others little; a packer 0.1-1 GB.)
# (1.0.1 left 0.75 GB: a 16 GB PC with lots free ran 6 scene exports at once, used every bit and froze for a minute
# while Windows swapped to disk.)
CORES = os.cpu_count() or 4
EXPORT_WORKERS = max(2, min(CORES // 2, 12))
PACK_WORKERS = max(2, min(CORES, 20))
MEMORY_SPARE_SHARE = 0.15
MEMORY_SPARE_MIN_GB = 2.5
# (the jobs' processes below normal priority: the PC stays usable while the build has every core busy; the programs
# they start, tex3ds, ffmpeg and the rest, get the same)
JOB_PRIORITY = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)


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
         "HowToPlayFG", "TurtleLair", "CharacterUnlocked", "CrystalCollection", "DimensionSkip", "SurvivalResults",
         "MultiplayerDash"]
# Survival's dimensions (SurvivalDimensionList's names: their title cards, their names' strings)
SURVIVAL_DIMENSION_NAMES = ["Usagi", "Comics", "Future", "Gaming", "Aftermath", "Paradox"]
# tools/pack_menu.py's arguments: each menu, only the top-level controls the port shows (Out=Name: a part on its own)
MENU_PACKS = ["MainMenu:Background,Header,MainMenuGroup,DifficultyGroup,OptionsGroup,StartGameGroup,ResetGameGroup,SurvivalGroup,Portrait,TitleScreen,VersionNumber", "CharacterSelect",
              "GameOver:MainMenuBackground,Shredder,Header,ContinueGroup,GameOverGroup",
              "HUD:Panel0,BossName1,BossName2,BalloonMiniGameTitle,ChallengeUpdateGroup,PowerLevelUpStripe,SurvivalGroup,SurvivalPerkStripe,SurvivalPortalCollapseGroup",
              "Pause=HUD:PauseMenu", "Popup", "CompletionHUD",
              "TitleCard:" + ",".join("Stage_%02d" % n for n in range(1, 17)) + ",Header," +
              ",".join("SurvivalDimension" + d for d in SURVIVAL_DIMENSION_NAMES), "GrabReaction",
              "SpecialAttackReminder", "WorldMap:Overlay,AcceptGroup", "SideMission", "HowToPlayBG", "HowToPlayFG",
              "TurtleLair", "CharacterUnlocked", "CrystalCollection", "DimensionSkip", "SurvivalResults",
              "MultiplayerDash"]
CHARACTERS = ["Leo", "Michelangelo", "Raphael", "Donatello", "April", "Splinter", "Casey", "Usagi", "Karai", "Mondo",
              "Mona"]
# The DLCs' characters (CharacterInfo.DLCRequirement). Their files come with the game on Steam, owned or not (the game
# asks Steam); an install without them (an older version of the game) gets a build without them.
DLC_CHARACTERS = {"Dimension Shellshock": ["Usagi", "Karai"], "Radical Reptiles": ["Mondo", "Mona"]}
MOVES = ["Walk", "Run", "Jump", "SuperJump", "Backflip", "Roundoff", "Attack", "ComboAttack", "BackKick", "Grab",
         "ShoulderThrow", "FlingToss", "FlingSlam", "HeavySwing", "RisingKick", "DiveKick", "ShoulderBash",
         "SomersaultSlice", "FlyingKick", "SlidingKick", "EscapeRoll", "WakeupRoll", "SpecialAttack", "SuperDiveKick",
         "SuperFlyingKick", "Taunt", "RadicalMode", "CheerUp", "Reanimate", "SandwichAttack", "TubularSpin",
         "HomerunSwing"]
# Survival: its dimensions (SurvivalDimensionList's, TMNTExtract survivaldata: each one's packed scene a level of its
# own, Survival_<Name>.lvl, and a stage, stage/Survival/Dimension_<name>_BasePacked.stg), its perks
# (Player.StatusEffectTypes from Vampire) and arena modifiers (SurvivalInfo.ArenaModifier) for their strings, the sounds
# its code plays by name, its cutscenes
SURVIVAL_PERKS = ["Vampire", "Brute", "AllIn", "Trickster", "UltraRad", "Chef", "Rush", "Healthier"]
SURVIVAL_MODIFIERS = ["FasterEnemies", "ExplodingEnemies", "LowGravity", "BouncingEnemies", "MissileAttacks", "StrongWinds"]
SURVIVAL_SOUNDS = ["StageModifier_LowGravity", "CrystalShardAdd", "Object_NinpoPizza", "Object_PowerPizza", "Object_Pizza",
                   "StrongWind", "Object_PartyPizza", "CrystalShard_PortalSpawn", "CrystalShard_Complete", "CrystalSpiral",
                   "SurvivalGameOver", "SurvivalGameOver_EnergyBall", "Player_SurvivalPerkSound", "VO\\GoMessage",
                   "StageModifierAlert"]  # (the HUD's ModifierSurvival "Modifierwarning" animation plays it)
SURVIVAL_CUTSCENES = ["SurvivalStoryIntro", "SurvivalStoryEnding", "SurvivalGameOverEnding"]
# Survival is the Dimension Shellshock DLC's (MainMenu: DLCManager.IsUnlocked(0)). Its depot (2348930), downloaded only
# when the DLC is owned, has the dimensions' scenes, tilesets and backgrounds and survival's music; the rest (its data,
# menus, enemies, cutscenes) comes with the game. An install without the depot gets a build without survival: its
# levels, stages, banks, cutscenes, menus and menu music left out (the 3DS main menu then has no Survival).
SURVIVAL_DLC = "Dimension Shellshock"
SURVIVAL_MENUS = ["CrystalCollection", "DimensionSkip", "SurvivalResults"]
SURVIVAL_MENU_MUSIC = ["Survival_Result:Survival_Result_Intro",
                       "Survival_CrystalCollection:Survival_CrystalCollection_Intro"]
# The How To Play's scene (GameSettings.GameContextHowToPlay)
HOW_TO_PLAY_SCENE = "2d\\Level\\Scene2d\\HowToPlay"
# Story mode's side missions: their NPCs (WorldMapSideMissionWaypoint.NPCName) and the collectibles they ask for
SIDE_MISSION_NPCS = ["Burne", "Irma", "PunkFrog", "Vernon", "NeutrinoKid"]
SIDE_MISSION_COLLECTIBLES = ["Headline", "SecretDiary", "DisgustingBug", "VHSTape", "CrystalShard"]
# ...and the cameos the stages hide (CameoPickup.CameoType: the Turtle Lair's library shows them)
CAMEOS = ["Burne", "Irma", "Attila", "Genghis", "Napoleon", "Vernon", "Rasputin", "Dask", "Kala", "Zak"]
# The achievements (AchievementData.ACHIEVEMENTS, in its order: the Turtle Lair's dojo lists them)
ACHIEVEMENTS = ["SpecialReport", "PipedPieper", "Buffoons", "EmpireStrikes", "WhosGoingTo", "CompleteSeason",
                "CompleteCast", "ClassicCouch", "LikeTheOldDays", "MasterOfOne", "MostFearsome", "Teamwork",
                "KindBrother", "SharingIsCaring", "BiggestFan", "Multitasker", "BewareLawbreakers", "Elephant",
                "Ineffective", "ButtonMasher", "AB", "Mode7", "Cowabunga", "ComeOn", "WhoNeedsADock", "PizzaTime",
                "AntiqueStore", "NoNeedMutagen", "GettingAlong", "ReturnSender"]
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
        "mnuArcadeMode", "mnuExit", "mnuArcadeTutorialTitle", "mnuArcadeTutorial",
        # (co-op's: MultiplayerDash's and the character select's, NetworkManager's popups)
        "mnuNetStateOffline", "mnuNetStateOnline", "mnuNetStateJoining", "mnuNetStateCreatingGame",
        "mnuOnlineModeCreateLobby", "mnuOnlineModeJoinFriends", "mnuFindPlayers", "mnuNoGamesFound", "mnuDisconnect",
        "mnuNetworkKick", "mnuNetworkKickWarning", "mnuNetworkKickedFromGame", "mnuNetworkDisconnected",
        "mnuNetworkGameFull", "mnuTipDisabledCreateGame", "mnuWaitingForPlayers"],
    "PauseStrings": [
        "mnuPaused", "mnuResume", "mnuOptions", "mnuMoveList", "mnuReturnToMainMenu", "mnuReturnToMainMenuWarning",
        "pauseTime", "mnuFilterDifficulty", "optnMasterVolume", "mnuMusicVolume", "mnuSoundVolume", "mnuVoiceOverVolume",
        "optnShakingEffects", "mnuOn", "mnuOff", "mnuMoveTeamAttackDetail", "mnuConfirm", "mnuBack",
        # (the options' other items: Options.SetupOptions' that aren't the PC's own)
        "optnTrackSelection", "optnTrackOriginal", "optnTrackRemix", "optnGrabEscapeType", "optnMashButton",
        "optnHoldButton", "optnForcePalette", "mnuSprintOnAnalogFlick", "mnuAutoBackAttack", "mnuResetToDefaults",
        "mnuConfirmResetToDefaults"] + [
        "mnuMove" + m + k for m in MOVES for k in ("Name", "Details", "ExtraInfo")],
    # (and the level complete screen's awards: CompletionHUD's mnuCompletionScreen{AwardType}Title / Desc)
    "GameStrings": ["txtManholeMessage" + c for c in CHARACTERS] + [
        "mnuCompletionScreen%s%s" % (a, k) for a in (
            "MostEnemiesDefeated", "FinalHitOnBoss", "MostTimeInAir", "MostTimeSprinting", "MostTimeDodging",
            "MostEnemiesThrown", "MostDamageTaken", "MostPickupsCollected", "MostTimeSpentMeditating",
            "MostPacifistTeammate", "MostObjectsBroken") for k in ("Title", "Desc")],
    # The How To Play's: its HUD's texts and notes, its hold to skip, each sequence's controls
    "HowToPlayStrings": ["mnuHowToPlay", "mnuHowToProgress", "mnuHowToConsumesNinjaPower", "mnuHowToReplenishesNinjaPower",
                         "mnuHowToCostsHealthPoints", "mnuHowToReceivesHealthPoints", "mnuHowToRequiresNinjaPower",
                         "mnuHowToUnlockedAtPowerLevel", "mnuHowToBreaksEnemyGuard", "mnuHoldToSkip"] +
                        ["mnuHowToControlsSequence%d" % n for n in range(1, 22)],
    # Story mode's menus: the main menu's, the pause menu's and the game over's
    "StoryStrings": ["mnuStoryMode", "mnuAchievements", "mnuContinue", "mnuNewGame", "mnuStartGame", "mnuReturnToMap",
                     "mnuGameOverRetry",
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
    # The Turtle Lair's: the library's collectibles and cameos, "found in"; the dojo's achievements (its rooms' titles
    # and labels come with the menu)
    # Survival's: the main menu's, the pause menu's, the HUD's (the perks, the modifiers, the dimensions' names), the
    # crystal collection's, the dimension skip's, the results' and their unlock banners'
    "SurvivalStrings": ["mnuSurvivalMode", "mnuStartGame", "mnuCrystalCollection", "mnuSurvivalQuitRun",
                        "mnuSurvivalQuitRunWarning", "mnuRewardUnlocked", "mnuRewardLocked", "mnuMaxShort", "mnuTryAgain",
                        "mnuCongratulations", "mnuContinueAbandon", "mnuLevelUp", "mnuSetReward", "mnuUnlockPalette",
                        "mnuDimensionSkip", "mnuDimensionSkipDesc", "mnuCrystals", "mnuPowerLevelUpHPreward",
                        "mnuPowerLevelUpNinjaPowerreward",
                        "mnuPowerLevelUpLifereward", "mnuSurvivalPowerLevelExtraHP", "mnuSurvivalPowerLevelExtraNP",
                        "mnuSurvivalPowerLevelExtraNPRadical", "mnuSurvivalPowerLevelExtraLife", "mnuPalette",
                        "mnuPerkReward", "mnuSurvivalLoadingTravel", "mnuSurvivalDimension", "mnuSurvivalTitle",
                        "mnuSurvivalTutorial", "mnuLeave"] +
                       ["mnuPerk%s%s" % (k, d) for k in SURVIVAL_PERKS for d in ("", "Desc")] +
                       ["mnu" + m for m in SURVIVAL_MODIFIERS] +
                       ["mnuDimension" + d for d in SURVIVAL_DIMENSION_NAMES],
    "TurtleLairStrings": ["mnuFoundIn", "mnuFoundInPlural"] +
                         ["mnuNPC%s%s" % (c, k) for c in SIDE_MISSION_COLLECTIBLES for k in ("NameSingular", "Desc")] +
                         ["mnuNPC%s%s" % (c, k) for c in CAMEOS for k in ("Name", "Desc")] +
                         ["achv%s%s" % (k, a) for a in ACHIEVEMENTS for k in ("Title", "Desc")],
}
# The menus' sound bank: the sounds their code plays (the menus' moves and the characters' and the title's lines; the
# character unlock's)
MENU_SOUNDS = ["Menus\\SideMissionComplete", "Menus\\CharacterSelection_Confirm", "Menus\\CharacterSelection_Move", "Menus\\MainMenu_Back",
               "Menus\\MainMenu_Confirm", "Menus\\MainMenu_Move", "VO\\Leo\\CharacterSelect", "VO\\TitlePressStart",
               "VO\\TitleScreen"] + ["VO\\%s\\Selected" % c for c in CHARACTERS] + [
               "VO\\%s\\GameOver" % c for c in ("Leo", "Michelangelo", "Raphael", "Donatello")] + ["VO\\LevelComplete"] + [
               # (the menus' animations' own sounds: the heroes' Idlewait in the character select and the crystal
               # collection, the survival results' level up sparkle (FX\Revive's) and Mona's level complete pose)
               "Leo_Idlewait", "Mike_Idlewait", "Raphael_Idlewait_01", "Raphael_Idlewait_02", "Donnie_Idlewait_01",
               "Donnie_Idlewait_02", "Donnie_Idlewait_03", "Mona_IdleWait", "Mondo_IdleWait_01", "Mondo_IdleWait_02",
               "Player_Revive", "Mona_LvlCompleted"]
# The world map's own bank: the side mission menu's sounds (its NPCs' lines: SideMissionMenu.FindAndPlayVO finds
# Rasputin's for the Punk Frogs, Dask's for the Neutrino kids); the map's path dots' and the van's teleport
SIDE_MISSION_SOUNDS = ["Menus\\SideMissionComplete", "Object_TurtleToken_01", "Object_TurtleToken_02", "VanTeleport"] + [
    "VO\\%s\\Sidequest%s" % (n, k) for n in ("Burne", "Irma", "Rasputin", "Vernon", "Dask") for k in ("Intro", "Complete")]
MENU_MUSIC = ["MISC_Character_Select_Loop:MISC_Character_Select_Intro", "MISC_Menu_Loop:MISC_Menu_Intro", "MISC_Continue",
              "MISC_Game_Over", "MISC_World_Map_Normal", "MISC_World_Map_Dimm_X",
              "MISC_Side_Mission_Loop:MISC_Side_Mission_Intro",
              "MISC_How_To_Play_Loop:MISC_How_To_Play_Intro", "MISC_Turtle_Lair_Loop:MISC_Turtle_Lair_Intro"
              ] + SURVIVAL_MENU_MUSIC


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
        self._characters = None
        self._survival = None

    def ext(self, *parts):
        return os.path.join(self.work, *parts)

    def check_cancel(self):
        if self.cancel.is_set():
            raise BuildError("cancelled")

    # ---- Running the tools: jobs (TMNTExtract commands, pack scripts), each its own process, several at once ----

    def extract_job(self, label, *args, env=None, mem=1.4):
        """TMNTExtract <gameDir> args... (its paths absolute Windows ones: it can't write to relative ones; the characters
        left out, TMN_SKIP_CHARACTERS, left out of the game's character list too; muted: some stages' level exports
        play sounds as their objects start, so SDL's dummy audio driver takes the game's sound instead of the PC's
        speakers; mem: the memory it takes, GB)"""
        skipped = [c for c in CHARACTERS if c not in self.characters()]
        env = dict({"SDL_AUDIODRIVER": "dummy"}, **({"TMN_SKIP_CHARACTERS": ",".join(skipped)} if skipped else {}),
                   **(env or {}))
        return {"label": label, "cmd": [find_tool("TMNTExtract")[0], self.game] + [str(x) for x in args], "env": env,
                "mem": mem}

    def pack_job(self, label, script, *args, env=None, cost=1, mem=0.3):
        """One of tools/pack_*.py (cost: how long it runs, roughly: the longest start first; mem: the memory it takes,
        GB; numpy's math on one thread: with one for each core it sets aside over half a GB of memory as it starts, and
        the packers don't need them)"""
        return {"label": label, "cmd": script_command(script, [str(x) for x in args]),
                "env": dict({"TMN_EXTRACTED": self.work, "OPENBLAS_NUM_THREADS": "1"}, **(env or {})), "cost": cost,
                "mem": mem}

    def run_job(self, job, procs):
        """A job's process, its output into the log (each line labelled); an error message if it failed"""
        if self.cancel.is_set():
            return "cancelled"
        p = subprocess.Popen(job["cmd"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                             errors="replace", env=dict(os.environ, **job["env"]),
                             creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0) | JOB_PRIORITY)
        procs.add(p)
        job["proc"] = p  # (parallel looks at what it takes)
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
        """Runs the jobs, up to `workers` at a time while their memory fits (the costliest first that can start: a job
        with "after": a group's name waits for every job whose "group" it is, and doesn't run if one of them failed);
        BuildError with what failed, after the rest"""
        pending = sorted(jobs, key=lambda j: -j.get("cost", 1))
        left = {}  # (group: its jobs not finished)
        for j in jobs:
            if j.get("group"):
                left[j["group"]] = left.get(j["group"], 0) + 1
        procs, failed, done, broken = set(), [], [0], set()
        spare = memory_spare_gb()
        budget = memory_available_gb() - spare
        running = [0, 0.0]  # (jobs, their memory)
        started = {}  # (id: a running job)
        cond = threading.Condition()

        def free_now():
            """What's free for another job now: the PC's free memory less the spare and what the running jobs may
            still grow by (each up to its "mem"; one whose process hasn't started yet by all of it)"""
            growth = sum(max(0.0, j.get("mem", 0) - process_memory_gb(j.get("proc"))) for j in started.values())
            return memory_available_gb() - spare - growth

        def take():
            """The next job that can start (None: none left), waiting for one if they all wait for a group or for
            memory"""
            with cond:
                while pending:
                    free = None
                    for j in pending:
                        if left.get(j.get("after"), 0):
                            continue
                        mem = j.get("mem", 0)
                        if running[0]:  # (the first always starts)
                            if running[1] + mem > budget:
                                continue
                            if free is None:
                                free = free_now()
                            if mem > free:
                                continue
                        pending.remove(j)
                        running[0] += 1
                        running[1] += mem
                        started[id(j)] = j
                        return j
                    # (a job finishing wakes it; the PC's memory freeing up doesn't, so that's looked at each second)
                    cond.wait(1.0)
                return None

        def worker():
            while True:
                job = take()
                if job is None:
                    return
                err = None if job.get("after") not in broken else "%s not run (%s failed)" % (job["label"], job["after"])
                if err is None:
                    err = self.run_job(job, procs)
                with cond:
                    done[0] += 1
                    running[0] -= 1
                    running[1] -= job.get("mem", 0)
                    del started[id(job)]
                    job.pop("proc", None)
                    if err:
                        failed.append(err)
                        if job.get("group"):
                            broken.add(job["group"])
                    if job.get("group"):
                        left[job["group"]] -= 1
                    if self.on_jobs:
                        self.on_jobs(done[0], len(jobs))
                    cond.notify_all()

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
            threads = [threading.Thread(target=worker, daemon=True) for _ in range(max(1, min(workers, len(jobs))))]
            for t in threads:
                t.start()
            for t in threads:
                t.join()
        finally:
            watcher_stop.set()
        self.check_cancel()
        if failed:
            raise BuildError("%d job(s) failed: %s" % (len(failed), "; ".join(failed[:3])))

    # ---- What's in the game's install ----

    def characters(self):
        """The characters the build has: every one but a DLC's whose files the install doesn't have (its character
        and its animations); BuildError if one of the game's own is missing"""
        if self._characters is None:
            dlc = {c for cs in DLC_CHARACTERS.values() for c in cs}
            missing = [c for c in CHARACTERS if not character_files(self.game, c)]
            base = [c for c in missing if c not in dlc]
            if base:
                raise BuildError("The game's install is missing %s's files: check its files (Steam: Properties, "
                                 "Installed Files, Verify integrity of game files)." % ", ".join(base))
            self._characters = [c for c in CHARACTERS if c not in missing]
        return self._characters

    def strings(self):
        """STRINGS, without the left out characters' names and lines"""
        skipped = [c for c in CHARACTERS if c not in self.characters()]
        return {name: [i for i in ids if not any(i in ("chr" + c, "txtManholeMessage" + c) for c in skipped)]
                for name, ids in STRINGS.items()}

    def selected_lines(self):
        """The characters' character select lines (the menus' and the wake-up line's banks)"""
        return ["VO\\%s\\Selected" % c for c in self.characters()]

    def survival(self):
        """Whether the build has survival: the install has the Dimension Shellshock depot's files (every dimension's
        packed scene, survival's menu music); logged the first time it's asked (after the export's survival data)"""
        if self._survival is None:
            missing = survival_missing(self.game, self.survival_dimensions())
            self._survival = not missing
            if not missing:
                self.log("DLC %s (Survival): found" % SURVIVAL_DLC)
            elif len(missing) < len(self.survival_dimensions()) + len(SURVIVAL_MENU_MUSIC):
                self.log("DLC %s (Survival): only some of its files are in the game's install (no %s), left out: "
                         "check its files (Steam: Properties, Installed Files, Verify integrity of game files)"
                         % (SURVIVAL_DLC, missing[0]))
            else:
                self.log("DLC %s (Survival): not in the game's install, left out" % SURVIVAL_DLC)
        return self._survival

    def menus(self):
        """MENUS, survival's left out without it"""
        return [m for m in MENUS if self.survival() or m not in SURVIVAL_MENUS]

    def menu_packs(self):
        """MENU_PACKS, survival's menus left out without it"""
        return [p for p in MENU_PACKS if self.survival() or p.split(":")[0].split("=")[0] not in SURVIVAL_MENUS]

    def menu_music(self):
        """MENU_MUSIC, survival's songs left out without it"""
        return [m for m in MENU_MUSIC if self.survival() or m not in SURVIVAL_MENU_MUSIC]

    # ---- What's been exported ----

    def stage_list(self):
        return [s for s in json.load(open(self.ext("stagelist.json"), encoding="utf-8")) if s["Index"] > 0]

    def survival_dimensions(self):
        """Survival's dimensions (SurvivalDimensionList's: TMNTExtract survivaldata), each one's name"""
        data = json.load(open(self.ext("survival", "survival_data.json"), encoding="utf-8"))
        return [d["Name"] for d in data["dimensions"]]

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
        """The standalone cutscenes (name, the game's path): the story's (the statue ending: after the credits with every
        side mission completed), each stage's ending, the characters'"""
        out = [("StoryIntro", "Cutscenes\\StoryIntro"), ("PizzaParty", "Cutscenes\\PizzaParty"),
               ("StatueEnding", "Cutscenes\\StatueEnding")]
        if self.survival():
            out += [(n, "Cutscenes\\" + n) for n in SURVIVAL_CUTSCENES]
        for s in self.stage_list():
            if s["GeneralEnding"]:
                out.append((s["GeneralEnding"].split("\\")[-1], s["GeneralEnding"]))
            if s["HasCharacterSpecificEnding"]:
                n = s["Index"]
                out += [("Stage%02d_CharacterEnding_%s" % (n, c),
                         "Cutscenes\\Stage%02d\\Ending\\Stage%02d_CharacterEnding_%s" % (n, n, c))
                        for c in self.characters()]
        return out


# ---- The tools it needs ----

def bundled_dirs():
    """Where a release keeps its tools: bin/ beside the app (or this script), then tools/ in the repo"""
    base = os.path.dirname(sys.executable) if getattr(sys, "frozen", False) else TOOLS
    return [os.path.join(base, "bin"), base]


def find_tool(name):
    """(path, how it was found) of TMNTExtract, tex3ds, ffmpeg, dspadpcm or t3xz; path None if missing."""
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
    elif name == "t3xz":
        candidates.append(os.path.join(TOOLS, "t3xz", exe))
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
    """The tools where the packers look for them (FFMPEG, TEX3DS, DSPADPCM, T3XZ: without it, tex3ds compresses the
    sheets itself, the same, only slower)."""
    for name, var in (("ffmpeg", "FFMPEG"), ("tex3ds", "TEX3DS"), ("dspadpcm", "DSPADPCM"), ("t3xz", "T3XZ")):
        path, _ = find_tool(name)
        if path:
            os.environ[var] = path


def character_files(game_dir, character):
    """Whether the install has the character's files: its CharacterInfo and its player animations"""
    project = "Leonardo" if character == "Leo" else character  # (CharacterInfo.AnimationProjectName)
    content = os.path.join(game_dir, "Content")
    return all(os.path.isfile(os.path.join(content, *f)) for f in (
        ("Characters", character + ".zpbn"), ("2d", "Animations", "Players", project, project + ".zpbn")))


def survival_missing(game_dir, dimensions):
    """The Dimension Shellshock depot's files the build reads that the install doesn't have (the dimensions' packed
    scenes, survival's menu music): empty when they're all there"""
    content = os.path.join(game_dir, "Content")
    files = [os.path.join("2d", "Level", "Scene2d", "Survival", "Dimension_%s_BasePacked.zpbn" % d.lower())
             for d in dimensions]
    files += [os.path.join("Audio", "Music", m.split(":")[0] + ".ogg") for m in SURVIVAL_MENU_MUSIC]
    return [f for f in files if not os.path.isfile(os.path.join(content, f))]


def check_game(game_dir):
    """An error message if game_dir isn't a Shredder's Revenge install, else None"""
    for f in ("TMNT.exe", "ParisEngine.dll", os.path.join("Content", "StageData", "StagesData.zpbn")):
        if not os.path.exists(os.path.join(game_dir, f)):
            return "%s isn't a Shredder's Revenge install (no %s)." % (game_dir, f)
    return None


# ---- The steps ----

def step_export(b):
    # The lists the rest is planned from, then everything else at once
    # (mem: as measured, GB: a level's export sets the scene up with its textures, about 2 GB)
    b.parallel([b.extract_job("stage list", "stagelist", b.ext("stagelist.json"), mem=0.15),
                b.extract_job("sound list", "sounds", b.ext("audio", "sounds.json"), mem=0.15),
                b.extract_job("story", "story", b.ext("story.json"), *STORY_STRINGS, mem=0.15),
                b.extract_job("survival data", "survivaldata", b.ext("survival", "survival_data.json"), mem=0.15)],
               EXPORT_WORKERS)
    jobs = [dict(b.extract_job("animations", "anims", b.ext("anims"), mem=0.5), cost=5),
            dict(b.extract_job("stages", "stages", b.ext("stages"), mem=0.9), cost=5),
            dict(b.extract_job("intros", "intros", b.ext("intros.json"), mem=0.8), cost=5),
            b.extract_job("credits", "credits", b.ext("credits.json"), mem=0.15)]
    for st in b.stage_list():
        n = st["Index"]
        for k in range(len(st["ScenePaths"])):
            name = "Stage_%02d%s.json" % (n, "" if k == 0 else "_part%d" % (k + 1))
            jobs.append(dict(b.extract_job(name[:-5], "level", n, b.ext("level", name), k, mem=1.8), cost=8))
            # (story mode's: the level as a story game starts it, its own objects in, the arcade's out)
            jobs.append(dict(b.extract_job(name[:-5] + " story", "level", n, b.ext("level_story", name), k,
                                           env={"SCNSTORY": "1"}, mem=1.8), cost=8))
    # Survival's dimensions: each one's packed scene as a level (its waves in it) and as a stage
    for d in b.survival_dimensions() if b.survival() else []:
        jobs.append(dict(b.extract_job("survival " + d, "level", "survival:" + d, b.ext("survival", d + ".json"),
                                       mem=2.0), cost=8))
        jobs.append(b.extract_job("survival stage " + d, "sceneobjects",
                                  "2d\\Level\\Scene2d\\Survival\\Dimension_%s_BasePacked" % d.lower(),
                                  b.ext("survival_stage"), "%s_objects.json" % d.lower(), mem=1.5))
    # The story mode's world map: its scene (for pack_stages) and its waypoints, paths and zones (for pack_worldmap)
    jobs.append(b.extract_job("world map", "worldmap", b.ext("worldmap"), mem=1.5))
    # The How To Play's scene: as a level (its sequences, their enemies, the players' pools) and as a stage
    jobs.append(dict(b.extract_job("how to play", "level", "howtoplay", b.ext("level", "HowToPlay.json"), mem=1.7),
                     cost=8))
    jobs.append(b.extract_job("how to play stage", "sceneobjects", HOW_TO_PLAY_SCENE, b.ext("howtoplay"), "howtoplay.json",
                              mem=1.4))
    jobs += [b.extract_job(f, "font", f, b.ext("fonts", f + ".json"), mem=0.15) for f in FONTS]
    jobs += [b.extract_job(m, "menu", "Menu\\Project\\" + m, b.ext("menu", m + ".json"), mem=1.4) for m in b.menus()]
    jobs += [b.extract_job(name, "strings", b.ext("menu", name + ".json"), *ids, mem=0.1)
             for name, ids in b.strings().items()]
    jobs += [b.extract_job(name, "cutscene", path, b.ext("cutscenes", name + ".json"), mem=0.1)
             for name, path in b.cutscenes()]
    # (the characters' movement and attack values: TMNTExtract's player trace, PLYVALUES, a short run each)
    trace = b.ext("player_trace")
    os.makedirs(trace, exist_ok=True)
    jobs.append(dict(b.extract_job("characters", "player", trace,
                                   env={"PLYVALUES": b.ext("characters"), "PLYSTAGES": "Stage_01"}, mem=1.0), cost=10))
    b.parallel(jobs, EXPORT_WORKERS)
    shutil.rmtree(trace, ignore_errors=True)


def menu_sounds(b):
    """MENU_SOUNDS, without the left out characters' character select lines"""
    lines = set(b.selected_lines())
    return [s for s in MENU_SOUNDS if not (s.startswith("VO\\") and s.endswith("\\Selected")) or s in lines]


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
                               "--shard", "%d/%d" % (i, shards), cost=6, mem=0.55))
    for i in range(shards):
        jobs.append(b.pack_job("stages %d/%d" % (i + 1, shards), "pack_stages.py", b.game, b.ext("stages"), b.out,
                               "--shard", "%d/%d" % (i, shards), cost=3, mem=0.35))
    # Each stage's own bank and music (the characters' banks with the first), every encoding kept in the cache (early:
    # a stage's music is a long run of encoding, one song after another)
    cache = b.ext("audio", "cache")
    scenes = os.path.join(b.ext("stages"), "2d", "Level", "Scene2d", "Stage")
    for i, st in enumerate(b.stage_list()):
        n = st["Index"]
        name = "Stage_%02d" % n
        first = sorted(f for f in os.listdir(os.path.join(scenes, name)) if f.endswith(".json"))[0]
        env = {"STAGE_JSON": os.path.join(scenes, name, first), "SOUND_CACHE": cache,
               "STORY_LEVEL_JSON": merged_level(b, n, "level_story")}
        if st["IsLastLevel"]:  # (the last stage ends with the story ending and the pizza party: their sounds with it)
            env["EXTRA_CUTSCENES"] = "StoryEnding,PizzaParty"
        jobs.append(b.pack_job("sounds " + name, "pack_sounds.py", b.game, b.out, merged_level(b, n), name,
                               env=dict(env, SKIP_CHARACTER_BANKS="1"), cost=10, mem=0.4))
        if i == 0:  # (the characters' banks with the first stage's level, a job each)
            for c in b.characters():
                bank = "Leonardo" if c == "Leo" else c
                jobs.append(b.pack_job("sounds " + bank, "pack_sounds.py", b.game, b.out, merged_level(b, n), name,
                                       env=dict(env, ONLY_BANKS=bank), cost=8, mem=0.15))
    # Survival's dimensions: their stages (stage/Survival/), each one's bank and music (the dimension's songs, the
    # sounds its code plays)
    if b.survival():
        dims = len(b.survival_dimensions())  # (a job each: their backdrops are big)
        jobs += [b.pack_job("survival stages %d/%d" % (i + 1, dims), "pack_stages.py", b.game, b.ext("survival_stage"),
                            b.out, "Survival", "--shard", "%d/%d" % (i, dims), cost=12, mem=1.0) for i in range(dims)]
        for d in b.survival_dimensions():
            jobs.append(b.pack_job("sounds Survival_" + d, "pack_sounds.py", b.game, b.out,
                                   b.ext("survival", d + ".json"), "Survival_" + d, cost=10, mem=0.3,
                                   env={"SOUND_CACHE": cache, "SKIP_CHARACTER_BANKS": "1",
                                        "EXTRA_SOUNDS": ",".join(SURVIVAL_SOUNDS),
                                        "SURVIVAL_DATA": b.ext("survival", "survival_data.json"),
                                        "SURVIVAL_DIMENSION": d}))
        # ...and its cutscenes' (the story intro, ending and game over ending: their sounds and music)
        jobs.append(b.pack_job("sounds SurvivalCutscenes", "pack_story_audio.py", b.game, b.out, "SurvivalCutscenes",
                               *SURVIVAL_CUTSCENES, env={"SOUND_CACHE": cache, "NO_CREDITS": "1"}, cost=2))
    # The story intro's bank (and the credits' music); the menus' bank and music
    jobs.append(b.pack_job("sounds Story", "pack_story_audio.py", b.game, b.out, "Story", "StoryIntro",
                           env={"SOUND_CACHE": cache}, cost=10, mem=0.8))
    jobs.append(b.pack_job("sounds Menu", "pack_story_audio.py", b.game, b.out, "Menu", cost=10,
                           env={"SOUND_CACHE": cache, "EXTRA_SOUNDS": ",".join(menu_sounds(b)),
                                "EXTRA_MUSIC": ",".join(b.menu_music()), "NO_CREDITS": "1"}))
    # The port's wake-up voice lines (the characters' character select lines: audio.c's WAKE_BANK)
    jobs.append(b.pack_job("sounds Wake", "pack_story_audio.py", b.game, b.out, "Wake", cost=2,
                           env={"SOUND_CACHE": cache, "EXTRA_SOUNDS": ",".join(b.selected_lines()),
                                "NO_CREDITS": "1"}))
    # The opening video and its sound, and the logo screen's picture and sounds before it
    # (first: it runs on every core, the longest)
    jobs.append(b.pack_job("opening video", "pack_video.py", b.game, b.out, cost=40, mem=0.6, env={"SOUND_CACHE": cache}))
    jobs.append(b.pack_job("logos", "pack_logos.py", b.game, b.out, cost=1, env={"SOUND_CACHE": cache}))
    # The world map: its scene as a stage (stage/WorldMap.stg), its objects (worldmap.txt)
    jobs.append(b.pack_job("world map stage", "pack_stages.py", b.game, b.ext("worldmap"), b.out, "Scene2d", cost=2,
                           mem=0.45))
    jobs.append(b.pack_job("world map", "pack_worldmap.py", b.ext("worldmap", "worldmap.json"), b.out))
    # The How To Play's scene as a stage (stage/HowToPlay.stg: its background is its HUD's menu)
    jobs.append(b.pack_job("how to play stage", "pack_stages.py", b.game, b.ext("howtoplay"), b.out, "Scene2d"))
    # ...and its own bank (its enemies' and objects' sounds: its characters' are their banks)
    jobs.append(b.pack_job("sounds HowToPlay", "pack_sounds.py", b.game, b.out, b.ext("level", "HowToPlay.json"),
                           "HowToPlay", env={"SOUND_CACHE": cache, "SKIP_CHARACTER_BANKS": "1"}, cost=3))
    jobs.append(b.pack_job("sounds SideMission", "pack_story_audio.py", b.game, b.out, "SideMission", cost=2,
                           env={"SOUND_CACHE": cache, "EXTRA_SOUNDS": ",".join(SIDE_MISSION_SOUNDS), "NO_CREDITS": "1"}))
    jobs += [b.pack_job("fonts", "pack_fonts.py", b.game, b.ext("fonts"), b.out, *FONTS),
             b.pack_job("menus", "pack_menu.py", b.ext("menu"), b.out, *b.menu_packs()),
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
    """The levels' own copies of shared sets and the menus' copies of the heroes' sets (after the animations), the
    levels (after their prop sets) and the rest"""
    # (in shards, several at once: anim/level/ emptied first, as pack_level_subsets does when it runs alone)
    shutil.rmtree(os.path.join(b.out, "anim", "level"), ignore_errors=True)
    shards = max(1, min(PACK_WORKERS, 16))
    jobs = [b.pack_job("menu sets", "pack_menu_subsets.py", b.game, b.ext("anims"), b.out)]
    for i in range(shards):
        jobs.append(b.pack_job("level sets %d/%d" % (i + 1, shards), "pack_level_subsets.py", b.game, b.ext("anims"),
                               b.out, "--shard", "%d/%d" % (i, shards), cost=3))
    prop_shards = min(shards, 4)  # (each reads every level first: a few seconds)
    for i in range(prop_shards):
        jobs.append(dict(b.pack_job("prop sets %d/%d" % (i + 1, prop_shards), "pack_prop_subsets.py", b.game,
                                    b.ext("anims"), b.out, b.ext("level"), "--shard", "%d/%d" % (i, prop_shards),
                                    cost=4), group="prop sets"))
    # The levels (once the prop sets are packed: a level points its props at the copies there are) and the rest
    os.makedirs(os.path.join(b.out, "level"), exist_ok=True)
    levels = []
    for st in b.stage_list():
        parts = b.level_parts(st["Index"])
        levels.append(b.pack_job("level %d" % st["Index"], "pack_level.py", parts[0],
                                 os.path.join(b.out, "level", "Stage_%02d.lvl" % st["Index"]), *parts[1:]))
        story = b.level_parts(st["Index"], "level_story")
        levels.append(b.pack_job("story level %d" % st["Index"], "pack_level.py", story[0],
                                 os.path.join(b.out, "level", "Stage_%02d_story.lvl" % st["Index"]), *story[1:]))
    levels.append(b.pack_job("how to play level", "pack_level.py", b.ext("level", "HowToPlay.json"),
                             os.path.join(b.out, "level", "HowToPlay.lvl")))
    for d in b.survival_dimensions() if b.survival() else []:
        levels.append(b.pack_job("survival level " + d, "pack_level.py", b.ext("survival", d + ".json"),
                                 os.path.join(b.out, "level", "Survival_%s.lvl" % d), cost=3))
    jobs += [dict(j, after="prop sets") for j in levels]
    jobs += [b.pack_job("attacks", "pack_attacks.py", b.ext("level", "Stage_01.json"), os.path.join(b.out, "attacks.bin")),
             b.pack_job("characters", "pack_characters.py", b.ext("characters"), b.out),
             b.pack_job("stage list", "pack_stagelist.py", b.ext("stagelist.json"), b.out),
             # (the puddle maps and the Statue's shadow mask: level/<Stage>_<kind>.t3x)
             b.pack_job("masks", "pack_masks.py", b.game, b.out)]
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
    for dlc, cs in DLC_CHARACTERS.items():
        found = all(c in b.characters() for c in cs)
        b.log("DLC %s (%s): %s" % (dlc, ", ".join(cs), "found" if found else "not in the game's install, left out"))
    steps = [s for s in STEPS if (not only or s[0] == only)]
    if first:
        steps = steps[keys.index(first):]
    os.makedirs(b.out, exist_ok=True)
    # (TMNTExtract writes into folders that are there)
    for d in ("audio", "level", "level_story", "worldmap", "howtoplay", "menu", "fonts", "cutscenes", "characters",
              "survival", "survival_stage"):
        os.makedirs(b.ext(d), exist_ok=True)
    started = time.time()
    total, free = memory_status_gb()
    b.log("(up to %d jobs at once exporting, %d packing, in %.1f GB of free memory of %.1f, keeping %.1f GB spare)" % (
        EXPORT_WORKERS, PACK_WORKERS, free, total, memory_spare_gb()))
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
