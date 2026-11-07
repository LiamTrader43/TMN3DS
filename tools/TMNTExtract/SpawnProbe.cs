using System.Reflection;
using HarmonyLib;

// SCNSPAWNPROBE=<pool key part> SCNSPAWNPROBEF=<first frame>: the call stack of each GameObjectPoolManager spawn whose
// pool key (or scene instance id) has that text, from that frame on (oracle debugging).
static class SpawnProbe
{
    public static int Frame;
    static string _filter;
    static int _from;

    public static void Install()
    {
        _filter = Environment.GetEnvironmentVariable("SCNSPAWNPROBE");
        if (string.IsNullOrEmpty(_filter))
            return;
        _from = int.TryParse(Environment.GetEnvironmentVariable("SCNSPAWNPROBEF"), out int f) ? f : 0;
        var h = new Harmony("tmntextract.spawnprobe");
        var t = typeof(Paris.Engine.Scene.GameObjectPoolManager);
        foreach (var m in t.GetMethods(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic))
            if ((m.Name == "SpawnObject" || m.Name == "SpawnSceneInstance" || m.Name == "SpawnInstancedGroup") && m.DeclaringType == t && !m.IsGenericMethod)
                h.Patch(m, prefix: new HarmonyMethod(typeof(SpawnProbe), nameof(Prefix)));
    }

    static void Prefix(object[] __args, MethodBase __originalMethod)
    {
        if (Frame < _from || __args.Length == 0)
            return;
        string key = __args[0]?.ToString() ?? "";
        if (__args[0] is Paris.Engine.GameObject2d go)
            key = go.Id + " " + go.Name;
        if (!key.Contains(_filter))
            return;
        var st = new System.Diagnostics.StackTrace(2).GetFrames().Take(10).Select(fr => fr.GetMethod())
            .Where(mm => mm != null).Select(mm => $"{mm.DeclaringType?.Name}.{mm.Name}");
        string at = __args.Length > 1 && __args[1] is Microsoft.Xna.Framework.Vector3 v ? $" at {v}" : "";
        Console.WriteLine($"  f{Frame} SPAWN {__originalMethod.Name}({key}){at} < {string.Join(" < ", st)}");
    }
}
