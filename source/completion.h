// The level complete screen (Paris.Game.Menu.CompletionHUD): the screen dims, flashes, shows the "Episode Clear!"
// title, then tallies the stage's time, hits, longest hit streak and KOs, then the reward: alone, the reward text and a
// shake; with more players, the longest streak's players and each one's KOs (portraits, a star for the most), then the
// award's winner, its banner, a shake and its text. A starts it disappearing. Its controls come from the game's menu
// (romfs menu/CompletionHUD.mnu).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "animdata.h"
#include "font.h"
#include "menu.h"

#define COMPLETION_PLAYERS 6 // (EngineSettings.MaxPlayers: the menu's KO portraits, TotalKO0 to TotalKO5)
#define COMPLETION_STREAK_WINNERS 4 // (LongestStreakWinner1 to 4)
#define COMPLETION_AWARD_NONE 11 // (AwardType.Count)

// Game.LevelCompletedExtraInfo, and what the screen shows of each player (CharacterManager's, PlayerManager's).
typedef struct {
	float   timeInStage;
	int     totalHitCount, longestHitStreak;
	int     award, awardWinner;                     // AwardType (COMPLETION_AWARD_NONE: none), its winner's PlayerID (-1)
	uint8_t longestHitStreakWinners;                // a bit per PlayerID
	int     totalKOs[COMPLETION_PLAYERS];           // per PlayerID (-1: not in the scene)
	// PlayerManager's players (1: the solo screen), each PlayerID's character (CharacterInfo.InternalName, "": none),
	// palette (GamePlayerInfo.SelectedPalette), MenuColor and MenuStarAColor
	int     players;
	char    character[COMPLETION_PLAYERS][32];
	int     palette[COMPLETION_PLAYERS];
	uint8_t menuColor[COMPLETION_PLAYERS][4], menuStarAColor[COMPLETION_PLAYERS][4];
} LevelCompleteInfo;

// Where the screen gets its animation sets (the portraits, the KO star, the award's banner) and its strings
typedef struct {
	const AnimSet* (*dataSet)(const char* path);                  // an animation set's data (NULL if none)
	const AnimSet* (*sheetSet)(const AnimSet* data, int palette); // ...drawable with that palette row
	void (*preload)(const AnimSet* data, int palette);            // ...every sheet of it loaded now
	const char* (*string)(const char* id);                        // a LocID's text
	const GameFont* (*font)(const char* name);                    // a font (Renderer.MeasureString's)
} CompletionEnv;

typedef struct {
	Menu          menu;
	CompletionEnv env;
	int           darkBG, flashBox, title, time, timeValue, totalHits, totalHitsValue, longestStreak,
	              longestStreakValue, totalKOs, soloKOsValue, soloRewardText; // control indices (-1: missing)
	int           streakWinner[COMPLETION_STREAK_WINNERS], koPortrait[COMPLETION_PLAYERS], koValue[COMPLETION_PLAYERS],
	              koWinnerStar, multiplayerReward, winnerName, wonTheText, rewardBanner, rewardWinnerTitle,
	              rewardWinnerText;
	bool          ok;

	int               state;
	float             stateTimer;
	LevelCompleteInfo info;
	bool              hasInfo;
	int               stageIndex;  // the title's {0}
	// What the controls show now
	bool     visible[64];
	float    pos[64][2];            // Position2D (the streak winners', the KO star's, "won the"'s move)
	int      darkAlpha;
	uint32_t titleColor, titleInner, titleOuter; // (u32 RGBA as C2D_Color32)
	char     timeText[32];
	float    hitsShown, streakShown, kosShown, soloRewardScale; // the values the tally shows now
	// An animated control's set (AnimationPath; NULL: none), its palette row and tint (AnimColor)
	const AnimSet* set[64];
	int            palette[64];
	uint32_t       animColor[64];
	// The multiplayer parts: the streak winners shown so far, the KO values' players (by portrait) and what each shows,
	// the winner's name, the award's title (its scale) and text
	int      streakPlayerIndex, streakPlayerCount;
	int      koPlayerIDs[COMPLETION_PLAYERS], koPlayerCount;
	float    koShown[COMPLETION_PLAYERS];
	uint32_t koColor[COMPLETION_PLAYERS];
	char     winnerNameText[64], rewardTitle[96], rewardText[96];
	uint32_t winnerNameColor;
	float    rewardTitleScale, rewardTextScale; // (_rewardTextScale: the title's scale lerps from it)
	const AnimSet* portraitSet[COMPLETION_PLAYERS]; // each PlayerID's portrait set (completionCoopStart's)
	const AnimSet* levelCompleteSet;                // the star's and the banner's
} CompletionHUD;

bool completionLoad(CompletionHUD* h, const CompletionEnv* env);
void completionFree(CompletionHUD* h);
// A co-op stage's start: each player's portrait (character, palette) and the star's and banner's set loaded now, as
// the game's menu has them from its load (they'd load as the screen shows otherwise).
void completionCoopStart(CompletionHUD* h, const LevelCompleteInfo* players);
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
