#include "breakable.h"
#include "challenge.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "achievements.h"
#include "camblock.h"
#include "exotic.h"
#include "enemy.h"
#include "fx.h"
#include "player.h"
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
	// Its death trigger (DeathTriggerHandle) is set off. (No breakable has a PickupPath: the packer checks.)
	SceneObject* t = sceneLevelObject(s, D(b)->deathTrigger);
	if (t)
		sceneSendTo(s, &b->c.obj, t, MSG_TRIGGER, NULL);
}

// The shooter of a breakable's projectile: whoever broke it, once broken.
static Projectile* shootProjectileAttack(Breakable* b, Scene* s, const AttackStats* attack)
{
	Character* c = &b->c;
	SceneObject* owner = charIsDead(c) ? b->deathInstigator : &c->obj;
	Vec3 dir = { c->obj.flipped ? -1.0f : 1.0f, 0, 1 }; // GetProjectileSpawnDirection
	Projectile* p = projectileSpawn(s, owner, attack, charProjectileSpawnPosition(c), dir);
	if (p)
		p->ignore = &c->obj; // (objectsToIgnore: itself)
	return p;
}

static void processAttackOnDeath(Breakable* b, Scene* s, int event)
{
	const AttackStats* a = b->attackOnDeath;
	if (D(b)->attackEvent != event || !a)
		return;
	if (a->cls != ATTACK_CLASS_PROJECTILE) {
		// A melee attack on death (an explosion: around it, to players within AttackRadiusPlayer if it has one)
		Character* c = &b->c;
		c->currentAttack = a;
		charStartAttack(c, s, a, HOMING_NORMAL, true);
		if (!(D(b)->attackRadius > 0))
			return;
		Vec3 o = { c->obj.pos.x + D(b)->attackRadiusOffset[0], c->obj.pos.y + D(b)->attackRadiusOffset[1],
		           c->obj.pos.z + D(b)->attackRadiusOffset[2] };
		int t = D(b)->attackTargets;
		if (D(b)->attackRadiusPlayer > 0) {
			if (t == ATTACK_TARGET_PLAYERS_AND_ENEMIES || t == ATTACK_TARGET_PLAYERS)
				charExplodeOnCharacters(s, &c->obj, a, o, D(b)->attackRadiusPlayer, ATTACK_TARGET_PLAYERS);
			if (t == ATTACK_TARGET_PLAYERS_AND_ENEMIES || t == ATTACK_TARGET_ENEMIES)
				charExplodeOnCharacters(s, &c->obj, a, o, D(b)->attackRadius, ATTACK_TARGET_ENEMIES);
		} else {
			charExplodeOnCharacters(s, &c->obj, a, o, D(b)->attackRadius, t);
		}
	} else if (!D(b)->attackOnDeathShoot) {
		shootProjectileAttack(b, s, a);
	}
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

// RigidBody.HasCollidedWithPlayfieldOnZ
static bool collidedOnZ(const Character* c)
{
	Vec3 corr = c->col.correction;
	return corr.z != 0 && (((corr.z > 0) != (c->maxSpeed.z < 0)) ? c->speed.z != c->obj.pos.z - c->previousPos.z : true);
}

// Breakable.DetectBump: a player riding into its bump zone (at about its height) knocks it flying their way
static void detectBump(Breakable* b, Scene* s)
{
	__typeof__(D(b)) d = D(b);
	Character* c = &b->c;
	if (!b->bumpEnabled)
		return;
	Rect zone = { d->bumpZone.x + (int)c->obj.pos.x, d->bumpZone.y + (int)c->obj.pos.y, d->bumpZone.w, d->bumpZone.h };
	for (int i = 0; i < s->playerCount; i++) {
		Character* pc = (Character*)s->players[i];
		Rect r = { pc->box.x + (int)pc->obj.pos.x, pc->box.y + (int)pc->obj.pos.y, pc->box.w, pc->box.h };
		if (!rectIntersects(zone, r) || !(fabsf(pc->obj.pos.z - c->obj.pos.z) < 16))
			continue;
		c->obj.flipped = pc->obj.flipped;
		// (Rectangle.Center: integer halves)
		bool below = r.y + r.h / 2 > zone.y + zone.h / 2 || c->maxSpeed.y > 0;
		float sx = pc->speed.x, sy = pc->speed.y; // (Vector2.Clamp to 0..60)
		b->bumpBaseSpeed[0] = sx < 0 ? 0 : sx > 60 ? 60 : sx;
		b->bumpBaseSpeed[1] = sy < 0 ? 0 : sy > 60 ? 60 : sy;
		float deg = sceneRandomFloat(s, "Breakable.DetectBump", d->bumpBounceAngleRandomness.min, d->bumpBounceAngleRandomness.max);
		b->bumpBounceAngleOffset = (float)(below ? 1 : -1) * (3.14159265358979323846f / 180.0f * deg);
		changeState(b, s, BREAKABLE_BUMPED);
	}
}

// Breakable.StateBumped: it bounces off a few times, then blinks away
static void stateBumped(Breakable* b, Scene* s, int step, float dt)
{
	__typeof__(D(b)) d = D(b);
	Character* c = &b->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		float a = (c->obj.flipped ? 3.14159265358979323846f : 0.0f) + b->bumpBounceAngleOffset;
		float dx = (float)cos((double)a), dy = (float)sin((double)a); // (ParisMath.Vector2FromAngle)
		b->bumpDirection[0] = fabsf(dx) < 1e-07f ? 0 : dx;
		b->bumpDirection[1] = fabsf(dy) < 1e-07f ? 0 : dy;
		c->accel = (Vec3){ d->bumpBounceDecelXY, d->bumpBounceDecelXY, charGravityAccel(c) };
		c->speed = (Vec3){ b->bumpBaseSpeed[0] + b->bumpDirection[0] * d->bumpLaunchImpulseXY,
		                   b->bumpBaseSpeed[1] + b->bumpDirection[1] * d->bumpLaunchImpulseXY, d->bumpLaunchImpulseZ };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) * 1.2f };
		charPlayAnimation(c, d->bumpAnimation, false, 1);
		c->localTimer = 0;
		b->bumpBounceCounter = 0;
		b->bumpBounceMaxCount = sceneRandomInt(s, "Breakable.StateBumped", (int)d->bumpBounceCount.min, (int)d->bumpBounceCount.max);
		b->bumpBlinkAwayDelay = sceneRandomFloat(s, "Breakable.StateBumped", d->bumpBlinkAwayDelay.min, d->bumpBlinkAwayDelay.max);
		if (d->bumpAnimation[0])
			charPlayAnimation(c, d->bumpAnimation, false, 1);
		break;
	}
	case STEP_TICK:
		if (b->bumpBounceCounter >= b->bumpBounceMaxCount) {
			c->localTimer += dt;
			if (c->localTimer > b->bumpBlinkAwayDelay + d->bumpDisappearDuration)
				despawn(b, s);
			else if (c->localTimer > b->bumpBlinkAwayDelay)
				c->visible = fmod((double)c->localTimer, (double)gSettings.deathBlinkInterval * 2.0) < (double)gSettings.deathBlinkInterval;
		} else if (collidedOnZ(c)) {
			b->bumpBounceCounter++;
			float m = fabsf(d->bumpBounceVerticalReboundMultiplierXY);
			float sx = c->speed.x;
			float z = sceneRandomFloat(s, "Breakable.StateBumped", d->bumpBounceVerticalReboundZ.min, d->bumpBounceVerticalReboundZ.max);
			c->speed = (Vec3){ (float)((sx > 0) - (sx < 0)) * fminf(fabsf(sx) * m, d->bumpLaunchImpulseXY * 3.0f), c->speed.y * m,
			                   z / fmaxf((float)b->bumpBounceCounter * d->bumpBounceVerticalReboundExtraFactor, 1) };
			if (fabsf(c->speed.x) < d->bumpBounceVerticalReboundMinSpeedX) {
				int n = (c->speed.x > 0) - (c->speed.x < 0);
				if (n == 0)
					n = !(sceneRandomDouble(s, "Breakable.StateBumped") < 0.5) ? 1 : -1;
				c->speed.x = (float)n * d->bumpBounceVerticalReboundMinSpeedX;
			}
		}
		break;
	}
}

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
		b->bumpCooldown -= dt;
		if (b->bumpCooldown <= 0)
			detectBump(b, s);
		if (!collidedOnZ(c))
			break;
		if (b->destroyOnLanding) {
			// Kill
			if (!(c->state >= BREAKABLE_PRE_DEATH && c->state <= BREAKABLE_POST_DEATH)) {
				c->hp = c->minHP;
				c->pendingHit = (AttackResult){ .valid = true, .result = RESULT_UNAFFECTED, .victim = &c->obj };
				changeState(b, s, BREAKABLE_PRE_DEATH);
			}
		} else if (!b->hasLanded) {
			scenePlaySound(s, D(b)->landingSound); // (LandingSound: survival's falling crates)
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
	// BalloonMiniGame.StateIdle: back to its idle once a hit's animation is over
	if (step == STEP_TICK && b->isBalloon && c->state == BREAKABLE_IDLE) {
		int idle = animFind(c->anim.set, D(b)->idleAnim);
		if (c->anim.anim != idle && c->anim.finished)
			animatorSetAnim(&c->anim, idle);
	}
}

enum { GROUND_DUD_SPAWN = 6 };
enum { TURRET_PRE_ATTACK = 6, TURRET_ATTACK, TURRET_POST_ATTACK };


// BreakableDeactivator.ProcessDeactivation: at its event, its targets are switched off
static void processDeactivation(Breakable* b, Scene* s, int event)
{
	if (D(b)->deactivateCount <= 0 || D(b)->deactivationEvent != event)
		return;
	for (int i = 0; i < D(b)->deactivateCount; i++) {
		SceneObject* o = sceneLevelObject(s, D(b)->deactivateTargets[i].index);
		if (o)
			sceneSetActive(s, o, false);
	}
}

static bool turretHasAnim(const Breakable* b, const char* name) { return name[0] != 0; }

// Turret.StateIdle (after Breakable's): the wait till it pops out (the first after its reset: the initial delay)
static void turretIdle(Breakable* b, Scene* s, int step, float dt)
{
	Character* c = &b->c;
	if (step == STEP_CONSTRUCTOR) {
		b->turretTimer = c->previousState == STATE_NONE ? D(b)->turretAttackInitialDelay : D(b)->turretAttackDelay;
	} else if (step == STEP_TICK) {
		b->turretTimer -= dt;
		if (b->turretTimer <= 0)
			changeState(b, s, TURRET_PRE_ATTACK);
	}
}

static void turretRunState(Breakable* b, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = &b->c;
	__typeof__(D(b)) d = D(b);
	switch (st) {
	case TURRET_PRE_ATTACK:
		if (step == STEP_CONSTRUCTOR && turretHasAnim(b, d->turretPreAttackAnim))
			charPlayAnimation(c, d->turretPreAttackAnim, false, 1);
		else if (step == STEP_TICK && (c->anim.finished || !turretHasAnim(b, d->turretPreAttackAnim)))
			changeState(b, s, TURRET_ATTACK);
		break;
	case TURRET_ATTACK:
		if (step == STEP_CONSTRUCTOR) {
			const AttackStats* a = b->turretAttack;
			if (a && a->cls != ATTACK_CLASS_PROJECTILE) {
				c->currentAttack = a;
				charStartAttack(c, s, a, HOMING_NORMAL, true);
			} else if (a) {
				shootProjectileAttack(b, s, a);
			}
			b->turretTimer = 0; // (no AttackFXPath on the stages ported)
		} else if (step == STEP_TICK) {
			if (c->currentAttack)
				charUpdateAttack(c, s, dt, HOMING_NORMAL);
			if (c->anim.finished)
				changeState(b, s, TURRET_POST_ATTACK);
		}
		break;
	case TURRET_POST_ATTACK:
		if (step == STEP_CONSTRUCTOR && turretHasAnim(b, d->turretPostAttackAnim))
			charPlayAnimation(c, d->turretPostAttackAnim, false, 1);
		else if (step == STEP_TICK && (c->anim.finished || !turretHasAnim(b, d->turretPostAttackAnim)))
			changeState(b, s, BREAKABLE_IDLE);
		break;
	}
}

bool breakableIsShredderClone(const SceneObject* o)
{
	const Breakable* b = (const Breakable*)o;
	return o->kind == OBJ_BREAKABLE && D(b)->isShredderClone;
}

// SuperShredderClone.DeactivateShadowLinkParticles: its sparks on their way fade out
static void cloneDeactivateSparks(Breakable* b, Scene* s)
{
	if (b->cloneIndex < 0)
		return;
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind == OBJ_FIRE_LINK_PARTICLE && o->active && ((FireLinkParticle*)o)->cloneIndex == b->cloneIndex)
			fireLinkParticleDeactivate((FireLinkParticle*)o);
	}
}

void breakableKill(Breakable* b, Scene* s)
{
	Character* c = &b->c;
	if (!(c->state >= BREAKABLE_PRE_DEATH && c->state <= BREAKABLE_POST_DEATH)) {
		c->hp = c->minHP;
		c->pendingHit = (AttackResult){ .valid = true, .result = RESULT_UNAFFECTED, .victim = &c->obj };
		changeState(b, s, BREAKABLE_PRE_DEATH);
	}
	if (D(b)->isShredderClone)
		cloneDeactivateSparks(b, s);
}

void breakableCloneDespawn(Breakable* b, Scene* s)
{
	despawn(b, s);
	cloneDeactivateSparks(b, s);
}

// SuperShredderClone.SpawnShadowLinkParticle: a spark from it to its creator
static void cloneSpawnSpark(Breakable* b, Scene* s)
{
	if (!b->cloneCreator)
		return;
	SceneObject* o = sceneSpawnPooled(s, enemySuperShredderSparkPool(b->cloneCreator), b->c.obj.pos);
	if (!o || o->kind != OBJ_FIRE_LINK_PARTICLE)
		return;
	((FireLinkParticle*)o)->cloneIndex = b->cloneIndex;
	fireLinkParticleThrow((FireLinkParticle*)o, ((SceneObject*)b->cloneCreator)->pos);
}

static bool cloneCreatorGone(const Breakable* b) { return !b->cloneCreator || !enemySuperShredderLinked(b->cloneCreator); }

// SuperShredderClone.StateIdle (after Breakable's): it shoots at a player (at random) now and then, sparks flying to
// its creator, while he's linked; else it's done
static void cloneIdle(Breakable* b, Scene* s, int step, float dt)
{
	Character* c = &b->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (b->cloneCreator)
			b->cloneShootTimer = enemySuperShredderCloneShotDelay(b->cloneCreator) + b->cloneExtraShootDelay;
		break;
	case STEP_TICK: {
		if (cloneCreatorGone(b)) {
			breakableKill(b, s);
			break;
		}
		if (c->anim.finished && strcmp(animatorName(&c->anim), D(b)->idleAnim) != 0)
			charPlayAnimation(c, D(b)->idleAnim, false, 1);
		if (enemySuperShredderSparkDue(b->cloneCreator))
			cloneSpawnSpark(b, s);
		b->cloneShootTimer -= dt;
		if (!(b->cloneShootTimer <= 0))
			break;
		Player* list[SCENE_MAX_PLAYERS];
		int n = 0;
		for (int i = 0; i < s->playerCount; i++) {
			Player* p = s->players[i];
			if (p && p->c.obj.active && !charIsDead(&p->c))
				list[n++] = p;
		}
		Player* t = n > 0 ? list[sceneRandomInt(s, "SuperShredderClone.StateIdle", 0, n - 1)] : NULL;
		Vec3 sp = charProjectileSpawnPosition(c);
		Vec3 dir;
		if (t) {
			Vec3 v = { t->c.obj.pos.x - sp.x, t->c.obj.pos.y - sp.y, t->c.obj.pos.z - sp.z };
			float l2 = v.x * v.x + v.y * v.y + v.z * v.z;
			float inv = l2 != 0 ? 1.0f / (float)sqrt((double)l2) : 0; // (NormalizedOrZero)
			dir = (Vec3){ v.x * inv, v.y * inv, v.z * inv };
		} else {
			float a = sceneRandomFloat(s, "SuperShredderClone.StateIdle", 0, 3.14159274f * 2.0f);
			float dx = (float)cos((double)a), dy = (float)sin((double)a);
			if (fabsf(dx) < 1e-07f)
				dx = 0;
			if (fabsf(dy) < 1e-07f)
				dy = 0;
			dir = (Vec3){ dx, dy, -1 };
		}
		projectileSpawn(s, &c->obj, b->cloneProjectileAttack, sp, dir);
		Range r = enemySuperShredderCloneShotRepeat(b->cloneCreator);
		b->cloneShootTimer = sceneRandomFloat(s, "SuperShredderClone.StateIdle", r.min, r.max);
		charPlayAnimation(c, D(b)->cloneShootAnim, false, 1);
		break;
	}
	}
}

bool breakableIsGroundDud(const SceneObject* o)
{
	const Breakable* b = (const Breakable*)o;
	return o->kind == OBJ_BREAKABLE && D(b)->isGroundDud;
}

// (The dud's blink: the fastest boss health blink, MetalheadGroundDud's own built from the same settings.)

// MetalheadGroundDud.SpawnDeflectedDud: hit, it flies off toward Metalhead (on screen; else any way) as a projectile
static void spawnDeflectedDud(Breakable* b, Scene* s)
{
	Character* c = &b->c;
	fxSpawn(s, D(b)->dudDeflectFXPath, c->obj.pos);
	const SceneObject* mh = NULL;
	for (int i = 0; i < s->objectCount && !mh; i++) {
		const SceneObject* o = s->objects[i];
		if (o->kind == OBJ_ENEMY && o->active && o->visibleOnScreen && enemyIsMetalhead((const struct Enemy*)o))
			mh = o;
	}
	float dx, dy;
	if (mh) {
		dx = mh->pos.x - c->obj.pos.x;
		dy = mh->pos.y - c->obj.pos.y;
		if (dx != 0 || dy != 0) {
			float inv = 1.0f / (float)sqrt((double)(dx * dx + dy * dy));
			dx *= inv;
			dy *= inv;
		}
	} else {
		float a = sceneRandomFloat(s, "MetalheadGroundDud.SpawnDeflectedDud", 0, 3.14159265f * 2.0f);
		dx = (float)cos((double)a);
		dy = (float)sin((double)a);
		if (fabsf(dx) < 1e-07f)
			dx = 0;
		if (fabsf(dy) < 1e-07f)
			dy = 0;
	}
	SceneObject* by = c->currentHit.valid ? attackResultInstigator(&c->currentHit) : NULL;
	projectileSpawn(s, by, b->dudDeflectAttack, (Vec3){ c->obj.pos.x, c->obj.pos.y, c->obj.pos.z + 20 }, (Vec3){ dx, dy, 0 });
}

void breakableDetonate(Breakable* b, Scene* s, bool canDoDamage)
{
	Character* c = &b->c;
	b->wasDetonated = true;
	c->canDoDamage = canDoDamage;
	if (!(c->state >= BREAKABLE_PRE_DEATH && c->state <= BREAKABLE_POST_DEATH)) { // (Kill)
		c->hp = c->minHP;
		c->pendingHit = (AttackResult){ .valid = true, .result = RESULT_UNAFFECTED, .victim = &c->obj };
		changeState(b, s, BREAKABLE_PRE_DEATH);
	}
}


void breakableJustSpawned(Breakable* b, Scene* s)
{
	if (D(b)->isGroundDud || D(b)->isShredderClone) // (SuperShredderClone.JustSpawned: its spawn too)
		charSetState(&b->c, s, GROUND_DUD_SPAWN);
}

// MetalheadGroundDud.StateIdle (after Breakable's): blinking faster near the end, then it goes off
static void groundDudIdle(Breakable* b, Scene* s, int step, float dt)
{
	Character* c = &b->c;
	const FlashAnim* blink = &gBossHealthBlink[2];
	switch (step) {
	case STEP_CONSTRUCTOR:
		b->detonateTimer = 0;
		break;
	case STEP_TICK: {
		float before = b->detonateTimer;
		b->detonateTimer += dt;
		if (b->detonateTimer >= D(b)->dudTimeToDetonate - 1) {
			if (!c->flash.active && (c->flash.anim != blink || c->flash.loop != FLASH_LOOP))
				charStartTintedFlash(c, blink, FLASH_LOOP);
		} else if (fmodf(b->detonateTimer, 0.5f) < fmodf(before, 0.5f) && !c->flash.active) {
			charStartTintedFlash(c, blink, FLASH_PLAY_ONCE);
		}
		if (!c->stateChanged && b->detonateTimer >= D(b)->dudTimeToDetonate)
			breakableDetonate(b, s, true);
		break;
	}
	case STEP_DESTRUCTOR:
		if (c->flash.active && c->flash.anim == blink)
			flashStop(&c->flash);
		break;
	}
}

// Breakable.ProcessShadow: its shadow off at RemoveShadowEvent's death state (drawing only)
static void processShadow(Breakable* b, int event)
{
	if (D(b)->removeShadowEvent == event)
		b->c.shadowVisible = false;
}

static void statePreDeath(Breakable* b, Scene* s, int step, float dt)
{
	if (D(b)->isGroundDud && step == STEP_CONSTRUCTOR && !b->wasDetonated) {
		// (MetalheadGroundDud.StatePreDeath: knocked back, not exploded)
		spawnDeflectedDud(b, s);
		despawn(b, s);
		return;
	}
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
		charStartPreDeath(c, s);
		b->deathInstigator = c->currentHit.valid ? attackResultInstigator(&c->currentHit) : NULL;
		{ // (the player who broke it, or behind the projectile that did: whoever deflected it, else its owner)
			SceneObject* by = b->deathInstigator;
			if (by && by->kind == OBJ_PROJECTILE) {
				const Projectile* pr = (const Projectile*)by;
				by = pr->deflector && pr->deflector->kind == OBJ_PLAYER ? pr->deflector : pr->owner;
			}
			if (by && by->kind == OBJ_PLAYER)
				((Player*)by)->totalDestroyedObjects++;
		}
		processPickup(b, s, BREAKABLE_EVENT_PRE_DEATH);
		processAttackOnDeath(b, s, BREAKABLE_EVENT_PRE_DEATH);
		processAttack2(b, s, BREAKABLE_EVENT_PRE_DEATH);
		processShadow(b, BREAKABLE_EVENT_PRE_DEATH);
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
		processShadow(b, BREAKABLE_EVENT_DEATH);
		charStartDeathFX(&b->c, s); // StartDeath (its effect isn't waited on)
		c->canBeHurt = false;
		if (!D(b)->deathAnimation[0]) {
			if (D(b)->despawnEvent == BREAKABLE_EVENT_DEATH)
				despawn(b, s);
		} else {
			playFlippable(b, D(b)->deathAnimation);
		}
		if (!impulseIsEmpty(D(b)->deathHorizontalImpulse) || D(b)->deathVerticalSpeed != 0) {
			c->speed = (Vec3){ D(b)->deathHorizontalImpulse.speed * (float)charHValue(c), 0, D(b)->deathVerticalSpeed };
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			c->accel = (Vec3){ D(b)->deathHorizontalImpulse.deceleration, 0, charGravityAccel(c) };
		}
		c->localTimer = 0;
		scenePlaySound(s, D(b)->deathSound); // (DeathSound: the exploding barrels' blast)
		if (b->deathInstigator && b->deathInstigator->kind == OBJ_PLAYER)
			statIncrement(STAT_BREAKABLES_DESTROYED, 1);
		if (D(b)->isBalloon) { // BalloonMiniGame.StateDeath: its balloon pops
			char name[32];
			snprintf(name, sizeof(name), "Balloondeath0%d", (int)D(b)->balloonIndex);
			animatorSetAnim(&b->balloon, animFind(b->balloon.set, name));
		}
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
				c->shadowVisible = false; // ToggleShadow(false)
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
		processShadow(b, BREAKABLE_EVENT_POST_DEATH);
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
				b->bumpCooldown = 0.1f;
				changeState(b, s, BREAKABLE_IDLE);
			} else if (c->obj.pos.z < -500) {
				despawn(b, s);
			}
		} else {
			charStopAnimation(c);
			c->shadowVisible = false; // ToggleShadow(false)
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
	case BREAKABLE_IDLE:
		stateIdle(b, s, step, dt);
		if (b->isGroundDud)
			groundDudIdle(b, s, step, dt);
		if (b->isShredderClone)
			cloneIdle(b, s, step, dt);
		if (b->isTurret)
			turretIdle(b, s, step, dt);
		if (b->isMovingTurret && step == STEP_CONSTRUCTOR) { // MovingTurret.StateIdle: on its way
			float sp = D(b)->movementSpeed, ac = D(b)->movementAcceleration;
			c->maxSpeed = (Vec3){ b->movementDir[0] * sp, b->movementDir[1] * sp, 0 };
			c->accel = (Vec3){ fabsf(b->movementDir[0]) * ac, fabsf(b->movementDir[1]) * ac, 0 };
		}
		break;
	case TURRET_ATTACK:
	case TURRET_POST_ATTACK:
		if (D(b)->isTurret)
			turretRunState(b, s, st, step, dt);
		break;
	case GROUND_DUD_SPAWN: // MetalheadGroundDud.StateSpawn (Turret: its pre-attack)
		if (D(b)->isTurret) {
			turretRunState(b, s, st, step, dt);
			break;
		}
		if (D(b)->isShredderClone && step == STEP_TICK) { // (SuperShredderClone.StateSpawn: its creator gone, it's done)
			if (cloneCreatorGone(b)) {
				breakableKill(b, s);
				break;
			}
			if (enemySuperShredderSparkDue(b->cloneCreator))
				cloneSpawnSpark(b, s);
		}
		if (step == STEP_CONSTRUCTOR)
			charPlayAnimation(c, D(b)->dudSpawnAnim, false, 1);
		else if (step == STEP_TICK && c->anim.finished)
			changeState(b, s, BREAKABLE_IDLE);
		break;
	case BREAKABLE_PRE_DEATH:
		statePreDeath(b, s, step, dt);
		if (step == STEP_CONSTRUCTOR && D(b)->isMovingTurret) // (MovingTurret: it stops)
			charResetSpeed(c);
		if (step == STEP_CONSTRUCTOR)
			processDeactivation(b, s, 1); // (BreakableDeathState.PreDeath)
		break;
	case BREAKABLE_DEATH:
		stateDeath(b, s, step, dt);
		if (step == STEP_CONSTRUCTOR)
			processDeactivation(b, s, 2);
		break;
	case BREAKABLE_POST_DEATH:
		statePostDeath(b, s, step, dt);
		if (step == STEP_CONSTRUCTOR)
			processDeactivation(b, s, 3);
		break;
	case BREAKABLE_BUMPED:     stateBumped(b, s, step, dt); break;
	case BREAKABLE_HELD_BY_NPC: // (StateHeldByNPC: idle in its holder's hands)
		if (step == STEP_CONSTRUCTOR)
			charPlayAnimation(c, D(b)->idleAnim, false, 1);
		break;
	default: break;
	}
}

// Breakable.ProcessAttackResult: broken, or just shaken.
static void processAttackResult(Character* c, Scene* s, const AttackResult* r, bool local)
{
	(void)local;
	Breakable* b = B(c);
	if (r->result == RESULT_HURT || r->result == RESULT_KNOCKDOWN || r->result == RESULT_JUGGLE) {
		if (charIsDead(c)) {
			// (message 41, TossBreak, for a thrown enemy breaking it: the stage's challenges)
			const SceneObject* by = r->damage.valid ? r->damage.owner : NULL;
			if (by && by->kind == OBJ_ENEMY && ((const Character*)by)->isThrownByOpponent)
				challengesTossBreak(s, c->obj.name);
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
// NonPlayerCharacter.Hurt; BalloonMiniGame's: only once its minigame has started, playing its hit
static bool hurt(Character* c, Scene* s, const DamageInfo* d)
{
	Breakable* b = B(c);
	if (D(b)->isBalloon && !b->miniGameStarted)
		return false;
	if (!charHurt(c, s, d))
		return false;
	if (D(b)->isBalloon)
		animatorSetAnim(&c->anim, animFind(c->anim.set, "Pumphit"));
	return true;
}

static bool canBeFrozen(const Character* c) { return c->canCurrentlyBeFrozen; }

static void onAnimationEvent(Character* c, Scene* s, const char* event)
{
	// Character's "Shoot": its attack's projectile (a turret's shot)
	Breakable* b = B(c);
	const AttackStats* cur = c->currentAttack;
	bool curShoots = cur && cur->projectileAttack >= 0;
	if (!strcmp(event, "Shoot") && curShoots)
		shootProjectileAttack(b, s, attackAt(s->attacks, cur->projectileAttack));
	// Breakable's: "Shoot" fires AttackOnDeathShoot ones (unless its attack shot already)
	if (!strcmp(event, "Shoot") && !curShoots && b->attackOnDeath && b->attackOnDeath->cls == ATTACK_CLASS_PROJECTILE &&
	    D(b)->attackOnDeathShoot &&
	    ((D(b)->attackEvent == BREAKABLE_EVENT_PRE_DEATH && c->state == BREAKABLE_PRE_DEATH) ||
	     (D(b)->attackEvent == BREAKABLE_EVENT_DEATH && c->state == BREAKABLE_DEATH) ||
	     (D(b)->attackEvent == BREAKABLE_EVENT_POST_DEATH && c->state == BREAKABLE_POST_DEATH)))
		shootProjectileAttack(b, s, b->attackOnDeath);
}

// MetalheadGroundDud.ShouldIgnoreAttack: Metalhead's, its missiles' and the other duds' attacks pass through
bool breakableIgnoresDamage(const Character* c, const DamageInfo* d)
{
	if (!breakableIsGroundDud(&c->obj) || !d->owner)
		return false;
	const SceneObject* o = d->owner;
	return (o->kind == OBJ_PROJECTILE && ((const Projectile*)o)->data->projClass == PROJ_CLASS_METALHEAD_MISSILE) ||
	       breakableIsGroundDud(o) || (o->kind == OBJ_ENEMY && enemyIsMetalhead((const struct Enemy*)o));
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
	// MovingTurret.Reset (before the rest): its way, down-left or right, or up
	if (D(b)->isMovingTurret && D(b)->movementBoundsY.max - D(b)->movementBoundsY.min > 0) {
		float k = (float)sin(0.7853981852531433);
		b->movementDir[0] = -k;
		b->movementDir[1] = k;
		if (D(b)->movementLeft)
			b->movementDir[0] = -b->movementDir[0];
		if (D(b)->movementInitialUp) {
			b->movementDir[1] = -b->movementDir[1];
			b->movementDir[0] = -b->movementDir[0];
		}
	}
	charReset(c, s);
	c->shadowVisible = D(b)->hasShadow; // (Character.Reset: _shadow.Visible = HasShadow, a class's)
	b->deathInstigator = NULL;
	if (D(b)->isPlayfield) {
		c->collisionType = COL_PLAYFIELD | COL_BREAKABLE; // (a wall: the bodies run into it)
		c->collisionMask = 0;
	} else {
		c->collisionType = COL_BREAKABLE;
		c->collisionMask = COL_PLAYFIELD;
	}
	bool g = D(b)->useGravity;
	c->accel = (Vec3){ 0, 0, g ? charGravityAccel(c) : 0 };
	c->maxSpeed = (Vec3){ 0, 0, g ? charGravityMax(c) : 0 };
	c->speed = (Vec3){ 0, 0, 0 };
	c->animOffset = (Vec3){ D(b)->manualAnimationOffset[0], D(b)->manualAnimationOffset[1], D(b)->manualAnimationOffset[2] };
	b->bumpBounceCounter = b->bumpBounceMaxCount = 0;
	b->bumpBlinkAwayDelay = 0;
	b->bumpBaseSpeed[0] = b->bumpBaseSpeed[1] = 0;
	b->bumpBounceAngleOffset = 0;
	b->bumpDirection[0] = b->bumpDirection[1] = 0;
	b->bumpCooldown = 0;
	b->destroyOnLanding = false;
	b->hasLanded = false;
	b->pendingStateChange = -1;
	charSetState(c, s, BREAKABLE_IDLE);
	if (D(b)->isTurret) { // Turret.Reset: no conveyor pushes it; idle again
		c->affectedByPassiveSpeed = false;
		charSetState(c, s, BREAKABLE_IDLE);
	}
	if (D(b)->isMovingTurret) { // (MovingTurret.Reset, after: it collides with nothing)
		c->collisionMask = 0;
		c->collisionType = 0;
	}
	b->detonateTimer = 0; // (MetalheadGroundDud.Reset)
	b->wasDetonated = false;
	b->cloneExtraShootDelay = 0; // (SuperShredderClone.Reset)
	b->cloneIndex = -1;
	b->cloneShootTimer = 0;
	if (D(b)->isBalloon) { // BalloonMiniGame.Reset: its balloon idling from a random frame
		char name[32];
		animatorReset(&b->balloon);
		snprintf(name, sizeof(name), "Balloonidle0%d", (int)D(b)->balloonIndex);
		int a = animFind(b->balloon.set, name);
		animatorSetAnim(&b->balloon, a);
		int n = a >= 0 ? (int)b->balloon.set->anims[a].frameCount : 0;
		animatorSetFrame(&b->balloon, sceneRandomInt(s, "BalloonMiniGame.Reset", 0, n - 1));
		b->miniGameStarted = false;
	}
}

static void brkTick(SceneObject* o, Scene* s, float dt)
{
	Breakable* b = B(o);
	if (b->pendingStateChange >= 0) {
		changeState(b, s, (uint8_t)b->pendingStateChange);
		b->pendingStateChange = -1;
	}
	charTick(&b->c, s, dt);
	if (b->isBalloon) // BalloonMiniGame.Tick
		animatorTick(&b->balloon, dt);
}

static void brkPreTick(SceneObject* o, Scene* s) { charPreTick((Character*)o, s); }
static void brkPostTick(SceneObject* o, Scene* s, float dt)
{
	Breakable* b = B(o);
	Character* c = &b->c;
	charPostTick(c, s, dt);
	// MovingTurret.PostTick: past a bound, back the other way
	const LvlBreakableFields* d = D(b);
	if (b->isMovingTurret && d->movementBoundsY.max - d->movementBoundsY.min > 0 && !charIsDead(c) && !charIsFrozen(c) &&
	    ((b->movementDir[1] > 0 && o->pos.y > d->movementBoundsY.max) || (b->movementDir[1] < 0 && o->pos.y < d->movementBoundsY.min))) {
		b->movementDir[1] = -b->movementDir[1];
		b->movementDir[0] = -b->movementDir[0];
		c->maxSpeed = (Vec3){ b->movementDir[0] * d->movementSpeed, b->movementDir[1] * d->movementSpeed, 0 };
		c->accel = (Vec3){ b->movementDir[0] * d->movementAcceleration, b->movementDir[1] * d->movementAcceleration, 0 };
	}
}
static void brkVisibility(SceneObject* o, Scene* s)
{
	Breakable* b = (Breakable*)o;
	Character* c = &b->c;
	charUpdateVisibility(c, s);
	// NonPlayerCharacter.OnMovedOutsideScene: fallen into a pit, it's killed
	if (o->active && o->pos.z <= -128 && !s->justSpawning && !(c->state >= BREAKABLE_PRE_DEATH && c->state <= BREAKABLE_POST_DEATH)) {
		c->hp = c->minHP;
		c->pendingHit = (AttackResult){ .valid = true, .result = RESULT_UNAFFECTED, .victim = &c->obj };
		changeState(b, s, BREAKABLE_PRE_DEATH);
	}
}

// NonPlayerCharacter.LoseFocus
static void brkLoseFocus(SceneObject* o, Scene* s)
{
	if (!o->active)
		return;
	if (charIsDead((Character*)o))
		sceneSetActive(s, o, false);
	else
		brkReset(o, s);
}

static const ObjectVT brkObjVT = {
	.loseFocus = brkLoseFocus,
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
	// (the flags its per-frame code reads, beside its other per-frame fields)
	b->bumpEnabled = data->b.bumpEnabled;
	b->isBalloon = data->b.isBalloon;
	b->isGroundDud = data->b.isGroundDud;
	b->isShredderClone = data->b.isShredderClone;
	b->isTurret = data->b.isTurret;
	b->isMovingTurret = data->b.isMovingTurret;
	charClassFromLevel(&b->cls, &data->cls);
	Character* c = &b->c;
	c->obj.vt = &brkObjVT;
	c->obj.kind = OBJ_BREAKABLE;
	c->obj.name = obj->name;
	c->obj.startActive = obj->startActive;
	c->obj.initialPos = c->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	charInit(c, &breakableVT, &b->cls, set, s);
	c->still = &b->still;
	c->canBePushedBack = false; // Breakable.Init
	c->faceRightOnStart = data->b.faceRightOnStart;
	b->attackOnDeath = attackAt(attacks, data->b.attackOnDeath);
	b->attackOnDeath2 = attackAt(attacks, data->b.attackOnDeath2);
	b->dudDeflectAttack = attackAt(attacks, data->b.dudDeflectAttack);
	b->turretAttack = attackAt(attacks, data->b.turretAttack);
	b->cloneProjectileAttack = attackAt(attacks, data->b.cloneProjectileAttack);
	b->pendingStateChange = -1;
	if (data->b.isBalloon)
		animatorInit(&b->balloon, set);
	if (obj->flags & LVL_OBJ_POOLED) { // (a frog coaster's barrels)
		c->obj.pooled = c->obj.disposed = true;
		c->obj.active = false;
	} else {
		sceneAdd(s, &c->obj);
	}
}

bool breakableIsTurret(const Breakable* b) { return D(b)->isTurret; }
bool breakableIsKO(const Breakable* b) { return charIsDead(&b->c); }
