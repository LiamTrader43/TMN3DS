// The How To Play (its scene, GameSettings.GameContextHowToPlay, and its HUD HowToPlay): the HUD going through the
// sequences in their name order (HowToPlay.StateHowToPlay), each sequence (HowToPlaySequence, an object of the scene)
// bringing in its players on scripted controllers (HowToPlayPlayerController), its enemy group's wave, its events and
// its displayed inputs. Gameplay only: what the HUD draws (the controls text, its flashes, the panels and the notes)
// reads this module's state.
#pragma once
#include <stdbool.h>

#include "../include/level_format.h"
#include "player.h"
#include "scene.h"

#define HTP_MAX_SEQUENCES 24
#define HTP_MAX_FLASHES   8
#define HTP_MAX_WAVE      16

// HowToPlayPlayerController: a sequence's player's scripted input (its actions held after a delay, so long, or a move
// towards a target), as the player reads it (input: refreshed as the player's tick starts)
typedef struct {
	bool         initialized, finished;
	char         actions[4][32];
	int          actionCount;
	float        delayTimer, delayDuration, holdTimer, holdDuration;
	bool         justPressed, isPressed, wasPressed;
	SceneObject* movementTarget;
	float        movementStoppingDistance;
	Player*      owner;
	int          howToPlayerIndex;
	PlayerInput  input;
} HtpController;

struct HowToPlay;

// HowToPlaySequence (an object of the scene, its tick the game's GameObject2d one)
typedef struct {
	SceneObject                 obj;
	struct HowToPlay*           h;     // (its HowToPlay: the HUD's, set when it's started; NULL before)
	const LvlHowToPlaySequence* data;
	const char*                 name;
	bool                        startedSequence, showingHUD;
	Player*                     player;
	Player*                     secondPlayer;
	SceneObject*                waveContent[HTP_MAX_WAVE];
	int                         waveCount;
	int                         eventIndex;
	float                       eventTimer;
	bool                        eventStarted;
	float                       sequenceDelay;
	bool                        playerEnterRequested, playerEnterCompleted, playerExitRequested;
	int                         displayInputIndex;
	bool                        displayInputStarted;
	float                       displayInputDelayTimer, displayInputHoldTimer;
	bool                        displayInputDidHurtReaction;
	int                         previous, next; // PreviousSequence, NextSequence (their indices; -1: none)
	Player*                     reusedPlayer;
	Player*                     reusedSecondPlayer;
	bool                        interrupted, skipped, flipBackRequested, flipNextRequested, startedFromInterruption;
	bool                        canFlipBack, canFlipForward;
} HtpSequence;

// What the How To Play needs from the game around it
typedef struct {
	// Scene2d.SpawnPlayer: the pooled player of that character (TchrCharacter.name: "Leo"...) spawned at pos, as a
	// stage spawns its player, reading the controller's input; NULL if it couldn't
	Player* (*spawnPlayer)(void* ctx, const char* character, Vec3 pos, HtpController* controller);
	// Scene2d.RemovePlayer and PlayerManager.RemovePlayer: the player back in its pool
	void (*despawnPlayer)(void* ctx, Player* p);
	void* ctx;
} HtpHost;

// An action flash (HowToPlay.AddActionFlash): the controls text's action (its index among its [action=...] codes)
typedef struct {
	int   action;
	float duration;
} HtpFlash;

typedef struct HowToPlay {
	Scene*        scene;
	HtpHost       host;
	bool          story;   // GameInfo.GameMode is Story (else Arcade: the sequences hidden in it left out)
	HtpSequence   all[HTP_MAX_SEQUENCES]; // (the scene's sequences, in its order)
	int           allCount;
	int           order[HTP_MAX_SEQUENCES]; // _sequences: in name order, the arcade's left out
	int           count;
	int           sequenceIndex;
	int           current;  // _currentSequence (an index into all; -1: none)
	int           state;    // HowToPlay.States: 0 Initializing, 1 HowToPlay
	HtpController controllers[4]; // (the players' at most: one per character spawned at once, 2 a sequence)
	HtpFlash      flashes[HTP_MAX_FLASHES];
	int           flashCount;
	bool          exited;   // Exit: the sequences done or skipped (the game switches to the character select)
	// The current sequence's notes (HowToPlay.Tick's delay before they show)
	float         noteTextDelayTimer;
	bool          noteTextDelayFinished;
	bool          characterPanels; // ShowCharacterPanels / HideCharacterPanels
	// The local player's controller this frame (PlayerManager.Players[0]'s: the sequences' CheckFlipBack and
	// CheckFlipNext, its LB and RB just pressed) and the HUD's HoldToSkipControl (held long enough: Exit)
	bool          flipBackPressed, flipNextPressed, skipTriggered;
	// For the HUD: what's happened since it last looked
	int           sequenceSerial;    // a sequence started (StateHowToPlay's setup of its texts)
	int           flashSerial;       // AddActionFlash (its arrow's animation from the start)
	bool          flashArrowVisible; // (_actionFlashArrowAnim.Visible: from a flash added until there's none left)
	int           panelsSerial;      // ShowCharacterPanels: of these players (the second NULL: one), radical mode's
	Player*       panelPlayers[2];
	bool          panelsRadical;
} HowToPlay;

// HowToPlay.Init (the scene's objects added since: howToPlayAddSequence as each sequence's turn comes)
void howToPlayInit(HowToPlay* h, Scene* s, const HtpHost* host, bool story);
// The level's groups (the sequences' enemy groups)
struct LevelGroups;
void howToPlaySetGroups(const struct LevelGroups* groups);
// A sequence of the level (its object, its data): the scene object to add in its place
SceneObject* howToPlayAddSequence(HowToPlay* h, const LvlObject* o, const LvlHowToPlaySequence* data);
// HowToPlay.Reset (Scene2d.Reset's HUD.Reset, before the objects' resets: the sequences out, in name order)
void howToPlayReset(HowToPlay* h);
// The HUD's tick (Scene2d.Tick's HUD.Tick: after the objects and the collisions, or alone in a freeze frame, the HUD
// ignoring them)
void howToPlayHudTick(HowToPlay* h, float dt);
// PlayerManager.Tick: the players' controllers' tick (after the scene's)
void howToPlayControllersTick(HowToPlay* h, float dt);
// The controller's input as its player reads it now (the player's input refresh, as its tick starts)
void howToPlayRefreshInput(HtpController* c);
// The current sequence's data (NULL: none)
const LvlHowToPlaySequence* howToPlayCurrent(const HowToPlay* h);
// A player's HowToPlayPlayerController's HowToPlayerIndex (its sequence's first player 0, second 1; -1: not one)
int howToPlayPlayerIndex(HowToPlay* h, const Player* p);
