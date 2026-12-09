// The level complete screen (Paris.Game.Menu.CompletionHUD, one player): the screen dims, flashes, shows the
// "Episode Clear!" title, then tallies the stage's time, hits, longest hit streak and KOs, then the reward text and
// a shake; A starts it disappearing. Its controls come from the game's menu (romfs menu/CompletionHUD.mnu).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "font.h"

// Game.LevelCompletedExtraInfo, for one player.
typedef struct {
	float timeInStage;
	int   totalHitCount, longestHitStreak, totalKOs;
} LevelCompleteInfo;

typedef struct MenuControl MenuControl;

typedef struct {
	void*              blob;
	const MenuControl* controls;
	int                count;
	int                darkBG, flashBox, title, time, timeValue, totalHits, totalHitsValue, longestStreak,
	                   longestStreakValue, totalKOs, soloKOsValue, soloRewardText; // control indices (-1: missing)
	bool               ok;

	int               state;
	float             stateTimer;
	LevelCompleteInfo info;
	bool              hasInfo;
	int               stageIndex;  // the title's {0}
	// What the controls show now
	bool     visible[64];
	int      darkAlpha;
	uint32_t titleColor, titleInner, titleOuter; // (u32 RGBA as C2D_Color32)
	char     timeText[32];
	float    hitsShown, streakShown, kosShown, soloRewardScale; // the values the tally shows now
} CompletionHUD;

bool completionLoad(CompletionHUD* h);
void completionFree(CompletionHUD* h);
// CompletionHUD.Reset: everything hidden, inactive.
void completionReset(CompletionHUD* h);
// MainHUD's level complete message: the tally the screen will show.
void completionSetInfo(CompletionHUD* h, const LevelCompleteInfo* info, int stageIndex);
// CompletionHUD.Show (from MainHUD.StateCompletionHUD).
void completionShow(CompletionHUD* h);
// CompletionHUD.Confirm: the player accepts, the tally done or not (nothing before the screen starts to darken).
void completionConfirm(CompletionHUD* h);
// CompletionHUD.Tick. shake: the camera's shake for the screen shake (x, y, duration), may be NULL.
void completionTick(CompletionHUD* h, float dt, void (*shake)(void* ctx, float x, float y, float duration), void* ctx);
bool completionOnScreen(const CompletionHUD* h);
bool completionIsDisappearing(const CompletionHUD* h);
// Waiting for A (ActiveIdle).
bool completionIsIdle(const CompletionHUD* h);
// CompletionHUD.Render: the game screen's (0, 0) is drawn at (originX, originY).
void completionDraw(const CompletionHUD* h, float originX, float originY, const GameFont* (*font)(const char* name));
