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
