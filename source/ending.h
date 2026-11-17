// A cutscene the game plays on its own, in its CutsceneContext (the story intro, the stages' endings, the pizza
// party: still images and animations that slide into place under a letterbox, with music, sounds, subtitles in a
// dialog box and screen fades), from cutscene/<Name>.txt (tools/pack_cutscene.py). Drawn on the top screen, the
// game's screen centered on it.
#pragma once
#include <3ds/types.h>
#include <stdbool.h>

typedef struct Ending Ending;

// Loads it (CutscenePlayer.Reset: waiting, started at its first tick); NULL if it isn't there.
Ending* endingCreate(const char* name);
void endingDestroy(Ending* e);
// Loads every sheet of its pictures now (else each loads when first drawn); false if one didn't.
bool endingPreload(Ending* e);
// CutscenePlayer.Tick: the first starts it (Cutscene.Start: its first actions); then Cutscene.Tick, with its player's
// screen fade.
void endingTick(Ending* e, float dt);
// CutscenePlayer.IsDone: the tick after every action has run (StatePlaying's Cutscene.IsDone: StateFinished).
bool endingIsDone(const Ending* e);
void endingDraw(const Ending* e);
// The CutsceneContext's skip prompt (English, with its button's code)
const char* endingSkipPrompt(const Ending* e);

// HoldToSkipControl: holding START a second skips; any button held shows its prompt for 2 s.
typedef struct {
	float heldTimer, renderTimer;
} HoldToSkip;
void holdToSkipReset(HoldToSkip* h);
void holdToSkipTick(HoldToSkip* h, u32 held, float dt);
bool holdToSkipTriggered(const HoldToSkip* h);
void holdToSkipDraw(const HoldToSkip* h, const char* prompt);
// holdToSkipDraw with its right end and baseline at px, py (3DS screen) instead of the screen's bottom right
void holdToSkipDrawAt(const HoldToSkip* h, const char* prompt, float px, float py);
