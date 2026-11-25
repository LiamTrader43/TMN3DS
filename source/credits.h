// The CreditsMenu (after the last stage's endings): the credits list rising over the night sky (its stars and the
// turtle blimp crossing it) to the music's length, faster while A is held; it stops on its last line, and two seconds
// later it's over. From menu/Credits.txt (tools/pack_credits.py). Drawn on the top screen, the game's screen centered
// on it.
#pragma once
#include <stdbool.h>

typedef struct Credits Credits;

// Loads it and starts it (CreditsMenu.Init and Reset: its music too); NULL if it isn't there.
Credits* creditsCreate(void);
void creditsDestroy(Credits* c);
// CreditsMenu.Tick (fast: the accept button held)
void creditsTick(Credits* c, float dt, bool fast);
// Its switch to the next context is due
bool creditsIsDone(const Credits* c);
void creditsDraw(const Credits* c);
// The night sky alone (its stars and the blimp, as they are now: no credits), the game's screen's top left at (ox, oy)
void creditsDrawSky(const Credits* c, float ox, float oy);
