using System.IO.Compression;
using Paris.Engine;

static class GameData
{
    // The hidden FNA game and its graphics device (see BootstrapEngine).
    public static Microsoft.Xna.Framework.Game Game;
    public static Microsoft.Xna.Framework.GraphicsDeviceManager Graphics;

    // Loads a .pbn / .zpbn (raw-deflate-compressed) file with the game's own serializers.
    public static object LoadPbn(string path)
    {
        using Stream s = path.EndsWith(".zpbn")
            ? new DeflateStream(File.OpenRead(path), CompressionMode.Decompress)
            : File.OpenRead(path);
        var ms = new MemoryStream();
        s.CopyTo(ms);
        ms.Position = 0;
        return BinaryContentManager.Singleton.Load(ms);
    }

    // The name of the serializer a .pbn / .zpbn starts with (its type's ReadWriter, e.g.
    // "ParisSerializer.AnimatedObject2dDataReadWriter"), read without loading the rest; null if unreadable.
    public static string PbnTypeName(string path)
    {
        try
        {
            using Stream s = path.EndsWith(".zpbn")
                ? new DeflateStream(File.OpenRead(path), CompressionMode.Decompress)
                : File.OpenRead(path);
            return new BinaryReader(s).ReadString();
        }
        catch (Exception)
        {
            return null;
        }
    }
}
