// The game's HUD (MainHUD and what it shows), for the one player: the player's panel (CharacterSelectionPanel in
// the game's mode: portrait, score, lives, health, ninja power and hits), the boss bars, the go arrow, and what
// the player shows over itself (Player.RenderOverlay: the spawn ID bubble, the 1-UP, the score popups, and the grab
// reaction's and special attack reminder's prompts). Laid out from the game's menus (tools/pack_menu.py).
#pragma once
#include <stdbool.h>

#include "animdata.h"
#include "camera.h"
#include "font.h"
#include "menu.h"
#include "scene.h"

struct Player;

typedef struct {
	const AnimSet* (*dataSet)(const char* path);                  // an animation set's data (NULL if none)
	const AnimSet* (*sheetSet)(const AnimSet* data, int palette); // ...drawable with that palette row
	const GameFont* (*font)(const char* name);
	void (*preload)(const AnimSet* data, int palette);            // ...every sheet of it loaded now
	bool story;                                                   // GameInfo.GameMode: Story (its popups)
	bool survival;                                                // ...Survival (its HUD, its boss bars)
	int (*palette)(const struct Player* pl);                      // a player's palette row as this 3DS draws it
	                                                              // (GamePlayerInfo.SelectedPalette; NULL: 1)
} HudEnv;

typedef struct Hud Hud;

// Loads the HUD's menus (once); NULL if they're missing.
Hud* hudCreate(const HudEnv* env);
void hudDestroy(Hud* h);
// MainHUD.Reset and the panel's StateReady, at a level's start: everything as the menus have it, the panel for
// the player's character, the boss bars hidden.
void hudStart(Hud* h, Scene* s, struct Player* pl);
// Co-op: the HUD of a player after the first (a panel-only one, hudPanelStart): its panel at (x, y) on the game's
// 480x270 screen (CharacterSelectionContainer: each player's 80 px right of the one before), its button flashes and
// what animates over it (its revive bubble, 1-UP and button mash prompt). Draw its panel with hudPanelDraw(h, 0, 0).
void hudPlayerTick(Hud* h, struct Player* pl, float x, float y, float dt);
// Co-op: what shows over a player in a co-op game (its revive bubble, the reviver's button and gauge), loaded now
void hudCoopStart(Hud* h);
// MainHUD.Tick (unpaused): the panel, the go arrow (not while `busy`: the completion screen), the boss bars; story
// mode's popups (the challenges' reminder half a second into the stage, out of a cutscene).
void hudTick(Hud* h, Scene* s, struct Player* pl, const StageCamera* cam, bool busy, float dt);
// The next room (its scene's own MainHUD, Reset with the stage's start and given focus now): story mode's popups
// gone, the challenges' reminder to come again, no boss bars (the last room's bosses' gone with it).
void hudRoomChanged(Hud* h);
// The HUD screen's parts, each kept to its 3DS screen edge (the game's 480x270 screen's are its own): the panel at
// the top left, the go arrow at the top right, the boss bars along the bottom, centered.
void hudDraw(Hud* h, Scene* s, struct Player* pl);
// The HUD menu's controls after its RadicalMode group (the balloon minigame's title): drawn after hudDraw and the
// player's radical mode group (game.c's).
void hudDrawTop(Hud* h);
// Player.RenderOverlay, over the player in the stage ((drawX, drawY): the view's top left in the world).
void hudDrawOverlay(Hud* h, Scene* s, struct Player* pl, float drawX, float drawY);
// ButtonRender's flash: a button just pressed (the 3DS A, the backflip's, X, the special's, or R, the taunt's) shows
// its pressed look for a moment wherever a prompt shows it.
void hudButtonsPressed(Hud* h, bool a, bool x, bool taunt);
// Story mode (MainHUD on message 30): a challenge completed or failed, its text, shown at the screen's bottom left
// (queued behind one showing)
void hudChallengeUpdate(Hud* h, bool completed, const char* text);
// Story mode (MainHUD on message 34): a power level up's reward (its description and details, either may be empty),
// with the character's portrait (its LevelComplete set, palette row), queued behind one showing
// The options' Force classic palette (SettingsSaveGame.StaticForceClassicPalette): the power level popup's portrait in
// the classic row (1)
extern bool gForceClassicPalette;
void hudPowerLevelUp(Hud* h, const char* character, int palette, const char* description, const char* details);
// Story mode: that portrait loaded now, so a power level up reads nothing from the SD card
void hudPreloadPowerLevelUp(Hud* h, const char* character, int palette);
// MainHUD.CanShowCompletionHUD's _powerLevelUpStripe.Visible as the HUD's tick of dt will leave it (the game checks
// before that tick, the engine after its TickPowerLevelUp): a popup showing still, or the next queued one shown
bool hudPowerLevelUpShownAfter(const Hud* h, float dt);
// MainHUD.Tick while the game's paused (pausedState: the pause menu's Paused state, not the options, the move list or
// the popup): story mode's popups go on, a challenge's cut to its last half second each time Paused is entered
void hudPausedTick(Hud* h, bool pausedState, float dt);
// The How To Play's panels (CharacterSelectionContainer in the game's mode, SetupHowToPlay): a player's panel alone.
// hudPanelStart sets it up for the player (its panel ready once the player's in the scene), hudPanelTick ticks it at
// (x, y) on the game's 480x270 screen, hudPanelDraw draws it with that screen's top left at (ox, oy) on the 3DS's
// (nothing before it's ready); RequestSkipStatUpdateAnimations: its counts and bars as they are at its next tick.
void hudPanelStart(Hud* h, struct Player* pl);
// The panel's player gone from the game (CharacterSelectionPanel back to StatePressToJoin: the port shows no press to
// join there, a 3DS having one player): hidden until a player's in it again
void hudPanelLeave(Hud* h);
// Its player's back in the game (a player joining it as it goes): the panel as hudPanelStart sets it up
void hudPanelRejoin(Hud* h);
// A player joining the game as it goes, its hero picked in it (CharacterSelectionPanel's game mode): its panel's
// StateSelectCharacter (picked false: the hero it's on, internalName's (CharacterInfo.InternalName) and short name, in
// that palette row; the arrows, the palette's unless paletteArrows is false: the classic palette forced) or
// StateWaitForPlayerSpawn (picked: that hero, no arrows) as the game has it. hudPanelInScene: its player in the scene,
// the panel ready from its next tick (hudPanelStart's set up done first, at the pick). hudPanelState: 0 none yet, 1
// picking, 3 waiting for the spawn, 4 ready, 5 game over, 6 continue.
void hudPanelPick(Hud* h, const char* internalName, const char* shortName, int palette, bool paletteArrows, bool picked);
void hudPanelInScene(Hud* h, bool in);
int  hudPanelState(const Hud* h);
// A co-op arcade game's player out of lives, as the game has its panel (CharacterSelectionPanel's game mode, set each
// frame before the HUD's tick): 6 StateContinue (Continue? YES / NO: yes its selection, `remaining` the game's continues
// left), 5 StateGameOver, 0 neither (the panel's own states: ready, its hero being picked...)
void hudPanelContinue(Hud* h, int state, bool yes, int remaining);
void hudPanelSkipStatAnimations(Hud* h);
void hudPanelTick(Hud* h, struct Player* pl, float x, float y, float dt);
void hudPanelDraw(Hud* h, float ox, float oy);
// GetCharacterPanelZone: its character panel's frame, on the game's screen
bool hudPanelZone(const Hud* h, float* x, float* y, float* w, float* hh);

// MainHUD's survival part (HudEnv.survival), what the dimension's manager (survival.c's SurvivalHud) has it show: the
// crystal shards' counter and the perk's gauge, the messages, the arena modifier, the dimension control panel's
// labels, the perk's popup, the crystal rewards flying in, the portal collapse. hudSurvivalStart at each dimension's
// start (its manager's Init), hudSurvivalTick after the manager's frame, hudSurvivalDraw over the game ((ox, oy): the
// camera frame's top left on the 3DS screen, for what's over the arena).
struct Survival;
void hudSurvivalStart(Hud* h, struct Survival* sm);
void hudSurvivalTick(Hud* h, struct Survival* sm, float dt);
void hudSurvivalDraw(Hud* h, const struct Survival* sm, float ox, float oy);
// The game over's portal collapse: over the rest of the HUD (the panel and boss bars too), so drawn after hudDraw
void hudSurvivalDrawCollapse(Hud* h, const struct Survival* sm);
// MainHUD.RenderOverFade: the crystal acquired and challenge level increased messages again, over the context's fade
void hudSurvivalDrawOverFade(Hud* h, const struct Survival* sm);
