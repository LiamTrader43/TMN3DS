// Survival mode (the Dimension Shellshock DLC's): SurvivalInfo (the run, kept from one dimension to the next),
// SurvivalManager (one per dimension: its arenas, their waves, the portals between them, the crystal meter, game over),
// the portals (SurvivalPortal, SurvivalSpawnPortal) and what of MainHUD the game's logic reads (the reward shards flying
// into the crystal meter, the crystal spin, the perk popup's time, the portal collapse). Pure C with no 3DS
// dependencies: tools/scene_test checks it against the game's own runs (TMNTExtract survival).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "animdata.h"
#include "camblock.h"
#include "random.h"
#include "scene.h"

struct Player;
struct CutscenePlayer;
struct CamBlock;

// SurvivalManager.State
enum {
	SURV_INACTIVE, SURV_LOADING, SURV_SYNCING, SURV_NEW_DIMENSION_INTRO, SURV_PENDING, SURV_SPAWN_IN, SURV_PRE_ARENA,
	SURV_ARENA, SURV_CELEBRATION_PENDING, SURV_CELEBRATION, SURV_REWARD_PORTAL, SURV_REWARD_SELECTION, SURV_REWARD_MOVE,
	SURV_REWARD_PERK, SURV_REWARD_CRYSTAL_SHARDS, SURV_REWARD_CLOSE, SURV_REWARD_FADE_OUT, SURV_CRYSTAL_METER_ACQUISITION,
	SURV_CRYSTAL_METER_REVIVE, SURV_CRYSTAL_METER_CELEBRATION, SURV_DCP, SURV_DCP_SELECTION, SURV_DCP_MOVE, SURV_DCP_CLOSE,
	SURV_DCP_FADE_OUT, SURV_RETURN_HOME, SURV_TRAVEL_DEEPER, SURV_GAME_OVER_PENDING, SURV_GAME_OVER_MOTES_MOVING,
	SURV_GAME_OVER_PORTAL_CLOSING, SURV_GAME_OVER_DIMENSION_COLLAPSE, SURV_STATE_COUNT
};

// SurvivalRewardType
enum {
	REWARD_CRYSTAL_SHARDS_SMALL, REWARD_CRYSTAL_SHARDS_MED, REWARD_CRYSTAL_SHARDS_LARGE, REWARD_PARTY_PIZZA, REWARD_NINJA_PIZZA,
	REWARD_POWER_PIZZA, REWARD_PERK_VAMPIRE, REWARD_PERK_BRUTE, REWARD_PERK_ALL_IN, REWARD_PERK_TRICKSTER, REWARD_PERK_ULTRA_RAD,
	REWARD_PERK_CHEF, REWARD_PERK_RUSH, REWARD_PERK_HEALTHIER, REWARD_BOSS_ROCKSTEADY, REWARD_BOSS_BEBOP, REWARD_BOSS_SHREDDER,
	REWARD_COUNT
};
// SurvivalPortalType, SurvivalPortalCategory
enum { PORTAL_RETURN_HOME, PORTAL_TRAVEL_DEEPER, PORTAL_REWARD, PORTAL_SPAWN, PORTAL_TYPE_COUNT };
enum { PORTAL_CATEGORY_REWARD, PORTAL_CATEGORY_DIMENSION };
// SurvivalInfo.ArenaModifier
enum {
	MODIFIER_NONE, MODIFIER_FASTER_ENEMIES, MODIFIER_EXPLODING_ENEMIES, MODIFIER_LOW_GRAVITY, MODIFIER_BOUNCING_ENEMIES,
	MODIFIER_MISSILE_ATTACKS, MODIFIER_STRONG_WINDS, MODIFIER_COUNT
};

// SurvivalPortal (and SurvivalSpawnPortal: its PortalType Spawn): an Actor2d with an animator, two icon animators (the
// reward's, its mini icon: drawing only) and an overlay (the tier's), and its FSM (SURV_PORTAL_*)
enum {
	SURV_PORTAL_HIDDEN, SURV_PORTAL_OPENING, SURV_PORTAL_OPENED, SURV_PORTAL_ACTIVATING, SURV_PORTAL_ACTIVATED,
	SURV_PORTAL_DEACTIVATING, SURV_PORTAL_DEACTIVATED, SURV_PORTAL_TRANSFORM, SURV_PORTAL_FAKE_OPENING, SURV_PORTAL_FAKE_OPENED
};
typedef struct SurvivalPortal {
	SceneObject                obj;
	Scene*                     scene;
	const LvlSurvivalPortal*   data;
	Animator                   anim, overlay, icon, miniIcon;
	bool                       visible;          // AnimatedGameObject.Visible
	uint8_t                    state;
	int                        portalType, rewardType, tier;
	int                        iconAmount;       // (-1: none)
	int                        floatingIconStep, floatingIconStepDirection;
	float                      floatingIconStepDuration;
	float                      localTimer;
	uint8_t                    votes[SCENE_MAX_PLAYERS], voteCount; // Votes (PlayerIDs, in their order)
	uint8_t                    startedInside;    // _startedInside (a bit per PlayerID)
	bool                       iconVisible, miniIconVisible;
	int                        iconSet;          // (its icons' set: SURV_ICONS_*, -1 none)
	char                       iconAnim[24], miniIconAnim[32];
} SurvivalPortal;
enum { SURV_ICONS_CRYSTAL, SURV_ICONS_PIZZA, SURV_ICONS_PERK, SURV_ICONS_TRANSFORMATION, SURV_ICONS_EXTRACT, SURV_ICONS_COUNT };

void survivalPortalInit(SurvivalPortal* p, const LvlSurvivalPortal* data, const LvlObject* obj, const AnimSet* set, Scene* s);
// The reward icons' sets (2d\Animations\HUD\SurvivalRewards\*: drawing only), for every portal
void survivalPortalSetIconSets(const AnimSet* sets[SURV_ICONS_COUNT]);
const AnimSet* survivalPortalIconSet(int which);
Vec3 survivalPortalSpawnPosition(const SurvivalPortal* p); // (Position + its SpawnHeightOffset up)
void survivalPortalFlash(SurvivalPortal* p);
// SetTier: its palette and its overlay's animation (tier 2 Moderate, 3 Hard)
void survivalPortalSetTier(SurvivalPortal* p, int tier);
// GamePlayerInfo.CanVote (by PlayerID)
extern bool gPlayerCanVote[SCENE_MAX_PLAYERS];

// SurvivalInfo: the run (GameInfo's, from one dimension to the next)
#define SURVIVAL_PERKS 8 // (the perks' status effects: Vampire 3 .. Healthier 10)
typedef struct SurvivalInfo {
	Random   waveRandom;        // WaveRandomizer: its own twister (wave picks, rewards, modifiers, ranks, dimensions)
	bool     locked, success, canComboPointsExpire, kidsMode, hasDefeatedFinalBoss, isGameOverDone;
	int      currentDimension;  // (index in the dimension list; -1 none)
	int      dimensionsVisited[8], dimensionsVisitedCount;
	int      crystalShardCount, crystalShardsRequired;
	int      crystalShardCountEach;
	float    crystalShardCountTimer;
	int      level, waveCount, arenaCount;
	int      lastReward;
	bool     pendingNinjaPizza, pendingPowerPizza;
	int      pendingMutationPlayerID, spawningMutationPlayerID, pendingMutationIndex; // (255: none)
	bool     hasLastArenaPartyPizza, hasLastArenaPerks;
	int      lastArenaPartyPizza, lastArenaPerks;
	bool     hasPerkStamp[SURVIVAL_PERKS];
	int      perkStamp[SURVIVAL_PERKS];      // PerkStartingArenaStamp
	int      activeModifier;
	bool     hasLastActiveModifier;
	int      lastActiveModifier;
	bool     hasLastPortalTier;
	int      lastPortalTier;
	bool     modifierLowGravity, modifierBouncingEnemies, modifierFasterEnemies, modifierExplodingEnemies; // ModifierProfile
	bool     manuallyTriggerCameraBlocks;
	uint8_t  ultraRadPlayers;   // PlayerIDUltraRadActive (a bit per PlayerID)
	float    previousPerkRatio;
	int      highestPlayerCount; // GameInfo.SurvivalHighestPlayerCount
	float    sessionTime;        // GameInfo.SurvivalSessionTime
	int      score;              // GameInfo.SurvivalScore
	// the dimension list (every level's LvlSurvival has it): what SelectNextDimension picks from
	LvlSurvivalDimension dims[8];
	int      dimCount;
	int      startingCrystalsRequired, incrementCrystalsRequired, travelDeeperScore; // (the settings it uses between levels)
} SurvivalInfo;

// GameInfo.StartSurvival / ResetSurvival (SurvivalInfo.Reset then Start): a new run in the first dimension it picks
// (`firstDimension` >= 0: that one instead, CharacterSelect's dimensionName), the wave randomizer seeded with `waveSeed`;
// `skipToLevel` > 0: SurvivalInfo.SkipToLevel (DimensionSkipMenu's), else level 1
void survivalInfoStart(SurvivalInfo* info, const LvlSurvival* sv, int waveSeed, int firstDimension, int skipToLevel);
// SurvivalInfo.Tick (GameInfo.Tick's: the crystal shards counted in one by one)
struct Survival;
void survivalInfoTick(SurvivalInfo* info, struct Survival* sm, float dt);
// SurvivalManager.TravelToDimension's: the next dimension to go to (SelectNextDimension)
int survivalSelectNextDimension(SurvivalInfo* info);

// What of MainHUD the game's survival logic reads (MainHUD's controls and timers; drawn by hud.c)
#define SURVIVAL_REWARD_SHARDS 30 // (GameSettings.SurvivalCrystalShardsLarge controls)
typedef struct SurvivalHud {
	Vec3   shardsIcon;           // _crystalShardsIcon.Position (2D: x, y)
	struct ParticleFX* spinTrail; // _crystalShardRewardSpinParticleFX (the spin's trail, on the camera)
	float  leftSideX;            // _crystalShardsLeftSideGroup.Position.X (the counter's group: the icon moves with it)
	int    countShown, countMax; // the counter's text: "<count>/<max>"
	bool   shardsIconVisible;
	int    shardsIconPalette;    // its CurrentAnimationTextureID
	bool   crystalShardRewardActive;
	int    shardSpawnIndex;
	struct {
		bool  visible, vfxVisible;
		float x, y, speedX, speedY, timer;
		int   palette;
		float vfxX, vfxY;
		int   vfxAnim;               // (0 VFX, 1 Particle, 2 Particle2)
		Animator vfx;                // (the Revive set's: Finished hides it)
	} shards[SURVIVAL_REWARD_SHARDS];
	// the crystal spin (StartCrystalSpin..ResetCrystalSpin)
	float  spinPortalX, spinPortalY, spinCenterX, spinCenterY, spinCircleSize, spinSpeed, spinTime, spinStartAngle, spinFlashTimer;
	bool   spinActive;
	float  perkTimer, perkAnimateTimer; // _survivalPerkTimer (HasActiveSurvivalPerkPopup), its animation
	int    perkPopup;            // (the perk shown: its status effect)
	// the messages and fades (drawing; their flags)
	bool   goMessage, awesomeMessage, dimensionMessage, crystalAcquiredMessage, levelIncreasedMessage;
	bool   dimensionNameFadeIn, crystalAcquiredFadeIn, levelIncreasedFadeIn;
	float  dimensionNameAlpha, crystalAcquiredAlpha, levelIncreasedAlpha;
	bool   inSurvivalFade, inSurvivalGameOver;
	bool   showShards, showPerk, perkVisible;
	int    perk;                 // SetPerk's (status effect)
	float  perkRatio, perkRatioFrom;
	bool   dimensionalPortals;
	bool   calledGameOver;       // MainHUD._calledGameOver (the survival game over started)
	bool   levelCompleted;       // MainHUD._levelCompleted (message 74 to FinishLevelComplete: no pausing)
	int    modifierShown;        // ShowSurvivalArenaModifier (MODIFIER_NONE: hidden)
	bool   collapseActive, collapseDone, hidden; // (hidden: Scene2d.HideHUD)
	float  collapseTimer;
	Animator collapseHole, collapseOverlay;     // (their animators: set when the host can load the set)
	bool   crystalAcquired, crystalAcquiredFirstTime;
	const AnimSet* reviveSet;    // (the shards' arrival effects')
	// the character container's panels (CharacterSelectionPanel's FSM, by PlayerID: SURV_PANEL_*): when a player's is
	// ready (it's in the scene) and its game over (out of lives and HP)
	uint8_t panelState[SCENE_MAX_PLAYERS];
	// the vote timer (ToggleVoteTimer, SetVoteTimer: drawing)
	bool   voteTimerVisible;
	float  voteTimer, voteTimerRatio;
} SurvivalHud;
// CharacterSelectionPanel's states the game's logic reads (PressToJoin 0 .. GameOver 5)
enum { SURV_PANEL_PRESS_TO_JOIN = 0, SURV_PANEL_SELECT_CHARACTER = 1, SURV_PANEL_WAIT_FOR_SPAWN = 3, SURV_PANEL_READY = 4,
       SURV_PANEL_GAME_OVER = 5 };

// SurvivalManager.CameraBlockInfo (each camera block's, from the level; its lists shuffled in place as the game's are)
typedef struct {
	SceneObject* camBlock;
	int          spawnPoints[8], spawnPointCount; // (level object indices, in their current order)
	int          spawnPortal;
	int          portals[4], portalCount;
	int          backgroundGroups[8], backgroundGroupCount;
} SurvivalCamBlockInfo;

// What the manager asks of the game around it (its context's host: tools/scene_test or game.c)
typedef struct SurvivalHost {
	void* ctx;
	// ContextManager.SwitchToContext (fade out over `duration`, then the next context): another dimension
	// (SurvivalContext: TravelToDimension), the results (ReturnHome: SURVIVAL_LEAVE_RESULTS) or the main menu
	void (*switchContext)(void* ctx, int where, float duration);
	// music (AudioManager.PlayMusic, StopMusic)
	void (*playMusic)(void* ctx, const char* music, const char* intro);
	// GameInfo.OnGameOver's ApplyArenaEndSurvivalStats (the run's time and score for the results, the heroes' saves)
	void (*onGameOver)(void* ctx);
	// StartWave's end: the arena's wave members and background on, the screen faded out (the host's sheets: the last
	// arena's let go of, this one's loaded)
	void (*arenaStarted)(void* ctx);
	// GamePlayerInfo.Lives and HP of a session player not in the scene (as it left it; false: no such player), and
	// setting them (the crystal meter's revive: it then spawns again with them)
	bool (*playerInfo)(void* ctx, int id, int* lives, int* hp);
	void (*setPlayerInfo)(void* ctx, int id, int lives, int hp);
} SurvivalHost;
// (SURVIVAL_LEAVE_GAME_OVER_ENDING: the SurvivalGameOverEnding cutscene, then the results: a game over after the final
// boss was beaten)
enum { SURVIVAL_LEAVE_DIMENSION, SURVIVAL_LEAVE_RESULTS, SURVIVAL_LEAVE_MAIN_MENU, SURVIVAL_LEAVE_GAME_OVER_ENDING };

#define SURVIVAL_MAX_WAVES   64
#define SURVIVAL_MAX_BLOCKS  72
#define SURVIVAL_MAX_OBJECTS 1200

typedef struct Survival {
	Scene*              s;
	SurvivalInfo*       info;
	const LvlSurvival*  data;
	const LevelGroups*  groups;
	SurvivalHost        host;
	SurvivalHud         hud;
	uint8_t             state, previousState, nextState;
	bool                needsToStartFadedOut;
	float               timer;
	float               missileAttackTimer, missileSpawnTimer;
	int                 missileSpawnCount;
	bool                playAltTrack;
	float               strongWindDirection, strongWindSpeed, strongWindCooldownTimer, strongWindDurationTimer, strongWindIntroTimer;
	struct ParticleFX*  fxStrongWinds, *fxStrongWindsIntro; // (SurvivalInfo's: the winds' particles)
	bool                isCurrentPerkDone;
	SurvivalPortal*     activePortals[2];
	int                 activePortalCount;
	int                 currentRewards[2], currentRewardCount;
	int                 activeChefPickups;  // (_activeChefPickups.Count: the Chef perk's pizzas till the arena's rewards)
	Vec3                activeSpawnPositions[8];
	int                 activeSpawnPositionCount;
	SurvivalPortal*     activeSpawnPortal;
	float               spawnPortalTimer;
	bool                spawnInEndedCutscene;
	SurvivalPortal*     winningPortal;
	float               winningPortalPerkRepositionY, winningPortalPerkStartingY, winningPortalPerkRepositionTimer;
	int                 dimensionControlPanelSelection;
	int                 wavesAvailable[SURVIVAL_MAX_WAVES], wavesAvailableCount; // (indices into data->waves)
	int                 lastActivatedWave;           // (-1 none)
	int                 currentWave, nextWave;       // (-1 none)
	int                 activeBackgroundGroup;       // (-1 none)
	int                 recentBackgroundGroups[4], recentBackgroundCount; // (_recentBackgroundGroups: 3 kept, a 4th for a moment)
	bool                foregroundFadeEnabled;
	float               foregroundFadeDelayTimer, foregroundFadeAlphaTimer;
	SurvivalCamBlockInfo blocks[SURVIVAL_MAX_BLOCKS];
	int                 blockCount;
	struct CamBlock*    activeCamBlock;
	SceneObject*        activeCamBlockSequencer;
	float               chanceBossBattle;
	bool                isNewDimension;
	struct CutscenePlayer* spawnIntroCutscenePlayer;
	Vec3                rewardPortalMoveDestination, rewardPortalMoveOrigin;
	bool                hasFinishedApplyingReward;
	int                 crystalShardsRewardToSpawn;
	uint8_t             pastMutationIds[SCENE_MAX_PLAYERS]; // _pastPlayerMutationSelectedIDs (in their order)
	int                 pastMutationCount;
	bool                isMultiplayerVote;          // _isMultiplayerVote
	bool                generatedPortals, generatedPortalsFromCutscene;
	// _dimensionGameObjects: the level's objects (not pooled), in its order; those whose ids are _activeWaveMembers
	SceneObject*        dimensionObjects[SURVIVAL_MAX_OBJECTS];
	uint16_t            dimensionOrder[SURVIVAL_MAX_OBJECTS]; // (their indices by address: dimensionIndex's search)
	bool                untagged[SURVIVAL_MAX_OBJECTS]; // (Scene2d.UntaggedObjects: in no group)
	bool                activeMember[SURVIVAL_MAX_OBJECTS];
	int                 dimensionObjectCount;
	float               foregroundAlpha;            // (SetForegroundAlpha's: the stage's decorations over the actors)
	float               playfieldTint;              // (SetPlayfieldTint: BackgroundAmbientColor black at this alpha)
} Survival;

// ContextManager.Tick around the survival context (both hosts': tools/scene_test and game.c), with the loading done in
// place (ThreadedLoad off): a context switch fades out (the context isn't ticked meanwhile), switches once faded out,
// skips that frame's rest and the next one; reaching the fade in's end skips the frame's rest too.
enum { SURV_CONTEXT_FADE_OUT, SURV_CONTEXT_SHOW_BACKGROUND, SURV_CONTEXT_WAIT_ON_INPUT, SURV_CONTEXT_DELAY_END, SURV_CONTEXT_FADE_IN, SURV_CONTEXT_NONE };
typedef struct SurvivalContextRun {
	int  loadingState;   // ContextManager._loadingState
	bool justDoneLoading;
	int  next;           // SURVIVAL_LEAVE_* the switch goes to (-1: none)
} SurvivalContextRun;
// ContextManager.SwitchToContext: the fade out to black over `duration` (the music too) for `where`
void survivalContextSwitch(SurvivalContextRun* r, int where, float duration);
// DoneLoading for the new context (StartContextFadeIn, RequestFadeIn 0.3, ContextLoaded): the host has loaded it
void survivalContextDoneLoading(SurvivalContextRun* r);
// One frame of ContextManager.Tick up to the context's tick: SURVIVAL_FRAME_SKIP (nothing more this frame),
// SURVIVAL_FRAME_SWITCH (faded out: load r->next now, then call survivalContextDoneLoading; the context isn't ticked),
// SURVIVAL_FRAME_FADE_OUT (the fade ticked, not the context) or SURVIVAL_FRAME_TICK (tick the context)
enum { SURVIVAL_FRAME_SKIP, SURVIVAL_FRAME_SWITCH, SURVIVAL_FRAME_FADE_OUT, SURVIVAL_FRAME_TICK };
int survivalContextFrame(SurvivalContextRun* r, float dt);

// SurvivalContext.Init: the manager (Init: LoadDimension's part after the scene's, the level already loaded into `s`)
void survivalInit(Survival* sm, SurvivalInfo* info, Scene* s, const LvlSurvival* data, const LevelGroups* groups,
                  const SurvivalHost* host);
// SurvivalContext.Reset (SurvivalManager.Reset)
void survivalReset(Survival* sm);
// MessageSystem: the messages SurvivalManager is linked to (13 ContextLoaded, 27 attack results, ...)
void survivalMessage(Survival* sm, int message, intptr_t param);
// SurvivalManager.OnComboPointsChanged (GamePlayerInfo.ComboPoints's setter): the Chef perk's pizzas
void survivalOnComboPointsChanged(Survival* sm, struct Player* p, int comboPoints);
// SurvivalContext.Tick's: the manager's frame (after the scene's, unless it's paused)
void survivalTick(Survival* sm, float dt);
// Its states' flags
bool survivalIsInArena(const Survival* sm);
// MainHUD.CanMenuPause's survival part (the host's pause)
bool survivalCanPause(const Survival* sm);
bool survivalIsInVictoryState(const Survival* sm);
bool survivalIsInGameOverState(const Survival* sm);
// MainHUD's part (the scene's HUD tick: Scene2d.Tick's HUD.Tick)
void survivalHudTick(Survival* sm, float dt);
// MainHUD's survival part set up (Init/Reset), and its portal collapse (the game over's: done once its two animations
// finish, after SURVIVAL_COLLAPSE_DURATION)
void survivalHudInit(Survival* sm);
void survivalHudUpdateCollapse(Survival* sm, float dt);
float survivalCollapseDuration(const Survival* sm);
// SaveGame.HighestSurvivalLevel = Max(it, level) and a save (TravelDeeper): the host's (NULL: nothing)
extern void (*gSurvivalSaveHighestLevel)(int level);
void survivalSaveHighestLevel(int level);
// The current survival manager (SurvivalContext.Manager: objects ask it, as the game's do through the context)
extern Survival* gSurvival;
// (after a snapshot's taken in: the objects' new addresses ordered again for the lookups by address)
void survivalSnapRestored(Survival* sm);
// SurvivalManager.OnWaveCleared (BeatEmUpCamera's, when a survival block's waves are done)
void survivalOnWaveCleared(Survival* sm);
// SurvivalManager.ApplyEnemyRanks (CameraBlockTrigger.InternalStartWave's)
void survivalApplyEnemyRanks(Survival* sm);
// SurvivalManager.OnComboPointsChanged (the chef perk's pickups)
void survivalOnComboPointsChanged(Survival* sm, struct Player* p, int comboPoints);
// SurvivalInfo.AddCrystalShards
void survivalAddCrystalShards(Survival* sm, int amount, bool showCountEach);
// SurvivalInfo.IsPerkActive (a perk's status effect: 3..10)
bool survivalIsPerkActive(const SurvivalInfo* info, int perk);
void survivalRemoveUltraRadFrom(Survival* sm, struct Player* p);
// A player out of the game (message 4): its portal votes and its place among the mutations' picks gone
void survivalOnPlayerLeft(Survival* sm, int id);
// SurvivalInfo.GetCurrentDimensionCrystalPalette
int survivalCrystalPalette(const SurvivalInfo* info);
