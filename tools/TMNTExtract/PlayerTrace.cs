using System.Collections;
using System.Reflection;
using Microsoft.Xna.Framework;
using Paris.Engine;
using Paris.Engine.Graphics.Playfield;
using Paris.Engine.Physic;
using Paris.Engine.Scene;
using Paris.Game.Controller;
using Paris.System.Input;

// Records the game's own Player (the real character class, from its actor template) moving through a
// stage under scripted input, as a test oracle for TMN3DS's player (tools/player_test). Nothing here
// ships; traces stay in extracted/.
static class PlayerTrace
{
    const BindingFlags All = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;

    // Feeds scripted input to the player in place of a gamepad.
    public class ScriptedController : GamePlayerController
    {
        public Vector2 Analog, Digital, AnalogPressed, DigitalPressed;
        public int Held, Pressed; // Button* bits

        public override Vector2 GetDirection(bool justPressed) =>
            justPressed ? AnalogPressed + DigitalPressed : Analog + Digital;

        public override Vector2 GetDirection(InputDirectionActionID inputId, bool justPressed, bool shouldGetMouseDelta = false)
        {
            bool analog = ReferenceEquals(inputId, MovementAnalog);
            return analog ? (justPressed ? AnalogPressed : Analog) : (justPressed ? DigitalPressed : Digital);
        }

        // The player passes this controller's own action objects, so compare by identity.
        int Bit(InputActionID action) =>
            ReferenceEquals(action, JumpAction) ? ButtonJump : ReferenceEquals(action, AttackAction) ? ButtonAttack :
            ReferenceEquals(action, BackflipAction) ? ButtonBackflip : ReferenceEquals(action, SpecialAttackAction) ? ButtonSpecial :
            ReferenceEquals(action, TauntAction) ? ButtonTaunt : 0;
        public override bool IsTriggered(InputActionID action) => (Held & Bit(action)) != 0;
        // The game ticks controllers to poll their devices; this one's input is set directly.
        public override void Tick(float deltaTime) { }
        public override bool IsJustTriggered(InputActionID action) => (Pressed & Bit(action)) != 0;
    }

    public const int ButtonJump = 1, ButtonAttack = 2, ButtonBackflip = 4, ButtonSpecial = 8, ButtonTaunt = 16;

    // Movement values a character's port needs, read from the running player object (its actor template
    // plus class defaults), and the game settings movement uses.
    static void WriteValues(Paris.Game.Actor.Player player, string path)
    {
        object Member(object o, string name)
        {
            for (var t = o.GetType(); t != null; t = t.BaseType)
            {
                var pr = t.GetProperty(name, All | BindingFlags.DeclaredOnly);
                if (pr != null && pr.GetIndexParameters().Length == 0) return pr.GetValue(o);
                var f = t.GetField(name, All | BindingFlags.DeclaredOnly);
                if (f != null) return f.GetValue(o);
                var m = t.GetMethod(name, All | BindingFlags.DeclaredOnly, Type.EmptyTypes);
                if (m != null) return m.Invoke(o, null);
            }
            return null;
        }
        object Plain(object v) => v switch
        {
            null => null,
            float or double or int or bool or string => v,
            byte b => (int)b,
            Vector2 a => new[] { a.X, a.Y },
            Vector3 a => new[] { a.X, a.Y, a.Z },
            Rectangle r => new[] { r.X, r.Y, r.Width, r.Height },
            Paris.Engine.Types.Range r => new[] { r.Min, r.Max },
            Paris.Engine.Game.Data.Impulse im => new[] { im.Speed, im.Deceleration },
            Paris.Engine.Graphics.Animations.AnimationID id => id.ID,
            Enum e => e.ToString(),
            _ => v.ToString(),
        };
        var body = player.BodyComponent;
        var values = new Dictionary<string, object>
        {
            ["class"] = player.GetType().Name,
            ["animationSet"] = player.Animator.AnimationSetPath,
            ["collisionRect"] = Plain(body.CollisionRect),
            ["cameraBoundsOffsetHorizontal"] = body.CameraBoundsOffsetHorizontal,
            ["cameraBoundsOffsetVertical"] = body.CameraBoundsOffsetVertical,
        };
        foreach (var n in new[] { "WalkSpeed", "WalkAcceleration", "RunSpeed", "RunAcceleration", "MovementSpeedMultiplier",
            "CanDoubleJump", "IdleAnim", "RunAnim", "TurnAnim", "GetRunAnim", "GetIdleAnim", "CurrentWalkSpeed", "CurrentRunSpeed",
            "CurrentWalkAcceleration", "CurrentWalkDeceleration", "CurrentRunAcceleration", "CurrentRunDeceleration",
            "SprintDeceleration", "GravityAcceleration", "GravityMaxSpeed", "JumpGravityAcceleration",
            "WallJumpHorizontalImpulse", "WallJumpVerticalImpulse", "WallJumpMovementDelay", "WallJumpTransitionHorizontalOffset",
            "NearWallOrCameraDistance", "SkateboardSprintDeceleration", "JumpAfterDiveKickMoveSpeed" })
            values[n] = Plain(Member(player, n));
        foreach (var n in new[] { "DiveKickMinHeight", "SuperDiveKickMinHeight", "FlyingGuillotineMinHeight", "HasFlyingGuillotine",
            "SlidingKickLoopDuration", "FlyingKickImpulse", "SuperFlyingKickImpulse", "CanAerialBackflip", "RisingKickVerticalAcceleration",
            "DiveKickGravity", "FlyingGuillotineGravityAcceleration", "HeavySwingChargingAnimation", "HeavySwingChargingDuration",
            "SkateboardSprintDeceleration", "AerialBackflipImpulse" })
            values[n] = Plain(Member(player, n));
        // The player's attacks (every PlayerAttackStats field), with what movement and timing use.
        var attacks = new Dictionary<string, object>();
        for (var t = player.GetType(); t != null; t = t.BaseType)
            foreach (var f in t.GetFields(All | BindingFlags.DeclaredOnly))
                if (typeof(Paris.Game.System.AttackStats).IsAssignableFrom(f.FieldType) && f.GetValue(player) is Paris.Game.System.AttackStats a
                    && !attacks.ContainsKey(f.Name))
                {
                    var d = new Dictionary<string, object> { ["name"] = a.Name, ["class"] = a.GetType().Name };
                    foreach (var pn in new[] { "Anim", "AnimLoop", "AnimRecovery", "Displacement", "KeepCurrentSpeedDuringAntic",
                        "DisplacementStopOnImpact", "IsJumpCancellable", "IsCancelable", "IsUsingNinjaPower", "NextMovingAttackName",
                        "NextStationaryAttackName", "HomingRadius", "HomingLength", "Damage", "IsKnockdown", "PushbackImpulse",
                        "FreezeDuration", "HurtDuration", "Depth" })
                        d[pn] = Plain(Member(a, pn));
                    attacks[f.Name] = d;
                }
        values["attacks"] = attacks;
        var gs = Paris.Game.Data.GameSettings.Singleton;
        var settings = new Dictionary<string, object>();
        foreach (var n in new[] { "JumpImpulse", "JumpPeakRequiredSpeed", "JumpMoveAcceleration", "SprintMaxVerticalSpeed",
            "SprintDigitalDoubleTapTime", "SprintAnalogDoubleTapTime", "SprintAnalogFlickTime", "SprintMinimumDuration",
            "SuperJumpImpulseSprint", "SuperJumpImpulseDoubleTap", "SuperJumpDoubleTapTime", "IdleWaitInitialDelay",
            "IdleWaitDelay", "IdleWaitConsecutiveDelayAdd", "InputBackBufferDuration", "GravityAcceleration", "GravityMaxSpeed",
            "JumpGravityAcceleration", "SprintDeceleration", "MaxHopStepSize",
            "BackflipSpeed", "BackflipAcceleration", "BackflipDeceleration", "RoundOffSpeed", "RoundOffAcceleration", "RoundOffDeceleration",
            "RollSpeed", "RollAcceleration", "RollDeceleration", "SlidingKickImpulse", "SlidingKickDeceleration",
            "DiveKickInitialVerticalSpeed", "DiveKickGravity", "RisingKickHeight", "RisingKickVerticalAcceleration",
            "RisingKickHorizontalImpulse", "HeavyAttackHoldButtonDuration", "HeavyAttackTiggerDelay", "HeavySwingChargeDuration",
            "SomersaultGravityAcceleration", "SomersaultGravityMaxSpeed", "SomersaultAttackMax", "InputMenuPauseBackBufferDuration" })
            settings[n] = Plain(Member(gs, n));
        settings["SprintOnAnalogFlick"] = Paris.Game.SettingsSaveGame.StaticSprintOnAnalogFlick;
        values["settings"] = settings;
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        File.WriteAllText(path, System.Text.Json.JsonSerializer.Serialize(values, new System.Text.Json.JsonSerializerOptions { WriteIndented = true }));
    }

    // The global setup from the game's startup (Paris.Initialize and the context manager) that running
    // gameplay objects needs, in its order. Shared by the player and scene traces.
    public static void InitGameGlobals()
    {
        var cm = (Paris.Game.GameContextManager)Paris.Engine.Context.ContextManager.Singleton;
        cm.Serializing = false;
        void Shader(string field, object shader)
        {
            shader.GetType().GetMethod("Load", All, Type.EmptyTypes).Invoke(shader, null);
            typeof(Paris.Game.GameContextManager).GetField(field, All).SetValue(cm, shader);
        }
        Shader("_paletteFlashShader", new Paris.Game.Effects.PaletteFlashShader(@"Shaders\PaletteFlashEffect"));
        Shader("_tintedFlashShader", new Paris.Game.Effects.TintedFlashShader(@"Shaders\TintedFlashEffect"));
        Shader("_indexedTintedFlashShader", new Paris.Game.Effects.IndexedTintedFlashShader(@"Shaders\IndexedTintedFlashEffect"));
        Shader("_outlineShader", new Paris.Game.Effects.OutlineShader(@"Shaders\OutlineEffect"));
        // Global setup from the game's startup (Paris.Initialize), in its order, limited to what running a
        // player touches.
        Paris.Game.NetworkMessageSystem.Singleton.Init();
        // An offline network manager (the real one starts online services); attacks check it for co-op moves,
        // and the stage reports its online presence to it. Its constructor isn't run, so give it the empty
        // collections and the lock objects its field initializers would (adding a player locks its members).
        var network = System.Runtime.CompilerServices.RuntimeHelpers.GetUninitializedObject(typeof(OfflineNetworkManager));
        for (var t = network.GetType(); t != null; t = t.BaseType)
            foreach (var field in t.GetFields(All | BindingFlags.DeclaredOnly))
            {
                if (field.IsStatic || field.GetValue(network) != null)
                    continue;
                if (field.FieldType.IsGenericType && field.FieldType.Namespace == "System.Collections.Generic" &&
                    !field.FieldType.IsInterface)
                    field.SetValue(network, Activator.CreateInstance(field.FieldType));
                else if (field.FieldType == typeof(object))
                    field.SetValue(network, new object());
            }
        // Its packet manager stays offline: writes check the connection and send nothing.
        var packets = new Paris.Engine.System.Networking.PacketManager();
        packets.Init();
        packets.AddGamePackets(Paris.GamePacketData.GAMEPACKETS); // as Paris.Initialize does
        typeof(Paris.Engine.System.Networking.NetworkManagerBase).GetField("_packetManager", All).SetValue(network, packets);
        typeof(Paris.Engine.System.Networking.NetworkManagerBase).GetField("_singleton", All).SetValue(null, network);
        // GameInfo.Init minus online leaderboards.
        var gameInfo = Paris.Game.GameInfo.Singleton;
        var delays = typeof(Paris.Game.GameInfo).GetField("_groupAttackDelayManager", All).GetValue(gameInfo);
        delays.GetType().GetMethod("Setup").Invoke(delays, new object[] {
            Enum.Parse(delays.GetType().GetMethod("Setup").GetParameters()[0].ParameterType, "FootWhip"),
            Paris.Game.Data.GameSettings.Singleton.FootWhipGroupAttackDelay });
        gameInfo.CurrentMaxPlayerAllowed = Paris.Engine.Data.EngineSettings.Singleton.MaxPlayers;
        Paris.Engine.GameObject.AnimationMessageHandler.GameMessageHandler += Paris.Game.Actor.GameAnimationMessageHandler.HandleMessage;
        // (CheatManager.Init only builds the debug cheat menu; cheat values already read their defaults.)
        Paris.Game.Data.PlayerMutationList.Load();
        Paris.Game.System.StageList.Load();
        // Global data the game preloads at startup (AttackListPreload, CharacterManagerPreload).
        Paris.Game.System.AttackList.Load();
        Paris.Game.System.AttackList.Singleton.Setup();
        Paris.Game.System.CharacterManager.Singleton.Setup();
        // GameInfoPreloadables creates the global effect pools (dust, speed lines...) once the pool manager
        // is ready; mark it ready and run it.
        var stateField = typeof(Paris.Engine.Context.ContextManager).GetField("_preloadingState", All);
        stateField.SetValue(cm, (Paris.Engine.Context.ContextManager.PreloadingState)stateField.GetValue(cm)
            | Paris.Engine.Context.ContextManager.PreloadingState.PoolManager);
        new Paris.Game.GameInfoPreloadables().Preload();
    }

    public static void Run(string contentDir, string scenePath, string actorPath, string outPath, int frames, int seed)
    {
        var scene = (Scene2d)GameData.LoadPbn(Path.Combine(contentDir, scenePath + ".zpbn"));
        typeof(Scene2d).GetField("_activeScene", All).SetValue(null, scene);
        var playfield = scene.Playfield;
        playfield.GetType().GetMethod("GenerateHeightMap", All).Invoke(playfield, null);

        var player = (Paris.Game.Actor.Player)GameData.LoadPbn(Path.Combine(contentDir, actorPath + ".zpbn"));
        // From here the objects run rather than just load: leave the editor's data-loading mode, and load
        // the shaders the game's context manager sets up at startup (characters use them for effects).
        InitGameGlobals();
        if (Environment.GetEnvironmentVariable("PLYDEBUG") == "2")
        {
            var pm = Paris.Engine.Scene.GameObjectPoolManager.Singleton;
            var pools = (System.Collections.IDictionary)pm.GetType().GetField("_pools", All).GetValue(pm);
            string envPath = Paris.Game.Data.GameSettings.Singleton.EnvironmentalVFXPath;
            Console.WriteLine($"pools {pools.Count}; env '{envPath}' present {pools.Contains(envPath)} count {(pools.Contains(envPath) ? ((IList)pools[envPath]).Count : -1)}");
            foreach (var k in pools.Keys.Cast<object>().Take(5)) Console.WriteLine($"  pool '{k}' {((IList)pools[k]).Count}");
        }
        if (Environment.GetEnvironmentVariable("PLYMODE") == "attack")
        {
            // No enemies or other gameplay objects yet (they aren't ported, and the harness doesn't set them
            // up): keep only what the player and camera use.
            var goList = (IList)typeof(Scene2d).GetField("_goList", All).GetValue(scene);
            for (int i = goList.Count - 1; i >= 0; i--)
            {
                var go = ((GameObjectData)goList[i]).GameObject;
                if (!(go is GameCamera2d || go is Paris.Engine.Gameplay.WaypointContainer || go?.GetType().Name == "PlayerSpawnPoint"))
                    goList.RemoveAt(i);
            }
        }
        player.Scene = scene;
        scene.AddGameObject(new GameObjectData { GameObject = player });
        player.Init();
        player.Load(); // the object layer loads each object right after initializing it
        player.Reset();

        if (Environment.GetEnvironmentVariable("PLYVALUES") is string valuesDir)
            WriteValues(player, Path.Combine(valuesDir, Path.GetFileName(actorPath) + ".json"));

        // The stage camera, as the scene's current camera (camera collision and spawning use it).
        GameCamera2d camera = null;
        Vector3 spawn = Vector3.Zero;
        foreach (var god in (IEnumerable)typeof(Scene2d).GetField("_goList", All).GetValue(scene))
        {
            var go = ((GameObjectData)god).GameObject;
            if (go?.GetType().Name == "PlayerSpawnPoint" && spawn == Vector3.Zero) spawn = go.Position;
            if (go is GameCamera2d c && camera == null) camera = c;
            if (go is Paris.Engine.Gameplay.WaypointContainer) go.Init();
        }
        typeof(GameCamera2d).GetProperty("Size", All).SetValue(camera, Paris.Engine.Data.EngineSettings.Singleton.GameResolution);
        scene.GameCameras.Add(camera);
        typeof(Scene2d).GetField("_currentCameraIndex", All).SetValue(scene, 0);
        camera.Init();
        camera.Reset();
        ((IList)camera.GetType().GetField("_camBlocks", All).GetValue(camera))?.Clear();

        // The game's input actions, set up like its startup does (controllers resolve actions by name).
        var inputActions = new Paris.System.Input.InputActionManager();
        inputActions.Load(Paris.Engine.Data.EngineSettings.Singleton.ActionSets);
        inputActions.Init();
        inputActions.Reset();

        // Spawn like the game: at the spawn point, then SpawnIn with the player's info and controller.
        var controller = new ScriptedController();
        controller.Reset();
        var info = new Paris.Game.System.GamePlayerInfo(ParisInputType.Controller1, 0, controller, null);
        // As character select would: the character whose actor template this is.
        var characters = Paris.Game.System.CharacterManager.Singleton.Characters;
        string template = actorPath.Substring(@"2d\Actor2d\".Length);
        info.SelectedCharacter = (byte)characters.FindIndex(c => string.Equals(c.ActorTemplate, template, StringComparison.OrdinalIgnoreCase));
        player.Position = spawn;
        player.SpawnIn(info, true, false);
        camera.AddTarget(player);
        camera.ForceReset = true;
        camera.UpdatePosition(0f);

        var fsm = (Paris.System.FSM.FSM)typeof(Paris.Game.Actor.Player).GetField("_fsm", All).GetValue(player);
        var rng = new Random(seed);
        var rows = new List<float[]>();
        const float dt = 1f / 60f;
        bool[] dig = new bool[4], ana = new bool[4], prevDig = new bool[4], prevAna = new bool[4]; // up down left right
        int buttons = 0, prevButtons = 0;
        // PLYMODE=attack also presses attack and backflip, and keeps recording through attacks.
        bool attackMode = Environment.GetEnvironmentVariable("PLYMODE") == "attack";
        // The input script: a queue of frames, each (digital dirs, analog dirs, buttons), built from segments.
        var queue = new Queue<(bool[] d, bool[] a, int b)>();
        void Frames(int n, bool[] d, bool[] a, bool j = false) => FramesB(n, d, a, j ? ButtonJump : 0);
        void FramesB(int n, bool[] d, bool[] a, int b)
        {
            for (int i = 0; i < n; i++) queue.Enqueue(((bool[])d.Clone(), (bool[])a.Clone(), b));
        }
        bool[] Dirs(int h, int v) => new[] { v < 0, v > 0, h < 0, h > 0 }; // h: -1 left, 1 right; v: -1 up, 1 down
        bool[] none = new bool[4];
        void Segment()
        {
            bool analog = rng.NextDouble() < 0.4;
            void On(int n, int h, int v, bool j = false) => Frames(n, analog ? none : Dirs(h, v), analog ? Dirs(h, v) : none, j);
            void OnB(int n, int h, int v, int b) => FramesB(n, analog ? none : Dirs(h, v), analog ? Dirs(h, v) : none, b);
            int h = rng.NextDouble() < 0.75 ? 1 : -1, v = rng.Next(-1, 2);
            double r = rng.NextDouble();
            if (attackMode && rng.NextDouble() < 0.65)
            {
                // Attacks and dodges. Directions: 0 none, else h/v.
                int dh = rng.NextDouble() < 0.5 ? 0 : (rng.NextDouble() < 0.7 ? h : -h);
                double a = rng.NextDouble();
                if (a < 0.25)
                {
                    // Attack taps, standing or moving, with varied gaps.
                    for (int i = rng.Next(1, 6); i > 0; i--) { OnB(rng.Next(1, 4), dh, rng.NextDouble() < 0.3 ? v : 0, ButtonAttack); OnB(rng.Next(0, 25), dh, 0, 0); }
                    OnB(rng.Next(10, 40), 0, 0, 0);
                }
                else if (a < 0.37)
                {
                    // Hold attack (heavy swing), sometimes long enough to charge.
                    OnB(rng.Next(15, 90), dh, 0, ButtonAttack);
                    OnB(rng.Next(20, 60), 0, 0, 0);
                }
                else if (a < 0.52)
                {
                    // Jump, then attack in the air (dive kick, aerial combo), sometimes after a super jump.
                    OnB(rng.Next(1, 6), dh, v, ButtonJump);
                    if (rng.NextDouble() < 0.35) { OnB(rng.Next(1, 6), dh, v, 0); OnB(rng.Next(1, 4), dh, v, ButtonJump); }
                    OnB(rng.Next(2, 40), dh, v, 0);
                    for (int i = rng.Next(1, 4); i > 0; i--) { OnB(rng.Next(1, 3), dh, v, ButtonAttack); OnB(rng.Next(2, 15), dh, v, 0); }
                    OnB(rng.Next(20, 60), 0, 0, 0);
                }
                else if (a < 0.60)
                {
                    // Jump and attack together: rising kick.
                    OnB(rng.Next(1, 4), dh, 0, ButtonJump | ButtonAttack);
                    OnB(rng.Next(10, 50), dh, 0, 0);
                    if (rng.NextDouble() < 0.5) OnB(rng.Next(1, 3), dh, 0, ButtonAttack);
                    OnB(rng.Next(30, 70), 0, 0, 0);
                }
                else if (a < 0.75)
                {
                    // Sprint, then attack (shoulder bash) or jump (sliding kick).
                    OnB(20, 0, 0, 0);
                    OnB(rng.Next(2, 6), h, 0, 0);
                    OnB(rng.Next(2, 8), 0, 0, 0);
                    OnB(rng.Next(10, 40), h, 0, 0);
                    OnB(rng.Next(1, 4), h, 0, rng.NextDouble() < 0.5 ? ButtonAttack : ButtonJump);
                    OnB(rng.Next(10, 50), rng.NextDouble() < 0.5 ? h : 0, 0, 0);
                    OnB(rng.Next(20, 50), 0, 0, 0);
                }
                else
                {
                    // Backflip or round-off (toward facing), sometimes followed by an attack (flying kick).
                    OnB(rng.Next(1, 4), dh, rng.NextDouble() < 0.2 ? v : 0, ButtonBackflip);
                    OnB(rng.Next(2, 25), dh, 0, 0);
                    if (rng.NextDouble() < 0.5) OnB(rng.Next(1, 3), dh, 0, ButtonAttack);
                    OnB(rng.Next(30, 70), 0, 0, 0);
                }
                return;
            }
            if (r < 0.3)
            {
                // Hold a direction, sometimes jumping partway.
                int n = rng.Next(10, 70), at = rng.NextDouble() < 0.4 ? rng.Next(n) : -1;
                for (int i = 0; i < n; i++) On(1, rng.NextDouble() < 0.9 ? h : 0, v, i >= at && at >= 0 && i < at + rng.Next(1, 20));
            }
            else if (r < 0.6)
            {
                // Double-tap sprint: tap, release, press and hold; steer in depth; then release or reverse.
                // Start after a pause so no earlier jump press is still buffered.
                Frames(20, none, none);
                On(rng.Next(2, 7), h, 0);
                Frames(rng.Next(2, 9), none, none);
                int run = rng.Next(15, 100);
                // (Jumping during a sprint starts a sliding kick, an attack; attacks aren't covered yet.)
                for (int i = 0; i < run; i++) On(1, h, i > run / 3 && rng.NextDouble() < 0.5 ? v : 0);
                double end = rng.NextDouble();
                if (end < 0.5) Frames(rng.Next(5, 40), none, none);
                else On(rng.Next(5, 30), -h, 0);
            }
            else if (r < 0.72)
            {
                // Jump, with a quick second press (super jump) half the time.
                On(rng.Next(1, 12), h, v, true);
                if (rng.NextDouble() < 0.5) { On(rng.Next(1, 8), h, v); On(rng.Next(1, 15), h, v, true); }
                On(rng.Next(20, 60), rng.NextDouble() < 0.5 ? h : -h, v);
            }
            else if (r < 0.82)
            {
                // Stand still long enough for the idle variations.
                Frames(rng.Next(60, 420), none, none);
            }
            else
            {
                // Quick taps and turnarounds.
                for (int i = rng.Next(2, 8); i > 0; i--) { On(rng.Next(1, 10), rng.NextDouble() < 0.5 ? 1 : -1, rng.Next(-1, 2)); Frames(rng.Next(0, 6), none, none); }
            }
        }
        for (int f = 0; f < frames; f++)
        {
            if (queue.Count == 0)
            {
                // PLYSCRIPT=period,dx;buttons,from,length;...: each period of frames holds d-pad dx and presses
                // each group's buttons (Button* bits) for `length` frames from `from` frames in. For checking
                // a specific input pattern; otherwise the random script.
                if (Environment.GetEnvironmentVariable("PLYSCRIPT") is string script)
                {
                    var parts = script.Split(';').Select(g => g.Split(',').Select(int.Parse).ToArray()).ToArray();
                    int period = parts[0][0];
                    bool[] dirs = parts[0][1] != 0 ? Dirs(parts[0][1], 0) : none;
                    for (int i = 0; i < period; i++)
                    {
                        int b = 0;
                        foreach (var g in parts.Skip(1))
                            if (i >= g[1] && i < g[1] + g[2]) b |= g[0];
                        FramesB(1, dirs, none, b);
                    }
                }
                else
                {
                    Segment();
                }
            }
            var step = queue.Dequeue();
            dig = step.d; ana = step.a; buttons = step.b;
            // Jumping during a sprint starts a sliding kick (an attack); movement traces leave attacks out.
            if (!attackMode && fsm.CurrentState == 2) buttons &= ~ButtonJump;

            Vector2 Dir(bool[] d) => new Vector2((d[3] ? 1 : 0) - (d[2] ? 1 : 0), (d[0] ? 1 : 0) - (d[1] ? 1 : 0));
            Vector2 Pressed(bool[] d, bool[] p) => new Vector2((d[3] && !p[3] ? 1 : 0) - (d[2] && !p[2] ? 1 : 0), (d[0] && !p[0] ? 1 : 0) - (d[1] && !p[1] ? 1 : 0));
            var analogVec = Dir(ana);
            if (analogVec != Vector2.Zero) analogVec = Vector2.Normalize(analogVec); // a stick at full tilt
            controller.Analog = analogVec;
            controller.Digital = Dir(dig);
            controller.AnalogPressed = Pressed(ana, prevAna);
            controller.DigitalPressed = Pressed(dig, prevDig);
            controller.Held = buttons;
            controller.Pressed = buttons & ~prevButtons;
            Array.Copy(dig, prevDig, 4); Array.Copy(ana, prevAna, 4); prevButtons = buttons;

            // The scene's frame order: objects pre-tick and tick, collision, post-tick, then the camera.
            player.PreTick();
            try
            {
                player.Tick(dt);
            }
            catch (Exception e) when (attackMode)
            {
                Console.WriteLine($"  stopped at frame {f} in {fsm.CurrentStateName}: {e}");
                break;
            }
            catch (Exception) when (fsm.CurrentState > 5 && fsm.CurrentState != 90)
            {
                // Entered an attack (e.g. a buffered jump turning a sprint into a sliding kick), which needs
                // enemies to target; attacks aren't covered yet, so the trace ends here.
                Console.WriteLine($"  stopped at frame {f}: entered {fsm.CurrentStateName}");
                break;
            }
            if (!attackMode && fsm.CurrentState > 5 && fsm.CurrentState != 90)
            {
                Console.WriteLine($"  stopped at frame {f}: entered {fsm.CurrentStateName}");
                break;
            }
            scene.CollisionManager.Tick(dt);
            player.PostTick(dt);
            // The object layer then refreshes on-screen visibility (used to end a drop-in spawn).
            player.UpdateScreenVisibility();
            camera.UpdatePosition(dt);

            var body = player.BodyComponent;
            if (Environment.GetEnvironmentVariable("PLYDEBUG") == "1" && f >= 27 && f <= 30)
            {
                object F(string n) => typeof(Paris.Game.Actor.Player).GetField(n, All)?.GetValue(player)
                    ?? typeof(Paris.Game.Actor.Character).GetField(n, All)?.GetValue(player)
                    ?? player.GetType().GetProperty(n, All)?.GetValue(player);
                var bufs = (float[])F("_actionBackBuffers");
                Console.WriteLine($"    auth {F("HasAuthority")} frozen {F("IsFrozen")} waitRelease {F("_isWaitingToReleaseInputDir")} attackState {F("_currentAttackState")} bufs [{string.Join(",", bufs ?? new float[0])}] superJump {F("_isSuperJump")} mutation {F("IsMutationApplied")}");
                var chk = typeof(Paris.Game.Actor.Player).GetMethod("CheckHeavyAttack", All);
                Console.WriteLine($"    CheckHeavyAttack(rise only) = {chk.Invoke(player, new object[] { 0f, true, false })}");
            }
            rows.Add(new[] {
                controller.Analog.X, controller.Analog.Y, controller.Digital.X, controller.Digital.Y,
                controller.AnalogPressed.X, controller.AnalogPressed.Y, controller.DigitalPressed.X, controller.DigitalPressed.Y,
                (controller.Held & ButtonJump) != 0 ? 1 : 0, (controller.Pressed & ButtonJump) != 0 ? 1 : 0,
                player.Position.X, player.Position.Y, player.Position.Z,
                body.Displacement.Speed.X, body.Displacement.Speed.Y, body.Displacement.Speed.Z, body.FloorHeight,
                fsm.CurrentState, player.Animator.CurrentAnimationID, player.Animator.CurrentFrameID,
                player.HorizontalFlipped ? 1 : 0, camera.Position.X, camera.Position.Y,
                body.PlayfieldCollision.X, body.PlayfieldCollision.Y, body.PlayfieldCollision.Z,
                body.CameraCollision.X, body.CameraCollision.Y,
                (float)typeof(Paris.Game.Actor.Player).GetField("_idleWaitTimer", All).GetValue(player),
                (bool)typeof(Paris.Game.Actor.Player).GetField("_spawnDroppingIn", All).GetValue(player) ? 1 : 0,
                player.IsVisibleOnScreen ? 1 : 0,
                // v3: all buttons, and the attack phase.
                controller.Held, controller.Pressed,
                (int)typeof(Paris.Game.Actor.Character).GetField("_currentAttackState", All).GetValue(player) });
            if (Environment.GetEnvironmentVariable("PLYDEBUG") == "1" && (f < 400))
                Console.WriteLine($"  f{f} in {controller.Digital}/{controller.Analog} b{controller.Held}/{controller.Pressed} state {fsm.CurrentStateName} anim {player.Animator.CurrentAnimationName}:{player.Animator.CurrentFrameID} pos {player.Position} spd {body.Displacement.Speed} en {body.Enabled}/{body.Displacement.Enabled}");
        }

        Directory.CreateDirectory(Path.GetDirectoryName(outPath));
        using var w = new BinaryWriter(File.Create(outPath));
        w.Write(0x594C5054u); // "TPLY"
        w.Write(3);
        w.Write(spawn.X); w.Write(spawn.Y); w.Write(spawn.Z);
        w.Write(rows.Count);
        w.Write(rows[0].Length);
        foreach (var row in rows)
            foreach (var v in row)
                w.Write(v);
        Console.WriteLine($"{scenePath}: {rows.Count} frames");
    }
}

// The offline network manager's type: the game's, minus the online lobby calls (survival's GameInfo.StartSurvival and
// SurvivalInfo.CheckShouldLockLobby lock the lobby through Epic's interface, which isn't there).
class OfflineNetworkManager : Paris.Engine.System.Networking.NetworkManager
{
    public override void ChangeLobbyLocked(bool isLocked) { }
}
