#include "projectile.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "fx.h"
#include "settings.h"

#define P(c) ((Projectile*)(c))

static bool isThrowable(const Projectile* p) { return p->data->isThrowable; }
static int signOf(float v) { return (v > 0) - (v < 0); }

static void play(Projectile* p, const char* name)
{
	int idx = animFind(p->c.anim.set, name);
	if (idx < 0)
		return;
	animatorSetAnim(&p->c.anim, idx);
}

void projectilePlay(Projectile* p, const char* name) { play(p, name); }

// Throwable: its idle animation, or the "flip" one when facing left.
static void playIdle(Projectile* p)
{
	const char* idle = p->data->idleAnimation;
	if (!idle[0])
		return;
	char name[48];
	snprintf(name, sizeof(name), "%sflip", idle);
	animatorPlay(&p->c.anim, p->c.obj.flipped && animFind(p->c.anim.set, name) >= 0 ? name : idle, false, 1);
}

static void changeState(Projectile* p, Scene* s, uint8_t st) { charChangeState(&p->c, s, st); }

// GameObject2d.Despawn (Actor2d's Active setter takes the body along).
static void despawn(Projectile* p, Scene* s)
{
	charSetBodyEnabled(&p->c, s, false);
	sceneInvalidate(s, &p->c.obj);
	p->c.obj.active = false;
}

// The object a projectile was told to ignore (its objectsToIgnore), or NULL.
const SceneObject* projectileIgnored(const Character* c) { return ((const Projectile*)c)->ignore; }

// Projectile.Kill (its death) or GameObject2d.Despawn, for a boss clearing its shots away.
void projectileKillOrDespawn(Projectile* p, Scene* s, bool kill)
{
	if (kill)
		changeState(p, s, PROJ_DEAD);
	else
		despawn(p, s);
}

// ---- Throwing ----

// Projectile.SelectDirectionalAnimation (the directional variants by throw direction)
static void selectDirectionalAnimation(Projectile* p, Vec3 dir, const char* diagonalUp, const char* diagonalDown,
                                       bool diagonalDownVFlip, const char* verticalUp, const char* verticalDown,
                                       bool verticalDownVFlip, const char* defaultAnim, bool* verticalFlip)
{
	*verticalFlip = false;
	Vec3 t = p->throwDirection;
	if (p->data->isStrictly2D) {
		if (fabsf(dir.z) > 0.55f) {
			if (dir.z > 0 && diagonalUp[0]) {
				play(p, diagonalUp);
				return;
			}
			if (dir.z < 0 && diagonalDown[0]) {
				play(p, diagonalDown);
				*verticalFlip = diagonalDownVFlip;
				return;
			}
		}
	} else if (fabsf(t.x) > 0.3f) {
		if (t.y < 0 && diagonalUp[0]) {
			play(p, diagonalUp);
			return;
		}
		if (t.y > 0 && diagonalDown[0]) {
			play(p, diagonalDown);
			*verticalFlip = diagonalDownVFlip;
			return;
		}
	} else if (fabsf(t.y) > 0.7f) {
		if (t.y < 0 && verticalUp[0]) {
			play(p, verticalUp);
			return;
		}
		if (t.y > 0 && verticalDown[0]) {
			play(p, verticalDown);
			*verticalFlip = verticalDownVFlip;
			return;
		}
	}
	if (defaultAnim[0])
		play(p, defaultAnim);
	else
		animatorSetAnim(&p->c.anim, 0);
	// (PlayReversed for ReverseOnFlip: no projectile on this stage uses it.)
}

// GetChildAttachmentPoint for its trail: its first anchor point (as is, facing its way), just in front of it.
static Vec3 trailChildPosition(const Projectile* p)
{
	const Character* c = &p->c;
	const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
	float ax = 0, ay = 0;
	if (f->anchorCount > 0) {
		const TanmAnchor* a = &c->anim.set->anchors[f->anchorFirst];
		ax = c->obj.flipped ? -a->x : a->x;
		ay = a->y;
	}
	return (Vec3){ c->obj.pos.x + ax, c->obj.pos.y - 0.1f, c->obj.pos.z - ay }; // (Vector2.To3D: (x, 0, -y))
}

static void applyThrowDirection(Projectile* p, Vec3 dir)
{
	const LvlProjectile* d = p->data;
	p->throwDirection = dir;
	bool vflip;
	if (!p->playedPreActive && d->preActiveAnimation[0]) {
		selectDirectionalAnimation(p, dir, d->preActiveDiagonalUpAnimation, d->preActiveDiagonalDownAnimation,
		                           d->preActiveDiagonalDownAnimationVerticalFlip, d->preActiveVerticalUpAnimation,
		                           d->preActiveVerticalDownAnimation, d->preActiveVerticalDownAnimationVerticalFlip,
		                           d->preActiveAnimation, &vflip);
		p->playedPreActive = true;
		p->preActiveTimer = animCurrentDuration(&p->c.anim);
	} else {
		selectDirectionalAnimation(p, dir, d->activeDiagonalUpAnimation, d->activeDiagonalDownAnimation,
		                           d->activeDiagonalDownAnimationVerticalFlip, d->activeVerticalUpAnimation,
		                           d->activeVerticalDownAnimation, d->activeVerticalDownAnimationVerticalFlip,
		                           d->activeAnimation, &vflip);
	}
	bool hflip = false;
	if (d->canFlipHorizontal)
		hflip = p->throwDirection.x < 0;
	if (d->canFlipVertical)
		vflip = (p->throwDirection.z > 0) != vflip; // (a 3D scene)
	p->c.obj.flipped = hflip;
	p->verticalFlipped = vflip;
	if (p->hasTrail) {
		particleFXSetFlipped(&p->trail, hflip);
		particleFXSetPosition(&p->trail, trailChildPosition(p));
		p->trailLinkPrevious = trailChildPosition(p); // ResetLinkPosition
	}
}

// Projectile.GetAttackTarget (with Throwable's AttackTargets)
static int attackTarget(const Projectile* p)
{
	if (isThrowable(p) && p->data->attackTargets != ATTACK_TARGET_NOT_SET)
		return p->data->attackTargets;
	if (p->data->customAttackTarget != ATTACK_TARGET_NOT_SET)
		return p->data->customAttackTarget;
	if (p->currentAttack && p->currentAttack->canFriendlyFire)
		return ATTACK_TARGET_PLAYERS_AND_ENEMIES;
	const SceneObject* o = p->owner;
	if (o && (o->kind == OBJ_PLAYER ||
	          (o->kind == OBJ_PROJECTILE && P(o)->owner && P(o)->owner->kind == OBJ_PLAYER) ||
	          (o->kind == OBJ_ENEMY && ((const Character*)o)->isThrownByOpponent)))
		return ATTACK_TARGET_ENEMIES;
	return ATTACK_TARGET_PLAYERS;
}

static void baseThrow(Projectile* p, Scene* s, SceneObject* owner, const AttackStats* attack, Vec3 acceleration, Vec3 speed,
                      Vec3 maxSpeed)
{
	bool fromMax = attack ? attack->isProjectileDirFromMaxSpeed : true;
	Vec3 dir = { 0, 0, 0 };
	Vec3 v = fromMax ? maxSpeed : speed;
	if (v.x != 0 || v.y != 0 || v.z != 0) {
		float k = 1.0f / (float)sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
		dir = (Vec3){ v.x * k, v.y * k, v.z * k };
	}
	applyThrowDirection(p, dir);
	Character* c = &p->c;
	c->accel = (Vec3){ fabsf(acceleration.x), fabsf(acceleration.y), fabsf(acceleration.z) };
	c->speed = speed;
	c->maxSpeed = maxSpeed;
	p->owner = owner;
	p->currentAttack = attack;
	switch (attackTarget(p)) {
	case ATTACK_TARGET_PLAYERS_AND_ENEMIES: c->collisionType = COL_PLAYER | COL_ENEMY; break;
	case ATTACK_TARGET_ENEMIES:             c->collisionType = COL_PLAYER; break;
	default:                                c->collisionType = COL_ENEMY; break;
	}
	if (attack) {
		c->currentAttackDamage = damageInfoGenerate(attack, &c->obj);
		if (p->data->activateDamageOnDeath || p->data->activateDamageOnPostDeath) {
			damageInfoReset(&c->currentAttackDamage); // NullifyAttack
			c->currentAttackDamage.attackId = 0;
		}
	} else {
		c->currentAttackDamage.valid = false;
	}
	sceneInvalidate(s, &c->obj);
	p->armingDelayTimer = p->data->armingDelay;
}

void projectileThrow(Projectile* p, Scene* s, SceneObject* owner, const AttackStats* attack, Vec3 acceleration, Vec3 speed,
                     Vec3 maxSpeed)
{
	p->ignore = NULL;
	if (p->data->projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK || p->data->projClass == PROJ_CLASS_KARAI_SUPER_FLYING_KICK) {
		// SplinterSuperFlyingKick / KaraiSuperFlyingKick.Throw: remember where it starts (the owner's palette: drawing)
		baseThrow(p, s, owner, attack, acceleration, speed, maxSpeed);
		p->throwStart = p->c.obj.pos;
		return;
	}
	if (isThrowable(p)) {
		if (p->triggeredAttack)
			attack = p->triggeredAttack;
		baseThrow(p, s, owner, attack, acceleration, speed, maxSpeed);
		changeState(p, s, PROJ_IDLE);
	} else {
		baseThrow(p, s, owner, attack, acceleration, speed, maxSpeed);
	}
}

void throwablePickUp(Projectile* p, Scene* s, SceneObject* owner)
{
	p->owner = owner;
	changeState(p, s, THROWABLE_PICKED_UP);
}

void throwableDrop(Projectile* p, Scene* s)
{
	Character* c = &p->c;
	applyThrowDirection(p, (Vec3){ 0, 0, -1 });
	float g = p->data->gravityFactor;
	c->speed = (Vec3){ 0, 0, 0 };
	c->maxSpeed = (Vec3){ 0, 0, gSettings.gravityMaxSpeed * g };
	c->accel = (Vec3){ 0, 0, gSettings.gravityAcceleration * g };
	c->collisionType = 0;
	c->collisionMask = COL_PLAYFIELD;
	p->currentAttack = NULL;
	c->currentAttackDamage.valid = false;
	sceneInvalidate(s, &c->obj);
	changeState(p, s, THROWABLE_DROPPED);
}

Projectile* projectileSpawn(Scene* s, SceneObject* owner, const AttackStats* attack, Vec3 pos, Vec3 dir)
{
	if (!attack || !attack->projectilePath[0])
		return NULL;
	int pool = -1;
	for (int i = 0; i < s->poolCount && pool < 0; i++)
		if (!strcmp(s->pools[i].key, attack->projectilePath))
			pool = i;
	Projectile* p = (Projectile*)sceneSpawnPooled(s, pool, pos);
	if (!p)
		return NULL;
	Vec3 a = { attack->projAcceleration[0] * fabsf(dir.x), attack->projAcceleration[1] * fabsf(dir.y),
	           attack->projAcceleration[2] * fabsf(dir.z) };
	Vec3 v = { attack->projSpeed[0] * dir.x, attack->projSpeed[1] * dir.y, attack->projSpeed[2] * dir.z };
	Vec3 m = { attack->projMaxSpeed[0] * dir.x, attack->projMaxSpeed[1] * dir.y, attack->projMaxSpeed[2] * dir.z };
	if (attack->applyGameGravityAndMaxSpeed) {
		a.z = gSettings.gravityAcceleration;
		m.z = gSettings.gravityMaxSpeed;
	}
	projectileThrow(p, s, owner, attack, a, v, m);
	// (Userdata: the shooter's animation number, unused by this stage's projectiles.)
	return p;
}

bool projectileIsBlockingWave(const Projectile* p)
{
	// CanBlockWaveCompletion: only on auto-scrolling stages.
	(void)p;
	return false;
}

// ---- Hits ----

// RigidBody.HasCollidedWithPlayfieldOn*: a correction on the axis, not just from the speed pushing into it.
static bool collidedOn(const Character* c, float correction, float maxSpeed, float speed, float moved)
{
	if (correction == 0)
		return false;
	if ((correction > 0) != (maxSpeed < 0))
		return speed != moved;
	return true;
}

static bool collidedX(const Character* c)
{
	return collidedOn(c, c->col.correction.x, c->maxSpeed.x, c->speed.x, c->obj.pos.x - c->previousPos.x);
}
static bool collidedY(const Character* c)
{
	return collidedOn(c, c->col.correction.y, c->maxSpeed.y, c->speed.y, c->obj.pos.y - c->previousPos.y);
}
static bool collidedZ(const Character* c)
{
	return collidedOn(c, c->col.correction.z, c->maxSpeed.z, c->speed.z, c->obj.pos.z - c->previousPos.z);
}

// Projectile.GetAttackBoxDefaultType
uint16_t projectileAttackBoxType(const Character* c)
{
	const Projectile* p = (const Projectile*)c;
	if (c->collisionType == COL_PLAYER)
		return p->wasDeflected ? (COL_PLAYER | COL_BREAKABLE) : (COL_ENEMY | COL_BREAKABLE);
	if (c->collisionType == COL_ENEMY)
		return p->wasDeflected ? (COL_ENEMY | COL_BREAKABLE) : (COL_PLAYER | COL_BREAKABLE);
	if (c->collisionType & (COL_PLAYER | COL_ENEMY))
		return COL_PLAYER | COL_ENEMY | COL_BREAKABLE;
	return 0;
}

static bool pushedAgainstBreakableWhileHittingThem(const Projectile* p)
{
	const SceneObject* o = p->c.pushedAgainst;
	if (!o || !(projectileAttackBoxType(&p->c) & COL_BREAKABLE))
		return false;
	return false; // (no breakable bodies yet: a bumper is no breakable)
}

static void onHitWall(Projectile* p, Scene* s, bool hasHitGround)
{
	Character* c = &p->c;
	if (p->data->projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK)
		play(p, "SpecialflyingkickTeleportOut"); // (then Projectile's)
	// Throwable: a heavy landing shakes the camera.
	if (isThrowable(p) && p->data->canCameraShakeOnImpact && c->maxSpeed.z != 0)
		sceneCameraShake(s, 2, 2, 1);
	if (!c->obj.active || c->state == PROJ_DEAD)
		return;
	p->isDeathByGroundHit = hasHitGround;
	if (c->obj.visibleOnScreen)
		scenePlaySound(s, p->data->hitWallSound);
	if (p->bounceCounter < p->bounceTotal) {
		const float k = 0.7f, f = 1.2f, minSpeed = 30;
		Vec3 v = c->speed;
		if (collidedX(c))
			v.x *= -k;
		if (collidedY(c))
			v.y *= -k;
		if (collidedZ(c)) {
			v.z *= -k;
			v.x *= f;
			v.y *= f;
			if (fabsf(v.x) < minSpeed) {
				int n = signOf(c->speed.x);
				if (n == 0)
					n = !(sceneRandomDouble(s, "Projectile.OnHitWall") < 0.5) ? 1 : -1;
				v.x = (float)n * minSpeed;
			}
			if (fabsf(v.y) < minSpeed) {
				int n = signOf(c->speed.y);
				if (n == 0)
					n = !(sceneRandomDouble(s, "Projectile.OnHitWall") < 0.5) ? 1 : -1;
				v.y = (float)n * minSpeed;
			}
		}
		p->bounceCounter++;
		projectileThrow(p, s, p->owner, p->currentAttack, c->accel, v, c->maxSpeed);
	} else {
		changeState(p, s, PROJ_DEAD);
	}
}

// Projectile.OnAttackOutcome
void projectileOnAttackOutcome(Character* c, Scene* s, const AttackResult* r)
{
	Projectile* p = P(c);
	if (attackResultDidDamage(r) && c->obj.active) {
		// OnHitTarget, and its message (25) to the owner
		if (c->state != PROJ_DEAD && p->data->dieOnHitTarget)
			changeState(p, s, PROJ_DEAD);
		if (p->owner && p->owner->kind == OBJ_PLAYER) {
			extern void playerOnProjectileHit(struct Player * pl, Projectile * proj, const AttackResult* r);
			playerOnProjectileHit((struct Player*)p->owner, p, r);
		}
	}
	attackResultSpawnHitFX(s, r);
}

// ---- States ----

static void stateIdle(Projectile* p, Scene* s, int step, float dt)
{
	if (step != STEP_TICK)
		return;
	Character* c = &p->c;
	const LvlProjectile* d = p->data;
	if (p->hasTrail) {
		// The trail points back the way it flies.
		Vec3 v = { c->obj.flipped ? -c->speed.x : c->speed.x, c->speed.y, c->speed.z };
		float dir = (float)atan2((double)v.y, (double)v.x);
		const float twoPi = 3.14159265358979323846f * 2.0f;
		if (fabsf(dir - twoPi) < 1.401298e-45f)
			dir = 0;
		if (dir < 0)
			dir = twoPi + dir;
		float tilt = 0;
		if (v.x != 0 || v.y != 0 || v.z != 0) {
			float len = (float)sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
			float q = -v.z / len;
			q = q < -1 ? -1 : q > 1 ? 1 : q;
			tilt = (float)acos((double)q) - 3.14159265358979323846f / 2.0f;
			if (fabsf(tilt) < 1e-07f)
				tilt = 0;
		}
		particleFXSetAngleOffset(&p->trail, (AnglePair){ dir + 3.14159265358979323846f, 0.0f - tilt });
		if (!p->trailStarted) {
			particleFXStartEmitters(&p->trail);
			p->trailStarted = true;
		}
	}
	if (p->preActiveTimer > 0) {
		p->preActiveTimer -= dt;
		if (p->preActiveTimer <= 0)
			applyThrowDirection(p, p->throwDirection);
	}
	p->timeAlive += dt;
	if (d->dieOnTimeLimit && p->timeAlive >= d->timeLimit) {
		changeState(p, s, PROJ_DEAD); // OnTimeLimit
		return;
	}
	if (d->changeAnimDynamically) {
		Vec3 v = c->speed;
		float l2 = v.x * v.x + v.y * v.y + v.z * v.z;
		if (!(fabsf(l2) <= 0.01f)) {
			float k = 1.0f / (float)sqrt((double)l2);
			Vec3 dir = { v.x * k, v.y * k, v.z * k };
			bool vflip;
			if (p->playedPreActive || !d->preActiveAnimation[0])
				selectDirectionalAnimation(p, dir, d->activeDiagonalUpAnimation, d->activeDiagonalDownAnimation,
				                           d->activeDiagonalDownAnimationVerticalFlip, d->activeVerticalUpAnimation,
				                           d->activeVerticalDownAnimation, d->activeVerticalDownAnimationVerticalFlip,
				                           d->activeAnimation, &vflip);
			else
				selectDirectionalAnimation(p, dir, d->preActiveDiagonalUpAnimation, d->preActiveDiagonalDownAnimation,
				                           d->preActiveDiagonalDownAnimationVerticalFlip, d->preActiveVerticalUpAnimation,
				                           d->preActiveVerticalDownAnimation, d->preActiveVerticalDownAnimationVerticalFlip,
				                           d->preActiveAnimation, &vflip);
			bool hflip = false;
			if (d->canFlipHorizontal)
				hflip = dir.x < 0;
			c->obj.flipped = hflip;
			p->verticalFlipped = vflip;
		}
	}
	bool ground = d->canHitWallOnZ && collidedZ(c) && signOf(c->speed.z) == signOf(c->col.correction.z);
	bool wall = (d->canHitWallOnX && collidedX(c) && signOf(c->speed.x) == -signOf(c->col.correction.x)) ||
	            (d->canHitWallOnY && collidedY(c) && signOf(c->speed.y) == -signOf(c->col.correction.y));
	if ((wall || ground) && !pushedAgainstBreakableWhileHittingThem(p))
		onHitWall(p, s, ground);
}

// SplinterSuperFlyingKick.StateIdle / KaraiSuperFlyingKick.StateIdle (after Projectile's): the clone teleports in,
// runs, and teleports out after a distance (Splinter's); the lightning lasts its animation (Karai's).
static void stateIdleSubclass(Projectile* p, Scene* s, int step)
{
	if (step != STEP_TICK)
		return;
	Character* c = &p->c;
	if (p->data->projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK) {
		if (c->anim.finished) {
			if (charAnimIs(c, "SpecialflyingkickTeleportIn"))
				play(p, "SpecialflyingkickLoop");
			else if (charAnimIs(c, "SpecialflyingkickTeleportOut"))
				changeState(p, s, PROJ_DEAD);
		} else if (fabsf(c->obj.pos.x - p->throwStart.x) >= p->data->maxDistance && !charAnimIs(c, "SpecialflyingkickTeleportOut")) {
			play(p, "SpecialflyingkickTeleportOut");
		}
	} else if (p->data->projClass == PROJ_CLASS_KARAI_SUPER_FLYING_KICK) {
		if (c->anim.finished)
			changeState(p, s, PROJ_DEAD);
	}
}

// Their StateDead: gone half a second later (no death animation or effects).
static void stateDeadSubclass(Projectile* p, Scene* s, int step, float dt)
{
	switch (step) {
	case STEP_CONSTRUCTOR:
		// (Splinter's stops its trail particles: none here.)
		p->deathTimer = 0.5f;
		break;
	case STEP_TICK:
		p->deathTimer -= dt;
		if (p->deathTimer <= 0)
			despawn(p, s);
		break;
	}
}

static const char* currentDeathAnimation(const Projectile* p)
{
	return !p->isDeathByGroundHit || !p->data->deathGroundAnimation[0] ? p->data->deathAnimation : p->data->deathGroundAnimation;
}

static void stateDead(Projectile* p, Scene* s, int step, float dt)
{
	Character* c = &p->c;
	const LvlProjectile* d = p->data;
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (p->hasTrail)
			particleFXStopEmitters(&p->trail);
		if (isThrowable(p))
			p->warningMarkerVisible = false;
		if (d->nullifyDamageOnDeath && c->currentAttackDamage.valid) {
			damageInfoReset(&c->currentAttackDamage);
			c->currentAttackDamage.attackId = 0;
		}
		if (!d->nullifyDamageOnDeath && d->activateDamageOnDeath && p->currentAttack && c->currentAttackDamage.valid &&
		    c->currentAttackDamage.attackId == 0) {
			damageInfoRefresh(&c->currentAttackDamage, false);
			sceneInvalidate(s, &c->obj);
		}
		charResetSpeed(c);
		if (!p->deathFX && d->deathParticleFXPath[0])
			p->deathFX = sceneSpawnByPath(s, d->deathParticleFXPath, c->obj.pos);
		scenePlaySound(s, d->deathSound);
		p->hasPlayedPostDeathSound = false;
		if (!currentDeathAnimation(p)[0])
			c->visible = false;
		else
			play(p, currentDeathAnimation(p));
		if (d->stopAnimationForBlinkOnDeath && d->blinkOnDeath)
			c->anim.paused = true;
		p->hasPlayedPostDeathSound = false;
		p->deathTimer = 0;
		break;
	case STEP_TICK: {
		const char* death = currentDeathAnimation(p);
		if (d->blinkOnDeath) {
			if (!d->waitForAnimationFinishForBlinkOnDeath || c->anim.finished) {
				c->visible = fmod((double)p->deathTimer, (double)gSettings.deathBlinkInterval * 2.0) <
				             (double)gSettings.deathBlinkInterval;
				p->deathTimer += dt;
				if (p->deathTimer > gSettings.deathBlinkDuration)
					p->deathComplete = true;
			}
		} else {
			p->deathTimer += dt;
			int deathId = death[0] ? animFind(c->anim.set, death) : -1;
			int postId = d->postDeathAnimation[0] ? animFind(c->anim.set, d->postDeathAnimation) : -1;
			if (!death[0] || c->anim.anim == deathId) {
				if (!death[0] || (d->deathAnimationDuration <= 0 && c->anim.finished) ||
				    (d->deathAnimationDuration > 0 && p->deathTimer >= d->deathAnimationDuration)) {
					if (!p->postDeathFX && d->postDeathParticleFXPath[0])
						p->postDeathFX = sceneSpawnByPath(s, d->postDeathParticleFXPath, c->obj.pos);
					if (!p->hasPlayedPostDeathSound) {
						scenePlaySound(s, d->postDeathSound);
						p->hasPlayedPostDeathSound = true;
					}
					p->hasPlayedPostDeathSound = true;
					if (!d->nullifyDamageOnDeath && d->activateDamageOnPostDeath && p->currentAttack &&
					    c->currentAttackDamage.valid && c->currentAttackDamage.attackId == 0) {
						damageInfoRefresh(&c->currentAttackDamage, false);
						sceneInvalidate(s, &c->obj);
					}
					if (d->postDeathAnimation[0])
						play(p, d->postDeathAnimation);
					else
						p->deathComplete = true;
				}
			} else if ((d->postDeathAnimation[0] || c->anim.anim == postId) && c->anim.finished) {
				p->deathComplete = true;
			}
		}
		if (p->deathComplete) {
			animatorStop(&c->anim);
			if ((!p->deathFX || !p->deathFX->active) && (!p->postDeathFX || !p->postDeathFX->active))
				despawn(p, s);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		p->deathFX = p->postDeathFX = NULL;
		break;
	}
}

static void onActivationReady(Projectile* p, Scene* s)
{
	if (p->data->warningAnimation[0] || p->data->showWarningMarker) {
		changeState(p, s, THROWABLE_WARNING);
	} else {
		float g = p->data->gravityFactor;
		projectileThrow(p, s, &p->c.obj, p->triggeredAttack, (Vec3){ 0, 0, gSettings.gravityAcceleration * g },
		                (Vec3){ 0, 0, 0 }, (Vec3){ 0, 0, gSettings.gravityMaxSpeed * g });
	}
}

static void runState(Character* ch, Scene* s, uint8_t st, int step, float dt)
{
	Projectile* p = P(ch);
	Character* c = &p->c;
	const LvlProjectile* d = p->data;
	switch (st) {
	case PROJ_IDLE:
		stateIdle(p, s, step, dt);
		stateIdleSubclass(p, s, step);
		break;
	case PROJ_DEAD:
		if (d->projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK || d->projClass == PROJ_CLASS_KARAI_SUPER_FLYING_KICK)
			stateDeadSubclass(p, s, step, dt);
		else
			stateDead(p, s, step, dt);
		break;
	case THROWABLE_PICKED_UP:
		if (step == STEP_CONSTRUCTOR)
			playIdle(p);
		break;
	case THROWABLE_DROPPED:
		if (step == STEP_CONSTRUCTOR) {
			p->bounceCounter = 0;
			p->bounceTotal = sceneRandomInt(s, "Throwable.StateDropped", (int)d->bounceCount.min, (int)d->bounceCount.max);
			playIdle(p);
		} else if (step == STEP_TICK) {
			if (d->canHitWallOnZ && collidedZ(c) && signOf(c->speed.z) == signOf(c->col.correction.z) &&
			    !pushedAgainstBreakableWhileHittingThem(p)) {
				if (d->breakOnDrop)
					onHitWall(p, s, true);
				else
					changeState(p, s, THROWABLE_LANDED);
			}
		}
		break;
	case THROWABLE_LANDED:
		if (step == STEP_CONSTRUCTOR) {
			c->speed = (Vec3){ 0, 0, 0 };
			playIdle(p);
		}
		break;
	case THROWABLE_WARNING:
		if (step == STEP_CONSTRUCTOR) {
			c->localTimer = 0;
			if (d->warningAnimation[0])
				play(p, d->warningAnimation);
			if (!d->warningAnimation[0] && !d->visibleWhenWaiting)
				animatorStop(&c->anim);
			p->warningMarkerVisible = d->showWarningMarker;
			// (Auto-scrolling stages move the drop ahead; this one doesn't scroll.)
		} else if (step == STEP_TICK) {
			c->localTimer += dt;
			if ((d->warningAnimation[0] && c->anim.finished) || (!d->warningAnimation[0] && c->localTimer >= 0.7f)) {
				float g = d->gravityFactor;
				projectileThrow(p, s, p->trigger, p->triggeredAttack, (Vec3){ 0, 0, gSettings.gravityAcceleration * g },
				                (Vec3){ 0, 0, 0 }, (Vec3){ 0, 0, gSettings.gravityMaxSpeed * g });
			}
		} else if (step == STEP_DESTRUCTOR) {
			animatorResume(&c->anim);
		}
		break;
	case THROWABLE_WAITING_FOR_ACTIVATION_DELAY:
		if (step == STEP_CONSTRUCTOR) {
			c->localTimer = 0;
			if (!d->visibleWhenWaiting)
				animatorStop(&c->anim);
		} else if (step == STEP_TICK) {
			c->localTimer += dt;
			if (c->localTimer >= d->classActivationDelay + d->extraActivationDelay)
				onActivationReady(p, s);
		} else if (step == STEP_DESTRUCTOR) {
			animatorResume(&c->anim);
		}
		break;
	case THROWABLE_WAITING_FOR_TRIGGER:
		if (step == STEP_CONSTRUCTOR) {
			charResetSpeed(c);
			playIdle(p);
			if (!d->visibleWhenWaiting)
				animatorStop(&c->anim);
		} else if (step == STEP_DESTRUCTOR) {
			animatorResume(&c->anim);
		}
		break;
	}
}

// ---- Object ----

static bool canCurrentlyDoDamage(const Character* c) { return P(c)->armingDelayTimer <= 0; }

static bool onCollision(Character* c, SceneObject* other)
{
	(void)c;
	return !(other->kind == OBJ_BUMPER && ((Bumper*)other)->permitProjectiles);
}

static const CharacterVT projectileVT = {
	.runState = runState,
	.canCurrentlyDoDamage = canCurrentlyDoDamage,
	.onCollision = onCollision,
};

static void projReset(SceneObject* o, Scene* s)
{
	Projectile* p = P(o);
	Character* c = &p->c;
	const LvlProjectile* d = p->data;
	// GameObject2d, AnimatedGameObject, Actor2d
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = c->previousPos = o->initialPos;
	animatorReset(&c->anim);
	c->visible = true;
	c->timeOffGround = 0;
	o->flipped = !d->faceRightOnStart;
	if (d->projClass != PROJ_CLASS_BASE) { // (their Freezable.Reset)
		charStopFreeze(c);
		c->freezeIgnoreTimer = 0;
	}
	charResetSpeed(c);
	c->col = (CollisionResult){ 0 };
	c->pushedAgainst = NULL;
	charSetBodyEnabled(c, s, o->startActive);
	c->displacementEnabled = true;
	// Projectile
	c->collisionMask = COL_PLAYFIELD | COL_PLAYER | COL_ENEMY | COL_PROJECTILE | COL_BREAKABLE;
	if (!d->canCollideWithTiles)
		c->collisionMask &= (uint16_t)~COL_PLAYFIELD;
	c->collideWithBoundaryX = c->collideWithBoundaryY = false;
	p->offscreenTimer = p->armingDelayTimer = 0;
	p->isDeathByGroundHit = false;
	p->timeAlive = 0;
	p->deathComplete = false;
	p->deathTimer = 0;
	p->currentAttack = NULL;
	c->currentAttackDamage.valid = false;
	p->wasDeflected = false;
	p->bounceCounter = 0;
	p->bounceTotal = sceneRandomInt(s, "Projectile.Reset", (int)d->bounceCount.min, (int)d->bounceCount.max);
	p->playedPreActive = false;
	p->preActiveTimer = 0;
	p->deathFX = p->postDeathFX = NULL;
	if (p->hasTrail) {
		particleFXOwnedReset(&p->trail, trailChildPosition(p));
		particleFXStopEmitters(&p->trail);
		p->trailLinkPrevious = trailChildPosition(p); // Link = this
	}
	p->trailStarted = false;
	p->owner = NULL;
	p->throwDirection = (Vec3){ 0, 0, 0 };
	charSetState(c, s, PROJ_IDLE);
	// Throwable
	if (isThrowable(p)) {
		p->warningMarkerVisible = false;
		p->trigger = NULL;
		if (!o->startActive)
			charSetState(c, s, THROWABLE_WAITING_FOR_TRIGGER);
	}
}

static void projTick(SceneObject* o, Scene* s, float dt)
{
	Projectile* p = P(o);
	Character* c = &p->c;
	// AnimatedGameObject.Tick, then Actor2d's state
	animatorTick(&c->anim, dt);
	charRunState(c, s, STEP_TICK, dt);
	if (p->hasTrail)
		particleFXOwnedTick(&p->trail, dt); // (Projectile.Tick, even if it just went)
	if (!o->active)
		return;
	// Projectile.Tick: off screen and moving away from the screen's centre for a moment, it's gone.
	const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
	if (o->visibleOnScreen || f->rectW <= 1) {
		p->offscreenTimer = 0;
	} else {
		float cx = s->camera->x + CAMERA_FRAME_W / 2.0f, cy = s->camera->y + CAMERA_FRAME_H / 2.0f;
		Vec3 v = { cx - o->pos.x, 0.0f - o->pos.y, -cy - o->pos.z }; // CenterPos.To3D() - Position
		float l = (float)sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
		if (l > 0)
			v = (Vec3){ v.x / l, v.y / l, v.z / l };
		Vec3 sp = c->speed;
		float ls = (float)sqrt((double)(sp.x * sp.x + sp.y * sp.y + sp.z * sp.z));
		if (ls > 0)
			sp = (Vec3){ sp.x / ls, sp.y / ls, sp.z / ls };
		float dot = sp.x * v.x + sp.y * v.y + sp.z * v.z;
		bool droppingAbove = p->data->canBeAboveScreenWhileDropping && c->maxSpeed.z < 0 && o->pos.y - o->pos.z < cy;
		if (dot >= 0 || droppingAbove) {
			p->offscreenTimer = 0;
		} else {
			p->offscreenTimer += dt;
			if (p->offscreenTimer >= p->data->minimumOffScreenTimeBeforeDestroying) {
				despawn(p, s);
				p->offscreenTimer = 0;
			}
		}
	}
	if (p->armingDelayTimer > 0)
		p->armingDelayTimer -= dt;
	if (p->data->projClass != PROJ_CLASS_BASE)
		charTickFreezable(c, dt); // (their Freezable, after Projectile's tick)
}

static void projPostTick(SceneObject* o, Scene* s, float dt)
{
	charRunState((Character*)o, s, STEP_POSTTICK, dt);
	// GameObject2d.UpdateLink: its trail moves as much as it did.
	Projectile* p = P(o);
	if (p->hasTrail && o->active) {
		Vec3 cp = trailChildPosition(p);
		Vec3 t = p->trail.obj.pos;
		particleFXSetPosition(&p->trail, (Vec3){ t.x + (cp.x - p->trailLinkPrevious.x), t.y + (cp.y - p->trailLinkPrevious.y),
		                                         t.z + (cp.z - p->trailLinkPrevious.z) });
		p->trailLinkPrevious = cp;
	}
}

static void projVisibility(SceneObject* o, Scene* s)
{
	Projectile* p = P(o);
	charUpdateVisibility(&p->c, s);
	// OnMovedOutsideScene: entirely off the stage after its first second, it's gone.
	const TanmFrame* f = &p->c.anim.set->frames[animatorFrame(&p->c.anim)];
	if (f->rectW <= 0 || !p->data->dieOnOutsideScene || p->timeAlive < 1)
		return;
	int x = f->rectX, w = f->rectW;
	if (o->flipped)
		x = -w - x;
	x += (int)o->pos.x;
	int y = f->rectY + (int)(o->pos.y - o->pos.z), h = f->rectH;
	int lw = s->map->width * s->map->tileSize, lh = s->map->height * s->map->tileSize;
	if (!(x < lw && 0 < x + w && y < lh && 0 < y + h))
		despawn(p, s);
}

void throwableOnTriggerSetup(Projectile* p, Scene* s)
{
	charSetState(&p->c, s, THROWABLE_WAITING_FOR_TRIGGER);
}

void throwableOnTriggered(Projectile* p, Scene* s, SceneObject* trigger)
{
	if (p->c.state != THROWABLE_WAITING_FOR_TRIGGER)
		return;
	p->trigger = trigger;
	if (p->data->classActivationDelay + p->data->extraActivationDelay >= 0)
		changeState(p, s, THROWABLE_WAITING_FOR_ACTIVATION_DELAY);
	else
		onActivationReady(p, s);
}

static void projMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	(void)param;
	Projectile* p = P(o);
	if (!isThrowable(p))
		return;
	if (message == MSG_WAVE_RESET)
		throwableOnTriggerSetup(p, s);
	else if (message == MSG_WAVE_START)
		throwableOnTriggered(p, s, sender);
}

static const ObjectVT projObjVT = {
	.reset = projReset,
	.tick = projTick,
	.postTick = projPostTick,
	.updateVisibility = projVisibility,
	.message = projMessage,
};

void projectileFree(Projectile* p)
{
	if (p->hasTrail)
		particleFXFree(&p->trail);
}

void projectileInit(Projectile* p, const LvlProjectile* data, const LvlObject* obj, const AnimSet* set,
                    const AttackList* attacks, const ParticleLibrary* particles, Scene* s)
{
	memset(p, 0, sizeof(*p));
	p->data = data;
	p->cls.collisionBox = (BodyBox){ data->collisionBox.x, data->collisionBox.y, data->collisionBox.w, data->collisionBox.h };
	p->cls.vulnerabilityBoxDepth = data->vulnerabilityBoxDepth;
	p->cls.maxHP = 1;
	p->cls.pushbackSpeedFactor = 1;
	Character* c = &p->c;
	c->obj.vt = &projObjVT;
	c->obj.kind = OBJ_PROJECTILE;
	c->obj.name = obj->name;
	c->obj.startActive = obj->startActive;
	c->obj.initialPos = c->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	charInit(c, &projectileVT, &p->cls, set, s);
	c->canPushbackBeMirrored = false; // (not an IPushback)
	c->canDoDamage = true;
	c->visible = true;
	p->triggeredAttack = attackAt(attacks, data->triggeredAttack);
	if (data->trailProject >= 0 && particles) {
		particleFXInitOwned(&p->trail, data->trailProject, particles, s);
		p->hasTrail = p->trail.systemCount > 0;
	}
	if (obj->flags & LVL_OBJ_POOLED) {
		c->obj.pooled = c->obj.disposed = true;
		c->obj.active = false;
	} else {
		sceneAdd(s, &c->obj);
	}
}
