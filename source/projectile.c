#include "projectile.h"
#include "autoscroll.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "achievements.h"
#include "camblock.h"
#include "enemy.h"
#include "fx.h"
#include "player.h"
#include "settings.h"

#define P(c) ((Projectile*)(c))

static const AnimSet* gWarningSet; // (the Throwables' warning markers': HUD\Warning)

void projectileSetWarningSet(const AnimSet* set) { gWarningSet = set; }

static bool isThrowable(const Projectile* p) { return p->data->isThrowable; }
static int signOf(float v) { return (v > 0) - (v < 0); }

static void play(Projectile* p, const char* name)
{
	int idx = animFind(p->c.anim.set, name);
	if (idx < 0)
		return;
	animatorSetAnim(&p->c.anim, idx);
}

// Character.PlayAnimation where the game's projectile code calls it (Projectile has none of its own): the "flip" one
// facing left, and the same animation again plays from its start (AnimatedGameObject.PlayAnimation: Replay)
static void playAnimation(Projectile* p, const char* name)
{
	if (animFind(p->c.anim.set, name) < 0)
		return;
	charPlayAnimationBase(&p->c, name, false, 1);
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
static bool isMissile(const Projectile* p) { return p->data->projClass == PROJ_CLASS_METALHEAD_MISSILE; }
static bool isCDMissile(const Projectile* p) { return p->data->projClass == PROJ_CLASS_CHROME_DOME_MISSILE; }

// GameObject2d.Despawn of a missile's target marker
static void despawnTargetFX(Projectile* p, Scene* s)
{
	if (p->mhTargetFX) {
		p->mhTargetFX->obj.active = false;
		sceneInvalidate(s, &p->mhTargetFX->obj);
	}
	p->mhTargetFX = NULL;
}

static void despawn(Projectile* p, Scene* s)
{
	if (isMissile(p)) // (MetalheadMissile.Despawn: its marker with it)
		despawnTargetFX(p, s);
	charSetBodyEnabled(&p->c, s, false);
	sceneInvalidate(s, &p->c.obj);
	p->c.obj.active = false;
}

// The object a projectile was told to ignore (its objectsToIgnore), or NULL.
const SceneObject* projectileIgnored(const Character* c) { return ((const Projectile*)c)->ignore; }

// Projectile.Kill (its death) or GameObject2d.Despawn, for a boss clearing its shots away.
void projectileKillOrDespawn(Projectile* p, Scene* s, bool kill)
{
	if (kill && isMissile(p) && p->data->mhIsDud) // (MetalheadMissile.Kill: a dud killed leaves nothing)
		p->mhWasKilled = true;
	if (kill)
		changeState(p, s, PROJ_DEAD);
	else
		despawn(p, s);
}

// ---- Throwing ----

// Projectile.SelectDirectionalAnimation (the directional variants by throw direction)
static void selectDirectionalAnimation(Projectile* p, Vec3 dir, const char* diagonalUp, const char* diagonalDown,
                                       bool diagonalDownVFlip, const char* verticalUp, const char* verticalDown,
                                       bool verticalDownVFlip, const char* defaultAnim, bool reverseOnFlip, bool* verticalFlip)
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
	if (t.x < 0 && reverseOnFlip) // (thrown leftward)
		animatorPlayReversed(&p->c.anim);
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
		                           d->preActiveAnimation, d->preActiveAnimationReverseOnFlip, &vflip);
		p->playedPreActive = true;
		p->preActiveTimer = animCurrentDuration(&p->c.anim);
	} else {
		selectDirectionalAnimation(p, dir, d->activeDiagonalUpAnimation, d->activeDiagonalDownAnimation,
		                           d->activeDiagonalDownAnimationVerticalFlip, d->activeVerticalUpAnimation,
		                           d->activeVerticalDownAnimation, d->activeVerticalDownAnimationVerticalFlip,
		                           d->activeAnimation, d->activeAnimationReverseOnFlip, &vflip);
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
	if (p->data->projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK || p->data->projClass == PROJ_CLASS_KARAI_SUPER_FLYING_KICK ||
	    p->data->projClass == PROJ_CLASS_BOOMERANG) {
		// SplinterSuperFlyingKick / KaraiSuperFlyingKick.Throw: remember where it starts (the owner's palette: drawing)
		baseThrow(p, s, owner, attack, acceleration, speed, maxSpeed);
		p->throwStart = p->c.obj.pos;
		// (Splinter's: a player's special trail color for its motion trail)
		if (p->data->projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK && owner && owner->kind == OBJ_PLAYER &&
		    ((const Player*)owner)->pf)
			memcpy(p->motionTrailColor, ((const Player*)owner)->pf->specialTrailColor, sizeof(p->motionTrailColor));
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

static Projectile* spawnFromPool(Scene* s, const AttackStats* attack, Vec3 pos)
{
	if (!attack || !attack->projectilePath[0])
		return NULL;
	int pool = -1;
	for (int i = 0; i < s->poolCount && pool < 0; i++)
		if (!strcmp(s->pools[i].key, attack->projectilePath))
			pool = i;
	return (Projectile*)sceneSpawnPooled(s, pool, pos);
}

Projectile* projectileSpawnEx(Scene* s, SceneObject* owner, const AttackStats* attack, Vec3 pos, Vec3 accel, Vec3 speed,
                              Vec3 maxSpeed)
{
	Projectile* p = spawnFromPool(s, attack, pos);
	if (p)
		projectileThrow(p, s, owner, attack, accel, speed, maxSpeed);
	return p;
}

Projectile* projectileSpawn(Scene* s, SceneObject* owner, const AttackStats* attack, Vec3 pos, Vec3 dir)
{
	Projectile* p = spawnFromPool(s, attack, pos);
	if (!p)
		return NULL;
	Vec3 a = { attack->projAcceleration[0] * fabsf(dir.x), attack->projAcceleration[1] * fabsf(dir.y),
	           attack->projAcceleration[2] * fabsf(dir.z) };
	Vec3 v = { attack->projSpeed[0] * dir.x, attack->projSpeed[1] * dir.y, attack->projSpeed[2] * dir.z };
	Vec3 m = { attack->projMaxSpeed[0] * dir.x, attack->projMaxSpeed[1] * dir.y, attack->projMaxSpeed[2] * dir.z };
	if (attack->applyGameGravityAndMaxSpeed) {
		a.z = gLowGravity.active ? gLowGravity.accel : gSettings.gravityAcceleration;
		m.z = gLowGravity.active ? gLowGravity.maxSpeed : gSettings.gravityMaxSpeed;
	}
	projectileThrow(p, s, owner, attack, a, v, m);
	// (Userdata: the shooter's animation number; Karai's special plays it from her own.)
	return p;
}

float projectileAnimDuration(const Projectile* p, const char* name)
{
	const AnimSet* set = p->c.anim.set;
	int a = set && name[0] ? animFind(set, name) : -1;
	if (a < 0)
		return 0;
	float t = 0;
	for (uint32_t k = 0; k < set->anims[a].frameCount; k++)
		t += set->frames[set->anims[a].firstFrame + k].duration;
	return t;
}

void projectileSetAnim(Projectile* p, const char* name) { animatorSetAnim(&p->c.anim, animFind(p->c.anim.set, name)); }

bool projectileIsBlockingWave(const Projectile* p)
{
	// Throwable.CanBlockWaveCompletion: BlockWaveCompletion on an auto-scrolling stage (no throwable has it: the packer
	// checks).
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
	if (isMissile(p) && p->data->mhIsDud) // (MetalheadMissile: a dud hits nothing)
		return 0;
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

static void boomerangChangeDirection(Projectile* p);

static void onHitWall(Projectile* p, Scene* s, bool hasHitGround)
{
	Character* c = &p->c;
	if (p->data->projClass == PROJ_CLASS_BOOMERANG) {
		// Boomerang.OnHitWall: it turns back
		if (c->obj.active && c->state != PROJ_DEAD) {
			if (c->obj.visibleOnScreen)
				scenePlaySound(s, p->data->hitWallSound);
			boomerangChangeDirection(p);
		}
		return;
	}
	if (p->data->projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK)
		playAnimation(p, "SpecialflyingkickTeleportOut"); // (then Projectile's)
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

bool projectileCanBeDeflected(const Projectile* p)
{
	const Character* c = &p->c;
	Vec3 v = c->speed;
	return p->data->deflectable && !p->wasDeflected && c->state == PROJ_IDLE && v.x * v.x + v.y * v.y + v.z * v.z > 0;
}

void projectileDeflect(Projectile* p, Scene* s, SceneObject* instigator)
{
	p->deflector = instigator; // (never cleared, as the game has it)
	if (instigator && instigator->kind == OBJ_PLAYER) // (Deflect)
		statIncrement(STAT_PROJECTILES_DEFLECTED, 1);
	Character* c = &p->c;
	if (p->data->dieOnDeflect) {
		scenePlaySound(s, p->data->hitWallSound);
		changeState(p, s, PROJ_DEAD); // Kill
		return;
	}
	applyThrowDirection(p, (Vec3){ -p->throwDirection.x, -p->throwDirection.y, -p->throwDirection.z });
	c->speed = (Vec3){ -c->speed.x, -c->speed.y, -c->speed.z };
	c->maxSpeed = (Vec3){ -c->maxSpeed.x, -c->maxSpeed.y, -c->maxSpeed.z };
	sceneInvalidate(s, &c->obj);
	p->wasDeflected = true;
	if (p->data->projClass == PROJ_CLASS_BOOMERANG) // Boomerang.Deflect: on its way back
		p->isComingBack = true;
}

Rect projectileVulnBox(const Projectile* p, int index)
{
	const Character* c = &p->c;
	if (charVulnBoxCount(c) > 0)
		return charVulnBox(c, index, true);
	if (charAttackBoxCount(c) > 0)
		return charAttackBox(c, index);
	return (Rect){ c->box.x + (int)c->obj.pos.x, c->box.y + (int)c->obj.pos.y, c->box.w, c->box.h };
}

// Projectile.OnAttackOutcome
void projectileOnAttackOutcome(Character* c, Scene* s, const AttackResult* r)
{
	Projectile* p = P(c);
	if (attackResultDidDamage(r) && c->obj.active && p->data->projClass == PROJ_CLASS_BOOMERANG) {
		// Boomerang.OnHitTarget: it flies on (unless it hit its thrower); its message (25) only matters to players
		if (c->obj.visibleOnScreen && !p->wasDeflected)
			scenePlaySound(s, p->data->hitTargetSound);
		if (p->data->dieOnHitTarget || r->victim == p->owner)
			changeState(p, s, PROJ_DEAD);
	} else if (attackResultDidDamage(r) && c->obj.active) {
		// OnHitTarget, and its message (25) to the owner
		if (c->state != PROJ_DEAD && p->data->dieOnHitTarget)
			changeState(p, s, PROJ_DEAD);
		if (p->owner && p->owner->kind == OBJ_PLAYER) {
			extern void playerOnProjectileHit(struct Player * pl, Projectile * proj, const AttackResult* r);
			playerOnProjectileHit((struct Player*)p->owner, p, r);
		} else if (p->owner && p->owner->kind == OBJ_ENEMY) {
			enemyOnProjectileHit((Enemy*)p->owner, p, r);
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
	if (d->dieOnTimeLimit && p->timeAlive >= (p->overrideTimeLimit >= 0 ? p->overrideTimeLimit : d->timeLimit)) { // (CurrentTimeLimit)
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
				                           d->activeAnimation, d->activeAnimationReverseOnFlip, &vflip);
			else
				selectDirectionalAnimation(p, dir, d->preActiveDiagonalUpAnimation, d->preActiveDiagonalDownAnimation,
				                           d->preActiveDiagonalDownAnimationVerticalFlip, d->preActiveVerticalUpAnimation,
				                           d->preActiveVerticalDownAnimation, d->preActiveVerticalDownAnimationVerticalFlip,
				                           d->preActiveAnimation, d->preActiveAnimationReverseOnFlip, &vflip);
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
				playAnimation(p, "SpecialflyingkickLoop");
			else if (charAnimIs(c, "SpecialflyingkickTeleportOut"))
				changeState(p, s, PROJ_DEAD);
		} else if (fabsf(c->obj.pos.x - p->throwStart.x) >= p->data->maxDistance && !charAnimIs(c, "SpecialflyingkickTeleportOut")) {
			playAnimation(p, "SpecialflyingkickTeleportOut");
		}
	} else if (p->data->projClass == PROJ_CLASS_KARAI_SUPER_FLYING_KICK) {
		if (c->anim.finished)
			changeState(p, s, PROJ_DEAD);
	} else if (p->data->projClass == PROJ_CLASS_RAHZAR_BURP) {
		// RahzarBurp.StateIdle: the gas ignites, then hangs as a cloud
		if (c->anim.finished && charAnimIs(c, "Burpgasignite")) {
			animatorSetAnim(&c->anim, animFind(c->anim.set, "Burpgascloudloop")); // (CurrentAnimationName)
			sceneInvalidate(s, &c->obj);
		}
	}
}

// Their StateDead: gone half a second later (no death animation or effects).
static void stateDeadSubclass(Projectile* p, Scene* s, int step, float dt)
{
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (p->data->projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK && p->hasTrail) // (Splinter's)
			particleFXStopEmitters(&p->trail);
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
		if (isCDMissile(p) && step == STEP_TICK && charAnimIs(c, d->activeAnimation) && c->speed.z < 0)
			play(p, d->activeVerticalDownAnimation); // (ChromeDomeMissile.StateIdle: coming down)
		if (isMissile(p) && step == STEP_TICK) { // MetalheadMissile.StateIdle: coming down; a dud settling
			if (charAnimIs(c, d->activeAnimation) && c->speed.z < 0)
				play(p, d->activeVerticalDownAnimation);
			if (d->mhIsDud && c->anim.finished && charAnimIs(c, "Missiledud"))
				play(p, "Missiledudidle");
		}
		break;
	case PROJ_DEAD:
		if (isCDMissile(p) && step == STEP_CONSTRUCTOR) // (ChromeDomeMissile.StateDead: its marker goes)
			despawnTargetFX(p, s);
		if (isMissile(p) && step == STEP_CONSTRUCTOR) { // MetalheadMissile.StateDead: a dud landing leaves a ground dud
			despawnTargetFX(p, s);
			if (d->mhIsDud && !p->mhWasKilled) {
				sceneSpawnPooled(s, d->mhGroundDudPool, c->obj.pos);
				despawn(p, s);
				break;
			}
		}
		if (d->projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK || d->projClass == PROJ_CLASS_KARAI_SUPER_FLYING_KICK)
			stateDeadSubclass(p, s, step, dt);
		else
			stateDead(p, s, step, dt);
		// Boomerang.StateDead: its thrower is told it's back (or destroyed)
		if (d->projClass == PROJ_CLASS_BOOMERANG && step == STEP_CONSTRUCTOR && p->owner && p->owner->kind == OBJ_ENEMY)
			enemyOnBoomerangDone((Enemy*)p->owner, s, p->wasDestroyed);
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
			p->markerPos = c->obj.pos; // (_markerPos: before the autoscroll's lead below)
			if (!p->marker.set && gWarningSet) { // (Init's CurrentAnimationName, the first time it's needed)
				animatorInit(&p->marker, gWarningSet);
				animatorSetAnim(&p->marker, animFind(gWarningSet, "Groundmarker"));
			}
			// An autoscroll stage moves the drop ahead by how far the scroll takes it while it falls
			AutoScroll* as = sceneAutoScroll(s);
			if (as && as->maxSpeed.x != 0) {
				float h = (float)physicsHeightAt(s->map, c->obj.pos.x, c->obj.pos.y, NULL);
				float g = d->gravityFactor;
				float t = charTimeToReachPosition(c->obj.pos.z, gSettings.gravityAcceleration * g, 0, gSettings.gravityMaxSpeed * g, h);
				c->obj.pos.x += as->maxSpeed.x * gSettings.autoScrollAirHazardSpeedFactor * t;
				sceneInvalidate(s, &c->obj);
			}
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
	p->verticalFlipped = false; // (Animator.Reset)
	c->visible = true;
	c->timeOffGround = 0;
	o->flipped = !d->faceRightOnStart;
	if (projectileClassIsFreezable(d->projClass)) { // (their Freezable.Reset)
		charStopFreeze(c);
		c->freezeIgnoreTimer = 0;
	}
	charResetSpeed(c);
	c->col = (CollisionResult){ 0 };
	c->colIsStill = false;
	c->pushedAgainst = NULL;
	charSetBodyEnabled(c, s, o->startActive);
	c->displacementEnabled = true;
	c->affectedByPassiveSpeed = true; // (RigidBody.Reset)
	p->hasDirtyRef = false;
	// Projectile
	c->collisionMask = COL_PLAYFIELD | COL_PLAYER | COL_ENEMY | COL_PROJECTILE | COL_BREAKABLE;
	if (!d->canCollideWithTiles)
		c->collisionMask &= (uint16_t)~COL_PLAYFIELD;
	c->collideWithBoundaryX = c->collideWithBoundaryY = false;
	p->offscreenTimer = p->armingDelayTimer = 0;
	p->isDeathByGroundHit = false;
	p->timeAlive = 0;
	p->overrideTimeLimit = -1;
	p->deathComplete = false;
	p->deathTimer = 0;
	p->currentAttack = NULL;
	c->currentAttackDamage.valid = false;
	p->wasDeflected = false;
	p->bounceCounter = 0;
	p->bounceTotal = sceneRandomInt(s, "Projectile.Reset", (int)d->bounceCount.min, (int)d->bounceCount.max);
	p->playedPreActive = false;
	p->preActiveTimer = 0;
	p->mhHasTarget = p->mhHasStartedFalling = p->mhWasKilled = false; // (MetalheadMissile.Reset)
	p->mhTargetFX = NULL;
	p->mhTarget[0] = p->mhTarget[1] = 0;
	if (!isCDMissile(p)) // (ChromeDomeMissile's isn't reset: its field's initial value, then where it left it)
		p->mhScreenEdgeHeight = 3.4028235e38f;
	p->deathFX = p->postDeathFX = NULL;
	if (p->hasTrail) {
		particleFXOwnedReset(&p->trail, trailChildPosition(p));
		particleFXStopEmitters(&p->trail);
		p->trailLinkPrevious = trailChildPosition(p); // Link = this
	}
	p->trailStarted = false;
	if (d->projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK) { // (SplinterSuperFlyingKick.Reset: _trailEffect.Reset)
		p->motionTrailItemCount = p->motionTrailItemFirst = 0;
		p->motionTrailIntervalTimer = 0;
	}
	p->owner = NULL;
	p->throwDirection = (Vec3){ 0, 0, 0 };
	charSetState(c, s, PROJ_IDLE);
	if (d->projClass == PROJ_CLASS_BOOMERANG) { // Boomerang.Reset: the camera's edges stop it too
		c->collisionMask |= COL_CAMERA;
		p->wasDestroyed = false;
		p->isComingBack = false;
	}
	// Throwable
	if (isThrowable(p)) {
		p->warningMarkerVisible = false;
		if (s->map) // (_markerOffset: how high above the ground it's placed)
			p->markerOffsetY = o->pos.z - (float)physicsHeightAt(s->map, o->pos.x, o->pos.y, NULL);
		p->trigger = NULL;
		if (!o->startActive)
			charSetState(c, s, THROWABLE_WAITING_FOR_TRIGGER);
	}
}

// ---- Boomerang ----

// Boomerang.ChangeDirection: once, it turns around and flies back.
static void boomerangChangeDirection(Projectile* p)
{
	if (p->isComingBack)
		return;
	p->isComingBack = true;
	p->c.obj.flipped = !p->c.obj.flipped;
	p->c.speed.x = -p->c.speed.x;
	p->c.maxSpeed.x = -p->c.maxSpeed.x; // (message 84 to itself: online only)
}

// Boomerang.Tick (after Projectile's): against a wall or the camera's edge it turns back (or, on its way back,
// it's done, destroyed); past its range it turns back; back where it was thrown from, it's done.
static void boomerangTick(Projectile* p, Scene* s)
{
	Character* c = &p->c;
	if (c->col.camera.x != 0 || c->col.correction.x != 0) {
		if (p->isComingBack || p->wasDeflected) {
			p->wasDestroyed = true;
			changeState(p, s, PROJ_DEAD);
		} else {
			boomerangChangeDirection(p);
		}
	} else if (fabsf(p->throwStart.x - c->obj.pos.x) > p->range && !p->isComingBack) {
		boomerangChangeDirection(p);
	} else if (p->isComingBack && c->obj.active && !p->wasDeflected &&
	           ((c->obj.flipped && c->obj.pos.x <= p->throwStart.x) || (!c->obj.flipped && c->obj.pos.x >= p->throwStart.x))) {
		changeState(p, s, PROJ_DEAD);
	}
}

static void missileTick(Projectile* p, Scene* s);
static void cdMissileTick(Projectile* p, Scene* s);

// SplinterSuperFlyingKick.Tick (after Projectile's and its Freezable): its MotionTrail follows it while idle; every
// interval, a snapshot of the animator while following (an empty one otherwise, so the trail fades out).
static void motionTrailTick(Projectile* p, float dt)
{
	if (p->data->projClass != PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK)
		return;
	if (p->motionTrailIntervalTimer <= 0) {
		p->motionTrailIntervalTimer = 0.05f;
		int cap = (int)(sizeof(p->motionTrailItems) / sizeof(p->motionTrailItems[0]));
		int slot = p->motionTrailItemCount < cap ? (p->motionTrailItemFirst + p->motionTrailItemCount++) % cap
		                                         : p->motionTrailItemFirst++ % cap;
		p->motionTrailItemFirst %= cap;
		memset(&p->motionTrailItems[slot], 0, sizeof(p->motionTrailItems[slot]));
		const Character* c = &p->c;
		if (c->state == PROJ_IDLE) { // (Following = _fsm.IsInState(0))
			p->motionTrailItems[slot].visible = c->anim.visible;
			p->motionTrailItems[slot].x = c->obj.pos.x + c->animOffset.x;
			p->motionTrailItems[slot].y = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z);
			p->motionTrailItems[slot].frame = animatorFrame(&c->anim);
			p->motionTrailItems[slot].flipped = c->obj.flipped;
		}
	} else {
		p->motionTrailIntervalTimer -= dt;
	}
}

// Its trail's afterimages to draw (oldest first): IndexedTintedFlashMotionTrailFilter's colors, the thrower's special
// trail color for the newest, 60% of it for the oldest
int projectileMotionTrailGhosts(const Projectile* p, PlayerTrailGhost* out, int max)
{
	if (p->data->projClass != PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK)
		return 0;
	int cap = (int)(sizeof(p->motionTrailItems) / sizeof(p->motionTrailItems[0]));
	int count = 0, n = 0;
	for (int i = 0; i < p->motionTrailItemCount; i++)
		count += p->motionTrailItems[(p->motionTrailItemFirst + i) % cap].visible;
	const uint8_t* c = p->motionTrailColor;
	for (int i = 0, k = 0; i < p->motionTrailItemCount && n < max; i++) {
		const __typeof__(p->motionTrailItems[0])* it = &p->motionTrailItems[(p->motionTrailItemFirst + i) % cap];
		if (!it->visible)
			continue;
		int idx = (int)((float)k / (float)count * 2.0f);
		idx = 1 - (idx < 0 ? 0 : idx > 1 ? 1 : idx);
		float f = idx ? 0.6f : 1.0f;
		out[n++] = (PlayerTrailGhost){ it->frame, it->x, it->y, it->flipped,
		                               { (uint8_t)(c[0] * f), (uint8_t)(c[1] * f), (uint8_t)(c[2] * f), (uint8_t)(c[3] * f) } };
		k++;
	}
	return n;
}

static void projTick(SceneObject* o, Scene* s, float dt)
{
	Projectile* p = P(o);
	Character* c = &p->c;
	if (isMissile(p))
		p->mhHasStartedFalling = false;
	// AnimatedGameObject.Tick, then Actor2d's state
	animatorTick(&c->anim, dt);
	charRunState(c, s, STEP_TICK, dt);
	if (p->hasTrail)
		particleFXOwnedTick(&p->trail, dt); // (Projectile.Tick, even if it just went)
	if (!o->active) {
		if (p->data->projClass == PROJ_CLASS_BOOMERANG)
			boomerangTick(p, s);
		motionTrailTick(p, dt);
		return;
	}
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
			if (p->offscreenTimer >= (p->neverOffscreenDestroyed ? 3.4028235e38f : p->data->minimumOffScreenTimeBeforeDestroying)) {
				despawn(p, s);
				p->offscreenTimer = 0;
			}
		}
	}
	if (p->armingDelayTimer > 0)
		p->armingDelayTimer -= dt;
	if (projectileClassIsFreezable(p->data->projClass))
		charTickFreezable(c, dt); // (their Freezable, after Projectile's tick)
	motionTrailTick(p, dt);
	if (p->data->projClass == PROJ_CLASS_BOOMERANG)
		boomerangTick(p, s);
	if (isMissile(p))
		missileTick(p, s);
	if (isCDMissile(p))
		cdMissileTick(p, s);
	// Throwable.Tick: its warning marker's animation; the marker gone once the drop is near its floor (its shadow's,
	// the body's floor when it has a shadow)
	if (p->warningMarkerVisible) {
		if (p->marker.set)
			animatorTick(&p->marker, dt);
		if (o->pos.z - (p->data->hasShadow ? c->floorHeight : 0) < 96)
			p->warningMarkerVisible = false;
	}
}

// Rectangle.Contains(Vector2)
static bool rectHas(Rect r, float x, float y)
{
	return (float)r.x <= x && x < (float)(r.x + r.w) && (float)r.y <= y && y < (float)(r.y + r.h);
}

// A spot it may come down on: clear of the playfield's walls (its box there, 16 bigger all round) and on screen
static bool missileSpotOk(const Projectile* p, Scene* s, Rect zone, float x, float y)
{
	const BodyBox* b = &p->c.box;
	Rect r = { b->x + (int)x - 16, b->y + (int)y - 16, b->w + 32, b->h + 32 }; // (OffsetExt, InflateExt)
	if (sceneRectCollidesWithPlayfield(s, r, 0x0083)) // (PHYSICALS, fall-throughs ignored)
		return false;
	return rectHas(zone, x, y);
}

// MetalheadMissile.Tick (after Projectile's): off screen a moment, it picks a spot (a living target's, else around
// its owner) and marks it; a moment later it comes down there from above the screen
static void missileTick(Projectile* p, Scene* s)
{
	Character* c = &p->c;
	const LvlProjectile* d = p->data;
	SceneObject* o = &c->obj;
	if (!o->active)
		return;
	const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
	if (!o->visibleOnScreen && p->mhScreenEdgeHeight == 3.4028235e38f)
		p->mhScreenEdgeHeight = o->pos.z + (float)fr->rectH;
	if (p->offscreenTimer > d->mhTimeBeforeTargeting && !p->mhHasTarget) {
		float tx = 0, ty = 0;
		Rect zone = sceneScreenZone(s);
		zone = (Rect){ zone.x + 16, zone.y + 16, zone.w - 32, zone.h - 32 }; // (Inflate(-16, -16))
		uint16_t type = projectileAttackBoxType(c);
		static SceneObject* list[SCENE_MAX_OBJECTS];
		int n = 0;
		if (type & COL_ENEMY) // (NonPlayerCharacters: enemies, breakables)
			for (int i = 0; i < s->objectCount; i++) {
				ObjectKind kind = sceneKindAt(s, i);
				if (kind != OBJ_ENEMY && kind != OBJ_BREAKABLE)
					continue;
				SceneObject* t = s->objects[i];
				if (t->active && t->visibleOnScreen && !charIsDead((Character*)t))
					list[n++] = t;
			}
		if (type & COL_PLAYER) // (GetGameObjectsOfType<Player>: the scene list's players, this tick's)
			for (int i = 0; i < s->tickPlayerCount; i++) {
				SceneObject* t = &s->tickPlayers[i]->c.obj;
				if (t->active && t->visibleOnScreen && !charIsDead((Character*)t))
					list[n++] = t;
			}
		if (n > 0) {
			int tries = 30;
			do {
				SceneObject* t = list[sceneRandomInt(s, "MetalheadMissile.Tick", 0, n - 1)];
				float rx = sceneRandomFloat(s, "MetalheadMissile.Tick", -1, 1);
				float ry = sceneRandomFloat(s, "MetalheadMissile.Tick", -1, 1);
				tx = t->pos.x + rx * 16;
				ty = t->pos.y + ry * 16;
				if (!missileSpotOk(p, s, zone, tx, ty))
					tx = ty = 0;
			} while (--tries > 0 && tx == 0 && ty == 0);
		}
		if (tx == 0 && ty == 0 && p->owner) {
			int tries = 30;
			do {
				int dist = sceneRandomInt(s, "MetalheadMissile.Tick", 72, 128);
				float a = sceneRandomFloat(s, "MetalheadMissile.Tick", 0, 3.14159265f * 2.0f);
				float vx = (float)cos((double)a), vy = (float)sin((double)a);
				if (fabsf(vx) < 1e-07f)
					vx = 0;
				if (fabsf(vy) < 1e-07f)
					vy = 0;
				tx = p->owner->pos.x + (float)dist * vx;
				ty = p->owner->pos.y + (float)dist * vy;
				if (!missileSpotOk(p, s, zone, tx, ty))
					tx = ty = 0;
			} while (--tries > 0 && tx == 0 && ty == 0);
		}
		if (tx == 0 && ty == 0) {
			despawn(p, s);
			return;
		}
		p->mhTarget[0] = tx;
		p->mhTarget[1] = ty;
		uint16_t flags = 0;
		p->mhTargetFX = fxSpawn(s, "FX\\MetalheadMissileTarget", (Vec3){ tx, ty, (float)physicsHeightAt(s->map, tx, ty, &flags) });
		p->mhHasTarget = true;
		p->offscreenTimer = 0;
	} else if (p->offscreenTimer > d->mhTimeBeforeFalling && p->mhHasTarget && !p->mhHasStartedFalling) {
		c->speed = (Vec3){ -c->speed.x, -c->speed.y, -c->speed.z };
		c->maxSpeed = (Vec3){ -c->maxSpeed.x, -c->maxSpeed.y, -c->maxSpeed.z };
		o->pos = (Vec3){ p->mhTarget[0], p->mhTarget[1], p->mhScreenEdgeHeight + (float)fr->rectH };
		sceneInvalidate(s, o);
		p->mhHasStartedFalling = true;
		p->mhScreenEdgeHeight = 3.4028235e38f;
	}
}

// ChromeDomeMissile.Tick (after Projectile's): off screen a moment, it picks its spot (a random player's, or a random
// one in its area clear of its owner and every player: it tries until it finds one) and marks it; a moment later it
// comes down there from above the screen
static void cdMissileTick(Projectile* p, Scene* s)
{
	Character* c = &p->c;
	const LvlProjectile* d = p->data;
	SceneObject* o = &c->obj;
	const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
	if (!o->visibleOnScreen && p->mhScreenEdgeHeight == 3.4028235e38f)
		p->mhScreenEdgeHeight = o->pos.z + (float)fr->rectH;
	if (p->offscreenTimer > d->mhTimeBeforeTargeting && !p->mhHasTarget) {
		uint16_t flags = 0;
		if (p->cdShouldTargetPlayer) {
			if (s->tickPlayerCount > 0) { // (GetGameObjectsOfType<Player>: the scene list's players, this tick's)
				const SceneObject* t = &s->tickPlayers[sceneRandomInt(s, "ChromeDomeMissile.Tick", 0, s->tickPlayerCount - 1)]->c.obj;
				p->mhTarget[0] = t->pos.x;
				p->mhTarget[1] = t->pos.y;
				p->mhTargetFX = fxSpawn(s, "FX\\MetalheadMissileTarget",
				                        (Vec3){ t->pos.x, t->pos.y, (float)physicsHeightAt(s->map, t->pos.x, t->pos.y, &flags) });
			}
		} else {
			for (;;) {
				Rect a = p->cdTargetArea; // (Rectangle.GetRandom: Left to Right, Top to Bottom)
				p->mhTarget[0] = (float)sceneRandomInt(s, "ChromeDomeMissile.Tick", a.x, a.x + a.w);
				p->mhTarget[1] = (float)sceneRandomInt(s, "ChromeDomeMissile.Tick", a.y, a.y + a.h);
				float tx = p->mhTarget[0], ty = p->mhTarget[1];
				if (p->owner) {
					float dx = tx - p->owner->pos.x, dy = ty - p->owner->pos.y;
					if (dx * dx + dy * dy < 4096.0f)
						continue;
				}
				bool near = false;
				for (int i = 0; i < s->playerCount; i++) {
					float dx = tx - s->players[i]->c.obj.pos.x, dy = ty - s->players[i]->c.obj.pos.y;
					if (dx * dx + dy * dy < 4096.0f)
						near = true;
				}
				if (!near) {
					p->mhTargetFX = fxSpawn(s, "FX\\MetalheadMissileTarget",
					                        (Vec3){ tx, ty, (float)physicsHeightAt(s->map, tx, ty, &flags) });
					break;
				}
			}
		}
		p->mhHasTarget = true;
		p->offscreenTimer = 0;
	} else if (p->offscreenTimer > d->mhTimeBeforeFalling && p->mhHasTarget) {
		c->speed = (Vec3){ -c->speed.x, -c->speed.y, -c->speed.z };
		c->maxSpeed = (Vec3){ -c->maxSpeed.x, -c->maxSpeed.y, -c->maxSpeed.z };
		o->pos = (Vec3){ p->mhTarget[0], p->mhTarget[1], p->mhScreenEdgeHeight + (float)fr->rectH };
		sceneInvalidate(s, o);
		p->mhScreenEdgeHeight = 3.4028235e38f;
	}
}

static void projPostTick(SceneObject* o, Scene* s, float dt)
{
	charRunState((Character*)o, s, STEP_POSTTICK, dt);
	charSyncBodyPosition((Character*)o);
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
	// OnMovedOutsideScene (only for one that moved since the last frame: GameObject2d.Dirty): entirely off the stage
	// after its first second, it's gone.
	bool dirty = !p->hasDirtyRef || o->pos.x != p->dirtyRef.x || o->pos.y != p->dirtyRef.y || o->pos.z != p->dirtyRef.z;
	p->dirtyRef = o->pos;
	p->hasDirtyRef = true;
	const TanmFrame* f = &p->c.anim.set->frames[animatorFrame(&p->c.anim)];
	if (!dirty || f->rectW <= 0 || !p->data->dieOnOutsideScene || p->timeAlive < 1)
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

// Projectile.LoseFocus: a pooled one is put away, a placed one (a throwable) starts over
static void projLoseFocus(SceneObject* o, Scene* s)
{
	if (o->pooled)
		sceneSetActive(s, o, false);
	else
		projReset(o, s);
}

static const ObjectVT projObjVT = {
	.loseFocus = projLoseFocus,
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
	p->mhScreenEdgeHeight = 3.4028235e38f;
	memcpy(p->motionTrailColor, (uint8_t[4]){ 255, 0, 0, 255 }, sizeof(p->motionTrailColor)); // (the filter's Color.Red)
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
	p->shadowOverrideAnim = set && data->shadowOverrideAnimation[0] ? animFind(set, data->shadowOverrideAnimation) : -1;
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
