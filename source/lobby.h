// Local wireless co-op's lobby (the port's own screen: the game's co-op is local, every player at one PC): one 3DS
// hosts, the other joins; each player picks a character and palette, the host the stage and difficulty; then both play
// the same arcade game (gameRun's co-op), and come back here after it. A test screen for now, on the bottom screen.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

// False if the app is closing
bool lobbyRun(C3D_RenderTarget* top);
// The self-test build's (make COOP_SELFTEST=<frames>): a co-op game against the loopback (an in-memory 3DS whose
// player copies player 1 half a second late), player 1 playing a fixed pattern; demo/coop_selftest.cfg on the SD may
// give "<stage> <P1 folder> <P2 folder> <difficulty>"
void lobbySelfTest(C3D_RenderTarget* top);
