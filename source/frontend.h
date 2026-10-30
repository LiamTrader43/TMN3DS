// The game's front end before a stage: the title screen (MainMenu's TitleScreen state: the title art with its press
// any button prompt) and the character select (CharacterSelect: its intro, then the player's panel: the character
// up and down, its palette left and right, ready; the game starts on another accept). From menu/MainMenu.mnu,
// menu/CharacterSelect.mnu and menu/Frontend.txt (tools/pack_menu.py, tools/pack_frontend.py), sounds from
// sound/Menu.bnk. Drawn on the top screen.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

#include "ending.h"
#include "font.h"

typedef struct {
	char animProject[24]; // the character's anim/Players/<folder> (its characters.bin entry's)
	int  palette;         // the palette (texture row) picked
	int  difficulty;      // the difficulty picked: 0 easy, 1 normal, 2 hard
	bool exitGame;        // the main menu's Exit picked (frontendRun false): the app closes
	bool story;           // story mode (the main menu's Story): else arcade
	bool storyNew;        // a new story (its first stage after the story intro), else Continue (the world map)
} FrontendChoice;

// Runs the title screen, the main menu (Arcade: the difficulty select; Options; Exit; cancelling it goes back to the
// title) and then the character select (cancelling it goes back to the difficulty select) until the player picks a
// character; false if the app is closing or Exit was picked.
bool frontendRun(C3D_RenderTarget* top, FrontendChoice* out);

// The character select alone (story mode's game over's Select Hero): 1 picked (out's character and palette), 0
// cancelled, -1 the app is closing
int frontendSelectHero(C3D_RenderTarget* top, FrontendChoice* out);

// The story intro frontendRun loaded with the menus (all its pictures in memory, NULL if there wasn't room for them
// alongside the menus'): the caller plays and destroys it.
Ending* frontendTakeIntro(void);

// The game over (GameOverMenu, one player in arcade), the stage gone: Continue? with continues left (using one:
// *continuesLeft goes down), else Game Over. 1: continue (the stage again), 0: the game's over (to the title), -1: the
// app is closing. Loads the menus' sound bank (and frees the banks after).
int frontendGameOver(C3D_RenderTarget* top, int* continuesLeft);
// The game over in story mode (GameOverMenu's GameOver state with its list): 0 Retry, 1 Go to Map, 2 Select Hero,
// 3 Quit to Menu, -1 the app is closing. Loads the menus' sound bank (and frees the banks after).
int frontendStoryGameOver(C3D_RenderTarget* top);

// The options' settings (the volumes, the shaking) from sdmc:/3ds/TMN3DS/settings.cfg, applied (none: the audio's
// defaults kept); the pause menu's and the main menu's Options save them there.
void frontendLoadSettings(void);
// SettingsSaveGame.StaticShakingEnabled (Scene2d.DisableCameraShake its opposite)
bool frontendShakingEnabled(void);

// The pause menu (MainHUD's Paused, Options, MovesList and Popup states, one player; story mode's with its challenges
// and the power level), drawn over the paused game with the game's fonts (fontSource). Plus the port's Debug menu
// item. Its menus and their graphics (the move list's too) are loaded with the stage (pausePreload) and kept until
// pauseFree, so pausing loads nothing; without the preload, they're loaded as it opens and freed as it closes.
struct Challenges;
typedef struct {
	float time;       // GameInfo.TimeInStage (+ ArcadeSessionTime in arcade)
	int   difficulty; // 0 easy, 1 normal, 2 hard
	bool  story;      // story mode (its Return to Map item, the story's layout)
	// Story mode's: the stage's challenges (ChallengesOverview), its secrets found (the save's cameos and
	// collectibles for it) of its total (StageData's), the player's character (CharacterInfo.InternalName), palette
	// and power level (PowerLevelBar)
	const struct Challenges* challenges;
	int         secretsFound, secretsTotal;
	const char* character;
	int         palette, powerLevel;
} PauseInfo;
enum { PAUSE_OPEN, PAUSE_RESUME, PAUSE_QUIT, PAUSE_DEBUG, PAUSE_MAP };
// (info: the mode's layout and the story's power level icon, loaded with it)
bool pausePreload(const GameFont* (*fontSource)(const char* name), const PauseInfo* info);
// The preload's sheets that didn't fit then, tried again (how many loaded)
int  pauseRetrySheets(void);
// Everything the pause menu holds freed (the stage's end)
void pauseFree(void);
// As it opens (from the start each time, as it would be loaded then)
bool pauseOpen(const GameFont* (*fontSource)(const char* name), const PauseInfo* info);
// A frame's input: PAUSE_OPEN (still open), PAUSE_RESUME (unpaused), PAUSE_QUIT (the return to the main menu
// confirmed) or PAUSE_DEBUG (the debug menu picked; the menu stays open). It doesn't close itself.
int  pauseUpdate(u32 down, const PauseInfo* info);
// Over the game's frame, before C3D_FrameEnd
void pauseDraw(void);
// Open in MainHUD's Paused state (not the options, the move list or the popup)
bool pauseInPausedState(void);
// Closed (preloaded: put away, still loaded)
void pauseClose(void);

// The world map's HUD (WorldMap's menu): the player's panel (its character in its palette, its power level from the
// save), the episode header and the level or side mission overview over the waypoint the vehicle's at, the camera
// pan button, the accept button over the vehicle, the side mission reveal and the leave popup. Loads the menus' data
// (mapHudClose frees it).
typedef struct {
	bool  header, overview;  // the episode header, the level overview
	bool  sideOverview;      // the side mission overview
	bool  buttons;           // ButtonsGroup (Pan Camera)
	bool  accept;            // AcceptGroup at (acceptX, acceptY) on the 3DS screen
	float acceptX, acceptY;
	bool  reveal;            // SideMissionReveal
	bool  revealPrompt;      // with its accept prompt (ButtonDisplay's Accept)
} MapHudView;
bool mapHudOpen(const char* animProject, int palette);
// The level overview's stage (1-16) and its values; bestTime NULL: none (hidden)
void mapHudLevel(int stage, const char* challenges, const char* collectibles, const char* bestTime);
// WorldMap.UpdateSideMissionOverview: the header's "Special Request", the side mission's (its NPCName's) title and
// overview
void mapHudSideMission(const char* npc);
// The side mission reveal's side mission: unlocked (the reveal's own title, its reveal description) or ready (its
// title, its ready description); its picture (a cameo's set, romfs path: its Idle from the start)
void mapHudReveal(const char* npc, bool ready, const char* imageSet);
void mapHudTick(float dt);
void mapHudDraw(const MapHudView* v);
// The leave popup ("Do you want to leave the World Map?", OkBack) shown or not
void mapHudPopup(bool open);
void mapHudClose(void);

// SideMissionMenu (Menu/Project/SideMission) over the world map, for the map's character (mapHudOpen's): the side
// mission's NPC asking for its collectibles, those found counted up, and once they're all there its reward (points to
// the character's score, the side mission completed: saved). Loads its data (sideMenuClose frees it).
typedef struct {
	const char* npc;           // WorldMapSideMissionWaypoint.NPCName
	const char* collectible;   // CollectibleName (CollectiblesTypeNeeded)
	int         found, needed; // its collectibles found (GetNumberOfPickupType), all of them (CollectibleList's)
	int         reward;        // RewardPoints
	bool        completed;     // IsSideMissionCompleted
	uint8_t     id[16];        // the side mission's
} SideMissionInfo;
// SetSideMissionInfo (the menu loaded); false if it couldn't load
bool sideMenuOpen(const SideMissionInfo* info);
// Its tick with the buttons pressed (A accept, B cancel); true once it's hidden (closed by the player)
bool sideMenuTick(float dt, u32 down);
void sideMenuDraw(void);
void sideMenuClose(void);
