// Modes reachable from the main menu. Each returns when START is pressed.
#pragma once
#include <citro2d.h>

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
} GameStory;

// The game: from the story intro and the first stage, as the character with that animation folder (NULL: the
// first) in that palette (its texture row), on that difficulty (0 easy, 1 normal, 2 hard). True: the game's over
// (a game over, or the credits) and the title screen's next. With `story`, that story mode stage instead (the
// hero's progress from the save, and back to it), story->ended saying how it ended.
bool gameRun(C3D_RenderTarget* top, const char* animProject, int palette, int difficulty, GameStory* story);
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
bool gameSurvival(C3D_RenderTarget* top, const char* animProject, int palette, GameSurvival* run);
