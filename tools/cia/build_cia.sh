#!/bin/sh
# Builds the TMN3DS CIA (the Old 3DS needs it for the 80 MB memory mode; see tmn3ds.rsf) from the game's build output:
# TMN3DS.cia from TMN3DS.elf and TMN3DS.smdh (run make first). Run in devkitPro's msys2 shell:
#
#   /c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd /c/path/to/TMN3DS && sh tools/cia/build_cia.sh'
#
# Another build's output by its name (make BUILD=build_playtest TARGET=TMN3DS_Playtest PLAYTEST=1, then
# sh tools/cia/build_cia.sh TMN3DS_Playtest): its own title, installed beside the other.
#
# Its version (FBI shows it): VERSION, 1.0.2 unless set (VERSION=1.0.3 sh tools/cia/build_cia.sh).
#
# Its HOME Menu banner: BANNER, tools/cia/banner3d.cgfx unless set: a 3D model of docs/banner.png's letters and
# weapons (made with pycgfx), an Extended Banner: the HOME Menu turns its "world" node itself (faster when the
# microphone hears something), so the CIA's SMDH gets the Extended Banner flag. BANNER=tools/cia/banner.cgfx: the flat
# picture, tools/cia/banner.png (256x128) as tools/cia/make_banner_cgfx.py makes it (in RGB565: bannertool's own RGBA4
# bands the dark shadows; run it again when the PNG changes). Either with tools/cia/banner.wav: a synthesized guitar
# chord (the game's own sounds can't go in a release).
set -e
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
cd "$(dirname "$0")/../.."
TARGET=${1:-TMN3DS}
VERSION=${VERSION:-1.0.2}
BANNER=${BANNER:-tools/cia/banner3d.cgfx}
# (makerom's -ver: the title version, major << 10 | minor << 4 | micro)
ver=$(echo "$VERSION" | awk -F. '{ printf "%d", ($1 * 1024) + ($2 * 16) + $3 }')
TOOLS=$DEVKITPRO/tools/bin
# (the release build, TMN3DS_release from tools/release/make_release.py, is the same title as TMN3DS)
case $TARGET in
	TMN3DS|TMN3DS_release) id=0xF7303; code=TMN3; title=TMN3DS ;;
	*) id=0xF7304; code=TMNP; title=$TARGET ;;
esac
[ -f "$TARGET.elf" ] && [ -f "$TARGET.smdh" ] || { echo "no $TARGET.elf / $TARGET.smdh: run make first"; exit 1; }
$TOOLS/bannertool makebanner -ci "$BANNER" -a tools/cia/banner.wav -o "$TARGET.bnr" > /dev/null
# (the 3D banner: the SMDH's Extended Banner flag, 0x20 in its flags at 0x2028, set in the CIA's copy)
icon="$TARGET.smdh"
case $BANNER in
	*banner3d*)
		icon="$TARGET.cia.smdh"
		cp "$TARGET.smdh" "$icon"
		b=$(od -An -tu1 -j $((0x2028)) -N1 "$icon" | tr -d ' ')
		printf "$(printf '\\%03o' $((b | 0x20)))" | dd of="$icon" bs=1 seek=$((0x2028)) conv=notrunc 2> /dev/null ;;
esac
$TOOLS/makerom -f cia -o "$TARGET.cia" -elf "$TARGET.elf" -rsf tools/cia/tmn3ds.rsf -icon "$icon" \
	-banner "$TARGET.bnr" -target t -exefslogo -ver $ver -DAPP_TITLE="$title" -DAPP_PRODUCT_CODE="CTR-H-$code" \
	-DAPP_UNIQUE_ID=$id
rm -f "$TARGET.bnr" "$TARGET.cia.smdh"
echo "built $TARGET.cia (version $VERSION)"
