// On-disk layout of TMN3DS characters.bin (tools/pack_characters.py): the playable characters' movement
// and attack values from their actor templates and the game's attack list, and the game settings they
// use. Little-endian.
#pragma once
#include <stdint.h>

#define TCHR_MAGIC   0x52484354u /* "TCHR" */
#define TCHR_VERSION 5

enum {
	TCHR_KIND_BASE  = 0,
	TCHR_KIND_MONDO = 1, // skateboard: wall jump, air dodge, own decelerations, skate underlay animations
	TCHR_KIND_KARAI = 2, // resets her action timer when an animation signals Landed
};

// GameSettings values used by player movement and attacks.
typedef struct {
	float jumpImpulse, jumpPeakRequiredSpeed, jumpMoveAcceleration;
	float sprintMaxVerticalSpeed, sprintDigitalDoubleTapTime, sprintAnalogDoubleTapTime, sprintAnalogFlickTime;
	float sprintMinimumDuration;
	float superJumpImpulseSprint, superJumpImpulseDoubleTapMin, superJumpImpulseDoubleTapMax, superJumpDoubleTapTime;
	float idleWaitInitialDelayMin, idleWaitInitialDelayMax, idleWaitDelayMin, idleWaitDelayMax;
	float idleWaitConsecutiveDelayAdd;
	float inputBackBufferDuration;
	float maxHopStepSize;        // how high a step a player hops onto when walking into it
	uint8_t sprintOnAnalogFlick; // the player's settings option; the game's default
	uint8_t reserved[3];
	// Dodges
	float backflipSpeed, backflipAcceleration, backflipDeceleration;
	float roundOffSpeed, roundOffAcceleration, roundOffDeceleration;
	float rollSpeed, rollAcceleration, rollDeceleration;
	// Attacks
	float slidingKickImpulse[2];  // speed, deceleration
	float slidingKickDeceleration;
	float diveKickInitialVerticalSpeed;
	float risingKickHeight;
	float risingKickHorizontalImpulse[2];
	float heavyAttackHoldButtonDuration, heavyAttackTriggerDelay;
	float somersaultGravityAcceleration, somersaultGravityMaxSpeed;
	int32_t somersaultAttackMax;
} TchrSettings;

// The player's attack slots (the Player class's attack fields).
enum {
	TCHR_ATTACK_STATIONARY1, TCHR_ATTACK_STATIONARY2, TCHR_ATTACK_STATIONARY3, TCHR_ATTACK_STATIONARY4,
	TCHR_ATTACK_STATIONARY_FINISHER,
	TCHR_ATTACK_MOVING1, TCHR_ATTACK_MOVING2, TCHR_ATTACK_MOVING3, TCHR_ATTACK_MOVING4, TCHR_ATTACK_MOVING_FINISHER,
	TCHR_ATTACK_AERIAL1, TCHR_ATTACK_AERIAL2, TCHR_ATTACK_AERIAL3, TCHR_ATTACK_AERIAL_FINISHER,
	TCHR_ATTACK_BACK_KICK, TCHR_ATTACK_SHOULDER_BASH, TCHR_ATTACK_SPECIAL,
	TCHR_ATTACK_HEAVY_SWING, TCHR_ATTACK_HEAVY_SWING_SECOND, TCHR_ATTACK_HEAVY_SWING_CHARGED,
	TCHR_ATTACK_HEAVY_SWING_SECOND_CHARGED,
	TCHR_ATTACK_DIVE_KICK, TCHR_ATTACK_SUPER_DIVE_KICK, TCHR_ATTACK_RISING_KICK, TCHR_ATTACK_FLYING_KICK,
	TCHR_ATTACK_SUPER_FLYING_KICK, TCHR_ATTACK_FLYING_GUILLOTINE, TCHR_ATTACK_SOMERSAULT, TCHR_ATTACK_SLIDING_KICK,
	TCHR_ATTACK_WHIRLWIND, // (the Whirlwind status effect's attack, PlayerWhirlwind)
	TCHR_ATTACK_HOMERUN, TCHR_ATTACK_SANDWICH, TCHR_ATTACK_TUBULAR_SPIN, // (the co-op attacks)
	TCHR_ATTACK_COUNT
};

enum {
	TCHR_ATTACK_PRESENT                 = 1 << 0, // the slot has an attack
	TCHR_ATTACK_KEEP_SPEED_DURING_ANTIC = 1 << 1,
	TCHR_ATTACK_JUMP_CANCELLABLE        = 1 << 2,
	TCHR_ATTACK_CANCELABLE              = 1 << 3,
	TCHR_ATTACK_USES_NINJA_POWER        = 1 << 4,
	TCHR_ATTACK_DISPLACEMENT_STOP_ON_IMPACT = 1 << 5,
	TCHR_ATTACK_KNOCKDOWN               = 1 << 6,
};

#define TCHR_NO_STATE 255

// One attack (PlayerAttackStats).
typedef struct {
	char    name[40];
	char    anim[40], animLoop[40], animRecovery[40];
	float   displacement[2];        // impulse when the attack connects with its delivery: speed, deceleration
	float   homingRadius, homingLength;
	float   damage, freezeDuration, hurtDuration;
	float   pushbackImpulse[2];
	float   depth[2];
	uint16_t flags;                 // TCHR_ATTACK_*
	uint8_t nextMovingState;        // FSM state a combo continues into while moving / standing (TCHR_NO_STATE)
	uint8_t nextStationaryState;
} TchrAttack;

typedef struct {
	char     name[16];
	char     animSet[64];        // .anm path relative to the data root
	char     idleAnim[16], runAnim[16], turnAnim[16];
	float    walkSpeed, runSpeed, movementSpeedMultiplier;
	float    walkAcceleration[2], walkDeceleration[2], runAcceleration[2], runDeceleration[2];
	float    sprintDeceleration, gravityAcceleration, gravityMaxSpeed, jumpGravityAcceleration;
	int16_t  collisionRect[4];   // x, y, w, h around the position
	int16_t  cameraMarginX, cameraMarginY;
	uint8_t  canDoubleJump;
	uint8_t  kind;               // TCHR_KIND_*
	uint8_t  hasFlyingGuillotine;
	uint8_t  canAerialBackflip;
	float    wallJumpHorizontalImpulse, wallJumpVerticalImpulse, wallJumpMovementDelay;
	float    nearWallOrCameraDistance;
	// Attack values
	float    diveKickMinHeight, superDiveKickMinHeight, flyingGuillotineMinHeight;
	float    slidingKickLoopDuration;
	float    flyingKickImpulse[2], superFlyingKickImpulse[2], aerialBackflipImpulse[2];
	float    diveKickGravity, flyingGuillotineGravityAcceleration, risingKickVerticalAcceleration;
	float    heavySwingChargingDuration;
	char     heavySwingChargingAnim[24];
	TchrAttack attacks[TCHR_ATTACK_COUNT];
} TchrCharacter;

typedef struct {
	uint32_t     magic;
	uint16_t     version;
	uint16_t     count;          // TchrCharacter[count] follow
	TchrSettings settings;
} TchrHeader;

_Static_assert(sizeof(TchrSettings) == 164, "TchrSettings layout");
_Static_assert(sizeof(TchrAttack) == 208, "TchrAttack layout");
_Static_assert(sizeof(TchrCharacter) == 300 + 208 * TCHR_ATTACK_COUNT, "TchrCharacter layout");
_Static_assert(sizeof(TchrHeader) == 172, "TchrHeader layout");
