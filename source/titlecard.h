// The stage's title card (GameContextManager's, shown while a stage loads): the episode's background and boss, the
// menu header and footer, the episode's number and name and its location (menu/TitleCard.mnu, menu/TitleCards.txt).
#pragma once
#include <stdbool.h>

#include "font.h"

typedef struct TitleCard TitleCard;

// The card for stage `stage` (1..16); NULL if it has none.
TitleCard* titleCardCreate(int stage, const GameFont* (*font)(const char* name));
// A survival dimension's (SwitchToContext to a SurvivalContext): its SurvivalDimension<name> picture and crystal,
// "Travelling to...", no episode number, "Dimension:" and the dimension's name (menu/SurvivalStrings.txt); NULL if
// the data hasn't it.
TitleCard* titleCardCreateSurvival(const char* dimension, const GameFont* (*font)(const char* name));
void titleCardDestroy(TitleCard* tc);
// The stage's title card voice line (StageData.TitleCardVO; "" if none).
const char* titleCardVO(const TitleCard* tc);
// GameMenu.Tick: its animations.
void titleCardTick(TitleCard* tc, float dt);
// The card on the top screen (the game's screen centered on it; the header and footer in its corners), under
// black at `fade` (0 clear, 1 black: ColorFadeFX).
void titleCardDraw(const TitleCard* tc, float fade);

// The port's own bottom screen (the game has none): the card's grey picture alone (its bottom layer: no boss, crystal,
// header or text), its middle at its own size, drawn once and kept by the screen (single buffered, as the text console
// set it up) until something else is drawn there: nothing more each frame. Call it with the card just made, the stage
// before it gone (its drawing needs a moment's room in the graphics memory). Without a card, or without the room, the
// bottom screen's just cleared. True if the picture's shown. The screen stays as it was (the loading line), the picture
// held back (a byte a pixel), until titleCardBottomFade brings it in.
bool titleCardShowOnBottom(const TitleCard* tc);
// The held picture faded in with the card: `shown` 0 black .. 1 itself (1: done, its copy freed; titleCardDestroy does
// that too). Only written when it changes.
void titleCardBottomFade(float shown);
// The picture faded out with the top screen's fade to black at a stage's end: `shown` 1 itself .. 0 black (0: done,
// black till the next titleCardShowOnBottom). Its first call reads the picture back off the screen; only written when it
// changes.
void titleCardBottomFadeOut(float shown);
// The picture's on the bottom screen (since the last titleCardShowOnBottom): the console's clears that would wipe it
// are left out then.
bool titleCardBottomShown(void);
