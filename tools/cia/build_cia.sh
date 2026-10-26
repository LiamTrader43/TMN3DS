#!/bin/sh
# Builds the TMN3DS CIA (the Old 3DS needs it for the 80 MB memory mode; see tmn3ds.rsf) from the game's build output:
# TMN3DS.cia from TMN3DS.elf and TMN3DS.smdh (run make first). Run in devkitPro's msys2 shell:
#
#   /c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd /c/Users/aweso/Documents/GitHub/TMN3DS && sh tools/cia/build_cia.sh'
#
# Another build's output by its name (make BUILD=build_playtest TARGET=TMN3DS_Playtest PLAYTEST=1, then
# sh tools/cia/build_cia.sh TMN3DS_Playtest): its own title, installed beside the other.
set -e
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
cd "$(dirname "$0")/../.."
TARGET=${1:-TMN3DS}
TOOLS=$DEVKITPRO/tools/bin
case $TARGET in
	TMN3DS) id=0xF7303; code=TMN3 ;;
	*) id=0xF7304; code=TMNP ;;
esac
[ -f "$TARGET.elf" ] && [ -f "$TARGET.smdh" ] || { echo "no $TARGET.elf / $TARGET.smdh: run make first"; exit 1; }
$TOOLS/makerom -f cia -o "$TARGET.cia" -elf "$TARGET.elf" -rsf tools/cia/tmn3ds.rsf -icon "$TARGET.smdh" -target t \
	-exefslogo -DAPP_TITLE="$TARGET" -DAPP_PRODUCT_CODE="CTR-H-$code" -DAPP_UNIQUE_ID=$id
echo "built $TARGET.cia"
