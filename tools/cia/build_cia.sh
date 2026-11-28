#!/bin/sh
# Builds the TMN3DS CIA (the Old 3DS needs it for the 80 MB memory mode; see tmn3ds.rsf) from the game's build output:
# TMN3DS.cia from TMN3DS.elf and TMN3DS.smdh (run make first). Run in devkitPro's msys2 shell:
#
#   /c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd /c/Users/aweso/Documents/GitHub/TMN3DS && sh tools/cia/build_cia.sh'
#
# Another build's output by its name (make BUILD=build_playtest TARGET=TMN3DS_Playtest PLAYTEST=1, then
# sh tools/cia/build_cia.sh TMN3DS_Playtest): its own title, installed beside the other.
#
# Its version (FBI shows it): VERSION, 1.0.0 unless set (VERSION=1.0.1 sh tools/cia/build_cia.sh).
#
# Its HOME Menu banner: tools/cia/banner.cgfx, the picture tools/cia/banner.png (256x128, from docs/banner.png) as
# tools/cia/make_banner_cgfx.py makes it (in RGB565: bannertool's own RGBA4 bands the dark shadows; run it again when
# the PNG changes), with tools/cia/banner.wav: a synthesized guitar chord (the game's own sounds can't go in a release).
set -e
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
cd "$(dirname "$0")/../.."
TARGET=${1:-TMN3DS}
VERSION=${VERSION:-1.0.0}
# (makerom's -ver: the title version, major << 10 | minor << 4 | micro)
ver=$(echo "$VERSION" | awk -F. '{ printf "%d", ($1 * 1024) + ($2 * 16) + $3 }')
TOOLS=$DEVKITPRO/tools/bin
# (the release build, TMN3DS_release from tools/release/make_release.py, is the same title as TMN3DS)
case $TARGET in
	TMN3DS|TMN3DS_release) id=0xF7303; code=TMN3; title=TMN3DS ;;
	*) id=0xF7304; code=TMNP; title=$TARGET ;;
esac
[ -f "$TARGET.elf" ] && [ -f "$TARGET.smdh" ] || { echo "no $TARGET.elf / $TARGET.smdh: run make first"; exit 1; }
$TOOLS/bannertool makebanner -ci tools/cia/banner.cgfx -a tools/cia/banner.wav -o "$TARGET.bnr" > /dev/null
$TOOLS/makerom -f cia -o "$TARGET.cia" -elf "$TARGET.elf" -rsf tools/cia/tmn3ds.rsf -icon "$TARGET.smdh" \
	-banner "$TARGET.bnr" -target t -exefslogo -ver $ver -DAPP_TITLE="$title" -DAPP_PRODUCT_CODE="CTR-H-$code" \
	-DAPP_UNIQUE_ID=$id
rm -f "$TARGET.bnr"
echo "built $TARGET.cia (version $VERSION)"
