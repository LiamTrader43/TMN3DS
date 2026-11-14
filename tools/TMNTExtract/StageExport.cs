using System.Collections;
using System.Reflection;
using System.Text.Json;

// Exports a stage scene (art + gameplay objects + playfield layers) to TMN3DS's intermediate JSON.
static class StageExport
{
    const BindingFlags All = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;

    // Reads a property or field by name, searching base classes; null when absent.
    static object Get(object o, string name)
    {
        for (var t = o?.GetType(); t != null; t = t.BaseType)
        {
            var p = t.GetProperty(name, All | BindingFlags.DeclaredOnly);
            if (p != null && p.GetIndexParameters().Length == 0) return p.GetValue(o);
            var f = t.GetField(name, All | BindingFlags.DeclaredOnly);
            if (f != null) return f.GetValue(o);
        }
        return null;
    }

    static T Get<T>(object o, string name, T fallback = default) => Get(o, name) is T v ? v : fallback;

    static float[] V2(object v) => v is Microsoft.Xna.Framework.Vector2 a ? new[] { a.X, a.Y } : new[] { 0f, 0f };
    static float[] V3(object v) => v is Microsoft.Xna.Framework.Vector3 a ? new[] { a.X, a.Y, a.Z } : new[] { 0f, 0f, 0f };
    static int[] Rgba(object v) => v is Microsoft.Xna.Framework.Color c ? new int[] { c.R, c.G, c.B, c.A } : new[] { 255, 255, 255, 255 };

    static string IdString(object id) => id == null ? "" : Get<string>(id, "_id") ?? Get<string>(id, "ID") ?? "";

    // Mirrors GameObject2d.GetBasePriorityInfo: override, then instance, then class priority.
    static string EffectivePriority(object go)
    {
        foreach (var field in new[] { "OverrideRenderPriority", "InstanceRenderPriority", "ClassRenderPriority" })
        {
            string id = IdString(Get(go, field));
            if (id != "") return id;
        }
        return "Default";
    }

    public static void Export(string contentDir, string scenePath, string outPath)
    {
        var scene = GameData.LoadPbn(Path.Combine(contentDir, scenePath + ".zpbn"));
        var priorities = ((IEnumerable)Get(GameData.LoadPbn(Path.Combine(contentDir, "Global", "RenderPriorities.zpbn")), "Items"))
            .Cast<object>().Select(p => new { name = Get<string>(p, "_name"), background = Get<bool>(p, "IsBackground") }).ToList();

        var textures = new List<object>();
        var anims = new List<object>();
        var others = new List<object>();
        List<float[]> cameraPath = null;
        // Base-scene objects come through twice when a scene is loaded outside the game (once from the
        // base scene, once from the scene's own list); keep one of each.
        var seen = new HashSet<(string, string, float, float, float)>();
        foreach (var god in (IEnumerable)Get(scene, "_goList"))
        {
            var go = Get(god, "GameObject");
            if (go == null) continue;
            string type = go.GetType().Name;
            var p = V3(Get(go, "Position"));
            if (!seen.Add((type, Get<string>(go, "Name"), p[0], p[1], p[2]))) continue;
            // The beat-'em-up camera centers itself on the first waypoint path in the scene.
            if (go is Paris.Engine.Gameplay.WaypointContainer wc && cameraPath == null)
                cameraPath = wc.Waypoints.Select(w => new[] { w.Position.X, w.Position.Y }).ToList();
            var common = new
            {
                type,
                name = Get<string>(go, "Name"),
                pos = V3(Get(go, "Position")),
                priority = EffectivePriority(go),
                startActive = Get<bool>(go, "StartActive", true),
                baseScene = Get<bool>(go, "IsBaseSceneObject"),
            };
            if (go is Paris.Engine.GameObject.TextureGameObject)
            {
                textures.Add(new
                {
                    common,
                    texture = Get<string>(go, "TexturePath"),
                    crop = V2(Get(go, "CropPos")).Concat(V2(Get(go, "CropSize"))).ToArray(),
                    origin = V2(Get(go, "Origin")),
                    parallax = V2(Get(go, "ParallaxSpeed")),
                    flipH = Get<bool>(go, "HorizontalFlip"),
                    flipV = Get<bool>(go, "VerticalFlip"),
                    rotation = Get<float>(go, "Rotation"),
                    color = Rgba(Get(go, "TextureColor")),
                    translucent = Get<bool>(go, "Translucent"),
                });
            }
            else if (type is "BasicAnimatedGameObject" or "BasicShadowAnimatedGameObject" or "TriggerableBasicAnim" or "CutsceneTenderizer")
            {
                anims.Add(new
                {
                    common,
                    set = Get<string>(go, "AnimationSet"),
                    anim = IdString(Get(go, "CurrentAnimation")),
                    palette = Get<int>(go, "ShaderPaletteIndex"),
                    // (BasicAnimatedGameObject.CurrentPalette: a texture of its set by name, its row when the set has it)
                    paletteName = (Get(go, "CurrentPalette") as Paris.Engine.Graphics.Animations.PaletteID)?.ID,
                    parallax = V2(Get(go, "ParallaxSpeed")),
                    flipH = Get<bool>(go, "HorizontalFlip"),
                    flipV = Get<bool>(go, "VerticalFlip"),
                    rotation = Get<float>(go, "Rotation"),
                    color = Rgba(Get(go, "AnimationColor")),
                    translucent = Get<bool>(go, "Translucent"),
                    startVisible = Get<bool>(go, "StartVisible", true),
                    randomFrame = Get<bool>(go, "UseRandomFrame"),
                    initialFrame = Get<int>(go, "InitialFrame"),
                });
            }
            else
            {
                others.Add(common);
            }
        }

        var playfield = Get(scene, "Playfield");
        var layers = new List<object>();
        foreach (var layer in (IEnumerable)Get(playfield, "_layerList") ?? Array.Empty<object>())
        {
            if (layer is not Paris.Engine.Graphics.Playfield.TileLayer) continue;
            var rows = ((IEnumerable)Get(layer, "_tilemap")).Cast<IEnumerable>().ToList();
            var tiles = rows.Select(r => r.Cast<object>().Select(t => t == null ? 0 : Get<int>(t, "TileID")).ToArray()).ToList();
            var effects = rows.Select(r => r.Cast<object>().Select(t => t == null ? 0 : Convert.ToInt32(Get(t, "Effect"))).ToArray()).ToList();
            layers.Add(new
            {
                description = Get<string>(layer, "description"),
                tileset = Get<string>(layer, "_tilesetFilename"),
                tileSize = Get<int>(layer, "_tileSize"),
                hidden = Get<bool>(layer, "hidden"),
                autoCollisions = Get<bool>(layer, "AutoGenerateCollisions"),
                parallax = V2(Get(layer, "SuperParallaxSpeed")),
                priority = IdString(Get(layer, "Priority")),
                color = Rgba(Get(layer, "ColorTint")),
                tiles,
                effects,
            });
        }

        // The game derives a per-tile heightmap (ground height + flags) from the collision layer when a
        // stage starts. Run its own generator so collision matches exactly.
        object heightmap = null;
        if (layers.Count > 0)
        {
            playfield.GetType().GetMethod("GenerateHeightMap", All).Invoke(playfield, null);
            var hm = ((IEnumerable)Get(playfield, "Heightmap")).Cast<IEnumerable>().Select(r => r.Cast<object>().ToList()).ToList();
            var collision = ((IEnumerable)Get(playfield, "_layerList")).Cast<object>().First();
            heightmap = new
            {
                width = hm.Count > 0 ? hm[0].Count : 0,
                height = hm.Count,
                tileSize = Get<int>(collision, "_tileScale"),
                heights = hm.SelectMany(r => r.Select(h => (int)Get<short>(h, "Height"))).ToArray(),
                flags = hm.SelectMany(r => r.Select(h => Convert.ToInt32(Get(h, "Flag")))).ToArray(),
                pitHeights = hm.SelectMany(r => r.Select(h => (int)Get<short>(h, "PitDetectionHeight"))).ToArray(),
                // The collision tiles' own flags (the heightmap's are derived): plain, and with the tile's
                // horizontal flip applied, which swaps the diagonal direction.
                tileMasks = ((IEnumerable)Get(collision, "_tilemap")).Cast<IEnumerable>()
                    .SelectMany(r => r.Cast<object>().Select(t => t == null ? 0 : Convert.ToInt32(Get(t, "Mask")))).ToArray(),
                tileMasksFlipped = ((IEnumerable)Get(collision, "_tilemap")).Cast<IEnumerable>()
                    .SelectMany(r => r.Cast<object>().Select(t => t == null ? 0 : Convert.ToInt32(Get(t, "MaskWithFlip")))).ToArray(),
                // Their ids (Tile.Modifier: a conveyor's speed comes with the tile)
                tileIds = ((IEnumerable)Get(collision, "_tilemap")).Cast<IEnumerable>()
                    .SelectMany(r => r.Cast<object>().Select(t => t == null ? 0 : Math.Clamp(Get<int>(t, "TileID"), 0, 255))).ToArray(),
            };
        }

        var doc = new
        {
            source = scenePath.Replace('\\', '/'),
            heightmap,
            cameraPath = cameraPath ?? new List<float[]>(),
            baseScene = Get<string>(scene, "_baseSceneName"),
            playfieldPath = Get<string>(scene, "_playfieldPath"),
            music = Get<string>(scene, "Music"),
            musicIntro = Get<string>(scene, "MusicIntro"),
            backgroundColor = Rgba(Get(scene, "BackgroundColor")),
            cameraType = Get(scene, "CameraType")?.ToString(),
            playfieldSize = V2(Get(scene, "PlayfieldSize")),
            is3D = Get<bool>(playfield, "Is3D"),
            priorities,
            layers,
            textures,
            anims,
            objects = others,
        };
        Directory.CreateDirectory(Path.GetDirectoryName(outPath));
        File.WriteAllText(outPath, JsonSerializer.Serialize(doc, new JsonSerializerOptions { IncludeFields = true }));
        Console.WriteLine($"{scenePath}: {textures.Count} textures, {anims.Count} anims, {others.Count} other objects, {layers.Count} tile layers");
    }

}
