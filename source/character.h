// The game's Character (with what it inherits from Actor2d, AnimatedGameObject and GameObject2d, and its
// RigidBody, DamageTaker, Freezable, ShakableSimple and Pushback parts): what players and enemies share.
// Movement on the ground and in the air, attacking (with homing onto targets), taking hits (hurt,
// knockdown, juggles, freeze frames, pushback and its mirroring), being grabbed and thrown, and dying.
// Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "animdata.h"
#include "vehicle.h"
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
	char     turnAnim[32];        // (first: every character's tick reads its first character)
	float    gravityAcceleration, gravityMaxSpeed, jumpGravityAcceleration;
	bool     ownGravity;          // (its own GravityAcceleration/GravityMaxSpeed: survival's low gravity passes it by)
	float    walkSpeed, walkAcceleration, runSpeed, runAcceleration;
	char     idleAnim[32], runAnim[32];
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
	char     preDeathFXPath[48];   // (its pool's key)
	bool     preDeathFXInheritFlip;
	char     deathFXPath[48];
	bool     ignoreAutoScrollWithoutVehicle; // (autoscroll stages: no scrolling along without a ride)
	uint8_t  vehicleStartingType;            // VehicleType it rides from its reset
	char     vehicleRunStartAnim[32], vehicleRunAnim[32], vehicleRunToIdleAnim[32]; // its runs while riding
	bool     deathFXInheritFlip;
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

// A body's last playfield collision while it stood still (charCollide, during the scene's collision pass): the same
// start, box and settings give the same outcome as long as the scene's static bodies are as they were (the playfield
// never changes), so it's reused instead of being worked out again. Hazards and breakables have one.
// (Its key, then its outcome in the order a hit reads it: the first 64 bytes, two cache lines, unless the collision
// result has to be copied.)
typedef struct StillCollision {
	bool            valid;
	bool            ignoreWalls, boundaryX, boundaryY;
	uint16_t        mask;
	const Scene*    scene;
	uint32_t        staticEpoch; // (Scene.staticEpoch)
	Vec3            start;
	BodyBox         box;
	// its outcome
	Vec3            pos;
	float           floorHeight;
	SceneObject*    pushedAgainst;
	CollisionResult col;
} StillCollision;

// Character.StopGrabReason
enum {
	STOP_GRAB_VICTIM_NORMAL_REACTION, STOP_GRAB_VICTIM_INTERRUPTED, STOP_GRAB_ATTACKER_INTERRUPTED,
	STOP_GRAB_ATTACKER_DISAPPEARED, STOP_GRAB_AUTHORITATIVE_REPLICATION, STOP_GRAB_SIMULTANEOUS_ARBITRATION,
};

// What the concrete character (player or enemy) adds to the shared behaviour.
// An extra layer of boxes (StatueOfTyranny's arms and effect): an animator's attack and vulnerability boxes (when it
// shows), at its own 2D position and facing, its depths about its own Y; after the character's own boxes
typedef struct CharBoxLayer {
	const Animator* anim;
	float           x, y;      // its Position2D
	bool            flipped;
	float           depthY;    // its depth's origin (its object's Position.Y)
	Range           vulnDepth; // its vulnerability boxes' depth, about depthY
} CharBoxLayer;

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
	// Optional: after Character.ApplyPushback (its overrides: RoadkillRodney hops)
	void (*afterApplyPushback)(Character* c, Character* instigator);
	// Optional: true makes IsOnGround true whatever the body says (Buzzer: flying without the playfield, at the bottom)
	bool (*isOnGroundExtra)(const Character* c);
	// Optional: ApplyAttack's override turning some attackers away (unaffected, no result: Tenderizer and Throwables)
	bool (*ignoresAttacker)(const Character* c, const Character* attacker);
	// Its ApplyAttack blocking an attack outright (Metalhead's, under its shield)
	bool (*blocksAttack)(Character* c, const Character* attacker, const DamageInfo* d);
	// Character.OnAttackBlock's additions (an EnforcerShield taking the blow)
	void (*onAttackBlock)(Character* c, Scene* s, const AttackResult* r);
	// Character.CanAlwaysBlock: its shield boxes block even attacks that can't be blocked (a Servibot's)
	bool (*canAlwaysBlock)(const Character* c);
	// Optional: the class's OnAttackOutcome replacing Character's (true: it did; Tenderizer's)
	bool (*replaceAttackOutcome)(Character* c, Scene* s, const AttackResult* r);
	// Optional: GetAttackAnimator and PlayAttackAnimation (the animator an attack plays on: Tenderizer's passenger)
	Animator* (*attackAnimator)(Character* c, const AttackStats* attack);
	// Optional: the animator its own boxes come from instead of its own (a mutated player's mutation, in its states)
	const Animator* (*ownBoxAnimator)(const Character* c);
	bool (*ownBoxFlipped)(const Character* c); // (that animator's own HorizontalFlipped; NULL: the character's)
	// Optional: the class's Position setter adjusting what's set (FootJetpack: its flying height)
	Vec3 (*adjustPosition)(Character* c, Vec3 pos);
	// Optional: after HP changes (FootJetpack: gravity only once dead)
	void (*hpChanged)(Character* c);
	// Optional: the class's HorizontalFlipped setter, before Character's, when it changes (FootBallAndChain's ball)
	void (*onSetFlipped)(Character* c, bool flipped);
	// Optional: its GetVisibilityZone from Character's (Knucklehead's)
	Rect (*visibilityZone)(const Character* c, Rect r);
	// Optional: its GetVisibilityZone when that doesn't depend on Character's (true: *out is it; an ExpandableHazard's
	// row: Character's isn't worked out, every frame, only to be left unused)
	bool (*fixedVisibilityZone)(const Character* c, Rect* out);
	// Optional: GetAttackAnimations's override (true: it set them; Wingnut's dive, by direction)
	bool (*attackAnimations)(const Character* c, const AttackStats* a, const char** anim, const char** loop,
	                         const char** recovery);
	// Optional: Get3DAttackBoxDepth's override (true: it set it; Wingnut's vertical dives)
	bool (*attackBoxDepth)(const Character* c, int i, Range* out);
	// Optional: PlayEquipmentAnimation's override of the name it plays (FootArbalest: a loaded crossbow's)
	const char* (*equipmentAnimName)(const Character* c, const char* name, char* buf, size_t size);
} CharacterVT;

// (Laid out for the Old 3DS's 32-byte cache lines, the object allocated on one: what the frame's passes read of a
// character, an idle or far-off one's too, comes first, in a few lines, its tick's, its collision's and its
// visibility's each in as few as can be; the rest after. On the Old 3DS each line a pass reads of each of a stage's
// hundreds of objects is a miss, most of the passes' cost. The sections below say where the per-frame fields belong.)
struct Character {
	SceneObject        obj;
	const CharacterVT* cvt;
	const CharClass*   cls;
	// Actor2d's FSM
	uint8_t state, previousState, nextState;
	bool    stateChanged;
	bool    canChangeBetweenTicks; // FSM.CanChangeBetweenTicks: a change outside its tick stays "changed" a tick more
	bool    hasEquip;              // (the equipment animator's: below)
	bool    visible, invisibleFromBlinking; // (AnimatedGameObject's)
	float   localTimer;
	float   timeOffGround;         // (Actor2d's)
	float   shadowAnimTime;        // (its ShadowRenderer's blob or reticle animator's time since Reset: drawing only)
	// AnimatedGameObject
	Animator anim;
	// (the per-frame parts of the sections below)
	bool    previouslyOnGround, turningAround; // (Actor2d's)
	bool    canStepHop;            // Character.CanStepHop
	bool    isInvulnerable;        // (DamageTaker's)
	bool    waitingForFreezableFrame; // (Freezable's)
	bool    pbCheckForMirror;      // (Pushback's)
	bool    hasOverrideDecel, displacementEnabled; // (RigidBody's)
	bool    bodyEnabled;
	// (beside bodyEnabled: a disabled body's collision reads only these, one cache line of the many inactive objects)
	bool    hasPendingBodyPos;
	bool    inBodyTest;     // in CollisionManager._cacheNeedTest (its body collisions tested: see sceneTick)
	uint8_t vehicleType;    // VehicleType (riding a board on the autoscroll stages)
	int     hitCount;       // (GameObject2d._hitsProcessed's)
	float   freezeTimer;    // (Freezable's)
	float   shakeTimer;     // (ShakableSimple's)
	float   invulnerabilityTimer;  // (DamageTaker's)
	float   freezeIgnoreTimer;     // (Freezable's)
	float   pbDecelOverrideTimer;  // (Pushback's)
	float   knockdownPostRecoveryIgnoreTimer; // (Taking hits')

	// RigidBody (its position is obj.pos; hasOverrideDecel, displacementEnabled and bodyEnabled above)
	Vec3            speed;
	float           floorHeight;
	CollisionResult col;
	BodyBox         box;
	uint16_t        collisionType, collisionMask;
	bool            collideWithBoundaryX, collideWithBoundaryY, collideWithCameraTop, collideWithCameraBottom;
	bool            ignoreWalls; // RigidBody.IgnoreWalls: the playfield's walls don't stop it (only its floor)
	bool            collideWithNoTiles; // RigidBody.CollideWithTiles NONE: the map's edges don't hold it (its heightmap still does)
	bool            affectedByPassiveSpeed;
	// (col is still's, as charCollide last left both: a still collision needn't copy it again. Anything else that
	// writes col clears it.)
	bool            colIsStill;
	Vec3            previousPos;
	SceneObject*    pushedAgainst;    // the body this one was pushed out of in the last collision step
	StillCollision* still;            // its own, for a body that mostly stands still; or NULL
	Vec3            passiveSpeed;          // RigidBody.PlayfieldPassiveSpeed: moves the body once, then clears
	Vec3            accel, maxSpeed;

	// AnimatedGameObject (its animator, visible and invisibleFromBlinking above)
	Vec3     animOffset;          // AnimationOffset (shakes move the animation, and with it the hitboxes)
	float    scale;               // Character.Scale: its animator's (its boxes too); tossed characters grow toward the screen
	CharVehicle vehicle;          // the ride's animator and effects (vehicle.h; its animator's flags read each tick)
	// The tinted flash over the sprite (_tintedFlashFX; the weapon's always runs the same one alongside)
	TintedFlash         flash;
	// Character._overlayAnimator: a second animator on the character's own set, stopped by every reset (on its set's
	// first animation unless one was played on it). ResumeAnimation (Character's, which only FootMotorcycle calls)
	// starts it where it is, and PlayOverlayAnimation plays one of its animations (an enemy's grab: HoldArms): it then
	// plays, sounds and all (always audible: its IsAudibleOnScreen is never updated), and is drawn just in front of the
	// character (its render priority 1e-5 before the character's).
	Animator overlay;
	Vec3     overlayOffset;       // OverlayAnimationOffset: where the overlay is drawn from the animation's position
	                              // (an enemy's grab sets its GrabOverlayOffset; nothing clears it)
	bool     faceRightOnStart;
	float    animRotation;        // Animator.Rotation, radians (drawing only; Karai's slam victim turns)
	// The equipment animator (an enemy's weapon): it plays alongside, by animation pairs, and adds its
	// attack and vulnerability boxes and its animation events (hasEquip above).
	bool                equipLocked; // (PlayEquipmentAnimation skipped: GeneralTraag without his shield)
	Animator            equip;
	Animator*           ammo;     // FootArbalest's ammo animator: "<equipment animation>Ammo" alongside (NULL: none)
	const LvlEquipPair* equipPairs;
	int                 equipPairCount;
	bool                equipmentVulnerable;

	Scene*             scene;     // for animation events
	const char*        className; // an enemy's GetType().Name (the level object's type: story mode's challenges)

	// RigidBody's rest
	int             cameraMarginOverrideX; // Actor2d.CollisionCameraBoundsOffsetHorizontal when set (-1: the class's)
	Vec3            overrideDecel;
	// A body without playfield collision moves the object only in Actor2d.PostTick (Position = BodyComponent.Position):
	// until then (attack collisions, the state's PostTick) the object stays where it was. Its moved position waits here
	// (hasPendingBodyPos, above).
	Vec3            pendingBodyPos, stalePos;

	// GameObject2d._hitsProcessed (hitCount above)
	HitEvent* hits;               // grows as needed (the game's dictionary keeps every attack it took)
	int      hitCap;

	// DamageTaker (isInvulnerable and invulnerabilityTimer above)
	int   hp, maxHP, minHP;
	const CharBoxLayer* boxLayers; // (its owner's: the statue's)
	int                 boxLayerCount;
	struct Character* hurtOwner; // KrangTorso: its hurts are its owner's (Krang's HP its CurrentHP)
	bool  canBeHurt, invulnerableOnHurt, blinkWhenInvulnerable;
	float blinkAccumulatedTime;

	// Freezable (freezeTimer, freezeIgnoreTimer and waitingForFreezableFrame above)
	bool  canCurrentlyBeFrozen;

	// ShakableSimple (shakeTimer above)
	float shakeAmplitude, shakeHalfCycleLength, shakeHalfCycleTimer, shakeDir;

	// Pushback (pbCheckForMirror and pbDecelOverrideTimer above)
	Vec3       pbDir, pbInitialSpeed, pbLastPosition;
	Impulse    pbImpulse;
	Character* pbInstigator;
	bool       pbIsMirrored, pbWaitFrameForMirror, canBePushedBack, canPushbackBeMirrored;
	float      pbSpeedFactor;

	// Attacking
	const AttackStats* currentAttack;          // CurrentAttack (MeleeAttackStats)
	DamageInfo         currentAttackDamage;    // _currentAttackDamageInfo
	// Its body attack (StartBodyAttack: hits by its "BodyAttackBox" boxes; its damage stays after StopBodyAttack)
	const AttackStats* currentBodyAttack;
	DamageInfo         currentBodyAttackDamage;
	DamageInfo         currentPokeTriggerDamage, currentPokeAttackDamage; // (PokeTriggerBox, PokeAttackBox: horns that always hurt)
	// Another animator whose attack boxes follow its own and its weapon's (Tenderizer's passenger, while shown): its
	// facing and position are only set by its drawing (unflipped at the origin until then)
	const Animator*    boxAnimator;
	bool               boxAnimFlipped;
	float              boxAnimPos[2];
	// A second animator whose vulnerability boxes follow the character's (an EnforcerShield's), at its own place
	// ChromeDome's fist (his boxAnimator): its boxes placed its own way, and his depth moved to theirs as they're read
	bool               boxAnimFirstPerson;
	// ShieldSetup WeakSpots (ChromeDome): hit on a weak spot too, the shield box it also touched doesn't block it
	bool               shieldWeakSpots;
	// Player.GetAttackBox / Get3DAttackBoxDepth: a How To Play player that always hits (HowToPlayAlwaysHit), its attack
	// boxes 480 bigger all round
	bool               attackBoxesInflated;
	const Animator*    vulnAnimator;
	bool               vulnAnimFlipped;
	float              vulnAnimPos[2];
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
	// (knockdownPostRecoveryIgnoreTimer above)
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
	bool               facingLocked; // (Tenderizer.HorizontalFlipped: always as it starts; setting it does nothing)
	float              tossScaleTimer, tossScaleStepCount;
	const char*        renderLayer;       // OverrideRenderPriority's layer name, or NULL for the default
	float              textureFade;       // SetTextureColor's (White * (1 - this): survival's boss fade); drawing only
	uint8_t            animShade[3];      // 255 - Animator.AnimColor's RGB (a cutscene's ColorFade: the final boss's
	                                      // outro); all 0: white, as it is; drawing only
	bool               shadowVisible;     // _shadow.Visible (ToggleShadow); drawing only
	int8_t             canAutoScrollOverride; // CanAutoScrollOverride (-1: none)
} CACHE_ALIGNED;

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
// CollisionManager.TestBodyCollisions for a body that isn't a character's (a pickup's): pushed out of the static
// PLAYFIELD bodies (bumpers, breakables) it moved into from `previous` to `current`; *col gets the corrections
Vec3 charBodyStaticCollisions(Scene* s, BodyBox box, uint16_t collisionMask, Vec3 previous, Vec3 current, CollisionResult* col);
void charPostTick(Character* c, Scene* s, float dt);
// Character.StartBodyAttack / StopBodyAttack
void charStartBodyAttack(Character* c, const AttackStats* a);
void charStopBodyAttack(Character* c);
// Vector3Displacement.CalculateTimeToReachPosition: frame by frame, how long until pos reaches end
float charTimeToReachPosition(float pos, float accel, float speed, float maxSpeed, float end);
// Actor2d.PostTick's last step: the object takes its body's position (see hasPendingBodyPos)
void charSyncBodyPosition(Character* c);
void charUpdateVisibility(Character* c, Scene* s);
Rect charVisibilityZone(const Character* c); // Character.GetVisibilityZone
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
bool charHasCollidedWithPlayfieldOnZ(const Character* c);
// Character.UpdateGrabReaction with keepOwnPlayfieldPassiveSpeed (charUpdateGrabReaction: without)
void charUpdateGrabReactionEx(Character* c, Scene* s, float dt, bool keepOwnPlayfieldPassiveSpeed);
bool charCanCurrentlyBeGrabbed(const Character* c);

// Animation (Character.PlayAnimation picks "<name>flip" when facing left and there is one)
void charPlayAnimation(Character* c, const char* name, bool keepFrame, float speed);
void charPlayAnimationBase(Character* c, const char* name, bool keepFrame, float speed); // Character's own
void charSetAnimationSpeed(Character* c, float speed);
void charSetFlipped(Character* c, bool flipped);   // HorizontalFlipped (switches to/from the flip animations)
void charSetPaused(Character* c, bool paused);
void charSetPosition(Character* c, Vec3 pos);
// Position's setter on a value (the class's adjustments)
Vec3 charAdjustPosition(Character* c, Vec3 pos);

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
// Character.GetVulnerabilityBox(index) asked for directly (Player.Trigger3DActivatorHitbox): past its own animator's boxes,
// its equipment animator's, shown or not (the collision passes count those only while it's shown and vulnerable)
Rect charVulnBoxDirect(const Character* c, int i, bool global);
const char* charVulnBoxName(const Character* c, int i);
const DamageInfo* charAttackBoxDamage(const Character* c, int i);
Range charAttackBoxDepth(const Character* c, int i);
Range charVulnBoxDepth(const Character* c);
Range charVulnBoxDepthAt(const Character* c, int i); // the i-th vulnerability box's (a box layer's: its own)

// Taking hits
// Character.ApplyAttackDirect: a hit without boxes (ground impacts), from `origin`; true if it hurt.
bool charApplyAttackDirect(Character* c, Scene* s, Vec3 origin, const DamageInfo* d, int vulnIndex);
// ParisMath.IntersectSphereHitbox (the box local to its owner's position at, its depth along y)
bool charIntersectSphereHitbox(Vec3 origin, float radius, Vec3 at, Rect box, Range depth);
// Character.ExplodeOnCharacters: the attack on every player (and/or every enemy of the camera block's wave) whose
// vulnerability boxes the sphere touches, each with its own damage (targetType: ATTACK_TARGET_*).
void charExplodeOnCharacters(Scene* s, SceneObject* instigator, const AttackStats* attack, Vec3 origin, float radius,
                             int targetType);
// ...sparing the excluded, with a given damage (NULL: the attack's, generated per hit); returns how many it hit
// (the first maxOut of them in out).
int charExplodeOnCharactersEx(Scene* s, SceneObject* instigator, const AttackStats* attack, Vec3 origin, float radius,
                              int targetType, const SceneObject* const* exclude, int excludeCount, const DamageInfo* dmg,
                              SceneObject** out, int maxOut);
// A row of such explosions one after another, all with the same instigator, attack, targets, exclusion and damage, only
// their origins differing (ExpandableHazard's copies): each one is charExplodeOnCharactersEx's, but until one of them
// lands a hit (nothing they read changes before then) the targets' checks that don't depend on the origin are made
// once, for the row's first. A zeroed row before the first, charExplodeRowEnd after the last.
typedef struct {
	int state; // (0 not begun, 1 its targets made, 2 the plain checks)
} CharExplodeRow;
int charExplodeRowOnCharacters(CharExplodeRow* row, Scene* s, SceneObject* instigator, const AttackStats* attack,
                               Vec3 origin, float radius, int targetType, const SceneObject* const* exclude,
                               int excludeCount, const DamageInfo* dmg, SceneObject** out, int maxOut);
void charExplodeRowEnd(CharExplodeRow* row);
// Character.StartDeath: its death effect (DeathFXPath), if it has one.
SceneObject* charStartDeathFX(Character* c, Scene* s);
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
void charStartPreDeath(Character* c, Scene* s);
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
void charDoCameraCollision(Character* c, Scene* s);
Vec3 charGrabVictimPosition(const Character* c);
bool charIsGrabVictimInRange(const Character* c, const Character* victim);
// The equipment animator (set up after charInit).
void charInitEquipment(Character* c, const AnimSet* set, const LvlEquipPair* pairs, int pairCount);
// Character.PlayEquipmentAnimation (stops the equipment when it has no such animation).
void charPlayEquipmentAnimation(Character* c, const char* name, bool keepFrame, float speed);
// Character.StopEquipmentAnimation (FootArbalest's ammo as well).
void charStopEquipmentAnimation(Character* c);
// Vector3Displacement's speed toward its max speed on one axis (its acceleration, or deceleration past it).
float charUpdateSpeed(float dt, float speed, float accel, float decel, float maxSpeed);
// Animator.TransformBox of a frame's vulnerability box in another animation (global).
Rect charAnimVulnBox(const Character* c, const char* anim, int frame, int index);
// Character.AnimationMessageReceived's throw impacts (Slam, Slammed, Suplex, Suplexed): the camera shakes and
// both sides freeze. Subclasses call it before their own events, as the game's overrides call the base first.
void charOnThrowImpactEvent(Character* c, Scene* s, const char* event);
// StartTintedFlashEffect (optionally setting Interruptible after) and ForceStartTintedFlashEffect.
void charStartTintedFlash(Character* c, const FlashAnim* anim, uint8_t loop);
// SettingsSaveGame.StaticShakingEnabled (Options' Shaking, true by default): off, characters don't shake (hits, blocks,
// grabs), nor does the camera (the host's own switch)
extern bool gCharShakingEnabled;
void charStartTintedFlashUninterruptible(Character* c, const FlashAnim* anim, uint8_t loop);
void charForceStartTintedFlash(Character* c, const FlashAnim* anim, uint8_t loop);
// The weapon's current frame rectangle (GetCurrentFrameRect), flipped with the character.
Rect charEquipFrameRect(const Character* c, bool global);
Vec3 charProjectileSpawnPosition(const Character* c);
Vec3 charProjectileSpawnPositionAt(const Character* c, int anchorIndex); // (GetProjectileSpawnPosition(attack, i)) // GetProjectileSpawnPosition
// AnimatedGameObject.StopAnimation / ResumeAnimation (with the equipment's)
void charStopAnimation(Character* c);
void charResumeAnimation(Character* c);
// Character.PlayOverlayAnimation: the overlay animator on the named animation (from its start with the main animator's
// remaining frame time, or keeping its frame and time), at that speed; stopped when the set has no such animation
void charPlayOverlayAnimation(Character* c, const char* name, bool keepFrame, float speed);
void charSetVisible(Character* c, bool visible); // (Character.Visible's setter)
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
// Character.HurtDirect (DamageTaker's: the health straight down) and DamageInfoEx.GetDamage
void charHurtDirect(Character* c, int damage);
// AnimatedGameObject/Character.AnimationMessageReceived for another animator of its (a player's mutation)
void charOnAnimationEvent(Character* c, const Animator* a, const char* event);
// Character.CurrentKnockdownImpulseScale and SetupPushback (survival's bouncing enemies modifier)
float charKnockdownImpulseScale(const Character* c);
void  charSetupPushback(Character* c);
float charGetDamage(const DamageInfo* d, const Character* victim);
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
void charOnAttackBlock(Character* c, Scene* s, const AttackResult* r);
void charBlockIncomingAttack(Character* c, Scene* s, AttackResult* r);

// GameInfo.IsLowGravity (survival's low gravity modifier): Character.GravityAcceleration, GravityMaxSpeed and
// JumpGravityAcceleration are the low gravity settings then (a class with its own gravity aside: Baxter, FootJetpack,
// KrangTorso, Wingnut)
typedef struct LowGravity {
	bool  active;
	float accel, maxSpeed, jumpAccel;
} LowGravity;
extern LowGravity gLowGravity;
static inline float charGravityAccel(const Character* c)
{
	return gLowGravity.active && !c->cls->ownGravity ? gLowGravity.accel : c->cls->gravityAcceleration;
}
static inline float charGravityMax(const Character* c)
{
	return gLowGravity.active && !c->cls->ownGravity ? gLowGravity.maxSpeed : c->cls->gravityMaxSpeed;
}
static inline float charJumpGravity(const Character* c)
{
	return gLowGravity.active && !c->cls->ownGravity ? gLowGravity.jumpAccel : c->cls->jumpGravityAcceleration;
}
