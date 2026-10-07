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
for f in extracted/scene/dodge_*.scn extracted/scene/dive_*.scn extracted/scene/ground_*.scn; do
    [ -f "$f" ] || continue
    b=$(basename "$f" .scn)
    c=${b#*_}
    printf "%-20s " "$b"
    SCNNP=1 tools/scene_test/scene_test.exe romfs romfs/stage/Stage/Stage_01/Level_01_complete.stg romfs/level/Stage_01.lvl "$c" \
        "$f" "extracted/scene/$b.rng" | tail -1
done
# Mona's and Karai's own slams (SCNGRAB=up: the bot slams whatever it grabs), with Karai's chain heavy swings.
for c in Mona Karai; do
    printf "%-20s " "slam_$c"
    tools/scene_test/scene_test.exe romfs romfs/stage/Stage/Stage_01/Level_01_complete.stg romfs/level/Stage_01.lvl "$c" \
        "extracted/scene/slam_$c.scn" "extracted/scene/slam_$c.rng" | tail -1
done
