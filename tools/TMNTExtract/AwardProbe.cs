using HarmonyLib;
using Paris.Engine.System;
using Paris.Game;
using Paris.Game.Actor;

// The level complete info the game makes (GameInfo.CreateLevelCompleteInfo: the award, its winner, the tally) and each
// player's stats it was made from, printed as it's made: "LEVELCOMPLETE ..." then a "  player ..." line per player
// (scene_test prints the same for the port's). Always on: one line per level complete.
static class AwardProbe
{
    public static int Frame;

    public static void Install()
    {
        var h = new Harmony("tmntextract.awardprobe");
        h.Patch(AccessTools.Method(typeof(GameInfo), "CreateLevelCompleteInfo"),
            postfix: new HarmonyMethod(typeof(AwardProbe), nameof(Postfix)));
            }

    static string F(float v) => v.ToString("R", System.Globalization.CultureInfo.InvariantCulture);

    static void Postfix(LevelCompletedExtraInfo __result)
    {
        var i = __result;
        string winners = i.LongestHitStreakWinners == null ? "-" : string.Join(",", i.LongestHitStreakWinners);
        var kos = new System.Collections.Generic.List<string>();
        for (int k = 0; k < i.TotalKOs.Length; k++)
            if (i.TotalKOs[k] != -1)
                kos.Add($"{k}:{i.TotalKOs[k]}/{i.TotalKOCharacterID[k]}");
        Console.WriteLine($"  f{Frame} LEVELCOMPLETE award {(int)i.AwardType} winner {(i.AwardWinnerPlayerID == byte.MaxValue ? -1 : i.AwardWinnerPlayerID)} " +
                          $"time {F(i.TimeInStage)} hits {i.TotalHitCount} streak {i.LongestHitStreak} winners {winners} kos {string.Join(" ", kos)}");
        foreach (var info in PlayerManager.Singleton.Players)
        {
            var p = Paris.Engine.Scene.Scene2d.Active?.GetPlayer(info) as Player;
            if (p == null)
            {
                Console.WriteLine($"  player {info.PlayerID}: not in the scene");
                continue;
            }
            Console.WriteLine($"  player {info.PlayerID}: defeated {p.EnemiesDefeated} finalhit {(p.FinalHitOnBoss ? 1 : 0)} air {F(p.TimeInAir)} sprint {F(p.TimeSprinting)} " +
                              $"dodge {F(p.TimeDodging)} thrown {p.EnemiesThrown} damage {p.TotalDamageTaken} pickups {p.TotalPickupsCollected} " +
                              $"idle {F(p.TotalTimeIdle)} broken {p.TotalDestroyedObjects} score {p.Score}");
        }
    }
}
