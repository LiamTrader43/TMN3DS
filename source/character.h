// The game's Character (with what it inherits from Actor2d, AnimatedGameObject and GameObject2d, and its
// RigidBody, DamageTaker, Freezable, ShakableSimple and Pushback parts): what players and enemies share.
// Movement on the ground and in the air, attacking (with homing onto targets), taking hits (hurt,
// knockdown, juggles, freeze frames, pushback and its mirroring), being grabbed and thrown, and dying.
// Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "animdata.h"
#include "combat.h"
#include "physics.h"
#include "scene.h"
#include "tintedflash.h"
#include "../include/level_format.h"

// Character.AttackStates
enum { ATTACK_STATE_NONE, ATTACK_STATE_ANTIC, ATTACK_STATE_DELIVERY, ATTACK_STATE_RECOVERY };
enum { HOMING_NORMAL, HOMING_SUPER };
enum { STEP_CONSTRUCTOR, STEP_TICK, STEP_POSTTICK, STEP_DESTRUCTOR };

#define STATE_NONE 255

// A character class's settings (the game's class-scope properties), for players and enemies alike.
typedef struct {
	float    gravityAcceleration, gravityMaxSpeed, jumpGravityAcceleration;
	float    walkSpeed, walkAcceleration, runSpeed, runAcceleration;
	char     idleAnim[32], runAnim[32], turnAnim[32];
	BodyBox  collisionBox;
	int      cameraMarginX, cameraMarginY;
	Range    vulnerabilityBoxDepth;
	int      maxHP;
	bool     flashOnHurt, shakeOnHurt, canKnockdown, knockdownGrantInvulnerability, canBeGrabbed, canGrab;
	bool     applyPushbackOnKO, canCollideWithCamera, hasPermanentArmor;
	int      knockdownThreshold, juggleHitLimit;
	float    knockdownImpulseScale, knockdownPostRecoveryIgnoreDuration;
	float    pushbackSpeedFactor, hurtDurationFactor, hitSparkWallOffsetZ;
	Impulse  groundHorizontalBounce, groundVerticalBounce, thrownBounceHorizontalBounce, thrownBounceVerticalBounce;
	float    grabReach[2], grabZone[2], grabVictimOffset[2];
	float    preDeathDuration;
	bool     hasPreDeathFX, hasDeathFX;
	char     hurtSound[40], knockdownSound[40], bounceSound[40], deathSound[40], blockSound[40];
	float    height;               // Character.Height (how tall: where things aimed at it land)
} CharClass;

// A hit already taken from an attack (GameObject2d._hitsProcessed: HitEvent / MultiHitEvent).
typedef struct {
	int32_t attackId;
	bool    multi, multiHitInfinite;
	int     multiHitQuantity;
	float   multiHitTimer;
} HitEvent;


typedef struct Character Character;

// Character.StopGrabReason
enum {
	STOP_GRAB_VICTIM_NORMAL_REACTION, STOP_GRAB_VICTIM_INTERRUPTED, STOP_GRAB_ATTACKER_INTERRUPTED,
	STOP_GRAB_ATTACKER_DISAPPEARED, STOP_GRAB_AUTHORITATIVE_REPLICATION, STOP_GRAB_SIMULTANEOUS_ARBITRATION,
};

// What the concrete character (player or enemy) adds to the shared behaviour.
typedef struct {
	void (*runState)(Character* c, Scene* s, uint8_t state, int step, float dt);
	void (*processAttackResult)(Character* c, Scene* s, const AttackResult* r, bool local);
	void (*onAttackAnticEnd)(Character* c, Scene* s);
	void (*onAttackRecoveryStart)(Character* c, Scene* s);
	void (*stopAttack)(Character* c, Scene* s, bool isContinuingAttack);
	bool (*hurt)(Character* c, Scene* s, const DamageInfo* d);
	void (*onAnimationEvent)(Character* c, Scene* s, const char* event);
	void (*wallSplat)(Character* c, Scene* s);
	const char* (*idleAnim)(const Character* c);
	bool (*isInStateKO)(const Character* c);
	bool (*isInStateKnockdown)(const Character* c);
	bool (*isInStateHurt)(const Character* c);
	bool (*canWallSplat)(const Character* c);
	bool (*canBeFrozen)(const Character* c);
	bool (*canCurrentlyDoDamage)(const Character* c);
	bool (*isInSynchronizedAttackAsVictim)(const Character* c);
	// Optional: the class's PlayAnimation override, and its components' tick (after ground detection).
	void (*playAnimation)(Character* c, const char* name, bool keepFrame, float speed);
	void (*tickComponents)(Character* c, float dt);
	// Optional: the class's Paused setter additions (after Character's).
	void (*setPaused)(Character* c, bool paused);
	// Optional: Actor.OnCollision with another body (false lets the body through).
	bool (*onCollision)(Character* c, SceneObject* other);
	// Optional grab overrides (NULL: Character's own).
	bool (*canCurrentlyBeGrabbed)(const Character* c);
	void (*startGrabReaction)(Character* c, Scene* s, Character* attacker);
	void (*stopGrabReaction)(Character* c, Scene* s, int reason);
	void (*stopGrab)(Character* c, Scene* s, int reason);
	// Optional: the class's OnAttackOutcome additions (after Character's).
	void (*onAttackOutcome)(Character* c, Scene* s, const AttackResult* r);
	// Optional: armored on top of Character.IsCurrentlyArmored (BossHenchman: a grudge reaction ready).
	bool (*isArmoredExtra)(const Character* c);
} CharacterVT;

struct Character {
	SceneObject        obj;
	const CharacterVT* cvt;
	const CharClass*   cls;
	Scene*             scene;     // for animation events

	// AnimatedGameObject
	Animator anim;
	bool     visible, invisibleFromBlinking;
	bool     faceRightOnStart;
	Vec3     animOffset;          // AnimationOffset (shakes move the animation, and with it the hitboxes)
	// The equipment animator (an enemy's weapon): it plays alongside, by animation pairs, and adds its
	// attack and vulnerability boxes and its animation events.
	bool                hasEquip;
	Animator            equip;
	const LvlEquipPair* equipPairs;
	int                 equipPairCount;
	bool                equipmentVulnerable;
	// The tinted flash over the sprite (_tintedFlashFX; the weapon's always runs the same one alongside)
	TintedFlash         flash;

	// RigidBody (its position is obj.pos)
	Vec3            speed, accel, maxSpeed;
	bool            hasOverrideDecel;
	Vec3            overrideDecel;
	bool            displacementEnabled;
	Vec3            previousPos;
	float           floorHeight;
	CollisionResult col;
	BodyBox         box;
	bool            bodyEnabled;
	uint16_t        collisionType, collisionMask;
	bool            collideWithBoundaryX, collideWithBoundaryY, collideWithCameraTop, collideWithCameraBottom;
	bool            affectedByPassiveSpeed;
	int             cameraMarginOverrideX; // Actor2d.CollisionCameraBoundsOffsetHorizontal when set (-1: the class's)
	Vec3            passiveSpeed;          // RigidBody.PlayfieldPassiveSpeed: moves the body once, then clears
	SceneObject*    pushedAgainst;    // the body this one was pushed out of in the last collision step

	// Actor2d
	uint8_t state, previousState, nextState;
	bool    stateChanged;
	float   localTimer;
	float   timeOffGround;
	bool    previouslyOnGround;
	bool    turningAround;
	bool    canStepHop;           // Character.CanStepHop

	// GameObject2d._hitsProcessed
	HitEvent* hits;               // grows as needed (the game's dictionary keeps every attack it took)
	int      hitCap;
	int      hitCount;

	// DamageTaker
	int   hp, maxHP, minHP;
	bool  canBeHurt, isInvulnerable, invulnerableOnHurt, blinkWhenInvulnerable;
	float invulnerabilityTimer, blinkAccumulatedTime;

	// Freezable
	float freezeTimer, freezeIgnoreTimer;
	bool  waitingForFreezableFrame, canCurrentlyBeFrozen;

	// ShakableSimple
	float shakeTimer, shakeAmplitude, shakeHalfCycleLength, shakeHalfCycleTimer, shakeDir;

	// Pushback
	Vec3       pbDir, pbInitialSpeed, pbLastPosition;
	Impulse    pbImpulse;
	Character* pbInstigator;
	bool       pbIsMirrored, pbCheckForMirror, pbWaitFrameForMirror, canBePushedBack, canPushbackBeMirrored;
	float      pbDecelOverrideTimer, pbSpeedFactor;

	// Attacking
	const AttackStats* currentAttack;          // CurrentAttack (MeleeAttackStats)
	DamageInfo         currentAttackDamage;    // _currentAttackDamageInfo
	int                attackState;            // ATTACK_STATE_*
	bool               hasAttackLoopTimer;
	float              attackLoopTimer;
	bool               hasHomingTimer[2];
	float              homingTimer[2], homingSpeedY[2];
	Character*         homingTarget[2];
	bool               isArmorActive, hasArmor, hasArmorNoKO;
	bool               canDoDamage;
	bool               wasStateInterrupted;
	float              startingJumpHeight;

	// Taking hits
	AttackResult pendingHit, currentHit, instantaneousHit;
	bool         hasStartedHitReaction, isKnockdownHitPaused;
	int8_t       cameraCollisionsEnabledBeforeHit;  // -1: none
	int          hitsTowardKnockdown, juggleHitCount;
	bool         isWaitingForCollisionUpdate;
	float        hurtDuration;
	bool         hasBounced, hasFinishedLargeBounce, hasSpawnedLandingDust;
	bool         knockdownHasDirection;
	float        knockdownDirection[2];
	float        knockdownPostRecoveryIgnoreTimer;
	bool         checkKnockdownPushbackMirror, waitFrameForKnockdownPushbackMirror;
	bool         hasCustomKnockdownImpulses;
	Impulse      customKnockdownHorizontal, customKnockdownVertical;
	bool         hasPreDeathTimer;
	float        preDeathTimer;
	SceneObject* lastAttacker;

	// Grabs and throws
	Character*         grabInstigator, *grabTarget;
	Character*         syncedReactionInstigator, *syncedReactionTarget;
	bool               syncReactionInstigatorAnim;
	bool               isThrownByOpponent;
	DamageInfo         reactionDamage;
	Impulse            thrownHorizontalImpulse, thrownVerticalImpulse, thrownDepthImpulse;
	float              thrownImpulseFactors[2];
	const AttackStats* thrownAttack, *slammedAttack, *suplexedAttack;
	bool               canBeMovedByClientAttack;
	float              tossScaleTimer, tossScaleStepCount;
	float              scale;             // drawing only (tossed characters grow toward the screen)
	float              animRotation;      // Animator.Rotation, radians (drawing only; Karai's slam victim turns)
	const char*        renderLayer;       // OverrideRenderPriority's layer name, or NULL for the default
	bool               shadowVisible;     // _shadow.Visible (ToggleShadow); drawing only
};

// A character class from the level data (LvlCharClass).
void charClassFromLevel(CharClass* d, const LvlCharClass* s);
// AttackResultEx.GetHitDirection.
int charHitDirection(int reaction, const SceneObject* instigator, const SceneObject* victim, int normalDirection);

// Setup: the character's animation set and class; its body starts as Character.Reset leaves it.
void charInit(Character* c, const CharacterVT* cvt, const CharClass* cls, const AnimSet* set, Scene* s);
// The current state's step (FSM.Tick / PostTick).
void charRunState(Character* c, Scene* s, int step, float dt);
// Character.Reset (with what it inherits).
void charReset(Character* c, Scene* s);

// One frame, in the game's order. charTick is Character.Tick around the concrete class's state tick;
// charCollide is the collision manager's step for this body; charPostTick is Character.PostTick.
void charPreTick(Character* c, Scene* s);
void charTick(Character* c, Scene* s, float dt);
void charCollide(Character* c, Scene* s, float dt);
void charPostTick(Character* c, Scene* s, float dt);
void charUpdateVisibility(Character* c, Scene* s);
void charTickFreezeFrame(Character* c, Scene* s, float dt);

// FSM
void charChangeState(Character* c, Scene* s, uint8_t state);
void charSetState(Character* c, Scene* s, uint8_t state); // FSM.SetState: constructor only
void charSetBodyEnabled(Character* c, Scene* s, bool enabled);

// Queries
static inline int charHValue(const Character* c) { return c->obj.flipped ? -1 : 1; }
bool charOnGround(const Character* c);       // Character.OnGround
bool charIsOnGround(const Character* c);     // Actor2d.IsOnGround
static inline bool charIsDead(const Character* c) { return c->hp <= 0; }
static inline bool charIsFrozen(const Character* c) { return c->freezeTimer > 0; }
static inline bool charIsShaking(const Character* c) { return c->shakeTimer > 0; }
bool charIsFacing(const Character* c, const SceneObject* other);
const char* charAnimName(const Character* c);
bool charAnimIs(const Character* c, const char* name);
bool charHasAnim(const Character* c, const char* name);
bool charIsCurrentlyArmored(const Character* c);
bool charHasCollidedWithPlayfieldOnX(const Character* c);
bool charHasCollidedWithPlayfieldOnY(const Character* c);
bool charCanCurrentlyBeGrabbed(const Character* c);

// Animation (Character.PlayAnimation picks "<name>flip" when facing left and there is one)
void charPlayAnimation(Character* c, const char* name, bool keepFrame, float speed);
void charPlayAnimationBase(Character* c, const char* name, bool keepFrame, float speed); // Character's own
void charSetAnimationSpeed(Character* c, float speed);
void charSetFlipped(Character* c, bool flipped);   // HorizontalFlipped (switches to/from the flip animations)
void charSetPaused(Character* c, bool paused);
void charSetPosition(Character* c, Vec3 pos);

// Facing
void charFace(Character* c, Vec3 pos);
void charFaceObject(Character* c, const SceneObject* o);
void charTurnToFace(Character* c, const SceneObject* target);
void charTurnToFacePosition(Character* c, Vec3 pos);

// Movement helpers
void charStartJump(Character* c, float verticalSpeed, bool isNewJump);
void charResetSpeed(Character* c);        // Displacement.ResetSpeed
void charStartIdleMovement(Character* c); // speed zero, only gravity

// Attacking
void charStartAttack(Character* c, Scene* s, const AttackStats* attack, int homing, bool checkHoming);
bool charSetupHomingTarget(Character* c, Scene* s, const AttackStats* attack, int homing);
bool charUpdateAttack(Character* c, Scene* s, float dt, int homing);
void charStopAttack(Character* c, Scene* s, bool isContinuingAttack);    // Character.StopAttack itself
void charOnAttackAnticEnd(Character* c, Scene* s);
void charOnAttackRecoveryStart(Character* c, Scene* s);
Rect charGetAttackReach(const Character* c, const AttackStats* attack);

// Boxes (CollisionManager)
int  charAttackBoxCount(const Character* c);
Rect charAttackBox(const Character* c, int i);
const char* charAttackBoxName(const Character* c, int i);
int  charVulnBoxCount(const Character* c);
Rect charVulnBox(const Character* c, int i, bool global);
const char* charVulnBoxName(const Character* c, int i);
const DamageInfo* charAttackBoxDamage(const Character* c, int i);
Range charAttackBoxDepth(const Character* c, int i);
Range charVulnBoxDepth(const Character* c);

// Taking hits
// Character.ApplyAttackDirect: a hit without boxes (ground impacts), from `origin`; true if it hurt.
bool charApplyAttackDirect(Character* c, Scene* s, Vec3 origin, const DamageInfo* d, int vulnIndex);
// Character.IsShieldBox
bool charIsShieldBox(const Character* c, int vulnIndex);
AttackResult charApplyAttack(Character* c, Scene* s, Character* attacker, int attackBoxIndex, const DamageInfo* d,
                             int vulnBoxIndex);
void charOnAttackOutcome(Character* c, Scene* s, const AttackResult* r);
void charFilterVulnerabilityHits(Character* c, const DamageInfo* d, int* boxes, int count);
bool charHurt(Character* c, Scene* s, const DamageInfo* d);     // Character.Hurt (DamageTaker)
void charProcessAttackResult(Character* c, Scene* s, const AttackResult* r, bool local); // Character's own part
bool charStartFreeze(Character* c, float duration, bool forced);
void charStopFreeze(Character* c);
void charStartShake(Character* c, float duration, float frequency, float amplitude);
void charTickFreezable(Character* c, float dt); // Freezable.Tick (for freezable projectiles)
// IFreezable: a character, or one of the projectiles that can be frozen (Splinter's and Karai's clones).
bool charObjectIsFreezable(const SceneObject* o);
void charStopShake(Character* c);
void charStartNormalHit(Character* c, Scene* s, bool isInstantaneous);
void charUpdateNormalHit(Character* c, Scene* s, float dt);
void charStopNormalHit(Character* c, bool isInstantaneous);
void charStartKnockdownHit(Character* c, Scene* s);
void charUpdateKnockdownHit(Character* c, Scene* s, float dt);
void charPostUpdateKnockdownHit(Character* c, Scene* s, float dt);
void charStopKnockdownHit(Character* c);
void charStartKnockdownBounce(Character* c, Scene* s, bool useFactor);
void charInitializePushback(Character* c, Impulse impulse, Vec3 normal);
void charApplyPushback(Character* c, Character* instigator);
void charDie(Character* c);
void charRevive(Character* c);
void charStartPreDeath(Character* c);
bool charUpdatePreDeath(Character* c, float dt);
void charRegisterHit(Character* c);
void charAddHitToProcessed(Character* c, const DamageInfo* d);
void charEnableFallOffBottomIfKO(Character* c);
float charCurrentJumpHeight(const Character* c);

// Grabs and throws (Character's parts)
void charStartWallSplat(Character* c);
bool charUpdateWallSplat(Character* c, float dt);
void charEndWallSplat(Character* c);
void charApplyThrownImpulse(Character* c);
void charStartThrownBounce(Character* c, Scene* s);
void charStopThrown(Character* c);
void charUpdateGrabReaction(Character* c, Scene* s, float dt);
void charStartSyncedAnimSync(Character* c);
void charUpdateSyncedAnimSync(Character* c, Character* instigator, float dt);
void charRepositionOutsideWalls(Character* c, Scene* s);
Vec3 charGrabVictimPosition(const Character* c);
bool charIsGrabVictimInRange(const Character* c, const Character* victim);
// The equipment animator (set up after charInit).
void charInitEquipment(Character* c, const AnimSet* set, const LvlEquipPair* pairs, int pairCount);
// Character.PlayEquipmentAnimation (stops the equipment when it has no such animation).
void charPlayEquipmentAnimation(Character* c, const char* name, bool keepFrame, float speed);
// Animator.TransformBox of a frame's vulnerability box in another animation (global).
Rect charAnimVulnBox(const Character* c, const char* anim, int frame, int index);
// Character.AnimationMessageReceived's throw impacts (Slam, Slammed, Suplex, Suplexed): the camera shakes and
// both sides freeze. Subclasses call it before their own events, as the game's overrides call the base first.
void charOnThrowImpactEvent(Character* c, Scene* s, const char* event);
// StartTintedFlashEffect (optionally setting Interruptible after) and ForceStartTintedFlashEffect.
void charStartTintedFlash(Character* c, const FlashAnim* anim, uint8_t loop);
void charStartTintedFlashUninterruptible(Character* c, const FlashAnim* anim, uint8_t loop);
void charForceStartTintedFlash(Character* c, const FlashAnim* anim, uint8_t loop);
// The weapon's current frame rectangle (GetCurrentFrameRect), flipped with the character.
Rect charEquipFrameRect(const Character* c, bool global);
Vec3 charProjectileSpawnPosition(const Character* c);
Vec3 charProjectileSpawnPositionAt(const Character* c, int anchorIndex); // (GetProjectileSpawnPosition(attack, i)) // GetProjectileSpawnPosition
// AnimatedGameObject.StopAnimation / ResumeAnimation (with the equipment's)
void charStopAnimation(Character* c);
void charResumeAnimation(Character* c);
// The virtual grab calls (the class's override, else Character's).
bool charCanCurrentlyBeGrabbed(const Character* c);
void charStartGrabReactionV(Character* c, Scene* s, Character* attacker);
void charStopGrabReactionV(Character* c, Scene* s, int reason);
void charStopGrabV(Character* c, Scene* s, int reason);
// Character's own versions (overrides call them as base).
bool charBaseCanCurrentlyBeGrabbed(const Character* c);
bool charStartGrab(Character* c, Scene* s);
void charStopGrab(Character* c, Scene* s, int reason);
void charStartGrabReaction(Character* c, Scene* s, Character* attacker);
void charStopGrabReaction(Character* c, Scene* s, int reason);
void charStartThrown(Character* c, Scene* s, Character* instigator, Vec3 startPosition, float dir, Impulse horizontal,
                     Impulse vertical, const float impulseFactors[2], Impulse depth, const DamageInfo* throwDamage);
void charUpdateThrown(Character* c, Scene* s, float dt);
bool charStartSlammed(Character* c, Scene* s, const DamageInfo* slamDamage);
bool charUpdateSlammed(Character* c, Scene* s, float dt);
void charStopSlammed(Character* c, Scene* s);
bool charStartTossed(Character* c);
bool charUpdateTossed(Character* c, Scene* s, float dt);
void charStopTossed(Character* c);
void charStartSuplexed(Character* c, float dir, const DamageInfo* suplexDamage);
bool charUpdateSuplexed(Character* c, Scene* s, float dt);
void charStopSuplexed(Character* c);
bool charDetectStep(const Character* c, const Scene* s, float* stepHeight);
void charBlockIncomingAttack(Character* c, Scene* s, AttackResult* r);
