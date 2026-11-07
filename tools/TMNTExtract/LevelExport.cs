using System.Collections;
using System.Globalization;
using System.Reflection;
using System.Text;
using Microsoft.Xna.Framework;
using Paris.Engine;
using Paris.Engine.Scene;

// Exports a stage's gameplay objects as the game has them once the stage is set up (templates applied,
// Reset done), in the order the game ticks them, with every public property; plus the game's attack list
// and global settings. tools/pack_level.py packs what TMN3DS uses. Nothing here ships.
//
//   TMNTExtract <gameDir> level <stageIndex> <out.json>
static class LevelExport
{
    const BindingFlags Inst = BindingFlags.Instance | BindingFlags.Public;

    // A cutscene file on its own (as the CutsceneContext plays one: the stages' endings), dumped as the level's are.
    public static void RunCutscene(string cutscenePath, string outPath)
    {
        var cs = Paris.Engine.Context.ContextManager.Singleton.LoadContent<Paris.Engine.Cutscenes.Cutscene>(cutscenePath, false, true);
        var sb = new StringBuilder();
        var w = new JsonOut(sb);
        Dump(w, cs, -2, true);
        // The English text its dialog actions show (their LocIDs), and the CutsceneContext's skip prompt
        var loc = Paris.Engine.Context.ContextManager.Singleton.LoadContent<List<List<string>>>(
            Paris.Engine.System.Localisation.LocManager.LOCMANAGER_ROOT_PATH + "English", true);
        var locById = new Dictionary<string, string>();
        foreach (var row in loc) if (row.Count >= 2) locById[row[0]] = row[1];
        var ids = new List<string> { "mnuHoldToSkip" };
        foreach (var ch in cs.Chapters)
            foreach (var a in ch.Actions)
                if (a is Paris.Engine.Cutscenes.DialogAction da && !da.TextID.IsEmpty && !ids.Contains(da.TextID.ID))
                    ids.Add(da.TextID.ID);
        sb.Length--; // (the cutscene's closing brace)
        sb.Append(",\"strings\":{");
        for (int i = 0; i < ids.Count; i++)
        {
            if (i > 0) sb.Append(',');
            var sw = new JsonOut(sb);
            sw.Key(ids[i]);
            sw.Value(locById.TryGetValue(ids[i], out var s) ? s : "");
        }
        sb.Append("}}");
        File.WriteAllText(outPath, sb.ToString());
        Console.WriteLine($"{outPath}: {cs.Casting.Count} casts");
    }

    // Each dialog action's text as the game's Dialog lays it out in its cast's box (its lines), to check the port's
    public static void RunDialogLines(string cutscenePath)
    {
        var cs = Paris.Engine.Context.ContextManager.Singleton.LoadContent<Paris.Engine.Cutscenes.Cutscene>(cutscenePath, false, true);
        var loc = Paris.Engine.Context.ContextManager.Singleton.LoadContent<List<List<string>>>(
            Paris.Engine.System.Localisation.LocManager.LOCMANAGER_ROOT_PATH + "English", true);
        var locById = new Dictionary<string, string>();
        foreach (var row in loc) if (row.Count >= 2) locById[row[0]] = row[1];
        // (the renderer and the game's fonts, as SceneTrace.SetupStage makes them)
        PlayerTrace.InitGameGlobals();
        Paris.Engine.Data.EngineSettings.Singleton.GameLoaded();
        var all = BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public;
        var renderer = new Paris.Engine.Graphics.Renderer(GameData.Graphics.GraphicsDevice, true, GameData.Game.Window);
        typeof(Paris.Engine.Graphics.Renderer).GetField("_graphics", all).SetValue(renderer, GameData.Graphics);
        typeof(Paris.Engine.Graphics.Renderer).GetField("_game", all).SetValue(renderer, GameData.Game);
        renderer.Init();
        renderer.LoadFonts(Paris.Engine.Data.EngineSettings.Singleton.GameFontList);
        foreach (var ch in cs.Chapters)
            foreach (var a in ch.Actions)
                if (a is Paris.Engine.Cutscenes.DialogAction da)
                {
                    var cast = cs.Casting.Find(c => c.Id == a.Cast) as Paris.Engine.Cutscenes.DialogCutsceneCast;
                    var dlg = (Paris.Engine.DialogSystem.Dialog)typeof(Paris.Engine.Cutscenes.DialogCutsceneCast)
                        .GetField("_dialog", BindingFlags.Instance | BindingFlags.NonPublic).GetValue(cast);
                    dlg.Init();
                    dlg.Play(locById.TryGetValue(da.TextID.ID, out var s) ? s : "", da.Duration);
                    Console.WriteLine($"{da.TextID.ID}: {dlg.LinesPerBox} per box");
                    foreach (var l in dlg.Lines) Console.WriteLine("  |" + l + "|");
                }
    }

    // Some LocIDs' English text (the menus' strings the port needs), as a JSON object
    // Story mode's data: the power levels (PowerLevels\PowerLevels), each stage's challenges per difficulty (their
    // English texts as ChallengeInfo.GetChallengeTitle / GetChallengeCompleteTitle / GetChallengeFailTitle make them),
    // cameos and side mission collectibles (StageData\StagesData), and the English strings `ids`.
    public static void RunStory(string contentDir, string outPath, IEnumerable<string> ids)
    {
        var loc = Paris.Engine.Context.ContextManager.Singleton.LoadContent<List<List<string>>>(
            Paris.Engine.System.Localisation.LocManager.LOCMANAGER_ROOT_PATH + "English", true);
        var locById = new Dictionary<string, string>();
        foreach (var row in loc) if (row.Count >= 2) locById[row[0]] = row[1];
        string S(string id) => locById.TryGetValue(id, out var s) ? s : "";
        var pls = (Paris.Game.System.Progression.PowerLevelList)GameData.LoadPbn(Path.Combine(contentDir, "PowerLevels", "PowerLevels.zpbn"));
        var stages = (Paris.Game.System.StageList)GameData.LoadPbn(Path.Combine(contentDir, "StageData", "StagesData.zpbn"));
        var sb = new StringBuilder();
        var w = new JsonOut(sb);
        w.BeginObject();
        w.Key("powerLevels"); w.BeginArray();
        foreach (var pl in pls.Items)
        {
            w.BeginObject();
            w.Key("level"); w.Value(pl.PowerLevel);
            w.Key("scoreCost"); w.Value(pl.ScoreCost);
            w.Key("type"); w.Value(pl.Type.ToString());
            w.Key("bonusType"); w.Value(pl.BonusType.ToString());
            w.Key("amount"); w.Value(pl.Amount);
            w.Key("characterUnlock"); w.Value(pl.CharacterUnlock ?? "");
            w.Key("unlocksId"); w.Value(pl.Unlocks?.ID ?? "");
            w.Key("unlocks"); w.Value(S(pl.Unlocks?.ID ?? ""));
            w.EndObject();
        }
        w.EndArray();
        w.Key("stages"); w.BeginArray();
        foreach (var st in stages.Items)
        {
            st.Setup(); // (EpisodeNumber from its name)
            w.BeginObject();
            w.Key("name"); w.Value(st.Name);
            w.Key("index"); w.Value(st.Index);
            w.Key("episode"); w.Value(st.EpisodeNumber);
            w.Key("debugOnly"); w.Value(st.IsDebugOnly);
            w.Key("challenges"); w.BeginArray();
            foreach (var list in new[] { st.ChallengesEasy, st.ChallengesMedium, st.ChallengesHard })
            {
                w.BeginArray();
                foreach (var c in list)
                {
                    string type = c.Type.ToString();
                    string enemy = S("mnuChallengeEnemies" + c.ChallengeItemName1 + "Name");
                    string action1 = S("mnuChallenge" + c.ChallengeItemName1 + "Name"), action2 = S("mnuChallenge" + c.ChallengeItemName2 + "Name");
                    string Fmt(string id, bool fail)
                    {
                        string f = S(id);
                        switch (c.Type)
                        {
                            case Paris.Game.Actor.ChallengeInfo.ChallengeType.DefeatEnemies:
                            case Paris.Game.Actor.ChallengeInfo.ChallengeType.DefeatEnemiesUsingAttack:
                                return fail ? "" : string.Format(f, c.Count, enemy, action2);
                            case Paris.Game.Actor.ChallengeInfo.ChallengeType.HurtFrom:
                                return string.Format(f, c.Count, action1);
                            case Paris.Game.Actor.ChallengeInfo.ChallengeType.TossBreak:
                            case Paris.Game.Actor.ChallengeInfo.ChallengeType.PerformActions:
                                return fail ? "" : string.Format(f, c.Count, action1);
                            case Paris.Game.Actor.ChallengeInfo.ChallengeType.TossEnemiesInPit:
                                return fail ? "" : string.Format(f, c.Count);
                            case Paris.Game.Actor.ChallengeInfo.ChallengeType.PlayerGrabbed:
                                return string.Format(f, c.Count);
                            default:
                                return f;
                        }
                    }
                    w.BeginObject();
                    w.Key("id"); w.Value(c.Id.ToString());
                    w.Key("type"); w.Value(type);
                    w.Key("count"); w.Value(c.Count);
                    w.Key("item1"); w.Value(c.ChallengeItemName1 ?? "");
                    w.Key("item2"); w.Value(c.ChallengeItemName2 ?? "");
                    w.Key("title"); w.Value(Fmt("mnuChallenge" + type + "Title", false));
                    w.Key("completed"); w.Value(Fmt("mnuChallenge" + type + "Completed", false));
                    w.Key("failed"); w.Value(Fmt("mnuChallenge" + type + "Fail", true));
                    w.EndObject();
                }
                w.EndArray();
            }
            w.EndArray();
            w.Key("cameos"); w.BeginArray();
            foreach (var cm in st.CameoPickups)
            {
                w.BeginObject();
                w.Key("id"); w.Value(cm.ID.ToString());
                w.Key("cameo"); w.Value(cm.Cameo.ToString());
                w.EndObject();
            }
            w.EndArray();
            w.Key("collectibles"); w.BeginArray();
            foreach (var cl in st.SideMissionCollectibles)
            {
                w.BeginObject();
                w.Key("id"); w.Value(cl.ID.ToString());
                w.Key("collectible"); w.Value(cl.Collectible.ToString());
                w.EndObject();
            }
            w.EndArray();
            w.EndObject();
        }
        w.EndArray();
        w.Key("strings"); w.BeginObject();
        foreach (var id in ids)
        {
            w.Key(id); w.Value(S(id));
        }
        w.EndObject();
        w.EndObject();
        File.WriteAllText(outPath, sb.ToString());
    }

    // Story mode's world map (GameSettings.GameContextWorldMap's scene, its HUD WorldMap): the scene for the stage
    // packer (StageExport) and every object of it, its properties (waypoints, paths, the vehicle, the camera...), the
    // game set up as for a stage (its HUD's menus need the input and fonts). Into <outDir>/worldmap.json.
    public static void RunWorldMap(string contentDir, string outDir) =>
        RunSceneObjects(contentDir, Paris.Game.Data.GameSettings.Singleton.GameContextWorldMap, outDir, "worldmap.json");

    // The same for another of the game's scenes (the How To Play's, GameContextHowToPlay: its sequences, their
    // enemies): into <outDir>/<outName>
    public static void RunSceneObjects(string contentDir, string scenePath, string outDir, string outName)
    {
        var all = BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public;
        PlayerTrace.InitGameGlobals();
        Paris.Engine.Data.EngineSettings.Singleton.GameLoaded();
        Paris.Game.Data.GameSettings.Singleton.GameLoaded();
        var renderer = new Paris.Engine.Graphics.Renderer(GameData.Graphics.GraphicsDevice, true, GameData.Game.Window);
        typeof(Paris.Engine.Graphics.Renderer).GetField("_graphics", all).SetValue(renderer, GameData.Graphics);
        typeof(Paris.Engine.Graphics.Renderer).GetField("_game", all).SetValue(renderer, GameData.Game);
        renderer.Init();
        try { renderer.LoadFonts(Paris.Engine.Data.EngineSettings.Singleton.GameFontList); } catch { }
        new Paris.System.Input.InputManager().Init();
        var actions = new Paris.System.Input.InputActionManager();
        actions.Load(Paris.Engine.Data.EngineSettings.Singleton.ActionSets);
        actions.Init();
        actions.Reset();
        Directory.CreateDirectory(Path.Combine(outDir, Path.GetDirectoryName(scenePath)));
        StageExport.Export(contentDir, scenePath, Path.Combine(outDir, scenePath + ".json"));
        var scene = (Scene2d)GameData.LoadPbn(Path.Combine(contentDir, scenePath + ".zpbn"));
        var sb = new StringBuilder();
        var w = new JsonOut(sb);
        w.BeginObject();
        w.Key("scene"); w.Value(scenePath);
        w.Key("objects"); w.BeginArray();
        foreach (var god in scene.GameObject2dList)
        {
            var go = god.GameObject;
            if (go == null) continue;
            w.BeginObject();
            w.Key("type"); w.Value(go.GetType().Name);
            w.Key("baseTypes"); w.BeginArray();
            for (var bt = go.GetType().BaseType; bt != null && bt != typeof(object); bt = bt.BaseType) w.Value(bt.Name);
            w.EndArray();
            w.Key("template"); w.Value(god.GameObjectTemplate);
            w.Key("props"); Dump(w, go, 0, true);
            w.EndObject();
        }
        w.EndArray();
        w.Key("groups"); w.BeginObject();
        var indexOf = new Dictionary<object, int>(ReferenceEqualityComparer.Instance);
        int oi = 0;
        foreach (var god in scene.GameObject2dList)
            if (god.GameObject != null) indexOf[god.GameObject] = oi++;
        foreach (var g in scene.Groups)
        {
            w.Key(g.Name); w.BeginObject();
            w.Key("type"); w.Value(g.Type.ToString());
            w.Key("members"); w.BeginArray();
            foreach (var m in g.Members)
            {
                var data = scene.GetGameObjectDataByID(m.Key);
                w.Value(data?.GameObject != null && indexOf.TryGetValue(data.GameObject, out int idx) ? idx : -1);
            }
            w.EndArray(); w.EndObject();
        }
        w.EndObject();
        w.EndObject();
        File.WriteAllText(Path.Combine(outDir, outName), sb.ToString());
        Console.WriteLine($"{scenePath}: {oi} objects");
    }

    // Survival mode's global data: the dimensions (Survival\Dimensions), the waves (Survival\Waves), the survival power
    // levels, the player mutations (the boss transformations), as the game loads them at startup.
    //   TMNTExtract <gameDir> survivaldata <out.json>
    public static void RunSurvivalData(string outPath)
    {
        PlayerTrace.InitGameGlobals();
        Paris.Game.System.SurvivalDimensionList.Load();
        Paris.Game.System.SurvivalWaveList.Load();
        Paris.Game.System.Progression.SurvivalPowerLevelList.Load();
        var sb = new StringBuilder();
        var w = new JsonOut(sb);
        w.BeginObject();
        w.Key("dimensions"); w.BeginArray();
        foreach (var d in Paris.Game.System.SurvivalDimensionList.Singleton.Items) Dump(w, d, 1, false);
        w.EndArray();
        w.Key("waves"); w.BeginArray();
        foreach (var x in Paris.Game.System.SurvivalWaveList.Singleton.Items) Dump(w, x, 1, false);
        w.EndArray();
        w.Key("powerLevels"); w.BeginArray();
        foreach (var x in Paris.Game.System.Progression.SurvivalPowerLevelList.Singleton.Items) Dump(w, x, 1, false);
        w.EndArray();
        w.Key("mutations"); w.BeginArray();
        foreach (var x in Paris.Game.Data.PlayerMutationList.Singleton.Items) Dump(w, x, 1, false);
        w.EndArray();
        w.EndObject();
        File.WriteAllText(outPath, sb.ToString());
        Console.WriteLine($"{outPath}: {Paris.Game.System.SurvivalDimensionList.Singleton.Items.Count} dimensions, {Paris.Game.System.SurvivalWaveList.Singleton.Items.Count} waves");
    }

    public static void RunStrings(string outPath, IEnumerable<string> ids)
    {
        var loc = Paris.Engine.Context.ContextManager.Singleton.LoadContent<List<List<string>>>(
            Paris.Engine.System.Localisation.LocManager.LOCMANAGER_ROOT_PATH + "English", true);
        var locById = new Dictionary<string, string>();
        foreach (var row in loc) if (row.Count >= 2) locById[row[0]] = row[1];
        var sb = new StringBuilder();
        var w = new JsonOut(sb);
        w.BeginObject();
        foreach (var id in ids)
        {
            w.Key(id);
            w.Value(locById.TryGetValue(id, out var s) ? s : "");
        }
        w.EndObject();
        File.WriteAllText(outPath, sb.ToString());
        Console.WriteLine($"{outPath}: {ids.Count()} strings");
    }

    // CreditsData.TEAM (the CreditsMenu's list), its categories in English
    public static void RunCredits(string outPath)
    {
        var loc = Paris.Engine.Context.ContextManager.Singleton.LoadContent<List<List<string>>>(
            Paris.Engine.System.Localisation.LocManager.LOCMANAGER_ROOT_PATH + "English", true);
        var locById = new Dictionary<string, string>();
        foreach (var row in loc) if (row.Count >= 2) locById[row[0]] = row[1];
        var idField = typeof(Paris.Game.Data.CreditsData.CreditInfo).GetField("_categoryNameID", BindingFlags.Instance | BindingFlags.NonPublic);
        var nameField = typeof(Paris.Game.Data.CreditsData.CreditInfo).GetField("_categoryName", BindingFlags.Instance | BindingFlags.NonPublic);
        var sb = new StringBuilder();
        var w = new JsonOut(sb);
        w.BeginArray();
        foreach (var c in Paris.Game.Data.CreditsData.TEAM)
        {
            w.BeginObject();
            if (c is Paris.Game.Data.CreditsData.CreditInfoLegal legal)
            {
                w.Key("legal"); w.BeginArray();
                foreach (var l in legal.Legal) w.Value(l);
                w.EndArray();
            }
            // (CreditInfo.Category: its LocID's English text, or its plain name)
            var id = idField.GetValue(c) as Paris.Engine.System.Localisation.LocID;
            string cat = id != null && !id.IsEmpty ? (locById.TryGetValue(id.ID, out var s) ? s : "") : (nameField.GetValue(c) as string ?? "");
            w.Key("category"); w.Value(cat);
            w.Key("sectionStart"); w.Value(c.SectionStart);
            w.Key("names");
            if (c.Names == null) w.Null();
            else { w.BeginArray(); foreach (var n in c.Names) w.Value(n); w.EndArray(); }
            w.EndObject();
        }
        w.EndArray();
        File.WriteAllText(outPath, sb.ToString());
        Console.WriteLine($"{outPath}: {Paris.Game.Data.CreditsData.TEAM.Length} credits");
    }

    // sceneIndex: which of the stage's scenes (rooms) to dump; another than the first is entered as Stage.GotoRoom does.
    // stageIndex -1: the How To Play's scene instead (GameContextHowToPlay, as SceneTrace.SetupHowToPlay sets it up: no
    // player yet, its sequences add theirs).
    public static void Run(int stageIndex, string outPath, int sceneIndex = 0, string survivalDimension = null)
    {
        bool howToPlay = stageIndex < 0 && survivalDimension == null;
        bool survival = survivalDimension != null;
        string scenePath;
        if (survival)
        {
            // (a survival dimension: its packed scene as SurvivalManager.LoadDimension sets it up, every wave's objects
            // still in the list: OnDimensionLoaded takes them out next)
            SceneTrace.SetupSurvival(1, 1, "Leo", survivalDimension, out _, out _);
            scenePath = Paris.Game.GameInfo.Singleton.SurvivalInfo.CurrentDimension.PackedScenePath;
        }
        else if (howToPlay)
        {
            SceneTrace.SetupHowToPlay(1, out _, out _);
            scenePath = Paris.Game.Data.GameSettings.Singleton.GameContextHowToPlay;
        }
        else
        {
            var stage = SceneTrace.SetupStage(stageIndex, "Leo", Vector3.Zero, 1, out _, out _);
            if (sceneIndex > 0)
                ((Paris.Game.System.Stage)stage).GotoRoom(sceneIndex, true);
            scenePath = Paris.Game.GameInfo.Singleton.CurrentStageData.ScenePaths[sceneIndex];
        }
        var scene = Scene2d.Active;
        var sb = new StringBuilder();
        var w = new JsonOut(sb);
        w.BeginObject();
        w.Key("stage"); w.Value(stageIndex);
        w.Key("scene"); w.Value(scenePath);
        // (SCNSTORY=1: exported in story mode, its objects as Scene2d.Init leaves them in a story game)
        w.Key("gameMode"); w.Value(Paris.Game.GameInfo.Singleton.GameMode.ToString());
        // The stage's voice lines (Stage.Reset's generic intro line, GameContextManager's title card one)
        w.Key("skipGenericIntroVO"); w.Value(!howToPlay && !survival && Paris.Game.GameInfo.Singleton.CurrentStageData.SkipGenericIntroVO);
        w.Key("titleCardVO"); w.Value(howToPlay || survival ? "" : Paris.Game.GameInfo.Singleton.CurrentStageData.TitleCardVO?.ID ?? "");
        // Every object in the game's tick order (the scene's object list after setup).
        w.Key("objects");
        w.BeginArray();
        foreach (var god in scene.GameObject2dList)
        {
            var go = god.GameObject;
            if (go == null) continue;
            w.BeginObject();
            w.Key("type"); w.Value(go.GetType().Name);
            w.Key("baseTypes"); w.BeginArray();
            for (var t = go.GetType().BaseType; t != null && t != typeof(object); t = t.BaseType) w.Value(t.Name);
            w.EndArray();
            w.Key("template"); w.Value(god.GameObjectTemplate);
            w.Key("pool"); w.Value(god.PoolObject);
            // An enemy's AnimatedSpawnCoordinator (it creates its own, added to the scene by its Reset): its name
            if (go is Paris.Game.Actor.EnemySpawn es &&
                typeof(Paris.Game.Actor.EnemySpawn).GetField("_spawnCoordinator", BindingFlags.Instance | BindingFlags.NonPublic)?.GetValue(es) is GameObject2d coord)
            {
                w.Key("spawnCoordinator"); w.Value(coord.Name);
            }
            w.Key("props"); Dump(w, go, 0, true);
            WriteAnimatorAnim(w, go);
            w.EndObject();
        }
        w.EndArray();
        // Object pools (GameObjectPoolManager): the objects spawners take from, as set up with the stage
        // (initialised, not yet reset), in pool order.
        w.Key("pools");
        w.BeginArray();
        var poolsField = typeof(GameObjectPoolManager).GetField("_pools", BindingFlags.Instance | BindingFlags.NonPublic);
        var pools = (Dictionary<string, List<Paris.Engine.Graphics.Playfield.GameObjectData>>)poolsField.GetValue(GameObjectPoolManager.Singleton);
        foreach (var kv in pools)
        {
            w.BeginObject();
            w.Key("key"); w.Value(kv.Key);
            w.Key("objects");
            w.BeginArray();
            foreach (var god in kv.Value)
            {
                var go = god.GameObject;
                w.BeginObject();
                w.Key("type"); w.Value(go.GetType().Name);
                w.Key("template"); w.Value(god.GameObjectTemplate);
                w.Key("props"); Dump(w, go, 0, true);
                WriteAnimatorAnim(w, go);
                w.EndObject();
            }
            w.EndArray();
            w.EndObject();
        }
        w.EndArray();
        // Particle systems (ParticleSystemProject) used by the scene's and the pools' ParticleFX, by path.
        w.Key("particles");
        w.BeginObject();
        var particlePaths = new List<string>();
        void AddParticleFX(object o)
        {
            if (o is Paris.Engine.Graphics.ParticleFX pfx)
                foreach (var d in pfx.Definitions)
                    if (!string.IsNullOrEmpty(d.Path) && !particlePaths.Contains(d.Path)) particlePaths.Add(d.Path);
            // (and projectiles' trails)
            if (o is Paris.Game.Actor.Projectile pr && !string.IsNullOrEmpty(pr.TrailParticleSystemPath) &&
                !particlePaths.Contains(pr.TrailParticleSystemPath))
                particlePaths.Add(pr.TrailParticleSystemPath);
        }
        foreach (var god in scene.GameObject2dList) AddParticleFX(god.GameObject);
        foreach (var kv in pools) foreach (var god in kv.Value) AddParticleFX(god.GameObject);
        foreach (var path in particlePaths)
        {
            var proj = Paris.Engine.Context.ContextManager.Singleton.LoadContent<Paris.Engine.Graphics.ParticleSystemProject>(path);
            w.Key(path); Dump(w, proj, -6, true);
        }
        w.EndObject();
        // The cutscenes the scene's CutscenePlayers play (their casts, and their actions by chapter), by path.
        w.Key("cutscenes");
        w.BeginObject();
        var cutscenePaths = new HashSet<string>();
        foreach (var god in scene.GameObject2dList)
            if (god.GameObject is Paris.Engine.Cutscenes.CutscenePlayer cp && cp.Cutscene != null && cutscenePaths.Add(cp.CutscenePath))
            {
                w.Key(cp.CutscenePath); Dump(w, cp.Cutscene, -2, true);
            }
        w.EndObject();
        // The English text of the cutscenes' text casts (their LocIDs).
        w.Key("strings");
        w.BeginObject();
        var loc = Paris.Engine.Context.ContextManager.Singleton.LoadContent<List<List<string>>>(
            Paris.Engine.System.Localisation.LocManager.LOCMANAGER_ROOT_PATH + "English", true);
        var locById = new Dictionary<string, string>();
        foreach (var row in loc) if (row.Count >= 2) locById[row[0]] = row[1];
        var textIds = new HashSet<string>();
        foreach (var god in scene.GameObject2dList)
            if (god.GameObject is Paris.Engine.Cutscenes.CutscenePlayer cp2 && cp2.Cutscene != null)
                foreach (var cast in cp2.Cutscene.Casting)
                    if (cast is Paris.Engine.Cutscenes.TextCutsceneCast tc && !tc.TextID.IsEmpty && textIds.Add(tc.TextID.ID))
                    {
                        w.Key(tc.TextID.ID); w.Value(locById.TryGetValue(tc.TextID.ID, out var str) ? str : "");
                    }
        // ...and the HUD's: hits, score popups, the characters' short names, the bosses' bar names.
        var hudIds = new List<string> { "hudHit", "hudHits", "mnuScorePopupFormat", "mnuInfiniteNinjaPowerPopup" };
        // (and the stages' title cards: GameContextManager's episode names, numbers and locations)
        hudIds.Add("lvlEpisodeNumber");
        hudIds.Add("lvlLocation");
        for (int ep = 1; ep <= 16; ep++) hudIds.Add("lvlEpisodeName" + ep.ToString("00"));
        hudIds.AddRange(new[] { "lvlLocationChannelSix", "lvlLocationStreets", "lvlLocationBroadway", "lvlLocationCentralPark",
            "lvlLocationSewers", "lvlLocationCrystalPalace", "lvlLocationRooftops", "lvlLocationSkyline", "lvlLocationConeyIsland",
            "lvlLocationSiliconAlley", "lvlLocationMuseum", "lvlLocationLab", "lvlLocationBalaraphon", "lvlLocationAsteroid",
            "lvlLocationHideout", "lvlLocationTimeSquare" });
        foreach (var ch in Paris.Game.System.CharacterManager.Singleton.Characters)
            if (ch?.ShortName != null && !ch.ShortName.IsEmpty) hudIds.Add(ch.ShortName.ID);
        foreach (var god in scene.GameObject2dList)
            if (god.GameObject is Paris.Game.Actor.Boss boss && boss.HUDName != null && !boss.HUDName.IsEmpty) hudIds.Add(boss.HUDName.ID);
        // (story mode's cameos' and collectibles' celebration messages: their format and names)
        hudIds.Add("mnuCollectibleFound");
        foreach (var god in scene.GameObject2dList)
        {
            if (god.GameObject is Paris.Game.Actor.CameoPickup cp)
            {
                if (cp.UICelebrationMessage != null && !cp.UICelebrationMessage.IsEmpty) hudIds.Add(cp.UICelebrationMessage.ID);
                if (cp.UICelebrationName != null && !cp.UICelebrationName.IsEmpty) hudIds.Add(cp.UICelebrationName.ID);
            }
            else if (god.GameObject is Paris.Game.Actor.SideMissionCollectible sm && sm.UICelebrationName != null && !sm.UICelebrationName.IsEmpty)
                hudIds.Add(sm.UICelebrationName.ID);
        }
        foreach (var id in hudIds)
            if (textIds.Add(id)) { w.Key(id); w.Value(locById.TryGetValue(id, out var s2) ? s2 : ""); }
        w.EndObject();
        // CharacterLifeBar's full size: 16 HP and every power level's extra HP (the arcade bar is that share of it).
        int trueMaxHP = 16;
        if (Paris.Game.System.Progression.PowerLevelList.Singleton == null)
            Paris.Game.System.Progression.PowerLevelList.Load();
        for (int lv = 1; ; lv++)
        {
            var pl = Paris.Game.System.Progression.PowerLevelList.Singleton.GetPowerLevel(lv);
            if (pl == null) break;
            if (pl.Type == Paris.Game.System.Progression.PowerLevelUnlockType.ExtraHP) trueMaxHP += pl.Amount;
        }
        w.Key("lifeBarTrueMaxHP"); w.Value(trueMaxHP);
        // Object groups (camera block waves and the like): members as indices into "objects", in the order
        // the game iterates them (the group's member dictionary).
        var indexOf = new Dictionary<object, int>(ReferenceEqualityComparer.Instance);
        int oi = 0;
        foreach (var god in scene.GameObject2dList)
            if (god.GameObject != null) indexOf[god.GameObject] = oi++;
        // A survival dimension: what SurvivalManager.OnDimensionLoaded gathers (its CameraBlockInfo per camera block, in
        // its order: the spawn points, the spawn portal and the portals in the block's zone, the background groups whose
        // members' visibility zones meet it), and the intro cutscene player, as object indices / group names
        if (survival)
        {
            w.Key("survival"); w.BeginObject();
            var intro = scene.GetGameObject2dByName("SurvivalIntroCutscenePlayer");
            w.Key("introCutscenePlayer"); w.Value(intro != null && indexOf.TryGetValue(intro, out int ii) ? ii : -1);
            w.Key("dimension"); Dump(w, Paris.Game.GameInfo.Singleton.SurvivalInfo.CurrentDimension, 1, false);
            // (MainHUD's controls the survival game logic reads: the crystal meter's icon, where the reward shards fly)
            if (scene.HUD is Paris.Game.HUD.MainHUD mh)
            {
                var hudMenu = (Paris.Engine.GameMenu)typeof(Paris.Game.HUD.MainHUD).GetField("_hud", BindingFlags.Instance | BindingFlags.NonPublic).GetValue(mh);
                var icon = (Paris.Engine.Menu.Control.AnimatedObjectControl)hudMenu.GetMenuObjectByName("SurvivalShardsIcon");
                w.Key("hudShardsIcon"); w.BeginObject();
                w.Key("position"); w.BeginArray(); w.Value(icon.Position.X); w.Value(icon.Position.Y); w.Value(icon.Position.Z); w.EndArray();
                w.Key("initialPosition"); w.BeginArray(); w.Value(icon.InitialPosition.X); w.Value(icon.InitialPosition.Y); w.Value(icon.InitialPosition.Z); w.EndArray();
                w.Key("position2D"); w.BeginArray(); w.Value(icon.Position2D.X); w.Value(icon.Position2D.Y); w.EndArray();
                // (MainHUD.SetCrystalShardsCount: the icon's group shifts by the counter's default width less that of
                // "<count/10>9/<max>" (MenuTextControl.GetSize: the font's MeasureString times its scale), for every
                // requirement the game can have (50, 75 .. 250, then 255) and every count/10)
                var countText = (Paris.Engine.Menu.Control.MenuTextControl)hudMenu.GetMenuObjectByName("SurvivalShardsCount");
                var leftSide = (Paris.Engine.MenuObject)hudMenu.GetMenuObjectByName("SurvivalShardsLeftSide");
                w.Key("countDefaultSize"); w.Value((float)typeof(Paris.Game.HUD.MainHUD).GetField("_crystalShardsCountDefaultTextSize", BindingFlags.Instance | BindingFlags.NonPublic).GetValue(mh));
                w.Key("leftSideInitialX"); w.Value(leftSide.InitialPosition.X);
                w.Key("leftSideX"); w.Value(leftSide.Position.X);
                bool inLeftSide = false;
                for (var o = (Paris.Engine.MenuObject)icon; o != null; o = o.Parent as Paris.Engine.MenuObject)
                    inLeftSide |= o == leftSide;
                w.Key("iconInLeftSide"); w.Value(inLeftSide);
                string saved = countText.OverrideString;
                w.Key("countWidths"); w.BeginArray();
                for (int mx = 50; mx <= 275; mx += 25)
                {
                    int max = Math.Min(mx, 255);
                    w.BeginArray();
                    for (int n = 0; n <= 26; n++)
                    {
                        countText.OverrideString = n == 0 ? $"9/{max}" : $"{n}9/{max}";
                        w.Value(countText.GetSize().X);
                    }
                    w.EndArray();
                }
                w.EndArray();
                // (each character's width alone, and a sample of whole counters, to compute any "<count>/<max>")
                w.Key("charWidths"); w.BeginObject();
                foreach (char ch in "0123456789/")
                {
                    countText.OverrideString = ch.ToString();
                    w.Key(ch.ToString()); w.Value(countText.GetSize().X);
                }
                w.EndObject();
                w.Key("countSamples"); w.BeginArray();
                foreach (int max in new[] { 50, 60, 70, 80, 90, 100, 110, 150, 199, 255 })
                    for (int n = 0; n <= max + 30; n += 7)
                    {
                        countText.OverrideString = $"{n}/{max}";
                        w.BeginArray(); w.Value(countText.OverrideString); w.Value(countText.GetSize().X); w.EndArray();
                    }
                w.EndArray();
                countText.OverrideString = saved;
                w.EndObject();
            }
            var bgZones = new List<(string name, Rectangle zone)>();
            foreach (var g in scene.Groups)
            {
                if (!(g.Name.StartsWith("#BG") || g.Name.StartsWith("#StandardArena") || g.Name.StartsWith("#GimmickArena")))
                    continue;
                Rectangle r = Rectangle.Empty;
                foreach (var m in g.Members)
                {
                    var go = scene.Registry.Resolve(m.Key);
                    if (go == null) continue;
                    var vz = go.GetVisibilityZone();
                    r = r.IsEmpty ? vz : Rectangle.Union(r, vz);
                }
                bgZones.Add((g.Name, r));
            }
            w.Key("camBlocks"); w.BeginArray();
            foreach (Paris.Game.Triggers.CameraBlockTrigger cb in scene.GetGameObjectsOfType<Paris.Game.Triggers.CameraBlockTrigger>())
            {
                w.BeginObject();
                w.Key("camBlock"); w.Value(indexOf[cb]);
                var zone = cb.ZoneAtWorldPos;
                w.Key("zone"); w.BeginArray(); w.Value(zone.X); w.Value(zone.Y); w.Value(zone.Width); w.Value(zone.Height); w.EndArray();
                var spawnPoints = new List<int>();
                var portals = new List<int>();
                int spawnPortal = -1;
                foreach (var god in scene.GameObject2dList)
                {
                    var go = god.GameObject;
                    if (go is Paris.Engine.GameObject.PlayerSpawnPoint sp && Paris.ParisMath.Contains(zone, sp.Position2D)) spawnPoints.Add(indexOf[go]);
                    else if (go is Paris.Game.Actor.SurvivalSpawnPortal ssp && Paris.ParisMath.Contains(zone, ssp.Position2D)) spawnPortal = indexOf[go];
                    else if (go is Paris.Game.Actor.SurvivalPortal spo && Paris.ParisMath.Contains(zone, spo.Position2D)) portals.Add(indexOf[go]);
                }
                w.Key("spawnPoints"); w.BeginArray(); foreach (var x in spawnPoints) w.Value(x); w.EndArray();
                w.Key("spawnPortal"); w.Value(spawnPortal);
                w.Key("portals"); w.BeginArray(); foreach (var x in portals) w.Value(x); w.EndArray();
                w.Key("backgroundGroups"); w.BeginArray();
                foreach (var (name, z) in bgZones) if (zone.Intersects(z)) w.Value(name);
                w.EndArray();
                w.EndObject();
            }
            w.EndArray();
            // (the dimension's waves, as GetWavesByDimensionID lists them; the wave list's every one with its name prefix)
            w.Key("waves"); w.BeginArray();
            foreach (var wv in Paris.Game.System.SurvivalWaveList.Singleton.GetWavesByDimensionID(Paris.Game.GameInfo.Singleton.SurvivalInfo.CurrentDimension.Name))
            {
                w.BeginObject();
                w.Key("scenePath"); w.Value(wv.ScenePath);
                w.Key("namePrefix"); w.Value(wv.NamePrefix);
                w.Key("waveType"); w.Value(wv.WaveType.ToString());
                w.Key("dimensionID"); w.Value(wv.DimensionID);
                w.EndObject();
            }
            w.EndArray();
            w.EndObject();
        }
        w.Key("groups");
        w.BeginObject();
        foreach (var g in scene.Groups)
        {
            w.Key(g.Name);
            w.BeginObject();
            w.Key("type"); w.Value(g.Type.ToString());
            w.Key("members");
            w.BeginArray();
            foreach (var m in g.Members)
            {
                var data = scene.GetGameObjectDataByID(m.Key);
                w.Value(data?.GameObject != null && indexOf.TryGetValue(data.GameObject, out int idx) ? idx : -1);
            }
            w.EndArray();
            w.EndObject();
        }
        w.EndObject();
        // Every playable character's class settings (its actor template, as loaded).
        w.Key("players");
        w.BeginObject();
        foreach (var c in Paris.Game.System.CharacterManager.Singleton.Characters)
        {
            string template = c.ActorTemplate;
            string file = Path.Combine(Paris.Engine.Context.ContextManager.Singleton.GlobalContentManager.RootDirectory, @"2d\Actor2d\" + template + ".zpbn");
            if (!File.Exists(file)) continue;
            var player = GameData.LoadPbn(file);
            w.Key(template.Replace(@"Player\", ""));
            Dump(w, player, 0, true);
        }
        w.EndObject();
        // Each playable character's CharacterInfo (names, FX animations), by the same key as "players".
        w.Key("characterInfo");
        w.BeginObject();
        foreach (var c in Paris.Game.System.CharacterManager.Singleton.Characters)
        {
            w.Key(c.ActorTemplate.Replace(@"Player\", ""));
            Dump(w, c, 1, false);
        }
        w.EndObject();
        w.Key("attacks");
        w.BeginObject();
        foreach (var a in Paris.Game.System.AttackList.Singleton.Items)
        {
            w.Key(a.Name);
            w.BeginObject();
            w.Key("class"); w.Value(a.GetType().Name);
            w.Key("props"); Dump(w, a, 1, false);
            w.EndObject();
        }
        w.EndObject();
        w.Key("gameSettings"); Dump(w, Paris.Game.Data.GameSettings.Singleton, 1, false);
        // Engine settings: only gameplay values (the rest includes online service keys).
        w.Key("engineSettings");
        w.BeginObject();
        foreach (var p in typeof(Paris.Engine.Data.EngineSettings).GetProperties(Inst))
        {
            if (!(p.Name.Contains("Attack") || p.Name.Contains("Freeze") || p.Name.Contains("Gravity") || p.Name.Contains("Camera") ||
                  p.Name.Contains("Pushback") || p.Name.Contains("Hit") || p.Name.Contains("Shake") || p.Name.Contains("Death") || p.Name.Contains("DamageTaker") ||
                  p.Name.Contains("ButtonDisplay") || p.Name.Contains("AutoScroll") || p.Name.Contains("TriggeredFade")))
                continue;
            object pv;
            try { pv = p.GetValue(Paris.Engine.Data.EngineSettings.Singleton); } catch { continue; }
            w.Key(p.Name); Dump(w, pv, 1, false);
        }
        w.EndObject();
        w.EndObject();
        File.WriteAllText(outPath, sb.ToString());
        Console.WriteLine($"{outPath}: {scene.GameObject2dList.Count} objects");
    }

    // The animation its animator is on after the setup (the level's saved state: an inactive enemy keeps it)
    static void WriteAnimatorAnim(JsonOut w, GameObject2d go)
    {
        if (go is Paris.Engine.GameObject.AnimatedGameObject ag && ag.Animator != null && ag.Animator.AnimationData != null)
        {
            w.Key("animatorAnim"); w.Value(ag.Animator.CurrentAnimationName);
        }
    }

    static bool IsOpaque(Type t)
    {
        for (var b = t; b != null; b = b.BaseType)
        {
            string n = b.FullName ?? "";
            if (n.StartsWith("Microsoft.Xna.Framework.Graphics.") || n.StartsWith("Microsoft.Xna.Framework.Audio.") ||
                n.StartsWith("System.Threading.") || n.StartsWith("System.Reflection.") || typeof(Delegate).IsAssignableFrom(b) ||
                n == "Paris.Engine.Graphics.Animations.AnimatedObject2d" || n == "Paris.Engine.Graphics.Animations.AnimatedObject2dData" ||
                n.StartsWith("Paris.System.FSM") || n.StartsWith("Paris.Engine.Physic.RigidBody") ||
                n == "Paris.Engine.Scene.Scene2d" || n.StartsWith("Paris.Engine.Graphics.Playfield.") || t == typeof(byte[]))
                return true;
        }
        return false;
    }

    static bool IsCollectionID(Type t)
    {
        for (var b = t; b != null; b = b.BaseType)
            if (b.Name == "CollectionID") return true;
        return false;
    }

    // Writes a value: objects as their public properties (and public fields), at most a few levels deep.
    static void Dump(JsonOut w, object v, int depth, bool root)
    {
        if (v == null) { w.Null(); return; }
        var t = v.GetType();
        switch (v)
        {
            case bool b: w.Value(b); return;
            case string s: w.Value(s); return;
            case float f: w.Value(f); return;
            case double d: w.Value(d); return;
            case Guid g: w.Value(g.ToString()); return;
            case Vector2 v2: w.Floats(v2.X, v2.Y); return;
            case Vector3 v3: w.Floats(v3.X, v3.Y, v3.Z); return;
            case Vector4 v4: w.Floats(v4.X, v4.Y, v4.Z, v4.W); return;
            case Rectangle r: w.Floats(r.X, r.Y, r.Width, r.Height); return;
            case Point pt: w.Floats(pt.X, pt.Y); return;
            case Color c: w.Floats(c.R, c.G, c.B, c.A); return;
            case Paris.Engine.Types.Range rg: w.Floats(rg.Min, rg.Max); return;
            case Paris.Engine.Game.Data.DifficultyFloat df: w.Floats(df.Easy, df.Normal, df.Hard); return;
            case Paris.Engine.GameObject.GameObjectHandle h:
                w.Value(h.Object?.Name ?? (h.Id == Guid.Empty ? null : "?" + h.Id)); return;
        }
        if (t.IsEnum) { w.Value(v.ToString()); return; }
        if (t.IsPrimitive) { w.Raw(Convert.ToString(v, CultureInfo.InvariantCulture)); return; }
        if (IsCollectionID(t)) { w.Value((string)t.GetProperty("ID").GetValue(v)); return; }
        if (!root && v is GameObject2d go) { w.Value("@" + go.Name); return; }
        if (IsOpaque(t) || depth > 4) { w.Value("<" + t.Name + ">"); return; }
        if (v is IDictionary dict)
        {
            w.BeginObject();
            foreach (DictionaryEntry e in dict) { w.Key(e.Key?.ToString() ?? "null"); Dump(w, e.Value, depth + 1, false); }
            w.EndObject();
            return;
        }
        if (v is IEnumerable seq)
        {
            w.BeginArray();
            int n = 0;
            foreach (var item in seq) { if (n++ > 2000) break; Dump(w, item, depth + 1, false); }
            w.EndArray();
            return;
        }
        w.BeginObject();
        if (!root) { w.Key("$type"); w.Value(t.Name); }
        var seen = new HashSet<string>();
        foreach (var p in t.GetProperties(Inst))
        {
            if (p.GetIndexParameters().Length > 0 || !p.CanRead || !seen.Add(p.Name)) continue;
            object pv;
            try { pv = p.GetValue(v); } catch { continue; }
            w.Key(p.Name); Dump(w, pv, depth + 1, false);
        }
        foreach (var f in t.GetFields(Inst))
        {
            if (!seen.Add(f.Name)) continue;
            w.Key(f.Name); Dump(w, f.GetValue(v), depth + 1, false);
        }
        w.EndObject();
    }

    class JsonOut
    {
        readonly StringBuilder _sb;
        readonly Stack<bool> _first = new();
        bool _afterKey;
        public JsonOut(StringBuilder sb) { _sb = sb; }
        void Sep()
        {
            if (_afterKey) { _afterKey = false; return; }
            if (_first.Count > 0) { if (!_first.Peek()) _sb.Append(','); _first.Pop(); _first.Push(false); }
        }
        public void BeginObject() { Sep(); _sb.Append('{'); _first.Push(true); }
        public void EndObject() { _first.Pop(); _sb.Append('}'); }
        public void BeginArray() { Sep(); _sb.Append('['); _first.Push(true); }
        public void EndArray() { _first.Pop(); _sb.Append(']'); }
        public void Key(string k) { Sep(); Str(k); _sb.Append(':'); _afterKey = true; }
        public void Null() { Sep(); _sb.Append("null"); }
        public void Raw(string s) { Sep(); _sb.Append(s); }
        public void Value(bool b) { Raw(b ? "true" : "false"); }
        public void Value(int i) { Raw(i.ToString(CultureInfo.InvariantCulture)); }
        public void Value(float f) { Raw(float.IsFinite(f) ? f.ToString("R", CultureInfo.InvariantCulture) : "\"" + f + "\""); }
        public void Value(double d) { Raw(double.IsFinite(d) ? d.ToString("R", CultureInfo.InvariantCulture) : "\"" + d + "\""); }
        public void Value(string s) { Sep(); if (s == null) _sb.Append("null"); else Str(s); }
        public void Floats(params float[] fs)
        {
            BeginArray();
            foreach (var f in fs) Value(f);
            EndArray();
        }
        void Str(string s)
        {
            _sb.Append('"');
            foreach (char c in s)
            {
                if (c == '"' || c == '\\') _sb.Append('\\').Append(c);
                else if (c < 32) _sb.Append($"\\u{(int)c:x4}");
                else _sb.Append(c);
            }
            _sb.Append('"');
        }
    }
}
