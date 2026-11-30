#!/bin/sh
# Builds the PC camera test and checks source/camera.c against every recorded game camera trace.
# Traces come from: TMNTExtract <gameDir> camera extracted/camera
# Stages come from: tools/pack_stages.py ... romfs
set -e
cd "$(dirname "$0")/../.."
gcc -O2 -std=c11 -Wall -Wextra -ffp-contract=off -Isource -Iinclude \
    tools/camera_test/camera_test.c source/camera.c source/physics.c -lm -o tools/camera_test/camera_test.exe
status=0
for cam in $(find extracted/camera -name "*.cam" | sort); do
    rel=${cam#extracted/camera/2d/Level/Scene2d/}
    stg=romfs/stage/${rel%.cam}.stg
    printf "%-40s " "$(basename "$stg")"
    tools/camera_test/camera_test.exe "$stg" "$cam" | tail -1 || status=1
done
exit $status
