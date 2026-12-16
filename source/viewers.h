// Modes reachable from the main menu. Each returns when START is pressed.
#pragma once
#include <citro2d.h>
#include "netplay.h"
#include "player.h"

void animViewerRun(C3D_RenderTarget* top);
void stageViewerRun(C3D_RenderTarget* top);
// A story mode stage (GameMode.Story: from the world map, or a new story's first stage after its intro): which, and
// how it ended (STORY_END_*)
enum {
	STORY_END_COMPLETED,   // its endings over: GameInfo.OnEndStage's world map (or, the last stage, the credits over)
	STORY_END_MAP,         // the pause menu's Return to Map, or the game over's Go to Map
	STORY_END_RETRY,       // the game over's Retry: the stage again
	STORY_END_SELECT_HERO, // the game over's Select Hero: the character select
	STORY_END_MAIN_MENU,   // the pause menu's or the game over's return to the main menu
	STORY_END_QUIT,        // the app is closing
};
typedef struct {
	int  stage;   // its StageData index (Stage_NN)
	bool intro;   // the story intro first (CharacterSelect.StartLevel: a new story's first stage)
	int  secrets; // its cameos and collectibles (StageData.CameoPickups and SideMissionCollectibles: the pause's count)
	int  ended;  // out: STORY_END_*
	// out: the stage played alone, opened from its pause to a player who joined it: the co-op game it became (the story
	// goes on in step from its end)
	struct GameCoop* openedCoop;
} GameStory;

// Local wireless co-op (a party's game: every 3DS in it plays the same arcade game, each one of its players): the
// players' characters (animation folders) and palettes, which player is this 3DS's, the stage to start at, the
// difficulty and the camera shake option (the host's), the random generator's seed, the link the inputs go over; and
// how it ended
enum {
	COOP_END_TITLE,  // the game over or the credits (the title screen next)
	COOP_END_MENU,   // the pause menu's return to the main menu
	COOP_END_LEFT,   // the other 3DS left the game
	COOP_END_GAVE_UP, // this one did (START + SELECT while waiting for the other)
	COOP_END_LOST,   // the other 3DS stopped answering
	COOP_END_DESYNC, // the 3DSes' games went different ways
	COOP_END_QUIT,   // the app is closing
	COOP_END_SELECT_HERO, // (story) the party back to its character select (the map left, the game over's Select Hero)
	COOP_END_ALONE,  // (story) the other player left the map: this 3DS's story goes on alone
	COOP_END_CLOSED, // (survival) this 3DS's player joined, the run closed to joining before it picked its hero
};
typedef struct GameCoop {
	int      players, local;
	char     animProject[NET_MAX_PLAYERS][32];
	int      palette[NET_MAX_PLAYERS];
	PlayerControls controls[NET_MAX_PLAYERS]; // (each player's control options, its own 3DS's)
	int      stage;        // the arcade stage to start at (its StageData number)
	int      difficulty;
	bool     disableShake;
	bool     storyNew;     // (story) a new story: its intro and first stage first (CharacterSelect.StartLevel)
	int      skipToLevel;  // (survival) the host's dimension skip (SurvivalInfo.SkipToLevel; 0 none)
	bool     survivalIntro; // (survival) the host's: the survival story intro first
	uint32_t seed;         // (each stage's start: the generator seeded with it and the stage's load's number)
	NetLink  link;
	// (joining the host's game as it goes: its stage loaded, then its state taken in place of this 3DS's; the lockstep's
	// number from there)
	bool     joining;
	uint32_t joinSession;
	uint32_t mapVisits;    // (story mode: the world map's visits, its lockstep's numbers from them)
	// (the game as it goes: the player whose buttons run what the host's do, the menus and the cutscenes' skips (the
	// party's host's, or the one left once it's gone: PC's host migration); the players that have left the game, a bit
	// each; whether the game's begun, its lockstep's number set)
	int      host;
	uint32_t left;
	// (a player that's joined the game as it goes, its hero not picked yet (PlayerInfo.SelectedCharacter 255): a bit each.
	// It's in PlayerManager's players, not in the scene; its HUD panel picks the hero, CharacterSelectionPanel's game mode)
	uint32_t picking;
	uint8_t  selectedPalette[NET_MAX_PLAYERS]; // (each player's palette as picked, GamePlayerInfo.SelectedPalette: the
	                                           // same on every 3DS; palette[] is how this 3DS draws it, its own option)
	bool     started;
	int      ended;        // out: COOP_END_*
	int64_t  desyncFrame;  // out (COOP_END_DESYNC): the first frame whose fingerprints differed
	// (story mode: each player's save, PlayerInfo.Save; the other 3DS's player's the copy of it the party brought, kept
	// up to date alike on both 3DSes; this 3DS's own player's NULL: saveGet)
	struct SaveGame* saves[NET_MAX_PLAYERS];
} GameCoop;

#ifdef COOP_SELFTEST
// The self-test build's player 1, for each frame (a fixed pattern); player 2 copies it COOP_SELFTEST_LAG frames late
#define COOP_SELFTEST_LAG 30
NetInput coopSelftestInput(uint32_t frame);
#endif

// The game: from the story intro and the first stage, as the character with that animation folder (NULL: the
// first) in that palette (its texture row), on that difficulty (0 easy, 1 normal, 2 hard). True: the game's over
// (a game over, or the credits) and the title screen's next. With `story`, that story mode stage instead (the
// hero's progress from the save, and back to it), story->ended saying how it ended. With `coop`, a local wireless
// co-op game instead (its own characters, palettes, difficulty and first stage), coop->ended saying how it ended.
bool gameRun(C3D_RenderTarget* top, const char* animProject, int palette, int difficulty, GameStory* story,
             GameCoop* coop);
// Co-op outside a stage (story mode's world map): its lockstep's session started (the same number on every 3DS, none a
// stage load's), then each frame's inputs (this 3DS's read and sent): 1 once every player's are in, 0 waiting, -1 the
// game's over (coop->ended says why; START + SELECT while waiting gives up); the screen's fingerprint every
// NET_PRINT_EVERY frames; this 3DS leaving said to the others
void gameCoopBegin(GameCoop* coop, uint32_t session);
int  gameCoopStep(GameCoop* coop, NetInput out[NET_MAX_PLAYERS]);
uint32_t gameCoopLeft(const GameCoop* coop); // (the players that have left the game, a bit each)
void gameCoopPrint(uint32_t frame, uint32_t print);
void gameCoopLeave(void);
// The How To Play (GameSettings.GameContextHowToPlay: its scene with its HowToPlay HUD) on that difficulty, story
// mode's (every sequence) or the arcade's, until its sequences are over or it's skipped (START held a second), then a
// second's black with the music fading out (Exit's switch to the character select). False if the app is closing.
bool gameHowToPlay(C3D_RenderTarget* top, int difficulty, bool story);
// Survival mode (GameMode.Survival: SurvivalContext): a run as the character with that animation folder in that palette
// (CharacterSelect.StartSurvival: the survival story intro the first time this session), its dimensions one after the
// other until the run's over: then its ending, if it has one, and its results (SurvivalResultsMenu). False if the app is
// closing; run->ended says where to go next.
enum {
	SURVIVAL_END_MAIN_MENU, // the results' Abandon (the leaderboard's place: the main menu)
	SURVIVAL_END_TRY_AGAIN, // the results' Try Again: the character select (survival's)
	SURVIVAL_END_QUIT,      // the app is closing
	SURVIVAL_END_TITLE,     // the pause menu's Quit Run (ConfirmedReturnToMainMenu: the main menu's context, its title)
};
typedef struct {
	int skipToLevel; // SurvivalInfo.SkipToLevel (DimensionSkipMenu's level; 0 none)
	int ended;       // out: SURVIVAL_END_*
} GameSurvival;
// With `coop`: a local wireless co-op run instead (its heroes, palettes, seed; its first level the host's skip), in step;
// coop->ended says how it ended (COOP_END_SELECT_HERO: the results' Try Again, the party's character select again)
bool gameSurvival(C3D_RenderTarget* top, const char* animProject, int palette, GameSurvival* run, GameCoop* coop);
// GameInfo.HasSeenSurvivalIntro (this session's)
bool gameSurvivalSeenIntro(void);
