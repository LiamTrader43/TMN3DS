using System.Reflection;
using System.Runtime.CompilerServices;
using HarmonyLib;
using Microsoft.Xna.Framework.Audio;

// The survival oracle's sounds play out in game time: a SoundEffectInstance is Playing for its sound's duration (at
// its pitch) from the frame Play started it, as the real game hears it at 60 frames a second. Left to the audio thread,
// the headless run outpaces the sound, and whether a sound was still playing (SFX.Play then defers to the next
// AudioManager.Tick, moving its pitch draw) differed from one run to the next.
static class GameTimeAudio
{
    public static int Frame; // (the oracle's frame: set before each frame's ticks)

    sealed class Info
    {
        public int Start;
        public bool Playing;
    }

    static readonly ConditionalWeakTable<SoundEffectInstance, Info> _infos = new ConditionalWeakTable<SoundEffectInstance, Info>();
    static readonly FieldInfo _parent = AccessTools.Field(typeof(SoundEffectInstance), "parentEffect");
    static readonly FieldInfo _state = AccessTools.Field(typeof(SoundEffectInstance), "INTERNAL_state");
    static readonly FieldInfo _dynamic = AccessTools.Field(typeof(SoundEffectInstance), "isDynamic");
    static bool _installed;

    public static void Install()
    {
        if (_installed)
            return;
        _installed = true;
        var h = new Harmony("tmntextract.gametimeaudio");
        h.Patch(AccessTools.Method(typeof(SoundEffectInstance), "Play"),
            postfix: new HarmonyMethod(typeof(GameTimeAudio), nameof(PlayPostfix)));
        h.Patch(AccessTools.PropertyGetter(typeof(SoundEffectInstance), "State"),
            prefix: new HarmonyMethod(typeof(GameTimeAudio), nameof(StatePrefix)));
        foreach (var m in typeof(SoundEffectInstance).GetMethods(BindingFlags.Instance | BindingFlags.Public))
            if (m.Name == "Stop" && m.DeclaringType == typeof(SoundEffectInstance))
                h.Patch(m, postfix: new HarmonyMethod(typeof(GameTimeAudio), nameof(StopPostfix)));
    }

    static void PlayPostfix(SoundEffectInstance __instance)
    {
        if ((bool)_dynamic.GetValue(__instance) || (SoundState)_state.GetValue(__instance) != SoundState.Playing)
            return;
        var i = _infos.GetOrCreateValue(__instance);
        i.Start = Frame;
        i.Playing = true;
    }

    static void StopPostfix(SoundEffectInstance __instance)
    {
        if (_infos.TryGetValue(__instance, out var i))
            i.Playing = false;
    }

    static bool StatePrefix(SoundEffectInstance __instance, ref SoundState __result)
    {
        if ((bool)_dynamic.GetValue(__instance) || !_infos.TryGetValue(__instance, out var i) || !i.Playing ||
            (SoundState)_state.GetValue(__instance) != SoundState.Playing)
            return true; // (paused, stopped, streamed: FNA's own)
        if (!__instance.IsLooped)
        {
            var se = (SoundEffect)_parent.GetValue(__instance);
            double rate = Math.Pow(2.0, __instance.Pitch); // (pitch in octaves: it plays that much faster)
            if ((Frame - i.Start) / 60.0 * rate >= se.Duration.TotalSeconds)
            {
                i.Playing = false;
                __instance.Stop(true);
                __result = SoundState.Stopped;
                return false;
            }
        }
        __result = SoundState.Playing;
        return false;
    }
}
