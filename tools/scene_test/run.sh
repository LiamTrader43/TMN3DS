#!/bin/sh
# Builds the PC scene test and replays the recorded Level 1 game run (TMNTExtract scene ... with SCNRNG).
# SCN_OUT=<exe> SCN_CFLAGS=<more flags> SCN_BUILD_ONLY=1: another build of it, not run (tools/snapshot/run_snaptest.sh).
set -e
cd "$(dirname "$0")/../.."
gcc -O2 -std=c11 -Wall -Wextra -Wno-unused-parameter -ffp-contract=off -Isource -Iinclude \
    tools/scene_test/scene_test.c source/player.c source/physics.c source/camera.c source/animdata.c \
    source/character.c source/combat.c source/combatring.c source/scene.c source/random.c source/enemy.c source/projectile.c source/breakable.c \
    source/camblock.c source/spawner.c source/tintedflash.c source/trigger.c source/fx.c source/particles.c source/cutscene.c source/pickup.c source/spawncoord.c source/hazard.c source/autoscroll.c source/vehicle.c source/statichazard.c source/roomexit.c source/stageroom.c source/minigame.c source/exotic.c source/challenge.c source/howtoplay.c source/achievements.c source/survival.c source/lz11.c source/snapshot.c $SCN_CFLAGS -lm -o "${SCN_OUT:-tools/scene_test/scene_test.exe}"
[ -n "$SCN_BUILD_ONLY" ] && exit 0
tools/scene_test/scene_test.exe romfs romfs/stage/Stage/Stage_01/Level_01_complete.stg romfs/level/Stage_01.lvl Leo \
    extracted/scene/Stage_01_s1.scn extracted/scene/Stage_01_s1.rng "$@"
