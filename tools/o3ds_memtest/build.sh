#!/bin/sh
# Builds the Old 3DS memory test as three CIAs (64MB, 80MB and 96MB memory modes), each its own title so all three
# install side by side: tools/o3ds_memtest/out/TMN3DS_memtest_<mode>.cia. Run in devkitPro's msys2 shell:
#
#   /c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd /c/Users/aweso/Documents/GitHub/TMN3DS && sh tools/o3ds_memtest/build.sh'
set -e
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
cd "$(dirname "$0")"
mkdir -p out
BIN=$DEVKITPRO/devkitARM/bin
TOOLS=$DEVKITPRO/tools/bin
ARCH="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft"
for mode in 64MB 80MB 96MB; do
	case $mode in
		64MB) id=0xF7364 ;;
		80MB) id=0xF7380 ;;
		96MB) id=0xF7396 ;;
	esac
	$BIN/arm-none-eabi-gcc $ARCH -O2 -Wall -D__3DS__ -DMODE_NAME="\"$mode\"" -I$DEVKITPRO/libctru/include main.c \
		-specs=3dsx.specs -L$DEVKITPRO/libctru/lib -lctru -lm -o out/memtest_$mode.elf
	$TOOLS/smdhtool --create "TMN3DS memtest $mode" "Old 3DS memory mode test" "TMN3DS" \
		$DEVKITPRO/libctru/default_icon.png out/memtest_$mode.smdh
	$TOOLS/makerom -f cia -o out/TMN3DS_memtest_$mode.cia -elf out/memtest_$mode.elf -rsf memtest.rsf \
		-icon out/memtest_$mode.smdh -target t -exefslogo \
		-DAPP_TITLE="memtest$mode" -DAPP_PRODUCT_CODE="CTR-H-MT$(echo $mode | cut -c1-2)" \
		-DAPP_UNIQUE_ID=$id -DAPP_SYSTEM_MODE=$mode
	echo "built out/TMN3DS_memtest_$mode.cia"
done
