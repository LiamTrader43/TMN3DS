// Records draws from the game's MersenneTwister through ParisMath's helpers, for tools/random_test.
// Each line: op a b c result (doubles/floats as raw bits so the C side compares exactly).
using Paris;

static class RandomTrace
{
    public static void Run(string outPath)
    {
        using var w = new StreamWriter(outPath);
        var ops = new System.Random(12345); // only chooses which helper to call
        foreach (int seed in new[] { 0, 1, 2, 42, -1, 123456789, int.MinValue })
        {
            var r = new MersenneTwister(seed);
            w.WriteLine($"seed {seed}");
            for (int i = 0; i < 3000; i++)
            {
                switch (ops.Next(5))
                {
                    case 0:
                        w.WriteLine($"d {BitConverter.DoubleToInt64Bits(ParisMath.GetRandom(r))}");
                        break;
                    case 1:
                    {
                        int a = ops.Next(-50, 50), b = ops.Next(-50, 50);
                        w.WriteLine($"i {a} {b} {ParisMath.GetRandom(r, a, b)}");
                        break;
                    }
                    case 2:
                    {
                        int a = ops.Next(-10, 10), b = ops.Next(-10, 10), c = ops.Next(-12, 12);
                        w.WriteLine($"x {a} {b} {c} {ParisMath.GetRandomExclude(r, a, b, c)}");
                        break;
                    }
                    case 3:
                    {
                        float a = (float)(ops.NextDouble() * 20 - 10), b = (float)(ops.NextDouble() * 20 - 10);
                        w.WriteLine($"f {BitConverter.SingleToInt32Bits(a)} {BitConverter.SingleToInt32Bits(b)} " +
                                    $"{BitConverter.SingleToInt32Bits(ParisMath.GetRandom(r, a, b))}");
                        break;
                    }
                    default:
                        w.WriteLine($"n {ParisMath.GetRandomInt(r)}");
                        break;
                }
            }
        }
        // The default (unseeded) global before Randomize is never relied on; a fresh twister with no seed call
        // takes init_genrand(5489) on first draw, which seeded constructors skip.
    }
}
