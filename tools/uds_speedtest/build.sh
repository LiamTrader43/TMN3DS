#!/bin/sh
# Builds the local wireless speed test (main.c) as tools/uds_speedtest/out/TMN3DS_speedtest.cia, its own title
# (installed beside the game, with the game's settings: tools/cia/tmn3ds.rsf), and a .3dsx of it. Run in devkitPro's
# msys2 shell:
#
#   /c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd /c/path/to/TMN3DS && sh tools/uds_speedtest/build.sh'
set -e
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
cd "$(dirname "$0")"
mkdir -p out
BIN=$DEVKITPRO/devkitARM/bin
TOOLS=$DEVKITPRO/tools/bin
ARCH="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft"
$BIN/arm-none-eabi-gcc $ARCH -O2 -Wall -D__3DS__ -I$DEVKITPRO/libctru/include main.c \
	-specs=3dsx.specs -L$DEVKITPRO/libctru/lib -lctru -lm -o out/speedtest.elf
$TOOLS/smdhtool --create "TMN3DS speed test" "Local wireless speed test" "TMN3DS" \
	$DEVKITPRO/libctru/default_icon.png out/speedtest.smdh
$TOOLS/3dsxtool out/speedtest.elf out/TMN3DS_speedtest.3dsx --smdh=out/speedtest.smdh
$TOOLS/makerom -f cia -o out/TMN3DS_speedtest.cia -elf out/speedtest.elf -rsf ../cia/tmn3ds.rsf \
	-icon out/speedtest.smdh -target t -exefslogo -DAPP_TITLE="TMNspeed" -DAPP_PRODUCT_CODE="CTR-H-TMNS" \
	-DAPP_UNIQUE_ID=0xF7305
echo "built out/TMN3DS_speedtest.cia and out/TMN3DS_speedtest.3dsx"
