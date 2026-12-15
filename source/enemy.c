#include "enemy.h"
#include "snapshot.h"
#include "survival.h"
#include "spawncoord.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "achievements.h"
#include "autoscroll.h"
#include "breakable.h"
#include "challenge.h"
#include "hazard.h"
#include "camblock.h"
#include "cutscene.h"
#include "exotic.h"
#include "fx.h"
#include "player.h"
#include "projectile.h"
#include "settings.h"
#include "statichazard.h"

// Enemy death flash (EnemyDeathFlashState); only its progress matters to gameplay.
enum { DEATH_FLASH_NOT_STARTED, DEATH_FLASH_FLASH, DEATH_FLASH_DIM_START, DEATH_FLASH_DIM_LOOP, DEATH_FLASH_DIM_STOPPING,
       DEATH_FLASH_FINISHED };
enum { DESPAWN_NONE, DESPAWN_JUMP_AWAY };

// KOState and KnockdownKOState (FootMotorcycle's: its slide)
static bool isMoto(const struct Enemy* e);
static bool isShredderClone(const struct Enemy* e);
static bool isShredder(const struct Enemy* e);
static bool isStatue(const struct Enemy* e);
static void shredderOnAttackOutcome(struct Enemy* e, Scene* s, const AttackResult* r);
static void shredderAfterProcessAttackResult(struct Enemy* e, Scene* s, const AttackResult* r);
static uint8_t koStateOf(const struct Enemy* e) { return isMoto(e) ? 40 : isShredderClone(e) ? 37 : ENEMY_KO; } // (a Shredder clone's: StateCloneKO)
static uint8_t knockdownKOStateOf(const struct Enemy* e)
{
	int k = e->data->e.kind; // (Knucklehead, Tokka, Rahzar, Tempestra, Wingnut: straight to their KO)
	if (k == ENEMY_KNUCKLEHEAD || k == ENEMY_TOKKA || k == ENEMY_RAHZAR || k == ENEMY_TEMPESTRA || k == ENEMY_WINGNUT ||
	    k == ENEMY_STATUE_OF_TYRANNY || k == ENEMY_SUPER_SHREDDER || k == ENEMY_PARADOX_SHREDDER)
		return ENEMY_KO;
	return isMoto(e) ? 40 : ENEMY_KNOCKDOWN_FALL;
}
#define KO_STATE           koStateOf(e)
#define KNOCKDOWN_KO_STATE knockdownKOStateOf(e)

static const LvlEnemyFields* F(const Enemy* e) { return &e->data->e; }
static Character* C(Enemy* e) { return &e->c; }
static float signf(float v) { return (float)((v > 0) - (v < 0)); }
static int signi(float v) { return (v > 0) - (v < 0); }
static float dist2(float ax, float ay, float bx, float by)
{
	float dx = ax - bx, dy = ay - by;
	return dx * dx + dy * dy;
}

static void changeState(Enemy* e, Scene* s, uint8_t st) { charChangeState(&e->c, s, st); }

// Bosses (boss.inl, at the end)
struct BossState;
static bool isBoss(const Enemy* e);
static bool bossRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void bossOnHurtEnd(Enemy* e, Scene* s);
static void bossOnAttackEnd(Enemy* e, Scene* s);
static void bossOnAttackAnticEnd(Enemy* e, Scene* s);
static void bossProcessAttackResult(Enemy* e, const AttackResult* r);
static bool bossIsArmoredExtra(const Character* c);
static void bossTick(Enemy* e, Scene* s, float dt);
static void bossReset(Enemy* e, Scene* s);
static bool bossOnAnimationEvent(Enemy* e, const char* event, const char** forward);
static void bossShoot(Enemy* e, Scene* s);
static bool isGrudgeReactionAvailable(const Enemy* e);
static void bossSetAnimationSpeed(Enemy* e, float speed);
static bool inState(const Enemy* e, uint8_t st) { return e->c.state == st; }
static void play(Enemy* e, const char* anim) { charPlayAnimation(&e->c, anim, false, 1); }
static bool has(const Enemy* e, const char* anim) { return charHasAnim(&e->c, anim); }
static const char* animName(const Enemy* e) { return charAnimName(&e->c); }
static bool animIs(const Enemy* e, const char* name) { return strcmp(charAnimName(&e->c), name) == 0; }

// ---- Spawn FSM (EnemySpawn._fsmSpawn) ----

static void runSpawnState(Enemy* e, Scene* s, uint8_t st, int step, float dt);

static void spawnChangeState(Enemy* e, Scene* s, uint8_t st)
{
	runSpawnState(e, s, e->spawnState, STEP_DESTRUCTOR, 0);
	e->spawnPreviousState = e->spawnState;
	e->spawnState = st;
	runSpawnState(e, s, st, STEP_CONSTRUCTOR, 0);
	e->spawnChanged = true;
}

// FSM.SetState: no destructor for the old state.
static void spawnSetState(Enemy* e, Scene* s, uint8_t st)
{
	e->spawnPreviousState = STATE_NONE;
	e->spawnState = st;
	runSpawnState(e, s, st, STEP_CONSTRUCTOR, 0);
	e->spawnChanged = true;
}

// ---- Queries ----

static bool isKO(const Enemy* e) { return charIsDead(&e->c); }
static bool isInStateKO(const Character* c)
{
	if (((const Enemy*)c)->boss && c->state == 19) // Boss: its outro too
		return true;
	return c->state == koStateOf((const Enemy*)c) || c->state == ENEMY_SUCK_IN_PORTAL;
}
static bool isInStateKnockdown(const Character* c)
{
	int k = ((const Enemy*)c)->data->e.kind; // (Tokka, Rahzar, Tempestra: never)
	if (k == ENEMY_TOKKA || k == ENEMY_RAHZAR || k == ENEMY_TEMPESTRA)
		return false;
	return c->state == ENEMY_KNOCKDOWN_FALL || c->state == ENEMY_WALL_SPLAT;
}
static bool isInStateHurt(const Character* c) { return c->state == ENEMY_HURT; }
static bool isOnGround(const Enemy* e) { return charIsOnGround(&e->c); }
static bool onGround(const Enemy* e) { return charOnGround(&e->c); }
static bool isBlocker(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_BLOCKING; }
static bool isAxe(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_AXE; }
static bool isBoomerang(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_BOOMERANG; }
static bool isRodney(const Enemy* e);
static bool motoRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void motoReset(Enemy* e, Scene* s);
static void motoTick(Enemy* e, Scene* s);
static void motoOnPlayAnimation(Enemy* e, Scene* s, const char* name);
static const AnimSet* enemyWarningSet(void);
static void rodneyRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void rodneyStateIdle(Enemy* e, Scene* s, int step, float dt);
static void rodneyStateRoaming(Enemy* e, Scene* s, int step, float dt);
static void lassoReset(Enemy* e);
static void wanderReleaseToken(Enemy* e);
static void rodneyAfterApplyPushback(Character* c, Character* instigator);
static bool isBuzzer(const Enemy* e);
static bool isTenderizer(const Enemy* e);
static void tenderizerOnDeactivated(Enemy* e);
static bool buzzerIsOnGroundExtra(const Character* c);
static bool buzzerRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void buzzerReset(Enemy* e);
static bool buzzerResumeUTurn(Enemy* e, Scene* s);
static bool buzzerShoot(Enemy* e, Scene* s);
static void buzzerLaserTick(Enemy* e, Scene* s, float dt);
static void buzzerClampPosition(Enemy* e);
static bool isJetpack(const Enemy* e);
static bool isKunai(const Enemy* e);
static bool isKnucklehead(const Enemy* e) { return e->data->e.kind == ENEMY_KNUCKLEHEAD; }
static bool isSpear(const Enemy* e);
static bool isTriceraton(const Enemy* e);
static bool isEnforcer(const Enemy* e);
static bool isServibot(const Enemy* e);
static bool servibotRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void servibotReset(Enemy* e);
static void servibotTick(Enemy* e, Scene* s, float dt);
static void servibotOnAttackBlock(Enemy* e, Scene* s, AttackResult* r);
static void servibotOnKnockdownFallEnd(Enemy* e, Scene* s);
static bool triRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void triReset(Enemy* e, Scene* s);
static bool isStoneWarrior(const Enemy* e);
static bool isTraag(const Enemy* e);
static bool traagHasShield(const Enemy* e);
static void traagAfterProcessAttackResult(Enemy* e, Scene* s, const AttackResult* r);
static bool isChromeDome(const Enemy* e);
static bool cdIsReadyToAttack(const Enemy* e);
static bool cdPunchShown(const Enemy* e);
static bool cdAttackBoxDepth(const Character* c, int i, Range* out);
static bool isDynamite(const Enemy* e);
static bool isWaitThrower(const Enemy* e);
static bool swRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
// (Teleporter: StoneWarrior's and Triceraton's, below)
static void teleporterSetTimer(Enemy* e, float t);
static void teleporterTick(Enemy* e, float dt);
static void teleporterOnHurtEnd(Enemy* e);
static void teleporterCheck(Enemy* e, Scene* s, uint8_t outState);
static void teleporterStateOut(Enemy* e, int step, const char* anim, bool reversed);
static void teleporterStateWait(Enemy* e, int step, float dt);
static void teleporterStateIn(Enemy* e, Scene* s, int step, const char* inAnim, const char* outAnim);
static void swReset(Enemy* e, Scene* s);
static bool swNeedsToken(const Enemy* e);
static int swSlotTypes(const Enemy* e);
static int swSlotTypesWhenFails(const Enemy* e);
static bool swTryStartAttackWait(Enemy* e, bool priority);
static bool swSelectDefaultAttackState(Enemy* e, Scene* s);
static void swDoRunInCharge(Enemy* e, Scene* s);
static Vec3 swThrowDirection(const Enemy* e);
static bool triNeedsToken(const Enemy* e);
static bool triCanProcessAttackCooldown(const Enemy* e);
static void triDoRunInCharge(Enemy* e, Scene* s);
static void triTick(Enemy* e, Scene* s, float dt);
static void triOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r, const char* site, const char* fxPath);
struct EnforcerShield;
static bool shieldActive(const struct EnforcerShield* sh);
static bool shieldBlocksAttack(Enemy* e, const Character* attacker, const DamageInfo* d);
static Rect shieldVisibilityZone(const Enemy* e, Rect r);
static void enforcerOnAttackBlock(Enemy* e, const AttackResult* r);
static bool isBoss(const Enemy* e);
static bool isZorax(const Enemy* e);
static void zoraxOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r);
static void zoraxOnAttackBlock(Enemy* e, Scene* s, const AttackResult* r);
static void zoraxAfterProcessAttackResult(Enemy* e, const AttackResult* r);
static bool zoraxAttackAnimations(const Character* c, const AttackStats* a, const char** anim, const char** loop,
                                  const char** recovery);
static void zxStartStampedeEvent(Enemy* e, Scene* s);
static bool spearRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void spearReset(Enemy* e);
static bool spearNeedsToken(const Enemy* e);
static void spearDoRunInCharge(Enemy* e, Scene* s);
static void spearOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r);
static bool knuckleheadRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void knuckleheadReset(Enemy* e, Scene* s);
static void knuckleheadInit(Enemy* e);
static Rect knuckleheadVisibilityZone(const Character* c, Rect r);
static bool isBallAndChain(const Enemy* e);
static void ballChainBeforeState(Enemy* e, uint8_t st, int step);
static void ballChainOnSetFlipped(Character* c, bool flipped);
static bool ballChainPlayAnimation(Character* c, const char* name, bool keepFrame, float speed);
static void riderSetup(Enemy* r, Scene* s, bool flipped);
// JumperGrabber's, Mouser's and MotherMouser's FSM states (jumper.inl)
enum { JUMPER_BITE_GRAB = 40, JUMPER_BITE_GRAB_RECOVERY, MOUSER_CHARGE, MOUSER_HOP_IN, MOTHER_MOUSER_SPAWN_MOUSER };
static bool isMouserFamily(const Enemy* e);
static bool isPizzaMonster(const Enemy* e);
static bool isSlash(const Enemy* e);
static bool slashReplacesAttackOutcome(Enemy* e);
static void slashOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r);
static bool slashOnAnimationEvent(Enemy* e, Scene* s, const char* event);
static void slashOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s);
static void slashPostTick(Enemy* e, Scene* s);
static bool isKrangTorso(const Enemy* e);
static bool krangWalkAnim(const Enemy* e, const char** anim);
static void ktInit(Enemy* t);
static void ktReset(Enemy* t, Scene* s);
static void ktTick(Enemy* t, Scene* s, float dt);
static bool ktRunState(Enemy* t, Scene* s, uint8_t st, int step, float dt);
static bool ktIsArmoredExtra(const Enemy* t);
static void ktAfterProcessAttackResult(Enemy* t, const AttackResult* r);
static void ktOnHurtEnd(Enemy* t, Scene* s);
static void ktOnAttackRecoveryStart(Enemy* t);
static void ktHandleSeekMovement(Enemy* t, float* outX, float* outY);
static void ktOwnerHurt(Enemy* t);
static bool shouldFaceSeekMovement(const Enemy* e);
static const char* jumpPeakAnimOf(const Enemy* e);
static const char* landAnimOf(const Enemy* e);
static void swOpenNearestLavaPit(Enemy* e, Scene* s);
static bool isJumperGrabber(const Enemy* e);
static bool pmTryStartAttack(Enemy* e, bool priority);
static void pmReset(Enemy* e);
static void pmTickBefore(Enemy* e, float dt);
static void pmTick(Enemy* e, Scene* s);
static void pmOnAnimationEvent(Enemy* e, Scene* s, const char* event);
static void pmProcessAttackResult(Enemy* e, Scene* s, const AttackResult* r);
static void pmOnHurtEnd(Enemy* e, Scene* s);
static bool pmOnAttackEnd(Enemy* e, Scene* s);
static bool pmRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool isMotherMouser(const Enemy* e);
// Enemy.CurrentMovementSpeedFactor and CurrentAttackCooldownFactor (survival: the faster enemies modifier, the ranks; 1
// otherwise)
static float enemyMoveFactor(const Enemy* e);
static float enemyCooldownFactor(const Enemy* e);
static void jumperReset(Enemy* e);
static bool jumperTryStartAttack(Enemy* e, bool priority);
static bool mouserNeedsTokenToAttack(const Enemy* e);
static void jumperTick(Enemy* e, Scene* s);
static void jumperOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r);
static void jumperAfterAttackOutcome(Enemy* e, Scene* s, const AttackResult* r);
static bool isRat(const Enemy* e);
static void ratBiteGrabPlayer(Enemy* e, Scene* s, struct Player* p);
static void ratSetupInStampede(Enemy* e, Scene* s);
bool enemyRatKingCanSpawnRat(Enemy* e);
void enemyRatKingSpawnRatToGrab(Enemy* e, Scene* s, struct Player* p);
static void jumperOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s);
static void mouserHandleSeekMovement(Enemy* e, Scene* s, float dt, float* outX, float* outY);
static bool jumperRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void motherMouserOnSpawnEvent(Enemy* e, Scene* s);
static void stateAppear(Enemy* e, Scene* s, int step, float dt);
static void stateFallBlimp(Enemy* e, Scene* s, int step, float dt);
static bool isBlimp(const Enemy* e);
static void blimpInit(Enemy* e);
static void blimpReset(Enemy* e, Scene* s);
static bool blimpRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
// An Enemy that isn't an EnemySpawn: a boss, a FootBlimp
static bool isPlainEnemy(const Enemy* e);
static void kunaiReset(Enemy* e);
static void kunaiStopAttack(Enemy* e, Scene* s, const char* site);
static bool kunaiShoot(Enemy* e, Scene* s, const AttackStats* pa);
static bool kunaiSelectDefaultAttackState(Enemy* e, Scene* s);
static bool kunaiRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void kunaiDoRunInJumpThrow(Enemy* e, Scene* s);
static bool isWhip(const Enemy* e);
static bool isRodneyTurbo(const Enemy* e);
static bool turboShoot(Enemy* e, Scene* s);
static bool isBow(const Enemy* e);
static bool isArbalest(const Enemy* e);
enum { ARBALEST_RELOADING = 40 }; // FootArbalest.FootArbalestState
static bool isGuandao(const Enemy* e);
static bool isTorch(const Enemy* e);
static void torchOnAttackEnd(Enemy* e, Scene* s);
enum { TORCH_POKE_STATE = 41 };
enum { GUANDAO_STUCK = 40 }; // FootGuandao.FootGuandaoState
static bool guandaoRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void guandaoOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r);
static bool isElite(const Enemy* e);
static bool isLeatherhead(const Enemy* e);
static void leatherheadInit(Enemy* e);
static bool leatherheadRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void leatherheadReset(Enemy* e, Scene* s);
static void leatherheadTick(Enemy* e, float dt);
static void leatherheadOnHurtEnd(Enemy* e, Scene* s);
static void leatherheadOnAttackEnd(Enemy* e, Scene* s);
static void leatherheadOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r);
static void leatherheadOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s);
static bool lhIsGrudgeReactionAvailable(const Enemy* e);
static bool isMouserModel3(const Enemy* e);
static void mouserDoRunInCharge(Enemy* e, Scene* s);
static void mm3Init(Enemy* e, const AnimSet* set);
static void mm3Reset(Enemy* e);
static void mm3Tick(Enemy* e, float dt);
static void mm3PostTick(Enemy* e, Scene* s);
static bool mm3RunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void mm3HandleSeekMovement(Enemy* e, Scene* s, float dt, float* outX, float* outY);
static bool mm3OnAnimationEvent(Enemy* e, Scene* s, const char* event);
static bool mm3ReplacesAttackOutcome(Enemy* e);
static void mm3OnAttackOutcome(Enemy* e, const AttackResult* r);
static void mm3OnSpecialGrabVictimInterrupt(Enemy* e, Scene* s);
static bool eliteRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static const char* arbalestEquipmentAnimName(const Character* c, const char* name, char* buf, size_t size);
static void arbalestInit(Enemy* e, const AnimSet* equipSet);
static void arbalestPreReset(Enemy* e);
static void arbalestReset(Enemy* e);
static bool arbalestRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool bowRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool bowOnAttackEnd(Enemy* e, Scene* s);
static void whipReset(Enemy* e);
static bool whipRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool whipTryStartAttack(Enemy* e, Scene* s, bool priority);
static void whipOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s, struct Player* victim);
static bool jetpackRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void jetpackReset(Enemy* e);
static void jetpackTick(Enemy* e, float dt);
static void jetpackStartIdleMovement(Enemy* e, const char* site);
static void jetpackTickIdleMovement(Enemy* e, float dt);
static void jetpackHandleSeekMovement(Enemy* e, float* outX, float* outY);
static void jetpackStartAttackDrop(Enemy* e);
static void jetpackStartAttack(Enemy* e, const AttackStats* attack);
static void jetpackOnAttackRecoveryStart(Enemy* e);
static void resetSpeed(Character* c);
static Vec3 jetpackAdjustPosition(Character* c, Vec3 p);
static void jetpackHPChanged(Character* c);
// Enemy.CanBeAffectedByPlayfieldPassiveSpeed (FootMotorcycle: never)
static bool canBeAffectedByPassiveSpeed(const Enemy* e) { return !isMoto(e); }
// FootKatana, FootLieutenant (a FootKatana that counters what it blocks) and FootBaton (a FootLieutenant that
// doesn't: it blocks instead of some attacks, and hits a player it blocked)
static bool isKatanaKind(int kind)
{
	return kind == ENEMY_FOOT_KATANA || kind == ENEMY_FOOT_LIEUTENANT || kind == ENEMY_FOOT_BATON;
}
static bool isLieutenant(const Enemy* e)
{
	return e->data->e.kind == ENEMY_FOOT_LIEUTENANT || e->data->e.kind == ENEMY_FOOT_BATON;
}
static bool isBaton(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_BATON; }
static bool shouldFaceSeekMovement(const Enemy* e)
{
	return !isBlocker(e) && !isKatanaKind(e->data->e.kind) && e->data->e.kind != ENEMY_KNUCKLEHEAD &&
	       !isGuandao(e) && e->data->e.kind != ENEMY_TRICERATON && e->data->e.kind != ENEMY_SERVIBOT &&
	       e->data->e.kind != ENEMY_STONE_WARRIOR && e->data->e.kind != ENEMY_STONE_WARRIOR_GRENADIER &&
	       e->data->e.kind != ENEMY_TRICERATON_ENFORCER;
}

static bool isReadyToAttack(const Enemy* e)
{
	if (!(e->attackCooldownTimer <= 0 && e->canAttack))
		return false;
	if (e->boss && isChromeDome(e))
		return cdIsReadyToAttack(e);
	if (isBlocker(e) && e->htpActive) // (FootBlocking: never, in How To Play)
		return false;
	if (isBlocker(e) || isKatanaKind(e->data->e.kind) || isGuandao(e)) {
		// FootBlocking, FootKatana, FootGuandao: not while its target faces it, unless that one stands on the ground
		// doing nothing.
		const Player* t = e->target;
		if (t && charIsFacing(&t->c, &e->c.obj))
			return !t->c.currentAttack && charIsOnGround(&t->c);
	}
	return true;
}
static bool isFullyOnScreen(const Enemy* e, const Scene* s)
{
	if (!e->c.obj.visibleOnScreen)
		return false;
	float l = e->c.obj.pos.x + (float)e->c.box.x;
	return l > s->camera->x && l + (float)e->c.box.w < s->camera->x + (float)CAMERA_FRAME_W;
}
static Vec3 pos(const Enemy* e) { return e->c.obj.pos; }
static void spawnDustFX(Enemy* e, Scene* s, const char* smallAnim, const char* largeAnim, float yOffset);

static bool isReadyToAttack(const Enemy* e);
static CombatRing* ring(Player* p);

float enemyCurrentAttackReachX(const Enemy* e)
{
	float reach = (float)(e->currentAttackReach.w + e->currentAttackReach.x) + F(e)->attackReachExtensionX;
	// FootBoomerang / FootArbalest in survival: ready, its target's ring with no token out, it closes in as its cooldown
	// runs out
	if (gSurvival && (isBoomerang(e) || isArbalest(e)) && isReadyToAttack(e) && e->target && ring(e->target)->tokenHolderCount == 0) {
		float min = isBoomerang(e) ? F(e)->boomerangRange.min : F(e)->arbalestRange.min;
		float a = e->attackCooldownTimer * 50.0f, b = 0.0f - (reach - min * 0.3f);
		reach += a > b ? a : b;
	}
	return reach;
}

bool enemyAttackReachXMin(const Enemy* e, float* min)
{
	// FootDynamite in How To Play, allowed to attack: its reach's, well out
	if (isDynamite(e) && e->htpActive && e->htpCanAttack) {
		*min = (float)e->currentAttackReach.x + 120.0f;
		return true;
	}
	// FootBoomerang: its range's minimum (not while trying a quick melee)
	if (isBoomerang(e) && !e->wantsToQuickMelee) {
		*min = F(e)->boomerangRange.min + (float)e->currentAttackReach.x;
		return true;
	}
	if (isArbalest(e) && !e->wantsToQuickMelee) { // (FootArbalest: its range's)
		*min = F(e)->arbalestRange.min + (float)e->currentAttackReach.x;
		return true;
	}
	if (F(e)->kind == ENEMY_SERVIBOT && !e->wantsToQuickMelee) { // (Servibot: its shot's)
		*min = F(e)->shootRange.min + (float)e->currentAttackReach.x;
		return true;
	}
	return false;
}

bool enemyUseAttackReachFurthestInsideCombatBounds(const Enemy* e)
{
	return ((isBoomerang(e) || isArbalest(e)) && !e->wantsToQuickMelee) || isJetpack(e) || F(e)->kind == ENEMY_SERVIBOT;
}

bool enemyIgnorePathFindingHeight(const Enemy* e)
{
	return isJetpack(e) || e->c.vehicleType == VEHICLE_HOVER_CHEAPSKATE_FOOT; // (FootJetpack's, and a hover board's rider)
}

// Enemy.ShouldAvoidCounter: players never show a counter threat offline.
bool enemyShouldAvoidCounter(const Enemy* e, const Player* p, float reachX, const AttackStats* attack)
{
	(void)e;
	(void)p;
	(void)reachX;
	(void)attack;
	return false;
}

// Enemy.HasReachedSeekDestination (reading it updates the distance it compares against)
static bool hasReachedSeekDestination(Enemy* e)
{
	if (!e->hasSeekDestination)
		return false;
	Vec3 p = pos(e);
	float n = dist2(p.x, p.y, e->seekDestination[0], e->seekDestination[1]);
	bool reached = n < 25;
	if (!reached) {
		Character* c = C(e);
		reached = signi(c->speed.x) == signi(c->maxSpeed.x) && signi(c->speed.y) == signi(c->maxSpeed.y) &&
		          signi(c->speed.z) == signi(c->maxSpeed.z) && n > e->lastDistToSeekDestSqr;
	}
	e->lastDistToSeekDestSqr = n;
	return reached;
}

static const char* bossIdleAnim(const Enemy* e);

static const char* getIdleAnim(const Character* c)
{
	const Enemy* e = (const Enemy*)c;
	if (e->boss)
		return bossIdleAnim(e);
	if (F(e)->kind == ENEMY_FOOT_THROWER)
		return e->throwable ? F(e)->idleHoldAnim : c->cls->idleAnim;
	if (e->strategy == STRAT_RUN_IN_WAIT && c->state == ENEMY_RUN_IN && F(e)->runInWaitAnimOverride[0])
		return F(e)->runInWaitAnimOverride;
	return c->cls->idleAnim;
}

static const char* getRunAnim(const Enemy* e)
{
	if (F(e)->kind == ENEMY_FOOT_THROWER)
		return e->throwable ? F(e)->runHoldAnim : F(e)->walkAnim;
	if (inState(e, ENEMY_RUN_IN) && F(e)->runInAnimOverride[0])
		return F(e)->runInAnimOverride;
	return charVehicleRunAnim(&e->c, e->c.cls->runAnim, e->c.cls->idleAnim); // (Character.GetRunAnim: the ride's)
}

static const char* tempestraIdleAnim(const Enemy* e);
static bool isBaxter(const Enemy* e);
static const char* baxterWalkAnim(const Enemy* e);
static void baxterOnAttackRecoveryStart(Enemy* e);
static void baxterOnSummon(Enemy* e, Scene* s);
static void baxterOnAttackResult(Enemy* e, Scene* s, const AttackResult* r);
static const char* getWalkAnim(const Enemy* e)
{
	if (e->boss && isBaxter(e) && baxterWalkAnim(e)) // (Baxter.GetWalkAnim: his quick fire's)
		return baxterWalkAnim(e);
	const char* krangWalk;
	if (e->boss && krangWalkAnim(e, &krangWalk)) // (Krang.GetWalkAnim: his legs')
		return krangWalk;
	if (F(e)->kind == ENEMY_TEMPESTRA && e->boss) // (Tempestra.SwitchVirtual: its walk is its idle)
		return tempestraIdleAnim(e);
	if (F(e)->kind == ENEMY_FOOT_THROWER && e->throwable)
		return F(e)->walkHoldAnim;
	return e->c.vehicleType == VEHICLE_NONE ? F(e)->walkAnim : e->c.cls->idleAnim; // (Enemy.GetWalkAnim)
}

// ---- Targets, slots and tokens ----

static CombatRing* ring(Player* p) { return playerCombatRing(p); }

void enemyReleaseCurrentSlot(Enemy* e, Scene* s)
{
	if (e->slot) {
		sceneBroadcast(s, &e->c.obj, MSG_COMBAT_SLOT_RELEASED, e->slot->ring->owner);
		e->slot->occupant = NULL;
		e->slot = NULL;
	}
}

void enemyAcquireSlot(Enemy* e, Scene* s, CombatRingSlot* slot)
{
	if (!slot)
		return;
	if (e->slot)
		enemyReleaseCurrentSlot(e, s);
	slot->occupant = e;
	e->slot = slot;
	e->wantsToReleaseCurrentSlot = false;
}

void enemyReleaseSlot(Enemy* e, Scene* s, CombatRingSlot* slot)
{
	if (slot && slot == e->slot)
		enemyReleaseCurrentSlot(e, s);
}

void enemySetAttackCooldown(Enemy* e, float value) { e->attackCooldownTimer = value; }

static void setTarget(Enemy* e, Scene* s, Player* t)
{
	if (e->target == t)
		return;
	if (e->target) {
		if (ringHasToken(ring(e->target), e))
			ringReleaseToken(ring(e->target), e, true);
		enemyReleaseCurrentSlot(e, s);
	}
	e->target = t;
}

static Player* findClosestTarget(Enemy* e, Scene* s)
{
	Player* result = NULL;
	float best = FLT_MAX;
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		if (!charIsDead(&p->c) && !p->c.cvt->isInStateKO(&p->c) && !ringIsFull(ring(p))) {
			float d = dist2(p->c.obj.pos.x, p->c.obj.pos.y, pos(e).x, pos(e).y);
			if (d < best) {
				best = d;
				result = p;
			}
		}
	}
	return result;
}

// EnemySpawn.UpdateTarget (over Enemy's)
static void updateTarget(Enemy* e, Scene* s)
{
	Player* before = e->target;
	setTarget(e, s, findClosestTarget(e, s));
	if (before && e->target != before)
		enemyReleaseCurrentSlot(e, s);
}

static void setSeekDestination(Enemy* e, bool has, float x, float y)
{
	e->hasSeekDestination = has;
	e->seekDestination[0] = x;
	e->seekDestination[1] = y;
	e->hasDirOverrideX = e->hasDirOverrideY = false;
	e->lastDistToSeekDestSqr = FLT_MAX;
}

// (EnemySpawn.RequestSlotToken / RequestPlayerToken: a rank 2 or 3 enemy asks as its rank says)
static bool rankPriority(const Enemy* e, bool priority)
{
	if (e->rank == 2)
		return F(e)->rank2IsAggressive != 0;
	if (e->rank == 3)
		return F(e)->rank3IsAggressive != 0;
	return priority;
}

static bool requestSlotToken(Enemy* e, bool priority)
{
	if (!e->slot)
		return false;
	return ringRequestToken(e->slot->ring, e, rankPriority(e, priority));
}

static bool needsTokenToAttack(const Enemy* e)
{
	// (FootAxe: not to attack out of a hurt)
	if (isBow(e) || isKnucklehead(e) || isMouserModel3(e) || isKrangTorso(e)) // (FootBow, Knucklehead, MouserModel3, KrangTorso: never)
		return false;
	// (FootWhip: not for its run-in whip)
	return !inState(e, ENEMY_COUNTER_ATTACK) && !e->isRunInAttack && !(isAxe(e) && e->wantsToInterruptHurtToAttack) &&
	       !(isWhip(e) && e->isDoingRunInAttack) && (!isMouserFamily(e) || mouserNeedsTokenToAttack(e)) &&
	       (!isSpear(e) || spearNeedsToken(e)) && (!isTriceraton(e) || triNeedsToken(e)) &&
	       (!(isStoneWarrior(e) || isDynamite(e)) || swNeedsToken(e)) &&
	       !(e->boss && isZorax(e) && e->c.state == 33) && // (Zorax: not for its poke)
	       !(isTorch(e) && e->c.state == TORCH_POKE_STATE); // (FootTorch: nor for its)
}

static bool tryStartAttack(Enemy* e, bool priority)
{
	if (isMouserModel3(e)) // (MouserModel3.TryStartAttack: never)
		return false;
	if (isMouserFamily(e))
		return jumperTryStartAttack(e, priority);
	if (isPizzaMonster(e))
		return pmTryStartAttack(e, priority);
	if (isWhip(e))
		return whipTryStartAttack(e, e->c.scene, priority);
	if (isBow(e)) // FootBow.TryStartAttack: whenever it's ready
		return isReadyToAttack(e);
	if (isRodney(e) || isBuzzer(e)) // RoadkillRodney's and Buzzer's TryStartAttack: a token from its target (RequestPlayerToken)
		return e->target && isReadyToAttack(e) && ringRequestToken(ring(e->target), e, rankPriority(e, priority));
	if (isMoto(e)) // FootMotorcycle.TryStartAttack (IgnoreToken: no token needed)
		return e->target && isReadyToAttack(e) && (F(e)->ignoreToken || ringRequestToken(ring(e->target), e, rankPriority(e, priority)));
	if (isReadyToAttack(e) && e->target && e->slot && e->slot->type == SLOT_ATTACK) {
		if (needsTokenToAttack(e))
			return requestSlotToken(e, priority);
		return true;
	}
	// (StoneWarriorGrenadier, FootDynamite: from a wait slot too)
	return isWaitThrower(e) && swTryStartAttackWait(e, priority);
}

static bool canAcquireCombatRingSlot(const Enemy* e)
{
	return !isBow(e) && (!e->htpActive || e->htpCanMove); // (FootBow: never; in How To Play, only one that moves)
}

static bool checkCombatRingSlot(Enemy* e, Scene* s, float dt)
{
	if (!canAcquireCombatRingSlot(e) || !e->target)
		return true;
	e->combatRingUpdateTimer -= dt;
	if (e->combatRingUpdateTimer <= 0) {
		e->combatRingUpdateTimer = 1;
		int types = isWaitThrower(e) ? swSlotTypes(e) : SLOT_ATTACK | SLOT_WAIT | SLOT_CROWD; // (GetSlotTypesToRequest)
		if (e->preferGrabSlot)
			types |= SLOT_GRAB;
		if (!ringTryAcquireBestSlot(ring(e->target), s, e, types)) {
			int fallback = isWaitThrower(e) ? swSlotTypesWhenFails(e) : 0; // (GetSlotTypesToRequestWhenFails)
			if (!fallback)
				return false;
			return ringTryAcquireBestSlot(ring(e->target), s, e, fallback);
		}
	}
	return true;
}

static Vec3 slotPos(const Enemy* e, const Scene* s) { return slotPosition(e->slot, s, e); }

static void applyInitialAttackCooldown(Enemy* e, const Scene* s)
{
	e->attackCooldownTimer = e->hasAttackCooldownInitialOverride ? e->attackCooldownInitialOverride
	                                                             : F(e)->attackCooldownInitial[s->difficulty] * enemyCooldownFactor(e);
}

static void applyNormalAttackCooldown(Enemy* e, const Scene* s)
{
	e->attackCooldownTimer = e->hasAttackCooldownOverride ? e->attackCooldownOverride : F(e)->attackCooldown[s->difficulty] * enemyCooldownFactor(e);
}

static void enterCombat(Enemy* e, Scene* s)
{
	if (!e->hasEnteredCombat)
		applyInitialAttackCooldown(e, s);
	e->hasEnteredCombat = true;
	if (isMotherMouser(e)) // MotherMouser.EnterCombat: its first mousers a while in
		e->spawnTimer = sceneRandomFloat(s, "MotherMouser.EnterCombat", F(e)->mouserSpawnDelay.min, F(e)->mouserSpawnDelay.max);
}

// ---- Movement ----

static void moveInDirection(Enemy* e, float dx, float dy, float speedMax, float accel, bool flipToMovement)
{
	Character* c = C(e);
	accel = fabsf(accel);
	c->maxSpeed = (Vec3){ dx * speedMax, dy * speedMax, c->maxSpeed.z };
	c->accel = (Vec3){ accel, accel, c->accel.z };
	if (flipToMovement && !(fabsf(c->maxSpeed.x - 0) <= 0.01f))
		charSetFlipped(c, c->maxSpeed.x < 0);
}

static void walkInDirection(Enemy* e, float dx, float dy, float speedMax, float accel, bool flipToMovement)
{
	if (!e->canMove)
		return;
	moveInDirection(e, dx, dy, speedMax, accel, flipToMovement);
	const char* walk = getWalkAnim(e);
	if (strcmp(animName(e), walk) != 0)
		play(e, walk);
	Vec3 sp = e->c.speed;
	float k = sp.x * sp.x + sp.y * sp.y + sp.z * sp.z >= speedMax * speedMax ? 1.0f : 0.5f;
	if (isBoss(e))
		bossSetAnimationSpeed(e, k);
	else
		charSetAnimationSpeed(C(e), k);
}

// Character.StartRunning: the run (the ride's start of it), with the board's sparks
static void startRunning(Enemy* e, Scene* s) { charStartRunning(&e->c, s, getRunAnim(e)); }

static void runInDirection(Enemy* e, Scene* s, float dx, float dy, float speedMax, float accel)
{
	if (!e->canMove)
		return;
	moveInDirection(e, dx, dy, speedMax, accel, true);
	if (strcmp(animName(e), getRunAnim(e)) != 0)
		startRunning(e, s);
}

static void normalize(float* x, float* y)
{
	if (*x == 0 && *y == 0)
		return;
	float inv = 1.0f / (float)sqrt((double)(*x * *x + *y * *y));
	*x *= inv;
	*y *= inv;
}

static void seekAvoidPits(Enemy* e, Scene* s)
{
	Vec3 p = pos(e);
	float vx = e->seekDestination[0] - p.x, vy = e->seekDestination[1] - p.y;
	normalize(&vx, &vy);
	uint16_t f;
	physicsHeightAt(s->map, p.x + 1.0f * 32.0f * signf(vx), p.y + 0.0f * 32.0f * signf(vx), &f);
	if (f & 0x0200) {
		if (!e->hasDirOverrideY) {
			e->hasDirOverrideY = true;
			e->dirOverrideY = isFullyOnScreen(e, s) ? signf(vy) : 0.0f;
		}
	} else {
		e->hasDirOverrideY = false;
	}
	physicsHeightAt(s->map, p.x + 0.0f * 16.0f * signf(vy), p.y + 1.0f * 16.0f * signf(vy), &f);
	if (f & 0x0200) {
		if (!e->hasDirOverrideX) {
			e->hasDirOverrideX = true;
			e->dirOverrideX = isFullyOnScreen(e, s) ? signf(vx) : 0.0f;
		}
	} else {
		e->hasDirOverrideX = false;
	}
}

// EnemySpawn.HandleSeekMovement: returns the direction walked (zero if none).
static void handleSeekMovement(Enemy* e, Scene* s, float dt, float* outX, float* outY)
{
	if (isMouserFamily(e)) {
		mouserHandleSeekMovement(e, s, dt, outX, outY);
		return;
	}
	if (isJetpack(e)) {
		jetpackHandleSeekMovement(e, outX, outY);
		return;
	}
	if (isMouserModel3(e)) {
		mm3HandleSeekMovement(e, s, dt, outX, outY);
		return;
	}
	if (isKrangTorso(e)) {
		ktHandleSeekMovement(e, outX, outY);
		return;
	}
	*outX = *outY = 0;
	if (!e->hasSeekDestination || e->c.turningAround || !e->canMove)
		return;
	Vec3 p = pos(e);
	float vx = e->seekDestination[0] - p.x, vy = e->seekDestination[1] - p.y;
	normalize(&vx, &vy);
	if (e->hasDirOverrideX && !e->hasDirOverrideY) {
		vx = 1.0f * e->dirOverrideX;
		vy = 0.0f * e->dirOverrideX;
	} else if (e->hasDirOverrideY && !e->hasDirOverrideX) {
		vx = 0.0f * e->dirOverrideY;
		vy = 1.0f * e->dirOverrideY;
	} else if (e->hasDirOverrideX && e->hasDirOverrideY) {
		vx = -e->dirOverrideX;
		vy = -e->dirOverrideY;
		normalize(&vx, &vy);
	}
	bool turnAnim = e->c.cls->turnAnim[0] != 0;
	walkInDirection(e, vx, vy, e->c.cls->walkSpeed * enemyMoveFactor(e), e->c.cls->walkAcceleration * enemyMoveFactor(e),
	                shouldFaceSeekMovement(e) && !turnAnim);
	if (shouldFaceSeekMovement(e) && turnAnim && e->c.maxSpeed.x != 0) {
		int n = signi(e->c.maxSpeed.x);
		if (n != charHValue(&e->c)) {
			charTurnToFacePosition(&e->c, (Vec3){ p.x + 1.0f * (float)n, p.y, p.z });
			charSetAnimationSpeed(&e->c, 1);
		}
	}
	*outX = vx;
	*outY = vy;
}

static bool isWingnut(const Enemy* e);
// (site: FootJetpack's draw, naming the state that called it for the trace test; see jetpackStartIdleMovement)
static void startIdleMovementAt(Enemy* e, const char* site)
{
	if (isWingnut(e)) { // (Wingnut.StartIdleMovement: it just stops)
		charResetSpeed(&e->c);
		return;
	}
	if (isJetpack(e))
		jetpackStartIdleMovement(e, site);
	else if (!isBuzzer(e)) // (Buzzer: none)
		charStartIdleMovement(&e->c);
}

static void startIdleMovement(Enemy* e) { startIdleMovementAt(e, "FootJetpack.StartIdleMovement"); }

static void tickIdleMovement(Enemy* e, float dt)
{
	if (isJetpack(e))
		jetpackTickIdleMovement(e, dt);
}

static void stopIdleMovement(Enemy* e)
{
	if (isJetpack(e) || (e->boss && isBaxter(e)) || isKrangTorso(e)) // (Baxter.StopIdleMovement too; KrangTorso's)
		resetSpeed(&e->c);
}

static void stopWalk(Enemy* e)
{
	if (isBoss(e))
		bossSetAnimationSpeed(e, 1);
	else
		charSetAnimationSpeed(&e->c, 1);
}

// ---- Attacks ----

// Enemy.StopAttack. `site` tags its random draws: the game's JIT inlines it into some callers, which then
// show as the draws' call site (see tools/scene_test).
static void enemyStopAttackAt(Character* c, Scene* s, bool isContinuingAttack, const char* site)
{
	Enemy* e = (Enemy*)c;
	charStopAttack(c, s, isContinuingAttack);
	// Enemy.StopAttack
	if (!isContinuingAttack)
		applyNormalAttackCooldown(e, s);
	e->avoidCounterNoticeDelay = sceneRandomFloat(s, site, F(e)->avoidCounterNoticeDelayRange.min,
	                                              F(e)->avoidCounterNoticeDelayRange.max);
	e->avoidCounterIgnoreDelay = sceneRandomFloat(s, site, F(e)->avoidCounterIgnoreDelayRange.min,
	                                              F(e)->avoidCounterIgnoreDelayRange.max);
	// EnemySpawn.StopAttack
	if (isPlainEnemy(e))
		return;
	if (!isContinuingAttack && e->target)
		ringReleaseToken(ring(e->target), e, true);
	e->isRunInAttack = false;
	if (isKunai(e))
		kunaiStopAttack(e, s, "FootKunai.StopAttack");
}

static void enemyStopAttack(Character* c, Scene* s, bool isContinuingAttack)
{
	enemyStopAttackAt(c, s, isContinuingAttack, "Enemy.StopAttack");
}

// (How To Play: no attack after all; its turn and its slot given up, it roams)
static void htpGiveUpAttack(Enemy* e, Scene* s)
{
	if (e->slot && ringHasToken(e->slot->ring, e)) {
		ringReleaseToken(e->slot->ring, e, true);
		enemyReleaseCurrentSlot(e, s);
	}
	changeState(e, s, ENEMY_ROAMING);
}

static void selectDefaultAttackState(Enemy* e, Scene* s)
{
	if (kunaiSelectDefaultAttackState(e, s))
		return;
	// FootBaton: now and then it blocks instead (its token and slot given up)
	if (isBaton(e) && e->slot && e->slot->type == SLOT_ATTACK && e->target) {
		float num = (float)(F(e)->weightBlock + F(e)->weightAttackForBlock);
		if (num > 0 && (float)sceneRandomDouble(s, "FootBaton.SelectDefaultAttackState") < (float)F(e)->weightBlock / num) {
			if (e->slot && ringHasToken(e->slot->ring, e)) {
				ringReleaseToken(e->slot->ring, e, true);
				enemyReleaseCurrentSlot(e, s);
			}
			changeState(e, s, ENEMY_BLOCKING);
			return;
		}
	}
	// FootDynamite in How To Play, allowed to attack: its one bomb, then never again
	if (isDynamite(e) && e->htpActive && e->htpCanAttack) {
		if (!e->htpPerformedAttack) {
			changeState(e, s, 40); // (StateBombThrowAttack)
			e->htpPerformedAttack = true;
			return;
		}
		htpGiveUpAttack(e, s);
		return;
	}
	if (swSelectDefaultAttackState(e, s))
		return;
	// FootJetpack: facing away, it turns round first
	if (isJetpack(e) && e->target && !charIsFacing(&e->c, &e->target->c.obj))
		changeState(e, s, 40);
	else if (isWhip(e)) // FootWhip: its whip (WhipAttack)
		changeState(e, s, 40);
	else if (e->htpActive && !e->htpCanAttack) // (EnemySpawn's: a How To Play one that doesn't attack)
		htpGiveUpAttack(e, s);
	else
		changeState(e, s, ENEMY_ATTACK_DEFAULT);
}

static bool shredderNextStateIsAttack(const Enemy* e);
static bool isParadoxShredder(const Enemy* e);
bool enemyParadoxNextStateIsAttack(const Enemy* e);
static bool isNextStateAnAttackState(const Enemy* e)
{
	if (isShredder(e)) // (Shredder's: from a slash that landed)
		return shredderNextStateIsAttack(e);
	if (e->boss && isParadoxShredder(e)) // (ParadoxShredder's: from a combo hit that landed)
		return enemyParadoxNextStateIsAttack(e);
	if (e->boss) // (Enemy's: never; EnemySpawn's has the attack states)
		return false;
	uint8_t n = e->c.nextState;
	return n == ENEMY_ATTACK_DEFAULT || n == ENEMY_ATTACK2 || n == ENEMY_ATTACK_FINISHER;
}

static void onHurtEnd(Enemy* e, Scene* s);
static void onAttackEnd(Enemy* e, Scene* s);


// ---- FootThrower ----

static bool isThrower(const Enemy* e) { return F(e)->kind == ENEMY_FOOT_THROWER; }

// Character.GetProjectileSpawnPosition (FootThrower's, a hair lower): the first anchor of the current frame, or
// the top of the frame.
static Vec3 projectileSpawnPosition(const Enemy* e)
{
	Vec3 r = charProjectileSpawnPosition(&e->c);
	if (isThrower(e))
		r.y += 0.01f;
	return r;
}

static void spawnThrowable(Enemy* e, Scene* s, Vec3 pos)
{
	Character* c = C(e);
	bool visible = c->visible;
	e->throwable = (Projectile*)sceneSpawnPooled(s, F(e)->throwablePool, pos);
	if (!e->throwable)
		return;
	int st = e->strategy;
	if (st == STRAT_JUMP_TO_POSITION || st == STRAT_JUMP_TO_POSITION_AND_ATTACK || st == STRAT_JUMP_THROUGH_TO_POSITION)
		play(e, F(e)->jumpFallAnim);
	else if (e->spawnState != SPAWN_WAIT_FOR_CAMBLOCK && e->spawnState != SPAWN_START_CAMBLOCK && !c->isThrownByOpponent &&
	         c->state != ENEMY_TOSSED && !c->grabInstigator)
		play(e, getIdleAnim(c));
	throwablePickUp(e->throwable, s, &c->obj);
	c->visible = visible;
	e->throwable->c.visible = visible;
	// (Message 63, ActorSpawned, only matters online.)
}

// Message 69: the throw.
static void throwThrowable(Enemy* e, Scene* s)
{
	if (!e->throwable)
		return;
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	Vec3 p = projectileSpawnPosition(e);
	e->throwable->c.obj.pos = (Vec3){ p.x + f->throwableSpawnOffset[0], p.y + f->throwableSpawnOffset[1],
	                                  p.z + f->throwableSpawnOffset[2] };
	Vec3 v = { f->throwHorizontalSpeed * (float)charHValue(c), 0, f->throwVerticalSpeed };
	bool g = f->throwableUseGravity;
	projectileThrow(e->throwable, s, &c->obj, e->throwAttack ? attackAt(s->attacks, e->throwAttack->projectileAttack) : NULL,
	                (Vec3){ 0, 0, g ? charGravityAccel(c) : 0 }, v,
	                (Vec3){ v.x, v.y, g ? charGravityMax(c) : 0 });
	e->throwable = NULL;
}

// Message 68: let go of it.
static void dropThrowable(Enemy* e, Scene* s)
{
	if (e->throwable)
		throwableDrop(e->throwable, s);
	e->throwable = NULL;
}

// FootThrower.StartAttack: holding something, only its throw (anything else waits).
static void startAttack(Enemy* e, Scene* s)
{
	Character* c = C(e);
	if (isThrower(e) && e->throwable && c->currentAttack != e->throwAttack)
		changeState(e, s, ENEMY_IDLE);
	else
		charStartAttack(c, s, c->currentAttack, HOMING_NORMAL, true);
	if (isGuandao(e) && c->currentAttack == e->meleeAttack) // FootGuandao.StartAttack
		e->hasAttackMissed = true;
	if (isJetpack(e))
		jetpackStartAttack(e, c->currentAttack);
}

// Enemy.BaseStateAttack
static void baseStateAttack(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		const AttackStats* a = c->currentAttack;
		if (a && a->cls == ATTACK_CLASS_ENEMY) {
			if (a->shouldChangeTargetOnStart)
				updateTarget(e, s);
			if (a->shouldFaceTarget)
				charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		}
		startAttack(e, s);
		c->wasStateInterrupted = true;
		break;
	}
	case STEP_TICK:
		if (!c->stateChanged && charUpdateAttack(c, s, dt, HOMING_NORMAL)) {
			c->wasStateInterrupted = false;
			onAttackEnd(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		enemyStopAttack(c, s, isNextStateAnAttackState(e));
		break;
	}
}

// ---- Enemy states ----

static void stateIdle(Enemy* e, Scene* s, int step, float dt);
static bool isKatana(const Enemy* e);
static bool shouldJumpStab(Enemy* e);

// Enemy.StateIdle (the base the EnemySpawn version ends with)
static void baseStateIdle(Enemy* e, Scene* s, int step, float dt)
{
	(void)s;
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		startIdleMovementAt(e, "FootJetpack.StartIdleMovement|Enemy.StateIdle");
		charStartHandleRunToIdle(&e->c, getIdleAnim(&e->c));
		if (gSurvival)
			e->c.collisionMask |= COL_CAMERA;
		break;
	case STEP_TICK:
		if (!charUpdateHandleRunToIdle(&e->c, getIdleAnim(&e->c)))
			tickIdleMovement(e, dt);
		break;
	case STEP_DESTRUCTOR:
		stopIdleMovement(e);
		break;
	}
}

static void stateLand(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charStartIdleMovement(c);
		spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
		scenePlaySound(s, F(e)->landSound);
		if (has(e, landAnimOf(e)))
			play(e, landAnimOf(e));
		break;
	case STEP_TICK:
		if (!has(e, landAnimOf(e)) || c->anim.finished)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

static void stateFall(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, has(e, F(e)->jumpFallAnim) ? F(e)->jumpFallAnim : F(e)->jumpUpAnim);
		break;
	case STEP_TICK:
		if (onGround(e))
			changeState(e, s, ENEMY_LAND);
		break;
	}
}

static void startEnemyDeathFlash(Enemy* e)
{
	if (e->deathFlashState == DEATH_FLASH_NOT_STARTED && !e->c.flash.active) {
		charStartTintedFlashUninterruptible(&e->c, &gEnemyDeathFlash, FLASH_HOLD_ON_LAST_FRAME);
		e->deathFlashState = DEATH_FLASH_FLASH;
	}
}

// Enemy.TickEnemyDeathFlash: the flash, then the dim fading in and holding.
static void tickEnemyDeathFlash(Enemy* e)
{
	Character* c = C(e);
	if (e->deathFlashState == DEATH_FLASH_NOT_STARTED || e->deathFlashState == DEATH_FLASH_FINISHED ||
	    !flashHasElapsed(&c->flash))
		return;
	switch (e->deathFlashState) {
	case DEATH_FLASH_FLASH:
		charForceStartTintedFlash(c, &gEnemyDeathDimStart, FLASH_HOLD_ON_LAST_FRAME);
		e->deathFlashState = DEATH_FLASH_DIM_START;
		break;
	case DEATH_FLASH_DIM_START:
	case DEATH_FLASH_DIM_LOOP:
		charForceStartTintedFlash(c, &gEnemyDeathDimLoop, FLASH_LOOP);
		e->deathFlashState = DEATH_FLASH_DIM_LOOP;
		break;
	case DEATH_FLASH_DIM_STOPPING:
		e->deathFlashState = DEATH_FLASH_FINISHED;
		break;
	}
}

// Enemy.EndEnemyDeathFlash (not immediate): the dim fades out.
static void endEnemyDeathFlash(Enemy* e)
{
	Character* c = C(e);
	if (e->deathFlashState == DEATH_FLASH_NOT_STARTED || e->deathFlashState == DEATH_FLASH_FINISHED)
		return;
	if (e->deathFlashState != DEATH_FLASH_FLASH && e->deathFlashState != DEATH_FLASH_DIM_STOPPING)
		charForceStartTintedFlash(c, &gEnemyDeathDimStop, FLASH_PLAY_ONCE);
	c->flash.loop = FLASH_PLAY_ONCE;
	e->deathFlashState = DEATH_FLASH_DIM_STOPPING;
}

static void stateHurt(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	// FootAxe.StateHurt: a chance to take the hurt armored and strike back
	if (step == STEP_CONSTRUCTOR && isAxe(e)) {
		e->wantsToInterruptHurtToAttack = sceneRandomDouble(s, "FootAxe.StateHurt") < (double)F(e)->interruptHurtToAttackChance;
		c->hasArmor = e->wantsToInterruptHurtToAttack;
	}
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, 0 };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		play(e, F(e)->hitstunAnim);
		charStartNormalHit(c, s, false);
		if (enemyFaceInstigatorOnHit(e)) // (FaceInstigatorOnHit)
			charFaceObject(c, attackResultInstigator(&c->currentHit));
		c->localTimer = c->hurtDuration;
		break;
	case STEP_TICK:
		charUpdateNormalHit(c, s, dt);
		if (!charIsFrozen(c)) {
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				onHurtEnd(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		charStopNormalHit(c, false);
		break;
	}
}

static void despawn(Enemy* e, Scene* s);

// Enemy.StateSlip: down on the slippery floor, then back up (or out, if that finished them).
static void stateSlip(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, 0 };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		play(e, F(e)->slipAnim);
		charEnableFallOffBottomIfKO(c);
		break;
	case STEP_TICK:
		if (c->anim.finished)
			changeState(e, s, isKO(e) ? KO_STATE : ENEMY_GET_UP);
		break;
	}
}

static void stateKnockdownFall(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		charStartKnockdownHit(c, s);
		// Enemy.StartKnockdownHit
		if (!c->currentHit.valid || !c->currentHit.damage.valid || c->currentHit.damage.knockdownVerticalImpulse.speed >= 0)
			play(e, F(e)->knockdownAscendingAnim);
		else
			play(e, F(e)->knockdownDescendingAnim);
		if (c->currentHit.valid && c->currentHit.victimHasJustDied)
			charStartPreDeath(c, s);
		c->hasFinishedLargeBounce = false;
		c->hasSpawnedLandingDust = false;
		c->isWaitingForCollisionUpdate = true;
		charEnableFallOffBottomIfKO(c);
		c->localTimer = 5;
		// EnemySpawn (bosses aren't: they keep their slot)
		if (!isBoss(e))
			e->wantsToReleaseCurrentSlot = true;
		break;
	}
	case STEP_TICK: {
		charUpdatePreDeath(c, dt);
		charUpdateKnockdownHit(c, s, dt);
		if (!c->hasStartedHitReaction)
			goto spawnPart;
		if (c->isWaitingForCollisionUpdate) {
			c->isWaitingForCollisionUpdate = false;
			goto spawnPart;
		}
		{
			bool flag = !c->isKnockdownHitPaused && !charIsOnGround(c) && c->maxSpeed.z == 0 &&
			            (float)physicsHeightAt(s->map, pos(e).x, pos(e).y, NULL) == pos(e).z;
			if ((charIsOnGround(c) || flag) && !charIsFrozen(c)) {
				if (!c->hasSpawnedLandingDust) {
					spawnDustFX(e, s, "Dustjumplanding", "DustjumpfallingBigcharacters", -0.1f);
					c->hasSpawnedLandingDust = true;
					if (isKO(e))
						sceneCameraShake(s, 1, 1, 0.04f);
				}
				if (e->applyReactionDamageOnKnockdownBounce) {
					sceneCameraShake(s, gSettings.thrownBounceShakeIntensity[0], gSettings.thrownBounceShakeIntensity[1],
					                 gSettings.thrownBounceShakeDuration);
					c->cvt->hurt(c, s, &c->reactionDamage);
					e->applyReactionDamageOnKnockdownBounce = false;
				}
				if (F(e)->canKnockdownBounce && !c->hasBounced) {
					charStartKnockdownBounce(c, s, !c->hasFinishedLargeBounce);
					c->isWaitingForCollisionUpdate = true;
					if (!animIs(e, F(e)->knockdownBounceAnim))
						play(e, F(e)->knockdownBounceAnim);
				} else {
					if (isKO(e))
						changeState(e, s, KO_STATE);
					else
						isServibot(e) ? servibotOnKnockdownFallEnd(e, s) : changeState(e, s, ENEMY_GET_UP); // OnKnockdownFallEnd
					break;
				}
			} else if (!c->hasFinishedLargeBounce && !charIsOnGround(c) && c->hasBounced && c->speed.z <= 0 && // (!ShouldKnockdownBounce)
			           c->currentHit.valid && c->currentHit.damage.knockdownGroundBounceFactor > 1) {
				c->hasBounced = false;
				c->hasFinishedLargeBounce = true;
				if (!animIs(e, F(e)->knockdownDescendingAnim))
					play(e, F(e)->knockdownDescendingAnim);
			} else if (c->speed.z <= 0 && animIs(e, F(e)->knockdownAscendingAnim) &&
			           strcmp(F(e)->knockdownDescendingAnim, F(e)->knockdownAscendingAnim) != 0) {
				play(e, F(e)->knockdownDescendingAnim);
			}
			c->localTimer -= dt;
			if (c->localTimer <= 0) {
				if (isBoss(e))
					changeState(e, s, isKO(e) ? KO_STATE : ENEMY_GET_UP);
				else
					despawn(e, s);
				break;
			}
		}
	spawnPart:
		if (isBoss(e))
			break;
		// EnemySpawn.StateKnockdownFall
		if (c->state == ENEMY_KNOCKDOWN_FALL && c->hasPreDeathTimer && c->preDeathTimer <= 0)
			despawn(e, s);
		break;
	}
	case STEP_POSTTICK:
		charPostUpdateKnockdownHit(c, s, dt);
		break;
	case STEP_DESTRUCTOR:
		if (charIsDead(c) && !isBoss(e) && !isMouserModel3(e))
			e->isActiveInWave = false; // DeactivateInWaveWhenDead (not bosses, not MouserModel3)
		charStopKnockdownHit(c);
		e->applyReactionDamageOnKnockdownBounce = false;
		break;
	}
}

static void stateGetUp(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charStartIdleMovement(c);
		play(e, F(e)->downAnim);
		scenePlaySound(s, F(e)->downSound);
		c->localTimer = F(e)->getUpDelay;
		break;
	case STEP_TICK:
		if (c->localTimer > 0) {
			c->localTimer -= dt;
			if (c->localTimer <= 0) {
				if (has(e, F(e)->getUpAnim))
					play(e, F(e)->getUpAnim);
				else
					onHurtEnd(e, s);
			}
		} else if (c->anim.finished || F(e)->getUpDelay <= 0) {
			onHurtEnd(e, s);
		}
		break;
	}
}

static void stateJump(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ f->jumpHorizontalImpulse.speed * e->jumpDir[0], f->jumpHorizontalImpulse.speed * e->jumpDir[1],
		                   f->jumpVerticalSpeed };
		c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, charGravityMax(c) };
		c->accel = (Vec3){ 0, 0, charJumpGravity(c) };
		play(e, has(e, f->jumpAnticAnim) ? f->jumpAnticAnim : f->jumpUpAnim);
		c->isWaitingForCollisionUpdate = true;
		break;
	case STEP_TICK:
		if (c->speed.z < gSettings.jumpPeakRequiredSpeed && animIs(e, f->jumpUpAnim)) {
			if (has(e, jumpPeakAnimOf(e)))
				play(e, jumpPeakAnimOf(e));
			else if (has(e, f->jumpFallAnim))
				play(e, f->jumpFallAnim);
		} else if (c->anim.finished) {
			if (animIs(e, f->jumpAnticAnim))
				play(e, f->jumpUpAnim);
			else if (animIs(e, jumpPeakAnimOf(e)))
				play(e, f->jumpFallAnim);
		} else if (c->isWaitingForCollisionUpdate) {
			c->isWaitingForCollisionUpdate = false;
		} else if (charIsOnGround(c)) {
			changeState(e, s, ENEMY_LAND);
		}
		break;
	}
}

static void stateKO(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		e->wantsToReleaseCurrentSlot = true;
		charDie(c);
		if (isThrower(e))
			dropThrowable(e, s); // (FootThrower's part runs after the rest; nothing here depends on it)
		if (!isMouserModel3(e)) // (DeactivateInWaveWhenDead)
			e->isActiveInWave = false;
		charStartDeathFX(c, s); // StartDeath (DropPickup: no enemy carries one)
		endEnemyDeathFlash(e);
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		c->accel = (Vec3){ 0, 0, c->accel.z };
		c->speed = (Vec3){ 0, 0, fminf(c->speed.z, 0) };
		c->maxSpeed = (Vec3){ 0, 0, fminf(c->maxSpeed.z, 0) };
		c->hasOverrideDecel = false;
		charEnableFallOffBottomIfKO(c);
		play(e, F(e)->koAnim);
		// EnemySpawn.StateKO
		c->localTimer = 0;
		e->isWaitingToBlink = false;
		if (!c->cls->hasDeathFX) {
			e->isWaitingToBlink = !gSettings.useEnemyDeathAnim || !F(e)->deathAnim[0] || !has(e, F(e)->deathAnim);
			if (e->isWaitingToBlink)
				c->localTimer = gSettings.enemyDeathBlinkDelay;
		}
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0) {
			if (e->isWaitingToBlink) {
				// (The blink itself is drawing only.)
				c->localTimer = gSettings.enemyDeathBlinkDuration;
				e->isWaitingToBlink = false;
			} else if (gSettings.useEnemyDeathAnim && F(e)->deathAnim[0] && has(e, F(e)->deathAnim) &&
			           !animIs(e, F(e)->deathAnim)) {
				play(e, F(e)->deathAnim);
			} else if (!gSettings.useEnemyDeathAnim || !F(e)->deathAnim[0] || !has(e, F(e)->deathAnim) || c->anim.finished) {
				despawn(e, s);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		e->deathFlashState = DEATH_FLASH_NOT_STARTED;
		charRevive(c);
		break;
	}
}

// ---- EnemySpawn states ----

// An FX from a pool at an offset from the enemy, playing an animation (NULL if the pool is used up).
static FX* spawnFXAt(Enemy* e, Scene* s, const char* path, float yOffset, const char* anim)
{
	FX* fx = fxSpawn(s, path, (Vec3){ pos(e).x, pos(e).y + yOffset, pos(e).z });
	if (fx)
		fxPlay(fx, anim);
	return fx;
}

// Enemy.SpawnDustFX: the environmental dust, small or big, at its feet (facing as it does).
static void spawnDustFX(Enemy* e, Scene* s, const char* smallAnim, const char* largeAnim, float yOffset)
{
	FX* fx = fxSpawn(s, gSettings.environmentalVFXPath, (Vec3){ pos(e).x, pos(e).y + yOffset, pos(e).z });
	if (!fx)
		return;
	fxPlay(fx, F(e)->hasBigDust ? largeAnim : smallAnim);
	fx->obj.flipped = e->c.obj.flipped;
}

static bool canFaceTarget(const Enemy* e)
{
	if (!e->target || isJetpack(e) || isMouserModel3(e) || isKrangTorso(e)) // (MouserModel3, KrangTorso: never)
		return false;
	if (isPizzaMonster(e) && !isOnGround(e)) // (PizzaMonster.CanFaceTarget: only on the ground)
		return false;
	// (FootBlocking, FootKatana, FootGuandao, a TriceratonEnforcer with its shield up: only a target on the ground)
	return !(isBlocker(e) || isKatanaKind(e->data->e.kind) || isGuandao(e) || (isEnforcer(e) && shieldActive(e->shield))) ||
	       charIsOnGround(&e->target->c);
}

// EnemySpawn.ShouldFinishBlock (with FootBlocking's forced block)
static bool shouldFinishBlock(const Enemy* e)
{
	if (isBlocker(e) && e->htpActive) // (FootBlocking in How To Play: it blocks on)
		return false;
	if (!isReadyToAttack(e) || (e->target && e->target->c.currentAttack))
		return false;
	if (isBlocker(e) && e->hasForcedBlockTimer)
		return e->forcedBlockTimer <= 0;
	return true;
}

static bool rectsIntersect(Rect a, Rect b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }

// Enemy.IsAboutToGetHit: a player facing it, attacking, whose reach (a quarter second ahead) covers it.
static bool isAboutToGetHit(const Enemy* e, const Scene* s)
{
	const float t = 0.25f;
	const Character* c = &e->c;
	for (int i = 0; i < s->playerCount; i++) {
		const Player* pl = s->players[i];
		const Character* v = &pl->c;
		if (!v->obj.active || !v->currentAttack || !v->cvt->canCurrentlyDoDamage(v) || v->isThrownByOpponent ||
		    !charIsFacing(v, &c->obj) || !charIsFacing(c, &v->obj))
			continue;
		Vec3 a = { v->accel.x * 1.0f, v->accel.y * 1.0f, v->accel.z * -1.0f };
		Vec3 p = v->obj.pos;
		if (charIsOnGround(v)) {
			int n2 = signi(v->speed.x) * charHValue(v);
			if (n2 != 0)
				p.x += v->speed.x * t + 0.5f * a.x * (float)n2 * t * t;
			int n3 = signi(v->maxSpeed.y - v->speed.y);
			if (n3 != 0)
				p.y += v->speed.y * t + 0.5f * a.y * (float)n3 * t * t;
		} else {
			p.x += v->speed.x * t + 0.5f * a.x * t * t;
			p.y += v->speed.y * t + 0.5f * a.y * t * t;
			p.z += v->speed.z * t + 0.5f * a.z * t * t;
		}
		Rect r = charGetAttackReach(v, v->currentAttack);
		if (v->obj.flipped) // OffsetExt(actor)
			r.x = -(r.w + r.x);
		r.x += (int)v->obj.pos.x;
		r.y += (int)v->obj.pos.y;
		r.y += -(int)v->obj.pos.z;
		r.x += (int)(p.x - v->obj.pos.x);
		r.y += (int)((p.y - v->obj.pos.y) - (p.z - v->obj.pos.z));
		int n = charVulnBoxCount(c);
		for (int k = 0; k < n; k++) {
			const char* name = charVulnBoxName(c, k);
			if (!strcmp(name, "ShieldBox") || !strcmp(name, "BodyShieldBox"))
				continue;
			Rect vb = charVulnBox(c, k, true);
			Rect moved = { vb.x + (int)(c->speed.x * t), vb.y + (int)(c->speed.y * t), vb.w, vb.h };
			if (rectsIntersect(rectUnion(vb, moved), r))
				return true;
		}
	}
	return false;
}

static void stateInactive(Enemy* e, Scene* s, int step, float dt)
{
	(void)s;
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		// CanBeHurtInactive
		c->canBeHurt = !isMoto(e) && (c->collisionMask & COL_PLAYFIELD) && e->strategy != STRAT_WAIT_AND_WALK_IN_DOWNWARDS &&
		               e->strategy != STRAT_WAIT_AND_WALK_IN_DOWNWARDS_AND_ATTACK;
		c->affectedByPassiveSpeed = !gSurvival;
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e); // (CanBeAffectedByPlayfieldPassiveSpeed)
		break;
	}
}

// EnemySpawn.RepositionForRunIn: just off screen on the side it faces away from.
static void repositionForRunIn(Enemy* e, Scene* s)
{
	Rect z = sceneScreenZone(s);
	Character* c = C(e);
	if (F(e)->runInOffscreenDistance > 0) {
		c->obj.pos.x = !c->obj.flipped ? (float)z.x - F(e)->runInOffscreenDistance : (float)(z.x + z.w) + F(e)->runInOffscreenDistance;
		return;
	}
	// GetCurrentFrameRect(global: false) with the flip applied, with the shown weapon's.
	const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
	Rect r = { fr->rectX, fr->rectY, fr->rectW, fr->rectH };
	if (r.w > 0 && c->obj.flipped)
		r.x = -r.w - r.x;
	if (c->hasEquip && c->equip.visible)
		r = rectUnion(r, charEquipFrameRect(c, false));
	c->obj.pos.x = !c->obj.flipped ? (float)(z.x - (r.x + r.w)) : (float)((z.x + z.w) - r.x);
}

static void stateRunIn(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		startRunning(e, s);
		c->shadowVisible = !e->hasShadowOff; // ToggleShadow(HasShadow)
		Rect z = sceneScreenZone(s);
		if (e->strategy == STRAT_RUN_IN_UPWARD) {
			const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
			c->obj.pos.y = (float)(z.y + z.h + fr->rectH);
		} else {
			repositionForRunIn(e, s);
		}
		if (e->strategy == STRAT_RUN_IN_ATTACK || e->strategy == STRAT_RUN_IN_SHOOT || (e->htpActive && !e->htpCanMove)) {
			setSeekDestination(e, true, c->obj.initialPos.x, c->obj.pos.y);
		} else if (e->strategy == STRAT_RUN_IN_UPWARD) {
			setSeekDestination(e, true, c->obj.pos.x, c->obj.initialPos.y);
			c->collideWithBoundaryY = false;
		} else {
			float n = f->runInDistanceInstance > 0 ? f->runInDistanceInstance
			                                       : (e->strategy == STRAT_RUN_IN_JUMP_KICK ? f->runInJumpKickDistance : f->runInDistance);
			setSeekDestination(e, true, !c->obj.flipped ? (float)z.x + n : (float)(z.x + z.w) - n, c->obj.pos.y);
		}
		charSetBodyEnabled(c, s, true);
		charStartIdleMovement(c);
		c->collideWithBoundaryX = false;
		c->affectedByPassiveSpeed = false;
		setTarget(e, s, NULL);
		if (e->strategy == STRAT_RUN_IN_WAIT)
			c->localTimer = f->runInWaitTime;
		break;
	}
	case STEP_TICK:
		charUpdateRunning(c, s);
		if (!e->hasSeekDestination)
			break;
		if (!hasReachedSeekDestination(e)) {
			float dx = e->seekDestination[0] - pos(e).x, dy = e->seekDestination[1] - pos(e).y;
			normalize(&dx, &dy);
			runInDirection(e, s, dx, dy, (f->runInUseWalkSpeed ? c->cls->walkSpeed : c->cls->runSpeed) * enemyMoveFactor(e),
			               (f->runInUseWalkSpeed ? c->cls->walkAcceleration : c->cls->runAcceleration) * enemyMoveFactor(e));
		} else {
			switch (e->strategy) {
			case STRAT_RUN_IN_JUMP_KICK:
				e->hasFinishedRunInJumpKick = false;
				changeState(e, s, ENEMY_JUMP_KICK);
				break;
			case STRAT_RUN_IN_ATTACK:
				e->isRunInAttack = true;
				updateTarget(e, s);
				selectDefaultAttackState(e, s);
				break;
			case STRAT_RUN_IN_DYNAMITE: // (FootDynamite.OnRunInDynamite: its bomb at its target)
				updateTarget(e, s);
				changeState(e, s, isDynamite(e) && e->target ? 40 : ENEMY_PENDING);
				break;
			case STRAT_RUN_IN_SHOOT: // (SelectDefaultShootState: Triceraton's shot)
				e->isRunInAttack = true;
				updateTarget(e, s);
				if (isTriceraton(e))
					changeState(e, s, 44);
				break;
			case STRAT_RUN_IN_WAIT:
				if (strcmp(animName(e), getIdleAnim(c)) != 0) {
					startIdleMovement(e);
					play(e, getIdleAnim(c));
				}
				c->localTimer -= dt;
				if (c->localTimer <= 0)
					changeState(e, s, ENEMY_PENDING);
				break;
			case STRAT_RUN_IN_BLOCK_AND_WAIT:
				if (isBlocker(e)) {
					// FootBlocking.DoBlockAndWait
					e->hasForcedBlockTimer = true;
					e->forcedBlockTimer = F(e)->runInBlockAndWaitDuration;
					changeState(e, s, ENEMY_BLOCKING);
				} else {
					changeState(e, s, ENEMY_PENDING);
				}
				break;
			default:
				changeState(e, s, ENEMY_PENDING);
				break;
			}
		}
		break;
	case STEP_DESTRUCTOR:
		c->collideWithBoundaryX = true;
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e); // (CanBeAffectedByPlayfieldPassiveSpeed)
		if (gSurvival)
			c->collisionMask |= COL_CAMERA;
		if (e->strategy == STRAT_RUN_IN_UPWARD)
			c->collideWithBoundaryY = true;
		charEndRunning(c, s);
		break;
	}
}

static void stateWalkInDownwards(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->affectedByPassiveSpeed = false;
		setSeekDestination(e, true, c->obj.pos.x, c->obj.pos.y + f->waitAndWalkInDownwardsDistance);
		play(e, getWalkAnim(e));
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK: {
		if (!hasReachedSeekDestination(e)) {
			float dx = e->seekDestination[0] - pos(e).x, dy = e->seekDestination[1] - pos(e).y;
			normalize(&dx, &dy);
			walkInDirection(e, dx, dy, c->cls->walkSpeed * enemyMoveFactor(e), c->cls->walkAcceleration * enemyMoveFactor(e), true);
			break;
		}
		bool done = true;
		if (f->postWalkInDownwardsAnimation[0] && has(e, f->postWalkInDownwardsAnimation)) {
			done = false;
			if (!animIs(e, f->postWalkInDownwardsAnimation)) {
				startIdleMovement(e);
				play(e, f->postWalkInDownwardsAnimation);
			} else if (c->anim.finished) {
				done = true;
			}
		}
		if (!done)
			break;
		c->wasStateInterrupted = false;
		if (e->strategy == STRAT_WAIT_AND_WALK_IN_DOWNWARDS_AND_ATTACK)
			selectDefaultAttackState(e, s);
		else
			changeState(e, s, ENEMY_PENDING);
		break;
	}
	case STEP_DESTRUCTOR:
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e); // (CanBeAffectedByPlayfieldPassiveSpeed)
		if (e->strategy == STRAT_BILLBOARD) // (out of the billboard: the playfield again)
			c->collisionMask |= COL_PLAYFIELD;
		charRepositionOutsideWalls(c, s);
		if (isThrower(e) && !c->wasStateInterrupted)
			spawnThrowable(e, s, projectileSpawnPosition(e));
		break;
	}
}

static void stateJumpKick(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = e->jumpKickAttack;
		startAttack(e, s);
		charResetSpeed(c);
		if (e->strategy == STRAT_RUN_IN_JUMP_KICK && !e->hasFinishedRunInJumpKick) {
			for (int i = 0; i < 2; i++) {
				c->homingTimer[i] = 0;
				c->hasHomingTimer[i] = true; // (_homingTimer = 0f, not null)
				c->homingTarget[i] = NULL;
			}
		}
		break;
	case STEP_TICK: {
		if (!(c->collisionMask & COL_CAMERA) && isFullyOnScreen(e, s))
			c->collisionMask |= COL_CAMERA;
		int before = c->attackState;
		charUpdateAttack(c, s, dt, HOMING_NORMAL);
		if (before == ATTACK_STATE_ANTIC && c->attackState == ATTACK_STATE_DELIVERY) {
			float vx = 1.0f * (float)charHValue(c), vy = 0.0f * (float)charHValue(c);
			c->speed = (Vec3){ vx * f->jumpKickHorizontalImpulse.speed, vy * f->jumpKickHorizontalImpulse.speed, f->jumpKickVerticalSpeed };
			if (f->jumpKickHorizontalImpulse.deceleration == 0)
				c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, charGravityMax(c) };
			else
				c->maxSpeed = (Vec3){ 0.0f * charGravityMax(c), 0.0f * charGravityMax(c), 1.0f * charGravityMax(c) };
			c->accel = (Vec3){ f->jumpKickHorizontalImpulse.deceleration, f->jumpKickHorizontalImpulse.deceleration,
			                   charGravityAccel(c) };
			FX* fx = spawnFXAt(e, s, gSettings.environmentalVFXPath, -0.1f, "DustJump");
			if (fx)
				fx->obj.flipped = c->obj.flipped;
			c->isWaitingForCollisionUpdate = true;
		}
		if (c->isWaitingForCollisionUpdate) {
			c->isWaitingForCollisionUpdate = false;
			break;
		}
		if ((c->speed.x != 0 && !charIsOnGround(c)) || c->attackState == ATTACK_STATE_ANTIC)
			break;
		if (c->attackState == ATTACK_STATE_DELIVERY && !charIsFrozen(c)) {
			if (charIsOnGround(c)) {
				c->cvt->onAttackRecoveryStart(c, s);
				c->maxSpeed = (Vec3){ 0.0f * charGravityMax(c), 0.0f * charGravityMax(c), 1.0f * charGravityMax(c) };
				play(e, c->currentAttack->animRecovery);
				spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
			} else {
				changeState(e, s, ENEMY_FALL);
				break;
			}
		}
		if (c->anim.finished && c->attackState == ATTACK_STATE_RECOVERY) {
			changeState(e, s, ENEMY_PENDING);
			break;
		}
		break;
	}
	case STEP_DESTRUCTOR:
		enemyStopAttack(c, s, false);
		if (!gSurvival)
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		if (e->strategy == STRAT_RUN_IN_JUMP_KICK)
			e->hasFinishedRunInJumpKick = true;
		e->hasTriedToCounterAttack = false;
		break;
	}
}

static void stateGroundPound(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = e->groundPoundAttack;
		startAttack(e, s);
		c->hasAttackLoopTimer = false;
		c->shadowVisible = !e->hasShadowOff; // ToggleShadow(HasShadow)
		charResetSpeed(c);
		updateTarget(e, s);
		if (e->target && rectContainsPoint(rectOffset(f->groundPoundZone, (int)pos(e).x, (int)pos(e).y),
		                                   e->target->c.obj.pos.x, e->target->c.obj.pos.y))
			c->obj.pos = (Vec3){ e->target->c.obj.pos.x, e->target->c.obj.pos.y, c->obj.pos.z };
		else
			setTarget(e, s, NULL);
		c->canBeHurt = false;
		break;
	case STEP_TICK:
		charUpdateAttack(c, s, dt, HOMING_NORMAL);
		if (c->maxSpeed.x == 0 && c->maxSpeed.y == 0 && c->maxSpeed.z == 0 && c->attackState == ATTACK_STATE_DELIVERY) {
			charSetBodyEnabled(c, s, true);
			c->speed = (Vec3){ 0, 0, -f->groundPoundInitialSpeed };
			c->accel = (Vec3){ 0, 0, f->groundPoundAcceleration };
			c->maxSpeed = (Vec3){ 0, 0, -f->groundPoundMaxSpeed };
			spawnFXAt(e, s, gSettings.hitVFXPath, 0.1f, "Verticalslicefx");
		}
		if (charIsOnGround(c) && c->attackState == ATTACK_STATE_DELIVERY && !charIsFrozen(c)) {
			c->cvt->onAttackRecoveryStart(c, s);
			play(e, c->currentAttack->animRecovery);
			c->canBeHurt = true;
			sceneCameraShake(s, 0, 2, 0.2f);
			FX* fx = spawnFXAt(e, s, gSettings.hitVFXPath, 0.1f, "Hitsparkoverhead");
			if (fx)
				fx->obj.flipped = c->speed.x < 0;
			spawnFXAt(e, s, gSettings.environmentalVFXPath, 0.1f, "Dustimpactground2");
		}
		if (c->anim.finished && c->attackState == ATTACK_STATE_RECOVERY) {
			setTarget(e, s, NULL);
			changeState(e, s, ENEMY_PENDING);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		setTarget(e, s, NULL);
		enemyStopAttack(c, s, false);
		break;
	}
}

static void statePending(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		charStartHandleRunToIdle(&e->c, getIdleAnim(&e->c));
		setTarget(e, s, NULL);
		startIdleMovementAt(e, "FootJetpack.StartIdleMovement|EnemySpawn.StatePending");
		break;
	case STEP_TICK:
		if (charUpdateHandleRunToIdle(&e->c, getIdleAnim(&e->c)))
			break;
		tickIdleMovement(e, dt);
		updateTarget(e, s);
		if (e->target) {
			changeState(e, s, canAcquireCombatRingSlot(e) ? ENEMY_ROAMING : ENEMY_IDLE);
			break;
		}
		if (onGround(e) && F(e)->specificBehavior == BEHAVIOR_JUMPER)
			charStartJump(&e->c, gSettings.jumpImpulse, true);
		break;
	case STEP_DESTRUCTOR:
		stopIdleMovement(e);
		break;
	}
}

static void stateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	switch (step) {
	case STEP_CONSTRUCTOR:
		charTurnToFace(&e->c, e->target ? &e->target->c.obj : NULL);
		startIdleMovementAt(e, "FootJetpack.StartIdleMovement|EnemySpawn.StateRoaming");
		play(e, getIdleAnim(&e->c));
		break;
	case STEP_TICK:
		tickIdleMovement(e, dt);
		if (!e->target) {
			changeState(e, s, ENEMY_PENDING);
			break;
		}
		if (!checkCombatRingSlot(e, s, dt) && !e->c.obj.visibleOnScreen && !e->c.col.insidePit) {
			// "Enemy stuck; snapping in." (TeleportTo)
			e->c.obj.pos = e->target->c.obj.pos;
			sceneInvalidate(s, &e->c.obj);
		}
		if (e->slot)
			changeState(e, s, ENEMY_SEEKING);
		break;
	case STEP_DESTRUCTOR:
		stopIdleMovement(e);
		break;
	}
}

// EnemySpawn.FindCounterPunchVictim (Foot soldiers only)
static Player* findCounterPunchVictim(Enemy* e, Scene* s)
{
	if ((F(e)->kind != ENEMY_FOOT_SOLDIER && F(e)->kind != ENEMY_FOOT_MOTORCYCLE_RIDER) || !e->counterPunchAttack ||
	    e->htpActive)
		return NULL;
	float n = 0.04f;
	Rect reach = charGetAttackReach(&e->c, e->counterPunchAttack);
	// Rectangle.OffsetExt(this): mirrored when facing left, moved by the position (X, Y).
	Rect value = reach;
	if (e->c.obj.flipped)
		value.x = -(value.w + value.x);
	value = rectOffset(value, (int)pos(e).x, (int)pos(e).y);
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		Character* pc = &p->c;
		if (!pc->obj.active || !playerIsInDiveKick(p) || !charIsFacing(pc, &e->c.obj) || !charIsFacing(&e->c, &pc->obj))
			continue;
		Vec3 a = { pc->accel.x * 1.0f, pc->accel.y * 1.0f, pc->accel.z * -1.0f };
		Vec3 v2 = { pc->obj.pos.x + pc->speed.x * n + 0.5f * a.x * n * n, pc->obj.pos.y + pc->speed.y * n + 0.5f * a.y * n * n,
		            pc->obj.pos.z + pc->speed.z * n + 0.5f * a.z * n * n };
		Vec3 d = { v2.x - pc->obj.pos.x, v2.y - pc->obj.pos.y, v2.z - pc->obj.pos.z };
		for (int j = 0; j < charVulnBoxCount(pc); j++) {
			Rect vb = charVulnBox(pc, j, true);
			vb = rectOffset(vb, (int)d.x, (int)(d.y - d.z));
			if (rectIntersects(vb, value))
				return p;
		}
	}
	return NULL;
}

// EnemySpawn.TryQuickMeleeAttack
static bool tryQuickMeleeAttack(Enemy* e, Scene* s, Player* p)
{
	if (isReadyToAttack(e) && e->slot && e->meleeAttack && p && charIsOnGround(&p->c) && e->hasQuickMeleeReach && isOnGround(e) &&
	    !e->htpActive) {
		Rect saved = e->currentAttackReach;
		e->currentAttackReach = e->quickMeleeReach;
		e->wantsToQuickMelee = true;
		bool flag = false;
		CombatRing* r = ring(p);
		Vec3 l = slotPosition(&r->slots[RING_ATTACK_LEFT], s, e), rt = slotPosition(&r->slots[RING_ATTACK_RIGHT], s, e);
		Vec3 me = pos(e), pp = p->c.obj.pos;
		float n = dist2(me.x, me.y, l.x, l.y), n2 = dist2(me.x, me.y, rt.x, rt.y), n3 = dist2(me.x, me.y, pp.x, pp.y);
		float n4 = 8.0f + enemyCurrentAttackReachX(e);
		float n5 = n4 * n4;
		const CombatRingSlot* L = &r->slots[RING_ATTACK_LEFT], *R = &r->slots[RING_ATTACK_RIGHT];
		if (((n < 25 || (n < n2 && n3 < n5)) && (!L->occupant || L->occupant == e)) ||
		    ((n2 < 25 || (n2 < n && n3 < n5)) && (!R->occupant || R->occupant == e)))
			flag = true;
		e->currentAttackReach = saved;
		e->wantsToQuickMelee = false;
		if (flag && ringRequestToken(r, e, false))
			return true;
	}
	return false;
}

// (How To Play, pulled to the player: its distance checks no longer than HOW_TO_PLAY_MAGNETIZED_DISTANCE_CHECK_TIME)
static void htpMagnetizedDistanceCheck(Enemy* e, Scene* s, const char* site)
{
	if (!e->htpMagnetized)
		return;
	float t = sceneRandomFloat(s, site, 0.05f, 0.15f);
	if (t < e->distanceCheckTimer)
		e->distanceCheckTimer = t;
}

static void stateIdle(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		float num = (float)(f->weightAttack + f->weightGrab);
		e->preferGrabSlot = num > 0 && (float)sceneRandomDouble(s, "EnemySpawn.StateIdle") < (float)f->weightGrab / num;
		e->distanceCheckTimer = sceneRandomFloat(s, "EnemySpawn.StateIdle", f->distanceCheckTime.min, f->distanceCheckTime.max);
		htpMagnetizedDistanceCheck(e, s, "EnemySpawn.StateIdle");
		break;
	}
	case STEP_TICK:
		// FootBlocking in How To Play: it stands, blocking once its target comes close (none of EnemySpawn's idle)
		if (isBlocker(e) && e->htpActive) {
			updateTarget(e, s);
			if ((e->target && sqrtf(dist2(e->target->c.obj.pos.x, e->target->c.obj.pos.y, pos(e).x, pos(e).y)) < 88.0f) ||
			    isAboutToGetHit(e, s))
				changeState(e, s, ENEMY_BLOCKING);
			return;
		}
		if (isBoomerang(e) && tryQuickMeleeAttack(e, s, e->target)) { // FootBoomerang.StateIdle
			changeState(e, s, ENEMY_QUICK_MELEE_ATTACK);
			return;
		}
		if ((isBlocker(e) || (isKatana(e) && !isBaton(e))) && isAboutToGetHit(e, s)) { // FootBlocking, FootKatana
			changeState(e, s, ENEMY_BLOCKING);
			return;
		}
		if (isKatana(e) && shouldJumpStab(e)) {
			changeState(e, s, ENEMY_KATANA_MOVE_TO_JUMP);
			return;
		}
		if (charUpdateHandleRunToIdle(c, getIdleAnim(c)))
			return;
		updateTarget(e, s);
		if (!e->target) {
			changeState(e, s, ENEMY_PENDING);
			return;
		}
		checkCombatRingSlot(e, s, dt);
		if (!e->slot) {
			changeState(e, s, ENEMY_ROAMING);
			return;
		}
		if (!e->hasTriedToCounterAttack) {
			Player* p = findCounterPunchVictim(e, s);
			if (p) {
				e->hasTriedToCounterAttack = true;
				if (sceneRandomDouble(s, "EnemySpawn.StateIdle") < (double)f->counterAttackChance) {
					setTarget(e, s, p);
					changeState(e, s, ENEMY_COUNTER_ATTACK);
					return;
				}
			}
		}
		if (canFaceTarget(e) && fabsf(e->target->c.obj.pos.x - pos(e).x) >= 8)
			charTurnToFace(c, &e->target->c.obj);
		{
			Vec3 sp = slotPos(e, s);
			setSeekDestination(e, true, sp.x, sp.y);
		}
		e->distanceCheckTimer -= dt;
		if (e->distanceCheckTimer <= 0 && e->slot && e->hasReachedBuzzPosition &&
		    (e->slot->type == SLOT_ATTACK || e->slot->type == SLOT_GRAB)) {
			if (isReadyToAttack(e))
				changeState(e, s, ENEMY_SEEKING);
			return;
		}
		{
			bool flag = tryStartAttack(e, false);
			if (e->distanceCheckTimer <= 0 || flag) {
				Vec3 p = pos(e);
				bool far = dist2(p.x, p.y, e->seekDestination[0], e->seekDestination[1]) > 25;
				float reachMin;
				if (far) {
					if (e->slot->type == SLOT_ATTACK && !enemyAttackReachXMin(e, &reachMin)) {
						Vec3 t = e->target->c.obj.pos;
						float dy = t.y - p.y;
						bool b = t.x > e->seekDestination[0];
						Range range = { b ? e->seekDestination[0] : t.x, b ? t.x : e->seekDestination[0] };
						far = !rangeIsWithin(e->defaultAttack->depth, dy) || !rangeIsWithin(range, p.x);
					}
					if (far) {
						if (flag)
							ringReleaseToken(e->slot->ring, e, false);
						if (!e->strictlyWaitToSeekAgain || e->distanceCheckTimer <= 0)
							changeState(e, s, ENEMY_SEEKING);
						return;
					}
				}
				e->distanceCheckTimer = sceneRandomFloat(s, "EnemySpawn.StateIdle", f->distanceCheckTime.min, f->distanceCheckTime.max);
				htpMagnetizedDistanceCheck(e, s, "EnemySpawn.StateIdle");
			}
			if (flag) {
				selectDefaultAttackState(e, s);
				return;
			}
		}
		if (onGround(e) && f->specificBehavior == BEHAVIOR_JUMPER)
			charStartJump(c, gSettings.jumpImpulse, true);
		// (How To Play: off its slot's spot, after it again; there, it waits without Enemy's idle)
		if (e->htpActive) {
			Vec3 p = pos(e);
			if (dist2(p.x, p.y, e->seekDestination[0], e->seekDestination[1]) > 25)
				changeState(e, s, ENEMY_SEEKING);
			return;
		}
		break;
	case STEP_DESTRUCTOR:
		e->strictlyWaitToSeekAgain = false;
		break;
	}
	baseStateIdle(e, s, step, dt);
}

static void stateSeeking(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charStartWalking(c, s);
		e->hasSeekDestination = false;
		e->hasLastMovementDir = false;
		c->localTimer = 0.3f;
		e->hasReachedBuzzPosition = false;
		break;
	case STEP_TICK: {
		if (isBlocker(e) && e->htpActive) { // (FootBlocking in How To Play: back to standing)
			changeState(e, s, ENEMY_IDLE);
			return;
		}
		if (isBoomerang(e) && tryQuickMeleeAttack(e, s, e->target)) { // FootBoomerang.StateSeeking
			changeState(e, s, ENEMY_QUICK_MELEE_ATTACK);
			return;
		}
		if ((isBlocker(e) || isKatana(e)) && isAboutToGetHit(e, s)) { // FootBlocking, FootKatana
			changeState(e, s, ENEMY_BLOCKING);
			return;
		}
		if (isKatana(e) && shouldJumpStab(e)) {
			changeState(e, s, ENEMY_KATANA_MOVE_TO_JUMP);
			return;
		}
		charUpdateWalking(c, s);
		if (!charIsFrozen(c) && !onGround(e) && !isRodney(e) && !isBuzzer(e) && !isJetpack(e) && !isJumperGrabber(e) &&
		    !isKnucklehead(e) && !isMouserModel3(e) && !isKrangTorso(e)) { // (CanFall)
			changeState(e, s, ENEMY_FALL);
			break;
		}
		if (!e->hasTriedToCounterAttack) {
			Player* p = findCounterPunchVictim(e, s);
			if (p) {
				e->hasTriedToCounterAttack = true;
				if (sceneRandomDouble(s, "EnemySpawn.StateSeeking") < (double)f->counterAttackChance) {
					setTarget(e, s, p);
					changeState(e, s, ENEMY_COUNTER_ATTACK);
					break;
				}
			}
		}
		{
			Rect z = sceneScreenZone(s);
			Rect body = { (int)pos(e).x + c->box.x, (int)pos(e).y + c->box.y, c->box.w, c->box.h };
			if (!rectContainsRect(z, body))
				e->combatRingUpdateTimer = 0;
		}
		checkCombatRingSlot(e, s, dt);
		if (!e->slot) {
			changeState(e, s, ENEMY_ROAMING);
			break;
		}
		if (!e->hasTriedOpportunityAttack) {
			bool done = false;
			for (int i = 0; i < s->playerCount; i++) {
				Player* p = s->players[i];
				if (p->c.obj.active && playerCanBeAttacked(p) && charIsFacing(c, &p->c.obj) && tryQuickMeleeAttack(e, s, p)) {
					e->hasTriedOpportunityAttack = true;
					if (sceneRandomDouble(s, "EnemySpawn.StateSeeking") < (double)f->opportunityAttackChance[s->difficulty]) {
						setTarget(e, s, p);
						changeState(e, s, ENEMY_QUICK_MELEE_ATTACK);
						done = true;
						break;
					}
					ringReleaseToken(ring(p), e, false);
				}
			}
			if (done)
				break;
		}
		if (!e->isSeekingBuzzPositionToAttack) {
			if (e->isSeekingBuzzPosition) {
				if (isReadyToAttack(e) && e->slot && (e->slot->type == SLOT_ATTACK || e->slot->type == SLOT_GRAB)) {
					Vec3 sp = slotPos(e, s);
					setSeekDestination(e, true, sp.x, sp.y);
					e->isSeekingBuzzPosition = false;
					if (e->hasSeekDestination &&
					    !ringValidateSeekDestinationAngle(e->slot->ring, e, e->seekDestination[0], e->seekDestination[1])) {
						float bx, by;
						if (ringGetBuzzPosition(ring(e->target), s, e, true, &bx, &by)) {
							setSeekDestination(e, true, bx, by);
							e->isSeekingBuzzPositionToAttack = true;
						}
					}
					e->clientGetLocalSeekPosition = false;
					e->hasLastMovementDir = false;
				}
			} else {
				Vec3 sp = slotPos(e, s);
				setSeekDestination(e, true, sp.x, sp.y);
				e->clientGetLocalSeekPosition = true;
				if (!e->hasSeekDestination)
					break;
				if (!ringValidateSeekDestinationAngle(e->slot->ring, e, e->seekDestination[0], e->seekDestination[1]) && e->target) {
					float bx, by;
					if (ringGetBuzzPosition(ring(e->target), s, e, true, &bx, &by)) {
						setSeekDestination(e, true, bx, by);
						e->clientGetLocalSeekPosition = false;
						e->isSeekingBuzzPosition = true;
						e->hasLastMovementDir = false;
						break;
					}
				}
				if (!isKnucklehead(e) && !isTriceraton(e) && !isServibot(e) && !isStoneWarrior(e) && !isReadyToAttack(e) && e->target && e->slot && // (BuzzOnAttackNotReady)
				    (e->slot->type == SLOT_ATTACK || e->slot->type == SLOT_GRAB)) {
					float bx, by;
					if (ringGetBuzzPosition(ring(e->target), s, e, false, &bx, &by)) {
						setSeekDestination(e, true, bx, by);
						e->clientGetLocalSeekPosition = false;
						e->isSeekingBuzzPosition = true;
						e->hasLastMovementDir = false;
					}
				}
			}
		}
		if (e->hasSeekDestination && !charHasFlyingVehicle(&e->c) && !isJetpack(e) && !isKrangTorso(e)) // (not on a hover board, not IsFlying)
			seekAvoidPits(e, s);
		float mx, my;
		handleSeekMovement(e, s, dt, &mx, &my);
		if (canFaceTarget(e)) {
			Vec3 t = e->target->c.obj.pos, p = pos(e);
			float n = dist2(p.x, p.y, t.x, t.y);
			if (f->alwaysFaceTargetDist < 0 || (n < e->alwaysFaceTargetDistSqr && fabsf(t.x - p.x) >= 8))
				charTurnToFace(c, &e->target->c.obj);
		}
		if (e->target && f->jumpKickChance > 0 && !e->hasTriedToJumpKick && isReadyToAttack(e)) {
			const AttackStats* jk = e->jumpKickAttack;
			Vec3 p = pos(e);
			Rect r = { (int)(c->obj.flipped ? (p.x - jk->homingLength - 1.0f) : (p.x + jk->homingLength / 2.0f)),
			           (int)(p.y - jk->homingRadius), (int)jk->homingLength / 2, (int)jk->homingRadius * 2 };
			Character* tc = &e->target->c;
			if (rectContainsPoint(r, tc->obj.pos.x, tc->obj.pos.y) &&
			    rangeIntersects(rangeOffset(jk->depth, p.y), charVulnBoxDepth(tc))) {
				if (tc->obj.active && tc->bodyEnabled && !charIsDead(tc) && tc->obj.pos.z <= p.z) {
					e->hasTriedToJumpKick = true;
					if (sceneRandomDouble(s, "EnemySpawn.StateSeeking") < (double)f->jumpKickChance && tryStartAttack(e, false) &&
					    !e->htpActive) {
						changeState(e, s, ENEMY_JUMP_KICK);
						break;
					}
				}
			}
		}
		if (e->hasSeekDestination && !isMouserModel3(e) && isOnGround(e) && hasReachedSeekDestination(e)) { // (CanReachSeekDestination)
			bool wantsToGrab = e->slot && e->slot->type == SLOT_GRAB;
			if (!wantsToGrab) {
				if (e->shouldTryToAttackAtSeekDestination && !e->isSeekingBuzzPositionToAttack && tryStartAttack(e, false)) {
					selectDefaultAttackState(e, s);
				} else {
					if (e->isSeekingBuzzPositionToAttack) {
						e->isSeekingBuzzPositionToAttack = false;
						e->hasLastMovementDir = false;
						break;
					}
					if (e->isSeekingBuzzPosition) {
						if (!e->htpMagnetized) {
							float r = sceneRandomFloat(s, "EnemySpawn.StateSeeking", f->attackCooldownMinAfterBuzz.min,
							                           f->attackCooldownMinAfterBuzz.max) * enemyCooldownFactor(e);
							e->attackCooldownTimer = fmaxf(e->attackCooldownTimer, r);
						}
						e->hasReachedBuzzPosition = true;
					}
					changeState(e, s, ENEMY_IDLE);
				}
				break;
			}
			extern bool enemyTryStartGrabTarget(Enemy * e, Scene * s);
			if (enemyTryStartGrabTarget(e, s)) {
				changeState(e, s, ENEMY_GRAB);
				break;
			}
		}
		if (!(mx != 0 || my != 0) || isJumperGrabber(e) || isMouserModel3(e)) // (UseSeekDestinationAngleThresholdAbort)
			break;
		if (e->hasLastMovementDir && !e->hasDirOverrideX && !e->hasDirOverrideY) {
			if (fabsf(parisAngleBetween(e->lastMovementDir[0], e->lastMovementDir[1], mx, my)) > 0.7853982f) {
				e->strictlyWaitToSeekAgain = true;
				changeState(e, s, ENEMY_IDLE);
				break;
			}
			c->localTimer -= dt;
			if (c->localTimer <= 0) {
				e->lastMovementDir[0] = mx;
				e->lastMovementDir[1] = my;
				c->localTimer += 0.3f;
			}
		} else {
			e->hasLastMovementDir = true;
			e->lastMovementDir[0] = mx;
			e->lastMovementDir[1] = my;
		}
		break;
	}
	case STEP_POSTTICK:
		if (e->hasSeekDestination && !isRodney(e) && !isBuzzer(e) && !isJetpack(e) && !isJumperGrabber(e) && !isKnucklehead(e) &&
		    !isMouserModel3(e) && !isServibot(e) && !isStoneWarrior(e) && !isKrangTorso(e) && // (CanStepJump)
		    (charHasCollidedWithPlayfieldOnX(c) || charHasCollidedWithPlayfieldOnY(c))) {
			float vx = e->seekDestination[0] - pos(e).x, vy = e->seekDestination[1] - pos(e).y;
			normalize(&vx, &vy);
			float stepHeight;
			if ((vx != 0 || vy != 0) && charDetectStep(c, s, &stepHeight) && stepHeight > gSettings.maxHopStepSize &&
			    pos(e).z + gSettings.enemyReachableHeight >= stepHeight) {
				e->jumpDir[0] = vx;
				e->jumpDir[1] = vy;
				changeState(e, s, ENEMY_JUMP);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		stopWalk(e);
		charEndWalking(c, s);
		e->isSeekingBuzzPosition = false;
		e->isSeekingBuzzPositionToAttack = false;
		e->hasTriedOpportunityAttack = false;
		e->hasDirOverrideX = e->hasDirOverrideY = false;
		break;
	}
}

static void stateCounterAttack(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_CONSTRUCTOR) {
		e->c.currentAttack = e->counterPunchAttack;
		if (e->target) {
			const DamageInfo* d = charAttackBoxDamage(&e->target->c, 0);
			if (d)
				charAddHitToProcessed(&e->c, d);
		}
	} else if (step == STEP_DESTRUCTOR) {
		e->hasTriedToJumpKick = false;
	}
	baseStateAttack(e, s, step, dt);
}

static void stateAttackDefault(Enemy* e, Scene* s, int step, float dt)
{
	if (isThrower(e)) {
		if (step == STEP_CONSTRUCTOR) {
			if (e->throwable) {
				e->defaultAttack = e->throwAttack;
				charFaceObject(C(e), e->target ? &e->target->c.obj : NULL);
			} else {
				e->defaultAttack = e->meleeAttack;
			}
		} else if (step == STEP_DESTRUCTOR && !e->throwable) {
			e->currentAttackReach = charGetAttackReach(C(e), e->meleeAttack);
		}
	}
	if (step == STEP_CONSTRUCTOR) {
		e->c.currentAttack = e->defaultAttack;
		e->consecutiveAttackCount++;
	} else if (step == STEP_DESTRUCTOR) {
		e->hasTriedToJumpKick = false;
		e->hasTriedToCounterAttack = false;
	}
	baseStateAttack(e, s, step, dt);
	// FootAxe.StateAttackDefault: it holds its wind-up
	if (isAxe(e)) {
		if (step == STEP_CONSTRUCTOR) {
			C(e)->hasAttackLoopTimer = true;
			C(e)->attackLoopTimer = F(e)->anticDuration;
		} else if (step == STEP_DESTRUCTOR) {
			e->wantsToInterruptHurtToAttack = false;
		}
	}
}

static void stateAttack2(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_CONSTRUCTOR)
		e->c.currentAttack = e->attack2;
	baseStateAttack(e, s, step, dt);
}

static void stateAttackFinisher(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_CONSTRUCTOR)
		e->c.currentAttack = e->attackFinisher;
	baseStateAttack(e, s, step, dt);
}

static void stateQuickMeleeAttack(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_CONSTRUCTOR) {
		e->c.currentAttack = e->meleeAttack;
		e->consecutiveAttackCount++;
	}
	baseStateAttack(e, s, step, dt);
}

// EnemySpawn.StateJumpToPosition: the spawn's jump at its angles and speed; landing, it attacks
// (JumpToPositionAndAttack), plays its landing first (JumpThroughToPosition) or lands.
static void stateJumpToPosition(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->isWaitingForCollisionUpdate = true;
		float h = 3.14159265f / 180.0f * e->jumpToPositionAngleHorizontal;
		float v = 3.14159265f / 180.0f * e->jumpToPositionAngleVertical;
		float hx = (float)cos(h), hy = (float)sin(h), vx = (float)cos(v), vy = (float)sin(v);
		hx = fabsf(hx) < 1e-7f ? 0 : hx;
		hy = fabsf(hy) < 1e-7f ? 0 : hy;
		vx = fabsf(vx) < 1e-7f ? 0 : vx;
		vy = fabsf(vy) < 1e-7f ? 0 : vy;
		Vec3 d = { vx * hx, vx * hy, vy };
		if (c->obj.flipped) // (InvertFacing)
			d.x = -d.x;
		c->speed = (Vec3){ d.x * f->jumpToPositionSpeed, d.y * f->jumpToPositionSpeed, d.z * f->jumpToPositionSpeed };
		c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, charGravityMax(c) };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->affectedByPassiveSpeed = false;
		if (e->strategy == STRAT_STONE_WARRIOR_JUMP_FROM_PIT) // (StoneWarrior.StateJumpToPosition, after)
			swOpenNearestLavaPit(e, s);
		break; // (CanBeMovedByClientAttack: online only)
	}
	case STEP_TICK:
		if (!c->displacementEnabled)
			break;
		if (c->isWaitingForCollisionUpdate) {
			c->isWaitingForCollisionUpdate = false;
		} else if (charIsOnGround(c)) {
			switch (e->strategy) {
			case STRAT_JUMP_TO_POSITION_AND_ATTACK:
				spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
				selectDefaultAttackState(e, s);
				break;
			case STRAT_JUMP_THROUGH_TO_POSITION:
				if (animIs(e, f->jumpThroughLandAnimation)) {
					if (c->anim.finished)
						changeState(e, s, ENEMY_IDLE);
				} else {
					spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
					startIdleMovement(e);
					play(e, f->jumpThroughLandAnimation);
				}
				break;
			default:
				changeState(e, s, ENEMY_LAND);
				break;
			}
		} else if (e->strategy != STRAT_JUMP_THROUGH_TO_POSITION) {
			if (animIs(e, jumpPeakAnimOf(e))) {
				if (c->anim.finished)
					play(e, c->speed.z > 0 ? f->jumpUpAnim : f->jumpFallAnim);
			} else if (c->speed.z < 0 && animIs(e, f->jumpUpAnim)) {
				play(e, f->jumpFallAnim);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e); // (CanBeAffectedByPlayfieldPassiveSpeed)
		if (gSurvival)
			c->collisionMask |= COL_CAMERA;
		break;
	}
}

static void stateRetreating(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (e->slot)
			e->wantsToReleaseCurrentSlot = true;
		c->speed = (Vec3){ f->retreatHorizontalImpulse.speed * (float)(-charHValue(c)), 0, f->retreatVerticalSpeed };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->accel = (Vec3){ f->retreatHorizontalImpulse.deceleration, 0, charGravityAccel(c) };
		play(e, "RetreatStart");
		{
			FX* fx = spawnFXAt(e, s, gSettings.environmentalVFXPath, 0.1f, "DustSliding");
			if (fx)
				fx->obj.flipped = c->speed.x < 0;
		}
		c->isWaitingForCollisionUpdate = true;
		c->collisionMask |= COL_CAMERA;
		break;
	case STEP_TICK:
		if (c->anim.finished && animIs(e, "RetreatStart")) {
			play(e, "RetreatMidair");
		} else if (c->isWaitingForCollisionUpdate) {
			c->isWaitingForCollisionUpdate = false;
		} else if (c->speed.z < 0 && animIs(e, "RetreatMidair") &&
		           pos(e).z - (float)physicsHeightAt(s->map, pos(e).x, pos(e).y, NULL) < 8) {
			play(e, "RetreatMidairEnd");
		} else if (charIsOnGround(c)) {
			c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
			if (!animIs(e, "RetreatLanding")) {
				play(e, "RetreatLanding");
				spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
			} else if (c->anim.finished && animIs(e, "RetreatLanding")) {
				changeState(e, s, ENEMY_IDLE);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		if (!gSurvival)
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		break;
	}
}

// ---- Grabbed and thrown ----

bool enemyIsWeakEnoughToBeGrabbed(const Enemy* e) { return e->c.hp <= F(e)->grabWeaknessHPThreshold; }

// Position += displacement.InvertFacing(facingRight), then back out of any wall.
static void displaceFacing(Enemy* e, Scene* s, const float d[3], bool facingRight)
{
	Character* c = C(e);
	c->obj.pos.x += facingRight ? d[0] : -d[0];
	c->obj.pos.y += d[1];
	c->obj.pos.z += d[2];
	charRepositionOutsideWalls(c, s);
}

static bool isFacingRight(const Enemy* e) { return !e->c.obj.flipped; }

static void stateGrabReaction(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(c);
		play(e, F(e)->heldAnim);
		c->localTimer = enemyIsWeakEnoughToBeGrabbed(e) ? gSettings.enemyWeakGrabReactionDuration
		                                                : gSettings.enemyStrongGrabReactionDuration;
		c->wasStateInterrupted = true;
		c->canBeHurt = false;
		break;
	case STEP_TICK:
		charUpdateGrabReaction(c, s, dt);
		c->localTimer -= dt;
		if (!enemyIsWeakEnoughToBeGrabbed(e) && !charIsShaking(c) &&
		    c->localTimer < gSettings.enemyStrongGrabReactionDuration - gSettings.grabReactionPushAwayShakeDuration)
			charStartShake(c, gSettings.grabReactionPushAwayShakeDuration, gSettings.grabReactionPushAwayShakeFrequency,
			               gSettings.grabReactionPushAwayShakeAmplitude);
		if (c->localTimer <= 0 || !c->grabInstigator || !c->grabInstigator->obj.active) {
			c->wasStateInterrupted = false;
			bool pushAway = !enemyIsWeakEnoughToBeGrabbed(e) && c->localTimer <= 0;
			changeState(e, s, pushAway ? ENEMY_GRAB_REACTION_PUSH_AWAY : ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		if (c->grabInstigator && c->grabInstigator->obj.active) {
			uint8_t n = c->nextState;
			bool normal = n == ENEMY_THROWN || n == ENEMY_SLAMMED || n == ENEMY_CUSTOM_SLAMMED || n == ENEMY_TOSSED ||
			              n == ENEMY_SUPLEXED;
			charStopGrabReactionV(c, s, normal ? STOP_GRAB_VICTIM_NORMAL_REACTION : STOP_GRAB_VICTIM_INTERRUPTED);
		}
		c->canBeHurt = true;
		charStopShake(c);
		break;
	}
}

static void stateGrabReactionPushAway(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	if (step == STEP_CONSTRUCTOR)
		play(e, F(e)->grabReactionPushAwayAnim);
	else if (step == STEP_TICK && e->c.anim.finished)
		changeState(e, s, ENEMY_IDLE);
}

static void stateThrown(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, F(e)->shoulderThrownAnim);
		e->wantsToReleaseCurrentSlot = true;
		charStartSyncedAnimSync(c);
		c->isWaitingForCollisionUpdate = true;
		c->hasSpawnedLandingDust = false;
		charEnableFallOffBottomIfKO(c);
		break;
	case STEP_TICK:
		charUpdateSyncedAnimSync(c, c->syncedReactionInstigator, dt);
		if (c->isWaitingForCollisionUpdate) {
			c->isWaitingForCollisionUpdate = false;
			break;
		}
		if (charIsOnGround(c) && !animIs(e, F(e)->shoulderThrownAnim)) {
			if (!c->hasSpawnedLandingDust) {
				spawnDustFX(e, s, "Dustjumplanding", "DustjumpfallingBigcharacters", -0.2f);
				c->hasSpawnedLandingDust = true;
				if (isKO(e)) {
					startEnemyDeathFlash(e);
					sceneCameraShake(s, 1, 1, 0.04f);
				}
			}
			if (c->hasBounced) { // !ShouldThrownBounce
				changeState(e, s, isKO(e) ? KO_STATE : ENEMY_GET_UP);
				break;
			}
			charStartThrownBounce(c, s);
			if (isKO(e))
				startEnemyDeathFlash(e);
			play(e, F(e)->knockdownBounceAnim);
		} else if (c->anim.finished && animIs(e, F(e)->shoulderThrownAnim)) {
			charApplyThrownImpulse(c);
			displaceFacing(e, s, F(e)->shoulderThrownDisplacement, isFacingRight(e));
			play(e, c->speed.z > 0 ? F(e)->knockdownAscendingAnim : F(e)->knockdownDescendingAnim);
		} else if (c->speed.z <= 0 && animIs(e, F(e)->knockdownAscendingAnim)) {
			play(e, F(e)->knockdownDescendingAnim);
		}
		charUpdateThrown(c, s, dt);
		break;
	case STEP_DESTRUCTOR:
		charStopThrown(c);
		break;
	}
}

static void stateSlammed(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		play(e, F(e)->flingSlammedAnim);
		charStartSyncedAnimSync(c);
		int frames = (int)c->anim.set->anims[c->anim.anim].frameCount;
		int r = sceneRandomInt(s, "Enemy.StateSlammed", 0, frames - 1);
		e->slamDeathFrameId = animMessageIndex(&c->anim, c->anim.anim, "Slammed", r, r >= frames / 2);
		e->wantsToReleaseCurrentSlot = true;
		c->localTimer = 5;
		break;
	}
	case STEP_TICK:
		charUpdateSyncedAnimSync(c, c->syncedReactionInstigator, dt);
		c->localTimer -= dt;
		if (c->localTimer <= 0) {
			despawn(e, s);
		} else if (charUpdateSlammed(c, s, dt)) {
			charSetFlipped(c, !c->obj.flipped);
			displaceFacing(e, s, F(e)->flingSlammedDisplacement, isFacingRight(e));
			changeState(e, s, isKO(e) ? KO_STATE : ENEMY_GET_UP);
		}
		break;
	case STEP_DESTRUCTOR:
		charStopSlammed(c, s);
		break;
	}
}

static void doGrabToKnockdown(Enemy* e, Scene* s);

// Enemy.StateCustomSlammed: out of the way (no body) while Mona or Karai slams it; then down or knocked down.
static void stateCustomSlammed(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charSetBodyEnabled(c, s, false);
		sceneInvalidate(s, &c->obj);
		e->wantsToReleaseCurrentSlot = true;
		c->canBeHurt = false;
		e->isCustomSlammedDone = false;
		e->shouldCustomSlammedDoKnockdown = false;
		c->localTimer = 5;
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0) {
			despawn(e, s);
		} else if (e->shouldCustomSlammedDoKnockdown) {
			doGrabToKnockdown(e, s);
		} else if (e->isCustomSlammedDone) {
			c->canBeHurt = true;
			c->cvt->hurt(c, s, &c->reactionDamage);
			changeState(e, s, isKO(e) ? KO_STATE : ENEMY_GET_UP);
		}
		break;
	case STEP_DESTRUCTOR:
		charSetBodyEnabled(c, s, true);
		sceneInvalidate(s, &c->obj);
		charRepositionOutsideWalls(c, s);
		c->canBeHurt = true;
		charStopSlammed(c, s);
		break;
	}
}

// Enemy.RewardPlayerKO: once (unless its first was without an instigator, as the game's has it); the instigator's KO
// count, and the score reward: a boss's (ScoreRewardType AllPlayers, every Boss's) to each player in the scene,
// instigator or not, another's (InstigatorOnly) to its instigator, a Shredder clone's none
static void rewardPlayerKO(Enemy* e, Scene* s, Player* instigator)
{
	if (e->koInstigator)
		return;
	e->koInstigator = instigator;
	if (instigator)
		instigator->enemiesDefeated++;
	if (instigator && gSurvival && playerHasStatusEffect(instigator, PLAYER_STATUS_VAMPIRE)) // (survival's Vampire perk)
		playerHeal(instigator, gSurvival->data->vampireHPGainPerKill);
	if (isShredderClone(e)) // (Shredder.SpawnClone sets its clones' NoReward)
		return;
	if (isBoss(e)) {
		for (int i = 0; i < s->playerCount; i++)
			playerIncrementScore(s->players[i], F(e)->scoreReward);
	} else if (instigator) {
		playerIncrementScore(instigator, F(e)->scoreReward);
	}
}

static void stateTossed(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->affectedByPassiveSpeed = false;
		play(e, F(e)->flingTossedAnim);
		e->wantsToReleaseCurrentSlot = true;
		charStartSyncedAnimSync(c);
		if (c->syncedReactionInstigator && playerIsLocal(&c->syncedReactionInstigator->obj)) // (its save's)
			statIncrement(STAT_ENEMIES_TOSSED_AT_SCREEN, 1);
		break;
	case STEP_TICK:
		charUpdateSyncedAnimSync(c, c->syncedReactionInstigator, dt);
		if (charUpdateTossed(c, s, dt)) {
			// OnTossedEnd
			rewardPlayerKO(e, s, c->syncedReactionInstigator && c->syncedReactionInstigator->obj.kind == OBJ_PLAYER
			                         ? (Player*)c->syncedReactionInstigator : NULL);
			despawn(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		charStopTossed(c);
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e); // (CanBeAffectedByPlayfieldPassiveSpeed)
		break;
	}
}

// Enemy.DoGrabToKnockdown
static void doGrabToKnockdown(Enemy* e, Scene* s)
{
	Character* c = C(e);
	const DamageInfo* d = &c->reactionDamage;
	float k = charKnockdownImpulseScale(c);
	c->speed = (Vec3){ d->knockdownHorizontalImpulse.speed * (float)(-charHValue(c)) * k, 0.0f * k,
	                   d->knockdownVerticalImpulse.speed * k };
	float mx = d->knockdownHorizontalImpulse.deceleration == 0 ? c->speed.x : 0;
	float my = d->knockdownHorizontalImpulse.deceleration == 0 ? c->speed.y : 0;
	c->maxSpeed = (Vec3){ mx * k, my * k, charGravityMax(c) };
	c->accel = (Vec3){ fabsf(d->knockdownHorizontalImpulse.deceleration), 0, charGravityAccel(c) };
	if (c->obj.visibleOnScreen)
		c->collisionMask |= COL_CAMERA;
	c->checkKnockdownPushbackMirror = true;
	c->pendingHit = (AttackResult){ .valid = true, .result = RESULT_KNOCKDOWN, .victim = &c->obj, .damage = *d };
	c->wasStateInterrupted = false;
	changeState(e, s, ENEMY_KNOCKDOWN_FALL);
}

static void stateSuplexed(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, F(e)->suplexedAnim);
		charStartSyncedAnimSync(c);
		e->wantsToReleaseCurrentSlot = true;
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK:
		charUpdateSyncedAnimSync(c, c->syncedReactionInstigator, dt);
		if (charUpdateSuplexed(c, s, dt)) {
			charSetFlipped(c, !c->obj.flipped);
			displaceFacing(e, s, F(e)->suplexedDisplacement, !isFacingRight(e));
			doGrabToKnockdown(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		charStopSuplexed(c);
		if (!c->wasStateInterrupted) {
			c->isThrownByOpponent = true;
			c->currentAttackDamage = damageInfoGenerate(c->suplexedAttack, &c->obj);
		}
		break;
	}
}

// Enemy/EnemySpawn's grab overrides
static bool inSpawnProcess(const Enemy* e)
{
	return e->spawnState == SPAWN_WAIT_FOR_CAMBLOCK || e->spawnState == SPAWN_START_CAMBLOCK ||
	       e->spawnState == SPAWN_WAITING_TO_SPAWN || e->spawnState == SPAWN_SPAWNING;
}

static bool canCurrentlyBeGrabbed(const Character* c)
{
	const Enemy* e = (const Enemy*)c;
	if (!charBaseCanCurrentlyBeGrabbed(c) || c->state == ENEMY_SLIP)
		return false;
	return inSpawnProcess(e) ? F(e)->canBeGrabbedWhenSpawning : true;
}

static void startGrabReaction(Character* c, Scene* s, Character* attacker)
{
	Enemy* e = (Enemy*)c;
	if (isThrower(e))
		dropThrowable(e, s);
	if (e->spawnState != SPAWN_COMBAT)
		spawnChangeState(e, s, SPAWN_COMBAT);
	charStartGrabReaction(c, s, attacker);
	changeState(e, s, ENEMY_GRAB_REACTION);
}

static void stopGrabReaction(Character* c, Scene* s, int reason)
{
	Enemy* e = (Enemy*)c;
	if (c->state != ENEMY_GRAB_REACTION)
		return;
	charStopGrabReaction(c, s, reason);
	if (reason == STOP_GRAB_ATTACKER_INTERRUPTED && !enemyIsWeakEnoughToBeGrabbed(e))
		changeState(e, s, ENEMY_GRAB_REACTION_PUSH_AWAY);
	else if (reason == STOP_GRAB_ATTACKER_INTERRUPTED || reason == STOP_GRAB_ATTACKER_DISAPPEARED)
		changeState(e, s, ENEMY_IDLE);
}

void enemyStartThrown(Enemy* e, Scene* s, Character* instigator, Vec3 startPosition, float dir, Impulse horizontal,
                      Impulse vertical, const float impulseFactors[2], Impulse depth, const DamageInfo* throwDamage)
{
	charStartThrown(C(e), s, instigator, startPosition, dir, horizontal, vertical, impulseFactors, depth, throwDamage);
	changeState(e, s, ENEMY_THROWN);
}

// Character.StartCustomSlammed, then Enemy's
bool enemyStartCustomSlammed(Enemy* e, Scene* s, const DamageInfo* slamDamage, bool isThrowingEnemy)
{
	Character* c = C(e);
	if (!c->grabInstigator)
		return false;
	c->syncedReactionInstigator = c->grabInstigator;
	c->isThrownByOpponent = isThrowingEnemy;
	c->reactionDamage = *slamDamage;
	c->currentAttackDamage = damageInfoGenerate(c->slammedAttack, &c->obj);
	changeState(e, s, ENEMY_CUSTOM_SLAMMED);
	return true;
}

const char* enemyKnockdownDescendingAnim(const Enemy* e) { return F(e)->knockdownDescendingAnim; }
const char* enemyKnockdownBounceAnim(const Enemy* e) { return F(e)->knockdownBounceAnim; }

bool enemyStartSlammed(Enemy* e, Scene* s, const DamageInfo* slamDamage)
{
	if (!charStartSlammed(C(e), s, slamDamage))
		return false;
	changeState(e, s, ENEMY_SLAMMED);
	return true;
}

bool enemyStartTossed(Enemy* e, Scene* s)
{
	if (!charStartTossed(C(e)))
		return false;
	changeState(e, s, ENEMY_TOSSED);
	return true;
}

void enemyStartSuplexed(Enemy* e, Scene* s, float dir, const DamageInfo* suplexDamage)
{
	charStartSuplexed(C(e), dir, suplexDamage);
	changeState(e, s, ENEMY_SUPLEXED);
}

// EnemySpawn.StartGrab: the attackers around the victim hold back a moment, then the victim is grabbed.
static bool enemyStartGrab(Enemy* e, Scene* s)
{
	if (F(e)->kind == ENEMY_FOOT_THROWER && e->throwable) {
		// FootThrower.StartGrab: its hands are full; it gives up its turn and waits.
		if (e->slot)
			ringReleaseToken(e->slot->ring, e, true);
		enemyReleaseCurrentSlot(e, s);
		changeState(e, s, ENEMY_IDLE);
		return false;
	}
	if (e->slot) {
		CombatRing* r = e->slot->ring;
		ringReleaseToken(r, e, true);
		ringCancelTokenCooldowns(r);
		if (r->slots[RING_ATTACK_LEFT].occupant)
			enemySetAttackCooldown(r->slots[RING_ATTACK_LEFT].occupant, 0.2f);
		if (r->slots[RING_ATTACK_RIGHT].occupant)
			enemySetAttackCooldown(r->slots[RING_ATTACK_RIGHT].occupant, 0.2f);
	}
	charStartGrab(C(e), s);
	// Its arms around the victim (GrabOverlayAnim, the Foot set's HoldArms: one frame, no messages) on the overlay
	// animator, at GrabOverlayOffset
	const LvlEnemyFields* f = F(e);
	if (f->grabOverlayAnim[0] && animFind(C(e)->anim.set, f->grabOverlayAnim) >= 0) {
		C(e)->overlayOffset = (Vec3){ f->grabOverlayOffset[0], f->grabOverlayOffset[1], f->grabOverlayOffset[2] };
		charPlayOverlayAnimation(C(e), f->grabOverlayAnim, false, 1);
	}
	return true;
}

// EnemySpawn.StopGrab
static void stopGrab(Character* c, Scene* s, int reason)
{
	Enemy* e = (Enemy*)c;
	if (c->state != ENEMY_GRAB && c->state != ENEMY_GRAB_REMOTE)
		return;
	charStopGrab(c, s, reason);
	applyNormalAttackCooldown(e, s);
	if (reason == STOP_GRAB_VICTIM_INTERRUPTED)
		changeState(e, s, ENEMY_IDLE);
}

static void stateGrab(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (enemyStartGrab(e, s)) {
			c->speed = (Vec3){ 0, 0, 0 };
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			play(e, F(e)->grabAnim);
		}
		break;
	case STEP_TICK:
		if (!c->grabTarget || !c->grabTarget->obj.active)
			charStopGrabV(c, s, STOP_GRAB_VICTIM_INTERRUPTED);
		break;
	case STEP_DESTRUCTOR:
		// (Offline the second case always applies when there's a victim.)
		if (!e->slot || ringHasToken(e->slot->ring, e) || c->grabTarget)
			charStopGrabV(c, s, STOP_GRAB_ATTACKER_INTERRUPTED);
		animatorStop(&c->overlay); // (StopOverlayAnimation: the grab's arms)
		break;
	}
}

static void stateBlocking(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	// FootLieutenant.StateBlocking (before the base's): a player it blocked, facing it, gets countered
	if (isLieutenant(e)) {
		if (step == STEP_CONSTRUCTOR) {
			c->lastAttacker = NULL;
		} else if (step == STEP_TICK && !isBaton(e) && !charIsFrozen(c) && c->lastAttacker && c->lastAttacker->kind == OBJ_PLAYER &&
		           charIsFacing(c, c->lastAttacker)) {
			setTarget(e, s, (Player*)c->lastAttacker);
			changeState(e, s, ENEMY_COUNTER_ATTACK);
			return;
		}
	}
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (f->blockStartAnim[0])
			play(e, f->blockStartAnim);
		else if (f->blockLoopAnim[0])
			play(e, f->blockLoopAnim);
		else
			play(e, getIdleAnim(c));
		startIdleMovement(e);
		applyNormalAttackCooldown(e, s);
		c->localTimer = 0;
		break;
	case STEP_TICK: {
		// (TickIdleMovement: nothing for these enemies)
		if (canFaceTarget(e) && fabsf(e->target->c.obj.pos.x - pos(e).x) >= 8 && !c->turningAround && c->localTimer <= 0) {
			bool flipTo = e->target->c.obj.pos.x < pos(e).x; // GetFlipToTarget
			c->localTimer = flipTo != c->obj.flipped ? f->blockingWaitToFaceDuration[s->difficulty] : 0;
		}
		if (c->localTimer > 0) {
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				charTurnToFace(c, &e->target->c.obj);
		}
		bool done = false;
		if (c->anim.finished) {
			if (f->blockStartAnim[0] && f->blockLoopAnim[0] && animIs(e, f->blockStartAnim))
				play(e, f->blockLoopAnim);
			else if (f->blockEndAnim[0] && animIs(e, f->blockEndAnim))
				done = true;
		}
		if (shouldFinishBlock(e)) {
			if (!f->blockLoopAnim[0] || !f->blockEndAnim[0])
				done = true;
			else if (!animIs(e, f->blockEndAnim))
				play(e, f->blockEndAnim);
		}
		if (c->localTimer > 0)
			done = false;
		if (isBlocker(e) && e->hasForcedBlockTimer)
			e->forcedBlockTimer -= dt; // (FootBlocking's part runs after the base's)
		if (done)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
	case STEP_DESTRUCTOR:
		e->hasForcedBlockTimer = false; // (StopIdleMovement: nothing for these enemies)
		break;
	}
}


// ---- FootKatana ----

static bool isKatana(const Enemy* e) { return isKatanaKind(e->data->e.kind); }

// The jump stab's reach: a target on the ground within the jump distance, with a token.
static bool shouldJumpStab(Enemy* e)
{
	const LvlEnemyFields* f = F(e);
	if (!isReadyToAttack(e) || !e->target || !e->slot || !isOnGround(e) || !charIsOnGround(&e->target->c))
		return false;
	Vec3 t = e->target->c.obj.pos, p = pos(e);
	float d2 = dist2(p.x, p.y, t.x, t.y);
	float lo = f->jumpStabDistance.min * f->jumpStabDistance.min, hi = f->jumpStabDistance.max * f->jumpStabDistance.max;
	return d2 >= lo && d2 <= hi && requestSlotToken(e, false);
}

static void stateMoveToJump(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = e->jumpStabAttack;
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK: {
		Player* t = e->target;
		if (!t || charIsDead(&t->c) || t->c.cvt->isInStateKO(&t->c) || !c->currentAttack) {
			onAttackEnd(e, s);
			break;
		}
		float dy = t->c.obj.pos.y - pos(e).y;
		charFaceObject(c, &t->c.obj);
		float sgn = (float)signi(dy);
		uint16_t flags;
		physicsHeightAt(s->map, pos(e).x, pos(e).y + 8.0f * sgn, &flags);
		if (flags & 0x0200) { // a pit that way
			changeState(e, s, ENEMY_IDLE);
			break;
		}
		walkInDirection(e, 0.0f * sgn, 1.0f * sgn, c->cls->walkSpeed * enemyMoveFactor(e), c->cls->walkAcceleration * enemyMoveFactor(e), true);
		if (dy >= c->currentAttack->depth.min && dy <= c->currentAttack->depth.max) {
			c->wasStateInterrupted = false;
			changeState(e, s, ENEMY_KATANA_JUMP_STAB);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		if (c->wasStateInterrupted)
			c->cvt->stopAttack(c, s, false);
		break;
	}
}

static void repositionForRunIn(Enemy* e, Scene* s);

static void stateJumpStab(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->currentAttack = e->isDoingJumpStabForSpawnStrategy ? e->jumpStabAttackStrategy : e->jumpStabAttack;
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		play(e, "JumpUp");
		c->isWaitingForCollisionUpdate = true;
		c->wasStateInterrupted = true;
		Vec3 dest;
		if (e->isDoingJumpStabForSpawnStrategy) {
			repositionForRunIn(e, s);
			Rect z = sceneScreenZone(s);
			float n = f->runInDownStabDistanceInstance > 0 ? f->runInDownStabDistanceInstance : f->runInDownStabDistance;
			dest = (Vec3){ !c->obj.flipped ? (float)z.x + n : (float)(z.x + z.w) - n, pos(e).y, pos(e).z };
		} else {
			Player* t = e->target;
			if (!t) {
				onAttackEnd(e, s);
				break;
			}
			charFaceObject(c, &t->c.obj);
			e->jumpStabAttackTarget[0] = t->c.obj.pos.x;
			e->jumpStabAttackTarget[1] = t->c.obj.pos.y;
			dest = (Vec3){ t->c.obj.pos.x, t->c.obj.pos.y, t->c.obj.pos.z + t->c.cls->height }; // CurrentHeight
		}
		Vec3 v = { dest.x - pos(e).x, dest.y - pos(e).y, dest.z - pos(e).z };
		float len = (float)sqrt((double)(v.x * v.x + v.y * v.y));
		float nx = 0, ny = 0;
		if (len > 0) { // NormalizedOrZero
			float k = 1.0f / len;
			nx = v.x * k;
			ny = v.y * k;
		}
		float z = v.z;
		if (fabsf(len) > 0.01f) {
			float ang = (float)atan((double)(z / len));
			float time = (float)(fabs((double)len * cos((double)ang)) / (double)f->jumpStabDistanceToTimeRatio[0] +
			                     fabs((double)z * sin((double)ang)) / (double)f->jumpStabDistanceToTimeRatio[1]);
			if (time > 0) {
				float h = len / time;
				float vz = (0.0f - (z - charGravityAccel(c) * 0.5f * time * time)) / time;
				float lo = f->jumpStabDistanceToTimeRatio[1] / 1.5f, hi = f->jumpStabDistanceToTimeRatio[1] * 2.0f;
				vz = vz < lo ? lo : vz > hi ? hi : vz;
				c->speed = (Vec3){ nx * h, ny * h, vz };
				c->maxSpeed = (Vec3){ nx * h, ny * h, charGravityMax(c) };
				c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
				if (!e->isDoingJumpStabForSpawnStrategy) {
					FX* fx = spawnFXAt(e, s, gSettings.environmentalVFXPath, -0.1f, "DustJump");
					if (fx)
						fx->obj.flipped = c->obj.flipped;
				}
				break;
			}
		}
		onAttackEnd(e, s);
		break;
	}
	case STEP_TICK:
		if (!(c->collisionMask & COL_CAMERA) && isFullyOnScreen(e, s))
			c->collisionMask |= COL_CAMERA;
		charUpdateAttack(c, s, dt, HOMING_NORMAL);
		if (c->isWaitingForCollisionUpdate) {
			c->isWaitingForCollisionUpdate = false;
		} else if (isOnGround(e) && c->currentAttack &&
		           (animIs(e, c->currentAttack->anim) || animIs(e, c->currentAttack->animLoop))) {
			c->wasStateInterrupted = false;
			changeState(e, s, ENEMY_KATANA_JUMP_STAB_LANDING);
		} else if (animIs(e, "JumpUp")) {
			if (!e->isDoingJumpStabForSpawnStrategy &&
			    !(dist2(pos(e).x, pos(e).y, e->jumpStabAttackTarget[0], e->jumpStabAttackTarget[1]) <
			      f->jumpStabAttackDistance * f->jumpStabAttackDistance))
				break;
			startAttack(e, s);
			c->hasAttackLoopTimer = false;
		}
		break;
	case STEP_DESTRUCTOR:
		if (c->wasStateInterrupted)
			c->cvt->stopAttack(c, s, false);
		if (!gSurvival)
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		e->isDoingJumpStabForSpawnStrategy = false;
		break;
	}
}

static void stateJumpStabLanding(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		play(e, "KatanaDownstabland1");
		spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
		c->localTimer = F(e)->jumpStabLandingDuration;
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			if (animIs(e, "KatanaDownstabland1")) {
				play(e, "KatanaDownstabland2");
			} else if (animIs(e, "KatanaDownstabland3")) {
				onAttackEnd(e, s);
				break;
			}
		}
		c->localTimer -= dt;
		if (c->localTimer <= 0 && animIs(e, "KatanaDownstabland2"))
			play(e, "KatanaDownstabland3");
		break;
	case STEP_DESTRUCTOR:
		c->cvt->stopAttack(c, s, false);
		break;
	}
}

static void stateWallSplat(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, F(e)->wallSplatAnim);
		scenePlaySound(s, F(e)->wallSplatSound);
		charStartWallSplat(c);
		c->hasSpawnedLandingDust = false;
		charEnableFallOffBottomIfKO(c);
		break;
	case STEP_TICK:
		if (charUpdateWallSplat(c, dt))
			play(e, F(e)->knockdownDescendingAnim);
		if (!charIsOnGround(c))
			break;
		if (!c->hasSpawnedLandingDust) {
			spawnDustFX(e, s, "Dustjumplanding", "DustjumpfallingBigcharacters", -0.1f);
			c->hasSpawnedLandingDust = true;
			if (isKO(e)) {
				startEnemyDeathFlash(e);
				sceneCameraShake(s, 1, 1, 0.04f);
			}
		}
		changeState(e, s, isKO(e) ? KO_STATE : ENEMY_GET_UP);
		break;
	case STEP_DESTRUCTOR:
		charEndWallSplat(c);
		break;
	}
}

static void stateKnockdownFallNoHit(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, F(e)->knockdownAscendingAnim);
		c->isWaitingForCollisionUpdate = true;
		charEnableFallOffBottomIfKO(c);
		break;
	case STEP_TICK:
		if (c->isWaitingForCollisionUpdate)
			c->isWaitingForCollisionUpdate = false;
		else if (charIsOnGround(c))
			changeState(e, s, isKO(e) ? KO_STATE : ENEMY_GET_UP);
		else if (c->speed.z <= 0 && animIs(e, F(e)->knockdownAscendingAnim))
			play(e, F(e)->knockdownDescendingAnim);
		break;
	}
}

// Character's "Shoot" (ShootProjectileAttack): the current attack's projectile, from the attack animator's anchor,
// ahead and up. A FootBoomerang's boomerang flies as far as its range.
static void enemyShoot(Enemy* e, Scene* s)
{
	Character* c = C(e);
	const AttackStats* cur = c->currentAttack;
	if (!cur || cur->projectileAttack < 0)
		return;
	const AttackStats* pa = attackAt(s->attacks, cur->projectileAttack);
	if (kunaiShoot(e, s, pa))
		return;
	Vec3 dir = isWaitThrower(e) ? swThrowDirection(e) : (Vec3){ c->obj.flipped ? -1.0f : 1.0f, 0, 1 };
	if (isArbalest(e)) // FootArbalest.ShootProjectileAttack
		e->mustReload = true;
	Projectile* pr = projectileSpawn(s, &c->obj, pa, charProjectileSpawnPosition(c), dir);
	if (pr && isBoomerang(e))
		pr->range = F(e)->boomerangRange.max;
	if (pr && isJetpack(e)) { // FootJetpack.ShootProjectileAttack: the shot carries its speed
		pr->c.speed.x += c->speed.x;
		pr->c.speed.y += c->speed.y;
		pr->c.speed.z += c->speed.z;
	}
}

void enemyOnBoomerangDone(Enemy* e, Scene* s, bool wasDestroyed)
{
	if (!inState(e, ENEMY_ATTACK_DEFAULT))
		return;
	if (wasDestroyed)
		changeState(e, s, ENEMY_IDLE);
	else if (C(e)->currentAttack)
		play(e, C(e)->currentAttack->animRecovery);
}

// ---- Behaviour hooks ----

static void onHurtEndBase(Enemy* e, Scene* s);
static void onHurtEnd(Enemy* e, Scene* s)
{
	onHurtEndBase(e, s);
	if (isStoneWarrior(e) || isTriceraton(e)) // (StoneWarrior/Triceraton.OnHurtEnd: after the base's)
		teleporterOnHurtEnd(e);
}

static void onHurtEndBase(Enemy* e, Scene* s)
{
	if (isKrangTorso(e)) {
		ktOnHurtEnd(e, s);
		return;
	}
	if (isPizzaMonster(e)) {
		pmOnHurtEnd(e, s);
		return;
	}
	if (isBoss(e)) {
		bossOnHurtEnd(e, s);
		return;
	}
	if (isServibot(e)) { // (Servibot.OnHurtEnd: flipped over, vulnerable)
		changeState(e, s, 43);
		return;
	}
	if (isBlimp(e)) { // (Enemy.OnHurtEnd)
		changeState(e, s, ENEMY_IDLE);
		return;
	}
	if (buzzerResumeUTurn(e, s))
		return;
	// FootAxe.OnHurtEnd: the armored hurt over, it attacks at once
	if (isAxe(e) && e->wantsToInterruptHurtToAttack) {
		C(e)->hasArmor = false;
		selectDefaultAttackState(e, s);
		return;
	}
	if (!e->target) {
		changeState(e, s, ENEMY_IDLE);
	} else if (!e->slot) {
		changeState(e, s, ENEMY_ROAMING);
	} else if (e->hasSeekDestination && dist2(pos(e).x, pos(e).y, e->seekDestination[0], e->seekDestination[1]) < 25) {
		if (tryStartAttack(e, false))
			selectDefaultAttackState(e, s);
		else
			changeState(e, s, ENEMY_IDLE);
	} else {
		changeState(e, s, ENEMY_SEEKING);
	}
}

static void onAttackEnd(Enemy* e, Scene* s)
{
	if (isBoss(e)) {
		bossOnAttackEnd(e, s);
		return;
	}
	if (isRodney(e)) { // RoadkillRodney.OnAttackEnd
		changeState(e, s, 46);
		return;
	}
	if (bowOnAttackEnd(e, s))
		return;
	if (isPizzaMonster(e) && pmOnAttackEnd(e, s))
		return;
	torchOnAttackEnd(e, s);
	if (isGuandao(e) && e->hasAttackMissed) { // FootGuandao.OnAttackEnd
		changeState(e, s, GUANDAO_STUCK);
		return;
	}
	if (isArbalest(e) && e->mustReload) { // FootArbalest.OnAttackEnd
		changeState(e, s, ARBALEST_RELOADING);
		return;
	}
	if (buzzerResumeUTurn(e, s))
		return;
	Character* c = C(e);
	const AttackStats* a = c->currentAttack;
	if (e->slot && e->consecutiveAttackCount < F(e)->maxConsecutiveAttacks && a && a->cls == ATTACK_CLASS_ENEMY &&
	    a->nextStationaryAttack >= 0) {
		const AttackStats* next = attackAt(s->attacks, a->nextStationaryAttack);
		Vec3 v = slotPos(e, s);
		Vec3 p = pos(e);
		bool flag = dist2(p.x, p.y, v.x, v.y) > 25;
		if (flag && e->target) {
			Vec3 t = e->target->c.obj.pos;
			float dy = t.y - p.y;
			bool b = t.x > v.x;
			Range range = { b ? v.x : t.x, b ? t.x : v.x };
			flag = !rangeIsWithin(next->depth, dy) || !rangeIsWithin(range, p.x);
		}
		if (!flag) {
			if (e->attack2 && !strcmp(next->name, e->attack2->name))
				changeState(e, s, ENEMY_ATTACK2);
			else if (e->attackFinisher && !strcmp(next->name, e->attackFinisher->name))
				changeState(e, s, ENEMY_ATTACK_FINISHER);
			else
				changeState(e, s, ENEMY_IDLE);
			return;
		}
	}
	e->consecutiveAttackCount = 0;
	if (F(e)->specificBehavior == BEHAVIOR_RETREAT) {
		if (isFullyOnScreen(e, s))
			changeState(e, s, ENEMY_RETREATING);
		else
			changeState(e, s, ENEMY_IDLE);
	} else if (e->target && e->slot) {
		changeState(e, s, ENEMY_SEEKING);
	} else {
		changeState(e, s, ENEMY_IDLE);
	}
}

static void despawn(Enemy* e, Scene* s)
{
	changeState(e, s, ENEMY_INACTIVE);
	spawnChangeState(e, s, SPAWN_DESPAWNING);
}

void enemyDespawn(Enemy* e, Scene* s) { despawn(e, s); }

void enemySetHowToPlay(Enemy* e, bool canAttack, bool canMove, int hp)
{
	e->hasAttackCooldownInitialOverride = e->hasAttackCooldownOverride = true;
	e->attackCooldownInitialOverride = e->attackCooldownOverride = 0;
	e->htpActive = true;
	e->htpCanAttack = canAttack;
	e->htpCanMove = canMove;
	e->c.hp = hp;
}

void enemyMagnetizeForHowToPlay(Enemy* e, Scene* s)
{
	e->htpMagnetized = true;
	e->attackCooldownTimer = 0; // (SetAttackCooldown)
	e->hasAttackCooldownInitialOverride = e->hasAttackCooldownOverride = true;
	e->attackCooldownInitialOverride = e->attackCooldownOverride = 0;
	// (HOW_TO_PLAY_MAGNETIZED_DISTANCE_CHECK_TIME)
	float t = sceneRandomFloat(s, "EnemySpawn.MagnetizeForHowToPlay", 0.05f, 0.15f);
	if (t < e->distanceCheckTimer)
		e->distanceCheckTimer = t;
}

void enemyDespawnJumpAway(Enemy* e, Scene* s)
{
	e->despawnStrategy = DESPAWN_JUMP_AWAY;
	despawn(e, s);
}

void enemySetActive(Enemy* e, Scene* s, bool active)
{
	charSetBodyEnabled(&e->c, s, active); // Actor2d.Active
	sceneInvalidate(s, &e->c.obj);       // GameObject2d.Active
	e->c.obj.active = active;
	if (!active) {
		charVehicleOnDeactivated(&e->c); // Character.Active
		if (isTenderizer(e))
			tenderizerOnDeactivated(e);
	}
	if (!active) {
		if (e->target && ringHasToken(ring(e->target), e))
			ringReleaseToken(ring(e->target), e, true);
		setTarget(e, s, NULL);
		enemyReleaseCurrentSlot(e, s);
	}
	if (isRodney(e) || isBuzzer(e)) { // EnemySpawnGroupWander.Active: its spot freed
		wanderReleaseToken(e);
		e->wanderHasToken = false;
	}
}

// Enemy.ProcessAttackResult (with EnemySpawn's)
static bool tempestraBossProcessAttackResult(Enemy* e, Scene* s, const AttackResult* r);
static bool metalheadDeflectedDud(const Enemy* e, const AttackResult* r);
static void processAttackResultInner(Character* c, Scene* s, const AttackResult* r, bool local);
static void processAttackResult(Character* c, Scene* s, const AttackResult* r, bool local)
{
	processAttackResultInner(c, s, r, local);
	if (isBoss((Enemy*)c) && isZorax((Enemy*)c)) // (Zorax.ProcessAttackResult, after the rest)
		zoraxAfterProcessAttackResult((Enemy*)c, r);
	if (isBoss((Enemy*)c) && isTraag((Enemy*)c)) // (GeneralTraag.ProcessAttackResult, after the rest)
		traagAfterProcessAttackResult((Enemy*)c, s, r);
	if (isKrangTorso((Enemy*)c)) // (KrangTorso.ProcessAttackResult, after the rest)
		ktAfterProcessAttackResult((Enemy*)c, r);
	if (isShredder((Enemy*)c)) // (Shredder.ProcessAttackResult, after the rest)
		shredderAfterProcessAttackResult((Enemy*)c, s, r);
}

static void processAttackResultInner(Character* c, Scene* s, const AttackResult* r, bool local)
{
	Enemy* e = (Enemy*)c;
	AttackResult mr;
	if (isBoss(e) && metalheadDeflectedDud(e, r)) { // (Metalhead.ProcessAttackResult: a knocked back dud knocks it down)
		mr = *r;
		mr.result = RESULT_KNOCKDOWN;
		r = &mr;
	}
	if (isBoss(e) && tempestraBossProcessAttackResult(e, s, r)) // (Tokka's and Rahzar's own, instead)
		return;
	if (isPizzaMonster(e)) // (PizzaMonster.ProcessAttackResult, before the rest)
		pmProcessAttackResult(e, s, r);
	if (isThrower(e) && e->throwable && r->result != RESULT_UNAFFECTED)
		dropThrowable(e, s); // FootThrower.ProcessAttackResult
	if ((isBlocker(e) || isLieutenant(e)) && r->result == RESULT_BLOCKED) {
		applyNormalAttackCooldown(e, s); // FootBlocking.ProcessAttackResult (FootLieutenant's the same)
		e->distanceCheckTimer = e->attackCooldownTimer;
	}
	charProcessAttackResult(c, s, r, local);
	switch (r->result) {
	case RESULT_HURT:
		if (c->cls->flashOnHurt)
			charStartTintedFlash(c, &gFlashHurt, FLASH_PLAY_ONCE);
		if ((r->wasOnGround || isJetpack(e) || isWingnut(e) || (e->boss && isBaxter(e)) || isKrangTorso(e) || c->state == ENEMY_GRAB_REACTION || c->knockdownPostRecoveryIgnoreTimer > 0) && // (IsFlying)
		    !isInStateKnockdown(c))
			changeState(e, s, ENEMY_HURT);
		else
			changeState(e, s, ENEMY_KNOCKDOWN_FALL);
		break;
	case RESULT_ARMORED:
		charStartNormalHit(c, s, true);
		charStartTintedFlash(c, &gFlashHurt, FLASH_PLAY_ONCE);
		charStopNormalHit(c, true);
		break;
	case RESULT_BLOCKED:
		charStartNormalHit(c, s, true);
		charStartShake(c, gSettings.blockShakeDuration, gSettings.blockShakeFrequency, gSettings.blockShakeAmplitude);
		charStopNormalHit(c, true);
		break;
	case RESULT_JUGGLE:
		if (r->damage.isKnockdown && c->knockdownPostRecoveryIgnoreTimer <= 0) {
			changeState(e, s, ENEMY_KNOCKDOWN_FALL);
			break;
		}
		c->speed.z = F(e)->juggleImpulseZ;
		charStartNormalHit(c, s, false);
		break;
	case RESULT_KNOCKDOWN:
		if (isKO(e)) {
			if (!isInStateKO(c) || (!isBoss(e) && !isMoto(e))) { // (CanReenterKOState: not bosses or motorcycles)
				startEnemyDeathFlash(e);
				changeState(e, s, KNOCKDOWN_KO_STATE);
			}
		} else {
			changeState(e, s, ENEMY_KNOCKDOWN_FALL);
		}
		break;
	case RESULT_SLIPPED:
		if (has(e, F(e)->slipAnim)) {
			c->reactionDamage = r->damage;
			changeState(e, s, ENEMY_SLIP);
		}
		break;
	}
	if (isBoss(e)) {
		bossProcessAttackResult(e, r);
		return;
	}
	if (isBlimp(e))
		return;
	// EnemySpawn
	if (isKO(e) && e->spawnState != SPAWN_COMBAT)
		spawnChangeState(e, s, SPAWN_COMBAT);
}

// NonPlayerCharacter.Hurt and Enemy.Hurt
static bool shredderCounters(Enemy* e, Scene* s, const DamageInfo* d);
static bool isSuperShredder(const Enemy* e);
static void superShredderBeforeHurt(Enemy* e, Scene* s);
static bool ssInvincible(const Enemy* e);
static void ssOnHurtAmount(Enemy* e, int amount);
static bool enemyHurt(Character* c, Scene* s, const DamageInfo* d)
{
	if (isShredder((Enemy*)c) && shredderCounters((Enemy*)c, s, d)) // (Shredder.Hurt: countered, not hurt)
		return false;
	bool mutagen = false; // (SuperShredder.Hurt(int): under his mutagen, no damage, though hurt)
	DamageInfo zero;
	if (isSuperShredder((Enemy*)c)) {
		superShredderBeforeHurt((Enemy*)c, s);
		if (ssInvincible((Enemy*)c) && d && d->valid && (int)charGetDamage(d, c) > 0) {
			zero = *d;
			zero.damage = zero.damagePlayer = 0;
			d = &zero;
			mutagen = true;
		}
	}
	bool wasAlive = !charIsDead(c);
	bool hurt = charHurt(c, s, d) || mutagen;
	if (hurt && isSuperShredder((Enemy*)c) && d && d->valid) // (SuperShredder.Hurt(int): Character.Hurt's amount)
		ssOnHurtAmount((Enemy*)c, (d->damageProperties & DAMAGE_FLAG_NO_IMMEDIATE_DAMAGE) ? 0 : (int)charGetDamage(d, c));
	if (hurt) {
		extern void playerIncreaseCombo(Player * p, bool increaseNP);
		// NonPlayerCharacter.GetDamageOwner: the player, or the player behind a projectile (whoever deflected it, else
		// its owner) or behind an enemy thrown into this one.
		Player* owner = NULL;
		const SceneObject* o = d->owner;
		if (o && o->kind == OBJ_PLAYER) {
			owner = (Player*)o;
		} else if (o && o->kind == OBJ_PROJECTILE) {
			const Projectile* pr = (const Projectile*)o;
			const SceneObject* by = pr->deflector && pr->deflector->kind == OBJ_PLAYER ? pr->deflector : pr->owner;
			if (by && by->kind == OBJ_PLAYER)
				owner = (Player*)by;
		} else if (o && o->kind == OBJ_ENEMY && ((const Character*)o)->syncedReactionInstigator &&
		           ((const Character*)o)->syncedReactionInstigator->obj.kind == OBJ_PLAYER) {
			owner = (Player*)((const Character*)o)->syncedReactionInstigator;
		}
		bool increaseNP = true;
		if (d->attack && d->attack->cls == ATTACK_CLASS_PLAYER)
			increaseNP = !d->attack->isUsingNinjaPower;
		else if (o && o->kind == OBJ_PROJECTILE && owner && ((Character*)owner)->currentAttack &&
		         ((Character*)owner)->currentAttack->cls == ATTACK_CLASS_PLAYER)
			increaseNP = !((Character*)owner)->currentAttack->isUsingNinjaPower;
		if (owner && !(isSuperShredder((Enemy*)c) && ssInvincible((Enemy*)c))) // (SuperShredder.IncreasePlayerCombo)
			playerIncreaseCombo(owner, increaseNP);
		if (charIsDead(c) && wasAlive) {
			Enemy* e = (Enemy*)c;
			rewardPlayerKO(e, s, owner);
			// (message 29, ChallengeAttack: the stage's challenges count it)
			if (s->challenges && d && d->valid)
				challengesEnemyDefeated(s, c, c->className, d->attack ? d->attack->name : NULL);
		}
		// Boss.Hurt: one beaten by a player's own special attack (Player.SpecialAttackName's): A + B, that player's
		if (isBoss((Enemy*)c) && charIsDead(c) && playerIsLocal(o) && d->attack &&
		    ((Player*)o)->attackStats[TCHR_ATTACK_SPECIAL] &&
		    !strcmp(d->attack->name, ((Player*)o)->attackStats[TCHR_ATTACK_SPECIAL]->name))
			achievementUnlock(ACH_AB);
	}
	return hurt;
}

static void onAttackAnticEnd(Character* c, Scene* s)
{
	if (isBoss((Enemy*)c))
		bossOnAttackAnticEnd((Enemy*)c, s);
	else
		charOnAttackAnticEnd(c, s);
}
static void onAttackRecoveryStart(Character* c, Scene* s)
{
	charOnAttackRecoveryStart(c, s);
	if (isJetpack((Enemy*)c))
		jetpackOnAttackRecoveryStart((Enemy*)c);
	if (((Enemy*)c)->boss && isBaxter((Enemy*)c))
		baxterOnAttackRecoveryStart((Enemy*)c);
	if (isKrangTorso((Enemy*)c))
		ktOnAttackRecoveryStart((Enemy*)c);
}
static void wallSplat(Character* c, Scene* s) { charChangeState(c, s, ENEMY_WALL_SPLAT); }
static bool canWallSplat(const Character* c) // EnemySpawn (not RoadkillRodney or Buzzer); bosses are NonPlayerCharacters: never
{
	return !((const Enemy*)c)->boss && !isRodney((const Enemy*)c) && !isBuzzer((const Enemy*)c) &&
	       !isJumperGrabber((const Enemy*)c) && !isKnucklehead((const Enemy*)c) &&
	       !isMouserModel3((const Enemy*)c) && !isTriceraton((const Enemy*)c) && !isServibot((const Enemy*)c) &&
	       !isStoneWarrior((const Enemy*)c); // (JumperGrabber, Knucklehead, MouserModel3, Triceraton, Servibot, StoneWarrior: never)
}
static bool canBeFrozen(const Character* c)
{
	if (((const Enemy*)c)->boss && isLeatherhead((const Enemy*)c) && lhIsGrudgeReactionAvailable((const Enemy*)c))
		return false; // Leatherhead
	if (((const Enemy*)c)->boss && !isLeatherhead((const Enemy*)c) && isGrudgeReactionAvailable((const Enemy*)c))
		return false; // BossHenchman
	return c->canCurrentlyBeFrozen;
}
static bool canCurrentlyDoDamage(const Character* c)
{
	if (isInStateKO(c) || charIsDead(c))
		return c->isThrownByOpponent;
	return true;
}
static bool isInSyncVictim(const Character* c)
{
	return c->state == ENEMY_SLAMMED || c->state == ENEMY_CUSTOM_SLAMMED || c->state == ENEMY_SUPLEXED;
}

static bool inSpawnProcess(const Enemy* e);

bool enemyCanBeVacuumTarget(const Enemy* e)
{
	const Character* c = &e->c;
	bool enemy = c->obj.active && !c->isInvulnerable && c->canBeHurt && c->canBePushedBack && !isInSyncVictim(c) &&
	             c->state != ENEMY_WALL_SPLAT && c->state != ENEMY_SUCK_IN_PORTAL && c->state != ENEMY_TOSSED;
	if (isPlainEnemy(e))
		return enemy; // (not an EnemySpawn)
	return enemy && c->state != ENEMY_INACTIVE && !inSpawnProcess(e) && !(isRat(e) && c->state == 45); // (Rat: not stampeding)
}

bool enemyIsInStateKO(const Enemy* e) { return isInStateKO(&e->c); }
bool enemyIsInStateKnockdown(const Enemy* e) { return isInStateKnockdown(&e->c); }

void enemyPauseKnockdownHit(Enemy* e)
{
	e->c.hasStartedHitReaction = true;
	e->c.isKnockdownHitPaused = true;
}

void enemyResetKnockdownHit(Enemy* e)
{
	e->c.hasStartedHitReaction = false;
	e->c.isKnockdownHitPaused = false;
}

void enemyForceKnockdown(Enemy* e, Scene* s) { changeState(e, s, ENEMY_KNOCKDOWN_FALL); }

void enemyPlayAnimation(Enemy* e, const char* anim) { play(e, anim); }
const char* enemyHitstunAnim(const Enemy* e) { return F(e)->hitstunAnim; }
const char* enemyKnockdownAscendingAnim(const Enemy* e) { return F(e)->knockdownAscendingAnim; }
const char* enemyIdleAnim(const Enemy* e) { return e->c.cls->idleAnim; }

void enemyFakeHit(Enemy* e, Player* instigator, bool increaseNP)
{
	scenePlaySound(e->c.scene, e->c.cls->hurtSound);
	extern void playerIncreaseCombo(Player * p, bool increaseNP);
	if (instigator)
		playerIncreaseCombo(instigator, increaseNP); // NonPlayerCharacter.IncreasePlayerCombo
}

static void fakeReaction(Enemy* e, Player* instigator, float hurtDuration, bool increaseNP, const char* anim)
{
	enemyFakeHit(e, instigator, increaseNP);
	play(e, anim);
	if (instigator && enemyFaceInstigatorOnHit(e)) // (FaceInstigatorOnHit)
		charFaceObject(&e->c, &((Character*)instigator)->obj);
	if (isInStateHurt(&e->c))
		e->c.localTimer = hurtDuration;
}

void enemyFakeHurt(Enemy* e, Player* instigator, float hurtDuration, bool increaseNP)
{
	fakeReaction(e, instigator, hurtDuration, increaseNP, F(e)->hitstunAnim);
}

void enemyFakeDizzy(Enemy* e, Player* instigator, float hurtDuration, bool increaseNP)
{
	fakeReaction(e, instigator, hurtDuration, increaseNP, "SpearDizzy");
}

// Enemy.CanBeGroundHitByDiveKick, and EnemySpawn's: not while inactive or still spawning.
bool enemyCanBeGroundHitByDiveKick(const Enemy* e)
{
	const Character* c = &e->c;
	if (isBlimp(e))
		return false; // (FootBlimp's: never)
	bool enemy = c->obj.active && !c->isInvulnerable && c->canBeHurt && !isInSyncVictim(c) && !charIsDead(c) && c->bodyEnabled &&
	             c->obj.visibleOnScreen && !isInStateKnockdown(c) && c->state != ENEMY_WALL_SPLAT &&
	             c->state != ENEMY_SUCK_IN_PORTAL && c->state != ENEMY_TOSSED;
	if (isPlainEnemy(e))
		return enemy; // (not an EnemySpawn)
	return enemy && c->state != ENEMY_INACTIVE && !inSpawnProcess(e) && !(isRat(e) && c->state == 45); // (Rat: not stampeding)
}

static bool isRatKing(const Enemy* e);
static bool ratKingOnAnimationEvent(Enemy* e, Scene* s, const char* event);
static bool isMetalhead(const Enemy* e);
static bool metalheadOnAnimationEvent(Enemy* e, const char* event);
static void onAnimationEvent(Character* c, Scene* s, const char* event)
{
	if (isMouserModel3((Enemy*)c) && mm3OnAnimationEvent((Enemy*)c, s, event))
		return;
	if (isBoss((Enemy*)c) && isRatKing((Enemy*)c) && ratKingOnAnimationEvent((Enemy*)c, s, event))
		return;
	if (isBoss((Enemy*)c) && isSlash((Enemy*)c) && slashOnAnimationEvent((Enemy*)c, s, event))
		return;
	if (isBoss((Enemy*)c) && isMetalhead((Enemy*)c) && metalheadOnAnimationEvent((Enemy*)c, event))
		return;
	if (isBoss((Enemy*)c) && isZorax((Enemy*)c) && !strcmp(event, "Stampede")) // (Zorax.AnimationMessageReceived)
		zxStartStampedeEvent((Enemy*)c, s);
	if (isBoss((Enemy*)c) && isBaxter((Enemy*)c) && !strcmp(event, "Summon")) // (Baxter.AnimationMessageReceived)
		baxterOnSummon((Enemy*)c, s);
	if (isBoss((Enemy*)c) && bossOnAnimationEvent((Enemy*)c, event, &event))
		return;
	charOnThrowImpactEvent(c, s, event);
	if (isBoss((Enemy*)c) && !strcmp(event, "Shoot"))
		bossShoot((Enemy*)c, s); // (Character's Shoot)
	else if (!strcmp(event, "Shoot") && !(isBuzzer((Enemy*)c) && buzzerShoot((Enemy*)c, s)) && !turboShoot((Enemy*)c, s))
		enemyShoot((Enemy*)c, s);
	if (isStatue((Enemy*)c)) {
		extern void statueAnimationEvent(Enemy* e, const char* event);
		statueAnimationEvent((Enemy*)c, event);
	}
	if (!strcmp(event, "EndOfAntic"))
		c->cvt->onAttackAnticEnd(c, s);
	else if (!strcmp(event, "StartOfRecovery"))
		c->cvt->onAttackRecoveryStart(c, s);
	else if (!strcmp(event, "Hurt")) {
		c->cvt->hurt(c, s, &c->reactionDamage);
		scenePlaySound(s, c->cls->bounceSound);
	}
	else if (!strcmp(event, "Throw") && isThrower((Enemy*)c))
		throwThrowable((Enemy*)c, s); // (message 69 to itself)
	if (!strcmp(event, "StartAttackDrop") && isJetpack((Enemy*)c))
		jetpackStartAttackDrop((Enemy*)c);
	if (!strcmp(event, "Spawn") && isMotherMouser((Enemy*)c))
		motherMouserOnSpawnEvent((Enemy*)c, s);
	else if (!strcmp(event, "Slammed")) {
		Enemy* e = (Enemy*)c;
		// The ground impact at its anchor (local, facing as it does).
		const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
		float ax = 0, ay = 0;
		if (fr->anchorCount > 0) {
			ax = c->anim.set->anchors[fr->anchorFirst].x;
			ay = c->anim.set->anchors[fr->anchorFirst].y;
		}
		FX* fx = fxSpawn(s, gSettings.environmentalVFXPath,
		                 (Vec3){ pos(e).x + (isFacingRight(e) ? ax : -ax), pos(e).y + 0.1f, pos(e).z - ay });
		if (fx)
			fxPlay(fx, "GroundImpact");
		if (((c->reactionDamage.valid && c->reactionDamage.damage >= (float)c->hp) || isKO(e)) &&
		    c->anim.frame == e->slamDeathFrameId)
			startEnemyDeathFlash(e);
	} else if (!strcmp(event, "Suplexed")) {
		Enemy* e = (Enemy*)c;
		const float* d = F(e)->suplexedDisplacement;
		FX* fx = fxSpawn(s, gSettings.environmentalVFXPath,
		                 (Vec3){ pos(e).x + (isFacingRight(e) ? d[0] : -d[0]), pos(e).y + 0.1f + d[1], pos(e).z + d[2] });
		if (fx) {
			fxPlay(fx, "GroundImpact");
			fx->obj.flipped = c->speed.x < 0;
		}
	}
	if (!strcmp(event, "Shoot") && isWaitThrower((Enemy*)c)) // (StoneWarriorGrenadier's, FootDynamite's: it let go)
		((Enemy*)c)->swHasThrown = true;
	if (isPizzaMonster((Enemy*)c)) // (PizzaMonster.AnimationMessageReceived, after the rest)
		pmOnAnimationEvent((Enemy*)c, s, event);
	if (isSuperShredder((Enemy*)c)) { // (SuperShredder.AnimationMessageReceived, after the rest)
		extern void superShredderAnimationEvent(Enemy* e, Scene* s, const char* event);
		superShredderAnimationEvent((Enemy*)c, s, event);
	}
	if (gSurvival && !strcmp(event, "DeathExplode")) { // (the exploding enemies modifier's blast)
		Enemy* e = (Enemy*)c;
		if (e->canBeExplodingEnemy && gSurvival->info->modifierExplodingEnemies) {
			const AttackStats* blast = s->attacks ? attackFind(s->attacks, "ExplodingEnemyBlast") : NULL;
			if (blast)
				projectileSpawnEx(s, &c->obj, blast, c->obj.pos, (Vec3){ 0, 0, 0 }, (Vec3){ 0, 0, 0 }, (Vec3){ 0, 0, 0 });
		}
	} else if (gSurvival && !strcmp(event, "SpawnDrop")) { // (CheckSpawnEnemyPickup: a crystal shard now and then)
		Enemy* e = (Enemy*)c;
		// (by CameraBlockTrigger.GetCurrentDifficulty: one player, two or three, four or more)
		int diff = camBlockCurrentDifficulty(s), dn = diff == 1 ? 0 : diff == 2 ? 1 : 2;
		if (!gSurvival->info->kidsMode && F(e)->checkSurvivalPickupDrop &&
		    sceneRandomDouble(s, "Enemy.CheckSpawnEnemyPickup") < (double)gSurvival->data->crystalShardDropChance[dn].v)
			sceneSpawnPooled(s, gSurvival->data->crystalShardPickupPool, c->obj.pos);
	}
}

const AnimSet* (*gEnemyRankOverlayLoader)(const char* path);

// Enemy.PlayAnimation's rank overlay part: its animation of the same name (keeping its frame, or from the start at the
// enemy's delay), else it stops (drawing only)
void enemyRankOverlayPlay(Enemy* e, const char* name, bool keepFrame, float speed)
{
	if (!e->rankOverlaySet)
		return;
	Animator* o = &e->rankOverlay;
	int anim = animFind(o->set, name); // (TryGetAnimationByName)
	if (anim < 0) {
		animatorStop(o);
		return;
	}
	int frame = o->frame;
	float delay = o->delay;
	animatorSetAnim(o, anim);
	if (keepFrame) {
		animatorSetFrame(o, frame);
		o->delay = delay;
	} else {
		animatorReplay(o);
		o->delay = C(e)->anim.delay;
	}
	o->playSpeed = speed;
}

void enemyRankOverlayStop(Enemy* e)
{
	if (e->rankOverlaySet)
		animatorStop(&e->rankOverlay);
}

void enemyRankOverlayResume(Enemy* e)
{
	if (e->rankOverlaySet)
		animatorResume(&e->rankOverlay);
}

// Enemy.ComputeMaxHP (SetupMaxHP: its own, or its rank's)
static void computeRankMaxHP(Enemy* e)
{
	Character* c = C(e);
	c->maxHP = c->cls->maxHP;
	if (e->rank == 2 && F(e)->rank2MaxHP > 0)
		c->maxHP = F(e)->rank2MaxHP;
	else if (e->rank == 3 && F(e)->rank3MaxHP > 0)
		c->maxHP = F(e)->rank3MaxHP;
}

void enemySetRank(Enemy* e, Scene* s, int rank)
{
	(void)s;
	Character* c = C(e);
	e->rank = rank;
	computeRankMaxHP(e);
	if (!charIsDead(c))
		c->hp = c->maxHP;
	if (rank > 1) {
		e->paletteIndex = rank == 2 ? F(e)->rank2ShaderPaletteIndex : F(e)->rank3ShaderPaletteIndex;
		const char* set = rank == 2 ? F(e)->rank2OverlayAnimSet : F(e)->rank3OverlayAnimSet;
		if (set[0]) {
			e->rankOverlaySet = gEnemyRankOverlayLoader ? gEnemyRankOverlayLoader(set) : NULL;
			e->rankOverlayPalette = rank == 2 ? F(e)->rank2OverlayShaderPaletteIndex : F(e)->rank3OverlayShaderPaletteIndex;
			if (e->rankOverlaySet) { // (_rankOverlay.Init, then PlayAnimation(its current animation, keepFrame))
				animatorInit(&e->rankOverlay, e->rankOverlaySet);
				enemyRankOverlayPlay(e, animatorName(&c->anim), true, c->anim.playSpeed);
			}
		}
	} else {
		e->paletteIndex = F(e)->shaderPaletteIndex;
		e->rankOverlaySet = NULL;
	}
	if (F(e)->kind == ENEMY_ROADKILL_RODNEY_SURVIVAL) // (RoadkillRodneySurvival.SetRank: its first grenades' delay)
		e->grenadeDropTimer = rank == 2 ? sceneRandomFloat(s, "RoadkillRodneySurvival.SetRank", F(e)->grenadeDropDelayRank2.min,
		                                                  F(e)->grenadeDropDelayRank2.max)
		                    : rank == 3 ? sceneRandomFloat(s, "RoadkillRodneySurvival.SetRank", F(e)->grenadeDropDelayRank3.min,
		                                                   F(e)->grenadeDropDelayRank3.max)
		                                : 0;
}

bool enemyIsKO(const Enemy* e) { return charIsDead(&e->c); }

void enemyKill(Enemy* e, Scene* s)
{
	if (!isInStateKO(C(e)))
		changeState(e, s, koStateOf(e));
}

static void runState(Character* c, Scene* s, uint8_t st, int step, float dt);

// EnemySpawn.OnCollision / Enemy.OnCollision: running in crosses bumpers, and so does an enemy already in one
// (or in the air over one that lets airborne enemies through).
static bool onCollision(Character* c, SceneObject* other)
{
	Enemy* e = (Enemy*)c;
	if (other->kind != OBJ_BUMPER)
		return true;
	if (c->state == ENEMY_RUN_IN && !isBoss(e))
		return false;
	const Bumper* b = (const Bumper*)other;
	if ((b->permitAirEnemies && c->obj.pos.z >= other->pos.z) || e->insideBumper == other) {
		e->insideBumper = other;
		return false;
	}
	return true;
}

// Character.PlayAnimation (FootMotorcycle's: its dust)
static Animator* tenderizerAttackAnimator(Enemy* e, const AttackStats* a);
static bool cvtReplaceAttackOutcome(Character* c, Scene* s, const AttackResult* r); // (tenderizer.inl)
// Tenderizer.ApplyAttack: Throwables don't touch it
static bool isDirtbag(const Enemy* e);
bool enemyBossIgnoresFriendlyFire(const Enemy* e, const Character* attacker);
static bool cvtIgnoresAttacker(const Character* c, const Character* attacker)
{
	if (enemyBossIgnoresFriendlyFire((const Enemy*)c, attacker))
		return true;
	// (Dirtbag.ApplyAttack: its own holes don't touch it)
	if (isDirtbag((const Enemy*)c) && attacker->obj.kind == OBJ_HAZARD && ((const Hazard*)attacker)->data->isManhole)
		return true;
	return isTenderizer((const Enemy*)c) && attacker->obj.kind == OBJ_PROJECTILE && ((const Projectile*)attacker)->data->isThrowable;
}

// GetAttackAnimator (Tenderizer: its gunner's attacks play on the passenger)
static Animator* cvtAttackAnimator(Character* c, const AttackStats* a)
{
	Enemy* e = (Enemy*)c;
	return isTenderizer(e) ? tenderizerAttackAnimator(e, a) : &c->anim;
}

// OnAttackOutcome (after Character's): JumperGrabber's and Mouser's bites
static bool ratKingReplacesAttackOutcome(Enemy* e);
static void ratKingOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r);
static bool isBebopPair(const Enemy* e);
static void bebopPairOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r);
static void superShredderOnAttackOutcome(Enemy* e, const AttackResult* r);
static void psOnAttackOutcome(Enemy* e, const AttackResult* r);
static void cvtOnAttackOutcome(Character* c, Scene* s, const AttackResult* r)
{
	if (isBoss((Enemy*)c) && isRatKing((Enemy*)c))
		ratKingOnAttackOutcome((Enemy*)c, s, r);
	if (isBoss((Enemy*)c) && isSlash((Enemy*)c))
		slashOnAttackOutcome((Enemy*)c, s, r);
	if (isShredder((Enemy*)c))
		shredderOnAttackOutcome((Enemy*)c, s, r);
	if (isSuperShredder((Enemy*)c))
		superShredderOnAttackOutcome((Enemy*)c, r);
	if (isParadoxShredder((Enemy*)c)) // (ParadoxShredder.OnAttackOutcome, after the rest)
		psOnAttackOutcome((Enemy*)c, r);
	if (isBebopPair((Enemy*)c))
		bebopPairOnAttackOutcome((Enemy*)c, s, r);
	if (isMouserFamily((Enemy*)c))
		jumperAfterAttackOutcome((Enemy*)c, s, r);
	if (isPizzaMonster((Enemy*)c)) // (JumperGrabber.OnAttackOutcome: its bite on the player)
		jumperOnAttackOutcome((Enemy*)c, s, r);
	if (isSpear((Enemy*)c))
		spearOnAttackOutcome((Enemy*)c, s, r);
	if (isGuandao((Enemy*)c))
		guandaoOnAttackOutcome((Enemy*)c, s, r);
	if (isLeatherhead((Enemy*)c))
		leatherheadOnAttackOutcome((Enemy*)c, s, r);
	if (isMouserModel3((Enemy*)c))
		mm3OnAttackOutcome((Enemy*)c, r);
	if (isTriceraton((Enemy*)c))
		triOnAttackOutcome((Enemy*)c, s, r, "Triceraton.OnAttackOutcome", F((Enemy*)c)->pokeFXPath);
	if (isBoss((Enemy*)c) && isZorax((Enemy*)c))
		zoraxOnAttackOutcome((Enemy*)c, s, r);
}

static void cvtOnSetFlipped(Character* c, bool flipped)
{
	if (isBallAndChain((Enemy*)c))
		ballChainOnSetFlipped(c, flipped);
}

static Rect wingnutVisibilityZone(const Character* c, Rect r);
static bool wingnutAttackAnimations(const Character* c, const AttackStats* a, const char** anim, const char** loop,
                                   const char** recovery);
static bool wingnutAttackBoxDepth(const Character* c, int i, Range* out);
// Get3DAttackBoxDepth: ChromeDome's fist, Wingnut's dives
static bool cvtAttackBoxDepth(const Character* c, int i, Range* out)
{
	if (((const Enemy*)c)->boss && isChromeDome((const Enemy*)c))
		return cdAttackBoxDepth(c, i, out);
	return wingnutAttackBoxDepth(c, i, out);
}
static Rect cvtVisibilityZone(const Character* c, Rect r)
{
	if (isWingnut((const Enemy*)c))
		return wingnutVisibilityZone(c, r);
	if (((const Enemy*)c)->shield)
		return shieldVisibilityZone((const Enemy*)c, r);
	return isKnucklehead((const Enemy*)c) ? knuckleheadVisibilityZone(c, r) : r;
}

static void cvtPlayAnimation(Character* c, const char* name, bool keepFrame, float speed)
{
	if (isMoto((Enemy*)c))
		motoOnPlayAnimation((Enemy*)c, c->scene, name);
	if (isBallAndChain((Enemy*)c) && ballChainPlayAnimation(c, name, keepFrame, speed))
		return;
	charPlayAnimationBase(c, name, keepFrame, speed);
	enemyRankOverlayPlay((Enemy*)c, name, keepFrame, speed); // (Enemy.PlayAnimation: its rank's armor follows)
	if (isStatue((Enemy*)c)) {
		extern void statuePlayLayers(Enemy* e, const char* name, bool keepFrame, float speed);
		statuePlayLayers((Enemy*)c, name, keepFrame, speed);
	}
	if (isSuperShredder((Enemy*)c)) {
		extern void superShredderPlayLayers(Enemy* e, const char* name, bool keepFrame, float speed);
		superShredderPlayLayers((Enemy*)c, name, keepFrame, speed);
	}
}

static bool metalheadBlocksAttack(const Enemy* e, const DamageInfo* d);
static bool cvtBlocksAttack(Character* c, const Character* attacker, const DamageInfo* d)
{
	extern bool superShredderBlocks(const Enemy* e, const DamageInfo* d);
	return metalheadBlocksAttack((const Enemy*)c, d) || (((Enemy*)c)->shield && shieldBlocksAttack((Enemy*)c, attacker, d)) ||
	       superShredderBlocks((const Enemy*)c, d);
}

static void cvtOnAttackBlock(Character* c, Scene* s, const AttackResult* r)
{
	(void)s;
	if (isEnforcer((Enemy*)c))
		enforcerOnAttackBlock((Enemy*)c, r);
	if (isServibot((Enemy*)c)) {
		AttackResult r2 = *r;
		servibotOnAttackBlock((Enemy*)c, s, &r2);
	}
	if (isBoss((Enemy*)c) && isZorax((Enemy*)c))
		zoraxOnAttackBlock((Enemy*)c, s, r);
	// FootBaton.OnAttackBlock: a player it blocked takes its block's hit
	if (isBaton((Enemy*)c) && r->damage.valid && r->damage.owner && r->damage.owner->kind == OBJ_PLAYER &&
	    ((Enemy*)c)->specialAttack) {
		Character* pc = (Character*)r->damage.owner;
		DamageInfo d = damageInfoGenerate(((Enemy*)c)->specialAttack, &c->obj);
		d.faceInstigatorOnHit = false;
		d.depth = charVulnBoxDepth(pc);
		charApplyAttackDirect(pc, s, c->obj.pos, &d, -1);
	}
}

static bool cvtCanAlwaysBlock(const Character* c)
{
	return isServibot((const Enemy*)c) && ((const Enemy*)c)->sbCanAlwaysBlock;
}

// (OverlayComponent.Tick: the rank overlay's animator while the enemy's shown)
static void cvtTickComponents(Character* c, float dt)
{
	Enemy* e = (Enemy*)c;
	if (e->rankOverlaySet && c->anim.visible)
		animatorTick(&e->rankOverlay, dt);
}

static void cvtSetPaused(Character* c, bool paused)
{
	if (((Enemy*)c)->shield) // (TriceratonEnforcer.Paused / Zorax.Paused: its shield's too)
		((Animator*)c->vulnAnimator)->paused = paused;
}

static bool cvtAttackAnimations(const Character* c, const AttackStats* a, const char** anim, const char** loop,
                                const char** recovery)
{
	return wingnutAttackAnimations(c, a, anim, loop, recovery) || zoraxAttackAnimations(c, a, anim, loop, recovery);
}

static const CharacterVT enemyVT = {
	.onCollision = onCollision,
	.runState = runState,
	.processAttackResult = processAttackResult,
	.onAttackAnticEnd = onAttackAnticEnd,
	.onAttackRecoveryStart = onAttackRecoveryStart,
	.stopAttack = enemyStopAttack,
	.hurt = enemyHurt,
	.onAnimationEvent = onAnimationEvent,
	.wallSplat = wallSplat,
	.canCurrentlyBeGrabbed = canCurrentlyBeGrabbed,
	.startGrabReaction = startGrabReaction,
	.stopGrabReaction = stopGrabReaction,
	.stopGrab = stopGrab,
	.idleAnim = getIdleAnim,
	.isInStateKO = isInStateKO,
	.isInStateKnockdown = isInStateKnockdown,
	.isInStateHurt = isInStateHurt,
	.canWallSplat = canWallSplat,
	.canBeFrozen = canBeFrozen,
	.canCurrentlyDoDamage = canCurrentlyDoDamage,
	.isInSynchronizedAttackAsVictim = isInSyncVictim,
	.isArmoredExtra = bossIsArmoredExtra,
	.afterApplyPushback = rodneyAfterApplyPushback,
	.playAnimation = cvtPlayAnimation,
	.isOnGroundExtra = buzzerIsOnGroundExtra,
	.attackAnimator = cvtAttackAnimator,
	.replaceAttackOutcome = cvtReplaceAttackOutcome,
	.onAttackOutcome = cvtOnAttackOutcome,
	.ignoresAttacker = cvtIgnoresAttacker,
	.blocksAttack = cvtBlocksAttack,
	.onAttackBlock = cvtOnAttackBlock,
	.setPaused = cvtSetPaused,
	.tickComponents = cvtTickComponents,
	.canAlwaysBlock = cvtCanAlwaysBlock,
	.adjustPosition = jetpackAdjustPosition,
	.hpChanged = jetpackHPChanged,
	.onSetFlipped = cvtOnSetFlipped,
	.visibilityZone = cvtVisibilityZone,
	.attackAnimations = cvtAttackAnimations,
	.attackBoxDepth = cvtAttackBoxDepth,
	.equipmentAnimName = arbalestEquipmentAnimName,
};

// The attack box type an enemy deals (GetAttackBoxDefaultType, with EnemySpawn's ground pound).
uint16_t enemyAttackBoxType(const Character* c)
{
	uint16_t t = c->isThrownByOpponent ? (COL_ENEMY | COL_BREAKABLE) : COL_PLAYER;
	if (isStatue((const Enemy*)c)) { // (StatueOfTyranny.GetAttackBoxType)
		extern bool statueHitsEveryoneNow(const Enemy* e);
		return statueHitsEveryoneNow((const Enemy*)c) ? (COL_PLAYER | COL_ENEMY | COL_BREAKABLE) : t;
	}
	if (((const Enemy*)c)->boss && cdPunchShown((const Enemy*)c)) // (ChromeDome's fist: everyone)
		return COL_PLAYER | COL_ENEMY | COL_BREAKABLE;
	if (((const Enemy*)c)->boss)
		return c->state == 24 ? (COL_PLAYER | COL_ENEMY | COL_BREAKABLE) : t; // (BossHenchman's charge)
	if (c->state == ENEMY_GROUND_POUND)
		t |= COL_BREAKABLE;
	return t;
}

static void stateSuckInPortal(Enemy* e, Scene* s, int step, float dt);
static void runState(Character* c, Scene* s, uint8_t st, int step, float dt)
{
	Enemy* e = (Enemy*)c;
	if (isBoss(e) && bossRunState(e, s, st, step, dt))
		return;
	if (isBlimp(e) && blimpRunState(e, s, st, step, dt))
		return;
	if (isMoto(e) && motoRunState(e, s, st, step, dt))
		return;
	if (isBuzzer(e) && buzzerRunState(e, s, st, step, dt))
		return;
	if (isJetpack(e) && jetpackRunState(e, s, st, step, dt))
		return;
	if (isWhip(e) && whipRunState(e, s, st, step, dt))
		return;
	if (isKunai(e) && kunaiRunState(e, s, st, step, dt))
		return;
	if (isMouserFamily(e) && jumperRunState(e, s, st, step, dt))
		return;
	if (isPizzaMonster(e) && pmRunState(e, s, st, step, dt))
		return;
	if (isKrangTorso(e) && ktRunState(e, s, st, step, dt))
		return;
	if (isKnucklehead(e) && knuckleheadRunState(e, s, st, step, dt))
		return;
	if (isSpear(e) && spearRunState(e, s, st, step, dt))
		return;
	if (isArbalest(e) && arbalestRunState(e, s, st, step, dt))
		return;
	if (isGuandao(e) && guandaoRunState(e, s, st, step, dt))
		return;
	if (isElite(e) && eliteRunState(e, s, st, step, dt))
		return;
	if (isMouserModel3(e) && mm3RunState(e, s, st, step, dt))
		return;
	if (isTriceraton(e) && triRunState(e, s, st, step, dt))
		return;
	if (isServibot(e) && servibotRunState(e, s, st, step, dt))
		return;
	if ((isStoneWarrior(e) || isDynamite(e)) && swRunState(e, s, st, step, dt))
		return;
	if (isBallAndChain(e))
		ballChainBeforeState(e, st, step);
	if (isBow(e) && bowRunState(e, s, st, step, dt))
		return;
	if (isRodney(e)) {
		if (st >= 40) {
			rodneyRunState(e, s, st, step, dt);
			return;
		}
		if (st == ENEMY_IDLE) {
			rodneyStateIdle(e, s, step, dt);
			return;
		}
		if (st == ENEMY_ROAMING) {
			rodneyStateRoaming(e, s, step, dt);
			return;
		}
		if (st == ENEMY_HURT && step == STEP_POSTTICK && c->hasStartedHitReaction && charOnGround(c)) {
			// RoadkillRodney.StateHurt: landed from its hop, it stops
			stateHurt(e, s, step, dt);
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
			return;
		}
	}
	switch (st) {
	case ENEMY_IDLE:                   stateIdle(e, s, step, dt); break;
	case ENEMY_KNOCKDOWN_FALL:         stateKnockdownFall(e, s, step, dt); break;
	case ENEMY_GET_UP:                 stateGetUp(e, s, step, dt); break;
	case ENEMY_LAND:                   stateLand(e, s, step, dt); break;
	case ENEMY_FALL:                   stateFall(e, s, step, dt); break;
	case ENEMY_HURT:                   stateHurt(e, s, step, dt); break;
	case ENEMY_JUMP:                   stateJump(e, s, step, dt); break;
	case ENEMY_KO:                     stateKO(e, s, step, dt); break;
	case ENEMY_APPEAR:                 stateAppear(e, s, step, dt); break;
	case ENEMY_FALL_BLIMP:             stateFallBlimp(e, s, step, dt); break;
	case ENEMY_INACTIVE:               stateInactive(e, s, step, dt); break;
	case ENEMY_RUN_IN:                 stateRunIn(e, s, step, dt); break;
	case ENEMY_WALK_IN_DOWNWARDS:      stateWalkInDownwards(e, s, step, dt); break;
	case ENEMY_JUMP_KICK:              stateJumpKick(e, s, step, dt); break;
	case ENEMY_GROUND_POUND:           stateGroundPound(e, s, step, dt); break;
	case ENEMY_PENDING:                statePending(e, s, step, dt); break;
	case ENEMY_ROAMING:                stateRoaming(e, s, step, dt); break;
	case ENEMY_SEEKING:                stateSeeking(e, s, step, dt); break;
	case ENEMY_KNOCKDOWN_FALL_NO_HIT:  stateKnockdownFallNoHit(e, s, step, dt); break;
	case ENEMY_WALL_SPLAT:             stateWallSplat(e, s, step, dt); break;
	case ENEMY_SLIP:                   stateSlip(e, s, step, dt); break;
	case ENEMY_GRAB_REACTION:          stateGrabReaction(e, s, step, dt); break;
	case ENEMY_GRAB:                   stateGrab(e, s, step, dt); break;
	case ENEMY_GRAB_REACTION_PUSH_AWAY: stateGrabReactionPushAway(e, s, step, dt); break;
	case ENEMY_THROWN:                 stateThrown(e, s, step, dt); break;
	case ENEMY_SLAMMED:                stateSlammed(e, s, step, dt); break;
	case ENEMY_CUSTOM_SLAMMED:         stateCustomSlammed(e, s, step, dt); break;
	case ENEMY_TOSSED:                 stateTossed(e, s, step, dt); break;
	case ENEMY_SUPLEXED:               stateSuplexed(e, s, step, dt); break;
	case ENEMY_ATTACK_DEFAULT:         stateAttackDefault(e, s, step, dt); break;
	case ENEMY_ATTACK2:                stateAttack2(e, s, step, dt); break;
	case ENEMY_ATTACK_FINISHER:        stateAttackFinisher(e, s, step, dt); break;
	case ENEMY_COUNTER_ATTACK:         stateCounterAttack(e, s, step, dt); break;
	case ENEMY_QUICK_MELEE_ATTACK:     stateQuickMeleeAttack(e, s, step, dt); break;
	case ENEMY_RETREATING:             stateRetreating(e, s, step, dt); break;
	case ENEMY_JUMP_TO_POSITION:       stateJumpToPosition(e, s, step, dt); break;
	case ENEMY_BLOCKING:               stateBlocking(e, s, step, dt); break;
	case ENEMY_KATANA_MOVE_TO_JUMP:    stateMoveToJump(e, s, step, dt); break;
	case ENEMY_KATANA_JUMP_STAB:       stateJumpStab(e, s, step, dt); break;
	case ENEMY_KATANA_JUMP_STAB_LANDING: stateJumpStabLanding(e, s, step, dt); break;
	case ENEMY_SUCK_IN_PORTAL:         stateSuckInPortal(e, s, step, dt); break;
	default: break; // (grabs, throws and the other states aren't ported yet)
	}
}

// ---- MouserFactory ----

void enemySetupHooked(Enemy* e, Scene* s, bool flipped, float speed, const char* renderLayer)
{
	Character* c = C(e);
	e->trigger = TRIG_CUSTOM;
	e->strategy = STRAT_MOUSER_HOOKED;
	play(e, "JumpPeak");
	e->hasShadowOff = true;
	charSetFlipped(c, flipped);
	c->maxSpeed = (Vec3){ speed * (float)charHValue(c), 0, 0 };
	c->renderLayer = renderLayer[0] ? renderLayer : NULL; // (InstanceRenderPriority)
	(void)s;
}

void enemyDropHooked(Enemy* e, Scene* s)
{
	Character* c = C(e);
	c->accel = (Vec3){ 0, 0, gSettings.gravityAcceleration };
	c->maxSpeed = (Vec3){ 0, 0, gSettings.gravityMaxSpeed };
	enemyForceSpawn(e, s);
}

// ---- VacuumPortal ----

bool enemyCanSuckInPortal(const Enemy* e)
{
	const Character* c = &e->c;
	if (!F(e)->suckInPortalAnim[0])
		return false;
	if (isInStateKnockdown(c) && c->hasStartedHitReaction && !c->isKnockdownHitPaused)
		return true;
	return c->state == ENEMY_THROWN && strcmp(animName(e), F(e)->shoulderThrownAnim) != 0;
}

void enemySuckInPortal(Enemy* e, Scene* s, struct VacuumPortal* portal)
{
	if (e->c.state != ENEMY_SUCK_IN_PORTAL) {
		e->portal = portal;
		changeState(e, s, ENEMY_SUCK_IN_PORTAL);
	}
}

static uint8_t kSuckInPortalColors[3][4] = { { 255, 255, 255, 255 }, { 0, 0, 0, 0 }, { 255, 255, 255, 255 } };
static const FlashAnim kSuckInPortalFlash = { 0.05f, FLASH_MODE_FLASH, 3, kSuckInPortalColors }; // (TintedFlashAnimation.SUCKINPORTAL)

// Enemy.StateSuckInPortal: slowed, a moment, then off the ground and pulled toward the portal's mouth, shrinking and
// spinning as it nears, gone once there
static void stateSuckInPortal(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->localTimer = 0.5f;
		Vec3 m = c->maxSpeed;
		m.x = m.x < -80 ? -80 : m.x > 80 ? 80 : m.x;
		m.y = m.y < -80 ? -80 : m.y > 80 ? 80 : m.y;
		if (m.z < 0)
			m.z = 0;
		c->maxSpeed = m;
		c->affectedByPassiveSpeed = false;
		break;
	}
	case STEP_TICK:
		if (c->bodyEnabled) {
			c->localTimer -= dt;
			if (c->localTimer <= 0) {
				play(e, F(e)->suckInPortalAnim);
				charSetBodyEnabled(c, s, false);
				c->obj.pos.z += 24;
			}
		} else if (e->portal) {
			const LvlExotic* pd = e->portal->data;
			Vec3 pp = e->portal->obj.pos;
			Vec3 v = { pp.x + pd->portalSuckOffset[0] - pos(e).x, pp.y + pd->portalSuckOffset[1] - pos(e).y,
			           pp.z + pd->portalSuckOffset[2] - pos(e).z };
			float len = (float)sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
			float step2 = fminf(len, pd->suckInSpeed);
			if (step2 > 0) {
				float inv = 1.0f / len; // (Vector3.Normalize)
				v = (Vec3){ v.x * inv, v.y * inv, v.z * inv };
				c->obj.pos = (Vec3){ c->obj.pos.x + v.x * step2 * dt, c->obj.pos.y + v.y * step2 * dt, c->obj.pos.z + v.z * step2 * dt };
			}
			float before = len / pd->suckInSpeed, after = (len - step2 * dt) / pd->suckInSpeed;
			if (before > 0.2f && after <= 0.2f)
				charStartTintedFlash(c, &kSuckInPortalFlash, FLASH_LOOP);
			if (len < pd->scalingStartReach) {
				float k = len / pd->scalingStartReach;
				k = k < 0 ? 0 : k > 1 ? 1 : k;
				c->scale = (1.0f - pd->suckMinScale) * k + pd->suckMinScale;
				c->animRotation += 10.0f * dt * (1.0f - k);
				float r = 15.0f * (1.0f - k), a = -c->animRotation; // (Vector2.GetRotated)
				float ox = (float)((double)r * cos((double)a)), oy = (float)((double)r * sin((double)a));
				c->animOffset = (Vec3){ ox, 0, oy };
			}
			if (len <= pd->dieReach) {
				charDie(c);
				sceneSetActive(s, &c->obj, false);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e);
		break;
	}
}

// ---- Spawn states ----

static void spawnStateWaitForCamBlock(Enemy* e, Scene* s, int step, float dt)
{
	(void)s;
	(void)dt;
	if (step == STEP_CONSTRUCTOR && !isMoto(e) && !isKnucklehead(e)) { // (FootMotorcycle, Knucklehead: none)
		if (F(e)->spawnAnimation[0]) {
			play(e, F(e)->spawnAnimation);
			e->c.shadowVisible = !e->hasShadowOff; // ToggleShadow(HasShadow)
			charSetPaused(&e->c, e->trigger == TRIG_PLAYED_ANIMATION_IN_VIEW);
		} else {
			play(e, getIdleAnim(&e->c));
		}
	}
}

static void spawnStateStartCamBlock(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	if (step == STEP_TICK && (e->c.anim.finished || e->c.anim.paused))
		spawnChangeState(e, s, SPAWN_WAITING_TO_SPAWN);
}

static bool screenContains(const Scene* s, int x, int y)
{
	Rect z = sceneScreenZone(s);
	return z.x <= x && x < z.x + z.w && z.y <= y && y < z.y + z.h;
}

static void spawnStateWaitingToSpawn(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	if (step == STEP_CONSTRUCTOR && (isMoto(e) || isKnucklehead(e)))
		return; // (FootMotorcycle, Knucklehead: no constructor)
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->shadowVisible = false; // ToggleShadow(false) until it spawns
		switch (e->strategy) {
		case STRAT_WAIT: case STRAT_WAIT_AND_WALK_IN_DOWNWARDS: case STRAT_WAIT_AND_ATTACK:
		case STRAT_WAIT_AND_WALK_IN_DOWNWARDS_AND_ATTACK: {
			c->shadowVisible = true;
			char start[48];
			snprintf(start, sizeof(start), "%sStart", f->spawnAnimation);
			if (f->spawnAnimation[0] && strcasecmp(animName(e), start) != 0) {
				play(e, f->spawnAnimation);
				charSetPaused(c, e->trigger == TRIG_PLAYED_ANIMATION_IN_VIEW);
			} else {
				play(e, getIdleAnim(c));
			}
			break;
		}
		case STRAT_FALL:
			play(e, f->jumpFallAnim);
			c->displacementEnabled = false;
			c->obj.pos.z = 270.0f + 20.0f; // GameResolution.Y + 20
			break;
		case STRAT_FALL_IN_PLACE: case STRAT_FALL_IN_PLACE_BLIMP: case STRAT_MOUSER_HOOKED:
			play(e, f->jumpFallAnim);
			if (e->strategy == STRAT_FALL_IN_PLACE_BLIMP && c->vehicle.hasAnim) // (its board stopped till it drops)
				animatorStop(&c->vehicle.anim);
			break;
		case STRAT_JUMP:
			play(e, f->jumpUpAnim);
			break;
		case STRAT_KITE_IN: // (under its kite, rising from below till it's where it was placed)
			play(e, "KiteAscend");
			e->desiredKiteHeight = c->obj.pos.z;
			c->accel = (Vec3){ 0, 0, 0 };
			c->speed.z = 450;
			c->maxSpeed = c->speed;
			c->obj.pos.z = -120;
			break;
		case STRAT_STONE_WARRIOR_JUMP_FROM_PIT:
			play(e, jumpPeakAnimOf(e));
			break;
		case STRAT_JUMP_TO_POSITION: case STRAT_JUMP_TO_POSITION_AND_ATTACK:
			play(e, f->jumpPeakAnim);
			if (e->coordinator)
				spawnCoordinatorInitializeSpawning(e->coordinator, s);
			break;
		case STRAT_JUMP_THROUGH_TO_POSITION:
			play(e, f->jumpThroughJumpAnimation);
			if (e->coordinator)
				spawnCoordinatorInitializeSpawning(e->coordinator, s);
			break;
		case STRAT_SPAWN_ANIM_WITH_COORDINATOR:
			play(e, f->spawnAnimation);
			if (e->coordinator)
				spawnCoordinatorInitializeSpawning(e->coordinator, s);
			break;
		case STRAT_GROUND_POUND:
			charSetBodyEnabled(c, s, false);
			charStopAnimation(c);
			c->obj.pos.z = c->obj.pos.z + f->groundPoundInitialHeight;
			break;
		case STRAT_RUN_IN: case STRAT_RUN_IN_JUMP_KICK: case STRAT_KATANA_DOWN_STAB: case STRAT_RUN_IN_DYNAMITE:
		case STRAT_RUN_IN_CHARGE: case STRAT_RUN_IN_ATTACK: case STRAT_RUN_IN_SHOOT: case STRAT_RUN_IN_WAIT:
		case STRAT_RUN_IN_UPWARD: case STRAT_RUN_IN_BLOCK_AND_WAIT: case STRAT_APPEAR: case STRAT_MOUSER_HOP_IN:
		case STRAT_KUNAI_JUMP_THROW: case STRAT_BILLBOARD:
			charSetBodyEnabled(c, s, false);
			charStopAnimation(c);
			break;
		case STRAT_CHARGE_IMMEDIATE_FROM_SPAWN: // (straight into the fight, charging if it can: StoneWarrior.DoCharge)
			spawnChangeState(e, s, SPAWN_COMBAT);
			if (isStoneWarrior(e)) {
				charSetBodyEnabled(c, s, true);
				charSetVisible(c, true); // (Visible)
				c->shadowVisible = !e->hasShadowOff; // (ToggleShadow(HasShadow))
				e->swIsRunInCharge = true;
				changeState(e, s, 40); // (StoneWarrior.StateCharge)
			} else {
				changeState(e, s, ENEMY_IDLE);
			}
			break;
		default:
			break;
		}
		break;
	case STEP_TICK:
		switch (e->trigger) {
		case TRIG_CAMERA_VIEW:
			switch (e->strategy) {
			case STRAT_KITE_IN:
				if (c->obj.pos.z > e->desiredKiteHeight) {
					c->maxSpeed = (Vec3){ 0, 0, gSettings.gravityMaxSpeed };
					c->accel = (Vec3){ 0, 0, gSettings.gravityAcceleration };
					spawnChangeState(e, s, SPAWN_SPAWNING);
				}
				break;
			case STRAT_FALL:
			case STRAT_GROUND_POUND: {
				float x = c->obj.pos.x, y = c->obj.pos.y - (float)physicsHeightAt(s->map, c->obj.pos.x, c->obj.pos.y, NULL);
				if (screenContains(s, (int)x, (int)y)) {
					c->displacementEnabled = true;
					spawnChangeState(e, s, SPAWN_SPAWNING);
				}
				break;
			}
			case STRAT_FALL_IN_PLACE: case STRAT_FALL_IN_PLACE_BLIMP: case STRAT_KNOCKDOWN_IN_PLACE: case STRAT_JUMP:
				spawnChangeState(e, s, SPAWN_SPAWNING);
				break;
			case STRAT_RUN_IN: case STRAT_RUN_IN_JUMP_KICK: case STRAT_KATANA_DOWN_STAB: case STRAT_RUN_IN_DYNAMITE:
			case STRAT_RUN_IN_CHARGE: case STRAT_RUN_IN_ATTACK: case STRAT_RUN_IN_SHOOT: case STRAT_RUN_IN_WAIT:
			case STRAT_RUN_IN_UPWARD: case STRAT_RUN_IN_BLOCK_AND_WAIT: case STRAT_APPEAR: case STRAT_MOUSER_HOP_IN:
			case STRAT_KUNAI_JUMP_THROW: {
				float x = c->obj.pos.x, y = c->obj.pos.y - c->obj.pos.z;
				if (screenContains(s, (int)x, (int)y))
					spawnChangeState(e, s, SPAWN_SPAWNING);
				break;
			}
			default:
				if (c->obj.visibleOnScreen)
					spawnChangeState(e, s, SPAWN_SPAWNING);
				break;
			}
			break;
		case TRIG_PLAYED_ANIMATION_IN_VIEW:
			if (c->anim.paused && c->obj.visibleOnScreen)
				charSetPaused(c, false); // message 83 to itself
			if (!c->anim.paused && c->anim.finished)
				spawnChangeState(e, s, SPAWN_SPAWNING);
			if (!c->anim.paused && (e->strategy == STRAT_WAIT_AND_WALK_IN_DOWNWARDS ||
			                        e->strategy == STRAT_WAIT_AND_WALK_IN_DOWNWARDS_AND_ATTACK)) {
				c->speed = (Vec3){ 0, 1, 0 };
				c->maxSpeed = c->speed;
			}
			break;
		case TRIG_CAM_BLOCK_TRIGGER:
			spawnChangeState(e, s, SPAWN_SPAWNING);
			break;
		}
		break;
	}
}

// EnemySpawn.StateFallBlimp: dropped from a blimp, its board catching up under it, then a fall
static void stateFallBlimp(Enemy* e, Scene* s, int step, float dt)
{
	(void)s;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, F(e)->jumpFallAnim);
		if (c->vehicle.hasAnim)
			animatorResume(&c->vehicle.anim);
		c->vehicle.offset[0] = 0;
		c->vehicle.offset[1] = -100;
		break;
	case STEP_TICK: {
		float y = fminf(c->vehicle.offset[1] + dt * 300.0f, 0.0f);
		c->vehicle.offset[1] = y;
		if (y == 0)
			changeState(e, s, ENEMY_FALL);
		break;
	}
	case STEP_DESTRUCTOR:
		c->vehicle.offset[1] = 0;
		c->displacementEnabled = true;
		break;
	}
}

// EnemySpawn.SetupFromBlimp: carried by a blimp, on a hover board, till it's dropped (ForceSpawn)
void enemySetupFromBlimp(Enemy* e)
{
	Character* c = C(e);
	e->trigger = TRIG_CUSTOM;
	e->strategy = STRAT_FALL_IN_PLACE_BLIMP;
	charSetVehicleType(c, VEHICLE_HOVER_CHEAPSKATE_FOOT);
	if (c->vehicle.hasAnim)
		animatorStop(&c->vehicle.anim);
	c->displacementEnabled = false;
}

// EnemySpawn.ForceSpawn: out of waiting, spawning now
void enemyForceSpawn(Enemy* e, Scene* s)
{
	C(e)->displacementEnabled = true;
	if (e->spawnState == SPAWN_WAITING_TO_SPAWN)
		spawnChangeState(e, s, SPAWN_SPAWNING);
	if (isMouserFamily(e)) { // Mouser.ForceSpawn: off a factory's hook, on its own layer again, its shadow back
		C(e)->renderLayer = NULL; // (InstanceRenderPriority cleared)
		e->hasShadowOff = false;
		C(e)->shadowVisible = true; // (HasShadow's setter: ToggleShadow)
	}
}

static void spawnStateSpawning(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	if (step == STEP_CONSTRUCTOR && isRodney(e))
		e->selectNewWanderSpot = true; // (RoadkillRodney.SpawnStateSpawning)
	if (step == STEP_CONSTRUCTOR && e->strategy == STRAT_KITE_IN)
		play(e, "Kitedetach");
	if (step == STEP_CONSTRUCTOR && e->strategy == STRAT_BILLBOARD) {
		// Out through a billboard: the ones up and in view fall
		play(e, "Spawnbillboard");
		for (int i = 0; i < s->objectCount; i++) {
			SceneObject* o = s->objects[i];
			if (o->kind == OBJ_HAZARD && o->active && o->visibleOnScreen && hazardBillboardCanFall((Hazard*)o))
				hazardBillboardFall((Hazard*)o, s);
		}
	}
	switch (step) {
	case STEP_TICK: {
		int st = e->strategy;
		if (st != STRAT_SPAWN_ANIM_WITH_COORDINATOR &&
		    ((st != STRAT_WAIT_AND_WALK_IN_DOWNWARDS && st != STRAT_WAIT_AND_WALK_IN_DOWNWARDS_AND_ATTACK &&
		      st != STRAT_BILLBOARD && st != STRAT_KITE_IN) ||
		     c->anim.paused || c->anim.finished || isKO(e)))
			spawnChangeState(e, s, SPAWN_COMBAT);
		switch (st) {
		case STRAT_FALL: case STRAT_FALL_IN_PLACE: case STRAT_MOUSER_HOOKED:
			c->displacementEnabled = true;
			changeState(e, s, ENEMY_FALL);
			break;
		case STRAT_FALL_IN_PLACE_BLIMP:
			changeState(e, s, ENEMY_FALL_BLIMP);
			break;
		case STRAT_GROUND_POUND:
			changeState(e, s, ENEMY_GROUND_POUND);
			break;
		case STRAT_KITE_IN: // (its kite let go, it jumps in throwing: FootKunai's; others fall)
			if (c->anim.finished) {
				if (isKunai(e)) {
					if (e->kiteAttack) // (FootKunai.ShootProjectileAttack: the kite straight up from where it is)
						projectileSpawn(s, &c->obj, e->kiteAttack, c->obj.pos, (Vec3){ 0, 0, 1 });
					kunaiDoRunInJumpThrow(e, s);
				} else {
					if (e->kiteAttack)
						projectileSpawn(s, &c->obj, e->kiteAttack, charProjectileSpawnPosition(c),
						                (Vec3){ c->obj.flipped ? -1.0f : 1.0f, 0, 1 }); // (only FootKunai kites in)
					changeState(e, s, ENEMY_FALL);
				}
			}
			break;
		case STRAT_KNOCKDOWN_IN_PLACE:
			changeState(e, s, ENEMY_KNOCKDOWN_FALL_NO_HIT);
			break;
		case STRAT_JUMP:
			e->jumpDir[0] = 1.0f * (float)charHValue(c);
			e->jumpDir[1] = 0.0f * (float)charHValue(c);
			changeState(e, s, ENEMY_JUMP);
			break;
		case STRAT_JUMP_TO_POSITION: case STRAT_JUMP_TO_POSITION_AND_ATTACK: case STRAT_JUMP_THROUGH_TO_POSITION:
		case STRAT_STONE_WARRIOR_JUMP_FROM_PIT:
			changeState(e, s, ENEMY_JUMP_TO_POSITION);
			break;
		case STRAT_SPAWN_ANIM_WITH_COORDINATOR:
			if (c->anim.finished) {
				spawnChangeState(e, s, SPAWN_COMBAT);
				changeState(e, s, ENEMY_IDLE);
			}
			break;
		case STRAT_WAIT_AND_WALK_IN_DOWNWARDS: case STRAT_WAIT_AND_WALK_IN_DOWNWARDS_AND_ATTACK:
			if (c->anim.finished)
				changeState(e, s, ENEMY_WALK_IN_DOWNWARDS);
			break;
		case STRAT_BILLBOARD: // (through the billboard: walking down off it, through the playfield)
			if (c->anim.finished) {
				charSetBodyEnabled(c, s, true);
				c->collisionMask &= (uint16_t)~COL_PLAYFIELD;
				charResetSpeed(c);
				changeState(e, s, ENEMY_WALK_IN_DOWNWARDS);
			}
			break;
		case STRAT_RUN_IN: case STRAT_RUN_IN_JUMP_KICK: case STRAT_RUN_IN_DYNAMITE: case STRAT_RUN_IN_ATTACK:
		case STRAT_RUN_IN_SHOOT: case STRAT_RUN_IN_WAIT: case STRAT_RUN_IN_UPWARD: case STRAT_RUN_IN_BLOCK_AND_WAIT:
			changeState(e, s, ENEMY_RUN_IN);
			break;
		case STRAT_RUN_IN_CHARGE: // (CanCharge: FootSpear's DoRunInCharge, Mouser's)
			if (isSpear(e))
				spearDoRunInCharge(e, s);
			else if (isTriceraton(e))
				triDoRunInCharge(e, s);
			else if (isStoneWarrior(e))
				swDoRunInCharge(e, s);
			else if (isMouserFamily(e))
				mouserDoRunInCharge(e, s);
			else
				changeState(e, s, ENEMY_RUN_IN);
			break;
		case STRAT_APPEAR:
			changeState(e, s, ENEMY_APPEAR);
			break;
		case STRAT_MOUSER_HOP_IN: // (Mouser.DoHopIn)
			if (isMouserFamily(e))
				changeState(e, s, MOUSER_HOP_IN);
			else
				changeState(e, s, ENEMY_RUN_IN);
			break;
		case STRAT_KUNAI_JUMP_THROW:
			if (isKunai(e))
				kunaiDoRunInJumpThrow(e, s);
			else
				changeState(e, s, ENEMY_RUN_IN);
			break;
		case STRAT_KATANA_DOWN_STAB: {
			extern void footKatanaDoDownStab(Enemy * e, Scene * s);
			if (isKatanaKind(F(e)->kind))
				footKatanaDoDownStab(e, s);
			else
				changeState(e, s, ENEMY_RUN_IN);
			break;
		}
		default:
			break;
		}
		break;
	}
	case STEP_DESTRUCTOR:
		c->shadowVisible = !e->hasShadowOff; // ToggleShadow(HasShadow)
		break;
	}
}

static void spawnStateCombat(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	if (step == STEP_CONSTRUCTOR && isRat(e)) { // (Rat's: its spawn animation)
		enterCombat(e, s);
		changeState(e, s, 44);
		return;
	}
	if (step == STEP_CONSTRUCTOR) {
		enterCombat(e, s);
		if (!isKO(e)) {
			if (e->strategy == STRAT_WAIT)
				changeState(e, s, ENEMY_PENDING);
			else if (e->strategy == STRAT_WAIT_AND_ATTACK)
				changeState(e, s, ENEMY_ATTACK_DEFAULT);
		}
	}
}

static void spawnStateDespawning(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->localTimer = 0;
		if (e->despawnStrategy == DESPAWN_NONE) {
			enemySetActive(e, s, false);
			e->c.obj.keepFromPoolRemoval = false;
		} else {
			play(e, F(e)->jumpFallAnim);
				charSetBodyEnabled(c, s, false);
		}
		break;
	case STEP_TICK:
		c->localTimer += dt;
		if (e->despawnStrategy == DESPAWN_JUMP_AWAY) {
			float k = c->localTimer / 0.3f;
			k = k < 0 ? 0 : k > 1 ? 1 : k;
			c->obj.pos.z = c->obj.pos.z + 1.0f * k * 500.0f * dt;
			if (!c->obj.visibleOnScreen)
				enemySetActive(e, s, false);
		}
		break;
	}
}

static void runSpawnState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case SPAWN_WAIT_FOR_CAMBLOCK:  spawnStateWaitForCamBlock(e, s, step, dt); break;
	case SPAWN_START_CAMBLOCK:     spawnStateStartCamBlock(e, s, step, dt); break;
	case SPAWN_WAITING_TO_SPAWN:
		spawnStateWaitingToSpawn(e, s, step, dt);
		// FootThrower: waiting to attack, it already holds its object.
		if (step == STEP_CONSTRUCTOR && isThrower(e) && e->strategy == STRAT_WAIT_AND_ATTACK)
			spawnThrowable(e, s, projectileSpawnPosition(e));
		break;
	case SPAWN_SPAWNING:
		spawnStateSpawning(e, s, step, dt);
		// FootThrower: it comes in holding its object (walking in, it picks it up on the way).
		if (step == STEP_CONSTRUCTOR && isThrower(e) && !e->throwable && e->strategy != STRAT_WAIT_AND_WALK_IN_DOWNWARDS &&
		    e->strategy != STRAT_WAIT_AND_WALK_IN_DOWNWARDS_AND_ATTACK)
			spawnThrowable(e, s, projectileSpawnPosition(e));
		break;
	case SPAWN_COMBAT:             spawnStateCombat(e, s, step, dt); break;
	case SPAWN_DESPAWNING:         spawnStateDespawning(e, s, step, dt); break;
	}
}

// ---- Object ----

// AddMessageLinks (the messages the port handles)
static void addMessageLinks(Enemy* e, Scene* s)
{
	sceneLink(s, MSG_COMBAT_SLOT_RELEASED, &e->c.obj);
	sceneLink(s, MSG_ATTACK_RESULT, &e->c.obj);
}

// Enemy.Reset (with Character's and EnemySpawn's)
static void enemyReset(SceneObject* o, Scene* s)
{
	Enemy* e = (Enemy*)o;
	Character* c = C(e);
	if (o->pooled)
		addMessageLinks(e, s); // (ParisObject.Reset: links again each time, duplicates and all)
	if (isArbalest(e))
		arbalestPreReset(e);
	c->maxHP = c->cls->maxHP; // (Enemy.Reset's ComputeMaxHP: its own again, a boss's player and difficulty gain gone)
	// (GameObject2d.Reset's Active = StartActive, first: Character's part of the setter stops its board's dust and sparks
	// before Character.Reset lets go of them; a wave's reset of one still active (co-op's waves) leaves them stopped)
	if (!c->obj.startActive)
		charVehicleOnDeactivated(c);
	charReset(c, s);
	// (SetRank(0): no rank, its own palette)
	e->rank = 0;
	e->paletteIndex = F(e)->shaderPaletteIndex;
	e->rankOverlaySet = NULL;
	if (F(e)->kind == ENEMY_ROADKILL_RODNEY_SURVIVAL)
		e->grenadeDropTimer = 0;
	e->canBeExplodingEnemy = true; // (Character.Reset)
	if (e->hasDizzyFX)
		animatorReset(&e->dizzyFX);
	if (!c->obj.active)
		enemySetActive(e, s, false); // (Enemy's part of the Active setter)
	// Enemy.Reset
	c->collisionType = COL_ENEMY;
	c->collisionMask = COL_PLAYFIELD;
	c->collideWithCameraBottom = true;
	e->target = NULL;
	e->attackCooldownTimer = 0;
	e->hasEnteredCombat = false;
	e->slot = NULL;
	e->wantsToReleaseCurrentSlot = false;
	e->slamDeathFrameId = 0;
	e->deathFlashState = DEATH_FLASH_NOT_STARTED;
	e->isActiveInWave = true;
	e->canAttack = e->canMove = true;
	e->koInstigator = NULL;
	e->insideBumper = NULL;
	e->hasAttackCooldownOverride = e->hasAttackCooldownInitialOverride = false;
	e->htpActive = e->htpMagnetized = e->htpCanAttack = e->htpCanMove = false;
	e->htpPerformedAttack = false; // (FootDynamite.Reset)
	e->avoidCounterNoticeDelay = sceneRandomFloat(s, "Enemy.Reset", F(e)->avoidCounterNoticeDelayRange.min,
	                                              F(e)->avoidCounterNoticeDelayRange.max);
	e->avoidCounterIgnoreDelay = sceneRandomFloat(s, "Enemy.Reset", F(e)->avoidCounterIgnoreDelayRange.min,
	                                              F(e)->avoidCounterIgnoreDelayRange.max);
	if (isBoss(e)) {
		bossReset(e, s);
		return;
	}
	if (isBlimp(e)) {
		blimpReset(e, s);
		return;
	}
	// EnemySpawn.Reset
	e->despawnStrategy = DESPAWN_NONE;
	if (e->meleeAttack) {
		e->quickMeleeReach = charGetAttackReach(c, e->meleeAttack);
		e->hasQuickMeleeReach = true;
	}
	e->combatRingUpdateTimer = 0;
	e->preferGrabSlot = false;
	e->consecutiveAttackCount = 0;
	e->wantsToQuickMelee = false;
	e->shouldTryToAttackAtSeekDestination = true;
	e->isSeekingBuzzPosition = e->isSeekingBuzzPositionToAttack = false;
	e->clientGetLocalSeekPosition = true;
	e->isRunInAttack = false;
	// Its spawn coordinator (made for it, already among the scene's objects), reset and moved to it
	if (F(e)->spawnCoordinator >= 0 && !e->coordinator) {
		SceneObject* co = sceneLevelObject(s, F(e)->spawnCoordinator);
		e->coordinator = co && co->kind == OBJ_SPAWN_COORDINATOR ? (SpawnCoordinator*)co : NULL;
	} else if (F(e)->spawnCoordinatorCopyOf >= 0 && (!e->coordinator || e->coordinator->obj.index < 0)) {
		// (a pooled copy: its own, made now from the original's; again once the scene's reset has taken it out)
		SceneObject* co = sceneLevelObject(s, F(e)->spawnCoordinatorCopyOf);
		if (co && co->kind == OBJ_SPAWN_COORDINATOR)
			e->coordinator = spawnCoordinatorMakeCopy(e->coordinator, (const SpawnCoordinator*)co, s);
	}
	if (e->coordinator)
		spawnCoordinatorSetup(e->coordinator, e, s);
	enemyInitState(e, s);
	if (isThrower(e)) {
		// FootThrower.Reset: it starts with its throw
		e->throwable = NULL;
		e->defaultAttack = e->throwAttack;
		e->currentAttackReach = (Rect){ 0, 0, F(e)->throwRange, 1 };
		e->isPendingObjectDrop = false;
	} else if (isKatana(e)) {
		// FootKatana.Reset
		e->currentAttackReach = charGetAttackReach(c, e->meleeAttack);
		e->isDoingJumpStabForSpawnStrategy = false;
	} else if (isMoto(e) || isRodney(e) || isBuzzer(e) || isJetpack(e)) { // (Buzzer, FootJetpack: their own, after)
		e->currentAttackReach = (Rect){ 0, 0, 0, 0 }; // (not FootBasics: theirs is never set)
	} else {
		// FootSoldier/FootShortMelee/FootBlocking/FootAxe.Reset
		e->currentAttackReach = charGetAttackReach(c, e->defaultAttack);
		e->wantsToInterruptHurtToAttack = false;
		if (isBoomerang(e)) // FootBoomerang.Reset: its throw, as far as its range
			e->currentAttackReach = (Rect){ 0, 0, (int)F(e)->boomerangRange.max, 1 };
	}
	if (isMoto(e))
		motoReset(e, s);
	if (isBuzzer(e))
		buzzerReset(e);
	if (isJetpack(e))
		jetpackReset(e);
	if (isWhip(e))
		whipReset(e);
	if (isKunai(e))
		kunaiReset(e);
	if (isArbalest(e))
		arbalestReset(e);
	if (isMouserModel3(e))
		mm3Reset(e);
	if (isMouserFamily(e))
		jumperReset(e);
	if (isPizzaMonster(e))
		pmReset(e);
	if (isKnucklehead(e))
		knuckleheadReset(e, s);
	if (isKrangTorso(e))
		ktReset(e, s);
	if (isSpear(e))
		spearReset(e);
	if (isTriceraton(e))
		triReset(e, s);
	if (isServibot(e))
		servibotReset(e);
	if (isStoneWarrior(e) || isDynamite(e))
		swReset(e, s);
	e->shotsFired = 0; // (FootBow.Reset)
	if (isRodney(e)) {
		// EnemySpawnGroupWander.Reset, then RoadkillRodney's
		wanderReleaseToken(e);
		e->wanderHasToken = false;
		lassoReset(e);
		e->hasLassoBox = false;
		if (isRodneyTurbo(e)) // RoadkillRodneyTurbo.Reset
			e->grenadeDropTimer = sceneRandomFloat(s, "RoadkillRodneyTurbo.Reset", F(e)->grenadeDropDelay.min,
			                                       F(e)->grenadeDropDelay.max);
	}
}

void enemyInitState(Enemy* e, Scene* s)
{
	charSetState(C(e), s, ENEMY_INACTIVE);
	spawnSetState(e, s, e->trigger == TRIG_CAM_BLOCK_TRIGGER ? SPAWN_WAIT_FOR_CAMBLOCK : SPAWN_WAITING_TO_SPAWN);
}

static void enemyPreTick(SceneObject* o, Scene* s)
{
	Enemy* e = (Enemy*)o;
	charPreTick(&e->c, s);
	e->spawnChanged = false;
}

static void enemyTick(SceneObject* o, Scene* s, float dt)
{
	Enemy* e = (Enemy*)o;
	Character* c = C(e);
	if (c->ammo) // (FootArbalest.Tick: its ammo first)
		animatorTick(c->ammo, dt);
	if (isPizzaMonster(e))
		pmTickBefore(e, dt);
	if (e->isPendingObjectDrop) {
		dropThrowable(e, s);
		e->isPendingObjectDrop = false;
	}
	if (e->throwable)
		e->throwable->c.visible = c->visible;
	if (e->wantsToReleaseCurrentSlot) {
		if (e->slot && ringHasToken(e->slot->ring, e))
			ringReleaseToken(e->slot->ring, e, true);
		enemyReleaseCurrentSlot(e, s);
		e->wantsToReleaseCurrentSlot = false;
	}
	charTick(c, s, dt);
	if (e->hasDizzyFX)
		animatorTick(&e->dizzyFX, dt);
	tickEnemyDeathFlash(e);
	// Enemy.Tick (survival's strong winds: an enemy fully on screen keeps to the camera from then on)
	if (gSurvival && gSurvival->info->activeModifier == MODIFIER_STRONG_WINDS && c->collideWithBoundaryX &&
	    isFullyOnScreen(e, s) && c->cls->canCollideWithCamera)
		c->collisionMask |= COL_CAMERA;
	if ((!isBoss(e) || isLeatherhead(e) || isStatue(e) || (c->state != 24 && c->state != 25)) && // (CanProcessAttackCooldown: not in a henchman's charge)
	    (!isTriceraton(e) || triCanProcessAttackCooldown(e)) && // (Triceraton: nor in its charges)
	    (!isStoneWarrior(e) || c->state != 40)) // (StoneWarrior: nor in its charge)
		e->attackCooldownTimer -= dt;
	if (c->bodyEnabled && (c->collisionMask & COL_CAMERA) && !c->obj.visibleOnScreen && !isInStateKO(c)) {
		Rect z = sceneScreenZone(s);
		if (c->obj.pos.x > (float)(z.x + z.w) || c->obj.pos.x < (float)z.x) {
			// "Force Despawn": Kill
			if (!isInStateKO(c))
				changeState(e, s, KO_STATE);
		}
	}
	if (isBoss(e)) {
		bossTick(e, s, dt);
		return;
	}
	if (isBlimp(e))
		return;
	// EnemySpawn.Tick: the spawn FSM
	runSpawnState(e, s, e->spawnState, STEP_TICK, dt);
	if (isRodney(e) && e->lasso.set) // (RoadkillRodney.Tick: its lasso, drawing only)
		animatorTick(&e->lasso, dt);
	if (isMoto(e))
		motoTick(e, s);
	if (isBuzzer(e) && F(e)->kind == ENEMY_BUZZER_LASER)
		buzzerLaserTick(e, s, dt);
	if (isJetpack(e))
		jetpackTick(e, dt);
	if (isMouserFamily(e))
		jumperTick(e, s);
	if (isPizzaMonster(e))
		pmTick(e, s);
	if (isMouserModel3(e))
		mm3Tick(e, dt);
	if (isTriceraton(e))
		triTick(e, s, dt);
	if (isStoneWarrior(e)) // (StoneWarrior.Tick's end)
		teleporterTick(e, dt);
	if (isServibot(e))
		servibotTick(e, s, dt);
	if (isKrangTorso(e))
		ktTick(e, s, dt);
}

static void enemyPostTick(SceneObject* o, Scene* s, float dt)
{
	Enemy* e = (Enemy*)o;
	charPostTick(&e->c, s, dt);
	if (isBuzzer(e))
		buzzerClampPosition(e); // (Actor2d.PostTick sets Position from the body)
	if (!isPlainEnemy(e))
		runSpawnState(e, s, e->spawnState, STEP_POSTTICK, dt);
	if (e->throwable)
		e->throwable->c.obj.pos = projectileSpawnPosition(e);
	if (isMouserModel3(e))
		mm3PostTick(e, s);
	if (isBoss(e) && isSlash(e))
		slashPostTick(e, s);
	if (isStatue(e)) {
		extern void statueAfterPostTick(Enemy* e);
		statueAfterPostTick(e);
	}
}

static void enemyVisibility(SceneObject* o, Scene* s)
{
	Enemy* e = (Enemy*)o;
	Character* c = &e->c;
	charUpdateVisibility(c, s);
	// NonPlayerCharacter.OnMovedOutsideScene: fallen into a pit, it's killed (EnemySpawn.CanDieInPits: a kite-in
	// one only once in combat)
	bool canDieInPits = !isWingnut(e) && (isPlainEnemy(e) || e->strategy != STRAT_KITE_IN || e->spawnState == SPAWN_COMBAT);
	if (o->active && o->pos.z <= -128 && canDieInPits && !s->justSpawning) {
		if (c->isThrownByOpponent || isInStateKnockdown(c)) // (message 38: the stage's challenges)
			challengesEnemyInPit(s);
		if (!isInStateKO(c))
			changeState(e, s, KO_STATE);
	}
}

static void enemyMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	(void)sender;
	Enemy* e = (Enemy*)o;
	switch (message) {
	case MSG_COMBAT_SLOT_RELEASED:
		if (!isPlainEnemy(e) && canAcquireCombatRingSlot(e) && e->target == (const Player*)param)
			e->combatRingUpdateTimer = 0;
		break;
	case MSG_ATTACK_RESULT:
		if (e->boss && isBaxter(e))
			baxterOnAttackResult(e, s, (const AttackResult*)param);
		break;
	case MSG_WAVE_START:
		if (!isPlainEnemy(e) && e->spawnState == SPAWN_WAIT_FOR_CAMBLOCK && e->trigger == TRIG_CAM_BLOCK_TRIGGER) {
			char name[48];
			snprintf(name, sizeof(name), "%sStart", animName(e));
			if (has(e, name)) {
				play(e, name);
				spawnChangeState(e, s, SPAWN_START_CAMBLOCK);
			} else {
				spawnChangeState(e, s, SPAWN_WAITING_TO_SPAWN);
			}
		}
		if (e->coordinator)
			spawnCoordinatorStartSpawning(e->coordinator, s);
		break;
	}
}

// EnemySpawn.PostReset: one with a spawn coordinator waits inactive for it.
static void enemyPostReset(SceneObject* o, Scene* s)
{
	Enemy* e = (Enemy*)o;
	if (e->coordinator) {
		enemySetActive(e, s, false);
		o->keepFromPoolRemoval = true;
	}
}

// NonPlayerCharacter.LoseFocus: one down is put away, the rest start over
static void enemyLoseFocus(SceneObject* o, Scene* s)
{
	Enemy* e = (Enemy*)o;
	if (!o->active)
		return;
	if (charIsDead(&e->c))
		enemySetActive(e, s, false);
	else
		enemyReset(o, s);
}

// EnemySpawn.RegainFocus: it starts over (bosses aren't EnemySpawns)
static void enemyRegainFocus(SceneObject* o, Scene* s)
{
	if (!((Enemy*)o)->boss)
		enemyReset(o, s);
}

static void enemyAddMessageLinks(SceneObject* o, Scene* s) { addMessageLinks((Enemy*)o, s); }

static const ObjectVT enemyObjVT = {
	.addMessageLinks = enemyAddMessageLinks,
	.loseFocus = enemyLoseFocus,
	.regainFocus = enemyRegainFocus,
	.reset = enemyReset,
	.postReset = enemyPostReset,
	.preTick = enemyPreTick,
	.tick = enemyTick,
	.postTick = enemyPostTick,
	.updateVisibility = enemyVisibility,
	.message = enemyMessage,
};


static const AnimSet* gDizzySet;

void enemySetDizzySet(const AnimSet* set) { gDizzySet = set; }

void enemyInit(Enemy* e, const LvlEnemy* data, const LvlObject* obj, const AnimSet* set, const AnimSet* equipSet,
               const LvlEquipPair* equipPairs, const AttackList* attacks, Scene* s)
{
	memset(e, 0, sizeof(*e));
	if (gDizzySet) {
		animatorInit(&e->dizzyFX, gDizzySet);
		e->dizzyFX.audible = NULL; // (never told its audibility: always audible)
		e->hasDizzyFX = true;
	}
	e->data = data;
	charClassFromLevel(&e->cls, &data->cls);
	// (their own GravityAcceleration/GravityMaxSpeed overrides: survival's low gravity passes them by)
	e->cls.ownGravity = isBaxter(e) || isJetpack(e) || isKrangTorso(e) || isWingnut(e);
	Character* c = C(e);
	c->className = obj->type; // (GetType().Name: the challenges' enemy groups)
	c->obj.vt = &enemyObjVT;
	c->obj.kind = OBJ_ENEMY;
	c->obj.name = obj->name;
	c->obj.startActive = obj->startActive;
	c->obj.initialPos = c->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	charInit(c, &enemyVT, &e->cls, set, s);
	if (data->e.initialAnim[0]) // (the animation the level saved it on)
		animatorSetAnim(&c->anim, animFind(set, data->e.initialAnim));
	if (equipSet)
		charInitEquipment(c, equipSet, equipPairs + data->e.firstEquipPair, data->e.equipPairCount);
	if (isArbalest(e))
		arbalestInit(e, equipSet);
	if (isMouserModel3(e))
		mm3Init(e, set);
	c->canStepHop = true; // EnemySpawn.CanStepHop
	c->faceRightOnStart = data->e.faceRightOnStart;
	c->collideWithCameraBottom = true;
	const AttackStats** slots[7] = { &e->defaultAttack, &e->attack2, &e->attackFinisher, &e->jumpKickAttack,
	                                 &e->groundPoundAttack, &e->counterPunchAttack, &e->meleeAttack };
	for (int i = 0; i < 7; i++)
		*slots[i] = attackAt(attacks, data->attacks[i]);
	c->thrownAttack = attackAt(attacks, data->thrownAttack);
	c->slammedAttack = attackAt(attacks, data->slammedAttack);
	c->suplexedAttack = attackAt(attacks, data->suplexedAttack);
	e->alwaysFaceTargetDistSqr = data->e.alwaysFaceTargetDist * data->e.alwaysFaceTargetDist;
	e->spawnState = SPAWN_WAIT_FOR_CAMBLOCK;
	e->strategy = data->e.strategy;
	e->trigger = data->e.trigger;
	if (data->e.kind == ENEMY_FOOT_BLIMP)
		blimpInit(e);
	if (e->strategy == STRAT_KITE_IN)
		e->kiteAttack = attackFind(attacks, "KiteProjectile");
	e->throwAttack = attackAt(attacks, data->e.throwAttack);
	e->specialAttack = attackAt(attacks, data->e.specialAttack);
	e->specialAttack2 = attackAt(attacks, data->e.specialAttack2);
	e->specialAttack3 = attackAt(attacks, data->e.specialAttack3);
	e->specialAttack4 = attackAt(attacks, data->e.specialAttack4);
	e->swThrowAttack = attackAt(attacks, data->attacks[0]); // (StoneWarriorGrenadier's grenade, FootDynamite's dynamite)
	e->sbShootAttack = attackAt(attacks, data->attacks[0]); // (Servibot.Init: ServibotShoot)
	if (data->e.kind == ENEMY_PIZZA_MONSTER) { // (its ground animator: its own set, its messages its own)
		animatorInit(&e->pmGround, set);
		e->pmGround.onEvent = c->anim.onEvent;
		e->pmGround.eventCtx = c->anim.eventCtx;
		e->pmGround.audible = NULL; // (never told its audibility: always audible)
	}
	// (its LassoObject, from its own set: RoadkillRodney.Init's, the Turbo's too)
	if (data->e.kind == ENEMY_ROADKILL_RODNEY || data->e.kind == ENEMY_ROADKILL_RODNEY_TURBO)
		animatorInit(&e->lasso, set);
	if (data->e.kind == ENEMY_FOOT_MOTORCYCLE && enemyWarningSet()) // (its WarningIcon)
		animatorInit(&e->warning, enemyWarningSet());
	if (data->e.kind == ENEMY_FOOT_KATANA) {
		e->jumpStabAttack = attackFind(attacks, "FootKatanaJumpStab");
		e->jumpStabAttackStrategy = attackFind(attacks, "FootKatanaJumpStabStrategy");
	} else if (data->e.kind == ENEMY_FOOT_LIEUTENANT) { // (FootLieutenant.Init)
		e->jumpStabAttack = attackFind(attacks, "FootLieutenantJumpStab");
		e->jumpStabAttackStrategy = attackFind(attacks, "FootLieutenantJumpStabStrategy");
	} else if (data->e.kind == ENEMY_FOOT_BATON) { // (FootBaton.Init)
		e->jumpStabAttack = attackFind(attacks, "FootBatonJumpStab");
		e->jumpStabAttackStrategy = attackFind(attacks, "FootBatonJumpStabStrategy");
	}
	if (data->e.kind == ENEMY_KNUCKLEHEAD)
		knuckleheadInit(e);
	if (data->e.kind == ENEMY_KRANG_TORSO)
		ktInit(e);
	e->jumpToPositionAngleHorizontal = data->e.jumpToPositionAngleHorizontal;
	e->jumpToPositionAngleVertical = data->e.jumpToPositionAngleVertical;
	// A pooled enemy joins the scene when it's spawned (and links its messages each time it's reset).
	if (obj->flags & LVL_OBJ_POOLED) {
		c->obj.pooled = c->obj.disposed = true;
		c->obj.active = false;
	} else {
		addMessageLinks(e, s);
		sceneAdd(s, &c->obj);
	}
}

const char* enemyStateName(int state)
{
	static const char* names[] = {
		"Idle", "KnockdownFall", "GetUp", "Land", "Fall", "Thrown", "Slammed", "CustomSlammed", "Tossed", "Suplexed",
		"GrabReaction", "Hurt", "WallSplat", "Slip", "Jump", "KO", "SuckInPortal", "GrabReactionPushAway", "Inactive",
		"RunIn", "WalkInDownwards", "JumpKick", "GroundPound", "Pending", "Roaming", "Seeking", "Scatter", "Grab",
		"GrabRemote", "KnockdownFallNoHit", "AttackDefault", "Attack2", "AttackFinisher", "CounterAttack",
		"QuickMeleeAttack", "Blocking", "Retreating", "JumpToPosition", "Appear", "FallBlimp", "MoveToJump", "JumpStab",
		"JumpStabLanding",
	};
	return state >= 0 && state < (int)(sizeof(names) / sizeof(names[0])) ? names[state] : "?";
}

// EnemySpawn.TryStartGrabTarget
bool enemyTryStartGrabTarget(Enemy* e, Scene* s)
{
	if (isRat(e)) // (Rat: never)
		return false;
	if (isReadyToAttack(e) && isFullyOnScreen(e, s) && e->slot && e->target && charCanCurrentlyBeGrabbed(&e->target->c) &&
	    !e->htpActive && e->slot->type == SLOT_GRAB && charIsGrabVictimInRange(&e->c, &e->target->c) &&
	    requestSlotToken(e, true)) {
		e->c.grabTarget = &e->target->c;
		return true;
	}
	return false;
}

// EnemySpawn's KatanaDownStab entrance: FootKatana.DoKatanaDownStab.
void footKatanaDoDownStab(Enemy* e, Scene* s)
{
	e->isDoingJumpStabForSpawnStrategy = true;
	charSetBodyEnabled(&e->c, s, true);
	charChangeState(&e->c, s, ENEMY_KATANA_JUMP_STAB);
}

// ---- Teleporter (StoneWarrior's and Triceraton's: survival only, rank 2 and up) ----

// Teleporter.SetTimer
static void teleporterSetTimer(Enemy* e, float t)
{
	e->teleTimer = t;
	e->teleHasTimer = true;
}

// Teleporter.Tick: its timer counting down once set
static void teleporterTick(Enemy* e, float dt)
{
	if (e->teleHasTimer)
		e->teleTimer -= dt;
}

// Teleporter.SetMinimumTimer (OnHurtEnd's: at least half a second more, not KO'd)
static void teleporterOnHurtEnd(Enemy* e)
{
	if (!isKO(e) && e->teleHasTimer && e->teleTimer < 0.5f)
		e->teleTimer = 0.5f;
}

// CheckSurvivalBehaviors: ranked 2 or up, its timer out, it teleports (outState: its TeleportOut)
static void teleporterCheck(Enemy* e, Scene* s, uint8_t outState)
{
	if (!C(e)->stateChanged && e->rank >= 2 && e->teleHasTimer && e->teleTimer <= 0)
		changeState(e, s, outState);
}

// Teleporter.StateTeleportOut: its out animation (reversed: Triceraton's spawn), then hidden, its shadow off
static void teleporterStateOut(Enemy* e, int step, const char* anim, bool reversed)
{
	Character* c = C(e);
	if (step == STEP_CONSTRUCTOR) {
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		play(e, anim);
		if (reversed)
			animatorPlayReversed(&c->anim);
		e->teleOutDone = false;
	} else if (step == STEP_TICK && c->anim.finished) {
		charStopAnimation(c);
		c->shadowVisible = false; // ToggleShadow(false)
		e->teleOutDone = true;
	}
}

// Teleporter.StateTeleportWait: TeleportInDelay (1 s, every class's), out of harm's way and harmless
static void teleporterStateWait(Enemy* e, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeHurt = false;
		c->canDoDamage = false;
		e->teleWaitTimer = 1.0f;
		e->teleWaitDone = false;
		break;
	case STEP_TICK:
		e->teleWaitTimer -= dt;
		if (e->teleWaitTimer <= 0)
			e->teleWaitDone = true;
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		c->canDoDamage = true;
		break;
	}
}

// Teleporter.StateTeleportIn: back at the free attack slot closest to its player on the player's floor (a wait slot if
// a player has none), out of the walls; its shadow back, its in animation (the out one replayed forward if the same)
static void teleporterStateIn(Enemy* e, Scene* s, int step, const char* inAnim, const char* outAnim)
{
	Character* c = C(e);
	if (step != STEP_CONSTRUCTOR)
		return;
	float best = FLT_MAX;
	bool found = false;
	Vec3 at = { 0, 0, 0 };
	for (int i = 0; i < s->playerCount; i++) {
		Player* pl = s->players[i];
		CombatRing* r = playerCombatRing(pl);
		for (int pass = 0; pass < 2; pass++) {
			if (pass == 1 && found) // (an attack slot found: no wait slot looked at)
				break;
			for (int k = 0; k < (int)(sizeof(r->slots) / sizeof(r->slots[0])); k++) {
				CombatRingSlot* sl = &r->slots[k];
				if (sl->type != (pass == 0 ? SLOT_ATTACK : SLOT_WAIT) || slotIsBlockedFor(sl, s, e))
					continue;
				Vec3 p = slotPosition(sl, s, e);
				Vec3 q = pl->c.obj.pos;
				float d = (p.x - q.x) * (p.x - q.x) + (p.y - q.y) * (p.y - q.y) + (p.z - q.z) * (p.z - q.z);
				uint16_t flags;
				bool empty;
				int16_t h = physicsFindFloor(s->map, c->box, p.x, p.y, &flags, &empty);
				if (d < best && (float)h == pl->c.floorHeight) {
					best = d;
					at = p;
					found = true;
				}
			}
		}
	}
	if (found) {
		charSetPosition(c, at);
		charRepositionOutsideWalls(c, s);
	}
	c->shadowVisible = !e->hasShadowOff; // ToggleShadow(HasShadow)
	if (!strcmp(inAnim, outAnim)) {
		animatorReplay(&c->anim); // (Replay(resetReversed: true))
		c->anim.reversed = false;
	} else {
		play(e, inAnim);
	}
}

// Enemy.IsPositionInCone: within `distance` of it (Position2D), and within half `angle` (degrees) of the direction
static bool positionInCone(const Enemy* e, float px, float py, float dirX, float dirY, float distance, float angle)
{
	float vx = px - pos(e).x, vy = py - pos(e).y;
	if (!(vx * vx + vy * vy < distance * distance))
		return false;
	if (vx == 0 && vy == 0) // (NormalizedOrZero: zero, never in it)
		return false;
	float inv = 1.0f / (float)sqrt((double)(vx * vx + vy * vy)); // (Vector2.Normalize)
	vx *= inv;
	vy *= inv;
	return acos((double)(vx * dirX + vy * dirY)) < (double)(3.14159265f / 180.0f * (angle / 2.0f)); // (DegreeToRadian)
}

// Enemy.GetPlayerInCone: of PlayerManager's players in the scene (but `exclude`) in the cone ahead of it or behind, one
// at random; NULL if none (one player alone, grabbed: never a draw)
static Player* playerInCone(const Enemy* e, Scene* s, float distance, float angle, const Player* exclude)
{
	Player* list[SCENE_MAX_PLAYERS];
	int n = 0;
	for (int i = 0; i < sceneSessionPlayers(s); i++) {
		Player* p = scenePlayerById(s, sceneSessionId(s, i));
		if (p && p != exclude && (positionInCone(e, p->c.obj.pos.x, p->c.obj.pos.y, -1, 0, distance, angle) ||
		                          positionInCone(e, p->c.obj.pos.x, p->c.obj.pos.y, 1, 0, distance, angle)))
			list[n++] = p;
	}
	return n > 0 ? list[sceneRandomInt(s, "Enemy.GetPlayerInCone", 0, n - 1)] : NULL;
}

// A grab's end (MouserModel3's, RatKing's, Slash's StateGrabEnd): the player to throw the grabbed one at, in the cone;
// it turns toward that player, or the middle of the screen, the grabbed one with it
static Player* grabEndTurnToThrow(Enemy* e, Scene* s, Player* grabbed, float range, float angle)
{
	Character* c = C(e);
	Player* to = playerInCone(e, s, range, angle, grabbed);
	float vx = to ? to->c.obj.pos.x - pos(e).x : s->camera->x + CAMERA_FRAME_W / 2.0f - pos(e).x; // (CenterPos - Position2D)
	if ((c->obj.flipped || !(vx > 0)) && (!c->obj.flipped || !(vx < 0))) {
		charSetFlipped(c, !c->obj.flipped);
		if (grabbed)
			charSetFlipped(&grabbed->c, !grabbed->c.obj.flipped);
	}
	return to;
}

// Their ThrowPlayer: ahead, or at the player to throw to if it's still in the cone ahead (the way normalized)
static void throwDirection(const Enemy* e, const Player* to, float range, float angle, float* dx, float* dy)
{
	float fx = e->c.obj.flipped ? -1.0f : 1.0f;
	*dx = fx;
	*dy = 0;
	if (to && positionInCone(e, to->c.obj.pos.x, to->c.obj.pos.y, fx, 0, range, angle)) {
		float vx = to->c.obj.pos.x - pos(e).x, vy = to->c.obj.pos.y - pos(e).y;
		if (vx != 0 || vy != 0) {
			float inv = 1.0f / (float)sqrt((double)(vx * vx + vy * vy));
			vx *= inv;
			vy *= inv;
		}
		*dx = vx;
		*dy = vy;
	}
}

#include "boss.inl"
#include "rodney.inl"
#include "moto.inl"
#include "buzzer.inl"
#include "tenderizer.inl"
#include "jetpack.inl"
#include "whip.inl"
#include "kunai.inl"
#include "jumper.inl"
#include "pizzamonster.inl"
#include "bow.inl"
#include "duo.inl"
#include "ratking.inl"
#include "knucklehead.inl"
#include "blimp.inl"
#include "wingnut.inl"
#include "leatherhead.inl"

bool enemyFaceInstigatorOnHit(const Enemy* e)
{
	return !isWingnut(e) && !shieldActive(e->shield) && !(isTraag(e) && traagHasShield(e)); // (GeneralTraag: nor with his)
} // (TriceratonEnforcer, Zorax: not with the shield up)

static bool isPlainEnemy(const Enemy* e) { return isBoss(e) || isBlimp(e); }
bool enemyHasSpawnFSM(const Enemy* e) { return !isPlainEnemy(e); }
#include "tempestra.inl"
#include "spear.inl"
#include "arbalest.inl"
#include "guandao.inl"
#include "elite.inl"
#include "mousermodel3.inl"
#include "metalhead.inl"
#include "triceraton.inl"
#include "zorax.inl"
#include "baxter.inl"
#include "stonewarrior.inl"
#include "traag.inl"
#include "chromedome.inl"
#include "slash.inl"
#include "krang.inl"
#include "shredder.inl"
#include "statue.inl"
#include "supershredder.inl"

void statueAnimationEvent(Enemy* e, const char* event) { statueOnAnimationEvent(e, event); }
void superShredderAnimationEvent(Enemy* e, Scene* s, const char* event) { superShredderOnAnimationEvent(e, s, event); }
void superShredderPlayLayers(Enemy* e, const char* name, bool keepFrame, float speed) { superShredderOnPlayAnimation(e, name, keepFrame, speed); }
bool superShredderBlocks(const Enemy* e, const DamageInfo* d) { return isSuperShredder(e) && superShredderBlocksAttack(e, d); }
void statueAfterPostTick(Enemy* e) { statuePostTick(e); }
void statuePlayLayers(Enemy* e, const char* name, bool keepFrame, float speed) { statueOnPlayAnimation(e, name, keepFrame, speed); }
bool statueHitsEveryoneNow(const Enemy* e) { return statueHitsEveryone(e); }

// Message 4 (JoinLeaveGame: PlayerManager.RemovePlayer, a player out of the game): Enemy.OnMessage lets it go as its
// target and the one that KO'd it; the Rat King and Slash forget it as the one to throw at, and the Rat King's rats of
// its own pool go with it (GameObjectPoolManager.RemoveOwnedPool: each one unspawned)
void enemyOnPlayerLeft(Enemy* e, Scene* s, Player* p)
{
	if (e->target == p)
		setTarget(e, s, NULL);
	if (e->koInstigator == p)
		e->koInstigator = NULL;
	if (isRatKing(e)) {
		int pool = ratKingOwnedPool(e, s, p->playerId);
		for (int i = 0; pool >= 0 && i < s->pools[pool].count; i++)
			if (s->pools[pool].objects[i]->active)
				sceneSetActive(s, s->pools[pool].objects[i], false);
		if (B(e)->playerToThrowTo == p)
			B(e)->playerToThrowTo = NULL;
	}
	if (isSlash(e) && SL(e)->playerToThrowTo == p)
		SL(e)->playerToThrowTo = NULL;
}

// KrangTorso.Hurt: its owner hurt for it (character.c)
void enemyOnOwnerHurt(Character* c) { ktOwnerHurt((Enemy*)c); }
#include "servibot.inl"
#include "ballchain.inl"

// Character.EquipmentRenderInFront (false: Knucklehead's, Baxter's; Chrome Dome's by his state)
bool enemyEquipmentBehind(const Enemy* e)
{
	if (isKnucklehead(e) || (e->boss && isBaxter(e)))
		return true;
	return e->boss && isChromeDome(e) && cdEquipmentBehind(e);
}

static float enemyMoveFactor(const Enemy* e)
{
	if (!gSurvival)
		return 1.0f;
	float faster = gSurvival->info->modifierFasterEnemies ? F(e)->customModeFasterEnemiesSpeedFactor : 1.0f;
	return faster * (e->rank <= 1 ? 1.0f : e->rank == 2 ? F(e)->rank2SpeedFactor : F(e)->rank3SpeedFactor);
}

static float enemyCooldownFactor(const Enemy* e)
{
	return e->rank <= 1 ? 1.0f : e->rank == 2 ? F(e)->rank2CooldownFactor : F(e)->rank3CooldownFactor;
}
