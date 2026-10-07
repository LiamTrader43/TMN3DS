#!/bin/sh
# Builds the PC physics test and checks source/physics.c against every recorded game trace.
# Traces come from: TMNTExtract <gameDir> physics extracted/physics
# Stages come from: tools/pack_stages.py ... romfs
set -e
cd "$(dirname "$0")/../.."
gcc -O2 -std=c11 -Wall -Wextra -ffp-contract=off -Isource -Iinclude \
    tools/physics_test/physics_test.c source/physics.c -o tools/physics_test/physics_test.exe
status=0
for phy in $(find extracted/physics -name "*.phy" | sort); do
    rel=${phy#extracted/physics/2d/Level/Scene2d/}
    stg=romfs/stage/${rel%.phy}.stg
    printf "%-40s " "$(basename "$stg")"
    tools/physics_test/physics_test.exe "$stg" "$phy" | tail -1 || status=1
done
exit $status
