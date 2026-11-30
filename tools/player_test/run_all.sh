#!/bin/sh
# Builds the PC player test and checks source/player.c against every recorded game player trace.
# Traces come from: TMNTExtract <gameDir> player extracted/player (movement), PLYMODE=attack ... extracted/attack
# (attacks), and PLYMODE=attack PLYSCRIPT=... extracted/scripted/<name> (fixed timings, see extracted/scripts.txt)
# Data comes from: tools/pack_stages.py, tools/pack_anims.py and tools/pack_characters.py ... romfs
set -e
cd "$(dirname "$0")/../.."
gcc -O2 -std=c11 -Wall -Wextra -Wno-unused-parameter -ffp-contract=off -Isource -Iinclude \
    tools/player_test/player_test.c source/player.c source/physics.c source/camera.c source/animdata.c \
    source/character.c source/combat.c source/combatring.c source/scene.c source/random.c source/enemy.c source/projectile.c source/breakable.c \
    source/camblock.c source/spawner.c source/tintedflash.c source/trigger.c source/fx.c source/particles.c source/cutscene.c source/pickup.c source/spawncoord.c source/hazard.c source/autoscroll.c source/vehicle.c source/statichazard.c source/roomexit.c source/stageroom.c source/minigame.c source/exotic.c source/challenge.c source/howtoplay.c source/achievements.c source/survival.c source/lz11.c \
    -lm -o tools/player_test/player_test.exe
status=0
for ply in $(find extracted/player extracted/attack extracted/scripted -name "*.ply" | sort); do
    name=$(basename "$(dirname "$ply")")/$(basename "$ply" .ply)
    base=$(basename "$ply" .ply)
    character=${base%_Stage_*}
    stage=Stage_${base##*_Stage_}
    stg=romfs/stage/Stage/$stage/Level_${stage#Stage_}_complete.stg
    printf "%-36s " "$name"
    out=$(tools/player_test/player_test.exe "$stg" romfs/characters.bin "$character" romfs "$ply") || status=1
    echo "$out" | tail -1
done
exit $status
