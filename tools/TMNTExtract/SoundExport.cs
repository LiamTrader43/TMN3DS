using System.Text;
using System.Text.Json;

// The game's sound definitions (Content\Audio\SoundsSettings: Paris.Engine.SoundSettings) as JSON: the global
// volumes, the playback channels, every sound (with where its PCM is in Audio\SFXPack.pbn: 16-bit stereo 48 kHz,
// in the settings' order, each an int32 size then the data), the sound groups and the music list. The sounds
// themselves stay in the game's files; tools/pack_sounds.py converts the ones a level needs. Nothing here ships.
static class SoundExport
{
    public static void Run(string contentDir, string outPath)
    {
        var settings = (Paris.Engine.SoundSettings)GameData.LoadPbn(Path.Combine(contentDir, "Audio", "SoundsSettings.zpbn"));
        // Where each sound's data is in the pack
        var offsets = new List<(long offset, int size)>();
        using (var f = File.OpenRead(Path.Combine(contentDir, "Audio", "SFXPack.pbn")))
        using (var r = new BinaryReader(f))
        {
            for (int i = 0; i < settings.Sounds.Count; i++)
            {
                int size = r.ReadInt32();
                offsets.Add((f.Position, size));
                f.Seek(Math.Max(size, 0), SeekOrigin.Current);
            }
        }
        var sb = new StringBuilder("{");
        var g = settings.Settings;
        sb.Append($"\"masterVolume\":{F(g.MasterVolume)},\"masterMusicVolume\":{F(g.MasterMusicVolume)},\"masterSoundVolume\":{F(g.MasterSoundVolume)}");
        sb.Append(",\"channels\":[");
        for (int i = 0; i < settings.Channels.Count; i++)
        {
            var c = settings.Channels[i];
            if (i > 0) sb.Append(',');
            sb.Append($"{{\"name\":{S(c.Name)},\"volume\":{F(c.Volume)},\"maxSounds\":{c.MaxSounds},\"playType\":{S(c.PlayType.ToString())}}}");
        }
        sb.Append("],\"sounds\":[");
        for (int i = 0; i < settings.Sounds.Count; i++)
        {
            if (i > 0) sb.Append(',');
            WriteSound(sb, settings.Sounds[i]);
            sb.Length--; // (reopen the object for the pack position)
            sb.Append($",\"packOffset\":{offsets[i].offset},\"packSize\":{offsets[i].size}}}");
        }
        sb.Append("],\"groups\":[");
        for (int i = 0; i < settings.SoundGroups.Count; i++)
        {
            var sg = settings.SoundGroups[i];
            if (i > 0) sb.Append(',');
            sb.Append($"{{\"id\":{S(sg.ID)},\"cooldown\":{F(sg.Cooldown)},\"chanceToPlay\":{sg.ChanceToPlay},\"sounds\":[");
            bool first = true;
            foreach (var s in sg.SoundList)
            {
                if (!first) sb.Append(',');
                first = false;
                sb.Append(S(s.ID));
            }
            sb.Append("]}");
        }
        sb.Append("],\"music\":[");
        for (int i = 0; i < settings.Music.Count; i++)
        {
            if (i > 0) sb.Append(',');
            WriteSound(sb, settings.Music[i]);
        }
        sb.Append("]}");
        File.WriteAllText(outPath, sb.ToString());
        Console.WriteLine($"{outPath}: {settings.Sounds.Count} sounds, {settings.SoundGroups.Count} groups, {settings.Channels.Count} channels, {settings.Music.Count} music");
    }

    static void WriteSound(StringBuilder sb, Paris.Engine.SoundSettings.SoundInfo s)
    {
        sb.Append($"{{\"id\":{S(s.SoundID)},\"volume\":{F(s.Volume)},\"poolSize\":{s.PoolSize},\"loopType\":{S(s.LoopType.ToString())}");
        sb.Append($",\"cutOffType\":{S(s.CutOffType.ToString())},\"pitchMin\":{F(s.PitchMin)},\"pitchMax\":{F(s.PitchMax)}");
        sb.Append($",\"isVO\":{(s.IsVO ? "true" : "false")},\"cooldown\":{F(s.Cooldown)},\"channels\":[");
        for (int k = 0; k < s.PlaybackChannels.Count; k++)
        {
            if (k > 0) sb.Append(',');
            sb.Append(S(s.PlaybackChannels[k]));
        }
        sb.Append("]}");
    }

    static string S(string s) => JsonSerializer.Serialize(s ?? "");
    static string F(float f) => f.ToString(System.Globalization.CultureInfo.InvariantCulture);
}
