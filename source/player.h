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
	PLAYER_STATE_HOMERUN_ATTACK           = 21, // (co-op: an enemy another player knocked down)
	PLAYER_STATE_SPECIAL_ATTACK           = 22,
	PLAYER_STATE_SHOULDER_BASH            = 23,
	PLAYER_STATE_HEAVY_SWING_CHARGING     = 24,
	PLAYER_STATE_HEAVY_SWING              = 25,
	PLAYER_STATE_HEAVY_SWING_SECOND       = 26,
	PLAYER_STATE_DIVE_KICK                = 27,
	PLAYER_STATE_SUPER_DIVE_KICK          = 28,
	PLAYER_STATE_RISING_KICK              = 29,
	PLAYER_STATE_WHIRLWIND_ATTACK         = 30,
	PLAYER_STATE_GRAB                     = 31,
	PLAYER_STATE_GRAB_ABORT               = 32,
	PLAYER_STATE_THROW                    = 33,
	PLAYER_STATE_SLAM                     = 34,
	PLAYER_STATE_TOSS                     = 35,
	PLAYER_STATE_SUPLEX                   = 36,
	PLAYER_STATE_HURT                     = 37,
	PLAYER_STATE_KNOCKDOWN_FALL           = 38,
	PLAYER_STATE_GRAB_REACTION            = 40,
	PLAYER_STATE_DIZZY                    = 39,
	PLAYER_STATE_LASSO_GRAB_REACTION      = 41,
	PLAYER_STATE_WHIP_GRAB_REACTION       = 42,
	PLAYER_STATE_SMALL_BITE_GRAB_REACTION = 43,
	PLAYER_STATE_BIG_BITE_GRAB_REACTION   = 44,
	PLAYER_STATE_PIZZA_MONSTER_BITE_GRAB_REACTION = 45,
	PLAYER_STATE_RAT_KING_GRAB_REACTION   = 46,
	PLAYER_STATE_RAT_KING_GRAB_REACTION_END = 47,
	PLAYER_STATE_SUPER_SHREDDER_GRAB_REACTION = 48,
	PLAYER_STATE_MOUSER_MODEL3_GRAB_REACTION = 49,
	PLAYER_STATE_MOUSER_MODEL3_GRAB_REACTION_END = 50,
	PLAYER_STATE_THROWN                   = 51,
	PLAYER_STATE_FROZEN_REACTION          = 75,
	PLAYER_STATE_BURNT_REACTION           = 76,
	PLAYER_STATE_ELECTROCUTED_REACTION    = 77,
	PLAYER_STATE_SANDWICH_ATTACK          = 78, // (co-op: two players, an enemy between them)
	PLAYER_STATE_TUBULAR_SPIN_THROWER     = 79, // (co-op: throwing a partner in its dive kick)
	PLAYER_STATE_TUBULAR_SPIN_THROWN      = 80, // (co-op: thrown, spinning)
	PLAYER_STATE_SQUISHED                 = 81,
	PLAYER_STATE_FALL_IN_HOLE             = 65,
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
	PLAYER_STATE_KO_BNO                   = 63, // down, waiting for another player's revive
	PLAYER_STATE_CUTSCENE                 = 64,
	PLAYER_STATE_CHEER_UP                 = 66,
	PLAYER_STATE_CHEERED_UP               = 67,
	PLAYER_STATE_CHEERED_UP_NO_EFFECT     = 68,
	PLAYER_STATE_REVIVE                   = 69,
	PLAYER_STATE_REVIVE_RECOVERY          = 70,
	PLAYER_STATE_REVIVE_REACTION          = 71,
	PLAYER_STATE_HOWTOPLAY_HOP            = 72,
	PLAYER_STATE_HOWTOPLAY_DRAMATIC_PAUSE = 82,
	PLAYER_STATE_LEVEL_CELEBRATION        = 73,
	PLAYER_STATE_RADICAL_MODE_START       = 74,
	PLAYER_STATE_WAIT_FOR_GAME_LOAD       = 89,
	PLAYER_STATE_WALL_JUMP                = 90, // Mondo: WallJumpTransition
	PLAYER_STATE_TELEPORT_RANDOM          = 87, // survival's Trickster perk: its taunt ends in a teleport
	PLAYER_STATE_SUCKED_IN_SURVIVAL_PORTAL = 88, // survival: pulled into the portal it went into
	PLAYER_STATE_NONE                     = 255,
};

// Buttons, as the game's player actions.
enum {
	PLAYER_BUTTON_JUMP     = 1 << 0,
	PLAYER_BUTTON_ATTACK   = 1 << 1,
	PLAYER_BUTTON_BACKFLIP = 1 << 2, // dodge
	PLAYER_BUTTON_SPECIAL  = 1 << 3,
	PLAYER_BUTTON_TAUNT    = 1 << 4,
	PLAYER_BUTTON_CHEER_UP = 1 << 5, // cheer up an ally, revive a downed one (PlayerCheerUpRevive)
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

// The options that change how a player plays (the options menu's Grab escape, Automatic back attacks, Sprint on analog
// flick). Co-op: each player's come with it from its own 3DS, the same on both.
#define PLAYER_PICK_HEROES 16
typedef struct PlayerControls {
	uint8_t grabEscapeMash, autoBackAttack, sprintOnFlick;
	uint8_t classicPalette; // (its 3DS's Force classic palette option: no palette picked in a co-op game's panels)
	// (its 3DS's save's heroes, for picking one again in a co-op game's panel (an arcade continue's): the ones it has open,
	// a bit each in the front end's order, and each one's palettes, a bit a texture row)
	uint32_t heroesOpen;
	uint32_t heroPalettes[PLAYER_PICK_HEROES];
} PlayerControls;

// Picks a random float in [min, max] (the game's Range.GetRandomFloat), for the idle variations. Tests
// may supply recorded values; by default the scene's random generator is used.
typedef float (*PlayerRandomFn)(void* ctx, float min, float max);

// Character.AttackStates
enum { ATTACK_NONE = ATTACK_STATE_NONE, ATTACK_ANTIC = ATTACK_STATE_ANTIC, ATTACK_DELIVERY = ATTACK_STATE_DELIVERY,
       ATTACK_RECOVERY = ATTACK_STATE_RECOVERY };

// Player.StatusEffectTypes
enum {
	PLAYER_STATUS_WHIRLWIND, PLAYER_STATUS_INFINITE_NINJA_POWER, PLAYER_STATUS_MUTATION, PLAYER_STATUS_VAMPIRE,
	PLAYER_STATUS_BRUTE, PLAYER_STATUS_ALL_IN, PLAYER_STATUS_TRICKSTER, PLAYER_STATUS_ULTRA_RAD, PLAYER_STATUS_CHEF,
	PLAYER_STATUS_RUSH, PLAYER_STATUS_HEALTHIER, PLAYER_STATUS_COUNT
};

// Survival: a boss transformation (PlayerMutation, BebopMutation, RocksteadyMutation): its own animator drawn instead of
// the player's (and its boxes used) in the states it knows; its attacks, speeds, HP; its sub-state machine (Shredder's
// counter and dive kick); Bebop's laser frenzy direction and gun charge glow (drawing)
typedef struct PlayerMutation {
	const LvlMutation*  info;
	int                 index;            // PlayerMutationList's
	Animator            anim;
	bool                animFlipped;      // (its animator's HorizontalFlipped: set in Reset and its Render only)
	bool                applied, hitWallComplete, poseActive;
	char                poseAnim[32];
	float               hoverTimer;
	const AttackStats*  currentAttack;
	const AttackStats*  standard, *standardMoving, *standardAir, *standardFinisher, *standardMovingFinisher, *sprint,
	                    *heavySwing, *heavySwingCharged, *special, *dive;
	bool                counterShouldActivate, counterActivated;
	float               counterChargeTimeoutTimer, localTimer, diveKickTimer;
	float               specialRechargeTimer;
	uint8_t             subState, subPrevious, subNext; // (_subStateFSM: Inactive, SpecialCounterCharging, SpecialCounterAttack,
	bool                subChanged;                     // DiveKick)
	float               outlineGlowTimer;
	float               laserDir;         // BebopMutation._lazerFrenzyShotDirection
	Animator            blastFX;          // BebopMutation._blastFXAnim (drawing)
	bool                hasBlastFX;
	TintedFlash         flash;            // its own TintedFlashFX (drawing)
	struct {
		bool     visible;
		float    x, y;                    // where its animator was (screen space: y less height)
		uint32_t frame;
		bool     flipped;
	} trail[6];                           // _outlineMotionTrail.Items, oldest first (MotionTrail(3, 0.02, 2): drawing only)
	int                 trailCount, trailFirst;
	float               trailTimer;
} PlayerMutation;

// Player.SandwichAttackVictimInfo
typedef struct PlayerSandwichInfo {
	struct Enemy*  victim;
	Rect           zoneLeft, zoneRight;
	bool           otherPlayerCheckLeft, canStartAttack;
	struct Player* otherPlayer;
	float          requestTimer, distSqr;
} PlayerSandwichInfo;

// Player.Render's mutation part (PlayerMutation.Render, BebopMutation.Render), for drawing: the mutation's animator drawn
// instead of the player's (ShouldRenderMutation), its tinted flash, its outline's color now, its outline trail's
// afterimages (oldest first, each an outline only in its color) and Bebop's gun glow (at its frame's first anchor)
typedef struct {
	const Animator*    anim;
	const TintedFlash* flash;
	uint8_t            outline[4];
	int                ghostCount;
	struct { uint32_t frame; float x, y; bool flipped; uint8_t color[4]; } ghosts[3];
	const Animator*    blastFX;           // (NULL: none shown)
	float              blastX, blastY;
} PlayerMutationDraw;

typedef struct Player {
	Character            c;               // must stay first: a Player is a Character
	CharClass            cls;
	const TchrCharacter* chr;
	const TchrSettings*  settings;
	const AttackStats*   attackStats[TCHR_ATTACK_COUNT]; // each attack slot's entry in the game's attack list
	const PlayerInput*   in;              // this frame's input (NULL outside a frame)
	Animator             underlay;        // Mondo's skateboard, drawn under him
	bool                 underlayVisible;
	bool                 underlayOver;    // (IsRenderedOver: drawn over him instead, from OverlayStart to OverlayEnd)
	Animator             vfxLayer;        // Player._vfxLayerAnimator: "<animation>Fx" (sword slashes), drawn over the player
	bool                 vfxBehind;       // (_vfxLayerAnimatorPriorityOverride set: the player's priority + 0.0001, the
	                                      // burnt flames drawn just beneath him)
	CombatRing           ring;            // the enemies' positions around this player

	bool  spawnDroppingIn;
	float dizzyDuration;   // _dizzyDuration: how long the dizziness it was just hit with lasts
	int   fallInHoleDamage;      // _fallInHoleDamage: a pit's, taken on climbing back out
	// Its way out of the room (RoomExit message 114): the exit, the wait before it sets off, the step it's on and
	// the spot it heads for
	const LvlRoomExit* roomExit;
	float roomExitStartTimer;
	int   roomExitStep;
	float roomExitTarget[2];
	float smallBiteGrabTimer;    // _smallBiteGrabTimer: no mouser bite again until it's out
	bool  smallBiteImmediateFromSpawn; // _smallBiteGrabType: SmallBiteImmediateFromSpawn (a rat's)
	Vec3  smallBiteEndGrabPosition;    // SmallBiteEndGrabPosition: where the biter lets go
	int   ratKingSwingCount;           // _ratKingSwingCount
	bool  damageOnLand;                // _damageOnLand / _landDamage: thrown, it's hurt landing
	float landDamage;
	// The cutscene that has the player (Player._currentCutscene): it stands in its cutscene state while one
	// plays; and whether the cutscene lets it collide (CutsceneCollisionsEnabled).
	SceneObject*           currentCutscene; // (an ICutsceneController: a cutscene player, or the Tenderizer's intro)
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
	int   superFlyingKickHitDamageAccumulated; // Raphael's on a boss: the bounces' share of the hit so far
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
	FlashAnim              whirlwindFlash, infiniteNinjaPowerFlash, ninjaPowerGainFlash; // CharacterInfo's
	// Status effects (Player.StatusEffect: a type, its time left unless it lasts), and the Whirlwind attack's dust
	struct {
		uint8_t type;
		bool    timed;
		float   timeRemaining;
	} statusEffects[PLAYER_STATUS_COUNT];
	int                  statusEffectCount;
	// Survival: its celebration's end (FinishCelebration), the vampire perk's HP loss, the portal pulling it in (a
	// SplinePositionTween), the game over's lightmote (its overlay animator), whether that's on
	bool                 finishCelebration;
	float                vampireHPLossTimer;
	Vec3                 portalSuckStart, portalSuckEnd, portalSuckControl, portalSuckPos;
	float                portalSuckTimer, portalSuckDuration, portalSuckProgress;
	struct SurvivalPortal* portalSucker;
	Animator             lightmote;
	Vec3                 lightmotePos, lightmoteSpeed;
	float                lightmoteFailsafeTimer;
	struct ParticleFX*   lightmoteFX;          // _survivalGameOverLightmoteFX (its trail)
	bool                 survivalGameOverActive;
	struct FX*           whirlwindFX;
	bool                 heldAttackNoManualRelease, heldAttackShouldUnleash; // (HeldAttack*: a held attack let go by itself)
	bool                 lastMovementFlip;
	// Survival: its mutation (loaded: _mutation set), the next attack it starts, its morph's FX, the delays after a morph,
	// whether its last state showed the mutation; GamePlayerInfo's LoadedMutationIndex, ActiveMutationIndex, MutationHP,
	// MutationMaxHP (255: none), PlayerHealthStat.MutationActive (HP and MaxHP are the mutation's: its own kept here)
	PlayerMutation       mutation;
	bool                 mutationLoaded;
	const AttackStats*   mutationNextAttack;
	struct FX*           mutationMorphFX;
	float                mutationPostMorphDelay, mutationQuickMorphCooldown;
	bool                 mutationWasRecognizedState;
	int                  loadedMutationIndex, activeMutationIndex;
	int                  mutationHP, mutationMaxHP;
	bool                 mutationHPActive;
	int                  normalHP, normalMaxHP;
	// A recurring-damage grab (Roadkill Rodney's lasso): the hit it repeats, how often, and how long it lasts
	// (shortened by struggling)
	DamageInfo           recurringDamage;
	struct Enemy*        specialGrabInstigator;
	float                recurringDamageDelay, recurringDamageTimer;
	int                  recurringDamageCount;
	bool                 grabReactionFrozen, frozenBrokeFree; // (GrabType.Frozen: no instigator to lose)
	bool                 recurringDamageHitsLimited; // (_recurringDamageHitsBeforeCleared: has a value)
	int                  recurringDamageHitsBeforeCleared;
	bool                 frozenCanBeHurtFromOutside, frozenParadoxCrystal; // (the Paradox Shredder's crystal)
	float                grabReactionDurationMaxTimeRemoved, grabReactionDurationTimeRemoved, grabReactionAlternateAnimTimer;
	float                burntHurtDuration; // StateBurntReaction's and StateSquished's _hurtDuration
	bool                 drawFlat;          // AnimatorOrientation.Flat (squished: drawing only)
	LvlPlayerFields      defaultPf;
	const AttackStats*   shoulderThrowAttack, *flingSlamAttack, *flingTossAttack, *suplexAttack;
	float                grabTriggerTimer;
	Character*           grabTriggerPotentialTarget, *grabAbortTarget;
	bool                 isInGrabRecovery;
	float                grabRecoveryTimer;
	int                  enemiesThrown;
	float                grabReactionDuration;
	int                  lifeCount;           // the player info's lives (an arcade game starts with the game's)
	int                  playerId;            // the player info's PlayerID (0 = P1; the host sets it as it spawns)
	const PlayerControls* controls;           // its own control options (co-op); NULL: this 3DS's (the globals below)
	bool                 isKOAtRest;          // out of lives, down for good
	// Story mode: the hero's power level (GamePlayerInfo.PowerLevel), GamePlayerInfo.MaxNPStacks, and the specials it
	// has unlocked (Player.LoadPlayerInfo: arcade has the air and dodge ones, not radical mode)
	int                  powerLevel, maxNPStacks;
	bool                 unlockedSpecialAir, unlockedSpecialDodge, unlockedRadicalMode;
	int                  powerLevelUps;       // (message 34, PowerLevelUp: the HUD's popups not shown yet)
	uint8_t              powerLevelUpTypes[12][2]; // (each one's PowerLevelUnlockType and BonusPowerLevelUnlockType)
	// Radical mode: its time left (IsInRadicalMode while above 0), its start waiting for the scene to unfreeze, its
	// trail (the trail in its three colors, kept on), its tinted flash (CharacterInfo's colors: built at the start)
	float                radicalModeTimer;
	bool                 radicalModeWaitingToActivate, radicalModeTrailActive;
	FlashAnim            radicalModeFlash;
	uint8_t              radicalModeFlashColors[10][4];
	bool                 radicalModeFlashBuilt;
	// MainHUD's RadicalModeHUD, its instigator this player (one player): the cinematic that holds the scene while
	// radical mode starts. State 0 hidden, 1 the start (three trails close in on the player), 2 the flash.
	struct {
		int            state;
		float          backgroundProgress;          // (its background box's color: 0 clear to 1 its color)
		float          backgroundShown;             // (the box's color as last set: only the ticks set it)
		float          trailProgress[3], trailStartDelay;
		int            trailIndexToStart;
		bool           trailVisible[3];
		bool           instigatorOnGround;          // (at its start: the player's RadicalModeStart, else its held frame)
		float          playerX, playerY;            // (the player's screen position at its start: the world's, here)
		bool           playerFlipped;
		Animator       player;                      // RadicalModePlayer (the player's animation set)
		Animator       underlay;                    // RadicalModePlayerUnderlay (the same set: Mondo's skateboard)
		Animator       trails[3];                   // (each trail's four copies: the same animator)
		Animator       flash;                       // RadicalModeFlash (FX/RadicalMode: Fx<character>)
		const AnimSet* flashSet;
		TintedFlash    trailFlash[3], flashFlash;   // (their trail-mode tints: the start colors, the flash's base color)
	} radicalHud;

	// What the HUD shows over the player (drawing only): the spawn ID bubble's and the 1-UP's timers, the score
	// popups, and the grab reaction's and the special attack reminder's prompts.
	float hudSpawnIDShowTimer, hudOneUpTimer;
	struct {
		int   type;          // 0 score, 1 infinite ninja power
		char  text[48];      // (the HUD wraps it)
		float timer;
	} scorePopups[4];
	int   scorePopupCount;
	bool  showGrabReactionHUD, showSpecialAttackReminderHUD;
	// _buttonMashAnim (the HUD's ButtonMash over it while lassoed, whipped, bitten or frozen: drawing only): shown, which
	// one (Buttonhold: the hold to escape option), and a count of its Plays (the HUD replays it on each)
	bool    buttonMashVisible, buttonMashHold;
	uint8_t buttonMashSerial;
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
	// Mondo's jump after a dive kick that hit (_wantsToJumpAfterDiveKick, _isJumpAfterDiveKick)
	bool  wantsToJumpAfterDiveKick, isJumpAfterDiveKick;
	float diveKickBounceMovementDelayTimer;

	// How To Play (a HowToPlaySequence's player: Player.HowToPlay*), and its hop in and out (_howToPlayHopTween, a
	// SplinePositionTween; _howToPlayHopRestoreCollisions; the dramatic pause's next state)
	struct {
		bool    controlled; // (its controller a HowToPlayPlayerController)
		bool    active, allowBackAttacks, disallowGrabbingEnemies, invincibility, hasBeenHurt;
		float   hurtReactionDelayTimer;
		bool    hurtShouldPause, hurtDidPause, escapeRollOnHit, wakeUpRollOnHit, quickStandOnHit, radicalMode;
		Vec3    hopStart, hopEnd, hopControl, hopPos;
		float   hopTimer, hopDuration, hopProgress;
		bool    hopRestoreCollisions;
		uint8_t dramaticPauseNextState;
	} htp;
	// Co-op (another player in the scene): cheering it up (_cheerUpTarget: the HP passed on, then given back, and the
	// ease to its side), reviving it (_reviveTarget: the hold's timer) or being revived (_myReviveInstigator; the KO's
	// revive animation, paused while someone revives it)
	struct Player* cheerUpTarget;
	struct Player* reviveTarget;
	struct Player* myReviveInstigator;
	int     cheerUpHPToGive, cheerUpHPTransfered;
	float   cheerUpEaseInDuration, reviveEasingTimer, reviveInstigatorTimer;
	float   cheerUpInitialPosition[2];
	bool    cheerUpFXHasPlayed, reviveSuccess, isAcknowledgedReviveInstigator, isMyReviveInstigatorAcknowledged;
	bool    reviveAnimVisible, reviveAnimPaused, reviveAnimWasPaused;
	bool    showReviveInstigatorHUD; // (its button and gauge over it: someone down in its reach, or reviving them)
	// Co-op attacks. The sandwich attack: its own victim info (_currentSandwichAttackInfo: the enemy, the zones on its
	// sides, the other player and which side it's looked for on, whether the other has joined in, the time since this
	// one asked), and the other player's that it was told of (_otherPlayerSandwichAttackInfo: points at the other's
	// own); where it slides to (the attack state left by something else: the character's wasStateInterrupted).
	// StartCoopAttack: the partner's reply, played once this one's call has stopped (_coopAttackReplySnd).
	PlayerSandwichInfo  sandwich;
	bool                hasSandwich;
	PlayerSandwichInfo* otherSandwich;
	float   sandwichInitialPosX, sandwichDestinationPosX;
	const char* coopAttackReplySound;
	// The tubular spin: the partner in its dive kick this one throws (_tubularSpinPlayerToThrow), the one throwing this
	// one (_tubularSpinThrownPartner), whether its dive kick can still be caught (CanDoTubularSpin); and the messages
	// it sends the other as its next tick starts (Character._delayedOutgoingMessages: 101/102)
	struct Player* tubularSpinPlayerToThrow;
	struct Player* tubularSpinThrownPartner;
	bool    canDoTubularSpin;
	uint8_t delayedMessageCount;
	struct { struct Player* to; uint8_t type; } delayedMessages[4];
	// Its input read anew as its tick starts (a scripted controller's, the How To Play's); NULL: none
	void (*inputRefresh)(void* ctx);
	void*  inputRefreshCtx;
	// GamePlayerInfo's other stats the level complete's award ranks players by (GameInfo.AWARD_RANK_INFO), from the
	// level's start (with enemiesDefeated, timeInAir, timeSprinting, enemiesThrown): whether it finished a boss
	// (Boss.StateOutro), the damage it took, the pickups it got, its time idle out of cutscenes, the breakables it
	// destroyed. (TimeDodging: nothing adds to it, never a valid rank.)
	bool  finalHitOnBoss;
	int   totalDamageTaken, totalPickupsCollected, totalDestroyedObjects;
	float totalTimeIdle;

	PlayerRandomFn random;
	void*          randomCtx;
} Player;

// Sets up a player of character `chr` using animation set `set` (which must outlive the player; so must
// the player itself, which its animators call back), in scene `s` (which it joins). Its attacks come from
// the game's attack list. Like the game, the player then waits to be spawned. random may be NULL to use
// the scene's random generator.
// Animation sets by path (data only), for the player's own extras (radical mode's flash, FX/RadicalMode): the game's or
// the harness's loader; NULL: none (radical mode's start then ends as soon as it starts).
extern const AnimSet* (*gPlayerSetLoader)(const char* path);
// IsInRadicalMode
bool playerInRadicalMode(const Player* p);

void playerInit(Player* p, const TchrCharacter* chr, const TchrSettings* settings, const AnimSet* set,
                const AttackList* attacks, Scene* s, PlayerRandomFn random, void* randomCtx);

// Spawns the player at a position, as at the start of a stage: standing if on the ground, otherwise
// dropping in from above.
// (forced: Scene2d.SpawnPlayer's forceSpawn, a cutscene's spawn: never dropping in)
void playerSpawn(Player* p, float x, float y, float z, bool forced);

// The frame's input, read during the scene's frame.
void playerSetInput(Player* p, const PlayerInput* in);

// The How To Play's players:
// GamePlayerInfo.StartGame (and StartLevel): the game's starting health, one ninja power stack at most and an arcade
// game's lives for the difficulty; in story mode, ApplyStoryStats': the health, stacks and lives its power level gives
// (p->powerLevel: the save hero's, as its score, set by the caller first: AddPlayer gives them the local save). Then
// health full, no ninja power, no combo.
void playerStartGame(Player* p);
// A HUD holding the RadicalModeHUD (MainHUD, HowToPlay): its tick of it while open and the scene isn't held, and its
// menu's tick (GameMenu.Tick) of the RadicalMode group while that's shown: the drawn player's and the flash's
// animations (the How To Play HUD ticks its menu in freeze frames too: a second tick of theirs then)
void playerRadicalHudTick(Player* p, float dt);
void playerRadicalHudMenuTick(Player* p, float dt);
// EnterHowToPlay: its special moves unlocked, a hop in from off the screen's left to where it is (a second)
void playerEnterHowToPlay(Player* p);
// ExitHowToPlay: a hop out under the screen's bottom (a second)
void playerExitHowToPlay(Player* p);
// StartHowToPlayHop: the hop from start to end, pulled by the control point (its collisions back after it, or not)
void playerStartHowToPlayHop(Player* p, Vec3 start, Vec3 end, Vec3 control, float duration, bool restoreCollisions);
// HowToPlayHoppingToTarget
bool playerHowToPlayHopping(const Player* p);
// ForceIdle
void playerForceIdle(Player* p);
// IsInStateGrab
bool playerIsInStateGrab(const Player* p);
// Uses the character's class settings from the level data (getting hit, health, grabs).
void playerSetClass(Player* p, const LvlPlayerClass* cls);
// Player.ShouldCameraTarget: a downed player (not still falling, not waiting for a revive) isn't followed.
bool playerShouldCameraTarget(const Player* p);
// The point a GameCamera2d follows the player at (GetAverageTargetsPosition's: its Position plus its collision
// rectangle's center, less its floor height); false if it isn't to follow it (inactive, or ShouldCameraTarget false)
bool playerCameraPoint(const Player* p, float* x, float* y);
// (ProcessAttackBoxCollisionsDetected: in its sandwich attack, only the enemy it's for can be hit)
bool playerSandwichOnlyHitsVictim(const Player* p, const Character* victim);
// Player.HasControl: in play (alive, not waiting, not in a cutscene or celebrating).
bool playerHasControl(const Player* p);
// Whether the scene object is this 3DS's own player: a player's achievements and stats go to its own save only
// (UnlockAchievement / IncrementStatForSave with its CurrentSave, which counts only when it's a local save)
bool playerIsLocal(const SceneObject* o);
// GameInfo.OnBeforeResetStage: the stage's cheer-up counts start over
void playerResetCheerUps(void);
// Player.ProcessMessage 114 (RoomExit): off along the exit's steps after its delay (delay01: this player's share of
// the exit's random delays)
void playerStartRoomExit(Player* p, const LvlRoomExit* exit, float delay01);
// What a player's info (GamePlayerInfo) keeps from one room's player to the next room's (each room spawns its own)
typedef struct {
	int   hp, maxHP, np, ninjaPowerStacks, lifeCount, score, comboPoints, totalHitCount, longestStreak, enemiesDefeated;
	float comboPointsExpirationTimer, timeInAir, timeSprinting;
	int   loadedMutationIndex, activeMutationIndex, mutationHP, mutationMaxHP; // (survival: its mutation, 255 none)
	// (survival's pooled player, spawned again in the same scene: not initialized again, it keeps its pushback's speed
	// factor, which SetActiveModifier may have set; a new scene's is set up anew)
	bool  keepsPushback;
	float pushbackSpeedFactor;
	bool  isDoingQuickStand; // (the same object's: Player.Reset leaves _isDoingQuickStand as it was)
	// (GamePlayerInfo.MaxNPStacks, and the PowerLevel it reads from the save's hero in story mode: the next room's player
	// starts with the level the last one had reached, its unlocks Player.LoadPlayerInfo's)
	int   maxNPStacks, powerLevel;
	// (the award's stats)
	int   enemiesThrown, totalDamageTaken, totalPickupsCollected, totalDestroyedObjects;
	float totalTimeIdle;
	bool  finalHitOnBoss;
	float startingJumpHeight; // (the same pooled object's, as keepsPushback says)
} PlayerCarry;
PlayerCarry playerSaveCarry(const Player* p);
void playerApplyCarry(Player* p, const PlayerCarry* k);
bool playerIsDoingRoomExit(const Player* p);
// For cutscenes: Player.IsReadyForCutsceneLock, and the CutsceneCollisionsEnabled setter.
bool playerIsReadyForCutsceneLock(const Player* p);
void playerSetCutsceneCollisions(Player* p, bool enabled);
// Player.ClimbOutPosition's setter (where they come back after a fall; spots off the camera's sides are ignored)
void playerSetClimbOutPosition(Player* p, Vec3 v);
// Character.VehicleType's setter: what the player rides (VehicleSpawner, on the autoscroll stages)
void playerSetVehicle(Player* p, uint8_t type);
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
// Player.IncrementScore: the score goes up (arcade: a life for every ArcadeScoreForLife points crossed; story: the
// power levels its total reaches, UpdatePowerLevel).
void playerIncrementScore(Player* p, int value);
// A story mode game's player (GamePlayerInfo.ApplyStoryStats and Player.LoadPlayerInfo): the hero's power level and
// score from the save; its health, ninja power stacks and lives from the power levels it has, and its unlocks.
void playerSetStoryProgress(Player* p, int powerLevel, int score);
// (survival's start: the hero's crystal total's HP, NP stacks and lives; kids mode: all of them)
void playerSetSurvivalStats(Player* p, const LvlSurvival* d, int crystalTotal, bool kidsMode);
// Player.IncrementScore with its popup (Player.SpawnScorePopup: "+{0} Pts." over the player).
void playerIncrementScoreWithPopup(Player* p, int value, const char* format);
// Player.AddStatusEffect (a duration, or none: lasting) and HasStatusEffect
void playerAddStatusEffect(Player* p, int type, bool timed, float duration);
// Player.StartLassoGrab / InterruptLassoGrab (Roadkill Rodney's lasso: state 41)
void playerStartLassoGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions);
void playerInterruptLassoGrab(Player* p);
// Player.StartWhipGrab / InterruptWhipGrab: the same hold, by a FootWhip (state 42)
void playerStartWhipGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions);
void playerInterruptWhipGrab(Player* p);
// The mousers' bites (Player.StartSmallBiteGrab / InterruptSmallBiteGrab, the mother mouser's StartBigBiteGrab /
// InterruptBigBiteGrab), and CanCurrentlyBeSmallBiteGrabbed
void playerStartSmallBiteGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions,
                              bool immediateFromSpawn);
void playerInterruptSmallBiteGrab(Player* p);
void playerStartBigBiteGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions);
void playerInterruptBigBiteGrab(Player* p);
// The pizza monster's bite (Player.StartPizzaMonsterBiteGrab / InterruptPizzaMonsterBiteGrab)
void playerStartPizzaMonsterBiteGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions);
void playerInterruptPizzaMonsterBiteGrab(Player* p);
bool playerCanCurrentlyBeSmallBiteGrabbed(const Player* p);
// Player.StartGrabRecovery: not grabbed again for a moment
void playerStartGrabRecovery(Player* p);
// The Rat King's grab: Player.CanCurrentlyBeGrabbedForBigGrab, StartRatKingGrab (swung round), PreEndRatKingGrab,
// EndRatKingGrab (thrown: hurt on landing), SetGrabReactionPosition (held where its grabber says)
bool playerCanCurrentlyBeGrabbedForBigGrab(const Player* p);
void playerStartRatKingGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, int swingCount);
void playerPreEndRatKingGrab(Player* p);
void playerEndRatKingGrab(Player* p, const DamageInfo* dmg);
// MouserModel3's grab: caught in its arms' claw and pulled in, swung round, thrown (StartMouserModel3Grab, then
// StartMouserModel3Swing once it holds them, InterruptMouserModel3Grab, PreEndMouserModel3Grab, EndMouserModel3Grab)
void playerStartMouserModel3Grab(Player* p, struct Enemy* attacker, const AttackStats* attack, int swingCount);
void playerStartMouserModel3Swing(Player* p);
void playerInterruptMouserModel3Grab(Player* p);
void playerPreEndMouserModel3Grab(Player* p);
void playerEndMouserModel3Grab(Player* p, const DamageInfo* dmg);
// Super Shredder's face grab: Player.StartSuperShredderGrab (held at his hand), InterruptSuperShredderGrab,
// EndSuperShredderGrab (thrown: hurt on landing)
void playerStartSuperShredderGrab(Player* p, struct Enemy* attacker, const AttackStats* attack);
void playerInterruptSuperShredderGrab(Player* p);
// A player whose 3DS left the game (PlayerManager.RemovePlayer): its message 4 (grabs let go, an attack stopped), then
// out of the scene (Scene2d.CleanupRemovedPlayers)
void playerLeaveGame(Player* p);
void playerRemoveLeft(Player* p, Scene* s);
void playerEndSuperShredderGrab(Player* p, const DamageInfo* dmg);
void playerSetGrabReactionPosition(Player* p, Vec3 pos);
// Player.StartThrown: Character's, then its thrown state
void playerStartThrown(Player* p, Character* instigator, Vec3 startPosition, float dir, Impulse horizontal, Impulse vertical,
                       const float impulseFactors[2], Impulse depth, const DamageInfo* throwDamage);
// SettingsSaveGame.StaticGrabEscapeType: struggling out by mashing (true, the game's default setting) or by holding
extern bool gGrabEscapeMash;
// SettingsSaveGame.StaticAutoBackAttack (off by default) and StaticSprintOnAnalogFlick (-1: the character settings'
// default; 0 off, 1 on)
extern bool gAutoBackAttack;
extern int  gSprintOnAnalogFlickOverride;
// _buttonMashAnim.Play (Buttonmash, or Buttonhold without gGrabEscapeMash): shown over it, from its start
void playerShowButtonMash(Player* p);
bool playerHasStatusEffect(const Player* p, int type);
// ---- Survival (survival.c's manager and portals) ----
struct SurvivalPortal;
// Character.SetupPushback: its pushback factor (times the bouncing enemies modifier's)
void playerSetupPushback(Player* p);
// Scene2d.RemovePlayer (CleanupBeforeArena): out of the scene's players, inactive (IPlayer.Removed)
void playerRemoveFromScene(Player* p, Scene* s);
// Player.IsMutationApplied / IsMutationMorphDelayActive, LoadMutation + ActivateMutation (boss transformations)
bool playerIsMutationApplied(const Player* p);
void playerMutationRender(Scene* s);            // (the frame's Render: the mutation animator's facing)
// What Player.Render draws of the mutation (drawing only): false when ShouldRenderMutation isn't (the player's own
// animator is drawn, if any); menuColor is the hero's CharacterInfo.MenuColor (RGBA)
bool playerMutationDraw(const Player* p, const uint8_t menuColor[4], PlayerMutationDraw* out);
// Player.StopTintedFlashEffect: its own flash and, while mutated, the mutation's
void playerStopTintedFlash(Player* p);
int playerNP(const Player* p);                 // (Player.NP: a mutation's special recharge while mutated)
int playerNinjaPowerStackCount(const Player* p); // (Player.NinjaPowerStackCount)
// Survival: the mutations' animation sets by path (the host loads them; NULL: none)
extern const AnimSet* (*gMutationSetLoader)(const char* path);
// Player.ActivateMutation (after LoadMutation)
void playerActivateMutation(Player* p, bool keepOldMutationHP, bool animateMorph);
bool playerIsMutationMorphDelayActive(const Player* p);
void playerApplyMutation(Player* p, int mutation);
// PlayerHealthStat.FullHealNoMutation; Character.Heal; HP set (a revive's)
void playerSurvivalFullHeal(Player* p);
void playerHeal(Player* p, int amount);
void playerSetHP(Player* p, int hp);
// The heal effect over the player (GameSettings.HealFXPath, linked to it)
void playerSpawnHealFX(Player* p);
// Player.StartPerk / StopPerk (the perks' status effects, 3..10)
void playerStartPerk(Player* p, int perk);
void playerStopPerk(Player* p, int perk);
bool playerIsInStateKO(const Player* p);
bool playerIsInStateKO_BNO(const Player* p);
// Message 71 (a revive reaction): co-op only, nothing alone
void playerReviveReaction(Player* p, bool instant);
// IsActivePlayerObject (a portal's voters: in the scene, active, not leaving)
bool playerIsActivePlayerObject(const Player* p);
// Player.RequestSuckedInSurvivalPortal (message 144: state 88)
void playerRequestSuckedInSurvivalPortal(Player* p, struct SurvivalPortal* portal);
// The game over's lightmote: StartSurvivalGameOver, UpdateSurvivalGameOver (false once it's in), StopSurvivalGameOver
void playerStartSurvivalGameOver(Player* p);
bool playerUpdateSurvivalGameOver(Player* p, float dt, struct SurvivalPortal* portal, Vec3 portalPos);
void playerStopSurvivalGameOver(Player* p);
bool playerIsSurvivalGameOverActive(const Player* p);
// TintedFlashAnimation.SPITOUTSURVIVALPORTAL (SurvivalSpawnInCutsceneAction)
void playerStartSpitOutFlash(Player* p);
// GamePlayerInfo.AddSurvivalCrystals(1, dimension): the host's (that player's save's hero); NULL: nothing
extern void (*gSurvivalCrystalHook)(int playerId, int dimension);

// Game.AwardType: the level complete's award
enum {
	AWARD_MOST_ENEMIES_DEFEATED, AWARD_FINAL_HIT_ON_BOSS, AWARD_MOST_TIME_IN_AIR, AWARD_MOST_TIME_SPRINTING,
	AWARD_MOST_TIME_DODGING, AWARD_MOST_ENEMIES_THROWN, AWARD_MOST_DAMAGE_TAKEN, AWARD_MOST_PICKUPS_COLLECTED,
	AWARD_MOST_TIME_SPENT_MEDITATING, AWARD_MOST_PACIFIST_TEAMMATE, AWARD_MOST_OBJECTS_BROKEN, AWARD_COUNT
};
// GameInfo.CreateLevelCompleteInfo, as the level complete message (74) goes out with it: the award (a random number,
// the valid award nearest it) and its winner (another, the tie-breaker), the hits, the longest streak, the KOs, into
// the scene's levelComplete* fields.
void playersCreateLevelCompleteInfo(Scene* s);
// (scene_test: told of each level complete info as it's made, the players' stats as they were)
extern void (*gLevelCompleteInfoHook)(const Scene* s);
void playerAddSurvivalCrystal(int playerId, int dimension);
// Player.StartReviveFlashFX: the flash over a player healed by a pizza (or revived).
void playerStartReviveFlashFX(Player* p);
