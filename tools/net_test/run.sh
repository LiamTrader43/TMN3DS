#!/bin/sh
# Builds and runs the lockstep test (source/netplay.c: two consoles over a fake, lossy link) and the transfer test
# (source/netxfer.c: a joining player's copy of the game, over the same kind of link).
set -e
cd "$(dirname "$0")/../.."
gcc -O2 -std=c11 -Wall -Wextra -Isource tools/net_test/net_test.c source/netplay.c -o tools/net_test/net_test.exe
tools/net_test/net_test.exe
gcc -O2 -std=c11 -Wall -Wextra -Isource tools/net_test/xfer_test.c source/netxfer.c -o tools/net_test/xfer_test.exe
tools/net_test/xfer_test.exe
