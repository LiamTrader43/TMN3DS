#!/bin/sh
# Replays the recorded Level 1 runs where the game's bot uses ninja power specials (TMNTExtract scene with
# SCNSPECIAL=1, and SCNNP=1 for an always-full stack). Build first with run.sh. Each run is exact up to the
# frame noted (what stops it there isn't ported yet).
cd "$(dirname "$0")/../.."
run() {
    printf "%-14s (expect exact to %s) " "$1" "$2"
    tools/scene_test/scene_test.exe romfs romfs/stage/Stage/Stage_01/Level_01_complete.stg romfs/level/Stage_01.lvl Leo \
        "extracted/scene/$1.scn" "extracted/scene/$1.rng" | tail -1
}
run special_s1 "the end"
run special_s2 "the end"
SCNNP=1 run special_np4 "the end (the Bebop fight)"
SCNNP=1 run special_np5 "the end"
run taunt_s6 "the end (taunts too)"
run boss_s7 "the end (the Bebop fight, his defeat and outro)"
# Each character's specials, one kind per run (SCNSPECIALKIND=dodge|dive|ground, SCNNP=1): all exact to the end.
# (a recording kept xz-compressed, <name>.scn.xz: scene_test unpacks it, given the .scn's name)
for f in extracted/scene/dodge_*.scn* extracted/scene/dive_*.scn* extracted/scene/ground_*.scn*; do
    [ -f "$f" ] || continue
    b=$(basename "${f%.xz}" .scn)
    f="extracted/scene/$b.scn"
    c=${b#*_}
    printf "%-20s " "$b"
    SCNNP=1 tools/scene_test/scene_test.exe romfs romfs/stage/Stage/Stage_01/Level_01_complete.stg romfs/level/Stage_01.lvl "$c" \
        "$f" "extracted/scene/$b.rng" | tail -1
done
# Raphael's dodge special through the whole level, Bebop too (its roll bouncing off him: a boss takes its share of the
# hit each bounce; recorded with SCNSPECIALKIND=dodge SCNNP=1 SCNLIVES=99, seed 2): exact to the end.
printf "%-20s " "dodgeboss_Raphael"
SCNNP=1 SCNLIVES=99 SCNSEED=2 tools/scene_test/scene_test.exe romfs romfs/stage/Stage/Stage_01/Level_01_complete.stg \
    romfs/level/Stage_01.lvl Raphael extracted/scene/dodgeboss_Raphael.scn extracted/scene/dodgeboss_Raphael.rng | tail -1
# The same for Mondo (his skateboard idling in the Bebop cutscene, his jump off a dive kick's hit: seed 3), Splinter (his
# clone's TeleportOut replayed on hitting a wall: seed 1) and Karai (her chain's box setting off Trigger3Ds: seed 1).
for cs in Mondo:3 Splinter:1 Karai:1; do
    c=${cs%:*}
    printf "%-20s " "dodgeboss_$c"
    SCNNP=1 SCNLIVES=99 SCNSEED=${cs#*:} tools/scene_test/scene_test.exe romfs romfs/stage/Stage/Stage_01/Level_01_complete.stg \
        romfs/level/Stage_01.lvl "$c" "extracted/scene/dodgeboss_$c.scn" "extracted/scene/dodgeboss_$c.rng" | tail -1
done
# Donatello's and Usagi's specials (their vacuum: bosses aren't pulled in) through the whole level, Bebop too
# (SCNSPECIALKIND=ground SCNNP=1 SCNLIVES=99, seed 2): exact to the end.
for c in Donatello Usagi; do
    printf "%-20s " "groundboss_$c"
    SCNNP=1 SCNLIVES=99 SCNSEED=2 tools/scene_test/scene_test.exe romfs romfs/stage/Stage/Stage_01/Level_01_complete.stg \
        romfs/level/Stage_01.lvl "$c" "extracted/scene/groundboss_$c.scn" "extracted/scene/groundboss_$c.rng" | tail -1
done
# Leo's dive special through Stage 11 (a shield breaker landing by Triceraton Enforcers and Zorax: their shields take
# the blow first; TMNTExtract scene 11, SCNSPECIALKIND=dive SCNNP=1 SCNLIVES=99, seed 5): exact to the end.
printf "%-20s " "dive11_Leo"
SCNNP=1 SCNLIVES=99 SCNSEED=5 tools/scene_test/scene_test.exe romfs romfs/stage/Stage/Stage_11/$(ls romfs/stage/Stage/Stage_11 | sort | head -1) \
    romfs/level/Stage_11.lvl Leo extracted/scene/dive11_Leo.scn extracted/scene/dive11_Leo.rng | tail -1
# Mona's and Karai's own slams (SCNGRAB=up: the bot slams whatever it grabs), with Karai's chain heavy swings.
for c in Mona Karai; do
    printf "%-20s " "slam_$c"
    tools/scene_test/scene_test.exe romfs romfs/stage/Stage/Stage_01/Level_01_complete.stg romfs/level/Stage_01.lvl "$c" \
        "extracted/scene/slam_$c.scn" "extracted/scene/slam_$c.rng" | tail -1
done
