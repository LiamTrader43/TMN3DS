#include "breakable.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "projectile.h"
#include "settings.h"

#define B(c) ((Breakable*)(c))
#define D(b) (&(b)->data->b)

static void changeState(Breakable* b, Scene* s, uint8_t st) { charChangeState(&b->c, s, st); }

// PlayAnimation of an animation, or its "flip" variant when facing left (no change when there's none).
static void playFlippable(Breakable* b, const char* name)
{
	if (!name[0])
		return;
	char flip[48];
	snprintf(flip, sizeof(flip), "%sflip", name);
	charPlayAnimationBase(&b->c, b->c.obj.flipped && animFind(b->c.anim.set, flip) >= 0 ? flip : name, false, 1);
}

// GameObject2d.Despawn (Actor2d's Active setter takes the body along).
static void despawn(Breakable* b, Scene* s)
{
	charSetBodyEnabled(&b->c, s, false);
	sceneInvalidate(s, &b->c.obj);
	b->c.obj.active = false;
}

bool breakableIsBlockingWave(const Breakable* b)
{
	const Character* c = &b->c;
	bool ko = c->state == BREAKABLE_PRE_DEATH || c->state == BREAKABLE_DEATH || c->state == BREAKABLE_POST_DEATH;
	return D(b)->blockWaveCompletion && !ko; // (or on auto-scrolling stages)
}

// ---- Death events ----

// Character.DropPickup and Breakable.ProcessPickup: the pickup it was given appears.
static void processPickup(Breakable* b, Scene* s, int event)
{
	if (D(b)->pickupSpawnEvent != event)
		return;
	SceneObject* p = sceneLevelObject(s, D(b)->pickupToDrop);
	if (p) {
		p->startActive = true;
		if (p->vt->reset)
			p->vt->reset(p, s);
		if (D(b)->snapRewardToLocation) {
			// (SnapRewardToLocation: where the breakable is, as the arcade door's sushi does)
			const float* off = D(b)->snapRewardOffset;
			p->pos = (Vec3){ b->c.obj.pos.x + off[0], b->c.obj.pos.y + off[1], b->c.obj.pos.z + off[2] };
			sceneInvalidate(s, p);
		}
	}
	// (Death triggers and PickupPath spawns: none on this stage.)
}

// The shooter of a breakable's projectile: whoever broke it, once broken.
static Projectile* shootProjectileAttack(Breakable* b, Scene* s, const AttackStats* attack)
{
	Character* c = &b->c;
	SceneObject* owner = charIsDead(c) ? b->deathInstigator : &c->obj;
	Vec3 dir = { c->obj.flipped ? -1.0f : 1.0f, 0, 1 }; // GetProjectileSpawnDirection
	return projectileSpawn(s, owner, attack, charProjectileSpawnPosition(c), dir);
}

static void processAttackOnDeath(Breakable* b, Scene* s, int event)
{
	const AttackStats* a = b->attackOnDeath;
	if (D(b)->attackEvent != event || !a)
		return;
	if (a->cls == ATTACK_CLASS_PROJECTILE) {
		if (!D(b)->attackOnDeathShoot)
			shootProjectileAttack(b, s, a);
	}
	// (Melee attacks on death, explosions: none on this stage.)
}

static void processAttack2(Breakable* b, Scene* s, int event)
{
	const AttackStats* a = b->attackOnDeath2;
	if (D(b)->attackEvent2 != event || !a)
		return;
	if (a->cls == ATTACK_CLASS_PROJECTILE)
		shootProjectileAttack(b, s, a);
}

// ---- States ----

static void stateIdle(Breakable* b, Scene* s, int step, float dt)
{
	Character* c = &b->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		playFlippable(b, D(b)->idleAnim);
		if (D(b)->canOnlyBreakOnGround)
			c->canBeHurt = false;
		break;
	case STEP_TICK: {
		(void)dt; // (bumps: BumpEnabled is off on this stage)
		Vec3 corr = c->col.correction;
		// HasCollidedWithPlayfieldOnZ
		bool landed = corr.z != 0 && (((corr.z > 0) != (c->maxSpeed.z < 0)) ? c->speed.z != c->obj.pos.z - c->previousPos.z : true);
		if (!landed)
			break;
		if (b->destroyOnLanding) {
			// Kill
			if (!(c->state >= BREAKABLE_PRE_DEATH && c->state <= BREAKABLE_POST_DEATH)) {
				c->hp = c->minHP;
				c->pendingHit = (AttackResult){ .valid = true, .result = RESULT_UNAFFECTED, .victim = &c->obj };
				changeState(b, s, BREAKABLE_PRE_DEATH);
			}
		} else if (!b->hasLanded) {
			b->hasLanded = true;
			if (D(b)->canOnlyBreakOnGround)
				c->canBeHurt = true;
		}
		break;
	}
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

static void statePreDeath(Breakable* b, Scene* s, int step, float dt)
{
	Character* c = &b->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->canBeHurt = false;
		playFlippable(b, D(b)->preDeathAnimation);
		charStartNormalHit(c, s, false);
		if (D(b)->faceHitOnDeath && c->currentHit.valid) {
			const DamageInfo* d = &c->currentHit.damage;
			int reaction = d->valid && d->attack ? d->attack->hitDirectionType : HIT_DIR_RELATIVE_TO_PIVOT;
			int dir = charHitDirection(reaction, attackResultInstigator(&c->currentHit), &c->obj,
			                           (int)((c->currentHit.normal.x > 0) - (c->currentHit.normal.x < 0)));
			if (dir != 0)
				charSetFlipped(c, dir < 0);
		}
		charStartPreDeath(c);
		b->deathInstigator = c->currentHit.valid ? attackResultInstigator(&c->currentHit) : NULL;
		// (The player's destroyed-objects count only feeds the stats.)
		processPickup(b, s, BREAKABLE_EVENT_PRE_DEATH);
		processAttackOnDeath(b, s, BREAKABLE_EVENT_PRE_DEATH);
		processAttack2(b, s, BREAKABLE_EVENT_PRE_DEATH);
		c->localTimer = 0;
		break;
	}
	case STEP_TICK: {
		charUpdateNormalHit(c, s, dt);
		if (charIsFrozen(c))
			break;
		c->localTimer += dt;
		float dur = D(b)->preDeathAnimationDuration;
		bool hasAnim = D(b)->preDeathAnimation[0] && animFind(c->anim.set, D(b)->preDeathAnimation) >= 0;
		if (charUpdatePreDeath(c, dt) && ((dur <= 0 && (!hasAnim || c->anim.finished)) || (dur > 0 && c->localTimer >= dur))) {
			if (D(b)->despawnEvent == BREAKABLE_EVENT_PRE_DEATH)
				despawn(b, s);
			else
				changeState(b, s, BREAKABLE_DEATH);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		charStopNormalHit(c, false);
		c->canBeHurt = true;
		break;
	}
}

static void stateDeath(Breakable* b, Scene* s, int step, float dt)
{
	Character* c = &b->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		processPickup(b, s, BREAKABLE_EVENT_DEATH);
		processAttackOnDeath(b, s, BREAKABLE_EVENT_DEATH);
		processAttack2(b, s, BREAKABLE_EVENT_DEATH);
		// (StartDeath's effect: none on this stage.)
		c->canBeHurt = false;
		if (!D(b)->deathAnimation[0]) {
			if (D(b)->despawnEvent == BREAKABLE_EVENT_DEATH)
				despawn(b, s);
		} else {
			playFlippable(b, D(b)->deathAnimation);
		}
		if (!impulseIsEmpty(D(b)->deathHorizontalImpulse) || D(b)->deathVerticalSpeed != 0) {
			c->speed = (Vec3){ D(b)->deathHorizontalImpulse.speed * (float)charHValue(c), 0, D(b)->deathVerticalSpeed };
			c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
			c->accel = (Vec3){ D(b)->deathHorizontalImpulse.deceleration, 0, c->cls->gravityAcceleration };
		}
		c->localTimer = 0;
		break;
	case STEP_TICK:
		if (D(b)->despawnEvent == BREAKABLE_EVENT_DEATH) {
			int deathId = animFind(c->anim.set, D(b)->deathAnimation);
			if ((!c->anim.finished || c->anim.anim != deathId) && !D(b)->blinkDuringDeath)
				break;
			c->visible = fmod((double)c->localTimer, (double)gSettings.deathBlinkInterval * 2.0) < (double)gSettings.deathBlinkInterval;
			c->localTimer += dt;
			if (c->localTimer > gSettings.deathBlinkDuration) {
				charStopAnimation(c);
				despawn(b, s); // (no death effect to wait for)
			}
		} else if (!D(b)->deathAnimation[0]) {
			changeState(b, s, BREAKABLE_POST_DEATH);
		} else {
			c->localTimer += dt;
			float dur = D(b)->deathAnimationDuration;
			if ((dur <= 0 && c->anim.finished) || (dur > 0 && c->localTimer >= dur))
				changeState(b, s, BREAKABLE_POST_DEATH);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

static void statePostDeath(Breakable* b, Scene* s, int step, float dt)
{
	Character* c = &b->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeHurt = false;
		processPickup(b, s, BREAKABLE_EVENT_POST_DEATH);
		processAttackOnDeath(b, s, BREAKABLE_EVENT_POST_DEATH);
		processAttack2(b, s, BREAKABLE_EVENT_POST_DEATH);
		playFlippable(b, D(b)->postDeathAnimation);
		c->localTimer = 0;
		break;
	case STEP_TICK: {
		if (D(b)->despawnEvent != BREAKABLE_EVENT_POST_DEATH)
			break;
		bool done = false;
		if (!D(b)->postDeathAnimation[0]) {
			done = true;
		} else {
			c->localTimer += dt;
			float dur = D(b)->postDeathAnimationDuration;
			done = (dur <= 0 && c->anim.finished) || (dur > 0 && c->localTimer >= dur);
		}
		if (!done)
			break;
		if (D(b)->postDeathResetToIdle) {
			if (D(b)->deathVerticalSpeed == 0 || charIsOnGround(c)) {
				charRevive(c);
				c->hp = c->maxHP;
				changeState(b, s, BREAKABLE_IDLE); // (bump cooldown: bumps are off on this stage)
			} else if (c->obj.pos.z < -500) {
				despawn(b, s);
			}
		} else {
			charStopAnimation(c);
			despawn(b, s);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		charResetSpeed(c);
		c->canBeHurt = true;
		break;
	}
}

static void runState(Character* c, Scene* s, uint8_t st, int step, float dt)
{
	Breakable* b = B(c);
	switch (st) {
	case BREAKABLE_IDLE:       stateIdle(b, s, step, dt); break;
	case BREAKABLE_PRE_DEATH:  statePreDeath(b, s, step, dt); break;
	case BREAKABLE_DEATH:      stateDeath(b, s, step, dt); break;
	case BREAKABLE_POST_DEATH: statePostDeath(b, s, step, dt); break;
	default: break; // (bumped and held: not on this stage)
	}
}

// Breakable.ProcessAttackResult: broken, or just shaken.
static void processAttackResult(Character* c, Scene* s, const AttackResult* r, bool local)
{
	(void)local;
	Breakable* b = B(c);
	if (r->result == RESULT_HURT || r->result == RESULT_KNOCKDOWN || r->result == RESULT_JUGGLE) {
		if (charIsDead(c)) {
			// (Message 41 for a thrown enemy breaking it: no listener on this stage.)
			c->currentHit = c->pendingHit;
			changeState(b, s, BREAKABLE_PRE_DEATH);
		} else {
			charStartNormalHit(c, s, true);
			if (c->cls->shakeOnHurt)
				charStartShake(c, gSettings.hitShakeDuration, gSettings.hitShakeFrequency, gSettings.hitShakeAmplitude);
			charStopNormalHit(c, true);
		}
	}
	// Character.PlayProcessedAttackSounds (Breakable.GetDeathSound: its pre-death sound; CanDie is false, so any
	// damaging hit counts as the killing one)
	bool flag = r->victimHasJustDied || attackResultDidDamage(r);
	if (!charIsDead(c) || flag) {
		if (r->result == RESULT_HURT || r->result == RESULT_JUGGLE || r->result == RESULT_ARMORED)
			scenePlaySound(s, c->cls->hurtSound);
		else if (r->result == RESULT_KNOCKDOWN)
			scenePlaySound(s, c->cls->knockdownSound);
	}
	if (charIsDead(c) && flag)
		scenePlaySound(s, D(b)->preDeathSound);
	if (charIsDead(c) && !flag && r->damage.valid && r->damage.damageType != DAMAGE_NO_KO)
		scenePlaySound(s, c->cls->hurtSound);
}

static bool isInStateKO(const Character* c)
{
	return c->state == BREAKABLE_PRE_DEATH || c->state == BREAKABLE_DEATH || c->state == BREAKABLE_POST_DEATH;
}
static bool cvtFalse(const Character* c) { (void)c; return false; }
static bool cvtTrue(const Character* c) { (void)c; return true; }
static const char* idleAnim(const Character* c) { return B(c)->data->b.idleAnim; }
static void noAttackHook(Character* c, Scene* s) { (void)c; (void)s; }
static void stopAttack(Character* c, Scene* s, bool cont) { (void)c; (void)s; (void)cont; }
static void wallSplat(Character* c, Scene* s) { (void)c; (void)s; }
static bool hurt(Character* c, Scene* s, const DamageInfo* d) { return charHurt(c, s, d); } // NonPlayerCharacter.Hurt

static bool canBeFrozen(const Character* c) { return c->canCurrentlyBeFrozen; }

static void onAnimationEvent(Character* c, Scene* s, const char* event)
{
	// (Base Character messages: no attack on this stage's breakables. "Shoot" fires AttackOnDeathShoot ones.)
	Breakable* b = B(c);
	if (!strcmp(event, "Shoot") && b->attackOnDeath && b->attackOnDeath->cls == ATTACK_CLASS_PROJECTILE &&
	    D(b)->attackOnDeathShoot &&
	    ((D(b)->attackEvent == BREAKABLE_EVENT_PRE_DEATH && c->state == BREAKABLE_PRE_DEATH) ||
	     (D(b)->attackEvent == BREAKABLE_EVENT_DEATH && c->state == BREAKABLE_DEATH) ||
	     (D(b)->attackEvent == BREAKABLE_EVENT_POST_DEATH && c->state == BREAKABLE_POST_DEATH)))
		shootProjectileAttack(b, s, b->attackOnDeath);
}

static const CharacterVT breakableVT = {
	.runState = runState,
	.processAttackResult = processAttackResult,
	.onAttackAnticEnd = noAttackHook,
	.onAttackRecoveryStart = noAttackHook,
	.stopAttack = stopAttack,
	.hurt = hurt,
	.onAnimationEvent = onAnimationEvent,
	.wallSplat = wallSplat,
	.idleAnim = idleAnim,
	.isInStateKO = isInStateKO,
	.isInStateKnockdown = cvtFalse,
	.isInStateHurt = cvtFalse,
	.canWallSplat = cvtFalse,
	.canBeFrozen = canBeFrozen,
	.canCurrentlyDoDamage = cvtTrue,
	.isInSynchronizedAttackAsVictim = cvtFalse,
	.canCurrentlyBeGrabbed = cvtFalse,
};

// ---- Object ----

static void brkReset(SceneObject* o, Scene* s)
{
	Breakable* b = B(o);
	Character* c = &b->c;
	charReset(c, s);
	b->deathInstigator = NULL;
	if (D(b)->isPlayfield) {
		c->collisionType = COL_PLAYFIELD | COL_BREAKABLE; // (a wall: none on this stage)
		c->collisionMask = 0;
	} else {
		c->collisionType = COL_BREAKABLE;
		c->collisionMask = COL_PLAYFIELD;
	}
	bool g = D(b)->useGravity;
	c->accel = (Vec3){ 0, 0, g ? c->cls->gravityAcceleration : 0 };
	c->maxSpeed = (Vec3){ 0, 0, g ? c->cls->gravityMaxSpeed : 0 };
	c->speed = (Vec3){ 0, 0, 0 };
	c->animOffset = (Vec3){ D(b)->manualAnimationOffset[0], D(b)->manualAnimationOffset[1], D(b)->manualAnimationOffset[2] };
	b->destroyOnLanding = false;
	b->hasLanded = false;
	b->pendingStateChange = -1;
	charSetState(c, s, BREAKABLE_IDLE);
}

static void brkTick(SceneObject* o, Scene* s, float dt)
{
	Breakable* b = B(o);
	if (b->pendingStateChange >= 0) {
		changeState(b, s, (uint8_t)b->pendingStateChange);
		b->pendingStateChange = -1;
	}
	charTick(&b->c, s, dt);
}

static void brkPreTick(SceneObject* o, Scene* s) { charPreTick((Character*)o, s); }
static void brkPostTick(SceneObject* o, Scene* s, float dt) { charPostTick((Character*)o, s, dt); }
static void brkVisibility(SceneObject* o, Scene* s) { charUpdateVisibility((Character*)o, s); }

static const ObjectVT brkObjVT = {
	.reset = brkReset,
	.preTick = brkPreTick,
	.tick = brkTick,
	.postTick = brkPostTick,
	.updateVisibility = brkVisibility,
};

void breakableInit(Breakable* b, const LvlBreakable* data, const LvlObject* obj, const AnimSet* set,
                   const AttackList* attacks, Scene* s)
{
	memset(b, 0, sizeof(*b));
	b->data = data;
	charClassFromLevel(&b->cls, &data->cls);
	Character* c = &b->c;
	c->obj.vt = &brkObjVT;
	c->obj.kind = OBJ_BREAKABLE;
	c->obj.name = obj->name;
	c->obj.startActive = obj->startActive;
	c->obj.initialPos = c->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	charInit(c, &breakableVT, &b->cls, set, s);
	c->canBePushedBack = false; // Breakable.Init
	c->faceRightOnStart = data->b.faceRightOnStart;
	b->attackOnDeath = attackAt(attacks, data->b.attackOnDeath);
	b->attackOnDeath2 = attackAt(attacks, data->b.attackOnDeath2);
	b->pendingStateChange = -1;
	sceneAdd(s, &c->obj);
}
