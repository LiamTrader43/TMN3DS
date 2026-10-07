using System.Collections;
using System.Reflection;
using Microsoft.Xna.Framework;
using Paris.Engine;
using Paris.Engine.Graphics.Playfield;
using Paris.Engine.Physic;
using Paris.Engine.Scene;

// Records the game's own body physics on scripted movement, as a test oracle for TMN3DS's
// reimplementation (tools/physics_test). Nothing here ships; the traces stay in extracted/.
//
// Each frame runs the engine's per-frame order for a body (CollisionManager.Tick): displacement tick,
// camera collision, playfield collision (twice), then PostTick, which computes the floor height.
//
// Output: one binary file per scene. Header: magic "TPHY", version 2, sample count. Each sample is 15
// little-endian floats: position before the frame (3), position after the displacement tick (3), the
// camera bounds used (x, y, w, h), the floor height going in, the position after the frame (3), and the
// floor height after the frame.
static class PhysicsTrace
{
    const BindingFlags All = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
    public const int CameraMarginX = 20, CameraMarginY = 0; // Leonardo's actor template

    public static void Run(string contentDir, string scenePath, string outPath, int runs, int frames, int seed)
    {
        var scene = (Scene2d)GameData.LoadPbn(Path.Combine(contentDir, scenePath + ".zpbn"));
        typeof(Scene2d).GetField("_activeScene", All).SetValue(null, scene);
        var playfield = scene.Playfield;
        playfield.GetType().GetMethod("GenerateHeightMap", All).Invoke(playfield, null);
        var collisionLayer = playfield.CollisionLayer;

        Vector3 spawn = new Vector3(100, 200, 0);
        foreach (var god in (IEnumerable)typeof(Scene2d).GetField("_goList", All).GetValue(scene))
        {
            var go = ((GameObjectData)god).GameObject;
            if (go?.GetType().Name == "PlayerSpawnPoint") { spawn = go.Position; break; }
        }

        var rng = new Random(seed);
        var samples = new List<float[]>();
        const float dt = 1f / 60f;
        for (int run = 0; run < runs; run++)
        {
            var owner = new GameObject2d();
            var body = new RigidBody(owner, new Rectangle(-8, -8, 16, 16)) { Enabled = true };
            body.CollisionMask |= CollisionFlag.CAMERA;
            body.CameraBoundsOffsetHorizontal = CameraMarginX;
            body.CameraBoundsOffsetVertical = CameraMarginY;
            // Start near the spawn point (at its height, like the game) so walks cover the playable area.
            var start = spawn + new Vector3(rng.Next(-24, 24), rng.Next(-24, 24), 0);
            body.Reset();
            body.Position = start;
            body.IntermediatePosition = start;
            body.Displacement.Enabled = true;
            body.PostTick(0);

            // The camera frame wanders around the body so all four camera edges get exercised.
            Vector2 camOffset = Vector2.Zero;
            Vector2 dir = Vector2.Zero;
            float speed = 140;
            bool airborne = start.Z > 0;
            for (int f = 0; f < frames; f++)
            {
                if (f % 20 == 0)
                {
                    double a = rng.NextDouble() * Math.PI * 2;
                    dir = new Vector2((float)Math.Cos(a), (float)Math.Sin(a));
                    if (rng.NextDouble() < 0.3) dir = new Vector2(Math.Sign(dir.X), 0);
                    else if (rng.NextDouble() < 0.3) dir = Vector2.Normalize(new Vector2(Math.Sign(dir.X), Math.Sign(dir.Y)));
                    speed = rng.NextDouble() < 0.2 ? 320 : 140;
                }
                if (f % 45 == 0)
                    camOffset = new Vector2(rng.Next(-260, 260), rng.Next(-150, 150));
                var d = body.Displacement;
                float gravity = airborne && d.Speed.Z > 0 ? 1440 : 900;
                if (!airborne && rng.NextDouble() < 0.03)
                {
                    d.Speed = new Vector3(d.Speed.X, d.Speed.Y, 480);
                    airborne = true;
                    gravity = 1440;
                }
                d.Acceleration = new Vector3(1600, 1600, gravity);
                d.MaxSpeed = new Vector3(dir.X * speed, dir.Y * speed, -1800);

                var before = body.Position;
                float floorBefore = body.FloorHeight;
                var camera = new Rectangle((int)(before.X - 240 + camOffset.X), (int)(before.Y - 135 + camOffset.Y), 480, 270);

                body.Tick(dt);
                var target = body.Position;
                owner.Position = body.Position;
                body.DoCameraCollision(camera);
                body.DoPlayfieldCollision3D(playfield, collisionLayer);
                body.DoPlayfieldCollision3D(playfield, collisionLayer);
                body.PostTick(dt);
                var after = body.Position;
                owner.Position = after;
                samples.Add(new[] {
                    before.X, before.Y, before.Z, target.X, target.Y, target.Z,
                    camera.X, camera.Y, camera.Width, camera.Height, floorBefore,
                    after.X, after.Y, after.Z, body.FloorHeight });

                // Landing: what the character code does when the body hits the ground.
                if (body.PlayfieldCollision.Z != 0 && d.Speed.Z < 0)
                {
                    d.Speed = new Vector3(d.Speed.X, d.Speed.Y, 0);
                    airborne = false;
                }
                if (after.Z < -100) break; // fell into a pit
            }
        }

        Directory.CreateDirectory(Path.GetDirectoryName(outPath));
        using var w = new BinaryWriter(File.Create(outPath));
        w.Write(0x59485054u); // "TPHY"
        w.Write(2);
        w.Write(samples.Count);
        foreach (var s in samples)
            foreach (var v in s)
                w.Write(v);
        Console.WriteLine($"{scenePath}: {samples.Count} samples");
    }
}
