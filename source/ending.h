// A cutscene the game plays on its own, in its CutsceneContext (the stages' endings: still images that slide into
// place under a letterbox, with music, a voice line and screen fades), from cutscene/<Name>.txt
// (tools/pack_cutscene.py). Drawn on the top screen, the game's screen centered on it.
#pragma once
#include <stdbool.h>

typedef struct Ending Ending;

// Loads it and starts it (Cutscene.Start); NULL if it isn't there.
Ending* endingCreate(const char* name);
void endingDestroy(Ending* e);
// Cutscene.Tick, with its player's screen fade.
void endingTick(Ending* e, float dt);
// Cutscene.IsDone: every action has run.
bool endingIsDone(const Ending* e);
void endingDraw(const Ending* e);
