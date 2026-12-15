// The game's enemies: Enemy, EnemySpawn (how each enemy enters the fight and its combat AI around the
// players' combat rings) and the Foot clan subclasses on the first stage. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "character.h"
#include "combatring.h"
#include "../include/level_format.h"

// The game's FSM state numbers (Enemy, then EnemySpawn, then FootKatana).
enum {
	ENEMY_IDLE, ENEMY_KNOCKDOWN_FALL, ENEMY_GET_UP, ENEMY_LAND, ENEMY_FALL, ENEMY_THROWN, ENEMY_SLAMMED,
	ENEMY_CUSTOM_SLAMMED, ENEMY_TOSSED, ENEMY_SUPLEXED, ENEMY_GRAB_REACTION, ENEMY_HURT, ENEMY_WALL_SPLAT, ENEMY_SLIP,
	ENEMY_JUMP, ENEMY_KO, ENEMY_SUCK_IN_PORTAL, ENEMY_GRAB_REACTION_PUSH_AWAY,
	ENEMY_INACTIVE, ENEMY_RUN_IN, ENEMY_WALK_IN_DOWNWARDS, ENEMY_JUMP_KICK, ENEMY_GROUND_POUND, ENEMY_PENDING,
	ENEMY_ROAMING, ENEMY_SEEKING, ENEMY_SCATTER, ENEMY_GRAB, ENEMY_GRAB_REMOTE, ENEMY_KNOCKDOWN_FALL_NO_HIT,
	ENEMY_ATTACK_DEFAULT, ENEMY_ATTACK2, ENEMY_ATTACK_FINISHER, ENEMY_COUNTER_ATTACK, ENEMY_QUICK_MELEE_ATTACK,
	ENEMY_BLOCKING, ENEMY_RETREATING, ENEMY_JUMP_TO_POSITION, ENEMY_APPEAR, ENEMY_FALL_BLIMP,
	ENEMY_KATANA_MOVE_TO_JUMP, ENEMY_KATANA_JUMP_STAB, ENEMY_KATANA_JUMP_STAB_LANDING,
};

// EnemySpawn's spawn FSM
enum { SPAWN_WAIT_FOR_CAMBLOCK, SPAWN_START_CAMBLOCK, SPAWN_WAITING_TO_SPAWN, SPAWN_SPAWNING, SPAWN_COMBAT, SPAWN_DESPAWNING };

struct Player;
struct Enemy;
// Enemy.CanBeGroundHitByDiveKick
bool enemyCanBeGroundHitByDiveKick(const struct Enemy* e);
// Enemy.CanBeVacuumTarget (and EnemySpawn's)
bool enemyCanBeVacuumTarget(const struct Enemy* e);
// Zorax.IsShieldActive / TriceratonEnforcer.IsShieldActive (false for anyone else)
bool enemyIsShieldActive(const struct Enemy* e);

// What the players' super flying kicks do to an enemy they catch.
bool enemyIsInStateKO(const struct Enemy* e);
// Survival: Enemy.SetRank (message 139), IsKO (dead), Kill (CleanupAfterArena's), the rank overlays' sets
void enemySetRank(struct Enemy* e, Scene* s, int rank);
bool enemyIsKO(const struct Enemy* e);
void enemyKill(struct Enemy* e, Scene* s);
// The rank overlay's animator following the enemy's (Enemy.PlayAnimation / StopAnimation / ResumeAnimation: drawing only)
void enemyRankOverlayPlay(struct Enemy* e, const char* name, bool keepFrame, float speed);
// Knucklehead's drop shadow (drawing): pinned to its floor in its drop states, Dropactive's frame (-1: its own) while it
// warns and rises; false for anything else
bool enemyKnuckleheadShadow(const struct Enemy* e, bool* pinned, int* overrideAnim);
// The Statue of Tyranny's own shadow shown (true for anything else)
bool enemyStatueBodyShadow(const struct Enemy* e);
void enemyRankOverlayStop(struct Enemy* e);
void enemyRankOverlayResume(struct Enemy* e);
// (the overlay sets by path: the host loads them; NULL: none)
extern const AnimSet* (*gEnemyRankOverlayLoader)(const char* path);
bool enemyIsInStateKnockdown(const struct Enemy* e);
void enemyPauseKnockdownHit(struct Enemy* e);   // Character.PauseKnockdownHit (offline)
void enemyResetKnockdownHit(struct Enemy* e);   // Character.ResetKnockdownHit
void enemyForceKnockdown(struct Enemy* e, Scene* s);
void enemyPlayAnimation(struct Enemy* e, const char* anim);
const char* enemyHitstunAnim(const struct Enemy* e);
const char* enemyKnockdownAscendingAnim(const struct Enemy* e);
const char* enemyIdleAnim(const struct Enemy* e); // Character.IdleAnim (the property: its class's, not GetIdleAnim)
// Enemy.FakeHit / FakeHurt / FakeDizzy: counted as a hit by the player (combo, maybe ninja power) without damage;
// FakeHurt and FakeDizzy also play the hit (or dizzy) animation and face the player.
void enemyFakeHit(struct Enemy* e, struct Player* instigator, bool increaseNP);
void enemyFakeHurt(struct Enemy* e, struct Player* instigator, float hurtDuration, bool increaseNP);
void enemyFakeDizzy(struct Enemy* e, struct Player* instigator, float hurtDuration, bool increaseNP);

typedef struct Enemy {
	Character       c;
	const LvlEnemy* data;
	CharClass       cls;
	const AttackStats* defaultAttack, *attack2, *attackFinisher, *jumpKickAttack, *groundPoundAttack, *counterPunchAttack,
	                 *meleeAttack;

	// EnemySpawn's spawn FSM
	uint8_t spawnState, spawnPreviousState;
	bool    spawnChanged;

	// Enemy
	bool            hasSeekDestination;
	float           seekDestination[2];
	bool            hasDirOverrideX, hasDirOverrideY;
	float           dirOverrideX, dirOverrideY;
	float           lastDistToSeekDestSqr;
	float           alwaysFaceTargetDistSqr;
	float           attackCooldownTimer;
	Rect            currentAttackReach;
	CombatRingSlot* slot;
	bool            wantsToReleaseCurrentSlot;
	struct Player*  target;
	bool            hasEnteredCombat, isActiveInWave, canAttack, canMove;
	float           avoidCounterNoticeDelay, avoidCounterIgnoreDelay;
	int             slamDeathFrameId;
	int             deathFlashState;
	struct Player*  koInstigator;
	SceneObject*    insideBumper;
	float           jumpDir[2];

	// EnemySpawn
	bool  isWaitingToBlink;
	float combatRingUpdateTimer;
	bool  preferGrabSlot;
	float distanceCheckTimer;
	int   consecutiveAttackCount;
	bool  hasLastMovementDir;
	float lastMovementDir[2];
	bool  strictlyWaitToSeekAgain;
	bool  hasQuickMeleeReach;
	Rect  quickMeleeReach;
	bool  wantsToQuickMelee, shouldTryToAttackAtSeekDestination, hasTriedToJumpKick, hasFinishedRunInJumpKick;
	bool  hasTriedToCounterAttack, hasTriedOpportunityAttack, isSeekingBuzzPosition, isSeekingBuzzPositionToAttack;
	bool  hasReachedBuzzPosition, isRunInAttack, clientGetLocalSeekPosition;
	bool  wantsToInterruptHurtToAttack; // FootAxe: armored through this hurt, to attack right after
	struct SpawnCoordinator* coordinator; // EnemySpawn._spawnCoordinator (the scenery it spawns through)
	int   despawnStrategy;
	int   strategy;                                                    // Strategy (spawners set it)
	int   trigger;                                                     // Trigger (a blimp's riders: Custom)
	float desiredKiteHeight;                                           // _desiredKiteHeight (KiteIn: where it lets go)
	const AttackStats* kiteAttack;                                    // _kiteAttack (KiteIn: the kite let go)
	struct BlimpState* blimp;                                          // FootBlimp's own (blimp.inl)
	struct MouserModel3State* mm3;                                     // MouserModel3's own (mousermodel3.inl)
	struct EnforcerShield* shield;                                     // TriceratonEnforcer's and Zorax's (triceraton.inl)
	struct VacuumPortal* portal;                                       // _vaccuumPortal: the one sucking it in
	bool               hasShadowOff;                                   // HasShadow set false (a MouserFactory's mousers)
	// Servibot: its shot, its blocking, how long it stays flipped over, its teleport's timer
	const AttackStats* sbShootAttack;
	bool               sbCanAlwaysBlock, sbHasTeleportTimer;
	float              sbVulnerabilityTimer, sbTeleportTimer;
	// Triceraton: a stampede's charge (Zorax's), and whether its charge has come on screen yet
	bool               triWasStampedeCharge, triIsStampedeCharge, triDespawnAfterStampede, triChargeEnteredScreen;
	// StoneWarrior: charging in from off screen; StoneWarriorGrenadier/FootDynamite: their throw, and whether it's gone
	bool               swIsRunInCharge, swHasThrown;
	// Teleporter (StoneWarrior's, Triceraton's: survival, rank 2 and up): its timer (_teleportTimer, set at Reset), the
	// wait's, its states' done flags
	bool               teleHasTimer, teleOutDone, teleWaitDone;
	float              teleTimer, teleWaitTimer;
	const AttackStats* swThrowAttack;
	bool               triCanSpawnShield;                              // TriceratonEnforcer: its shield's to come
	// FootArbalest: out of bolts until it reloads; its ammo animator
	bool               mustReload;
	bool               hasAttackMissed; // FootGuandao: its swing hasn't hit anything (yet)
	bool               hasTeleportTimer; // FootElite: _teleportTimer (set: it vanishes once it runs out)
	float              teleportTimer;
	Animator           ammoAnim;
	// FootThrower: the object it carries
	struct Projectile* throwable;
	bool               isPendingObjectDrop;
	const AttackStats* throwAttack;
	// FootBlocking: a block held for a while (RunInBlockAndWait)
	bool               hasForcedBlockTimer;
	float              forcedBlockTimer;
	// FootKatana: the jump stab
	const AttackStats* jumpStabAttack, *jumpStabAttackStrategy;
	float              jumpStabAttackTarget[2];
	bool               isDoingJumpStabForSpawnStrategy;
	float jumpToPositionAngleHorizontal, jumpToPositionAngleVertical;
	// A boss's own state (boss.inl; NULL for others)
	struct BossState* boss;
	// Mona's and Karai's slams (Enemy.StateCustomSlammed): the thrower says when it's done, or to fall down
	bool              isCustomSlammedDone, shouldCustomSlammedDoKnockdown;
	bool              applyReactionDamageOnKnockdownBounce; // the slam's damage lands with the fall
	// RoadkillRodney: its wander spot (GroupHorizontalWanderUser), its lasso grab, and the rope it draws
	const AttackStats* specialAttack;
	const AttackStats* specialAttack2; // (RoadkillRodneyTurbo's grenade drop; RoadkillRodneySurvival's rank 2 one)
	const AttackStats* specialAttack3; // (a stampeding rat's; RoadkillRodneySurvival's rank 3 grenade drop)
	const AttackStats* specialAttack4; // (Triceraton's and Zorax's poke trigger)
	bool               selectNewWanderSpot, wanderHasToken;
	int                wanderSide, wanderHeight;
	float              wanderStart[2], wanderDest[2];
	bool               hasIntendedLassoLength, hasLassoBox;
	float              intendedLassoLength, snapToPositionY, snapToPositionDir;
	bool               isDoingRunInAttack; // FootWhip: its whip as a run-in attack (no token needed)
	int                shotsFired;         // FootBow: shots fired so far
	// JumperGrabber (Mouser, MotherMouser, Rat): its jump attack, its charge, its hop in; MotherMouser: its mousers
	Range              attackDistSqr;
	float              attackBiteDistSqr, chargeMinDistSqr, chargeBiteJumpMinDistSqr, hopInInitialPositionX;
	Vec3               targetJumpAttackPos;
	bool               isBiteGrabImmediateFromSpawn, hopInInitialFacingRight, seekDestinationResetOnLand;
	bool               isRunInCharge, hasDoneRunInCharge;
	struct Enemy*      creator;            // GameObject2d.Creator: the mother mouser that spat it out
	float              spawnTimer;
	int                mousersLeftToSpawn, spawnedMouserCount, lifetimeSpawnedMouserCount;
	struct Enemy*      spawnedMousers[8];
	// PizzaMonster: its ground animator (it appears and disappears through it; where and how it was last played),
	// dazed once it lands, how long it's been seeking under the ground
	Animator           pmGround;
	bool               pmGroundFlipped, pmStunned;
	Vec3               pmGroundPos;
	float              pmTimeSpentSeeking;
	// Rat: its Rat King, and a stampede's (LocallyControlled: not one of the king's own rats)
	struct Enemy*      ratOwner;
	bool               locallyControlled;
	// Knucklehead: its roamer (its own allocation), its drops so far
	struct LargeRoamer* roamer;
	int                dropCounter;
	// KrangTorso: its owner (Krang), its tornado's orbit, its hover, the height it eases to, its grudge, its slant
	struct Enemy*      ktOwner;
	bool               ktIsReadyToFuse, ktOrbitDirection, ktWantsToTornado, ktWantsToFuse;
	float              ktOrbitOrigin[2], ktOrbitAngle, ktOrbitRadius, ktHoverTimer, ktSeekAngleOffset;
	float              ktDesiredHeightEnd, ktDesiredHeightStart, ktDesiredHeightTime, ktDesiredHeightDuration;
	int                ktGrudgeHitCount;
	bool               spearDelayRunInGravity; // FootSpear: its run-in charge over a pit, without gravity until past it
	float              grenadeDropTimer;   // RoadkillRodneyTurbo: time until its next grenades
	Rect               lassoBox;
	Animator           lasso;            // LassoObject (drawing only): its tiles, flipped, or ending in a tip
	int                lassoTileWidth, lassoTileCount;
	bool               lassoMiss, lassoFlipped;
	float              lassoX, lassoY, lassoZ;
	// FootMotorcycle: its rides (faster each time), its screen-edge warning (WarningIcon), its rider
	bool               isFirstAttack;
	float              currentExtraAttackSpeed, currentCooldownSpeedFactor, spawnDelayedRider;
	Animator           warning;
	// Buzzer: its bobbing, its reach (a player under it), its U-turn; BuzzerLaser: its burst of shots
	float              buzzerAccumulatedTime;
	Rect               buzzerReach;
	uint8_t            uturnState;
	Vec3               uturnReverseStartPosition, uturnReverseResumePosition;
	float              uturnReverseDirection, uturnStateTimer;
	bool               hasProjectileTimer;
	float              projectileTimer;
	int                projectileCounter;
	// FootJetpack: its seek's swerve, its idle orbit, its hover (its reach: buzzerReach)
	float              seekAngleOffset;
	bool               shouldResetIdleOrbit, idleOrbitDirection, isKnockdownFallDone;
	float              idleOrigin[2];
	float              idleOrbitAngle, idleOrbitRadius, hoverTimer;
	// Enemy.AttackCooldownOverride, AttackCooldownInitialOverride
	bool               hasAttackCooldownOverride, hasAttackCooldownInitialOverride;
	float              attackCooldownOverride, attackCooldownInitialOverride;
	// Enemy.HowToPlay*: a How To Play sequence's enemy (whether it attacks, moves; pulled to the player)
	bool               htpActive, htpCanAttack, htpMagnetized, htpCanMove;
	bool               htpPerformedAttack; // FootDynamite._performedHowToPlayAttack
	// Enemy._dizzyFX: the stars drawn at the "Dizzy" anchor of the frames that have one (drawing only)
	Animator          dizzyFX;
	bool              hasDizzyFX;
	// Survival: its rank (Enemy.Rank: 0 none, 1..3), its palette now (CurrentAnimationTextureID: a rank's), its rank's
	// overlay (its armor: drawing), whether it can blow up (CanBeExplodingEnemy)
	int               rank;
	int               paletteIndex;
	const AnimSet*    rankOverlaySet;
	int               rankOverlayPalette;
	Animator          rankOverlay;      // (its OverlayComponent's animator: the enemy's animations by name, drawing only)
	bool              canBeExplodingEnemy;
} Enemy;

// The dizzy stars' animation set (FX\Dizzy\Dizzy), for the enemies set up after this (NULL: none).
void enemySetDizzySet(const AnimSet* set);
// The warning icon's animation set (HUD\Warning\Warning: FootMotorcycle's warning; its timing matters).
void enemySetWarningSet(const AnimSet* set);

// Bosses (Boss, BossHenchman, Bebop): set up after enemyInit with the level's boss record and the animation set of
// its blast effect (NULL to skip that drawing-only effect). Summons come from the level's groups.
struct LevelGroups;
void enemyInitBoss(Enemy* e, const LvlBoss* data, const AnimSet* blastFXSet, const AttackList* attacks);
// GameObject2d.Despawn (EnemySpawn's: inactive, and despawning)
void enemyDespawn(Enemy* e, Scene* s);
// The How To Play's enemies: HowToPlaySequence.StartWave's settings (no attack cooldowns, whether it attacks and
// moves, its health), MagnetizeForHowToPlay, Despawn(JumpAway)
void enemySetHowToPlay(Enemy* e, bool canAttack, bool canMove, int hp);
void enemyMagnetizeForHowToPlay(Enemy* e, Scene* s);
void enemyDespawnJumpAway(Enemy* e, Scene* s);
// A boss's attacks, every one its data names (up to ENEMY_MAX_BOSS_ATTACKS, some NULL; 0 for other enemies): what it
// can shoot, for preloading.
#define ENEMY_MAX_BOSS_ATTACKS 40
int enemyBossAttacks(const Enemy* e, const AttackList* attacks, const AttackStats** out);
// Message 25 to a projectile's owner: one of its projectiles hit (Rocksteady's grenades make it want to taunt).
struct Projectile;
void enemyOnProjectileHit(Enemy* e, const struct Projectile* p, const AttackResult* r);
void enemyFreeBoss(Enemy* e); // (and a Knucklehead's roamer)
void enemySetBossGroups(const struct LevelGroups* groups);
bool enemyIsBoss(const Enemy* e);
// Character.HurtDirect (SuperShredder's: nothing under his mutagen; the Paradox Shredder's burst counts it)
void enemyHurtDirect(Enemy* e, int damage);
// An EnemySpawn (with its spawn FSM): not a boss, not a FootBlimp
bool enemyHasSpawnFSM(const Enemy* e);
// Enemy.FaceInstigatorOnHit: hit, it turns to its hitter (not Wingnut)
bool enemyFaceInstigatorOnHit(const Enemy* e);
// Enemy.CanUseKOHitVFX: its knockout spark (not FootMotorcycle's)
bool enemyCanUseKOHitVFX(const struct Enemy* e);
// The boss bar: whether the boss has started (its intro over: message 80's Started), and its name on the bar.
bool enemyBossHUDStarted(const Enemy* e);
bool enemyBossHUDGaugeHidden(const Enemy* e); // (Krang.StateKO, 2 s on: message 80, GaugeHide)
void enemyBossHideHUDGauge(Enemy* e);          // (message 80, GaugeHide: its bar hidden; drawing only)
const char* enemyBossHUDName(const Enemy* e);
// Bebop's blast effect, drawn at his first anchor while it plays (NULL otherwise).
const Animator* enemyBossOverlay(const Enemy* e);
// Where the boss overlay is drawn when the boss places it itself (Wingnut's effect: its screen position and flips)
bool enemyBossOverlayPlacement(const Enemy* e, float* x, float* y, bool* flipX, bool* flipY);
// The boss overlay is drawn just under the boss (Baxter's shield), not over it
bool enemyBossOverlayBehind(const Enemy* e);
// The frame's Render for the scene's Chrome Domes: his fist (its attack boxes) placed on the camera, unless the
// context is faded out
void enemyChromeDomeRender(Scene* s);
// Character.EquipmentRenderInFront false: its equipment drawn behind it (Knucklehead's, Baxter's wings; Chrome
// Dome's wings but while he comes down from his first-person attack and lies after it)
bool enemyEquipmentBehind(const Enemy* e);
// ChromeDome.Render's first-person view, for drawing (false: not showing): his fist, his helmet's view and its UI,
// where they go in the world (on the camera)
typedef struct {
	const Animator* punch, *hud, *hudOverlay;
	float           x, y, hudX, hudY;
	bool            flipped;
} ChromeDomeView;
bool enemyChromeDomeView(const Enemy* e, const Scene* s, ChromeDomeView* out);
// PizzaMonster: its ground animator while it shows (NULL otherwise), its facing and where it was played
const Animator* enemyPizzaMonsterGround(const Enemy* e, bool* flipped, Vec3* at);
// SuperShredder, for his shadow-link clones: whether he's linked (active, alive, in his shadow link), whether a spark
// is due, his clones' shots' first delay and their repeat delay, his sparks' pool
bool  enemySuperShredderLinked(const Enemy* e);
// Message 40 (a player's attack result that did damage, SendMessageAll): Super Shredder's _didDamage
void enemyPlayerDamaged(Scene* s);
bool  enemySuperShredderSparkDue(const Enemy* e);
float enemySuperShredderCloneShotDelay(const Enemy* e);
Range enemySuperShredderCloneShotRepeat(const Enemy* e);
int   enemySuperShredderSparkPool(const Enemy* e);
// SuperShredder.Render: his effects' layers (0: behind him, 1: in front; NULL when not showing)
const Animator* enemySuperShredderLayer(const Enemy* e, int i);
// StatueOfTyranny: its Krang and antenna sets (drawing only, once loaded); its layers to draw (0: its back arm, then
// Krang, the antenna, its effect, its front arm; NULL when it has none), where each is (ground position, height)
void enemyStatueSetLayers(Enemy* e, const AnimSet* krang, const AnimSet* antenna);
const Animator* enemyStatueLayer(const Enemy* e, int i, float* x, float* y, float* z);
// Shredder.Render (a clone): its aura's copies (offsets from it, each copy's alpha; drawing only), its color (RGBA)
int enemyShredderCloneAura(const Enemy* e, float offsets[][2], float* alphas, int max, uint32_t* rgba);

// Sets up an enemy from its level record; it joins the scene's list at the object's place. equipSet is its
// weapon's animation set (data->e.equipmentAnimSet; NULL for none) and equipPairs the level's pair table.
void enemyInit(Enemy* e, const LvlEnemy* data, const LvlObject* obj, const AnimSet* set, const AnimSet* equipSet,
               const LvlEquipPair* equipPairs, const AttackList* attacks, Scene* s);

const char* enemyStateName(int state);
// Grabbed by a player (Enemy's StartThrown, StartSlammed, StartTossed, StartSuplexed).
bool enemyIsWeakEnoughToBeGrabbed(const Enemy* e);
void enemyStartThrown(Enemy* e, Scene* s, Character* instigator, Vec3 startPosition, float dir, Impulse horizontal,
                      Impulse vertical, const float impulseFactors[2], Impulse depth, const DamageInfo* throwDamage);
bool enemyStartSlammed(Enemy* e, Scene* s, const DamageInfo* slamDamage);
bool enemyStartTossed(Enemy* e, Scene* s);
void enemyStartSuplexed(Enemy* e, Scene* s, float dir, const DamageInfo* suplexDamage);
// Enemy.StartCustomSlammed: held by Mona's or Karai's slam until it says it's done (state 7).
bool enemyStartCustomSlammed(Enemy* e, Scene* s, const DamageInfo* slamDamage, bool isThrowingEnemy);
const char* enemyKnockdownDescendingAnim(const Enemy* e);
const char* enemyKnockdownBounceAnim(const Enemy* e);
// EnemySpawn.InitState: back to inactive, waiting to spawn.
void enemyInitState(Enemy* e, Scene* s);
// Enemy.Active's setter (the body follows, and an inactive enemy lets go of its target and slot).
void enemySetActive(Enemy* e, Scene* s, bool active);
// Enemy.SetAttackCooldown, ReleaseSlot, AcquireSlot (used by the combat ring).
void enemySetAttackCooldown(Enemy* e, float value);
void enemyAcquireSlot(Enemy* e, Scene* s, CombatRingSlot* slot);
void enemyReleaseSlot(Enemy* e, Scene* s, CombatRingSlot* slot);
void enemyReleaseCurrentSlot(Enemy* e, Scene* s);
float enemyCurrentAttackReachX(const Enemy* e);
// GroupHorizontalWanderManager (the wanderers' spots at the screen's edges): cleared with a new level, and the screen
// offsets a camera block sets while it's on (0: the defaults).
void enemyResetWanderSpots(void);
void enemySetWanderScreenOffsets(float top, float middle, float bottom);
// ISpecialGrabInstigator.OnSpecialGrabVictimInterrupt: the lassoed player got out
void enemyOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s, struct Player* victim);
// A player out of the game (PlayerManager.RemovePlayer's message 4): not its target any more, and the rest
void enemyOnPlayerLeft(Enemy* e, Scene* s, struct Player* p);
// MouserModel3: what the player its arms grab needs (ArmsCurrentTileLength, OnGrabbedPlayer)
bool enemyIsMouserModel3(const Enemy* e);
bool enemyIsMetalhead(const Enemy* e);
float enemyMouserModel3ArmsTileLength(const Enemy* e);
// TriceratonEnforcer and Zorax: their EnforcerShield (its animation set: LvlEnemyFields.shieldAnimSet)
void enemyInitShield(Enemy* e, const AnimSet* set);
// Its shield to draw (EnforcerShield.Render): false when it's down
bool enemyShieldDraw(const Enemy* e, const Animator** anim, Vec3* p, bool* flipped, float* damage);
// Triceraton.StampedeCharge (Zorax's stampede)
void enemyTriceratonStampedeCharge(Enemy* e, Scene* s, bool isActiveEncounter);
// Enemy.CanSuckInPortal / SuckInPortal (a VacuumPortal's pull)
struct VacuumPortal;
bool enemyCanSuckInPortal(const Enemy* e);
// MouserFactory: a mouser hung on its hook (Custom trigger, MouserHooked, no shadow, moving with the conveyor), dropped
void enemySetupHooked(Enemy* e, Scene* s, bool flipped, float speed, const char* renderLayer);
void enemyDropHooked(Enemy* e, Scene* s);
void enemySuckInPortal(Enemy* e, Scene* s, struct VacuumPortal* portal);
// Its arms to draw (ArmObject.Render): false when they're not out
bool enemyMouserModel3Arms(const Enemy* e, const Animator** anim, Vec3* p, bool* flipped, int* tiles, int* tileWidth);
void enemyMouserModel3OnGrabbedPlayer(Enemy* e);
// Enemy.AttackReachXMin (false: none) and UseAttackReachFurthestInsideCombatBounds: where its attack slot puts it
bool enemyAttackReachXMin(const Enemy* e, float* min);
bool enemyUseAttackReachFurthestInsideCombatBounds(const Enemy* e);
// ICutsceneController (Tenderizer): its intro plays as a cutscene, locking the players unless it's the mid-stage one
bool enemyIsCutsceneController(const Enemy* e);
// Groundchuck.ApplyAttack's part after Character's: Dirtbag's holes trip it up
void enemyAfterApplyAttack(Enemy* e, Scene* s, Character* attacker, const AttackResult* r);
// JumperGrabber.ProcessAttackBoxCollisionsDetected: its bite only touches its target
bool enemyMeleeOnlyHitsTarget(const Enemy* e, const Character* victim);
// Rat.GetVulnerabilityBox: none in a stampede
bool enemyHasNoVulnerability(const Enemy* e);
// RatKing.ShouldIgnoreAttack's addition
bool enemyRatKingIgnoresDamage(const Enemy* e, const DamageInfo* d);
bool enemyIsPlayingCutscene(const Enemy* e);
bool enemyCanSendCutsceneLock(const Enemy* e);
// FootBoomerang.OnBoomerangDone: its boomerang is back (or was destroyed)
void enemyOnBoomerangDone(Enemy* e, Scene* s, bool wasDestroyed);
bool enemyShouldAvoidCounter(const Enemy* e, const struct Player* p, float reachX, const AttackStats* attack);
bool enemyIgnorePathFindingHeight(const Enemy* e);
// EnemySpawn.SetupFromBlimp and ForceSpawn (FootBlimp's riders)
void enemySetupFromBlimp(Enemy* e);
void enemyForceSpawn(Enemy* e, Scene* s);
