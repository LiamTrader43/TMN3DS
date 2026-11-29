// TMNTExtract: reads data from the player's own Shredder's Revenge install by running the game's
// serializers in place, and writes it out in TMN3DS's own intermediate formats.
//
// Usage:
//   TMNTExtract <gameDir> survey
//   TMNTExtract <gameDir> anims <outDir>
//   TMNTExtract <gameDir> stages <outDir>
//   TMNTExtract <gameDir> physics <outDir>     (collision traces from the game, for tools/physics_test)
//   TMNTExtract <gameDir> camera <outDir>      (camera traces from the game, for tools/camera_test)
//   TMNTExtract <gameDir> objects <scene file relative to Content>...
//   TMNTExtract <gameDir> dump <file relative to Content> [depth] [maxItems]
using System.IO.Compression;
using System.Reflection;
using System.Runtime.Loader;
using System.Text.Json;
using Paris.Engine;
using Paris.Engine.Context;
using Paris.Engine.Data;
using Paris.Engine.Graphics.Animations;

if (args.Length < 2)
{
    Console.Error.WriteLine("usage: TMNTExtract <gameDir> survey | anims <outDir> | stages <outDir> | objects <scene>... | dump <file>");
    return 1;
}

string gameDir = Path.GetFullPath(args[0]);
string contentDir = Path.Combine(gameDir, "Content");
AssemblyLoadContext.Default.Resolving += (ctx, name) =>
{
    foreach (var ext in new[] { ".dll", ".exe" })
    {
        string p = Path.Combine(gameDir, name.Name + ext);
        if (File.Exists(p)) return ctx.LoadFromAssemblyPath(p);
    }
    return null;
};
// BinaryContentManager loads ParisSerializers.dll relative to the working directory.
Directory.SetCurrentDirectory(gameDir);
BootstrapEngine(contentDir);
SkipCharacters();

switch (args[1])
{
    case "survey": Survey(contentDir); break;
    case "anims": ExportAnims(contentDir, Path.GetFullPath(args.Length > 2 ? args[2] : "anims")); break;
    case "objects": ListObjects(contentDir, args.Skip(2)); break;
    case "stagelist": ExportStageList(contentDir, Path.GetFullPath(args[2])); break;
    case "stages": ExportStages(contentDir, Path.GetFullPath(args.Length > 2 ? args[2] : "stages")); break;
    case "physics": TracePhysics(contentDir, Path.GetFullPath(args.Length > 2 ? args[2] : "physics")); break;
    case "camera": TraceCamera(contentDir, Path.GetFullPath(args.Length > 2 ? args[2] : "camera")); break;
    case "player": TracePlayer(contentDir, Path.GetFullPath(args.Length > 2 ? args[2] : "player")); break;
    case "scene":
        SceneTrace.Run(contentDir, int.Parse(args[2]), args[3], float.Parse(args[4]), float.Parse(args[5]),
            float.Parse(args[6]), Path.GetFullPath(args[7]), int.Parse(args[8]), int.Parse(args[9]));
        break;
    case "survival": // (<Character> <out.scn> <frames> <seed> <waveSeed>)
        SceneTrace.RunSurvival(contentDir, args[2], Path.GetFullPath(args[3]), int.Parse(args[4]), int.Parse(args[5]), int.Parse(args[6]));
        break;
    case "howtoplay": SceneTrace.RunHowToPlay(contentDir, Path.GetFullPath(args[2]), int.Parse(args[3]), int.Parse(args[4])); break;
    case "level": // (stage index, or "howtoplay": the How To Play's scene)
        if (args[2].StartsWith("survival:")) // (a survival dimension by name: "survival:Future")
            LevelExport.Run(-1, Path.GetFullPath(args[3]), 0, args[2].Substring("survival:".Length));
        else
            LevelExport.Run(args[2] == "howtoplay" ? -1 : int.Parse(args[2]), Path.GetFullPath(args[3]), args.Length > 4 ? int.Parse(args[4]) : 0);
        break;
    case "cutscene": LevelExport.RunCutscene(args[2], Path.GetFullPath(args[3])); break;
    case "credits": LevelExport.RunCredits(Path.GetFullPath(args[2])); break;
    case "survivaldata": LevelExport.RunSurvivalData(Path.GetFullPath(args[2])); break;
    case "strings": LevelExport.RunStrings(Path.GetFullPath(args[2]), args.Skip(3)); break;
    case "story": LevelExport.RunStory(contentDir, Path.GetFullPath(args[2]), args.Skip(3)); break;
    case "worldmap": LevelExport.RunWorldMap(contentDir, Path.GetFullPath(args[2])); break;
    case "sceneobjects": LevelExport.RunSceneObjects(contentDir, args[2], Path.GetFullPath(args[3]), args[4]); break;
    case "dialoglines": LevelExport.RunDialogLines(args[2]); break;
    case "random": RandomTrace.Run(Path.GetFullPath(args[2])); break;
    case "intros": ExportIntros(contentDir, Path.GetFullPath(args.Length > 2 ? args[2] : "intros.json")); break;
    case "font": ExportFont(contentDir, args[2], Path.GetFullPath(args[3])); break;
    case "menu": MenuExport.Run(contentDir, args[2], Path.GetFullPath(args[3])); break;
    case "sounds": SoundExport.Run(contentDir, Path.GetFullPath(args[2])); break;
    case "dump":
        Console.WriteLine(ObjectDumper.Dump(LoadPbn(Path.Combine(contentDir, args[2])),
            args.Length > 3 ? int.Parse(args[3]) : 3, args.Length > 4 ? int.Parse(args[4]) : 8));
        break;
    default: Console.Error.WriteLine($"unknown command {args[1]}"); return 1;
}
return 0;

// A bitmap font's glyphs (Paris.Engine.Graphics.Font.GameFont settings) as JSON: per character its zones on the
// texture pages, outline zone, shader zone (the glyph the font shaders draw), vertical offset and kerning, plus the font's spacing and sizes.
static void ExportFont(string contentDir, string name, string outPath)
{
    var font = (Paris.Engine.Graphics.Font.GameFont)LoadPbn(Path.Combine(contentDir, "Fonts", name + "Settings.zpbn"));
    var sb = new System.Text.StringBuilder();
    sb.Append("{\"textureFilename\":").Append(System.Text.Json.JsonSerializer.Serialize(font.TextureFilename));
    sb.Append($",\"characterSpacing\":{font.CharacterSpacing},\"spaceSize\":{font.SpaceSize},\"fontSize\":{font.FontSize},\"glyphs\":{{");
    bool first = true;
    foreach (var kv in font.Glyphs)
    {
        var g = kv.Value;
        if (!first) sb.Append(',');
        first = false;
        sb.Append($"\"{kv.Key}\":{{\"zone\":[{g.Zone.X},{g.Zone.Y},{g.Zone.Width},{g.Zone.Height}],");
        sb.Append($"\"outline\":[{g.OutlineZone.X},{g.OutlineZone.Y},{g.OutlineZone.Width},{g.OutlineZone.Height}],");
        sb.Append($"\"shader\":[{g.ShaderZone.X},{g.ShaderZone.Y},{g.ShaderZone.Width},{g.ShaderZone.Height}],\"shaderTex\":{g.ShaderTextureID},");
        sb.Append($"\"offsetY\":{g.OffsetY},\"kerning\":{g.Kerning},\"main\":{g.MainTextureID},\"outlineTex\":{g.OutlineTextureID}}}");
    }
    sb.Append("}}");
    File.WriteAllText(outPath, sb.ToString());
    Console.WriteLine($"{outPath}: {font.Glyphs.Count} glyphs");
}

// Game types must only be referenced from local functions like this one, not from the top-level code:
// the top-level method is compiled before the assembly resolver above is registered.
static void ListObjects(string contentDir, IEnumerable<string> scenes)
{
    foreach (var path in scenes)
    {
        var scene = (Paris.Engine.Scene.Scene2d)LoadPbn(Path.Combine(contentDir, path));
        var list = (System.Collections.IEnumerable)typeof(Paris.Engine.Scene.Scene2d)
            .GetField("_goList", BindingFlags.NonPublic | BindingFlags.Instance).GetValue(scene);
        var byType = new SortedDictionary<string, int>();
        foreach (Paris.Engine.Graphics.Playfield.GameObjectData god in list)
        {
            var go = god.GameObject;
            string t = go?.GetType().Name ?? "(null)";
            byType[t] = byType.GetValueOrDefault(t) + 1;
            if (Environment.GetEnvironmentVariable("VERBOSE") == "1")
                Console.WriteLine($"  {t,-28} {go?.Name,-40} {go?.Position} tpl={god.GameObjectTemplate}");
        }
        Console.WriteLine($"{path}: {byType.Values.Sum()} objects");
        foreach (var kv in byType.OrderByDescending(k => k.Value)) Console.WriteLine($"  {kv.Value,4} {kv.Key}");
    }
}

// The characters the build leaves out (TMN_SKIP_CHARACTERS: a DLC's the install hasn't all the files of) out of the
// game's character list (CharacterManager: every CharacterInfo in Content/Characters) before anything loads them. (Its
// own method: the game's types in the top-level code would load its assembly before the resolver above is set.)
static void SkipCharacters()
{
    var skipped = SkippedCharacters();
    if (skipped.Length > 0)
        Paris.Game.System.CharacterManager.Singleton.Characters.RemoveAll(c => skipped.Contains(c.InternalName));
}

static string[] SkippedCharacters() =>
    Environment.GetEnvironmentVariable("TMN_SKIP_CHARACTERS") is string skip && skip.Length > 0 ? skip.Split(',') : [];

// Sets up just enough of the engine for its serializers to run without a window, GPU or audio:
// a ContextManager in Serializing mode (the editor's data-loading mode) with a content manager rooted
// at the game's Content folder, the game's settings, and the type registrations the game makes at startup.
static void BootstrapEngine(string contentDir)
{
    Paris.Engine.System.Helper.Helpers.PROJECT_NAME = "TMNT";
    Thread.CurrentThread.CurrentCulture = new System.Globalization.CultureInfo("en-US");
    Paris.Engine.System.PlayerManager.PlayerInfoType = typeof(Paris.Game.System.GamePlayerInfo);
    Paris.Engine.System.PlayerManager.SaveGameType = typeof(Paris.Game.SaveGame);
    Paris.Engine.System.PlayerManager.LocalControllerType = typeof(Paris.Game.Controller.GamePlayerController);
    Paris.Engine.System.PlayerManager.NetworkControllerType = typeof(Paris.Game.Controller.NetworkController);
    Paris.Engine.Damage.DamageInfo.DamageInfoType = typeof(Paris.Game.Damage.DamageInfoEx);
    Paris.Engine.Damage.AttackResult.AttackResultClass = typeof(Paris.Game.Combat.AttackResultEx);

    // Stage data loads tileset textures, so give the engine a real graphics device. FNA keeps the Game's
    // window hidden until Run(), which we never call.
    // As the game's Program.Main does before FNA starts (its input manager polls six pads).
    Environment.SetEnvironmentVariable("FNA_GAMEPAD_NUM_GAMEPADS", "6");
    var game = new Microsoft.Xna.Framework.Game();
    var graphics = new Microsoft.Xna.Framework.GraphicsDeviceManager(game);
    ((Microsoft.Xna.Framework.IGraphicsDeviceManager)graphics).CreateDevice();
    GameData.Game = game;
    GameData.Graphics = graphics;
    var services = game.Services;
    var cm = new Paris.Game.GameContextManager(services);
    typeof(ContextManager).GetField("mainThread", BindingFlags.NonPublic | BindingFlags.Instance)
        .SetValue(cm, Thread.CurrentThread);
    cm.Serializing = true;
    cm.GlobalContentManager = new ParisContentManager(services, contentDir);
    EngineSettings.Singleton = (EngineSettings)LoadPbn(Path.Combine(contentDir, "Global", "EngineSettings.zpbn"));
    Paris.Game.Data.GameSettings.Singleton =
        (Paris.Game.Data.GameSettings)LoadPbn(Path.Combine(contentDir, "Global", "GameSettings.zpbn"));
}

static object LoadPbn(string path) => GameData.LoadPbn(path);

// Records the game's collision on scripted movement for every shipped stage scene (test oracle).
static void TracePhysics(string contentDir, string outDir)
{
    var stages = (Paris.Game.System.StageList)LoadPbn(Path.Combine(contentDir, "StageData", "StagesData.zpbn"));
    int seed = 1;
    foreach (var stage in stages.Items)
        foreach (var scenePath in stage.ScenePaths)
            if (File.Exists(Path.Combine(contentDir, scenePath + ".zpbn")))
                PhysicsTrace.Run(contentDir, scenePath, Path.Combine(outDir, scenePath + ".phy"), 60, 600, seed++);
}

// Records the game's stage camera following a body through every shipped stage scene (test oracle).
static void TraceCamera(string contentDir, string outDir)
{
    var stages = (Paris.Game.System.StageList)LoadPbn(Path.Combine(contentDir, "StageData", "StagesData.zpbn"));
    int seed = 1;
    foreach (var stage in stages.Items)
        foreach (var scenePath in stage.ScenePaths)
            if (File.Exists(Path.Combine(contentDir, scenePath + ".zpbn")))
                CameraTrace.Run(contentDir, scenePath, Path.Combine(outDir, scenePath + ".cam"), 3600, seed++);
}

// Records the game's Player class under scripted input for every playable character on a few stages
// (test oracle for tools/player_test).
static void TracePlayer(string contentDir, string outDir)
{
    string[] characters = { "Leo", "Michelangelo", "Donatello", "Raphael", "April", "Splinter", "Casey", "Usagi", "Karai", "Mona", "Mondo" };
    string[] stages = { "Stage_01", "Stage_05", "Stage_12" };
    // PLYSTAGES / PLYCHARS (comma-separated) record other stages or fewer characters.
    if (Environment.GetEnvironmentVariable("PLYSTAGES") is string s) stages = s.Split(',');
    if (Environment.GetEnvironmentVariable("PLYCHARS") is string c) characters = c.Split(',');
    characters = characters.Where(ch => !SkippedCharacters().Contains(ch)).ToArray();
    int seed = 1;
    foreach (var stage in stages)
        foreach (var character in characters)
            PlayerTrace.Run(contentDir, $@"2d\Level\Scene2d\Stage\{stage}\Level_{stage[^2..]}_complete",
                $@"2d\Actor2d\Player\{character}", Path.Combine(outDir, $"{character}_{stage}.ply"), 3600, seed++);
}

// The game's stage list (StageData): each stage's scenes, its arcade successor and its endings.
static void ExportStageList(string contentDir, string outPath)
{
    var stages = (Paris.Game.System.StageList)LoadPbn(Path.Combine(contentDir, "StageData", "StagesData.zpbn"));
    var list = new List<object>();
    foreach (var s in stages.Items)
        list.Add(new Dictionary<string, object> {
            ["Name"] = s.Name, ["Index"] = s.Index, ["ScenePaths"] = s.ScenePaths,
            ["ArcadeNextScenePath"] = s.ArcadeNextScenePath, ["GeneralEnding"] = s.GeneralEnding,
            ["HasCharacterSpecificEnding"] = s.HasCharacterSpecificEnding, ["IsLastLevel"] = s.IsLastLevel,
        });
    File.WriteAllText(outPath, JsonSerializer.Serialize(list, new JsonSerializerOptions { WriteIndented = true }));
    Console.WriteLine($"{list.Count} stages -> {outPath}");
}

// Exports every scene listed in the game's stage list.
static void ExportStages(string contentDir, string outDir)
{
    var stages = (Paris.Game.System.StageList)LoadPbn(Path.Combine(contentDir, "StageData", "StagesData.zpbn"));
    foreach (var stage in stages.Items)
        foreach (var scenePath in stage.ScenePaths)
        {
            // The list also names developer test scenes that aren't shipped.
            if (!File.Exists(Path.Combine(contentDir, scenePath + ".zpbn")))
            {
                Console.WriteLine($"{scenePath}: not shipped, skipped");
                continue;
            }
            StageExport.Export(contentDir, scenePath, Path.Combine(outDir, scenePath + ".json"));
        }
}

// Where each stage's intro cutscene leaves the first player (see IntroExport).
static void ExportIntros(string contentDir, string outPath)
{
    var stages = (Paris.Game.System.StageList)LoadPbn(Path.Combine(contentDir, "StageData", "StagesData.zpbn"));
    var results = new Dictionary<string, object>();
    foreach (var stage in stages.Items)
        foreach (var scenePath in stage.ScenePaths)
            if (File.Exists(Path.Combine(contentDir, scenePath + ".zpbn")))
                IntroExport.Export(contentDir, scenePath, results);
    IntroExport.Write(outPath, results);
}

static IEnumerable<string> PbnFiles(string contentDir) =>
    Directory.EnumerateFiles(contentDir, "*.*pbn", SearchOption.AllDirectories)
        .Where(f => f.EndsWith(".zpbn") || f.EndsWith(".pbn"));

static void Survey(string contentDir)
{
    var ok = new Dictionary<string, int>();
    var failed = new Dictionary<string, int>();
    foreach (var f in PbnFiles(contentDir))
    {
        try
        {
            string t = LoadPbn(f).GetType().Name;
            ok[t] = ok.GetValueOrDefault(t) + 1;
        }
        catch (Exception e)
        {
            var ex = e.InnerException ?? e;
            int depth = int.TryParse(Environment.GetEnvironmentVariable("DEPTH"), out int d) ? d : 1;
            var frames = (ex.StackTrace ?? "").Split('\n').Select(l => l.Trim())
                .Where(l => !l.StartsWith("at System.") && !l.StartsWith("at Program")).Take(depth);
            string site = $"{ex.GetType().Name}: {ex.Message.Split('\n')[0]}\n        {string.Join("\n        ", frames)}";
            failed[site] = failed.GetValueOrDefault(site) + 1;
        }
    }
    Console.WriteLine($"loaded {ok.Values.Sum()}, failed {failed.Values.Sum()}");
    foreach (var kv in ok.OrderByDescending(k => k.Value)) Console.WriteLine($"  ok   {kv.Value,5} {kv.Key}");
    foreach (var kv in failed.OrderByDescending(k => k.Value)) Console.WriteLine($"  fail {kv.Value,5} {kv.Key}");
}

static void ExportAnims(string contentDir, string outDir)
{
    int count = 0;
    foreach (var f in PbnFiles(contentDir))
    {
        // (only the animation sets loaded: every file starts with its type's serializer, and the others (the scenes
        // with their tilesets above all) take most of the time and memory)
        if (GameData.PbnTypeName(f) is string type && type != "ParisSerializer.AnimatedObject2dDataReadWriter") continue;
        object o;
        try { o = LoadPbn(f); } catch { continue; }
        if (o is not AnimatedObject2dData a) continue;

        string rel = Path.GetRelativePath(contentDir, f);
        string dest = Path.Combine(outDir, Path.ChangeExtension(rel, ".json"));
        Directory.CreateDirectory(Path.GetDirectoryName(dest));
        var doc = new
        {
            source = rel.Replace('\\', '/'),
            textures = a.TextureFilenames,
            baseTextureCount = a.BaseTextureCount,
            palette = a.ShaderPalette,
            animations = a.Animations.Select(an => new
            {
                name = an.Name,
                cycleOnLastFrame = an.CycleOnLastFrame,
                freezeOnAllowedFrames = an.FreezeOnAllowedFrames,
                frames = an.Frames.Select(fr => new
                {
                    rect = new[] { fr.Rect.X, fr.Rect.Y, fr.Rect.Width, fr.Rect.Height },
                    pos = new[] { fr.Pos.X, fr.Pos.Y },
                    tex = (int)fr.TextureID,
                    duration = fr.Duration,
                    freezable = fr.Freezable,
                    anchors = fr.AnchorPoints.Select(p => new { name = p.Name, x = p.Point.X, y = p.Point.Y }),
                    attack = fr.AttackBoxes.Select(Box),
                    vulnerable = fr.VulnerabilityBoxes.Select(Box),
                    messages = fr.Messages.Select(m => m switch
                    {
                        AnimationAudioMessage am => new { kind = "sound", data = am.SoundFilename },
                        AnimationStringMessage sm => new { kind = "event", data = sm.Data },
                        _ => new { kind = m.GetType().Name, data = "" },
                    }),
                }),
            }),
        };
        File.WriteAllText(dest, JsonSerializer.Serialize(doc));
        count++;
    }
    Console.WriteLine($"exported {count} animation sets to {outDir}");

    static object Box(AnimatedObject2dData.HitBox h) =>
        new { name = h.Name, x = h.Box.X, y = h.Box.Y, w = h.Box.Width, h = h.Box.Height };
}
