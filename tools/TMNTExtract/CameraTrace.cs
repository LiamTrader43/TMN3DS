using System.Collections;
using System.Reflection;
using Microsoft.Xna.Framework;
using Paris.Engine;
using Paris.Engine.Graphics.Playfield;
using Paris.Engine.Physic;
using Paris.Engine.Scene;

// Records the game's own stage camera (BeatEmUpCamera) following a body that walks through a stage, as a
// test oracle for TMN3DS's camera (tools/camera_test). Nothing here ships; traces stay in extracted/.
//
// Each frame follows the game's order: the body moves (with camera collision against the camera as it
// was), then the camera updates. Output: magic "TCAM", version 2; the camera's position after its reset
// and before the body is added as its target (2 floats); the body's start position (3) and floor
// height; the camera position after the scene-start snap (2); sample count; then per frame 6 floats:
// body position (3), body floor height, and the camera position after its update (2).
static class CameraTrace
{
    const BindingFlags All = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;

    class Target : GameObject2d, IObjectWithBodyComponent
    {
        public RigidBody BodyComponent { get; set; }
    }

    public static void Run(string contentDir, string scenePath, string outPath, int frames, int seed)
    {
        var scene = (Scene2d)GameData.LoadPbn(Path.Combine(contentDir, scenePath + ".zpbn"));
        typeof(Scene2d).GetField("_activeScene", All).SetValue(null, scene);
        var playfield = scene.Playfield;
        playfield.GetType().GetMethod("GenerateHeightMap", All).Invoke(playfield, null);
        var collisionLayer = playfield.CollisionLayer;

        GameCamera2d camera = null;
        var waypointContainers = new List<GameObject2d>();
        Vector3 spawn = new Vector3(100, 200, 0);
        foreach (var god in (IEnumerable)typeof(Scene2d).GetField("_goList", All).GetValue(scene))
        {
            var go = ((GameObjectData)god).GameObject;
            if (go?.GetType().Name == "PlayerSpawnPoint" && spawn == new Vector3(100, 200, 0)) spawn = go.Position;
            if (go is GameCamera2d c && camera == null) camera = c;
            if (go is Paris.Engine.Gameplay.WaypointContainer) waypointContainers.Add(go);
        }
        if (camera == null) { Console.WriteLine($"{scenePath}: no camera"); return; }

        // The game sizes the camera to the game resolution when it sets up the render view.
        typeof(GameCamera2d).GetProperty("Size", All).SetValue(camera, Paris.Engine.Data.EngineSettings.Singleton.GameResolution);
        foreach (var wc in waypointContainers) wc.Init();
        camera.Init();
        camera.Reset();
        // Arena locks (camera blocks) only release when their enemy waves are beaten; they are recorded
        // separately once enemies exist. This trace covers following.
        ((System.Collections.IList)camera.GetType().GetField("_camBlocks", All).GetValue(camera))?.Clear();

        var target = new Target();
        var body = new RigidBody(target, new Rectangle(-8, -8, 16, 16)) { Enabled = true };
        target.BodyComponent = body;
        body.CollisionMask |= CollisionFlag.CAMERA;
        body.CameraBoundsOffsetHorizontal = PhysicsTrace.CameraMarginX;
        body.CameraBoundsOffsetVertical = PhysicsTrace.CameraMarginY;
        body.Reset();
        body.Position = spawn;
        body.IntermediatePosition = spawn;
        body.Displacement.Enabled = true;
        body.PostTick(0);
        float startFloor = body.FloorHeight;
        target.Position = spawn;

        var initPos = camera.Position;
        // Scene start: the camera snaps to its target before the first frame.
        camera.AddTarget(target);
        camera.ForceReset = true;
        camera.UpdatePosition(0f);
        var startPos = camera.Position;
        if (Environment.GetEnvironmentVariable("CAMDUMP") == "1")
        {
            foreach (var n in new[] { "Accel", "MaxSpeed", "MinSpeed", "FollowAccel", "FollowMaxSpeed", "FollowAdjustDelay",
                "CustomDeadZone", "CameraProjectionMode", "UseLegacyCameraAveraging", "Zoom", "DoFollow", "FollowPause",
                "UseLastVerticalDelta", "DisableAutoForceReset", "CameraType" })
            {
                var pr = camera.GetType().GetProperty(n, All);
                Console.WriteLine($"  {n} = {(pr != null ? pr.GetValue(camera) : camera.GetType().GetField(n, All)?.GetValue(camera))}");
            }
            var es = Paris.Engine.Data.EngineSettings.Singleton;
            Console.WriteLine($"  deadzone H {es.CameraDeadzoneHorizontal} V {es.CameraDeadzoneVertical}  scene offset {scene.Offset}");
            var wps = (Paris.Engine.Gameplay.WaypointContainer)camera.GetType().GetField("_waypoints", All).GetValue(camera);
            Console.WriteLine($"  waypoints {wps?.Waypoints.Count} length {wps?.Length}");
            foreach (var wp in wps?.Waypoints ?? new List<Paris.Engine.Gameplay.WaypointInfo>())
                Console.WriteLine($"    {wp.Position} tol {wp.Tolerance}");
        }

        var rng = new Random(seed);
        var samples = new List<float[]>();
        const float dt = 1f / 60f;
        Vector2 dir = Vector2.Zero;
        bool airborne = spawn.Z > body.FloorHeight;
        for (int f = 0; f < frames; f++)
        {
            if (f % 30 == 0)
            {
                // Mostly forward through the stage, with detours up, down and back.
                double r = rng.NextDouble();
                dir = r < 0.55 ? new Vector2(1, 0)
                    : r < 0.7 ? Vector2.Normalize(new Vector2(1, rng.NextDouble() < 0.5 ? -1 : 1))
                    : r < 0.82 ? new Vector2(0, rng.NextDouble() < 0.5 ? -1 : 1)
                    : r < 0.92 ? new Vector2(-1, 0)
                    : Vector2.Zero;
            }
            var d = body.Displacement;
            float gravity = airborne && d.Speed.Z > 0 ? 1440 : 900;
            if (!airborne && rng.NextDouble() < 0.01)
            {
                d.Speed = new Vector3(d.Speed.X, d.Speed.Y, 480);
                airborne = true;
                gravity = 1440;
            }
            float speed = rng.NextDouble() < 0.15 ? 320 : 140;
            d.Acceleration = new Vector3(1600, 1600, gravity);
            d.MaxSpeed = new Vector3(dir.X * speed, dir.Y * speed, -1800);

            body.Tick(dt);
            target.Position = body.Position;
            body.DoCameraCollision(camera.GetCollisionBounds());
            body.DoPlayfieldCollision3D(playfield, collisionLayer);
            body.DoPlayfieldCollision3D(playfield, collisionLayer);
            body.PostTick(dt);
            target.Position = body.Position;
            if (body.PlayfieldCollision.Z != 0 && d.Speed.Z < 0)
            {
                d.Speed = new Vector3(d.Speed.X, d.Speed.Y, 0);
                airborne = false;
            }

            camera.UpdatePosition(dt);
            var p = body.Position;
            samples.Add(new[] { p.X, p.Y, p.Z, body.FloorHeight, camera.Position.X, camera.Position.Y });
            if (p.Z < -100) break; // fell into a pit
        }

        Directory.CreateDirectory(Path.GetDirectoryName(outPath));
        using var w = new BinaryWriter(File.Create(outPath));
        w.Write(0x4D414354u); // "TCAM"
        w.Write(2);
        w.Write(initPos.X);
        w.Write(initPos.Y);
        w.Write(spawn.X);
        w.Write(spawn.Y);
        w.Write(spawn.Z);
        w.Write(startFloor);
        w.Write(startPos.X);
        w.Write(startPos.Y);
        w.Write(samples.Count);
        foreach (var s in samples)
            foreach (var v in s)
                w.Write(v);
        var last = samples.Count > 0 ? samples[^1] : new float[6];
        Console.WriteLine($"{scenePath}: {samples.Count} frames, camera start ({startPos.X}, {startPos.Y}) end ({last[4]}, {last[5]}), body end x {last[0]:0}");
    }
}
