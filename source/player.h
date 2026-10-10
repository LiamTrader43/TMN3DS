// The player character: a port of the game's Player (with its Character, Actor2d and RigidBody
// behaviour): standing, walking, sprinting, jumping, falling and landing; attacks (combo openers, heavy
// swings, jump attacks, rising kick, shoulder bash, sliding kick, flying kick) and dodges (backflip,
// round-off, Mondo's air dodge); and each character's differences (Usagi's double jump and aerial
// combo, Mondo's skateboard and wall jump). Attacks don't hit anything yet: there are no enemies, so,
// as in the game without a hit, combos don't continue past their first attack. Specials, taunts and
// grabs aren't ported yet.
//
// Pure C with no 3DS dependencies; tools/player_test checks it against traces of the original game.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "animdata.h"
#include "camera.h"
#include "character_format.h"
#include "character.h"
#include "combatring.h"
#include "physics.h"
#include "scene.h"

// The game's FSM state numbers for the states ported so far.
enum {
	PLAYER_STATE_IDLE                     = 0,
	PLAYER_STATE_WALK                     = 1,
	PLAYER_STATE_SPRINT                   = 2,
	PLAYER_STATE_JUMP                     = 3,
	PLAYER_STATE_FALL                     = 4,
	PLAYER_STATE_LAND                     = 5,
	PLAYER_STATE_STATIONARY_ATTACK        = 6,  // ...7-9 continue the combo, 10 is its finisher
	PLAYER_STATE_STATIONARY_ATTACK_FINISHER = 10,
	PLAYER_STATE_MOVING_ATTACK            = 11, // ...12-14, 15 finisher
	PLAYER_STATE_MOVING_ATTACK_FINISHER   = 15,
	PLAYER_STATE_AERIAL_ATTACK            = 16, // ...17-18, 19 finisher (double jumpers)
	PLAYER_STATE_AERIAL_ATTACK_FINISHER   = 19,
	PLAYER_STATE_BACK_KICK                = 20,
	PLAYER_STATE_SPECIAL_ATTACK           = 22,
	PLAYER_STATE_SHOULDER_BASH            = 23,
	PLAYER_STATE_HEAVY_SWING_CHARGING     = 24,
	PLAYER_STATE_HEAVY_SWING              = 25,
	PLAYER_STATE_HEAVY_SWING_SECOND       = 26,
	PLAYER_STATE_DIVE_KICK                = 27,
	PLAYER_STATE_SUPER_DIVE_KICK          = 28,
	PLAYER_STATE_RISING_KICK              = 29,
	PLAYER_STATE_GRAB                     = 31,
	PLAYER_STATE_GRAB_ABORT               = 32,
	PLAYER_STATE_THROW                    = 33,
	PLAYER_STATE_SLAM                     = 34,
	PLAYER_STATE_TOSS                     = 35,
	PLAYER_STATE_SUPLEX                   = 36,
	PLAYER_STATE_HURT                     = 37,
	PLAYER_STATE_KNOCKDOWN_FALL           = 38,
	PLAYER_STATE_GRAB_REACTION            = 40,
	PLAYER_STATE_GET_UP                   = 52,
	PLAYER_STATE_BACKFLIP                 = 53,
	PLAYER_STATE_FLYING_KICK              = 54,
	PLAYER_STATE_SUPER_FLYING_KICK        = 55,
	PLAYER_STATE_FLYING_GUILLOTINE        = 56,
	PLAYER_STATE_SOMERSAULT               = 57,
	PLAYER_STATE_ROUND_OFF                = 58,
	PLAYER_STATE_ROLL                     = 59,
	PLAYER_STATE_SLIDING_KICK             = 60,
	PLAYER_STATE_TAUNT                    = 61,
	PLAYER_STATE_KO                       = 62,
	PLAYER_STATE_CUTSCENE                 = 64,
	PLAYER_STATE_LEVEL_CELEBRATION        = 73,
	PLAYER_STATE_WAIT_FOR_GAME_LOAD       = 89,
	PLAYER_STATE_WALL_JUMP                = 90, // Mondo: WallJumpTransition
	PLAYER_STATE_NONE                     = 255,
};

// Buttons, as the game's player actions.
enum {
	PLAYER_BUTTON_JUMP     = 1 << 0,
	PLAYER_BUTTON_ATTACK   = 1 << 1,
	PLAYER_BUTTON_BACKFLIP = 1 << 2, // dodge
	PLAYER_BUTTON_SPECIAL  = 1 << 3,
	PLAYER_BUTTON_TAUNT    = 1 << 4,
};

// One frame of controller input, as the game's player controller reports it. Directions have +y up;
// "pressed" directions and buttons hold only what went down this frame.
typedef struct {
	float   analogX, analogY;             // the stick
	float   digitalX, digitalY;           // the d-pad, -1/0/1
	float   analogPressedX, analogPressedY;
	float   digitalPressedX, digitalPressedY;
	uint8_t held, pressed;                // PLAYER_BUTTON_*
} PlayerInput;

// Picks a random float in [min, max] (the game's Range.GetRandomFloat), for the idle variations. Tests
// may supply recorded values; by default the scene's random generator is used.
typedef float (*PlayerRandomFn)(void* ctx, float min, float max);

// Character.AttackStates
enum { ATTACK_NONE = ATTACK_STATE_NONE, ATTACK_ANTIC = ATTACK_STATE_ANTIC, ATTACK_DELIVERY = ATTACK_STATE_DELIVERY,
       ATTACK_RECOVERY = ATTACK_STATE_RECOVERY };

typedef struct Player {
	Character            c;               // must stay first: a Player is a Character
	CharClass            cls;
	const TchrCharacter* chr;
	const TchrSettings*  settings;
	const AttackStats*   attackStats[TCHR_ATTACK_COUNT]; // each attack slot's entry in the game's attack list
	const PlayerInput*   in;              // this frame's input (NULL outside a frame)
	Animator             underlay;        // Mondo's skateboard, drawn under him
	bool                 underlayVisible;
	Animator             vfxLayer;        // Player._vfxLayerAnimator: "<animation>Fx" (sword slashes), drawn over the player
	CombatRing           ring;            // the enemies' positions around this player

	bool  spawnDroppingIn;
	// The cutscene that has the player (Player._currentCutscene): it stands in its cutscene state while one
	// plays; and whether the cutscene lets it collide (CutsceneCollisionsEnabled).
	struct CutscenePlayer* currentCutscene;
	bool                   shouldCelebrate;        // the level is complete: celebrate once on the ground
	bool                   shouldCelebrateWithVO;  // ...with the character's victory line (the local player)
	bool                   postBossInvincibility;  // a boss is beaten: nothing hurts anymore
	bool  cutsceneCollisionsEnabled;

	// Input
	float actionBuffers[6];               // input back buffers: attack, special, jump, backflip, taunt, pause
	float attackButtonHeldTimer, specialButtonHeldTimer;
	bool  attackButtonForceReleaseHold, specialButtonForceReleaseHold;
	float idleWaitTimer;
	int   idleWaitCount;

	// Sprint detection (double tap / analog flick)
	float sprintAnalogFlickTimer, sprintAnalogDoubleTapTimer, sprintDigitalDoubleTapTimer;
	bool  sprintAnalogCheckDoubleTap, sprintDigitalCheckDoubleTap;
	float sprintDir;
	float timeSprinting;

	// Jumps
	bool  isSprintJump, isSuperJump, isDoubleJump, isFullJump;
	float superJumpDoubleTapTimer;
	float timeInAir;

	// Attacks
	int   currentAttack;                  // TCHR_ATTACK_* slot, or -1 (the attack itself is c.currentAttack)
	int   attackMovementState;
	float heavyAttackTriggerTimer;
	bool  forceHeavyAttackFullyCharged;
	bool  hasDoneAerialRisingKick;
	int   somersaultAttackCount;
	bool  somersaultLoopFinishedOnce;
	int   ninjaPowerStacks;
	int   np;                              // GamePlayerInfo.NP: hits toward the next ninja power stack
	struct FX* heavySwingChargeFX;         // the heavy swing's charge glow
	struct FX* ninjaPowerFlashFX;

	// Specials: the activation (the scene holds while the player's special starts), and the super dive kick's
	// ground impact
	bool  specialActivationFreezeFramePending, specialActivationFreezeFrameActive, specialActivationCanHoldFrame;
	float specialActivationFreezeFrameTimer;
	struct FX* specialSparkFX;
	bool  superDiveKickImpactActive, superDiveKickDunked;
	float superDiveKickImpactTimer;
	struct FX* superDiveKickSpeedlines, *superDiveKickImpact, *superDiveKickImpact2;
	SceneObject* groundImpactVictims[32];
	int   groundImpactVictimCount;
	// Karai's slam (Karai.StateSlam): up with the victim, then down onto the ground
	const AttackStats* karaiSlamGroundImpactAttack;
	bool               karaiHasSlammedOnGround, karaiIsSlammedVictimThawed;
	float              karaiSlamInitialZ;
	// Each character's super flying kick
	const AttackStats* superFlyingKickPreAttack; // Mondo's charge-up (MondoPreSuperFlyingKick)
	bool  superFlyingKickAttack1LoopedOnce;
	// The enemy caught by Michelangelo's, April's or Raphael's (SuperFlyingKickVictimInfo), and theirs alike
	struct Enemy* sfkVictim;
	float sfkVictimHitTimer, sfkVictimRepositionTimer, sfkVictimHurtTimer;
	Vec3  sfkVictimRepositionStart;
	bool  sfkVictimInFinisherFreeze;
	int   sfkVictimBounceCount;
	bool  superFlyingKickHasHit, superFlyingRollWaitingForFreezeEnd, isWaitingForCollisionUpdate;
	float superFlyingKickStartingZ, superFlyingKickRollHeight;
	int   superFlyingKickHitCount;
	// Donatello's (and Usagi's): every enemy caught floats a while, then takes a few hits
	struct { struct Enemy* victim; float timer; bool isFloating; int hitCount; } sfkVictims[16];
	int   sfkVictimCount;
	float sfkDustFXTimer;
	int   sfkDustFXRemaining;
	// Splinter's clones and Karai's lightning: every one shot (the game's list only empties on reset), and how
	// many this kick has shot
	struct Projectile* sfkProjectiles[512];
	int   sfkProjectileCount, sfkShotCount;
	// Karai's special: its projectiles (this special's), and the animation numbers left to pick from (the game's
	// list is only ever appended to and picked from)
	struct Projectile* karaiSpecialProjectiles[32];
	int   karaiSpecialProjectileCount;
	int   karaiSpecialAnims[256];
	int   karaiSpecialAnimCount;
	bool  monaShotFlyingKickLoopProjectile;    // Mona: her flying kick's loop shoots once
	const AttackStats* usagiAirSuperDiveKick;    // Usagi's super dive kick starts with this one
	bool  mondoSuperDiveKickHasSpeedOverride;  // Mondo's, out of a backflip: keeps its horizontal speed
	float mondoSuperDiveKickSpeedOverride;
	bool  trailActive;                     // Trail (drawing only): afterimages in the special trail color
	struct {
		bool     visible;
		float    x, y;                        // where the animator drew it (screen space: y less height)
		uint32_t frame;
		bool     flipped;
	} trailItems[3];                          // MotionTrail.Items, oldest first (a circular list of 3)
	int   trailItemCount, trailItemFirst;
	float trailIntervalTimer;
	int   comboPoints, score, enemiesDefeated;
	int   totalHitCount, longestStreak;   // GamePlayerInfo's: hits added to combos, the longest combo (the completion screen)
	float comboPointsExpirationTimer;
	float movementSpeedMultiplier;        // Player.MovementSpeedMultiplier (walk and run speeds)
	// Karai's lightning mode: a long combo speeds her up (animations and movement) until it ends and wears off
	bool  lightningModeActive;
	float lightningModeValue, lightningModeComboPointsHigh;

	// Grabs: Player's class settings, its grab attacks, the walk-into-an-enemy trigger and the recovery
	// after being let go
	const LvlPlayerFields* pf;
	FlashAnim              reviveFlash;  // CharacterInfo.ReviveFlash (pf's colors)
	FlashAnim              superJumpFlash; // CharacterInfo.SuperJumpFlash
	LvlPlayerFields      defaultPf;
	const AttackStats*   shoulderThrowAttack, *flingSlamAttack, *flingTossAttack, *suplexAttack;
	float                grabTriggerTimer;
	Character*           grabTriggerPotentialTarget, *grabAbortTarget;
	bool                 isInGrabRecovery;
	float                grabRecoveryTimer;
	int                  enemiesThrown;
	float                grabReactionDuration;
	int                  lifeCount;           // the player info's lives (an arcade game starts with the game's)
	bool                 isKOAtRest;          // out of lives, down for good

	// What the HUD shows over the player (drawing only): the spawn ID bubble's and the 1-UP's timers, the score
	// popups, and the grab reaction's and the special attack reminder's prompts.
	float hudSpawnIDShowTimer, hudOneUpTimer;
	struct {
		int   type;          // 0 score, 1 infinite ninja power
		char  lines[3][32];  // (wrapped)
		int   lineCount;
		float timer;
	} scorePopups[4];
	int   scorePopupCount;
	bool  showGrabReactionHUD, showSpecialAttackReminderHUD;
	float specialAttackReminderDelayTimer, specialAttackReminderShowTimer;
	int   hudLastNinjaPowerStacks;
	int   notEnoughNinjaPowerCount; // (message 26 each time: the panel's ninja power bar shakes)

	// Safety net: where to put the player back (the last plain floor it stood on, on screen) when the
	// camera crushes it against a wall
	Vec3  climbOutPos;
	float climbOutRepositionDelay;
	float crushedTimer;

	// Getting hit
	bool  isDoingQuickStand;
	float knockdownEscapeRollWindowTimer;
	float invulnerabilityTimer;           // after getting up

	// Mondo
	bool  hasWallJumped, hasAirDodged;
	float wallJumpMovementDelayTimer;

	PlayerRandomFn random;
	void*          randomCtx;
} Player;

// Sets up a player of character `chr` using animation set `set` (which must outlive the player; so must
// the player itself, which its animators call back), in scene `s` (which it joins). Its attacks come from
// the game's attack list. Like the game, the player then waits to be spawned. random may be NULL to use
// the scene's random generator.
void playerInit(Player* p, const TchrCharacter* chr, const TchrSettings* settings, const AnimSet* set,
                const AttackList* attacks, Scene* s, PlayerRandomFn random, void* randomCtx);

// Spawns the player at a position, as at the start of a stage: standing if on the ground, otherwise
// dropping in from above.
void playerSpawn(Player* p, float x, float y, float z);

// The frame's input, read during the scene's frame.
void playerSetInput(Player* p, const PlayerInput* in);
// Uses the character's class settings from the level data (getting hit, health, grabs).
void playerSetClass(Player* p, const LvlPlayerClass* cls);
// Player.ShouldCameraTarget: a downed player (not still falling, not waiting for a revive) isn't followed.
bool playerShouldCameraTarget(const Player* p);
// Player.HasControl: in play (alive, not waiting, not in a cutscene or celebrating).
bool playerHasControl(const Player* p);
// For cutscenes: Player.IsReadyForCutsceneLock, and the CutsceneCollisionsEnabled setter.
bool playerIsReadyForCutsceneLock(const Player* p);
void playerSetCutsceneCollisions(Player* p, bool enabled);
// Player.ProcessMessage for the messages it links (cutscene lock and unlock).
void playerLinkMessages(Player* p);
// Player.CutscenePlayAnimation
void playerCutscenePlayAnimation(Player* p, const char* anim);

// One frame for the player alone, in the game's order (without the rest of a scene). The caller updates
// the camera afterwards (cameraUpdate). (Putting a crushed player back on the path can move the camera's
// path search, as in the game.)
void playerUpdate(Player* p, const PlayerInput* in, float dt);

const char* playerStateName(int state);

// The motion trail's afterimages to draw (oldest first), each in its trail color.
typedef struct {
	uint32_t frame;
	float    x, y;
	bool     flipped;
	uint8_t  color[4];
} PlayerTrailGhost;
int playerTrailGhosts(const Player* p, PlayerTrailGhost* out, int max);

// What enemies ask of a player.
CombatRing* playerCombatRing(Player* p);
bool playerCanBeAttacked(const Player* p);
bool playerIsInDiveKick(const Player* p);
Vec3 playerGroundPosition(const Player* p, const Scene* s);
void playerIncreaseCombo(Player* p, bool increaseNP);
void playerRewardKO(Player* p, int score);
// Player.IncrementScore: the score goes up (a life for every ArcadeScoreForLife points crossed).
void playerIncrementScore(Player* p, int value);
// Player.IncrementScore with its popup (Player.SpawnScorePopup: "+{0} Pts." over the player).
void playerIncrementScoreWithPopup(Player* p, int value, const char* format);
// Player.StartReviveFlashFX: the flash over a player healed by a pizza (or revived).
void playerStartReviveFlashFX(Player* p);
