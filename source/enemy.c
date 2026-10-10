#include "enemy.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "camblock.h"
#include "cutscene.h"
#include "fx.h"
#include "player.h"
#include "projectile.h"
#include "settings.h"

// Enemy death flash (EnemyDeathFlashState); only its progress matters to gameplay.
enum { DEATH_FLASH_NOT_STARTED, DEATH_FLASH_FLASH, DEATH_FLASH_DIM_START, DEATH_FLASH_DIM_LOOP, DEATH_FLASH_DIM_STOPPING,
       DEATH_FLASH_FINISHED };
enum { DESPAWN_NONE, DESPAWN_JUMP_AWAY };

#define KO_STATE           ENEMY_KO
#define KNOCKDOWN_KO_STATE ENEMY_KNOCKDOWN_FALL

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
	return c->state == KO_STATE || c->state == ENEMY_SUCK_IN_PORTAL;
}
static bool isInStateKnockdown(const Character* c) { return c->state == ENEMY_KNOCKDOWN_FALL || c->state == ENEMY_WALL_SPLAT; }
static bool isInStateHurt(const Character* c) { return c->state == ENEMY_HURT; }
static bool isOnGround(const Enemy* e) { return charIsOnGround(&e->c); }
static bool onGround(const Enemy* e) { return charOnGround(&e->c); }
static bool isBlocker(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_BLOCKING; }
static bool shouldFaceSeekMovement(const Enemy* e) { return !isBlocker(e) && e->data->e.kind != ENEMY_FOOT_KATANA; }

static bool isReadyToAttack(const Enemy* e)
{
	if (!(e->attackCooldownTimer <= 0 && e->canAttack))
		return false;
	if (isBlocker(e) || e->data->e.kind == ENEMY_FOOT_KATANA) {
		// FootBlocking, FootKatana: not while its target faces it, unless that one stands on the ground doing nothing.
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

float enemyCurrentAttackReachX(const Enemy* e)
{
	return (float)(e->currentAttackReach.w + e->currentAttackReach.x) + F(e)->attackReachExtensionX;
}

bool enemyIgnorePathFindingHeight(const Enemy* e)
{
	(void)e;
	return false; // (hover-board Foot only)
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

static const char* getIdleAnim(const Character* c)
{
	const Enemy* e = (const Enemy*)c;
	if (e->boss)
		return c->cls->idleAnim;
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
	return e->c.cls->runAnim;
}

static const char* getWalkAnim(const Enemy* e)
{
	if (F(e)->kind == ENEMY_FOOT_THROWER && e->throwable)
		return F(e)->walkHoldAnim;
	return F(e)->walkAnim;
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

static bool requestSlotToken(Enemy* e, bool priority)
{
	if (!e->slot)
		return false;
	return ringRequestToken(e->slot->ring, e, priority); // (ranks only change this in survival)
}

static bool needsTokenToAttack(const Enemy* e) { return !inState(e, ENEMY_COUNTER_ATTACK) && !e->isRunInAttack; }

static bool tryStartAttack(Enemy* e, bool priority)
{
	if (isReadyToAttack(e) && e->target && e->slot && e->slot->type == SLOT_ATTACK) {
		if (needsTokenToAttack(e))
			return requestSlotToken(e, priority);
		return true;
	}
	return false;
}

static bool canAcquireCombatRingSlot(const Enemy* e)
{
	(void)e;
	return true;
}

static bool checkCombatRingSlot(Enemy* e, Scene* s, float dt)
{
	if (!canAcquireCombatRingSlot(e) || !e->target)
		return true;
	e->combatRingUpdateTimer -= dt;
	if (e->combatRingUpdateTimer <= 0) {
		e->combatRingUpdateTimer = 1;
		int types = SLOT_ATTACK | SLOT_WAIT | SLOT_CROWD;
		if (e->preferGrabSlot)
			types |= SLOT_GRAB;
		if (!ringTryAcquireBestSlot(ring(e->target), s, e, types))
			return false; // (no fallback slot types for these enemies)
	}
	return true;
}

static Vec3 slotPos(const Enemy* e, const Scene* s) { return slotPosition(e->slot, s, e); }

static void applyInitialAttackCooldown(Enemy* e, const Scene* s)
{
	e->attackCooldownTimer = F(e)->attackCooldownInitial[s->difficulty] * 1.0f;
}

static void applyNormalAttackCooldown(Enemy* e, const Scene* s)
{
	e->attackCooldownTimer = F(e)->attackCooldown[s->difficulty] * 1.0f;
}

static void enterCombat(Enemy* e, const Scene* s)
{
	if (!e->hasEnteredCombat)
		applyInitialAttackCooldown(e, s);
	e->hasEnteredCombat = true;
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

static void startRunning(Enemy* e) { play(e, getRunAnim(e)); }

static void runInDirection(Enemy* e, float dx, float dy, float speedMax, float accel)
{
	if (!e->canMove)
		return;
	moveInDirection(e, dx, dy, speedMax, accel, true);
	if (strcmp(animName(e), getRunAnim(e)) != 0)
		startRunning(e);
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
static void handleSeekMovement(Enemy* e, Scene* s, float* outX, float* outY)
{
	(void)s;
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
	walkInDirection(e, vx, vy, e->c.cls->walkSpeed * 1.0f, e->c.cls->walkAcceleration * 1.0f,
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

static void startIdleMovement(Enemy* e) { charStartIdleMovement(&e->c); }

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
	if (isBoss(e))
		return;
	if (!isContinuingAttack && e->target)
		ringReleaseToken(ring(e->target), e, true);
	e->isRunInAttack = false;
}

static void enemyStopAttack(Character* c, Scene* s, bool isContinuingAttack)
{
	enemyStopAttackAt(c, s, isContinuingAttack, "Enemy.StopAttack");
}

static void selectDefaultAttackState(Enemy* e, Scene* s) { changeState(e, s, ENEMY_ATTACK_DEFAULT); }

static bool isNextStateAnAttackState(const Enemy* e)
{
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
	                (Vec3){ 0, 0, g ? c->cls->gravityAcceleration : 0 }, v,
	                (Vec3){ v.x, v.y, g ? c->cls->gravityMaxSpeed : 0 });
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
		startIdleMovement(e);
		play(e, getIdleAnim(&e->c)); // StartHandleRunToIdle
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
		if (has(e, F(e)->landAnim))
			play(e, F(e)->landAnim);
		break;
	case STEP_TICK:
		if (!has(e, F(e)->landAnim) || c->anim.finished)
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
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, 0 };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		play(e, F(e)->hitstunAnim);
		charStartNormalHit(c, s, false);
		charFaceObject(c, attackResultInstigator(&c->currentHit)); // FaceInstigatorOnHit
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
			charStartPreDeath(c);
		c->hasFinishedLargeBounce = false;
		c->hasSpawnedLandingDust = false;
		c->isWaitingForCollisionUpdate = true;
		charEnableFallOffBottomIfKO(c);
		c->localTimer = 5;
		// EnemySpawn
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
						changeState(e, s, ENEMY_GET_UP); // OnKnockdownFallEnd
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
		if (charIsDead(c) && !isBoss(e))
			e->isActiveInWave = false; // DeactivateInWaveWhenDead (not bosses)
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
		c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ 0, 0, c->cls->jumpGravityAcceleration };
		play(e, has(e, f->jumpAnticAnim) ? f->jumpAnticAnim : f->jumpUpAnim);
		c->isWaitingForCollisionUpdate = true;
		break;
	case STEP_TICK:
		if (c->speed.z < gSettings.jumpPeakRequiredSpeed && animIs(e, f->jumpUpAnim)) {
			if (has(e, f->jumpPeakAnim))
				play(e, f->jumpPeakAnim);
			else if (has(e, f->jumpFallAnim))
				play(e, f->jumpFallAnim);
		} else if (c->anim.finished) {
			if (animIs(e, f->jumpAnticAnim))
				play(e, f->jumpUpAnim);
			else if (animIs(e, f->jumpPeakAnim))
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
		e->isActiveInWave = false;
		// (StartDeath's effect and DropPickup aren't ported yet.)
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
	if (!e->target)
		return false;
	// (FootBlocking, FootKatana: only a target on the ground)
	return !(isBlocker(e) || e->data->e.kind == ENEMY_FOOT_KATANA) || charIsOnGround(&e->target->c);
}

// EnemySpawn.ShouldFinishBlock (with FootBlocking's forced block)
static bool shouldFinishBlock(const Enemy* e)
{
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
		c->canBeHurt = (c->collisionMask & COL_PLAYFIELD) && e->strategy != STRAT_WAIT_AND_WALK_IN_DOWNWARDS &&
		               e->strategy != STRAT_WAIT_AND_WALK_IN_DOWNWARDS_AND_ATTACK;
		c->affectedByPassiveSpeed = true;
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		c->affectedByPassiveSpeed = true;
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
		startRunning(e);
		c->shadowVisible = true; // ToggleShadow(HasShadow)
		Rect z = sceneScreenZone(s);
		if (e->strategy == STRAT_RUN_IN_UPWARD) {
			const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
			c->obj.pos.y = (float)(z.y + z.h + fr->rectH);
		} else {
			repositionForRunIn(e, s);
		}
		if (e->strategy == STRAT_RUN_IN_ATTACK || e->strategy == STRAT_RUN_IN_SHOOT) {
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
		// UpdateRunning (vehicles only)
		if (!e->hasSeekDestination)
			break;
		if (!hasReachedSeekDestination(e)) {
			float dx = e->seekDestination[0] - pos(e).x, dy = e->seekDestination[1] - pos(e).y;
			normalize(&dx, &dy);
			runInDirection(e, dx, dy, (f->runInUseWalkSpeed ? c->cls->walkSpeed : c->cls->runSpeed) * 1.0f,
			               (f->runInUseWalkSpeed ? c->cls->walkAcceleration : c->cls->runAcceleration) * 1.0f);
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
		c->affectedByPassiveSpeed = true;
		if (e->strategy == STRAT_RUN_IN_UPWARD)
			c->collideWithBoundaryY = true;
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
			walkInDirection(e, dx, dy, c->cls->walkSpeed * 1.0f, c->cls->walkAcceleration * 1.0f, true);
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
		c->affectedByPassiveSpeed = true;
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
				c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, c->cls->gravityMaxSpeed };
			else
				c->maxSpeed = (Vec3){ 0.0f * c->cls->gravityMaxSpeed, 0.0f * c->cls->gravityMaxSpeed, 1.0f * c->cls->gravityMaxSpeed };
			c->accel = (Vec3){ f->jumpKickHorizontalImpulse.deceleration, f->jumpKickHorizontalImpulse.deceleration,
			                   c->cls->gravityAcceleration };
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
				c->maxSpeed = (Vec3){ 0.0f * c->cls->gravityMaxSpeed, 0.0f * c->cls->gravityMaxSpeed, 1.0f * c->cls->gravityMaxSpeed };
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
		c->shadowVisible = true; // ToggleShadow(HasShadow)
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
		play(e, getIdleAnim(&e->c)); // StartHandleRunToIdle
		setTarget(e, s, NULL);
		startIdleMovement(e);
		break;
	case STEP_TICK:
		updateTarget(e, s);
		if (e->target) {
			changeState(e, s, canAcquireCombatRingSlot(e) ? ENEMY_ROAMING : ENEMY_IDLE);
			break;
		}
		if (onGround(e) && F(e)->specificBehavior == BEHAVIOR_JUMPER)
			charStartJump(&e->c, gSettings.jumpImpulse, true);
		break;
	}
}

static void stateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	switch (step) {
	case STEP_CONSTRUCTOR:
		charTurnToFace(&e->c, e->target ? &e->target->c.obj : NULL);
		startIdleMovement(e);
		play(e, getIdleAnim(&e->c));
		break;
	case STEP_TICK:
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
	}
}

// EnemySpawn.FindCounterPunchVictim (Foot soldiers only)
static Player* findCounterPunchVictim(Enemy* e, Scene* s)
{
	if (F(e)->kind != ENEMY_FOOT_SOLDIER || !e->counterPunchAttack)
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
	if (isReadyToAttack(e) && e->slot && e->meleeAttack && p && charIsOnGround(&p->c) && e->hasQuickMeleeReach && isOnGround(e)) {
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

static void stateIdle(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		float num = (float)(f->weightAttack + f->weightGrab);
		e->preferGrabSlot = num > 0 && (float)sceneRandomDouble(s, "EnemySpawn.StateIdle") < (float)f->weightGrab / num;
		e->distanceCheckTimer = sceneRandomFloat(s, "EnemySpawn.StateIdle", f->distanceCheckTime.min, f->distanceCheckTime.max);
		break;
	}
	case STEP_TICK:
		if ((isBlocker(e) || isKatana(e)) && isAboutToGetHit(e, s)) { // FootBlocking, FootKatana
			changeState(e, s, ENEMY_BLOCKING);
			return;
		}
		if (isKatana(e) && shouldJumpStab(e)) {
			changeState(e, s, ENEMY_KATANA_MOVE_TO_JUMP);
			return;
		}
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
				if (far) {
					if (e->slot->type == SLOT_ATTACK) {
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
			}
			if (flag) {
				selectDefaultAttackState(e, s);
				return;
			}
		}
		if (onGround(e) && f->specificBehavior == BEHAVIOR_JUMPER)
			charStartJump(c, gSettings.jumpImpulse, true);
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
		// StartWalking (vehicles only)
		e->hasSeekDestination = false;
		e->hasLastMovementDir = false;
		c->localTimer = 0.3f;
		e->hasReachedBuzzPosition = false;
		break;
	case STEP_TICK: {
		if ((isBlocker(e) || isKatana(e)) && isAboutToGetHit(e, s)) { // FootBlocking, FootKatana
			changeState(e, s, ENEMY_BLOCKING);
			return;
		}
		if (isKatana(e) && shouldJumpStab(e)) {
			changeState(e, s, ENEMY_KATANA_MOVE_TO_JUMP);
			return;
		}
		if (!charIsFrozen(c) && !onGround(e)) {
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
				if (!isReadyToAttack(e) && e->target && e->slot && (e->slot->type == SLOT_ATTACK || e->slot->type == SLOT_GRAB)) {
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
		if (e->hasSeekDestination)
			seekAvoidPits(e, s);
		float mx, my;
		handleSeekMovement(e, s, &mx, &my);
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
					if (sceneRandomDouble(s, "EnemySpawn.StateSeeking") < (double)f->jumpKickChance && tryStartAttack(e, false)) {
						changeState(e, s, ENEMY_JUMP_KICK);
						break;
					}
				}
			}
		}
		if (e->hasSeekDestination && isOnGround(e) && hasReachedSeekDestination(e)) {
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
						float r = sceneRandomFloat(s, "EnemySpawn.StateSeeking", f->attackCooldownMinAfterBuzz.min,
						                           f->attackCooldownMinAfterBuzz.max) * 1.0f;
						e->attackCooldownTimer = fmaxf(e->attackCooldownTimer, r);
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
		if (!(mx != 0 || my != 0))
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
		if (e->hasSeekDestination && (charHasCollidedWithPlayfieldOnX(c) || charHasCollidedWithPlayfieldOnY(c))) {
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
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ f->retreatHorizontalImpulse.deceleration, 0, c->cls->gravityAcceleration };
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
			c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
			if (!animIs(e, "RetreatLanding")) {
				play(e, "RetreatLanding");
				spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
			} else if (c->anim.finished && animIs(e, "RetreatLanding")) {
				changeState(e, s, ENEMY_IDLE);
			}
		}
		break;
	case STEP_DESTRUCTOR:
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

static void stateTossed(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->affectedByPassiveSpeed = false;
		play(e, F(e)->flingTossedAnim);
		e->wantsToReleaseCurrentSlot = true;
		charStartSyncedAnimSync(c);
		break;
	case STEP_TICK:
		charUpdateSyncedAnimSync(c, c->syncedReactionInstigator, dt);
		if (charUpdateTossed(c, s, dt)) {
			// OnTossedEnd
			if (c->syncedReactionInstigator && c->syncedReactionInstigator->obj.kind == OBJ_PLAYER)
				playerRewardKO((Player*)c->syncedReactionInstigator, F(e)->scoreReward);
			despawn(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		charStopTossed(c);
		c->affectedByPassiveSpeed = true; // (CanBeAffectedByPlayfieldPassiveSpeed)
		break;
	}
}

// Enemy.DoGrabToKnockdown
static void doGrabToKnockdown(Enemy* e, Scene* s)
{
	Character* c = C(e);
	const DamageInfo* d = &c->reactionDamage;
	float k = c->cls->knockdownImpulseScale;
	c->speed = (Vec3){ d->knockdownHorizontalImpulse.speed * (float)(-charHValue(c)) * k, 0.0f * k,
	                   d->knockdownVerticalImpulse.speed * k };
	float mx = d->knockdownHorizontalImpulse.deceleration == 0 ? c->speed.x : 0;
	float my = d->knockdownHorizontalImpulse.deceleration == 0 ? c->speed.y : 0;
	c->maxSpeed = (Vec3){ mx * k, my * k, c->cls->gravityMaxSpeed };
	c->accel = (Vec3){ fabsf(d->knockdownHorizontalImpulse.deceleration), 0, c->cls->gravityAcceleration };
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
	// (The grab's overlay animation is drawing only.)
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
			c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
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
		break;
	}
}

static void stateBlocking(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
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

static bool isKatana(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_KATANA; }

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
		walkInDirection(e, 0.0f * sgn, 1.0f * sgn, c->cls->walkSpeed * 1.0f, c->cls->walkAcceleration * 1.0f, true);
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
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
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
				float vz = (0.0f - (z - c->cls->gravityAcceleration * 0.5f * time * time)) / time;
				float lo = f->jumpStabDistanceToTimeRatio[1] / 1.5f, hi = f->jumpStabDistanceToTimeRatio[1] * 2.0f;
				vz = vz < lo ? lo : vz > hi ? hi : vz;
				c->speed = (Vec3){ nx * h, ny * h, vz };
				c->maxSpeed = (Vec3){ nx * h, ny * h, c->cls->gravityMaxSpeed };
				c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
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
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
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

// ---- Behaviour hooks ----

static void onHurtEnd(Enemy* e, Scene* s)
{
	if (isBoss(e)) {
		bossOnHurtEnd(e, s);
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

void enemySetActive(Enemy* e, Scene* s, bool active)
{
	charSetBodyEnabled(&e->c, s, active); // Actor2d.Active
	sceneInvalidate(s, &e->c.obj);       // GameObject2d.Active
	e->c.obj.active = active;
	if (!active) {
		if (e->target && ringHasToken(ring(e->target), e))
			ringReleaseToken(ring(e->target), e, true);
		setTarget(e, s, NULL);
		enemyReleaseCurrentSlot(e, s);
	}
}

// Enemy.ProcessAttackResult (with EnemySpawn's)
static void processAttackResult(Character* c, Scene* s, const AttackResult* r, bool local)
{
	Enemy* e = (Enemy*)c;
	if (isThrower(e) && e->throwable && r->result != RESULT_UNAFFECTED)
		dropThrowable(e, s); // FootThrower.ProcessAttackResult
	if (isBlocker(e) && r->result == RESULT_BLOCKED) {
		applyNormalAttackCooldown(e, s); // FootBlocking.ProcessAttackResult
		e->distanceCheckTimer = e->attackCooldownTimer;
	}
	charProcessAttackResult(c, s, r, local);
	switch (r->result) {
	case RESULT_HURT:
		if (c->cls->flashOnHurt)
			charStartTintedFlash(c, &gFlashHurt, FLASH_PLAY_ONCE);
		if ((r->wasOnGround || c->state == ENEMY_GRAB_REACTION || c->knockdownPostRecoveryIgnoreTimer > 0) &&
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
			if (!isInStateKO(c)) {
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
	// EnemySpawn
	if (isKO(e) && e->spawnState != SPAWN_COMBAT)
		spawnChangeState(e, s, SPAWN_COMBAT);
}

// NonPlayerCharacter.Hurt and Enemy.Hurt
static bool enemyHurt(Character* c, Scene* s, const DamageInfo* d)
{
	bool wasAlive = !charIsDead(c);
	bool hurt = charHurt(c, s, d);
	if (hurt) {
		extern void playerIncreaseCombo(Player * p, bool increaseNP);
		// NonPlayerCharacter.GetDamageOwner: the player, or the player behind a projectile (its owner; deflecting
		// isn't ported) or behind an enemy thrown into this one.
		Player* owner = NULL;
		const SceneObject* o = d->owner;
		if (o && o->kind == OBJ_PLAYER)
			owner = (Player*)o;
		else if (o && o->kind == OBJ_PROJECTILE && ((const Projectile*)o)->owner && ((const Projectile*)o)->owner->kind == OBJ_PLAYER)
			owner = (Player*)((const Projectile*)o)->owner;
		else if (o && o->kind == OBJ_ENEMY && ((const Character*)o)->syncedReactionInstigator &&
		         ((const Character*)o)->syncedReactionInstigator->obj.kind == OBJ_PLAYER)
			owner = (Player*)((const Character*)o)->syncedReactionInstigator;
		bool increaseNP = true;
		if (d->attack && d->attack->cls == ATTACK_CLASS_PLAYER)
			increaseNP = !d->attack->isUsingNinjaPower;
		else if (o && o->kind == OBJ_PROJECTILE && owner && ((Character*)owner)->currentAttack &&
		         ((Character*)owner)->currentAttack->cls == ATTACK_CLASS_PLAYER)
			increaseNP = !((Character*)owner)->currentAttack->isUsingNinjaPower;
		if (owner)
			playerIncreaseCombo(owner, increaseNP);
		if (charIsDead(c) && wasAlive) {
			Enemy* e = (Enemy*)c;
			if (!e->koInstigator && owner) {
				e->koInstigator = owner;
				extern void playerRewardKO(Player * p, int score);
				playerRewardKO(owner, F(e)->scoreReward);
			}
		}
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
static void onAttackRecoveryStart(Character* c, Scene* s) { charOnAttackRecoveryStart(c, s); }
static void wallSplat(Character* c, Scene* s) { charChangeState(c, s, ENEMY_WALL_SPLAT); }
static bool canWallSplat(const Character* c) { (void)c; return true; } // EnemySpawn
static bool canBeFrozen(const Character* c)
{
	if (((const Enemy*)c)->boss && isGrudgeReactionAvailable((const Enemy*)c))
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
	if (isBoss(e))
		return enemy; // (not an EnemySpawn)
	return enemy && c->state != ENEMY_INACTIVE && !inSpawnProcess(e);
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
	if (instigator) // (FaceInstigatorOnHit is true for every ported enemy)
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
	bool enemy = c->obj.active && !c->isInvulnerable && c->canBeHurt && !isInSyncVictim(c) && !charIsDead(c) && c->bodyEnabled &&
	             c->obj.visibleOnScreen && !isInStateKnockdown(c) && c->state != ENEMY_WALL_SPLAT &&
	             c->state != ENEMY_SUCK_IN_PORTAL && c->state != ENEMY_TOSSED;
	if (isBoss(e))
		return enemy; // (not an EnemySpawn)
	return enemy && c->state != ENEMY_INACTIVE && !inSpawnProcess(e);
}

static void onAnimationEvent(Character* c, Scene* s, const char* event)
{
	if (isBoss((Enemy*)c) && bossOnAnimationEvent((Enemy*)c, event, &event))
		return;
	charOnThrowImpactEvent(c, s, event);
	if (isBoss((Enemy*)c) && !strcmp(event, "Shoot"))
		bossShoot((Enemy*)c, s); // (Character's Shoot)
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
	// (Shoot, Slam, Suplex, SpawnDrop and DeathExplode belong to throws, projectiles and modes not ported yet.)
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
};

// The attack box type an enemy deals (GetAttackBoxDefaultType, with EnemySpawn's ground pound).
uint16_t enemyAttackBoxType(const Character* c)
{
	if (((const Enemy*)c)->boss)
		return c->state == 24 ? (COL_PLAYER | COL_ENEMY | COL_BREAKABLE) : COL_PLAYER; // (BossHenchman's charge)
	uint16_t t = c->isThrownByOpponent ? (COL_ENEMY | COL_BREAKABLE) : COL_PLAYER;
	if (c->state == ENEMY_GROUND_POUND)
		t |= COL_BREAKABLE;
	return t;
}

static void runState(Character* c, Scene* s, uint8_t st, int step, float dt)
{
	Enemy* e = (Enemy*)c;
	if (isBoss(e) && bossRunState(e, s, st, step, dt))
		return;
	switch (st) {
	case ENEMY_IDLE:                   stateIdle(e, s, step, dt); break;
	case ENEMY_KNOCKDOWN_FALL:         stateKnockdownFall(e, s, step, dt); break;
	case ENEMY_GET_UP:                 stateGetUp(e, s, step, dt); break;
	case ENEMY_LAND:                   stateLand(e, s, step, dt); break;
	case ENEMY_FALL:                   stateFall(e, s, step, dt); break;
	case ENEMY_HURT:                   stateHurt(e, s, step, dt); break;
	case ENEMY_JUMP:                   stateJump(e, s, step, dt); break;
	case ENEMY_KO:                     stateKO(e, s, step, dt); break;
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
	case ENEMY_BLOCKING:               stateBlocking(e, s, step, dt); break;
	case ENEMY_KATANA_MOVE_TO_JUMP:    stateMoveToJump(e, s, step, dt); break;
	case ENEMY_KATANA_JUMP_STAB:       stateJumpStab(e, s, step, dt); break;
	case ENEMY_KATANA_JUMP_STAB_LANDING: stateJumpStabLanding(e, s, step, dt); break;
	default: break; // (grabs, throws and the other states aren't ported yet)
	}
}

// ---- Spawn states ----

static void spawnStateWaitForCamBlock(Enemy* e, Scene* s, int step, float dt)
{
	(void)s;
	(void)dt;
	if (step == STEP_CONSTRUCTOR) {
		if (F(e)->spawnAnimation[0]) {
			play(e, F(e)->spawnAnimation);
			e->c.shadowVisible = true; // ToggleShadow(HasShadow)
			charSetPaused(&e->c, F(e)->trigger == TRIG_PLAYED_ANIMATION_IN_VIEW);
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
				charSetPaused(c, f->trigger == TRIG_PLAYED_ANIMATION_IN_VIEW);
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
		case STRAT_FALL_IN_PLACE:
			play(e, f->jumpFallAnim);
			break;
		case STRAT_JUMP:
			play(e, f->jumpUpAnim);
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
		default:
			break;
		}
		break;
	case STEP_TICK:
		switch (f->trigger) {
		case TRIG_CAMERA_VIEW:
			switch (e->strategy) {
			case STRAT_FALL:
			case STRAT_GROUND_POUND: {
				float x = c->obj.pos.x, y = c->obj.pos.y - (float)physicsHeightAt(s->map, c->obj.pos.x, c->obj.pos.y, NULL);
				if (screenContains(s, (int)x, (int)y)) {
					c->displacementEnabled = true;
					spawnChangeState(e, s, SPAWN_SPAWNING);
				}
				break;
			}
			case STRAT_FALL_IN_PLACE: case STRAT_KNOCKDOWN_IN_PLACE: case STRAT_JUMP:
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

static void spawnStateSpawning(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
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
		case STRAT_GROUND_POUND:
			changeState(e, s, ENEMY_GROUND_POUND);
			break;
		case STRAT_KNOCKDOWN_IN_PLACE:
			changeState(e, s, ENEMY_KNOCKDOWN_FALL_NO_HIT);
			break;
		case STRAT_JUMP:
			e->jumpDir[0] = 1.0f * (float)charHValue(c);
			e->jumpDir[1] = 0.0f * (float)charHValue(c);
			changeState(e, s, ENEMY_JUMP);
			break;
		case STRAT_WAIT_AND_WALK_IN_DOWNWARDS: case STRAT_WAIT_AND_WALK_IN_DOWNWARDS_AND_ATTACK:
			if (c->anim.finished)
				changeState(e, s, ENEMY_WALK_IN_DOWNWARDS);
			break;
		case STRAT_RUN_IN: case STRAT_RUN_IN_JUMP_KICK: case STRAT_RUN_IN_DYNAMITE: case STRAT_RUN_IN_ATTACK:
		case STRAT_RUN_IN_SHOOT: case STRAT_RUN_IN_WAIT: case STRAT_RUN_IN_UPWARD: case STRAT_RUN_IN_BLOCK_AND_WAIT:
		case STRAT_RUN_IN_CHARGE: case STRAT_MOUSER_HOP_IN: case STRAT_KUNAI_JUMP_THROW:
			changeState(e, s, ENEMY_RUN_IN);
			break;
		case STRAT_KATANA_DOWN_STAB: {
			extern void footKatanaDoDownStab(Enemy * e, Scene * s);
			if (F(e)->kind == ENEMY_FOOT_KATANA)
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
		c->shadowVisible = true; // ToggleShadow(HasShadow)
		break;
	}
}

static void spawnStateCombat(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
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
	charReset(c, s);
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
	e->avoidCounterNoticeDelay = sceneRandomFloat(s, "Enemy.Reset", F(e)->avoidCounterNoticeDelayRange.min,
	                                              F(e)->avoidCounterNoticeDelayRange.max);
	e->avoidCounterIgnoreDelay = sceneRandomFloat(s, "Enemy.Reset", F(e)->avoidCounterIgnoreDelayRange.min,
	                                              F(e)->avoidCounterIgnoreDelayRange.max);
	if (isBoss(e)) {
		bossReset(e, s);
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
	} else {
		// FootSoldier/FootShortMelee.Reset
		e->currentAttackReach = charGetAttackReach(c, e->defaultAttack);
	}
}

void enemyInitState(Enemy* e, Scene* s)
{
	charSetState(C(e), s, ENEMY_INACTIVE);
	spawnSetState(e, s, F(e)->trigger == TRIG_CAM_BLOCK_TRIGGER ? SPAWN_WAIT_FOR_CAMBLOCK : SPAWN_WAITING_TO_SPAWN);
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
	// Enemy.Tick
	if (!isBoss(e) || (c->state != 24 && c->state != 25)) // (CanProcessAttackCooldown: not in a henchman's charge)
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
	// EnemySpawn.Tick: the spawn FSM
	runSpawnState(e, s, e->spawnState, STEP_TICK, dt);
}

static void enemyPostTick(SceneObject* o, Scene* s, float dt)
{
	Enemy* e = (Enemy*)o;
	charPostTick(&e->c, s, dt);
	if (!isBoss(e))
		runSpawnState(e, s, e->spawnState, STEP_POSTTICK, dt);
	if (e->throwable)
		e->throwable->c.obj.pos = projectileSpawnPosition(e);
}

static void enemyVisibility(SceneObject* o, Scene* s) { charUpdateVisibility((Character*)o, s); }

static void enemyMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	(void)sender;
	Enemy* e = (Enemy*)o;
	switch (message) {
	case MSG_COMBAT_SLOT_RELEASED:
		if (!isBoss(e) && canAcquireCombatRingSlot(e) && e->target == (const Player*)param)
			e->combatRingUpdateTimer = 0;
		break;
	case MSG_WAVE_START:
		if (!isBoss(e) && e->spawnState == SPAWN_WAIT_FOR_CAMBLOCK && F(e)->trigger == TRIG_CAM_BLOCK_TRIGGER) {
			char name[48];
			snprintf(name, sizeof(name), "%sStart", animName(e));
			if (has(e, name)) {
				play(e, name);
				spawnChangeState(e, s, SPAWN_START_CAMBLOCK);
			} else {
				spawnChangeState(e, s, SPAWN_WAITING_TO_SPAWN);
			}
		}
		break;
	}
}

static const ObjectVT enemyObjVT = {
	.reset = enemyReset,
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
		e->dizzyFX.audible = &e->c.obj.visibleOnScreen;
		e->hasDizzyFX = true;
	}
	e->data = data;
	charClassFromLevel(&e->cls, &data->cls);
	Character* c = C(e);
	c->obj.vt = &enemyObjVT;
	c->obj.kind = OBJ_ENEMY;
	c->obj.name = obj->name;
	c->obj.startActive = obj->startActive;
	c->obj.initialPos = c->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	charInit(c, &enemyVT, &e->cls, set, s);
	if (equipSet)
		charInitEquipment(c, equipSet, equipPairs + data->e.firstEquipPair, data->e.equipPairCount);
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
	e->throwAttack = attackAt(attacks, data->e.throwAttack);
	if (data->e.kind == ENEMY_FOOT_KATANA) {
		e->jumpStabAttack = attackFind(attacks, "FootKatanaJumpStab");
		e->jumpStabAttackStrategy = attackFind(attacks, "FootKatanaJumpStabStrategy");
	}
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
	if (isReadyToAttack(e) && isFullyOnScreen(e, s) && e->slot && e->target && charCanCurrentlyBeGrabbed(&e->target->c) &&
	    e->slot->type == SLOT_GRAB && charIsGrabVictimInRange(&e->c, &e->target->c) && requestSlotToken(e, true)) {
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

#include "boss.inl"
