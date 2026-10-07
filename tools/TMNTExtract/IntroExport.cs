using System.Collections;
using System.Reflection;
using System.Text.Json;
using Microsoft.Xna.Framework;
using Paris.Engine;
using Paris.Engine.Cutscenes;
using Paris.Engine.Graphics.Playfield;
using Paris.Engine.Scene;

// Where each stage's intro cutscene leaves the first player. Most stages start with a cutscene that
// spawns the players and moves them into place, instead of using the scene's PlayerSpawnPoint (see
// GameInfo.DetectCutsceneSpawnAtEntrance). Until cutscenes are ported, TMN3DS starts the player where
// that cutscene ends. Positions come from the cutscene's actions, followed in order for player 0.
static class IntroExport
{
    const BindingFlags All = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;

    public static void Export(string contentDir, string scenePath, Dictionary<string, object> results)
    {
        var scene = (Scene2d)GameData.LoadPbn(Path.Combine(contentDir, scenePath + ".zpbn"));
        var objects = new List<GameObject2d>();
        foreach (var god in (IEnumerable)typeof(Scene2d).GetField("_goList", All).GetValue(scene))
            if (((GameObjectData)god).GameObject is GameObject2d go)
                objects.Add(go);

        // GameInfo.DetectCutsceneSpawnAtEntrance: the first cutscene player active at the start.
        var intro = objects.OfType<CutscenePlayer>().FirstOrDefault(c => c.StartActive);
        if (intro == null)
        {
            results[scenePath] = new Dictionary<string, object> { ["cutscene"] = null };
            Console.WriteLine($"{scenePath}: no intro cutscene");
            return;
        }
        var cutscene = (Cutscene)GameData.LoadPbn(Path.Combine(contentDir, intro.CutscenePath + ".zpbn"));
        var casts = cutscene.Casting.ToDictionary(c => c.Id);
        var playerPos = new Dictionary<byte, Vector3>();
        Vector3? CastPosition(Guid id)
        {
            if (!casts.TryGetValue(id, out var cast)) return null;
            if (cast is GameObjectCutsceneCast g)
                return objects.FirstOrDefault(o => o.Name == g.GameObjectName)?.Position;
            if (cast is PlayerCast p && playerPos.TryGetValue(p.PlayerID, out var pos)) return pos;
            return null;
        }

        var player0 = cutscene.Casting.OfType<PlayerCast>().FirstOrDefault(p => p.PlayerID == 0);
        var steps = new List<string>();
        Vector3? end = null;
        foreach (var chapter in cutscene.Chapters)
            foreach (var action in chapter.Actions)
            {
                if (player0 == null || action.Cast != player0.Id) continue;
                Vector3? to = action switch
                {
                    SpawnPlayerCutsceneAction s => s.SpawnTargetCastID != Guid.Empty ? CastPosition(s.SpawnTargetCastID) : s.SpawnTargetPosition,
                    EasingTranslationAction e => e.TargetCastID != Guid.Empty ? CastPosition(e.TargetCastID) : e.Target,
                    HopCutsceneAction h => h.TargetCastID != Guid.Empty ? CastPosition(h.TargetCastID) : h.Target,
                    TeleportCutsceneAction t => t.TargetCastID != Guid.Empty ? CastPosition(t.TargetCastID) : t.Position,
                    _ => null,
                };
                steps.Add(action.GetType().Name + (to is Vector3 v ? $" -> {v.X},{v.Y},{v.Z}" : ""));
                if (to is Vector3 p)
                {
                    end = p;
                    playerPos[0] = p;
                }
            }
        results[scenePath] = new Dictionary<string, object>
        {
            ["cutscene"] = intro.CutscenePath,
            ["player0End"] = end is Vector3 e2 ? new[] { e2.X, e2.Y, e2.Z } : null,
            ["player0Actions"] = steps,
        };
        Console.WriteLine($"{scenePath}: {intro.CutscenePath} -> {(end is Vector3 e3 ? e3.ToString() : "player 0 not placed")}");
        foreach (var s in steps) Console.WriteLine("    " + s);
    }

    public static void Write(string path, Dictionary<string, object> results)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        File.WriteAllText(path, JsonSerializer.Serialize(results, new JsonSerializerOptions { WriteIndented = true }));
    }
}
