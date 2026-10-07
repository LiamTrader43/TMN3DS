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
static class SceneTrace
{
    const BindingFlags All = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;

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
        info.StartGame();
        var pm = Paris.Engine.System.PlayerManager.Singleton;
        ((IList)typeof(Paris.Engine.System.PlayerManager).GetField("_playerInfo", All).GetValue(pm)).Add(info);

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

    static void RunInner(string contentDir, int stageIndex, string character, Vector3 forcedSpawn, string outPath,
        int frames, int seed)
    {
        var stage = SetupStage(stageIndex, character, forcedSpawn, seed, out var controller, out var inputActions);

        const float dt = 1f / 60f;
        var bot = new Bot(seed);
        var recorder = new Recorder();
        int prevHeld = 0;
        Vector2 prevDigital = Vector2.Zero;
        for (int f = 0; f < frames; f++)
        {
            var scene = Scene2d.Active;
            var player = scene.GetGameObjectsOfType<Paris.Game.Actor.Player>().Cast<Paris.Game.Actor.Player>().FirstOrDefault();
            // SCNNP=1: the player always has a ninja power stack (set straight in its player info; the port's
            // scene test does the same), to exercise specials.
            if (Environment.GetEnvironmentVariable("SCNNP") == "1" && player?.GamePInfo != null && player.GamePInfo.NPStacks == 0)
                player.GamePInfo.NPStacks = 1;
            var (dir, held) = bot.Next(scene, player);
            controller.Analog = controller.AnalogPressed = Vector2.Zero;
            controller.Digital = dir;
            controller.DigitalPressed = new Vector2(dir.X != 0 && dir.X != prevDigital.X ? dir.X : 0,
                                                   dir.Y != 0 && dir.Y != prevDigital.Y ? dir.Y : 0);
            controller.Held = held;
            controller.Pressed = held & ~prevHeld;
            prevHeld = held;
            prevDigital = dir;
            // One fixed step of the game's main loop (Paris.Tick), in its order.
            Paris.System.Input.InputManager.Singleton.Tick(dt);
            inputActions.Tick(dt);
            // ContextManager.Tick during play (no loading, popups or fades): the cheat manager, then the
            // current context. (Its UI parts aren't set up here.)
            Paris.CheatManager.Singleton.Tick(dt);
            // The harness has no HUD or fonts: what needs them (the boss's level-complete screen, score popups)
            // throws. Keep the frames recorded so far.
            try { stage.Tick(dt); }
            catch (Exception e)
            {
                Console.WriteLine($"stopped at frame {f}: {e.GetType().Name} in {e.TargetSite?.DeclaringType?.Name}.{e.TargetSite?.Name}");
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
            recorder.Record(Scene2d.Active, controller);
            TracingTwister.Frame = f + 1;
            // SCNFX=<first frame>: the effects and projectiles alive over the next frames (FX debugging).
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNFX"), out int fxFrom) && f >= fxFrom && f < fxFrom + (int.TryParse(Environment.GetEnvironmentVariable("SCNFXN"), out int fxN) ? fxN : 6))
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
                    else if (go is Paris.Game.Actor.Projectile pj)
                    {
                        var pf = (Paris.System.FSM.FSM)typeof(Paris.Engine.Actor2d).GetField("_fsm", All).GetValue(pj);
                        Console.WriteLine($"  f{f} PROJ {pj.Name} st {pf.CurrentState} pos ({pj.Position.X:F3} {pj.Position.Y:F3} {pj.Position.Z:F3})");
                    }
                }
            }
            if (int.TryParse(Environment.GetEnvironmentVariable("SCNWATCH"), out int watch) && f >= watch && f < watch + 8)
            {
                var pl = Scene2d.Active.GetGameObjectsOfType<Paris.Game.Actor.Player>().FirstOrDefault() as Paris.Game.Actor.Player;
                var b = pl?.BodyComponent;
                if (b != null)
                    Console.WriteLine($"  f{f} pos {pl.Position} body {b.Position} enabled {b.Enabled}/{b.Displacement.Enabled} spd {b.Displacement.Speed} max {b.Displacement.MaxSpeed} pf {b.PlayfieldCollision} cc {b.CameraCollision} mask {b.CollisionMask} active {pl.Active} paused {Scene2d.Active.Paused} freeze {Scene2d.Active.FreezeFrameDuration}");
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

    // The scripted player: fights whatever is on screen, otherwise heads right. Recorded input is what the
    // port replays, so the script can react to the game. Its own random generator, never the game's.
    class Bot
    {
        readonly Random _rng;
        readonly Queue<(Vector2, int)> _special = new();
        bool _grabTap;
        int _attackCooldown, _holdFrames, _holdButtons, _stuckFrames, _detourFrames, _detourDir = 1;
        float _lastX;
        public Bot(int seed) { _rng = new Random(seed); }

        public (Vector2 dir, int held) Next(Scene2d scene, Paris.Game.Actor.Player player)
        {
            if (player == null)
                return (Vector2.Zero, 0);
            // Blocked (by a wall) while heading somewhere: go around, up or down for a while.
            _stuckFrames = Math.Abs(player.Position.X - _lastX) < 0.01f ? _stuckFrames + 1 : 0;
            _lastX = player.Position.X;
            if (_stuckFrames > 40 && _detourFrames <= 0)
            {
                _detourFrames = _rng.Next(30, 90);
                _detourDir = _rng.NextDouble() < 0.5 ? 1 : -1;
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
            Paris.Game.Actor.Enemy target = null;
            float best = float.MaxValue;
            foreach (Paris.Game.Actor.Enemy e in scene.GetGameObjectsOfType<Paris.Game.Actor.Enemy>())
            {
                if (!e.Active || e.IsDead || !e.IsVisibleOnScreen)
                    continue;
                float d = Vector2.DistanceSquared(e.Position2D, player.Position2D);
                if (d < best) { best = d; target = e; }
            }
            // SCNTAUNT=1: with no enemy around and no ninja power stack, taunt now and then (it fills the bar).
            if (target == null && Environment.GetEnvironmentVariable("SCNTAUNT") == "1" && player.NinjaPowerStackCount == 0 &&
                _rng.NextDouble() < 0.03)
            {
                for (int i = 0; i < 2; i++) _special.Enqueue((Vector2.Zero, PlayerTrace.ButtonTaunt));
                for (int i = 0; i < 90; i++) _special.Enqueue((Vector2.Zero, 0));
                return _special.Dequeue();
            }
            if (target == null)
                return (new Vector2(1, 0), 0);
            float dx = target.Position.X - player.Position.X, dy = target.Position.Y - player.Position.Y;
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
            return (dir, held);
        }
    }

    // TSCN v3 (v2 plus wave objects and scene list indices). Per frame: the input; the camera (position, path ratio, active block, cutscene); the scene's
    // freeze-frame time; the game's random draws so far; every camera block's state and wave; and every
    // character (enemies, breakables and players), in the scene's order. Objects are numbered in the order
    // first seen; their types and names are listed at the end. Random draws themselves go to a separate
    // log (TracingTwister).
    class Recorder
    {
        readonly List<float[]> _frames = new();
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

        public void Record(Scene2d scene, PlayerTrace.ScriptedController c)
        {
            var row = new List<float> { c.Analog.X, c.Analog.Y, c.Digital.X, c.Digital.Y, c.AnalogPressed.X, c.AnalogPressed.Y,
                c.DigitalPressed.X, c.DigitalPressed.Y, c.Held, c.Pressed };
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
            _frames.Add(row.ToArray());
        }

        public void Write(string path, Vector3 spawn)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            using var w = new BinaryWriter(File.Create(path));
            w.Write(0x4E435354u); // "TSCN"
            w.Write(3);
            w.Write(spawn.X); w.Write(spawn.Y); w.Write(spawn.Z);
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
    class TracingTwister : Paris.MersenneTwister
    {
        public static BinaryWriter Log;
        public static int Frame;
        public static long Count;
        static readonly Dictionary<string, int> _sites = new();
        static readonly List<string> _siteNames = new();
        public TracingTwister(int seed) : base(seed) { }

        public static void Open(string path)
        {
            Log = new BinaryWriter(File.Create(path));
            Log.Write(0x474E5254u); // "TRNG"
            Log.Write(1);
        }

        public static void Close()
        {
            if (Log == null) return;
            Log.Write(-1);
            Log.Write(_siteNames.Count);
            foreach (var n in _siteNames) Log.Write(n);
            Log.Dispose();
            Log = null;
        }

        static int Site()
        {
            var frames = new System.Diagnostics.StackTrace(2).GetFrames();
            string name = string.Join(" < ", frames.Select(f => f.GetMethod()).Where(m => m != null &&
                m.DeclaringType?.Namespace?.StartsWith("Paris") == true && m.DeclaringType != typeof(Paris.ParisMath) &&
                !m.DeclaringType.Name.Contains("RandomSource") && !m.DeclaringType.Name.StartsWith("Range") &&
                m.DeclaringType != typeof(TracingTwister))
                .Take(4).Select(m => $"{m.DeclaringType.Name}.{m.Name}"));
            if (!_sites.TryGetValue(name, out int id))
            {
                id = _siteNames.Count;
                _sites[name] = id;
                _siteNames.Add(name);
            }
            return id;
        }

        void Record(double d)
        {
            Count++;
            Log.Write(Frame);
            Log.Write(Site());
            Log.Write((uint)(d * 4294967296.0));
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
