using System.Collections;
using System.Globalization;
using System.Reflection;
using System.Text;
using Microsoft.Xna.Framework;

// A game menu (Paris.Engine.GameMenu, e.g. Menu\Project\CompletionHUD) as JSON: each control with its children, the
// properties that matter for drawing it (place, text resolved to English, font, colors, alignment, animation, box).
// The menu is loaded and initialized as the game does. Nothing here ships.
static class MenuExport
{
    static readonly string[] Props =
    {
        "Name", "Position", "Visible", "StartActive", "Text", "Title", "TextFont", "TextColor", "OutlineColor",
        "InnerOutlineColor", "OuterOutlineColor", "TextAlignement", "Alignment", "Scale", "OverrideString",
        "DropShadowColor", "DropShadowOffset", "AnimationPath", "StartAnim", "StartAnimColor", "Dimensions", "Color",
        "Value", "DecimalPlaces", "Format", "Case", "FormatString", "FormatLocID", "TextOffset",
    };

    public static void Run(string contentDir, string menuPath, string outPath)
    {
        var loc = Paris.Engine.Context.ContextManager.Singleton.LoadContent<List<List<string>>>(
            Paris.Engine.System.Localisation.LocManager.LOCMANAGER_ROOT_PATH + "English", true);
        var locById = new Dictionary<string, string>();
        foreach (var row in loc) if (row.Count >= 2) locById[row[0]] = row[1];
        // (menus with input bindings, as the HUD, look their actions up while loading: an empty action manager will do)
        if (Paris.System.Input.InputActionManager.Singleton == null)
            new Paris.System.Input.InputActionManager();
        // (dialog boxes lay their text out as they load: the renderer and the game's fonts, as SceneTrace makes them)
        if (Paris.Engine.Graphics.Renderer.Singleton == null && !menuPath.EndsWith("HUD"))
        {
            PlayerTrace.InitGameGlobals();
            Paris.Engine.Data.EngineSettings.Singleton.GameLoaded();
            var all = System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Public;
            var renderer = new Paris.Engine.Graphics.Renderer(GameData.Graphics.GraphicsDevice, true, GameData.Game.Window);
            typeof(Paris.Engine.Graphics.Renderer).GetField("_graphics", all).SetValue(renderer, GameData.Graphics);
            typeof(Paris.Engine.Graphics.Renderer).GetField("_game", all).SetValue(renderer, GameData.Game);
            renderer.Init();
            renderer.LoadFonts(Paris.Engine.Data.EngineSettings.Singleton.GameFontList);
        }
        // (and dialog boxes lay their text out as they load, unless in editor mode)
        bool editor = Paris.Engine.Context.ContextManager.Singleton.EditorMode;
        Paris.Engine.Context.ContextManager.Singleton.EditorMode = menuPath.EndsWith("HUD") && !menuPath.EndsWith("CompletionHUD");
        var menu = Paris.Engine.Context.ContextManager.Singleton.LoadContent<Paris.Engine.GameMenu>(menuPath, false, true);
        Paris.Engine.Context.ContextManager.Singleton.EditorMode = editor;
        try { menu.Init(); } catch (Exception) { } // (needs a running scene; the loaded data has what is exported)
        var sb = new StringBuilder("[");
        bool first = true;
        foreach (var o in menu.ObjectList)
        {
            if (!first) sb.Append(',');
            first = false;
            WriteObject(sb, o, locById);
        }
        sb.Append(']');
        File.WriteAllText(outPath, sb.ToString());
        Console.WriteLine($"{outPath}: {menu.ObjectList.Count} top-level controls");
    }

    static void WriteObject(StringBuilder sb, object o, Dictionary<string, string> loc)
    {
        var t = o.GetType();
        sb.Append("{\"type\":\"").Append(t.Name).Append('"');
        foreach (var name in Props)
        {
            var p = t.GetProperty(name, BindingFlags.Instance | BindingFlags.Public);
            if (p == null || p.GetIndexParameters().Length > 0) continue;
            object v;
            try { v = p.GetValue(o); } catch { continue; }
            sb.Append(",\"").Append(name).Append("\":");
            WriteValue(sb, v, loc);
        }
        // Every control's own settings too (a gauge's animations and sizes, a tiled control's size...): the
        // settable public properties its class declares.
        foreach (var p in t.GetProperties(BindingFlags.Instance | BindingFlags.Public | BindingFlags.DeclaredOnly))
        {
            if (Array.IndexOf(Props, p.Name) >= 0 || p.GetIndexParameters().Length > 0 || p.SetMethod == null ||
                !p.SetMethod.IsPublic)
                continue;
            object v;
            try { v = p.GetValue(o); } catch { continue; }
            sb.Append(",\"").Append(p.Name).Append("\":");
            WriteValue(sb, v, loc);
        }
        if (o is Paris.Engine.GameObject2d go && go.Children != null && go.Children.Count > 0)
        {
            sb.Append(",\"children\":[");
            for (int i = 0; i < go.Children.Count; i++)
            {
                if (i > 0) sb.Append(',');
                WriteObject(sb, go.Children[i], loc);
            }
            sb.Append(']');
        }
        sb.Append('}');
    }

    static void WriteValue(StringBuilder sb, object v, Dictionary<string, string> loc)
    {
        switch (v)
        {
            case null: sb.Append("null"); return;
            case string s: sb.Append(System.Text.Json.JsonSerializer.Serialize(s)); return;
            case bool b: sb.Append(b ? "true" : "false"); return;
            case float f: sb.Append(f.ToString(CultureInfo.InvariantCulture)); return;
            case int i: sb.Append(i); return;
            case Vector2 v2: sb.Append($"[{F(v2.X)},{F(v2.Y)}]"); return;
            case Vector3 v3: sb.Append($"[{F(v3.X)},{F(v3.Y)},{F(v3.Z)}]"); return;
            case Rectangle r: sb.Append($"[{r.X},{r.Y},{r.Width},{r.Height}]"); return;
            case Color c: sb.Append($"[{c.R},{c.G},{c.B},{c.A}]"); return;
            case Paris.Engine.System.Localisation.LocID l:
                sb.Append("{\"id\":").Append(System.Text.Json.JsonSerializer.Serialize(l.ID ?? ""));
                sb.Append(",\"text\":").Append(System.Text.Json.JsonSerializer.Serialize(
                    l.ID != null && loc.TryGetValue(l.ID, out var str) ? str : ""));
                sb.Append('}');
                return;
        }
        var t = v.GetType();
        if (t.IsEnum) { sb.Append('"').Append(v.ToString()).Append('"'); return; }
        var idProp = t.GetProperty("ID", BindingFlags.Instance | BindingFlags.Public);
        if (idProp != null && idProp.PropertyType == typeof(string))
        {
            sb.Append(System.Text.Json.JsonSerializer.Serialize((string)idProp.GetValue(v) ?? ""));
            return;
        }
        if (t.IsPrimitive) { sb.Append(Convert.ToString(v, CultureInfo.InvariantCulture)); return; }
        sb.Append(System.Text.Json.JsonSerializer.Serialize(v.ToString()));
    }

    static string F(float f) => f.ToString(CultureInfo.InvariantCulture);
}
