using System.Collections;
using System.Reflection;
using Microsoft.Xna.Framework;
using Paris.Engine;
using Paris.Engine.Graphics.Playfield;
using Paris.Engine.Scene;
using Paris.Game.Controller;
using Paris.System.Input;

// Runs a whole stage headless the way the game does (its Stage context: every object, spawners, camera
// blocks, attacks), with a scripted player, as a test oracle for TMN3DS's enemies and combat. The intro
// cutscene is skipped the game's own way (a forced spawn position, as when restarting at a checkpoint),
// and the game's random generator is seeded so runs are reproducible. Nothing here ships.
// SCNRADICAL=1: a HUD for the scenes with only MainHUD's RadicalModeHUD (on the HUD menu's controls): the player's
// radical mode needs it (StateRadicalModeStart goes back to idle without one), and it drives the mode's freeze frame.
class RecorderHUD : Paris.Engine.Scene.HUD.GameHUD, Paris.Game.HUD.IHUDWithRadicalModeHUD
{
    readonly Paris.Game.HUD.RadicalModeHUD _radical = new Paris.Game.HUD.RadicalModeHUD();
    public Paris.Game.HUD.RadicalModeHUD RadicalModeHUD => _radical;

    public RecorderHUD(Paris.Engine.GameMenu menu)
    {
        _radical.Setup(menu);
        _radical.Init();
        _radical.Reset();
    }
}

static class SceneTrace
{
    const BindingFlags All = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
    static int _fxBossFrom = -1; // (SCNFX=boss)
    static object _contextFade; // (ContextManager._fadeFX)
    static string _emWatchLast; // (SCNEMWATCH)
    static readonly Dictionary<object, string> _chgState = new Dictionary<object, string>(); // (SCNCHG)
    // (a stage run's players, P1 first: SetupStage's, SCNCOOP's)
    static readonly List<(PlayerTrace.ScriptedController controller, Paris.Game.System.GamePlayerInfo info)> _players = new();

    public static void Run(string contentDir, int stageIndex, string character, float spawnX, float spawnY, float spawnZ,
        string outPath, int frames, int seed) => RunInner(contentDir, stageIndex, character, new Vector3(spawnX, spawnY, spawnZ),
        outPath, frames, seed);

    // Stage.Init, step for step, except that the scenes' HUD isn't set up: its menus need the whole UI
    // (localization, asset packs, saves), and gameplay only asks it whether the game is paused.
    static void InitStage(Paris.Game.System.Stage stage, Paris.Engine.Context.ContextManager cm)
    {
        var type = typeof(Paris.Game.System.Stage);
        var data = Paris.Game.GameInfo.Singleton.CurrentStageData;
        type.GetField("_stageData", All).SetValue(stage, data);
        var rooms = (IDictionary)type.GetField("_roomsByPaths", All).GetValue(stage);
        var scenes = (IList)type.GetField("_scenes", All).GetValue(stage);
        rooms.Clear();
        scenes.Clear();
        foreach (string scenePath in data.ScenePaths)
        {
            if (string.IsNullOrEmpty(scenePath))
                continue;
            cm.UnloadContent(scenePath);
            var scene = cm.LoadContent<Scene2d>(scenePath);
            typeof(Scene2d).GetProperty("HUD", All).SetValue(scene, null);
            var room = new Paris.Game.System.StageRoom();
            scene.Userdata = room;
            var list = scene.GameObject2dList;
            for (int i = list.Count - 1; i >= 0; i--)
            {
                var go = list[i].GameObject;
                if (go is Paris.Game.Triggers.RoomEntrance || go is Paris.Engine.GameObject.PlayerSpawnPoint)
                {
                    if (room.Entrances.Count == 0 || room.DefaultEntrance == null)
                        room.DefaultEntrance = go;
                    room.Entrances[go.Name] = go;
                }
            }
            scene.Init();
            if (Environment.GetEnvironmentVariable("SCNRADICAL") == "1")
            {
                var menu = cm.LoadContent<Paris.Engine.GameMenu>("Menu\\Project\\HUD", false, true);
                typeof(Scene2d).GetProperty("HUD", All).SetValue(scene, new RecorderHUD(menu));
            }
            room.ScenePath = scenePath;
            rooms[scenePath] = room;
            scene.SceneID = (byte)scenes.Count;
            scenes.Add(scene);
            scene.LoseFocus();
        }
    }

    // Sets up the game's globals and a stage context as the game does when a stage starts (see RunInner).
    public static Paris.Game.System.Stage SetupStage(int stageIndex, string character, Vector3 forcedSpawn, int seed,
        out PlayerTrace.ScriptedController controller, out Paris.System.Input.InputActionManager inputActions)
    {
        PlayerTrace.InitGameGlobals();
        // GlobalSettings.CreateOrLoad finishes loading settings with GameLoaded (derived data such as the
        // enemy death flash); the bootstrap only deserializes them.
        Paris.Engine.Data.EngineSettings.Singleton.GameLoaded();
        Paris.Game.Data.GameSettings.Singleton.GameLoaded();
        // A scene sets up render targets and render priorities, so it needs the renderer (made the way the
        // editor makes it, on an existing device).
        var renderer = new Paris.Engine.Graphics.Renderer(GameData.Graphics.GraphicsDevice, true, GameData.Game.Window);
        typeof(Paris.Engine.Graphics.Renderer).GetField("_graphics", All).SetValue(renderer, GameData.Graphics);
        typeof(Paris.Engine.Graphics.Renderer).GetField("_game", All).SetValue(renderer, GameData.Game);
        renderer.Init();
        // The game's fonts (its startup loads them): score popups wrap their text with them.
        try { renderer.LoadFonts(Paris.Engine.Data.EngineSettings.Singleton.GameFontList); }
        catch (Exception e) { Console.WriteLine($"fonts: {e.GetType().Name}: {e.Message}"); }
        Paris.ParisMath.Randomize(seed);
        // SCNRNG=<path>: the same generator, logging where each draw comes from.
        if (Environment.GetEnvironmentVariable("SCNRNG") is string rngLog && rngLog != "")
        {
            TracingTwister.Open(rngLog);
            typeof(Paris.ParisMath).GetField("_random", All).SetValue(null, new TracingTwister(seed));
        }

        var gameInfo = Paris.Game.GameInfo.Singleton;
        var stages = Paris.Game.System.StageList.Singleton;
        gameInfo.CurrentStageData = stages.Items.First(s => s.Index == stageIndex);
        // SCNDIFF=<0 easy, 1 normal, 2 hard>
        if (int.TryParse(Environment.GetEnvironmentVariable("SCNDIFF"), out int difficulty))
            gameInfo.DifficultySetting = (Paris.Engine.Game.Data.Difficulty)difficulty;
        // SCNAUTOBACK=1: the Automatic back attacks option on; SCNGRABHOLD=1: the grab escape type Hold (the options'
        // SettingsSaveGame statics)
        if (Environment.GetEnvironmentVariable("SCNAUTOBACK") == "1")
            Paris.Game.SettingsSaveGame.StaticAutoBackAttack = true;
        if (Environment.GetEnvironmentVariable("SCNGRABHOLD") == "1")
            Paris.Game.SettingsSaveGame.StaticGrabEscapeType = false;
        // SCNFLICK=1: the Sprint on analog flick option on (the bot's moves on the circle pad)
        if (Environment.GetEnvironmentVariable("SCNFLICK") == "1")
            Paris.Game.SettingsSaveGame.StaticSprintOnAnalogFlick = true;
        Console.WriteLine($"stage {stageIndex}: mode {gameInfo.GameMode}, difficulty {gameInfo.DifficultySetting}, scenes {string.Join(", ", gameInfo.CurrentStageData.ScenePaths)}");

        // The game's input manager and actions, set up like its startup does (controllers resolve actions by
        // name; menus ask it which button art to show). Nothing reads real devices: the player is scripted.
        new Paris.System.Input.InputManager().Init();
        inputActions = new Paris.System.Input.InputActionManager();
        inputActions.Load(Paris.Engine.Data.EngineSettings.Singleton.ActionSets);
        inputActions.Init();
        inputActions.Reset();

        // The player, as character select leaves it.
        controller = new PlayerTrace.ScriptedController();
        controller.Reset();
        var info = new Paris.Game.System.GamePlayerInfo(ParisInputType.Controller1, 0, controller, null);
        info.Reset();
        var characters = Paris.Game.System.CharacterManager.Singleton.Characters;
        info.SelectedCharacter = (byte)characters.FindIndex(c => string.Equals(c.ActorTemplate, @"Player\" + character, StringComparison.OrdinalIgnoreCase));
        // An arcade game: fixed starting stats (story mode's come from the save's power level).
        gameInfo.GameMode = Paris.Game.GameMode.Arcade;
        // SCNSTORY=1: a story mode game instead, with a save (a fresh one: SaveGame's constructor) whose hero has
        // power level SCNPL and score SCNSCORE (0 unless set): its score, power levels, challenges and cameos count.
        if (Environment.GetEnvironmentVariable("SCNSTORY") == "1")
        {
            gameInfo.GameMode = Paris.Game.GameMode.Story;
            if (Paris.Game.System.Progression.PowerLevelList.Singleton == null) // (the game's startup loads it)
                Paris.Game.System.Progression.PowerLevelList.Load();
            info.Save = StorySave(0, info.SelectedCharacter);
        }
        info.StartGame();
        var pm = Paris.Engine.System.PlayerManager.Singleton;
        var playerInfos = (IList)typeof(Paris.Engine.System.PlayerManager).GetField("_playerInfo", All).GetValue(pm);
        playerInfos.Add(info);
        _players.Clear();
        _players.Add((controller, info));
        // SCNCOOP=<characters, comma separated>: more players (P2, P3...), each on the next controller with its own bot,
        // joined after the first as character select leaves them (PlayerManager.AddPlayer: the next free PlayerID).
        // In story mode each has its own save, as each player of an online game brings theirs (SCNPL / SCNSCORE: one
        // number a player, comma separated).
        if (Environment.GetEnvironmentVariable("SCNCOOP") is string coop && coop != "")
        {
            foreach (string extra in coop.Split(','))
            {
                byte id = (byte)_players.Count;
                var c = new PlayerTrace.ScriptedController();
                c.Reset();
                var extraInfo = new Paris.Game.System.GamePlayerInfo((ParisInputType)id, id, c, null);
                extraInfo.Reset();
                int pick = characters.FindIndex(ch => string.Equals(ch.ActorTemplate, @"Player\" + extra, StringComparison.OrdinalIgnoreCase));
                if (pick < 0)
                    throw new ArgumentException("SCNCOOP: no character " + extra);
                extraInfo.SelectedCharacter = (byte)pick;
                if (gameInfo.GameMode == Paris.Game.GameMode.Story)
                    extraInfo.Save = StorySave(id, extraInfo.SelectedCharacter);
                extraInfo.StartGame();
                playerInfos.Add(extraInfo);
                _players.Add((c, extraInfo));
            }
            Console.WriteLine($"co-op: {string.Join(", ", _players.Select(p => characters[p.info.SelectedCharacter].ActorTemplate))} (EngineSettings.MaxPlayers {Paris.Engine.Data.EngineSettings.Singleton.MaxPlayers})");
        }

        // The stage context, current as the game makes it.
        Scene2d.ForcedSpawnPos = forcedSpawn;
        var stage = new Paris.Game.System.Stage();
        var cm = Paris.Engine.Context.ContextManager.Singleton;
        var infoType = typeof(Paris.Engine.Context.ContextManager).GetNestedType("ContextInfo", All);
        var ci = Activator.CreateInstance(infoType, true);
        infoType.GetField("Context").SetValue(ci, stage);
        infoType.GetField("Content").SetValue(ci, cm.GlobalContentManager);
        ((IList)typeof(Paris.Engine.Context.ContextManager).GetField("_contextInfo", All).GetValue(cm)).Add(ci);
        // Audio, as the context manager starts it: grouped sound effects draw from the game's random
        // generator, so the oracle has to play sounds like the game does.
        Paris.Engine.Audio.AudioManager.Singleton.Init();
        Console.WriteLine($"audio initialized {Paris.Engine.Audio.AudioManager.Singleton.IsInitialized}");
        InitStage(stage, cm);
        stage.Reset();
        return stage;
    }

    // A player's number from a knob of one number a player, comma separated (P1 first): -1 if it has none.
    static int PlayerKnob(string name, int player)
    {
        string[] parts = (Environment.GetEnvironmentVariable(name) ?? "").Split(',');
        return player < parts.Length && int.TryParse(parts[player], out int n) ? n : -1;
    }

    // Story mode: a player's own save (a fresh one: SaveGame's constructor), its hero (the character picked) with power
    // level SCNPL and score SCNSCORE, the player's numbers in them (0 unless set).
    static Paris.Game.SaveGame StorySave(int player, byte character)
    {
        var save = new Paris.Game.SaveGame(player);
        // (the stats and achievements a save keeps: their lists aren't loaded here, and they're bookkeeping only;
        // achievement updates read a few, so the save has blank ones)
        Paris.Engine.StatsManagerBase.Singleton.CanUpdateStats = false;
        var stats = new List<Paris.Engine.Stat>();
        for (int i = 0; i < 64; i++) stats.Add(new Paris.Engine.Stat("stat" + i, Paris.Engine.StatType.Int));
        typeof(Paris.Engine.Save.StatsAchievementsSave).GetField("_stats", All).SetValue(save, stats);
        var hero = save.Heroes[character];
        if (PlayerKnob("SCNPL", player) is int pl && pl >= 0) hero.PowerLevel = pl;
        if (PlayerKnob("SCNSCORE", player) is int score && score >= 0) hero.Score = score;
        Console.WriteLine($"story mode: P{player + 1} power level {hero.PowerLevel}, score {hero.Score}");
        return save;
    }

    // The How To Play (GameSettings.GameContextHowToPlay: its scene is the context, with its own HUD, HowToPlay, running
    // the sequences and their players on HowToPlayPlayerControllers), as the main menu leaves the game: its player (the
    // local host, no character picked yet, nothing pressed). Every frame recorded as the stage oracle does.
    // SCNSTORY=1: in story mode (its last sequence, radical mode, is story mode's only), with a fresh save.
    // SCNPL / SCNSCORE: every hero's power level and story score in a save, as a played save has them
    static void SetHeroesProgress(Paris.Game.SaveGame save)
    {
        foreach (var hero in save.Heroes)
        {
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNPL"), out int pl)) hero.PowerLevel = pl;
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNSCORE"), out int score)) hero.Score = score;
        }
    }

    public static void RunHowToPlay(string contentDir, string outPath, int frames, int seed)
    {
        var scene = SetupHowToPlay(seed, out var controller, out var inputActions);
        // (story: the sequences' players get PlayerManager.AddPlayer's save, the save system's for player index 0, made
        // by PlayerManager.Init; in the game it's the local host's own. SCNPL / SCNSCORE go in it too.)
        if (Paris.Game.GameInfo.Singleton.GameMode == Paris.Game.GameMode.Story)
        {
            var shared = Paris.Engine.Save.SaveSystemBase.Singleton.GetSaveOfType<Paris.Engine.Save.PlayerSave>(0) as Paris.Game.SaveGame;
            Console.WriteLine($"the players' save: {(shared == null ? "not made yet" : "found")}");
            if (shared != null)
                SetHeroesProgress(shared);
        }
        var cm = Paris.Engine.Context.ContextManager.Singleton;
        var pm = Paris.Engine.System.PlayerManager.Singleton;
        var gameInfo = Paris.Game.GameInfo.Singleton;
        const float dt = 1f / 60f;
        var recorder = new Recorder();
        int lastIndex = -1, statsAt = -1;
        for (int f = 0; f < frames; f++)
        {
            // SCNHTPSTATS=1: 60 frames into each sequence, its players' panel numbers (the port's scene test prints
            // the same)
            if (f == statsAt)
                foreach (var p in scene.GetGameObjectsOfType<Paris.Game.Actor.Player>().Cast<Paris.Game.Actor.Player>()
                    .Where(p => p.Active && p.GamePInfo != null).OrderBy(p => p.Name))
                {
                    var g = p.GamePInfo;
                    Console.WriteLine($"    f{f} {p.Name} score {g.Score} lives {g.Lives} hp {g.HP}/{g.MaxHP} stacks {g.NPStacks}/{g.MaxNPStacks} pl {g.PowerLevel} save {(g.Save == null ? "none" : g.Save.PlayerIndex.ToString())}");
                }
            Paris.System.Input.InputManager.Singleton.Tick(dt);
            inputActions.Tick(dt);
            Paris.CheatManager.Singleton.Tick(dt);
            _contextFade ??= typeof(Paris.Engine.Context.ContextManager).GetField("_fadeFX", All).GetValue(cm);
            _contextFade.GetType().GetMethod("Tick", new[] { typeof(float) }).Invoke(_contextFade, new object[] { dt });
            try { scene.Tick(dt); }
            catch (Exception e)
            {
                Console.WriteLine($"stopped at frame {f}: {e.GetType().Name} in {e.TargetSite?.DeclaringType?.Name}.{e.TargetSite?.Name}");
                if (Environment.GetEnvironmentVariable("SCNSTACK") == "1") Console.WriteLine(e);
                break;
            }
            pm.Tick(dt);
            Paris.Engine.Audio.AudioManager.Singleton.Tick(dt, true);
            gameInfo.Tick(dt);
            recorder.Record(Scene2d.Active, controller);
            TracingTwister.Frame = f + 1;
            // (each sequence as it starts, its players)
            int index = (int)typeof(Paris.Game.HUD.HowToPlay).GetField("_sequenceIndex", All).GetValue(scene.HUD);
            if (index != lastIndex)
            {
                var players = scene.GetGameObjectsOfType<Paris.Game.Actor.Player>().Cast<Paris.Game.Actor.Player>()
                    .Where(p => p.Active).Select(p => p.Name);
                Console.WriteLine($"  f{f} sequence {index} players {string.Join(",", players)}");
                lastIndex = index;
                if (Environment.GetEnvironmentVariable("SCNHTPSTATS") == "1")
                    statsAt = f + 60;
            }
        }
        recorder.Write(outPath, Vector3.Zero);
        TracingTwister.Close();
    }

    // The How To Play's context made current, its scene Init and Reset (as ContextManager.LoadContext does), the main
    // menu's player in the player manager: for the oracle and the level export
    public static Scene2d SetupHowToPlay(int seed, out PlayerTrace.ScriptedController controller,
        out Paris.System.Input.InputActionManager inputActions)
    {
        PlayerTrace.InitGameGlobals();
        Paris.Engine.Data.EngineSettings.Singleton.GameLoaded();
        Paris.Game.Data.GameSettings.Singleton.GameLoaded();
        var renderer = new Paris.Engine.Graphics.Renderer(GameData.Graphics.GraphicsDevice, true, GameData.Game.Window);
        typeof(Paris.Engine.Graphics.Renderer).GetField("_graphics", All).SetValue(renderer, GameData.Graphics);
        typeof(Paris.Engine.Graphics.Renderer).GetField("_game", All).SetValue(renderer, GameData.Game);
        renderer.Init();
        try { renderer.LoadFonts(Paris.Engine.Data.EngineSettings.Singleton.GameFontList); }
        catch (Exception e) { Console.WriteLine($"fonts: {e.GetType().Name}: {e.Message}"); }
        Paris.ParisMath.Randomize(seed);
        if (Environment.GetEnvironmentVariable("SCNRNG") is string rngLog && rngLog != "")
        {
            TracingTwister.Open(rngLog);
            typeof(Paris.ParisMath).GetField("_random", All).SetValue(null, new TracingTwister(seed));
        }
        var gameInfo = Paris.Game.GameInfo.Singleton;
        gameInfo.GameMode = Environment.GetEnvironmentVariable("SCNSTORY") == "1" ? Paris.Game.GameMode.Story : Paris.Game.GameMode.Arcade;
        new Paris.System.Input.InputManager().Init();
        inputActions = new Paris.System.Input.InputActionManager();
        inputActions.Load(Paris.Engine.Data.EngineSettings.Singleton.ActionSets);
        inputActions.Init();
        inputActions.Reset();
        controller = new PlayerTrace.ScriptedController();
        controller.Reset();
        var info = new Paris.Game.System.GamePlayerInfo(ParisInputType.Controller1, 0, controller, null);
        info.Reset();
        if (Paris.Game.System.Progression.PowerLevelList.Singleton == null) // (the game's startup loads it: the panels' life bars read it)
            Paris.Game.System.Progression.PowerLevelList.Load();
        if (gameInfo.GameMode == Paris.Game.GameMode.Story)
        {
            var save = new Paris.Game.SaveGame(0);
            Paris.Engine.StatsManagerBase.Singleton.CanUpdateStats = false;
            var stats = new List<Paris.Engine.Stat>();
            for (int i = 0; i < 64; i++) stats.Add(new Paris.Engine.Stat("stat" + i, Paris.Engine.StatType.Int));
            typeof(Paris.Engine.Save.StatsAchievementsSave).GetField("_stats", All).SetValue(save, stats);
            info.Save = save;
            SetHeroesProgress(save);
        }
        var pm = Paris.Engine.System.PlayerManager.Singleton;
        ((IList)typeof(Paris.Engine.System.PlayerManager).GetField("_playerInfo", All).GetValue(pm)).Add(info);
        Console.WriteLine($"how to play: mode {gameInfo.GameMode}, seed {seed}");
        // The overlays its HUD's character panels ask about (the multiplayer dash, the DLC manager): there and not
        // focused, as on the main menu (MenuBase.HasFocus: their FSM out of state 0). Their menus aren't loaded.
        static object Unfocused(Type t)
        {
            var o = System.Runtime.CompilerServices.RuntimeHelpers.GetUninitializedObject(t);
            var fsm = new Paris.System.FSM.FSM();
            fsm.AddState((step, dt) => { });
            fsm.SetState(0);
            typeof(Paris.Engine.Menu.MenuBase).GetField("_fsm", All).SetValue(o, fsm);
            return o;
        }
        typeof(Paris.Game.GameContextManager).GetField("_multiDash", All).SetValue(Paris.Engine.Context.ContextManager.Singleton,
            Unfocused(typeof(Paris.Game.Menu.MultiplayerDash)));
        typeof(Paris.Engine.System.DLC.DLCManager).GetField("_singleton", All).SetValue(null,
            Unfocused(typeof(Paris.Game.System.DLC.GameDLCManager)));

        // The context as ContextManager.LoadContext makes it: loaded, current, then Init and Reset
        var cm = Paris.Engine.Context.ContextManager.Singleton;
        string path = Paris.Game.Data.GameSettings.Singleton.GameContextHowToPlay;
        var scene = cm.LoadContent<Scene2d>(path);
        var infoType = typeof(Paris.Engine.Context.ContextManager).GetNestedType("ContextInfo", All);
        var ci = Activator.CreateInstance(infoType, true);
        infoType.GetField("Context").SetValue(ci, scene);
        infoType.GetField("Content").SetValue(ci, cm.GlobalContentManager);
        infoType.GetField("Path").SetValue(ci, path);
        ((IList)typeof(Paris.Engine.Context.ContextManager).GetField("_contextInfo", All).GetValue(cm)).Add(ci);
        Paris.Engine.Audio.AudioManager.Singleton.Init();
        scene.Init();
        scene.Reset();
        return scene;
    }

    // Survival mode as character select starts it (CharacterSelect.StartSurvival: GameInfo.StartSurvival, the dimension it
    // picked or `dimension`), its context made current and Init (SurvivalManager.Init loads the dimension's packed scene,
    // Init and Reset). The wave randomizer (SurvivalInfo.WaveRandomizer, seeded from the clock in the game) seeded with
    // `waveSeed`; SCNWAVERNG=<path> logs its draws as SCNRNG does the global one's. A fresh save for the player (its
    // crystals give the survival power level bonuses).
    public static Paris.Game.System.SurvivalContext SetupSurvival(int seed, int waveSeed, string character, string dimension,
        out PlayerTrace.ScriptedController controller, out Paris.System.Input.InputActionManager inputActions)
    {
        PlayerTrace.InitGameGlobals();
        Paris.Engine.Data.EngineSettings.Singleton.GameLoaded();
        Paris.Game.Data.GameSettings.Singleton.GameLoaded();
        var renderer = new Paris.Engine.Graphics.Renderer(GameData.Graphics.GraphicsDevice, true, GameData.Game.Window);
        typeof(Paris.Engine.Graphics.Renderer).GetField("_graphics", All).SetValue(renderer, GameData.Graphics);
        typeof(Paris.Engine.Graphics.Renderer).GetField("_game", All).SetValue(renderer, GameData.Game);
        renderer.Init();
        try { renderer.LoadFonts(Paris.Engine.Data.EngineSettings.Singleton.GameFontList); }
        catch (Exception e) { Console.WriteLine($"fonts: {e.GetType().Name}: {e.Message}"); }
        Paris.ParisMath.Randomize(seed);
        if (Environment.GetEnvironmentVariable("SCNRNG") is string rngLog && rngLog != "")
        {
            TracingTwister.Open(rngLog);
            typeof(Paris.ParisMath).GetField("_random", All).SetValue(null, new TracingTwister(seed));
        }
        // (the game's startup loads these: Paris.Initialize)
        if (Paris.Game.System.Progression.PowerLevelList.Singleton == null) Paris.Game.System.Progression.PowerLevelList.Load();
        if (Paris.Game.System.SurvivalDimensionList.Singleton == null) Paris.Game.System.SurvivalDimensionList.Load();
        if (Paris.Game.System.SurvivalWaveList.Singleton == null) Paris.Game.System.SurvivalWaveList.Load();
        if (Paris.Game.System.Progression.SurvivalPowerLevelList.Singleton == null) Paris.Game.System.Progression.SurvivalPowerLevelList.Load();
        var gameInfo = Paris.Game.GameInfo.Singleton;
        gameInfo.GameMode = Paris.Game.GameMode.Survival;
        new Paris.System.Input.InputManager().Init();
        // (the game's startup sets these up: Paris.StartInit / Initialize. Localization and the asset packs for MainHUD's
        // pause menu options; no packs loaded: English only)
        Paris.Engine.System.Localisation.LocManager.Singleton.Init(Paris.Game.Data.LocData.LANGUAGES, Paris.Game.Data.LocData.LANGUAGES_NAMES,
            Paris.Game.Data.LocData.LANGUAGES_LOCALES);
        if (Paris.Engine.System.AssetPacks.AssetPackManager.Singleton == null) Paris.Engine.System.AssetPacks.AssetPackManager.Create();
        inputActions = new Paris.System.Input.InputActionManager();
        inputActions.Load(Paris.Engine.Data.EngineSettings.Singleton.ActionSets);
        inputActions.Init();
        inputActions.Reset();
        controller = new PlayerTrace.ScriptedController();
        controller.Reset();
        var info = new Paris.Game.System.GamePlayerInfo(ParisInputType.Controller1, 0, controller, null);
        info.Reset();
        var characters = Paris.Game.System.CharacterManager.Singleton.Characters;
        info.SelectedCharacter = (byte)characters.FindIndex(c => string.Equals(c.ActorTemplate, @"Player\" + character, StringComparison.OrdinalIgnoreCase));
        var save = new Paris.Game.SaveGame(0);
        Paris.Engine.StatsManagerBase.Singleton.CanUpdateStats = false;
        var stats = new List<Paris.Engine.Stat>();
        for (int i = 0; i < 64; i++) stats.Add(new Paris.Engine.Stat("stat" + i, Paris.Engine.StatType.Int));
        typeof(Paris.Engine.Save.StatsAchievementsSave).GetField("_stats", All).SetValue(save, stats);
        // SCNCRYSTALS=a,b,c,d,e,f: the hero's survival crystals per dimension (its survival power level)
        if (Environment.GetEnvironmentVariable("SCNCRYSTALS") is string cr && cr != "")
        {
            var parts = cr.Split(',');
            for (int i = 0; i < parts.Length && i < 6; i++) save.Heroes[info.SelectedCharacter].SurvivalCrystals[i] = byte.Parse(parts[i]);
        }
        info.Save = save;
        var pm = Paris.Engine.System.PlayerManager.Singleton;
        var survivalInfos = (IList)typeof(Paris.Engine.System.PlayerManager).GetField("_playerInfo", All).GetValue(pm);
        survivalInfos.Add(info);
        _players.Clear();
        _players.Add((controller, info));
        // SCNCOOP=<characters, comma separated>: more players (P2, P3...) as for stages, each with its own save (its
        // hero's crystals: SCNCRYSTALS<n>=a,b,c,d,e,f, n = the player's number, 2 for P2)
        if (Environment.GetEnvironmentVariable("SCNCOOP") is string coop && coop != "")
        {
            foreach (string extra in coop.Split(','))
            {
                byte id = (byte)_players.Count;
                var c = new PlayerTrace.ScriptedController();
                c.Reset();
                var extraInfo = new Paris.Game.System.GamePlayerInfo((ParisInputType)id, id, c, null);
                extraInfo.Reset();
                int pick = characters.FindIndex(ch => string.Equals(ch.ActorTemplate, @"Player\" + extra, StringComparison.OrdinalIgnoreCase));
                if (pick < 0)
                    throw new ArgumentException("SCNCOOP: no character " + extra);
                extraInfo.SelectedCharacter = (byte)pick;
                var extraSave = new Paris.Game.SaveGame(id);
                var extraStats = new List<Paris.Engine.Stat>();
                for (int i = 0; i < 64; i++) extraStats.Add(new Paris.Engine.Stat("stat" + i, Paris.Engine.StatType.Int));
                typeof(Paris.Engine.Save.StatsAchievementsSave).GetField("_stats", All).SetValue(extraSave, extraStats);
                if (Environment.GetEnvironmentVariable("SCNCRYSTALS" + (id + 1)) is string ecr && ecr != "")
                {
                    var parts = ecr.Split(',');
                    for (int i = 0; i < parts.Length && i < 6; i++) extraSave.Heroes[pick].SurvivalCrystals[i] = byte.Parse(parts[i]);
                }
                extraInfo.Save = extraSave;
                survivalInfos.Add(extraInfo);
                _players.Add((c, extraInfo));
            }
            Console.WriteLine($"co-op: {string.Join(", ", _players.Select(p => characters[p.info.SelectedCharacter].ActorTemplate))} (EngineSettings.MaxPlayers {Paris.Engine.Data.EngineSettings.Singleton.MaxPlayers})");
        }
        static object Unfocused(Type t)
        {
            var o = System.Runtime.CompilerServices.RuntimeHelpers.GetUninitializedObject(t);
            var fsm = new Paris.System.FSM.FSM();
            fsm.AddState((step, dt) => { });
            fsm.SetState(0);
            typeof(Paris.Engine.Menu.MenuBase).GetField("_fsm", All).SetValue(o, fsm);
            return o;
        }
        // (the real multiplayer dash: MainHUD.Reset resets it. Its menu loaded, not focused)
        var dash = new Paris.Game.Menu.MultiplayerDash();
        dash.Init();
        typeof(Paris.Game.GameContextManager).GetField("_multiDash", All).SetValue(Paris.Engine.Context.ContextManager.Singleton, dash);
        dash.Reset();
        typeof(Paris.Engine.System.DLC.DLCManager).GetField("_singleton", All).SetValue(null,
            Unfocused(typeof(Paris.Game.System.DLC.GameDLCManager)));
        // The wave randomizer, seeded
        var survival = gameInfo.SurvivalInfo;
        survival.WaveRandomizer = Environment.GetEnvironmentVariable("SCNWAVERNG") is string waveLog && waveLog != ""
            ? new TracingTwister(waveSeed, waveLog) : new Paris.MersenneTwister(waveSeed);
        // SCNSKIPLEVEL=<n>: SurvivalInfo.SkipToLevel (the dimension skip menu's: the run from that level)
        if (int.TryParse(Environment.GetEnvironmentVariable("SCNSKIPLEVEL"), out int skipLevel) && skipLevel > 1)
            survival.SkipToLevel = skipLevel;
        // CharacterSelect.StartSurvival (and LaunchGame's: no intro, the oracle skips its cutscene)
        gameInfo.StartSurvival();
        if (!string.IsNullOrEmpty(dimension))
        {
            var d = Paris.Game.System.SurvivalDimensionList.Singleton.GetDimensionByName(dimension);
            if (d == null) throw new ArgumentException("no dimension " + dimension);
            survival.CurrentDimension = d;
            if (!survival.DimensionsVisited.Contains(d)) survival.DimensionsVisited.Add(d);
        }
        Console.WriteLine($"survival: {characters[info.SelectedCharacter].ActorTemplate}, dimension {survival.CurrentDimension?.Name}, level {survival.Level}, seeds {seed}/{waveSeed}");
        // The context as ContextManager.LoadContext makes it: current, then Init (the manager loads the dimension)
        var cm = Paris.Engine.Context.ContextManager.Singleton;
        // (ContextManager.Init's popup: MainHUD asks whether it's showing)
        if (cm.Popup == null)
        {
            var popup = new Paris.Engine.System.Popup();
            popup.Init();
            popup.Reset();
            typeof(Paris.Engine.Context.ContextManager).GetField("_popup", All).SetValue(cm, popup);
        }
        var context = new Paris.Game.System.SurvivalContext();
        var infoType = typeof(Paris.Engine.Context.ContextManager).GetNestedType("ContextInfo", All);
        var ci = Activator.CreateInstance(infoType, true);
        infoType.GetField("Context").SetValue(ci, context);
        infoType.GetField("Content").SetValue(ci, cm.GlobalContentManager);
        infoType.GetField("Path").SetValue(ci, typeof(Paris.Game.System.SurvivalContext).AssemblyQualifiedName);
        ((IList)typeof(Paris.Engine.Context.ContextManager).GetField("_contextInfo", All).GetValue(cm)).Add(ci);
        Paris.Engine.Audio.AudioManager.Singleton.Init();
        context.Init();
        return context;
    }

    // Survival mode run headless (TMNTExtract <game> survival <Character> <out.scn> <frames> <seed> <waveSeed>), every
    // frame recorded as the stage oracle does plus the survival manager's state. ContextManager.Tick is reproduced
    // (its fade, a context switch's fade out, the switch, the frames it skips), with the loading done in place as when
    // ContextManager.ThreadedLoad is off (the game's -nothread option): TravelToDimension's next dimension is a new
    // SurvivalContext. The run stops when the game leaves survival (the results, the main menu).
    // SCNDIMENSION=<name>: the first dimension (else the game's pick). SCNLIVES as for stages.
    public static void RunSurvival(string contentDir, string character, string outPath, int frames, int seed, int waveSeed)
    {
        var context = SetupSurvival(seed, waveSeed, character, Environment.GetEnvironmentVariable("SCNDIMENSION"), out var controller, out var inputActions);
        var cm = Paris.Engine.Context.ContextManager.Singleton;
        var cmType = typeof(Paris.Engine.Context.ContextManager);
        var fade = (Paris.Engine.Graphics.FadeFX)cmType.GetField("_fadeFX", All).GetValue(cm);
        var loadingStateField = cmType.GetField("_loadingState", All);
        var requestFadeOutField = cmType.GetField("_requestFadeOut", All);
        var nextContextField = cmType.GetField("_nextContext", All);
        var stateType = loadingStateField.FieldType;
        object LS(string n) => Enum.Parse(stateType, n);
        string LoadingState() => loadingStateField.GetValue(cm).ToString();
        bool justDoneLoading = false;
        // The context switch's end, as SwitchToContext(next, add) does it with ThreadedLoad off: LoadContext (Init, Reset,
        // Load), DoneLoading (StartContextFadeIn, RequestFadeIn 0.3, ContextLoaded), StartContextFadeIn again.
        void DoneLoading(Paris.Engine.Context.Context ctx)
        {
            justDoneLoading = true;
            loadingStateField.SetValue(cm, LS("FadeIn"));
            ctx.ContextFadeIn();
            cm.RequestFadeIn(0.3f);
            Paris.Engine.Messaging.MessageSystem.Singleton.SendMessage(null, 13, null, sendOverNetwork: false, reliable: false);
            loadingStateField.SetValue(cm, LS("FadeIn"));
            ctx.ContextFadeIn();
        }
        // (the game came from character select's 1 s fade to black: faded out when the context loads)
        fade.StartFade(0f, Color.Black);
        requestFadeOutField.SetValue(cm, false);
        context.Reset();
        context.Load();
        DoneLoading(context);
        bool ended = false;
        // One frame of ContextManager.Tick (minus its UI: messages, the saving icon, popups, the loading animation)
        void ContextTick(float dt)
        {
            Paris.CheatManager.Singleton.Tick(dt);
            if (justDoneLoading)
            {
                justDoneLoading = false;
                return;
            }
            if (fade.FadeStateChanged)
            {
                if (fade.Fadestate == Paris.Engine.Graphics.FadeState.FadedOut)
                {
                    if (!(bool)requestFadeOutField.GetValue(cm) && LoadingState() == "FadeOut")
                    {
                        string next = (string)nextContextField.GetValue(cm);
                        if (next != typeof(Paris.Game.System.SurvivalContext).AssemblyQualifiedName)
                        {
                            Console.WriteLine($"left survival for {next.Split(',')[0]}");
                            ended = true;
                            return;
                        }
                        // (the new context's setup draws labeled as a setup's: frame -2 - this frame, which the port's
                        // scene test takes while it loads the next dimension, as it does the first's)
                        int switchFrame = TracingTwister.Frame;
                        TracingTwister.Frame = -2 - switchFrame;
                        Paris.Engine.System.PlayerManager.Singleton.ResetReady();
                        context.Uninit(); // (KillCurrentContext)
                        context = new Paris.Game.System.SurvivalContext();
                        var infos = (IList)cmType.GetField("_contextInfo", All).GetValue(cm);
                        var ci = infos[infos.Count - 1];
                        ci.GetType().GetField("Context").SetValue(ci, context);
                        context.Init();
                        context.Reset();
                        context.Load();
                        DoneLoading(context);
                        TracingTwister.Frame = switchFrame;
                        Console.WriteLine($"  dimension {Paris.Game.GameInfo.Singleton.SurvivalInfo.CurrentDimension?.Name} level {Paris.Game.GameInfo.Singleton.SurvivalInfo.Level}");
                    }
                }
                else if (fade.Fadestate == Paris.Engine.Graphics.FadeState.FadedIn)
                {
                    requestFadeOutField.SetValue(cm, false);
                    if (LoadingState() == "FadeIn")
                    {
                        loadingStateField.SetValue(cm, LS("None"));
                        return;
                    }
                }
            }
            fade.Tick(dt);
            if (LoadingState() != "FadeOut")
                context.Tick(dt);
        }
        const float dt = 1f / 60f;
        // (a bot per player, P1's on the run's seed as before co-op)
        var bots = _players.Select((p, i) => new Bot(i == 0 ? seed : seed + 7919 * i, i)).ToList();
        var recorder = new Recorder();
        long waveDraws = 0;
        int lastWaveMti = -1;
        recorder.Extra = () =>
        {
            var m = context.Manager;
            // (the wave randomizer's draws, as the recorder counts the global one's)
            int wmti = (int)typeof(Paris.MersenneTwister).GetField("_mti", All).GetValue(Paris.Game.GameInfo.Singleton.SurvivalInfo.WaveRandomizer);
            if (lastWaveMti >= 0) waveDraws += ((wmti - lastWaveMti) % 624 + 624) % 624;
            lastWaveMti = wmti;
            var info = Paris.Game.GameInfo.Singleton.SurvivalInfo;
            var mfsm = (Paris.System.FSM.FSM)typeof(Paris.Game.System.SurvivalManager).GetField("_fsm", All).GetValue(m);
            var dims = Paris.Game.System.SurvivalDimensionList.Singleton.Items;
            var row = new List<float> { mfsm.CurrentState, info.WaveCount, info.ArenaCount, info.CrystalShardCount, info.CrystalShardsRequired,
                info.Level, (int)info.ActiveModifier, dims.IndexOf(info.CurrentDimension), (int)fade.Fadestate,
                (int)Enum.Parse(stateType, LoadingState()), (float)typeof(Paris.Game.System.SurvivalManager).GetField("_timer", All).GetValue(m),
                waveDraws };
            // SCNHUDDEBUG=1: the HUD's crystal meter icon and its first reward shards (visible, x, y), after the base row
            if (Environment.GetEnvironmentVariable("SCNHUDDEBUG") == "1" && Paris.Engine.Scene.Scene2d.Active?.HUD is Paris.Game.HUD.MainHUD hud)
            {
                var icon = (Paris.Engine.Menu.Control.AnimatedObjectControl)typeof(Paris.Game.HUD.MainHUD).GetField("_crystalShardsIcon", All).GetValue(hud);
                var shards = (System.Collections.IList)typeof(Paris.Game.HUD.MainHUD).GetField("_crystalShardRewardControls", All).GetValue(hud);
                row.Add(icon.Position.X); row.Add(icon.Position.Y);
                for (int i = 0; i < 4 && i < shards.Count; i++)
                {
                    var sc = (Paris.Engine.Menu.Control.AnimatedObjectControl)shards[i];
                    row.Add(sc.Visible ? 1 : 0); row.Add(sc.Position.X); row.Add(sc.Position.Y);
                }
            }
            return row.ToArray();
        };
        var prevHeld = new int[_players.Count];
        var prevDigital = new Vector2[_players.Count];
        var livesSet = new bool[_players.Count];
        int lastState = -1, lastPlayerState = -1, lastHighest = -1;
        string lastVotes = "";
        string lastPerks = "";
        // (SCNREALAUDIO=1: the sounds on the audio thread, as before; the run then isn't repeatable)
        if (Environment.GetEnvironmentVariable("SCNREALAUDIO") != "1")
            GameTimeAudio.Install();
        SpawnProbe.Install();
        for (int f = 0; f < frames && !ended; f++)
        {
            GameTimeAudio.Frame = f;
            SpawnProbe.Frame = f;
            var scene = Scene2d.Active;
            // (each player's object: one player, the first player object, as before co-op; with more, its info's)
            Paris.Game.Actor.Player PlayerOf(int i) => _players.Count == 1
                ? scene?.GetGameObjectsOfType<Paris.Game.Actor.Player>().Cast<Paris.Game.Actor.Player>().FirstOrDefault()
                : scene?.GetGameObjectsOfType<Paris.Game.Actor.Player>().Cast<Paris.Game.Actor.Player>()
                    .FirstOrDefault(p => p.GamePInfo == _players[i].info);
            var player = PlayerOf(0);
            for (int i = 0; i < _players.Count; i++)
            {
                var pi = i == 0 ? player : PlayerOf(i);
                var c = _players[i].controller;
                // (SCNLIVES: one number for every player, or one a player, comma separated)
                int lives = PlayerKnob("SCNLIVES", i);
                if (lives < 0 && int.TryParse(Environment.GetEnvironmentVariable("SCNLIVES"), out int all)) lives = all;
                if (!livesSet[i] && lives >= 0 && pi?.GamePInfo != null)
                {
                    pi.GamePInfo.Lives = lives;
                    livesSet[i] = true;
                }
                var (dir, held) = bots[i].Next(scene, pi);
                c.Analog = c.AnalogPressed = Vector2.Zero;
                c.Digital = dir;
                c.DigitalPressed = new Vector2(dir.X != 0 && dir.X != prevDigital[i].X ? dir.X : 0,
                                               dir.Y != 0 && dir.Y != prevDigital[i].Y ? dir.Y : 0);
                c.Held = held;
                c.Pressed = held & ~prevHeld[i];
                prevHeld[i] = held;
                prevDigital[i] = dir;
            }
            Paris.System.Input.InputManager.Singleton.Tick(dt);
            inputActions.Tick(dt);
            try { ContextTick(dt); }
            catch (Exception e)
            {
                Console.WriteLine($"stopped at frame {f}: {e.GetType().Name} in {e.TargetSite?.DeclaringType?.Name}.{e.TargetSite?.Name}");
                if (Environment.GetEnvironmentVariable("SCNSTACK") == "1") Console.WriteLine(e);
                break;
            }
            if (ended) break;
            Paris.Engine.System.PlayerManager.Singleton.Tick(dt);
            Paris.Engine.Audio.AudioManager.Singleton.Tick(dt, true);
            Paris.Game.GameInfo.Singleton.Tick(dt);
            // SCNCREATOR=<name part> SCNCREATORF=<frame>: those objects' Creator, type and pool flag that frame
            if (Environment.GetEnvironmentVariable("SCNCREATOR") is string crName && int.TryParse(Environment.GetEnvironmentVariable("SCNCREATORF"), out int crf) && f == crf)
                foreach (var g in Scene2d.Active.GameObject2dList)
                    if (g.GameObject is Paris.Engine.GameObject2d go && go.Name != null && go.Name.Contains(crName))
                        Console.WriteLine($"  f{f} CREATOR {go.Name} {go.GetType().Name} active {go.Active} pool {go.PoolObject} creator {go.Creator?.Name} ({go.Creator?.GetType().Name}) id {go.Id}");
            // SCNINFO=<frame>[,<frame>...]: the SurvivalInfo's perk stamps, last perk arena, arena count, Ultra Rad players
            if (Environment.GetEnvironmentVariable("SCNINFO") is string infoFrames && infoFrames.Split(',').Contains(f.ToString()))
            {
                var si = Paris.Game.GameInfo.Singleton.SurvivalInfo;
                Console.WriteLine($"  f{f} INFO arena {si.ArenaCount} lastPerks {si.LastArenaPerks} stamps [{string.Join(",", si.PerkStartingArenaStamp.Select(x => x?.ToString() ?? "-"))}] ultraRad [{string.Join(",", si.PlayerIDUltraRadActive)}] lastPizza {si.LastArenaPartyPizza}");
                // (each player's mutation: loaded/active indices, applied, and its status effects)
                foreach (var g in Scene2d.Active.GameObject2dList)
                    if (g.GameObject is Paris.Game.Actor.Player pl)
                    {
                        var gpi = pl.GamePInfo;
                        var fx = new List<string>();
                        for (int k = 0; k < (int)Paris.Game.Actor.Player.StatusEffectTypes.Count; k++)
                            if (pl.HasStatusEffect((Paris.Game.Actor.Player.StatusEffectTypes)k)) fx.Add(((Paris.Game.Actor.Player.StatusEffectTypes)k).ToString());
                        var msm = typeof(Paris.Game.Actor.Player).GetProperty("MovementSpeedMultiplier", All)?.GetValue(pl);
                        Console.WriteLine($"  f{f} PLAYER {pl.Name} active {pl.Active} loadedMut {gpi?.LoadedMutationIndex} activeMut {gpi?.ActiveMutationIndex} applied {pl.IsMutationApplied} effects [{string.Join(",", fx)}] speedMul {msm} combo {pl.ComboPoints} hp {pl.HP}");
                    }
            }
            // SCNPICK=<first frame> SCNPICKN=<count>: the active pickups' state, target player, position (and the players')
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNPICK"), out int pkf) && f >= pkf &&
                f < pkf + (int.TryParse(Environment.GetEnvironmentVariable("SCNPICKN"), out int pkn) ? pkn : 10))
                foreach (var g in Scene2d.Active.GameObject2dList)
                    if (g.GameObject is Paris.Game.Actor.Pickup pk && pk.Active)
                    {
                        int pst = -1;
                        for (var t = pk.GetType(); t != null && pst < 0; t = t.BaseType)
                            if (t.GetField("_fsm", All | BindingFlags.DeclaredOnly)?.GetValue(pk) is Paris.System.FSM.FSM pfsm) pst = pfsm.CurrentState;
                        var tp = typeof(Paris.Game.Actor.Pickup).GetField("_targetPlayer", All)?.GetValue(pk) as Paris.Game.Actor.Player;
                        if (pk.BodyComponent is Paris.Engine.Physic.RigidBody pb)
                            Console.WriteLine($"     layer {Scene2d.Active.Playfield.CollisionLayer.Width}x{Scene2d.Active.Playfield.CollisionLayer.Height} tile {Scene2d.Active.Playfield.CollisionLayer.TileScale} pftype {typeof(Paris.Engine.Physic.RigidBody).GetField("_playfieldCollisionType", All)?.GetValue(pb)} body floor {pb.FloorHeight} cam {pb.CameraCollision} pf {pb.PlayfieldCollision} inter {pb.IntermediatePosition} prev {pb.PreviousPosition} spd {pb.Displacement.Speed} mask {pb.CollisionMask} bx {pb.CollideWithBoundaryX} by {pb.CollideWithBoundaryY}");
                        Console.WriteLine($"  f{f} PICK {pk.Name} state {pst} target {(tp == null ? -1 : tp.GamePInfo.PlayerID)} pos {pk.Position} players " +
                            string.Join(" ", Scene2d.Active.Players.Values.Cast<Paris.Game.Actor.Player>().Select(p => $"{p.GamePInfo.PlayerID}:{p.Position} st {((Paris.System.FSM.FSM)typeof(Paris.Game.Actor.Character).BaseType.GetField("_fsm", All)?.GetValue(p))?.CurrentState}")));
                    }
            // SCNENEMY=<name part> SCNENEMYF=<first frame> SCNENEMYN=<count>: those enemies' target, seek destination, state
            if (Environment.GetEnvironmentVariable("SCNENEMY") is string enName && int.TryParse(Environment.GetEnvironmentVariable("SCNENEMYF"), out int enf) &&
                f >= enf && f < enf + (int.TryParse(Environment.GetEnvironmentVariable("SCNENEMYN"), out int enn) ? enn : 10))
                foreach (var g in Scene2d.Active.GameObject2dList)
                    if (g.GameObject is Paris.Game.Actor.Enemy en && en.Name != null && en.Name.Contains(enName) && en.Active)
                    {
                        int est = -1;
                        for (var t = en.GetType(); t != null && est < 0; t = t.BaseType)
                            if (t.GetField("_fsm", All | BindingFlags.DeclaredOnly)?.GetValue(en) is Paris.System.FSM.FSM efsm) est = efsm.CurrentState;
                        Console.WriteLine($"  f{f} ENEMY {en.Name} target {(en.Target == null ? -1 : en.Target.GamePInfo.PlayerID)} seek {(en.SeekDestination.HasValue ? en.SeekDestination.Value.ToString() : "-")} pos {en.Position} state {est} anim {en.Animator.CurrentAnimationName}" +
                            " players " + string.Join(" ", Scene2d.Active.Players.Values.Cast<Paris.Game.Actor.Player>().Select(p => $"{p.GamePInfo.PlayerID}:{p.Position.X:R},{p.Position.Y:R} dead {p.IsDead} ko {p.IsInStateKO} full {p.CombatRing.IsFull}")));
                    }
            // SCNRECT=<name part> SCNRECTF=<first frame> SCNRECTN=<count>: those characters' frame rects (local), their
            // equipment's, and the camera's screen zone
            if (Environment.GetEnvironmentVariable("SCNRECT") is string rectName && int.TryParse(Environment.GetEnvironmentVariable("SCNRECTF"), out int rf) &&
                f >= rf && f < rf + (int.TryParse(Environment.GetEnvironmentVariable("SCNRECTN"), out int rn) ? rn : 3))
                foreach (var g in Scene2d.Active.GameObject2dList)
                    if (g.GameObject is Paris.Game.Actor.Character rc && rc.Name != null && rc.Name.Contains(rectName) && rc.Active)
                    {
                        var eq = (Paris.Engine.Graphics.Animations.AnimatedObject2d)typeof(Paris.Game.Actor.Character).GetField("_equipmentAnimator", All).GetValue(rc);
                        Console.WriteLine($"  f{f} RECT {rc.Name} anim {rc.Animator.CurrentAnimationName}:{rc.Animator.CurrentFrameID} rect {rc.Animator.GetCurrentFrameRect(global: false)} flip {rc.HorizontalFlipped} equip {(eq == null ? "-" : $"{eq.Visible} {eq.CurrentAnimationName}:{eq.CurrentFrameID} {eq.GetCurrentFrameRect(global: false)} flip {eq.HorizontalFlipped}")} zone {Scene2d.Active.CurrentCamera.GetScreenZone()} pos {rc.Position}");
                        var bc = rc.BodyComponent;
                        Console.WriteLine($"     startJump {typeof(Paris.Game.Actor.Character).GetField("_startingJumpHeight", All)?.GetValue(rc)}");
                        Console.WriteLine($"     body {bc.Enabled} passive {bc.PlayfieldPassiveSpeed} affected {bc.IsAffectedByPlayfieldPassiveSpeed} spd {bc.Displacement.Speed} max {bc.Displacement.MaxSpeed} acc {bc.Displacement.Acceleration} type {rc.GetType().Name} inter {bc.IntermediatePosition} prev {bc.PreviousPosition} movedByTick {bc.IsMovedByTick} bx {bc.CollideWithBoundaryX} pfc {bc.PlayfieldCollision} mask {bc.CollisionMask} camoff {bc.CameraBoundsOffsetHorizontal} camcol {bc.CameraCollision} box {bc.CollisionRect} tiles {bc.CollideWithTiles}");
                    }
            // SCNEMWATCH=<pool index>: each change of that global particle emitter (active, system, entries' last angles)
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNEMWATCH"), out int emw))
            {
                var poolObj = typeof(Paris.Engine.Graphics.ParticleSystem).GetField("_globalEmitterPool", All).GetValue(null);
                var epool = (IList)poolObj.GetType().GetField("_pooledObjects", All).GetValue(poolObj);
                if (emw < epool.Count)
                {
                    var e = epool[emw];
                    var et = e.GetType();
                    var ents = (IList)et.GetField("_entries", All).GetValue(e);
                    var la = new List<string>();
                    foreach (var en in ents)
                        la.Add(((Paris.Engine.Graphics.ParticleInstanceEntry)en).LastAngle?.ToString() ?? "null");
                    var sys = et.GetProperty("System", All)?.GetValue(e) ?? et.GetField("System", All)?.GetValue(e);
                    var pat = et.GetProperty("Pattern", All)?.GetValue(e) ?? et.GetField("Pattern", All)?.GetValue(e);
                    string s = $"active {((Paris.Engine.System.Utilities.IPoolable)e).Active} sys {sys?.GetHashCode()} pattern {pat} last {string.Join("/", la)} pool {epool.Count}";
                    if (s != _emWatchLast) Console.WriteLine($"  f{f} EM#{emw} {s}");
                    _emWatchLast = s;
                }
            }
            // SCNFX=<first frame> SCNFXN=<count>: the particle effects alive over those frames (with their emitters' ages)
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNFX"), out int sfx) && f >= sfx &&
                f < sfx + (int.TryParse(Environment.GetEnvironmentVariable("SCNFXN"), out int sfxN) ? sfxN : 6))
                foreach (var go in Scene2d.Active.GameObject2dList.Select(g => g.GameObject))
                    if (go is Paris.Engine.Graphics.ParticleFX pfx && pfx.Active)
                    {
                        var insts = (IList)typeof(Paris.Engine.Graphics.ParticleFX).GetField("_particleSystemInstances", All).GetValue(pfx);
                        var parts = new List<string>();
                        foreach (var inst in insts)
                        {
                            var ps = (Paris.Engine.Graphics.ParticleSystem)inst.GetType().GetField("ParticleSystem").GetValue(inst);
                            var em = (IList)typeof(Paris.Engine.Graphics.ParticleSystem).GetField("_emitters", All).GetValue(ps);
                            var pt = (IList)typeof(Paris.Engine.Graphics.ParticleSystem).GetField("_particles", All).GetValue(ps);
                            var ages = new List<string>();
                            var epool = (IList)typeof(Paris.Engine.Graphics.ParticleSystem).GetField("_globalEmitterPool", All).GetValue(null)
                                .GetType().GetField("_pooledObjects", All).GetValue(typeof(Paris.Engine.Graphics.ParticleSystem).GetField("_globalEmitterPool", All).GetValue(null));
                            foreach (var e in em)
                            {
                                var ents = (IList)e.GetType().GetField("_entries", All).GetValue(e);
                                var la = new List<string>();
                                foreach (var en in ents)
                                    la.Add(((Paris.Engine.Graphics.ParticleInstanceEntry)en).LastAngle?.ToString() ?? "null");
                                ages.Add(((float)e.GetType().GetField("_timeAlive", All).GetValue(e)).ToString("F4") + $" #{epool.IndexOf(e)} last {string.Join("/", la)}");
                            }
                            parts.Add($"em {em.Count} [{string.Join(",", ages)}] pt {pt.Count}");
                        }
                        Console.WriteLine($"  f{f} PFX {pfx.Name} {string.Join("; ", parts)} pos {pfx.Position}");
                    }
            // The frame's Render (skipped while faded out), for what the logic reads back from it: PlayerMutation.Render
            // is the only place (past its Reset) that faces the mutation's animator the player's way, and its attack and
            // vulnerability boxes are that animator's.
            if (fade.Fadestate != Paris.Engine.Graphics.FadeState.FadedOut && Scene2d.Active != null && Environment.GetEnvironmentVariable("SCNNOMUTRENDER") != "1")
                foreach (var g in Scene2d.Active.GameObject2dList)
                    if (g.GameObject is Paris.Game.Actor.Player pl && pl.Active && pl.Initialized && Scene2d.Active.ShouldProcessGameObject(pl) &&
                        (bool)typeof(Paris.Game.Actor.Player).GetProperty("ShouldRenderMutation", All).GetValue(pl))
                    {
                        var an = pl.Mutation.Animator;
                        if (Environment.GetEnvironmentVariable("SCNMUTLOG") == "1" && (an.HorizontalFlipped != pl.HorizontalFlipped || f % 600 == 0))
                            Console.WriteLine($"  f{f} mutation render sync flip {an.HorizontalFlipped} -> {pl.HorizontalFlipped} applied {pl.IsMutationApplied}");
                        an.HorizontalFlipped = pl.HorizontalFlipped;
                        an.SetPosition(pl.Position + pl.AnimationOffset);
                    }
            recorder.Record(Scene2d.Active, _players.Select(p => p.controller).ToList());
            TracingTwister.Frame = f + 1;
            // (co-op: GameInfo.SurvivalHighestPlayerCount as it changes, and the portals' votes)
            if (_players.Count > 1)
            {
                int highest = Paris.Game.GameInfo.Singleton.SurvivalHighestPlayerCount;
                if (highest != lastHighest)
                    Console.WriteLine($"  f{f} HIGHEST {highest}");
                lastHighest = highest;
                string votes = string.Join(" ", Scene2d.Active.GetGameObjectsOfType<Paris.Game.Actor.SurvivalPortal>().Cast<Paris.Game.Actor.SurvivalPortal>()
                    .Where(sp => sp.Votes.Count > 0).Select(sp => $"{sp.Name}:{string.Join(",", sp.Votes.Select(v => v.PlayerID))}"));
                if (votes != lastVotes)
                    Console.WriteLine($"  f{f} VOTES {votes} canVote {string.Join(",", _players.Select(p => p.info.CanVote ? 1 : 0))} lives {string.Join(",", _players.Select(p => p.info.Lives))}");
                lastVotes = votes;
            }
            var mfsm =(Paris.System.FSM.FSM)typeof(Paris.Game.System.SurvivalManager).GetField("_fsm", All).GetValue(context.Manager);
            if (mfsm.CurrentState != lastState)
            {
                var info = Paris.Game.GameInfo.Singleton.SurvivalInfo;
                Console.WriteLine($"  f{f} survival {(Paris.Game.System.SurvivalManager.State)mfsm.CurrentState} wave {info.WaveCount} arena {info.ArenaCount} crystals {info.CrystalShardCount}/{info.CrystalShardsRequired} level {info.Level} modifier {info.ActiveModifier} wave {context.Manager.CurrentWave?.ScenePath.Split('\\').Last()} hp {player?.HP} lives {player?.LifeCount}" +
                    (_players.Count > 1 ? $" P2 hp {_players[1].info.HP} lives {_players[1].info.Lives} in {Scene2d.Active.HasPlayer(_players[1].info)}" : ""));
                lastState = mfsm.CurrentState;
            }
            // (the player's perks as they change, and each Trickster teleport: StateTeleportRandom 87)
            if (player != null)
            {
                var fx = new List<string>();
                for (int k = (int)Paris.Game.Actor.Player.StatusEffectTypes.Vampire; k < (int)Paris.Game.Actor.Player.StatusEffectTypes.Count; k++)
                    if (player.HasStatusEffect((Paris.Game.Actor.Player.StatusEffectTypes)k)) fx.Add(((Paris.Game.Actor.Player.StatusEffectTypes)k).ToString());
                string perks = string.Join(",", fx);
                if (perks != lastPerks)
                    Console.WriteLine($"  f{f} PERKS [{perks}]");
                lastPerks = perks;
                int pstate = ((Paris.System.FSM.FSM)typeof(Paris.Game.Actor.Player).GetField("_fsm", All).GetValue(player)).CurrentState;
                if (pstate == 87 && lastPlayerState != 87)
                    Console.WriteLine($"  f{f} TELEPORT");
                lastPlayerState = pstate;
            }
        }
        recorder.Write(outPath, Vector3.Zero);
        TracingTwister.Close();
    }

    static int _lastScore = -1;

    static void RunInner(string contentDir, int stageIndex, string character, Vector3 forcedSpawn, string outPath,
        int frames, int seed)
    {
        var stage = SetupStage(stageIndex, character, forcedSpawn, seed, out var controller, out var inputActions);

        const float dt = 1f / 60f;
        // (a bot per player: P1's on the run's seed, as before co-op; each other one on its own)
        var bots = _players.Select((p, i) => new Bot(i == 0 ? seed : seed + 7919 * i, i)).ToList();
        var recorder = new Recorder();
        var prevHeld = new int[_players.Count];
        var prevDigital = new Vector2[_players.Count];
        bool flick = Environment.GetEnvironmentVariable("SCNFLICK") == "1";
        var livesSet = new bool[_players.Count];
        // (SCNCHG: f -1 is the state the frames start from)
        void LogChanges(int f)
        {
        if (Environment.GetEnvironmentVariable("SCNCHG") is string chg && chg != "")
            foreach (var go in Scene2d.Active.GameObject2dList.Select(g => g.GameObject))
            {
                if (go.Name == null || !chg.Split(',').Any(part => go.Name.Contains(part))) continue;
                string st = $"active {go.Active} vis {go.IsVisibleOnScreen}";
                if (Environment.GetEnvironmentVariable("SCNCHGANIM") == "1" && go.GetType().GetProperty("Animator")?.GetValue(go) is Paris.Engine.Graphics.Animations.AnimatedObject2d ago)
                    st += $" anim {ago.CurrentAnimationName}:{ago.CurrentFrameID} vis {ago.Visible} paused {ago.Paused}";
                if (go is Paris.Engine.Scene.GameCamera2d gc) st += $" force {gc.ForceReset} pos {gc.Position}";
                for (var t = go.GetType(); t != null; t = t.BaseType)
                {
                    var ff = t.GetField("_fsm", All | BindingFlags.DeclaredOnly);
                    if (ff != null && ff.GetValue(go) is Paris.System.FSM.FSM fsm) { st += $" fsm {fsm.CurrentState}"; break; }
                }
                if (go is Paris.Engine.Graphics.ParticleFX cpfx)
                {
                    var insts = (IList)typeof(Paris.Engine.Graphics.ParticleFX).GetField("_particleSystemInstances", All).GetValue(cpfx);
                    foreach (var inst in insts)
                    {
                        var ps = (Paris.Engine.Graphics.ParticleSystem)inst.GetType().GetField("ParticleSystem").GetValue(inst);
                        var em = (IList)typeof(Paris.Engine.Graphics.ParticleSystem).GetField("_emitters", All).GetValue(ps);
                        var pt = (IList)typeof(Paris.Engine.Graphics.ParticleSystem).GetField("_particles", All).GetValue(ps);
                        st += $" em {em.Count} pt {pt.Count > 0}";
                        foreach (var e in em) st += $" stopped {((Paris.Engine.Graphics.ParticleEmitter)e).Stopped}";
                    }
                }
                if (!_chgState.TryGetValue(go, out var prev) || prev != st)
                {
                    Console.WriteLine($"  f{f} CHG {go.Name} {st}");
                    _chgState[go] = st;
                }
            }
        }
        LogChanges(-1);
        AwardProbe.Install();
        for (int f = 0; f < frames; f++)
        {
            AwardProbe.Frame = f;
            var scene = Scene2d.Active;
            // (each player's object: one player, the first player object, as before co-op; with more, its info's)
            Paris.Game.Actor.Player PlayerOf(int i) => _players.Count == 1
                ? scene.GetGameObjectsOfType<Paris.Game.Actor.Player>().Cast<Paris.Game.Actor.Player>().FirstOrDefault()
                : scene.GetGameObjectsOfType<Paris.Game.Actor.Player>().Cast<Paris.Game.Actor.Player>()
                    .FirstOrDefault(p => p.GamePInfo == _players[i].info);
            var player = PlayerOf(0);
            for (int i = 0; i < _players.Count; i++)
            {
                var pi = i == 0 ? player : PlayerOf(i);
                var c = _players[i].controller;
                // SCNNP=1: the player always has a ninja power stack (set straight in its player info; the port's
                // scene test does the same), to exercise specials.
                if (Environment.GetEnvironmentVariable("SCNNP") == "1" && pi?.GamePInfo != null && pi.GamePInfo.NPStacks == 0)
                    pi.GamePInfo.NPStacks = 1;
                // SCNLIVES=<n>: the player's lives set to n once it's there (the port's scene test does the same), so
                // a weak bot still reaches the end of a hard stage.
                if (!livesSet[i] && int.TryParse(Environment.GetEnvironmentVariable("SCNLIVES"), out int lives) && pi?.GamePInfo != null)
                {
                    pi.GamePInfo.Lives = lives;
                    livesSet[i] = true;
                }
                var (dir, held) = bots[i].Next(scene, pi);
                // (SCNFLICK: every 2 s while moving across, the stick let go for a frame, pushed 3 and let go again: a flick)
                if (flick && dir.X != 0 && (f % 120 == 0 || f % 120 == 4))
                    dir = Vector2.Zero;
                var dirPressed = new Vector2(dir.X != 0 && dir.X != prevDigital[i].X ? dir.X : 0,
                                             dir.Y != 0 && dir.Y != prevDigital[i].Y ? dir.Y : 0);
                if (flick) // (SCNFLICK=1: the moves on the circle pad)
                {
                    c.Digital = c.DigitalPressed = Vector2.Zero;
                    c.Analog = dir;
                    c.AnalogPressed = dirPressed;
                }
                else
                {
                    c.Analog = c.AnalogPressed = Vector2.Zero;
                    c.Digital = dir;
                    c.DigitalPressed = dirPressed;
                }
                c.Held = held;
                c.Pressed = held & ~prevHeld[i];
                prevHeld[i] = held;
                prevDigital[i] = dir;
            }
            VehProbe(f, "start");
            // One fixed step of the game's main loop (Paris.Tick), in its order.
            Paris.System.Input.InputManager.Singleton.Tick(dt);
            inputActions.Tick(dt);
            // ContextManager.Tick during play (no loading, popups or fades): the cheat manager, then the
            // current context. (Its UI parts aren't set up here.)
            Paris.CheatManager.Singleton.Tick(dt);
            // ContextManager's screen fade (RequestFadeOut: ChromeDome's first-person attack waits on it)
            _contextFade ??= typeof(Paris.Engine.Context.ContextManager).GetField("_fadeFX", All).GetValue(Paris.Engine.Context.ContextManager.Singleton);
            _contextFade.GetType().GetMethod("Tick", new[] { typeof(float) }).Invoke(_contextFade, new object[] { dt });
            // The harness has no HUD or fonts: what needs them (the boss's level-complete screen, score popups)
            // throws. Keep the frames recorded so far.
            try { stage.Tick(dt); }
            catch (Exception e)
            {
                Console.WriteLine($"stopped at frame {f}: {e.GetType().Name} in {e.TargetSite?.DeclaringType?.Name}.{e.TargetSite?.Name}"); if (Environment.GetEnvironmentVariable("SCNSTACK") == "1") Console.WriteLine(e);
                if (Environment.GetEnvironmentVariable("SCNSTACK") == "1") Console.WriteLine(e.StackTrace);
                // The completion screen's tally and the score (the level complete rewards are in by now).
                var pl = Scene2d.Active?.GetGameObjectsOfType<Paris.Game.Actor.Player>().Cast<Paris.Game.Actor.Player>().FirstOrDefault();
                if (pl != null)
                    Console.WriteLine($"stats: time {Paris.Game.GameInfo.Singleton.TimeInStage:R} hits {pl.TotalHitCount} streak {pl.LongestStreak} kos {pl.EnemiesDefeated} score {pl.Score} lives {pl.LifeCount}");
                break;
            }
            Paris.Engine.System.PlayerManager.Singleton.Tick(dt);
            Paris.Engine.Audio.AudioManager.Singleton.Tick(dt, true);
            // (NetworkManager.Tick: connections and packets; nothing offline.)
            Paris.Game.GameInfo.Singleton.Tick(dt);
            // The frame's Render (skipped while the context is faded out), for what the game's logic reads back from
            // it: ChromeDome.Render places its first-person punch (whose attack boxes then hit) on the camera.
            if (Paris.Engine.Context.ContextManager.Singleton.Fadestate != Paris.Engine.Graphics.FadeState.FadedOut)
                foreach (var g in Scene2d.Active.GameObject2dList)
                    if (g.GameObject is Paris.Game.Actor.ChromeDome cd && cd.Active && cd.Initialized)
                    {
                        var t = typeof(Paris.Game.Actor.ChromeDome);
                        var hud = (Paris.Engine.Graphics.Animations.AnimatedObject2d)t.GetField("_firstPersonHUDAnimator", All).GetValue(cd);
                        if (!hud.Visible) continue;
                        var punch = (Paris.Engine.Graphics.Animations.AnimatedObject2d)t.GetField("_firstPersonPunchAnimator", All).GetValue(cd);
                        var off = (Vector2)t.GetField("_firstPersonPunchOffset", All).GetValue(cd);
                        punch.SetPosition(cd.Scene.CurrentCamera.GetRenderPosition() + new Vector3(-64f, -48f, 0f) + new Vector3(off, 0f));
                    }
            recorder.Record(Scene2d.Active, _players.Select(p => p.controller).ToList());
            VehProbe(f, "end");
            // SCNSCOREWATCH=1: each change of the player's score, as it happens (the port's scene test prints the same)
            if (Environment.GetEnvironmentVariable("SCNSCOREWATCH") == "1" && player != null && player.Score != _lastScore)
            {
                Console.WriteLine($"score f{f} {_lastScore} -> {player.Score}");
                _lastScore = player.Score;
            }
            TracingTwister.Frame = f + 1;
            // SCNCHG=<name part>: each change of the matching objects' active state (and a particle effect's emitters'
            // stopped flags and whether it has particles), as it happens.
            LogChanges(f);
            // SCNFX=<first frame>: the effects and projectiles alive over the next frames (FX debugging).
            // SCNFX=boss: from the frame before the first boss is KO.
            if (Environment.GetEnvironmentVariable("SCNFX") == "boss" && _fxBossFrom < 0 &&
                Scene2d.Active.GameObject2dList.Any(g => g.GameObject is Paris.Game.Actor.Boss b && b.Active && b.IsKO))
                _fxBossFrom = f - 1;
            int fxFrom = _fxBossFrom;
            if ((_fxBossFrom >= 0 || int.TryParse(Environment.GetEnvironmentVariable("SCNFX"), out fxFrom)) && f >= fxFrom && f < fxFrom + (int.TryParse(Environment.GetEnvironmentVariable("SCNFXN"), out int fxN) ? fxN : 6))
            {
                foreach (var go in Scene2d.Active.GameObject2dList.Select(g => g.GameObject))
                {
                    if (!go.Active && !(go is Paris.Engine.Graphics.ParticleFX)) continue;
                    if (go is Paris.Engine.Graphics.ParticleFX pfx)
                    {
                        var insts = (IList)typeof(Paris.Engine.Graphics.ParticleFX).GetField("_particleSystemInstances", All).GetValue(pfx);
                        var parts = new List<string>();
                        foreach (var inst in insts)
                        {
                            var ps = (Paris.Engine.Graphics.ParticleSystem)inst.GetType().GetField("ParticleSystem").GetValue(inst);
                            var em = (IList)typeof(Paris.Engine.Graphics.ParticleSystem).GetField("_emitters", All).GetValue(ps);
                            var pt = (IList)typeof(Paris.Engine.Graphics.ParticleSystem).GetField("_particles", All).GetValue(ps);
                            parts.Add($"em {em.Count} pt {pt.Count}");
                        }
                        if (pfx.Active || f == fxFrom) Console.WriteLine($"  f{f} PFX {pfx.Name} active {pfx.Active} {string.Join("; ", parts)} pos {pfx.Position}");
                    }
                    else if (go is Paris.Engine.Effects.FX fxo && go.Active)
                        Console.WriteLine($"  f{f} FX {fxo.Name} anim {fxo.Animator.CurrentAnimationName}:{fxo.Animator.CurrentFrameID} creator {fxo.Creator?.Name} ({fxo.Creator?.GetType().Name}) pos {fxo.Position}");
                    else if (go is Paris.Game.Actor.Tenderizer td && go.Active)
                    {
                        var pa = (Paris.Engine.Graphics.Animations.AnimatedObject2d)typeof(Paris.Game.Actor.Tenderizer).GetField("_passengerAnimator", All).GetValue(td);
                        Console.WriteLine($"  f{f} TEND {td.Name} pos {td.Position} body {td.BodyComponent?.Position} passenger {pa.Position2D} anim {pa.CurrentAnimationName}:{pa.CurrentFrameID} vis {pa.Visible} anchors {pa.GetAnchorPointCount()} a0 {(pa.GetAnchorPointCount() > 0 ? pa.GetAnchorPoint(0, false).ToString() : "-")} target {(td as Paris.Game.Actor.Enemy).Target?.Position}");
                    }
                    else if (go is Paris.Game.Actor.Projectile pj)
                    {
                        var pf = (Paris.System.FSM.FSM)typeof(Paris.Engine.Actor2d).GetField("_fsm", All).GetValue(pj);
                        var pd = pj.BodyComponent?.Displacement;
                        Console.WriteLine($"  f{f} PROJ {pj.Name} st {pf.CurrentState} pos ({pj.Position.X:F3} {pj.Position.Y:F3} {pj.Position.Z:F3}) spd {pd?.Speed} max {pd?.MaxSpeed} acc {pd?.Acceleration} body {pj.BodyComponent?.Position} mask {pj.BodyComponent?.CollisionMask} anim {pj.Animator?.CurrentAnimationName}:{pj.Animator?.CurrentFrameID}");
                    }
                }
            }
            // SCNRADWATCH=frame SCNWATCHN=count: the player's state, animation, ninja power and radical mode each frame
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNRADWATCH"), out int radWatch) && f >= radWatch &&
                f < radWatch + (int.TryParse(Environment.GetEnvironmentVariable("SCNWATCHN"), out int radN) ? radN : 8))
            {
                var pl = Scene2d.Active.GetGameObjectsOfType<Paris.Game.Actor.Player>().FirstOrDefault() as Paris.Game.Actor.Player;
                var pfsm = pl == null ? null : (Paris.System.FSM.FSM)typeof(Paris.Engine.Actor2d).GetField("_fsm", All).GetValue(pl);
                var rh = (Scene2d.Active.HUD as Paris.Game.HUD.IHUDWithRadicalModeHUD)?.RadicalModeHUD;
                if (pl != null)
                    Console.WriteLine($"  f{f} RAD st {pfsm.CurrentState} anim {pl.Animator.CurrentAnimationName}:{pl.Animator.CurrentFrameID} vis {pl.Animator.Visible} np {pl.NinjaPowerStackCount} rad {pl.RadicalModeTimer:F4} can {pl.CanUseRadicalMode} freeze {Scene2d.Active.FreezeFrameDuration:F4} hud {(rh?.IsOpen)} pos ({pl.Position.X:F3} {pl.Position.Y:F3} {pl.Position.Z:F3}) ground {pl.IsOnGround}");
            }
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNWATCH"), out int watch) && f >= watch &&
                f < watch + (int.TryParse(Environment.GetEnvironmentVariable("SCNWATCHN"), out int watchN) ? watchN : 8))
            {
                var pl = Scene2d.Active.GetGameObjectsOfType<Paris.Game.Actor.Player>().FirstOrDefault() as Paris.Game.Actor.Player;
                var b = pl?.BodyComponent;
                if (b != null)
                    Console.WriteLine($"  f{f} pos {pl.Position} body {b.Position} enabled {b.Enabled}/{b.Displacement.Enabled} spd {b.Displacement.Speed} max {b.Displacement.MaxSpeed} pf {b.PlayfieldCollision} cc {b.CameraCollision} mask {b.CollisionMask} tiles {b.CollideWithTiles} pftype {b.PlayfieldType} quad {b.Quadrant} prev {b.PreviousPosition} rect {b.CollisionRect} scene {(pl.Scene == Scene2d.Active)} active {pl.Active} paused {Scene2d.Active.Paused} freeze {Scene2d.Active.FreezeFrameDuration} pit {b.IsInsidePit}/{pl.IsInsidePit}");
                foreach (var g in Scene2d.Active.GameObject2dList.Select(g => g.GameObject))
                    if (g is Paris.Game.Bumper bu)
                        Console.WriteLine($"  f{f} BUMPER {bu.Name} active {bu.Active} body {bu.BodyComponent?.Enabled} type {bu.BodyComponent?.CollisionType} pftype {bu.BodyComponent?.PlayfieldType} pos {bu.BodyComponent?.Position} rect {bu.BodyComponent?.CollisionRect} quad {bu.BodyComponent?.Quadrant} pdisp {bu.BodyComponent?.PreviousDisplacement} scene {(bu.Scene == Scene2d.Active)}");
            }
            // SCNWATCHOBJ=name SCNWATCHFROM=frame SCNWATCHN=count: a named enemy's body, seek and turning, each frame
            if (Environment.GetEnvironmentVariable("SCNWATCHOBJ") is string wo && wo != "" &&
                int.TryParse(Environment.GetEnvironmentVariable("SCNWATCHFROM"), out int wf) && f >= wf &&
                f < wf + (int.TryParse(Environment.GetEnvironmentVariable("SCNWATCHN"), out int wn) ? wn : 8))
            {
                foreach (var g in Scene2d.Active.GameObject2dList.Select(g => g.GameObject))
                {
                    if (g.Name == null || !g.Name.Contains(wo) || g is not Paris.Game.Actor.Enemy en) continue;
                    var d = en.BodyComponent?.Displacement;
                    var seek = typeof(Paris.Game.Actor.Enemy).GetField("_seekDestination", All)?.GetValue(en);
                    var turning = en.GetType().GetProperty("IsTurningAround", All)?.GetValue(en);
                    var canMove = en.GetType().GetProperty("CanMove", All)?.GetValue(en);
                    var flashFx = typeof(Paris.Game.Actor.Character).GetField("_tintedFlashFX", All)?.GetValue(en);
                    var flashActive = flashFx?.GetType().GetProperty("Active", All)?.GetValue(flashFx);
                    Console.WriteLine($"  f{f} WATCH {en.Name} pos ({en.Position.X:R} {en.Position.Y:R} {en.Position.Z:R}) spd {d?.Speed} max {d?.MaxSpeed} acc {d?.Acceleration} seek {seek} turning {turning} canMove {canMove} flip {en.HorizontalFlipped} active {en.Active} hp {en.HP}/{en.MaxHP} flash {flashActive}");
                }
            }
            // SCNLAYERS=<every n frames>: the autoscroll backdrop's layers and their active sprites
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNLAYERS"), out int layersEvery) && layersEvery > 0 && f % layersEvery == 0)
                foreach (var asc in Scene2d.Active.GetGameObjectsOfType<Paris.Game.Actor.Camera.AutoScrollController>())
                    foreach (var layer in ((Paris.Game.Actor.Camera.AutoScrollController)asc).Layers)
                    {
                        var sprites = (IList)typeof(Paris.Game.Actor.Camera.AutoScrollLayer).GetField("_sprites", All).GetValue(layer);
                        var parts = new List<string>();
                        foreach (Paris.Game.Actor.Camera.AutoScrollSprite sp in sprites)
                            if (sp.Active) parts.Add($"{sp.Animator.CurrentAnimationName}:{sp.Animator.CurrentFrameID}@{Math.Floor(sp.Position.X - layer.Position.X)},{Math.Floor(sp.Position.Y - layer.Position.Y)}");
                        Console.WriteLine($"  f{f} LAYER {layer.LayerInfo.Name} vis {layer.Visible} anim {layer.Animation} n {parts.Count} {string.Join(" ", parts)}");
                    }
            // SCNACTIVE=<every n frames>: the names of all the active objects, sorted
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNACTIVE"), out int activeEvery) && activeEvery > 0 && f % activeEvery == 0)
                Console.WriteLine($"  f{f} ACTIVE {string.Join(" ", Scene2d.Active.GameObject2dList.Select(g => g.GameObject).Where(g => g.Active && g.Name != null).Select(g => g.Name).OrderBy(n => n, StringComparer.Ordinal))}");
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNRATS"), out int ratsFrom) && f >= ratsFrom && f < ratsFrom + 6)
            {
                foreach (var g in Scene2d.Active.GetGameObjectsOfType<Paris.Game.Actor.Rat>())
                {
                    var rt = (Paris.Game.Actor.Rat)g;
                    var rf = (Paris.System.FSM.FSM)typeof(Paris.Engine.Actor2d).GetField("_fsm", All).GetValue(rt);
                    if (!rt.LocallyControlled)
                        Console.WriteLine($"RATS f{f} {rt.Name} active {rt.Active} st {rf.CurrentState} lc {rt.LocallyControlled}");
                }
            }
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNINV"), out int invFrom) && f >= invFrom && f < invFrom + 40)
            {
                var pl = Scene2d.Active.GetGameObjectsOfType<Paris.Game.Actor.Player>().FirstOrDefault() as Paris.Game.Actor.Player;
                if (pl != null)
                {
                    var dt_ = typeof(Paris.Game.Actor.Character).GetField("_damageTaker", All)?.GetValue(pl);
                    var pt = typeof(Paris.Game.Actor.Player).GetField("_invulnerabilityTimer", All)?.GetValue(pl);
                    var inv = dt_?.GetType().GetProperty("IsInvulnerable")?.GetValue(dt_);
                    var it = dt_?.GetType().GetField("_invulnerabilityTimer", All)?.GetValue(dt_);
                    var fsm = typeof(Paris.Engine.Actor2d).GetField("_fsm", All)?.GetValue(pl) as Paris.System.FSM.FSM;
                    Console.WriteLine($"INV f{f} st {fsm?.CurrentStateName}/{fsm?.CurrentState} inv {inv} ptimer {pt} ctimer {it}");
                }
            }
            if (f % 600 == 0)
            {
                var enemies = Scene2d.Active.GetGameObjectsOfType<Paris.Game.Actor.Enemy>();
                var pl = Scene2d.Active.GetGameObjectsOfType<Paris.Game.Actor.Player>().FirstOrDefault();
                Console.WriteLine($"f{f} player {pl?.Position} HP {(pl as Paris.Game.Actor.Character)?.HP} cam {Scene2d.Active.CurrentCamera?.Position} enemies {enemies.Count(e => e.Active)}/{enemies.Count}");
            }
        }
        if (Environment.GetEnvironmentVariable("SCNDEBUG") == "1")
        {
            var sc = Scene2d.Active;
            foreach (var go in sc.GameObject2dList.Select(g => g.GameObject))
            {
                if (go is Paris.Engine.Cutscenes.CutscenePlayer cp && go.Active)
                    Console.WriteLine($"  cutscene {cp.Name} playing {cp.IsPlaying} path {cp.CutscenePath}");
                if (go.Name == Environment.GetEnvironmentVariable("SCNOBJ"))
                    for (var t = go.GetType(); t != typeof(Paris.Engine.GameObject2d); t = t.BaseType)
                        foreach (var fi in t.GetFields(All | BindingFlags.DeclaredOnly))
                        {
                            var v = fi.GetValue(go);
                            if (v is Paris.System.FSM.FSM fsm) v = $"FSM state {fsm.CurrentState} ({fsm.CurrentStateName}) prev {fsm.PreviousStateName}";
                            if (v == null || v is string || v.GetType().IsPrimitive || v.GetType().IsEnum || v is Vector3 || v is Vector2 || fi.FieldType == typeof(object) || v.ToString().StartsWith("FSM"))
                                Console.WriteLine($"      {t.Name}.{fi.Name} = {v}");
                        }
                if (go is Paris.Game.Triggers.CameraBlockTrigger cb && go.Active)
                {
                    Console.WriteLine($"  camblock {cb.Name} at {cb.Position} done {cb.Done}");
                    if (cb.Name == Environment.GetEnvironmentVariable("SCNBLOCK"))
                        foreach (var fi in cb.GetType().GetFields(All | BindingFlags.DeclaredOnly))
                        {
                            var v = fi.GetValue(cb);
                            string text = v is IList l ? $"[{l.Count}] " + string.Join(", ", l.Cast<object>().Take(8).Select(x => x is Paris.Engine.GameObject2d g ? $"{g.Name}({g.GetType().Name} active {g.Active})" : x?.ToString())) : v?.ToString();
                            Console.WriteLine($"      {fi.Name} = {text}");
                        }
                }
            }
        }
        recorder.Write(outPath, forcedSpawn);
        TracingTwister.Close();
    }

    // SCNVEHOBJ=<name part> SCNVEHF=<frame> [SCNVEHN=<frames>]: those characters' board state (when), the active ones: on the
    // ground, visible on screen, the board's animator shown, its idle dust on, the body's z, the vehicle type
    static void VehProbe(int f, string when)
    {
        if (!(Environment.GetEnvironmentVariable("SCNVEHOBJ") is string part && part != "" &&
              int.TryParse(Environment.GetEnvironmentVariable("SCNVEHF"), out int vf) && f >= vf &&
              f < vf + (int.TryParse(Environment.GetEnvironmentVariable("SCNVEHN"), out int vn) ? vn : 3)))
            return;
        var t = typeof(Paris.Game.Actor.Character);
        foreach (var g in Scene2d.Active.GameObject2dList)
            if (g.GameObject is Paris.Game.Actor.Character ch && ch.Name != null && ch.Name.Contains(part) && ch.Active)
            {
                var va = t.GetField("_vehicleAnimator", All)?.GetValue(ch) as Paris.Engine.Graphics.Animations.AnimatedObject2d;
                Console.WriteLine($"VEH f{f} {when} {ch.Name} active {ch.Active} onGround {ch.IsOnGround} vis {ch.IsVisibleOnScreen} " +
                    $"vehAnim {(va == null ? "none" : va.Visible.ToString())} dust {t.GetField("_vehicleIdleParticleActive", All)?.GetValue(ch)} " +
                    $"z {ch.Position.Z} bodyZ {ch.BodyComponent?.Position.Z} type {ch.VehicleType}");
            }
    }

    // The scripted player: fights whatever is on screen, otherwise heads right. Recorded input is what the
    // port replays, so the script can react to the game. Its own random generator, never the game's.
    class Bot
    {
        readonly Random _rng;
        readonly int _playerIndex; // (P1 0: per-player knobs, SCNPORTAL)
        readonly Queue<(Vector2, int)> _special = new();
        bool _grabTap;
        int _attackCooldown, _holdFrames, _holdButtons, _stuckFrames, _detourFrames, _detourDir = 1;
        float _lastX;
        Vector2 _lastDir;
        public Bot(int seed, int playerIndex = 0) { _rng = new Random(seed); _playerIndex = playerIndex; }

        public (Vector2 dir, int held) Next(Scene2d scene, Paris.Game.Actor.Player player)
        {
            if (player == null)
                return (Vector2.Zero, 0);
            // Blocked (by a wall) while heading somewhere: go around, up or down for a while.
            _stuckFrames = Math.Abs(player.Position.X - _lastX) < 0.01f ? _stuckFrames + 1 : 0;
            _lastX = player.Position.X;
            if (_stuckFrames > 40 && _detourFrames <= 0)
            {
                // SCNBREAK=1: now and then, attack what blocks the way (rubble breakables).
                if (Environment.GetEnvironmentVariable("SCNBREAK") == "1" && _rng.NextDouble() < 0.4)
                {
                    var bd = new Vector2(_lastDir.X != 0 ? _lastDir.X : 1, 0);
                    for (int n = 0; n < 6; n++)
                    {
                        for (int i = 0; i < 2; i++) _special.Enqueue((bd, PlayerTrace.ButtonAttack));
                        for (int i = 0; i < 10; i++) _special.Enqueue((bd, 0));
                    }
                    _stuckFrames = 0;
                }
                // SCNJUMPUP=1: now and then, jump the way it was heading instead (onto higher ground).
                else if (Environment.GetEnvironmentVariable("SCNJUMPUP") == "1" && _rng.NextDouble() < 0.5)
                {
                    var jd = new Vector2(_lastDir.X != 0 ? _lastDir.X : 1, _lastDir.Y);
                    for (int i = 0; i < 2; i++) _special.Enqueue((jd, PlayerTrace.ButtonJump));
                    for (int i = 0; i < 40; i++) _special.Enqueue((jd, 0));
                    _stuckFrames = 0;
                }
                else
                {
                    _detourFrames = _rng.Next(30, 90);
                    _detourDir = _rng.NextDouble() < 0.5 ? 1 : -1;
                }
            }
            if (_detourFrames > 0)
            {
                _detourFrames--;
                return (new Vector2(_detourFrames % 20 < 10 ? 0 : 1, _detourDir), 0);
            }
            // SCNGRAB=up|down: while holding a grabbed enemy, push that way and tap attack (slam/toss tests).
            string grabDir = Environment.GetEnvironmentVariable("SCNGRAB");
            if (!string.IsNullOrEmpty(grabDir))
            {
                var pfsm = (Paris.System.FSM.FSM)typeof(Paris.Engine.Actor2d).GetField("_fsm", BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public).GetValue(player);
                if (pfsm.CurrentState == 31)
                {
                    _grabTap = !_grabTap;
                    return (new Vector2(0, grabDir == "up" ? 1 : -1), _grabTap ? PlayerTrace.ButtonAttack : 0);
                }
            }
            // A scripted special in progress (SCNSPECIAL): its remaining frames of input.
            if (_special.Count > 0)
                return _special.Dequeue();
            if (_holdFrames > 0)
            {
                _holdFrames--;
                return (Vector2.Zero, _holdButtons);
            }
            Paris.Game.Actor.NonPlayerCharacter target = null;
            float best = float.MaxValue;
            foreach (Paris.Game.Actor.Enemy e in scene.GetGameObjectsOfType<Paris.Game.Actor.Enemy>())
            {
                if (!e.Active || e.IsDead || !e.IsVisibleOnScreen)
                    continue;
                // SCNSKIPWAITING=1: not one still waiting to spawn (Inactive: a leftover parked off the playfield)
                if (Environment.GetEnvironmentVariable("SCNSKIPWAITING") == "1" &&
                    ((Paris.System.FSM.FSM)typeof(Paris.Engine.Actor2d).GetField("_fsm", BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public).GetValue(e)).CurrentState == 18)
                    continue;
                float d = Vector2.DistanceSquared(e.Position2D, player.Position2D);
                if (d < best) { best = d; target = e; }
            }
            // SCNSTATUE=1: the Statue of Tyranny's hittable boxes (its arms, mostly) first, when one reaches down to
            // the floor: the bot aims at the box's nearest point, at the box's depth.
            Vector3 aim = target?.Position ?? Vector3.Zero;
            if (Environment.GetEnvironmentVariable("SCNSTATUE") == "1")
                foreach (Paris.Game.Actor.StatueOfTyranny st in scene.GetGameObjectsOfType<Paris.Game.Actor.StatueOfTyranny>())
                {
                    if (!st.Active || st.IsDead)
                        continue;
                    float bestBox = float.MaxValue;
                    for (int i = 0; i < st.GetVulnerabilityBoxCount(); i++)
                    {
                        var r = st.GetVulnerabilityBox(i, true);
                        if (r.Width <= 0 || r.Height <= 0)
                            continue;
                        var depth = st.Get3DVulnerabilityBoxDepth(i);
                        float y = (depth.Min + depth.Max) / 2f;
                        if (r.Bottom < y - 56 || r.Top > y)
                            continue; // (out of a standing player's reach)
                        float x = Math.Clamp(player.Position.X, r.Left, r.Right);
                        float d = (x - player.Position.X) * (x - player.Position.X) + (y - player.Position.Y) * (y - player.Position.Y);
                        if (d < bestBox)
                        {
                            bestBox = d;
                            target = st;
                            aim = new Vector3(x, y, 0);
                        }
                    }
                }
            // (and Super Shredder's shadow-link clones, Breakables that shield him until they're all down: the
            // nearest first)
            if (Environment.GetEnvironmentVariable("SCNSTATUE") == "1")
            {
                float bestClone = float.MaxValue;
                foreach (Paris.Game.Actor.SuperShredderClone cl in scene.GetGameObjectsOfType<Paris.Game.Actor.SuperShredderClone>())
                {
                    if (!cl.Active || cl.IsDead)
                        continue;
                    float d = Vector2.DistanceSquared(cl.Position2D, player.Position2D);
                    if (d < bestClone) { bestClone = d; target = cl; aim = cl.Position; }
                }
            }
            // No enemy around: a balloon pump once its minigame has started (BalloonMiniGameCoordinator blocks the wave
            // until one's balloon pops; none after that).
            bool balloonPopped = false;
            foreach (var co in scene.GetGameObjectsOfType<Paris.Game.Actor.ExoticGameplay.BalloonMiniGameCoordinator>())
                balloonPopped |= ((Paris.System.FSM.FSM)co.GetType().GetField("_fsm", BindingFlags.Instance | BindingFlags.NonPublic).GetValue(co)).IsInState(2);
            if (target == null && !balloonPopped)
                foreach (Paris.Game.Actor.BalloonMiniGame bm in scene.GetGameObjectsOfType<Paris.Game.Actor.BalloonMiniGame>())
                {
                    if (!bm.Active || bm.IsDead || !bm.MiniGameStarted)
                        continue;
                    float d = Vector2.DistanceSquared(bm.Position2D, player.Position2D);
                    if (d < best) { best = d; target = bm; }
                }
            // SCNRADICAL=1: radical mode as soon as it can be used with an enemy near (a taunt with the bars full)
            if (target != null && Environment.GetEnvironmentVariable("SCNRADICAL") == "1" && player.CanUseRadicalMode &&
                Vector2.DistanceSquared(target.Position2D, player.Position2D) < 200 * 200)
            {
                for (int i = 0; i < 2; i++) _special.Enqueue((Vector2.Zero, PlayerTrace.ButtonTaunt));
                return _special.Dequeue();
            }
            // SCNTAUNT=1: with no enemy around and no ninja power stack, taunt now and then (it fills the bar).
            // SCNTAUNT=2: also in a fight, now and then (the Trickster perk: untouchable while taunting, then a teleport)
            string tauntMode = Environment.GetEnvironmentVariable("SCNTAUNT");
            if (((target == null && tauntMode == "1" && player.NinjaPowerStackCount == 0 && _rng.NextDouble() < 0.03) ||
                 (tauntMode == "2" && _rng.NextDouble() < (target == null ? 0.03 : 0.01))))
            {
                for (int i = 0; i < 2; i++) _special.Enqueue((Vector2.Zero, PlayerTrace.ButtonTaunt));
                for (int i = 0; i < 90; i++) _special.Enqueue((Vector2.Zero, 0));
                return _special.Dequeue();
            }
            // Survival: no enemy left and portals open (a reward or the dimension portals): walk into one (the first
            // open one in the scene's order, or SCNPORTAL=1 the second; SCNPERKPICK=<SurvivalRewardType names, comma
            // separated>: one of those rewards whenever one's offered, the first named first)
            if (target == null && Paris.Game.GameInfo.Singleton.GameMode == Paris.Game.GameMode.Survival)
            {
                var open = scene.GetGameObjectsOfType<Paris.Game.Actor.SurvivalPortal>().Cast<Paris.Game.Actor.SurvivalPortal>()
                    .Where(sp => sp.Active && sp.IsOpen).ToList();
                if (open.Count > 0)
                {
                    // (SCNPORTAL is a knob per player: "0,1" = P1 the first, P2 the second)
                    int pick = PlayerKnob("SCNPORTAL", _playerIndex) == 1 && open.Count > 1 ? 1 : 0;
                    if (Environment.GetEnvironmentVariable("SCNPERKPICK") is string wanted)
                        foreach (string w in wanted.Split(',').Reverse())
                        {
                            int k = open.FindIndex(sp => sp.RewardType.ToString() == w);
                            if (k >= 0)
                                pick = k;
                        }
                    var to = open[pick].Position;
                    float px = to.X - player.Position.X, py = to.Y - player.Position.Y;
                    return (new Vector2(Math.Abs(px) > 2 ? Math.Sign(px) : 0, Math.Abs(py) > 2 ? -Math.Sign(py) : 0), 0);
                }
                return (Vector2.Zero, 0);
            }
            if (target == null)
                return (new Vector2(1, 0), 0);
            if (!(target is Paris.Game.Actor.StatueOfTyranny) && !(target is Paris.Game.Actor.SuperShredderClone))
                aim = target.Position;
            float dx = aim.X - player.Position.X, dy = aim.Y - player.Position.Y;
            // Controller y is up; the ground's y grows down the screen.
            var dir = new Vector2(Math.Abs(dx) > 36 ? Math.Sign(dx) : 0, Math.Abs(dy) > 4 ? -Math.Sign(dy) : 0);
            bool facing = Math.Sign(dx) == (player.HorizontalFlipped ? -1 : 1);
            if (dir.X == 0 && !facing)
                dir.X = Math.Sign(dx);
            int held = 0;
            // SCNSPECIAL=1: with a ninja power stack and an enemy near, a special: the ground special, a jump into
            // the super dive kick, or a dodge into the super flying kick.
            if (Environment.GetEnvironmentVariable("SCNSPECIAL") == "1" && player.NinjaPowerStackCount > 0 &&
                Math.Abs(dx) <= 120 && Math.Abs(dy) <= 24 && facing)
            {
                double k = _rng.NextDouble();
                // SCNSPECIALKIND=dodge|dive|ground: only that special (the super flying kick, the super dive kick, the
                // special attack).
                string kind = Environment.GetEnvironmentVariable("SCNSPECIALKIND");
                if (kind == "dodge")
                    k = 0.9;
                else if (kind == "dive")
                    k = 0.5;
                else if (kind == "ground")
                    k = 0.1;
                void Add(int n, Vector2 d, int b) { for (int i = 0; i < n; i++) _special.Enqueue((d, b)); }
                if (k < 0.34)
                {
                    Add(2, Vector2.Zero, PlayerTrace.ButtonSpecial);
                }
                else if (k < 0.67)
                {
                    Add(2, Vector2.Zero, PlayerTrace.ButtonJump);
                    Add(_rng.Next(14, 24), Vector2.Zero, 0);
                    Add(2, Vector2.Zero, PlayerTrace.ButtonSpecial);
                }
                else
                {
                    Add(2, new Vector2(-Math.Sign(dx), 0), PlayerTrace.ButtonBackflip);
                    Add(_rng.Next(4, 12), Vector2.Zero, 0);
                    Add(2, Vector2.Zero, PlayerTrace.ButtonSpecial);
                }
                Add(_rng.Next(40, 70), Vector2.Zero, 0);
                return _special.Dequeue();
            }
            // SCNJUMPATTACK=1: a target up in the air (a flying boss) gets a jump attack when it's close enough above.
            if (Environment.GetEnvironmentVariable("SCNJUMPATTACK") == "1" && aim.Z > 24 &&
                Math.Abs(dx) <= 60 && Math.Abs(dy) <= 10 && facing && player.IsOnGround && _rng.NextDouble() < 0.3)
            {
                for (int i = 0; i < 2; i++) _special.Enqueue((Vector2.Zero, PlayerTrace.ButtonJump));
                for (int i = 0; i < _rng.Next(8, 18); i++) _special.Enqueue((Vector2.Zero, 0));
                for (int i = 0; i < 2; i++) _special.Enqueue((Vector2.Zero, PlayerTrace.ButtonAttack));
                for (int i = 0; i < 30; i++) _special.Enqueue((Vector2.Zero, 0));
                return _special.Dequeue();
            }
            if (Math.Abs(dx) <= 60 && Math.Abs(dy) <= 10)
            {
                double r = _rng.NextDouble();
                if (r < 0.02) { _holdFrames = _rng.Next(20, 50); _holdButtons = PlayerTrace.ButtonAttack; }
                else if (r < 0.04) held = PlayerTrace.ButtonJump | PlayerTrace.ButtonAttack;
                else if (r < 0.055) held = PlayerTrace.ButtonBackflip;
                else if (r < 0.07) held = PlayerTrace.ButtonJump;
                else if (_attackCooldown <= 0) { held = PlayerTrace.ButtonAttack; _attackCooldown = _rng.Next(3, 10); }
            }
            _attackCooldown--;
            _lastDir = dir;
            return (dir, held);
        }
    }

    // TSCN v3 (v2 plus wave objects and scene list indices; v4: several players' inputs, see Write). Per frame: the input; the camera (position, path ratio, active block, cutscene); the scene's
    // freeze-frame time; the game's random draws so far; every camera block's state and wave; and every
    // character (enemies, breakables and players), in the scene's order. Objects are numbered in the order
    // first seen; their types and names are listed at the end. Random draws themselves go to a separate
    // log (TracingTwister).
    class Recorder
    {
        readonly List<float[]> _frames = new();
        // (values appended at the end of each frame's row: the survival manager's state)
        public Func<float[]> Extra;
        readonly Dictionary<object, int> _ids = new(ReferenceEqualityComparer.Instance);
        readonly List<string> _types = new();
        long _draws;
        int _lastMti = -1;

        static T Field<T>(object o, Type t, string name) => (T)t.GetField(name, All).GetValue(o);
        static object FieldOrNull(object o, Type t, string name) => t.GetField(name, All)?.GetValue(o);

        int Id(object o, string label)
        {
            if (o == null) return -1;
            if (!_ids.TryGetValue(o, out int id))
            {
                id = _ids.Count;
                _ids[o] = id;
                _types.Add(label);
            }
            return id;
        }

        public void Record(Scene2d scene, PlayerTrace.ScriptedController c) => Record(scene, new[] { c });

        // (every player's input, P1 first: more than one makes the trace a TSCN v4)
        int _players = 1;

        public void Record(Scene2d scene, IList<PlayerTrace.ScriptedController> controllers)
        {
            _players = controllers.Count;
            var row = new List<float>();
            foreach (var c in controllers)
                row.AddRange(new float[] { c.Analog.X, c.Analog.Y, c.Digital.X, c.Digital.Y, c.AnalogPressed.X,
                    c.AnalogPressed.Y, c.DigitalPressed.X, c.DigitalPressed.Y, c.Held, c.Pressed });
            var cam = scene.CurrentCamera;
            row.Add(cam.Position.X); row.Add(cam.Position.Y);
            var bc = cam as Paris.Game.Actor.Camera.BeatEmUpCamera;
            row.Add(bc?.PathPosRatio ?? 0);
            row.Add(bc?.CameraBlock == null ? -1 : Id(bc.CameraBlock, $"CameraBlockTrigger|{bc.CameraBlock.Name}"));
            row.Add(bc != null && bc.InCutscene ? 1 : 0);
            row.Add(scene.FreezeFrameDuration);
            // Random draws: the twister's index moves one per draw (and wraps every 624).
            var mt = typeof(Paris.ParisMath).GetField("_random", All).GetValue(null);
            int mti = Field<int>(mt, typeof(Paris.MersenneTwister), "_mti");
            if (_lastMti >= 0) _draws += ((mti - _lastMti) % 624 + 624) % 624;
            _lastMti = mti;
            row.Add(_draws);
            var blocks = scene.GetGameObjectsOfType<Paris.Game.Triggers.CameraBlockTrigger>();
            row.Add(blocks.Count);
            foreach (Paris.Game.Triggers.CameraBlockTrigger b in blocks)
            {
                var fsm = Field<Paris.System.FSM.FSM>(b, typeof(Paris.Game.Triggers.CameraBlockTrigger), "_fsm");
                row.Add(Id(b, $"CameraBlockTrigger|{b.Name}"));
                row.Add(b.Active ? fsm.CurrentState : -1);
                row.Add(b.CurrentWaveIndex);
                row.Add(b.WaveContent.Count);
            }
            // Scene list indices (names repeat).
            var listIndex = new Dictionary<object, int>(ReferenceEqualityComparer.Instance);
            for (int i = 0; i < scene.GameObject2dList.Count; i++)
                if (scene.GameObject2dList[i].GameObject != null)
                    listIndex[scene.GameObject2dList[i].GameObject] = i;
            // Wave objects that aren't characters (cutscene players, spawners, breakables, throwables).
            var waveObjects = scene.GameObject2dList.Select(g => g.GameObject)
                .Where(g => g is Paris.Engine.GameObject.ICameraBlockWaveObject && !(g is Paris.Game.Actor.Character)).ToList();
            row.Add(waveObjects.Count);
            foreach (var g in waveObjects)
            {
                var w = (Paris.Engine.GameObject.ICameraBlockWaveObject)g;
                row.Add(listIndex[g]);
                row.Add(g.Active ? 1 : 0);
                row.Add(w.IsBlockingWaveCompletion ? 1 : 0);
            }
            var chars = scene.GetGameObjectsOfType<Paris.Game.Actor.Character>();
            row.Add(chars.Count);
            foreach (Paris.Game.Actor.Character ch in chars)
            {
                int id = Id(ch, $"{ch.GetType().Name}|{ch.Name}");
                var fsm = Field<Paris.System.FSM.FSM>(ch, typeof(Paris.Engine.Actor2d), "_fsm");
                var body = ch.BodyComponent;
                var d = body?.Displacement;
                int spawnState = -1;
                if (ch is Paris.Game.Actor.EnemySpawn)
                    spawnState = Field<Paris.System.FSM.FSM>(ch, typeof(Paris.Game.Actor.EnemySpawn), "_fsmSpawn").CurrentState;
                var freezable = FieldOrNull(ch, typeof(Paris.Game.Actor.Character), "_freezable") as Paris.Combat.Freezable;
                var enemy = ch as Paris.Game.Actor.Enemy;
                var slot = enemy?.CombatRingSlot;
                row.AddRange(new float[] { id, ch.Active ? 1 : 0, ch.Position.X, ch.Position.Y, ch.Position.Z,
                    d?.Speed.X ?? 0, d?.Speed.Y ?? 0, d?.Speed.Z ?? 0,
                    d?.MaxSpeed.X ?? 0, d?.MaxSpeed.Y ?? 0, d?.MaxSpeed.Z ?? 0,
                    d?.Acceleration.X ?? 0, d?.Acceleration.Y ?? 0, d?.Acceleration.Z ?? 0,
                    fsm.CurrentState, spawnState, ch.Animator.CurrentAnimationID, ch.Animator.CurrentFrameID, ch.HorizontalFlipped ? 1 : 0,
                    ch.HP, (int)Field<object>(ch, typeof(Paris.Game.Actor.Character), "_currentAttackState"),
                    ch.Paused ? 1 : 0, freezable != null && freezable.IsFrozen ? 1 : 0, body != null && body.Enabled ? 1 : 0,
                    body != null ? (int)body.CollisionMask : 0, Field<float>(ch, typeof(Paris.Engine.Actor2d), "_localTimer"),
                    enemy?.Target == null ? -1 : Id(enemy.Target, $"{enemy.Target.GetType().Name}|{enemy.Target.Name}"),
                    slot == null ? -1 : (int)slot.Type * 16 + slot.ID, ch.IsVisibleOnScreen ? 1 : 0, ch.Animator.Delay,
                    listIndex.TryGetValue(ch, out int li) ? li : -1 });
            }
            if (Extra != null)
            {
                var extra = Extra();
                row.Add(extra.Length);
                row.AddRange(extra);
            }
            _frames.Add(row.ToArray());
        }

        public void Write(string path, Vector3 spawn)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            using var w = new BinaryWriter(File.Create(path));
            w.Write(0x4E435354u); // "TSCN"
            // (v4 = v3 with more than one player: their count after the spawn, and each row's input is theirs, P1 first,
            // 10 values each)
            w.Write(_players > 1 ? 4 : 3);
            w.Write(spawn.X); w.Write(spawn.Y); w.Write(spawn.Z);
            if (_players > 1)
                w.Write(_players);
            w.Write(_frames.Count);
            foreach (var row in _frames)
            {
                w.Write(row.Length);
                foreach (var v in row) w.Write(v);
            }
            w.Write(_types.Count);
            foreach (var t in _types) w.Write(t);
            Console.WriteLine($"{path}: {_frames.Count} frames, {_types.Count} objects seen");
        }
    }

    // The game's generator, logging each draw: frame, call site (the first few game methods on the stack)
    // and the raw 32-bit value, so the port's tests can hand each call site its own recorded values.
    // Binary: "TRNG", version, then records (int frame, int site, uint value) until a -1 frame, then the
    // site names.
    // A twister logging each draw (frame, site, value): the global one's log through the static Open/Close; another one
    // (the survival wave randomizer) with its own log (the constructor with a path; CloseAll closes those too).
    class TracingTwister : Paris.MersenneTwister
    {
        class Sink
        {
            public BinaryWriter Log;
            public readonly Dictionary<string, int> Sites = new();
            public readonly List<string> SiteNames = new();
            public void Open(string path)
            {
                Log = new BinaryWriter(File.Create(path));
                Log.Write(0x474E5254u); // "TRNG"
                Log.Write(1);
            }
            public void Close()
            {
                if (Log == null) return;
                Log.Write(-1);
                Log.Write(SiteNames.Count);
                foreach (var n in SiteNames) Log.Write(n);
                Log.Dispose();
                Log = null;
            }
        }
        static readonly Sink _global = new();
        static readonly List<Sink> _others = new();
        public static BinaryWriter Log => _global.Log;
        public static int Frame;
        public static long Count;
        readonly Sink _sink;
        public TracingTwister(int seed) : base(seed) { _sink = _global; }
        public TracingTwister(int seed, string path) : base(seed)
        {
            _sink = new Sink();
            _sink.Open(path);
            _others.Add(_sink);
        }

        public static void Open(string path) => _global.Open(path);

        public static void Close()
        {
            _global.Close();
            foreach (var s in _others) s.Close();
            _others.Clear();
        }

        static readonly int StackDepth = int.TryParse(Environment.GetEnvironmentVariable("SCNSTACKDEPTH"), out int sd) ? sd : 4;

        int Site()
        {
            var frames = new System.Diagnostics.StackTrace(2).GetFrames();
            string name = string.Join(" < ", frames.Select(f => f.GetMethod()).Where(m => m != null &&
                m.DeclaringType?.Namespace?.StartsWith("Paris") == true && m.DeclaringType != typeof(Paris.ParisMath) &&
                !m.DeclaringType.Name.Contains("RandomSource") && !m.DeclaringType.Name.StartsWith("Range") &&
                m.DeclaringType != typeof(TracingTwister))
                .Take(StackDepth).Select(m => $"{m.DeclaringType.Name}.{m.Name}"));
            if (!_sink.Sites.TryGetValue(name, out int id))
            {
                id = _sink.SiteNames.Count;
                _sink.Sites[name] = id;
                _sink.SiteNames.Add(name);
            }
            return id;
        }

        void Record(double d)
        {
            if (_sink == _global) Count++;
            if (_sink.Log == null) return;
            _sink.Log.Write(Frame);
            _sink.Log.Write(Site());
            _sink.Log.Write((uint)(d * 4294967296.0));
        }

        public override double NextDouble()
        {
            double d = DoSample();
            Record(d);
            return d;
        }

        protected override int DoSampleInteger(int minInclusive, int maxExclusive)
        {
            double d = DoSample();
            Record(d);
            return (int)(d * (double)(maxExclusive - minInclusive)) + minInclusive;
        }
    }
}
