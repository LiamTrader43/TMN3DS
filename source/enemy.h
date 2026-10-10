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

// What the players' super flying kicks do to an enemy they catch.
bool enemyIsInStateKO(const struct Enemy* e);
bool enemyIsInStateKnockdown(const struct Enemy* e);
void enemyPauseKnockdownHit(struct Enemy* e);   // Character.PauseKnockdownHit (offline)
void enemyResetKnockdownHit(struct Enemy* e);   // Character.ResetKnockdownHit
void enemyForceKnockdown(struct Enemy* e, Scene* s);
void enemyPlayAnimation(struct Enemy* e, const char* anim);
const char* enemyHitstunAnim(const struct Enemy* e);
const char* enemyKnockdownAscendingAnim(const struct Enemy* e);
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
	int   despawnStrategy;
	int   strategy;                                                    // Strategy (spawners set it)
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
	// Enemy._dizzyFX: the stars drawn at the "Dizzy" anchor of the frames that have one (drawing only)
	Animator          dizzyFX;
	bool              hasDizzyFX;
} Enemy;

// The dizzy stars' animation set (FX\Dizzy\Dizzy), for the enemies set up after this (NULL: none).
void enemySetDizzySet(const AnimSet* set);

// Bosses (Boss, BossHenchman, Bebop): set up after enemyInit with the level's boss record and the animation set of
// its blast effect (NULL to skip that drawing-only effect). Summons come from the level's groups.
struct LevelGroups;
void enemyInitBoss(Enemy* e, const LvlBoss* data, const AnimSet* blastFXSet, const AttackList* attacks);
void enemyFreeBoss(Enemy* e);
void enemySetBossGroups(const struct LevelGroups* groups);
bool enemyIsBoss(const Enemy* e);
// The boss bar: whether the boss has started (its intro over: message 80's Started), and its name on the bar.
bool enemyBossHUDStarted(const Enemy* e);
const char* enemyBossHUDName(const Enemy* e);
// Bebop's blast effect, drawn at his first anchor while it plays (NULL otherwise).
const Animator* enemyBossOverlay(const Enemy* e);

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
bool enemyShouldAvoidCounter(const Enemy* e, const struct Player* p, float reachX, const AttackStats* attack);
bool enemyIgnorePathFindingHeight(const Enemy* e);
