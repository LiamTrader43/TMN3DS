#!/bin/sh
# Builds and runs the lockstep test (source/netplay.c: two consoles over a fake, lossy link).
set -e
cd "$(dirname "$0")/../.."
gcc -O2 -std=c11 -Wall -Wextra -Isource tools/net_test/net_test.c source/netplay.c -o tools/net_test/net_test.exe
tools/net_test/net_test.exe
