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
	bool howToPlay;       // the How To Play next (the save hadn't had it shown in this mode), then the character select
	bool howToPlayToMenu; // ...the main menu's How To Play instead (story mode's): then the main menu
	bool characterSelect; // in: start at the character select (back from the How To Play), the mode and difficulty kept
	bool mainMenu;        // in: start at the main menu (back from its How To Play)
	bool survival;        // survival mode (the main menu's Survival, its Start Game)
	int  skipToLevel;     // ...the dimension skip's level (SurvivalInfo.SkipToLevel; 0 none)
	bool coop;            // a party's game (arcade's, over local wireless): party.h's gPartyCoop, the party still on
} FrontendChoice;

// Runs the title screen, the main menu (Story; Arcade: the difficulty select; How To Play; Options; Exit; cancelling it
// goes back to the title) and then the character select (cancelling it goes back to the difficulty select) until the
// player picks a character; false if the app is closing or Exit was picked. A difficulty picked for a new game the save
// hasn't shown this mode's How To Play for returns at once (out->howToPlay, the save's flag set): the caller plays it,
// then runs this again with out->characterSelect. The main menu's How To Play returns at once too
// (out->howToPlayToMenu): the caller plays it, then runs this again with out->mainMenu.
bool frontendRun(C3D_RenderTarget* top, FrontendChoice* out);

// The character select alone (story mode's game over's Select Hero): 1 picked (out's character and palette), 0
// cancelled, -1 the app is closing
int frontendSelectHero(C3D_RenderTarget* top, FrontendChoice* out);

// A context switch's last update (SwitchToContext's, faded out: the next context's load) finished once that context
// has loaded: its AudioManager.Tick, after the music the load asked for. The front end's contexts do it at their start;
// the game's contexts after a front end's switch call it.
void frontendFinishSwitch(void);
// The same the other way: a switch from the game's loop (a stage's) handed over in its last update, before that
// update's audio tick and frame (frontendGameSwitched); the next context, once it's loaded (its music asked for),
// finishes it (frontendFinishGameSwitch: the audio tick, a black frame).
void frontendGameSwitched(void);
void frontendFinishGameSwitch(C3D_RenderTarget* top);
// A game-side context's loop (a cutscene, the credits) drew its switch's last update itself, its audio tick left for
// after the next context's load (frontendFinishSwitch), as the front end's loops leave theirs
void frontendSwitchDrawn(void);
// For a context that draws its own first frames (a stage's title card): how the last switch's last update stands, the
// flag taken: 2 owed (its first frame is that update's), 1 drawn already (a front end's audio tick still to do:
// frontendFinishSwitch), 0 none (the app's start)
int frontendTakeSwitch(void);

// The story intro frontendRun loaded with the menus (all its pictures in memory, NULL if there wasn't room for them
// alongside the menus'): the caller plays and destroys it.
Ending* frontendTakeIntro(void);

// The game over (GameOverMenu in arcade), the stage gone: Continue? with continues left (using one: *continuesLeft goes
// down), else Game Over. 1: continue (the stage again), 0: the game's over (to the title), -1: the app is closing, -2 the
// co-op game's over (frontendSetCoopInput). Loads the menus' sound bank (and frees the banks after).
int frontendGameOver(C3D_RenderTarget* top, int* continuesLeft);
// The game over in story mode (GameOverMenu's GameOver state with its list): 0 Retry, 1 Go to Map, 2 Select Hero,
// 3 Quit to Menu, -1 the app is closing. Loads the menus' sound bank (and frees the banks after).
int frontendStoryGameOver(C3D_RenderTarget* top);
// A co-op game's game over menu (NULL: none): its buttons each frame from the lockstep (the host's, as every 3DS has
// them: GameOverMenu's IsHost), the frame waiting till they're in (0); the co-op game over (-1): the menu gives up, -2
void frontendSetCoopInput(int (*step)(u32* down));
// (a story begun: what goes back to the character select from here (the map's party, co-op's Select Hero) continues it,
// not a new one)
void frontendStoryStarted(void);
// The world map's multiplayer dash (story mode, one player on the map): Y's "Party Up" at the bottom left, the panel to
// make a party or join one. mapDashOpen loads it (false: no dash data); mapDashTick each frame after the map's (`active`:
// the map takes input), true once the party's two (this 3DS joined one, or one joined its party: the party's character
// select next); mapDashHasFocus: the map gets no input meanwhile (WorldMap.DisableInput); mapDashDraw over the map;
// mapDashClose before the map's menus go (stage: into a stage, another's party being joined given up; this 3DS's own
// party goes on). mapDashAlone: the co-op map gone on alone (the host's, the other player gone): the party open to
// another, the dash from there (open: loaded; true if it is).
bool mapDashOpen(int difficulty);
bool mapDashAlone(int difficulty, bool open);
bool mapDashTick(u32 down, bool active);
bool mapDashHasFocus(void);
void mapDashDraw(void);
void mapDashClose(bool stage);
// SurvivalResultsMenu (Menu/Project/SurvivalResults) after a survival run, the run gone: the hero's crystals counted up
// from what it had before the run to what it has now (its survival power level going up with them: their unlock
// banners), the run's score and time, then Try Again or Abandon. 0 Try Again, 1 Abandon, -1 the app is closing. Loads
// the menus' sound bank and music (and frees the banks after).
// (each player's: a party's two, P1 first)
typedef struct {
	char    character[24];   // CharacterInfo.InternalName
	char    animProject[24]; // its animation folder
	int     palette;
	int     score;
	uint8_t startingCrystals[6], crystals[6];
} SurvivalResultsPlayer;
typedef struct {
	char    character[24];   // CharacterInfo.InternalName (this 3DS's player's)
	char    animProject[24]; // its animation folder
	int     palette;
	int     score;           // the player's score
	float   time;            // GameInfo.SurvivalSessionTime
	int     level;           // SurvivalInfo.Level reached
	bool    success;         // SurvivalInfo.IsSuccess (Return Home: Congratulations, else Try Again)
	uint8_t startingCrystals[6], crystals[6]; // (CrystalTracker.StartingCrystals; HeroInfo.SurvivalCrystals now)
	int     players, local;  // (a party's run: its players, this 3DS's)
	SurvivalResultsPlayer player[2];
} SurvivalResults;
// (a party's results: the lockstep's step for them (frontendSetCoopInput's), the host's buttons with this bit for the
// guest's B, its Leave)
#define FRONTEND_GUEST_LEAVE (1u << 20)
int frontendSurvivalResults(C3D_RenderTarget* top, const SurvivalResults* r);

// After story mode's credits: CharacterManager.CheckNewUnlocks, and with a hero just unlocked (Casey, Stage 16
// completed) CharacterUnlockMenu (Menu/Project/CharacterUnlocked), its heroes unlocked and saved, A leaving it. 0 when
// done (or nothing new), -1 if the app is closing. Loads the menus' sound bank (and frees the banks after).
int frontendCharacterUnlock(C3D_RenderTarget* top);

// The options' settings (the volumes, the shaking) from sdmc:/3ds/TMN3DS/settings.cfg, applied (none: the audio's
// defaults kept); the pause menu's and the main menu's Options save them there.
void frontendLoadSettings(void);
// SettingsSaveGame.StaticShakingEnabled (Scene2d.DisableCameraShake its opposite)
bool frontendShakingEnabled(void);

// The pause menu (MainHUD's Paused, Options, MovesList and Popup states, one player; story mode's with its challenges
// and the power level), drawn over the paused game with the game's fonts (fontSource). Plus the port's Debug menu
// item (make DEBUG_MENU=1 or RECORDER=1 builds only). Its menus and their graphics (the move list's too) are loaded with the stage (pausePreload) and kept until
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
	bool        survival;   // survival mode's (Quit Run, its warning; no difficulty shown)
	// The multiplayer dash (MainHUD's paused MultiDash, the pause this 3DS's player's): Y's Party Up, the game open to
	// another 3DS joining it as it goes (an arcade game with no other player in it). The player's character (its
	// animation set's path) and palette, as the party shows them.
	bool        partyUp;
	const char* animSet;
	int         heroPalette;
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
// Co-op: whose pause menu it is (PAUSE_OURS: this 3DS's player paused; PAUSE_THEIRS: the other's, this one only following
// it: its Options change nothing here; PAUSE_ALONE: no co-op). The menu's sounds are the same on both either way.
enum { PAUSE_ALONE, PAUSE_OURS, PAUSE_THEIRS };
void pauseSetWhose(int whose);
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
// A co-op story's player still picking its hero on the map, this 3DS's (CharacterSelectionPanel's WorldMap mode): its
// panel on the hero it's on (a front end hero), in that palette row, the arrows with it; picking false: picked, ready
void mapHudPanel(int hero, int palette, bool picking);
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

// TurtleLair (Menu/Project/TurtleLair) over the world map: its rooms, L/R from one to the next, B leaving it. The
// Dojo (the achievements: all locked, none being tracked), the Fitness Journal (the unlocked characters' power levels),
// the Living Room (a stage played's challenges done and secrets found) and the Library (the collectibles and cameos
// found). What it shows comes from the save and the stages' data (worldmap.c's).
#define LAIR_MAX_STAGES       16
#define LAIR_MAX_ITEMS        16
#define LAIR_MAX_POWER_LEVELS 10
typedef struct {
	const char* stage;         // StageData.Name ("Stage01")
	int         index, episode; // StageData.Index, EpisodeNumber
	int         items;         // its cameos and collectibles
	int         challengeCount; // its challenges at the story's difficulty (GetChallenges)
	const uint8_t* challenges[4]; // their ids
	const char* titles[4];     // GetChallengeTitle
} LairStage;
typedef struct {
	const char* name;           // CollectionInfo.Name (its LibraryItems animation; mnuNPC<name>... its strings)
	bool        cameo, found;   // a cameo type; any of the type found (else locked: "Notfound")
	int         foundCount, count; // a collectible type's found (PickedUpSideMissionCollectibles), all of them
	int         foundIn[LAIR_MAX_STAGES], foundInCount; // FoundInStages: the stages' episode numbers
} LairItem;
typedef struct {
	LairStage stages[LAIR_MAX_STAGES]; // StageList's, in its order
	int       stageCount;
	LairItem  items[LAIR_MAX_ITEMS];   // StageList.CollectibleList's, then its CameoList's
	int       itemCount;
	struct { int scoreCost; const char* unlocks; } powerLevels[LAIR_MAX_POWER_LEVELS]; // PowerLevelList's
	int       powerLevelCount;
} LairInfo;
// WorldMap.Init / Reset's (TurtleLair.Init then Reset: hidden, the Dojo's list at its top): as the map starts
void lairReset(void);
// TurtleLair.PreShow (with its data loaded, behind the fade's black; info's strings kept until lairClose; NULL with
// lockDojo); lockDojo: LockDojo (the main menu's Achievements: the Dojo only, B leaving it). False if it couldn't load
bool lairOpen(const LairInfo* info, bool lockDojo);
// Whether a character of that internal name is there (CharacterManager.GetCharacterIndexByInternalName)
bool frontendIsCharacter(const char* internalName);
// A front end hero's animation folder (anim/Players/<it>/: a party member's hero, joining a game as it goes)
const char* frontendHeroAnimProject(int hero);
// The front end's heroes (CharacterManager.Characters, in its order; loaded in a stage with the pause menu): how many,
// one's internal name (CharacterInfo.InternalName), the one whose animation folder an animation set's in (-1: none)
int frontendHeroCount(void);
const char* frontendHeroInternalName(int hero);
int frontendHeroOfAnimSet(const char* animSet);
// A player joining a game as it goes, its hero picked in the game (CharacterSelectionPanel's game mode), as this 3DS's
// save has it: the heroes it can pick (a bit each, by index: its HeroInfo.Lockstate not Locked, CheckNewUnlocks done
// first) and a hero's palettes (a bit a texture row: CharacterInfo.IsValidPalette)
uint32_t frontendHeroesOpen(void);
uint32_t frontendHeroPalettesOpen(int hero);
// ...as another save has it (a co-op player's, its copy here: the same on both 3DSes), unchanged (CheckNewUnlocks's
// unlocks counted, not written)
struct SaveGame;
uint32_t frontendHeroesOpenIn(const struct SaveGame* s);
uint32_t frontendHeroPalettesOpenIn(const struct SaveGame* s, int hero);
// This 3DS's player as a co-op game takes it from here: its control options, and its save's heroes and their palettes
// (picking one again in the game: an arcade continue's)
struct PlayerControls;
void frontendOwnControls(struct PlayerControls* out);
// CharacterInfo.MenuColor (RGBA) of the character of that internal or animation project name; false if none
bool frontendCharMenuColor(const char* name, uint8_t rgba[4]);
// NoMutagenAchievementInfo.UpdateNoMutagenAchievement's count: the heroes at the last power level (`count`), not a
// DLC's
int frontendHeroesMaxedOut(int count);
// Show (its music; the Dojo), as the fade into it is done
void lairShow(void);
// Its tick with the buttons pressed; true once it's hidden (left with B)
bool lairTick(float dt, u32 down);
void lairDraw(void);
void lairClose(void);
// Its picture on the bottom screen (the port's own): the lair's room, grey (bottomPictureShow), the screen black
void lairBottomPicture(void);

// The How To Play's HUD (HowToPlay: HowToPlayBG under the game; HowToPlayFG over it with the progress, the sequence's
// controls text and its action flashes, the notes by the panels, the hold to skip), with the game's fonts. Drawn with
// the game's 480x270 screen's top left at (ox, oy) on the 3DS's. Loads the menus' data (htpHudFree frees it).
struct HowToPlay;
bool htpHudLoad(const GameFont* (*fontSource)(const char* name), bool story);
void htpHudFree(void);
// HowToPlay.Reset's (the texts hidden, the arrows and the hold to skip from the start)
void htpHudReset(const struct HowToPlay* h);
// HowToPlay.Tick's, after the sequences' (howToPlayHudTick): a sequence just started's texts, the menus' animations,
// the arrows, the header's bob; the hold to skip with the buttons held (its Exit at the next tick: h->skipTriggered)
void htpHudTick(struct HowToPlay* h, u32 held, float dt);
// RenderUnderGame (its depth not written: the game's drawn over it)
void htpHudDrawUnder(float ox, float oy);
// Render's start: the menu over the game (then the game draws the panels, htpHudDrawNotes, its radical mode HUD and
// htpHudDrawFlashes)
void htpHudDraw(const struct HowToPlay* h, float ox, float oy);
// The notes by a shown panel of a How To Play player (its HowToPlayerIndex: the sequence's first or second), its
// character panel's zone on the game screen (GetCharacterPanelZone), once the notes' delay is over
void htpHudDrawNotes(int playerIndex, float zx, float zy, float zw, float zh, float ox, float oy);
void htpHudDrawFlashes(const struct HowToPlay* h, float ox, float oy);
// Its picture on the bottom screen (the port's own): HowToPlayBG's background, grey (bottomPictureShow), the screen
// black; brought in with the context's fade (bottomPictureFade(frontendBottomShown()) after each frame)
void htpHudBottomPicture(void);

// The bottom screen's picture's part shown at the context's fade (a fade to black's: 1 - its intensity; another
// colour's: 1)
float frontendBottomShown(void);
