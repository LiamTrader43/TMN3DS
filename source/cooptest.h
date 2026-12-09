#pragma once
#include <citro2d.h>

// The self-test build's (make COOP_SELFTEST=<frames>): a co-op game against the loopback (an in-memory 3DS whose
// player copies player 1 half a second late), player 1 playing a fixed pattern; demo/coop_selftest.cfg on the SD may
// give "<stage> <P1 folder> <P2 folder> <difficulty>"
void coopSelfTest(C3D_RenderTarget* top);
