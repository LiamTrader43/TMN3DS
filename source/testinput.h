// The SURVIVAL_TEST build's scripted input (make SURVIVAL_TEST=1): each screen's loop names itself (testScreen), and
// a script presses buttons on it a number of frames after it started; in a survival run, a bot plays (testBotInput).
// The app runs the survival flow on its own (main menu, crystal collection, character select, the run, its results,
// Try Again), nothing sent to the emulator from outside. Without SURVIVAL_TEST: nothing.
#pragma once
#ifdef SURVIVAL_TEST
#include <3ds.h>
#include <stdbool.h>

void testScreen(const char* name);
u32  testKeysDown(void);
u32  testKeysHeld(void);
struct Scene;
struct Player;
// The bot's buttons this frame (held, down) and circle pad, for the survival run's player
void testBotInput(const struct Scene* s, const struct Player* p, u32* held, u32* down, float* sx, float* sy);
#define hidKeysDown() testKeysDown()
#define hidKeysHeld() testKeysHeld()
#else
#define testScreen(name) ((void)0)
#endif
