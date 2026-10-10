#include "character.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "fx.h"
#include "projectile.h"
#include "settings.h"

void charBlockIncomingAttack(Character* c, Scene* s, AttackResult* r);
Vec3 charGrabVictimPosition(const Character* c);

static float clampf(float v, float lo, float hi) { return v > hi ? hi : v < lo ? lo : v; }
static float signf(float v) { return (float)((v > 0) - (v < 0)); }
static int signi(float v) { return (v > 0) - (v < 0); }

static bool equalsIgnoreCase(const char* a, const char* b)
{
	for (; *a && *b; a++, b++) {
		char x = *a, y = *b;
		if (x >= 'A' && x <= 'Z') x += 32;
		if (y >= 'A' && y <= 'Z') y += 32;
		if (x != y)
			return false;
	}
	return *a == *b;
}

static void runState(Character* c, Scene* s, uint8_t state, int step, float dt)
{
	if (state != STATE_NONE)
		c->cvt->runState(c, s, state, step, dt);
}

void charRunState(Character* c, Scene* s, int step, float dt) { runState(c, s, c->state, step, dt); }

// ---- FSM ----

void charChangeState(Character* c, Scene* s, uint8_t state)
{
	c->nextState = state;
	runState(c, s, c->state, STEP_DESTRUCTOR, 0);
	c->previousState = c->state;
	c->state = state;
	runState(c, s, state, STEP_CONSTRUCTOR, 0);
	c->stateChanged = true;
	c->nextState = STATE_NONE;
}

// FSM.SetState: no destructor for the old state, no previous state.
void charSetState(Character* c, Scene* s, uint8_t state)
{
	c->previousState = STATE_NONE;
	c->state = state;
	runState(c, s, state, STEP_CONSTRUCTOR, 0);
	c->stateChanged = true;
}

// RigidBody.Enabled's setter: invalidates the owner's collision caches; disabling clears the playfield
// collision.
void charSetBodyEnabled(Character* c, Scene* s, bool enabled)
{
	sceneInvalidate(s, &c->obj);
	if (!enabled)
		c->col.correction = (Vec3){ 0, 0, 0 };
	c->bodyEnabled = enabled;
}

// ---- Queries ----

bool charOnGround(const Character* c) { return c->col.correction.z < 0 && c->speed.z <= 0; }

// Actor2d.GoingTowardsTheFloor / IsOnGround
static bool goingTowardsTheFloor(const Character* c) { return !c->displacementEnabled || c->speed.z <= 0; }
bool charIsOnGround(const Character* c) { return c->timeOffGround <= 0 && goingTowardsTheFloor(c); }

const char* charAnimName(const Character* c) { return animatorName(&c->anim); }
bool charAnimIs(const Character* c, const char* name) { return strcmp(animatorName(&c->anim), name) == 0; }
bool charHasAnim(const Character* c, const char* name) { return name[0] && animFind(c->anim.set, name) >= 0; }

// GameObject2d.IsFacing: facing the side the other object is on.
bool charIsFacing(const Character* c, const SceneObject* other)
{
	if (!(c->obj.pos.x - other->pos.x > 0))
		return !c->obj.flipped;
	return c->obj.flipped;
}

bool charHasCollidedWithPlayfieldOnX(const Character* c)
{
	if (c->col.correction.x == 0)
		return false;
	if ((c->col.correction.x > 0) != (c->maxSpeed.x < 0))
		return c->speed.x != c->obj.pos.x - c->previousPos.x;
	return true;
}

bool charHasCollidedWithPlayfieldOnY(const Character* c)
{
	if (c->col.correction.y == 0)
		return false;
	if ((c->col.correction.y > 0) != (c->maxSpeed.y < 0))
		return c->speed.y != c->obj.pos.y - c->previousPos.y;
	return true;
}

// Character.CanBeArmored / IsCurrentlyArmored
static bool canBeArmored(const Character* c)
{
	return c->attackState != ATTACK_STATE_RECOVERY || c->obj.kind != OBJ_PLAYER;
}

bool charIsCurrentlyArmored(const Character* c)
{
	bool flag = canBeArmored(c) && c->currentAttack && attackIsArmor(c->currentAttack);
	if ((c->cls->hasPermanentArmor || c->hasArmor || c->hasArmorNoKO || flag) && c->isArmorActive)
		return true;
	return c->cvt->isArmoredExtra && c->cvt->isArmoredExtra(c);
}

bool charCanCurrentlyBeGrabbed(const Character* c)
{
	return c->cvt->canCurrentlyBeGrabbed ? c->cvt->canCurrentlyBeGrabbed(c) : charBaseCanCurrentlyBeGrabbed(c);
}

bool charBaseCanCurrentlyBeGrabbed(const Character* c)
{
	if (c->cls->canBeGrabbed && (charIsOnGround(c) || c->cvt->isInStateHurt(c)) && !c->cvt->isInStateKO(c) &&
	    !c->cvt->isInStateKnockdown(c) && !c->isInvulnerable)
		return !c->currentAttack || !attackIsInvincible(c->currentAttack);
	return false;
}

float charCurrentJumpHeight(const Character* c) { return c->obj.pos.z - c->startingJumpHeight; }

// ---- Animation ----

void charPlayAnimation(Character* c, const char* name, bool keepFrame, float speed)
{
	if (c->cvt->playAnimation)
		c->cvt->playAnimation(c, name, keepFrame, speed);
	else
		charPlayAnimationBase(c, name, keepFrame, speed);
}

static const LvlEquipPair* findEquipPair(const Character* c, const char* anim)
{
	for (int i = 0; i < c->equipPairCount; i++)
		if (strcasecmp(c->equipPairs[i].anim, anim) == 0)
			return &c->equipPairs[i];
	return NULL;
}

// Character.PlayEquipmentAnimation
void charPlayEquipmentAnimation(Character* c, const char* name, bool keepFrame, float speed)
{
	int idx = animFind(c->equip.set, name);
	if (idx < 0) {
		animatorStop(&c->equip);
		return;
	}
	animatorSetAnim(&c->equip, idx);
	if (keepFrame)
		animatorSetFrame(&c->equip, c->anim.frame);
	else
		animatorReplay(&c->equip);
	c->equip.delay = c->anim.delay;
	c->equip.playSpeed = speed;
}

void charInitEquipment(Character* c, const AnimSet* set, const LvlEquipPair* pairs, int pairCount)
{
	c->hasEquip = set != NULL;
	if (!set)
		return;
	animatorInit(&c->equip, set);
	c->equip.audible = &c->obj.visibleOnScreen;
	c->equip.onEvent = c->anim.onEvent;
	c->equip.eventCtx = c;
	c->equipPairs = pairs;
	c->equipPairCount = pairCount;
	c->equipmentVulnerable = true;
}

void charStopAnimation(Character* c)
{
	// AnimatedGameObject.StopAnimation: Animator.Stop hides the sprite as well as pausing it (a run-in or
	// ground-pound enemy waiting to spawn isn't drawn; playing an animation shows it again).
	animatorStop(&c->anim);
	if (c->hasEquip)
		animatorStop(&c->equip);
}

void charResumeAnimation(Character* c)
{
	animatorResume(&c->anim);
	if (c->hasEquip)
		animatorResume(&c->equip);
}

void charPlayAnimationBase(Character* c, const char* name, bool keepFrame, float speed)
{
	char buf[64];
	const char* use = name;
	// Character.PlayAnimation: facing left, a "<name>flip" animation replaces the regular one.
	if (c->obj.flipped && strlen(name) + 5 < sizeof(buf)) {
		strcpy(buf, name);
		strcat(buf, "flip");
		if (animFind(c->anim.set, buf) >= 0)
			use = buf;
	}
	animatorPlay(&c->anim, use, keepFrame, speed);
	if (c->hasEquip) {
		const LvlEquipPair* pair = findEquipPair(c, use);
		if (pair)
			charPlayEquipmentAnimation(c, pair->equipmentAnim, keepFrame, speed);
		else
			animatorStop(&c->equip);
	}
}

void charSetAnimationSpeed(Character* c, float speed)
{
	c->anim.playSpeed = speed;
	if (c->hasEquip)
		c->equip.playSpeed = speed;
}

void charSetPaused(Character* c, bool paused)
{
	c->anim.paused = paused;
	if (c->hasEquip && c->equip.visible)
		c->equip.paused = paused;
	if (c->cvt->setPaused)
		c->cvt->setPaused(c, paused);
}

void charSetFlipped(Character* c, bool flipped)
{
	if (c->obj.flipped != flipped) {
		const char* cur = animatorName(&c->anim);
		char buf[64];
		if (flipped) {
			if (strlen(cur) + 5 < sizeof(buf)) {
				strcpy(buf, cur);
				strcat(buf, "flip");
				if (animFind(c->anim.set, buf) >= 0)
					charPlayAnimation(c, buf, true, c->anim.playSpeed);
			}
		} else {
			size_t n = strlen(cur);
			// EndsWith("flip") && != "flip": strip from the last "flip".
			if (n > 4 && strcmp(cur + n - 4, "flip") == 0 && n < sizeof(buf)) {
				const char* last = NULL;
				for (const char* p = strstr(cur, "flip"); p; p = strstr(p + 1, "flip"))
					last = p;
				memcpy(buf, cur, (size_t)(last - cur));
				buf[last - cur] = 0;
				if (animFind(c->anim.set, buf) >= 0)
					charPlayAnimation(c, buf, true, c->anim.playSpeed);
			}
		}
	}
	c->obj.flipped = flipped;
}

void charSetPosition(Character* c, Vec3 pos) { c->obj.pos = pos; }

// ---- Facing ----

// Vector3.GetFlipToTarget: whether to face left to look at the target (ties keep the right).
static bool flipToTarget(Vec3 from, Vec3 to) { return to.x < from.x; }

void charFace(Character* c, Vec3 pos) { charSetFlipped(c, flipToTarget(c->obj.pos, pos)); }

void charFaceObject(Character* c, const SceneObject* o)
{
	// A projectile: its owner (unless a trigger's; deflecting projectiles isn't ported).
	if (o && o->kind == OBJ_PROJECTILE) {
		const SceneObject* owner = ((const Projectile*)o)->owner;
		if (owner && owner->kind != OBJ_TRIGGER3D)
			o = owner;
	}
	if (o)
		charFace(c, o->pos);
}

void charTurnToFacePosition(Character* c, Vec3 pos)
{
	if (c->turningAround)
		return;
	if (c->cls->turnAnim[0] && charHasAnim(c, c->cls->turnAnim)) {
		if (flipToTarget(c->obj.pos, pos) != c->obj.flipped) {
			c->turningAround = true;
			charPlayAnimation(c, c->cls->turnAnim, false, 1);
			c->speed = (Vec3){ 0, 0, 0 };
			c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
			c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		}
	} else {
		charFace(c, pos);
	}
}

void charTurnToFace(Character* c, const SceneObject* target)
{
	if (target)
		charTurnToFacePosition(c, target->pos);
}

// Character.UpdateTurnAround: returns true when the turn animation finished (the caller goes idle).
static bool updateTurnAround(Character* c)
{
	if (!c->cls->turnAnim[0])
		return false;
	if (c->turningAround && !charAnimIs(c, c->cls->turnAnim)) {
		c->turningAround = false;
		return false;
	}
	if (c->anim.finished && charAnimIs(c, c->cls->turnAnim)) {
		if (c->turningAround) {
			charSetFlipped(c, !c->obj.flipped);
			c->turningAround = false;
		}
		return true;
	}
	return false;
}

// ---- Movement ----

void charStartJump(Character* c, float verticalSpeed, bool isNewJump)
{
	c->speed.z = verticalSpeed;
	c->accel.z = c->cls->jumpGravityAcceleration;
	if (isNewJump)
		c->startingJumpHeight = c->obj.pos.z;
}

// Vector3Displacement.ResetSpeed: stops everything, deceleration override included.
void charResetSpeed(Character* c)
{
	c->accel = c->speed = c->maxSpeed = (Vec3){ 0, 0, 0 };
	c->hasOverrideDecel = false;
}

void charStartIdleMovement(Character* c)
{
	c->speed = (Vec3){ 0, 0, 0 };
	c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
	c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
}

// ---- Pushback ----

void charInitializePushback(Character* c, Impulse impulse, Vec3 normal)
{
	c->pbDir = normal;
	c->pbImpulse = impulse;
	c->pbCheckForMirror = false;
	c->pbWaitFrameForMirror = false;
}

void charApplyPushback(Character* c, Character* instigator)
{
	Vec3 d = c->pbDir;
	if (!c->canBePushedBack || (d.x == 0 && d.y == 0 && d.z == 0))
		return;
	Vec3 s = c->speed;
	float k = c->pbImpulse.speed * c->pbSpeedFactor;
	Vec3 v = { d.x * k, d.y * k, d.z * k };
	c->speed = (Vec3){ clampf(s.x + v.x, fminf(s.x, v.x), fmaxf(s.x, v.x)), clampf(s.y + v.y, fminf(s.y, v.y), fmaxf(s.y, v.y)),
	                   clampf(s.z + v.z, fminf(s.z, v.z), fmaxf(s.z, v.z)) };
	c->hasOverrideDecel = true;
	c->overrideDecel = (Vec3){ c->pbImpulse.deceleration, c->pbImpulse.deceleration, c->pbImpulse.deceleration };
	c->pbDecelOverrideTimer = 0.15f;
	c->pbInstigator = NULL;
	if (instigator) {
		c->pbInitialSpeed = c->speed;
		c->pbInstigator = instigator;
		c->pbLastPosition = c->obj.pos;
		c->pbCheckForMirror = instigator->canPushbackBeMirrored;
		c->pbWaitFrameForMirror = true;
	}
}

static void applyMirroredPushback(Character* c, Vec3 initialSpeed)
{
	c->pbIsMirrored = true;
	c->speed.x = -initialSpeed.x * 1.0f;
	c->hasOverrideDecel = true;
	c->overrideDecel = (Vec3){ c->pbImpulse.deceleration, c->pbImpulse.deceleration, c->pbImpulse.deceleration };
	c->pbDecelOverrideTimer = 0.15f;
}

static void resetMirroredPushback(Character* c)
{
	c->pbIsMirrored = false;
	c->hasOverrideDecel = false;
}

static void tickPushback(Character* c, Scene* s, float dt)
{
	(void)s;
	float before = c->pbDecelOverrideTimer;
	c->pbDecelOverrideTimer -= dt;
	if (before > 0 && c->pbDecelOverrideTimer <= 0)
		c->hasOverrideDecel = false;
	if (!c->pbCheckForMirror || !c->pbInstigator || !c->canBePushedBack)
		return;
	if (c->pbWaitFrameForMirror) {
		c->pbWaitFrameForMirror = false;
		return;
	}
	Vec3 d = c->pbDir, pf = c->col.correction, cc = c->col.camera;
	// (The game checks the camera's Y collision with the X signs here.)
	if ((d.x != 0 && pf.x != 0 && signi(d.x) != signi(pf.x)) || (d.y != 0 && pf.y != 0 && signi(d.y) != signi(pf.y)) ||
	    (d.x != 0 && cc.y != 0 && signi(d.x) != signi(cc.x)) || (d.z != 0 && pf.z != 0 && signi(d.z) != signi(pf.z))) {
		c->speed.x = 0;
		c->hasOverrideDecel = false;
		charInitializePushback(c->pbInstigator, c->pbImpulse, (Vec3){ -d.x, -d.y, -d.z });
		applyMirroredPushback(c->pbInstigator, c->pbInitialSpeed);
	}
	c->pbCheckForMirror = false;
}

// ---- Freezing, shaking, health ----

bool charStartFreeze(Character* c, float duration, bool forced)
{
	if (c->freezeIgnoreTimer > 0 && !forced)
		return false;
	c->freezeTimer = duration;
	c->freezeIgnoreTimer = duration * 2.0f;
	const TanmAnim* an = &c->anim.set->anims[c->anim.anim];
	const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
	if ((an->flags & TANM_ANIM_FREEZE_ON_ALLOWED) && !(f->flags & TANM_FRAME_FREEZABLE))
		c->waitingForFreezableFrame = true;
	else
		charSetPaused(c, true);
	c->displacementEnabled = false;
	return true;
}

void charStopFreeze(Character* c)
{
	c->freezeTimer = 0;
	c->waitingForFreezableFrame = false;
	charSetPaused(c, false);
	c->displacementEnabled = true;
}

static void tickFreezable(Character* c, float dt)
{
	if (charIsFrozen(c)) {
		c->freezeTimer -= dt;
		if (c->freezeTimer <= 0)
			charStopFreeze(c);
	}
	if (c->freezeIgnoreTimer > 0)
		c->freezeIgnoreTimer -= dt;
	if (c->waitingForFreezableFrame) {
		const TanmAnim* an = &c->anim.set->anims[c->anim.anim];
		const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
		if ((f->flags & TANM_FRAME_FREEZABLE) || !(an->flags & TANM_ANIM_FREEZE_ON_ALLOWED)) {
			charSetPaused(c, true);
			c->waitingForFreezableFrame = false;
		}
	}
}

void charTickFreezable(Character* c, float dt) { tickFreezable(c, dt); }

bool charObjectIsFreezable(const SceneObject* o)
{
	if (!o)
		return false;
	if (o->kind == OBJ_PLAYER || o->kind == OBJ_ENEMY)
		return true;
	return o->kind == OBJ_PROJECTILE && ((const Projectile*)o)->data->projClass != 0;
}

void charStartShake(Character* c, float duration, float frequency, float amplitude)
{
	c->shakeTimer = duration;
	c->shakeAmplitude = amplitude;
	c->shakeHalfCycleLength = frequency > 0 ? 1.0f / frequency * 0.5f : 0.0f;
	c->shakeHalfCycleTimer = 0;
	c->shakeDir = 1;
	c->animOffset = (Vec3){ 0, 0, 0 };
}

void charStopShake(Character* c)
{
	c->shakeTimer = 0;
	c->animOffset = (Vec3){ 0, 0, 0 };
}

static void tickShake(Character* c, float dt)
{
	if (!charIsShaking(c))
		return;
	c->shakeTimer -= dt;
	if (c->shakeTimer > 0) {
		c->animOffset = (Vec3){ 1.0f * c->shakeAmplitude * c->shakeDir, 0.0f * c->shakeAmplitude * c->shakeDir,
		                        0.0f * c->shakeAmplitude * c->shakeDir };
		c->shakeHalfCycleTimer += dt;
		if (c->shakeHalfCycleTimer >= c->shakeHalfCycleLength) {
			c->shakeDir = -c->shakeDir;
			c->shakeHalfCycleTimer -= c->shakeHalfCycleLength;
		}
	} else {
		charStopShake(c);
	}
}

static void tickDamageTaker(Character* c, float dt)
{
	if (!c->isInvulnerable || !(c->invulnerabilityTimer > 0))
		return;
	c->invulnerabilityTimer -= dt;
	if (c->invulnerabilityTimer <= 0) {
		c->isInvulnerable = false;
		c->invisibleFromBlinking = false;
	} else if (c->blinkWhenInvulnerable) {
		c->blinkAccumulatedTime += dt;
		float f = gSettings.damageTakerInvulnerabilityBlinkFrequency;
		if (c->blinkAccumulatedTime > f) {
			c->blinkAccumulatedTime -= f;
			c->invisibleFromBlinking = !c->invisibleFromBlinking;
		}
	}
}

static void setHP(Character* c, int hp)
{
	c->hp = hp < c->minHP ? c->minHP : hp > c->maxHP ? c->maxHP : hp;
}

// DamageTaker.Hurt (its health stat clamps HP).
static bool damageTakerHurt(Character* c, int damage)
{
	if (c->isInvulnerable || !c->canBeHurt)
		return false;
	setHP(c, c->hp - damage);
	if (!charIsDead(c) && c->invulnerableOnHurt) {
		c->isInvulnerable = true;
		c->invulnerabilityTimer = gSettings.damageTakerInvulnerabilityDuration;
		c->blinkAccumulatedTime = 0;
	}
	return true;
}

// DamageInfoEx.GetDamage
static float getDamage(const DamageInfo* d, const Character* victim)
{
	bool victimIsPlayer = victim->obj.kind == OBJ_PLAYER;
	float n = (victimIsPlayer && d->hasDamagePlayer) ? d->damagePlayer : d->damage;
	// (Hard difficulty doubles damage to players; survival modifiers and enemy ranks aren't used here.)
	if (victimIsPlayer && victim->scene && victim->scene->difficulty == 2)
		n *= 2.0f;
	return n;
}

bool charHurt(Character* c, Scene* s, const DamageInfo* d)
{
	(void)s;
	if (!d || !d->valid)
		return false;
	int damage = (int)getDamage(d, c);
	if (d->damageProperties & DAMAGE_FLAG_NO_IMMEDIATE_DAMAGE)
		damage = 0;
	return damageTakerHurt(c, damage);
}

void charDie(Character* c)
{
	setHP(c, 0);
	c->canBeHurt = false;
	c->canDoDamage = false;
}

void charRevive(Character* c)
{
	// Character.CanRevive is true for everyone ported.
	charStopFreeze(c);
	c->freezeIgnoreTimer = 0;
	c->minHP = 0;
	c->hp = c->maxHP;
	c->canBeHurt = true;
	c->isInvulnerable = false;
	c->blinkAccumulatedTime = 0;
	c->canDoDamage = true;
}

void charStartPreDeath(Character* c)
{
	if (c->cls->hasPreDeathFX) {
		// (The pre-death effect object isn't ported yet.)
		c->hasPreDeathTimer = true;
		c->preDeathTimer = c->cls->preDeathDuration;
	} else {
		c->hasPreDeathTimer = false;
	}
}

bool charUpdatePreDeath(Character* c, float dt)
{
	if (c->hasPreDeathTimer) {
		c->preDeathTimer -= dt;
		return c->preDeathTimer <= 0;
	}
	return true;
}

void charEnableFallOffBottomIfKO(Character* c)
{
	// (Flying vehicles aren't ported.) KO'd characters stop being held by the camera's bottom edge.
	if (charIsDead(c))
		c->collideWithCameraBottom = false;
}

// ---- Hits taken ----

static HitEvent* findHit(Character* c, int32_t attackId)
{
	for (int i = 0; i < c->hitCount; i++)
		if (c->hits[i].attackId == attackId)
			return &c->hits[i];
	return NULL;
}

static bool hitIgnore(const HitEvent* h)
{
	if (!h->multi)
		return true;
	if (!(h->multiHitTimer > 0))
		return !h->multiHitInfinite && h->multiHitQuantity <= 0;
	return true;
}

static HitEvent* addHit(Character* c)
{
	if (c->hitCount == c->hitCap) {
		int cap = c->hitCap ? c->hitCap * 2 : 32;
		HitEvent* h = realloc(c->hits, (size_t)cap * sizeof(HitEvent));
		if (!h)
			return NULL;
		c->hits = h;
		c->hitCap = cap;
	}
	return &c->hits[c->hitCount++];
}

void charAddHitToProcessed(Character* c, const DamageInfo* d)
{
	if (!d || !d->valid || d->attackId == 0)
		return;
	HitEvent* h = findHit(c, d->attackId);
	if (d->multiHitCount > 0 || damageMultiHitInfinite(d)) {
		if (h) {
			if (h->multi && (h->multiHitInfinite || h->multiHitQuantity > 0)) {
				if (!h->multiHitInfinite)
					h->multiHitQuantity--;
				h->multiHitTimer = d->multiHitDelay;
			}
		} else {
			bool inf = damageMultiHitInfinite(d);
			HitEvent* n = addHit(c);
			if (n)
				*n = (HitEvent){ d->attackId, true, inf, inf ? -1 : (d->multiHitCount - 1 > 1 ? d->multiHitCount - 1 : 1),
				                 d->multiHitDelay };
		}
	} else if (!h) {
		HitEvent* n = addHit(c);
		if (n)
			*n = (HitEvent){ d->attackId, false, false, 0, 0 };
	}
}

// GameObject2d.ShouldIgnoreAttack and Character's additions.
static bool shouldIgnoreAttack(Character* c, const DamageInfo* d)
{
	if (!d || !d->valid || d->attackId == 0)
		return true;
	HitEvent* h = findHit(c, d->attackId);
	if (h && hitIgnore(h))
		return true;
	// CanHitNewVictim: a frozen attacker can't hit anyone new.
	if (!h && d->owner && (d->owner->kind == OBJ_PLAYER || d->owner->kind == OBJ_ENEMY) && charIsFrozen((const Character*)d->owner))
		return true;
	// (Projectile owners and boss-only multi-hits aren't ported yet.)
	if ((d->multiHitCount > 0 || damageMultiHitInfinite(d)) && d->multiHitBossOnly && h && h->multi)
		return true;
	return false;
}

void charRegisterHit(Character* c) { c->hitsTowardKnockdown++; }
int charHitDirection(int reaction, const SceneObject* instigator, const SceneObject* victim, int normalDirection)
{
	switch (reaction) {
	case HIT_DIR_FACING:
		return instigator ? (instigator->flipped ? -1 : 1) : normalDirection;
	case HIT_DIR_INV_FACING:
		return -(instigator ? (instigator->flipped ? -1 : 1) : normalDirection);
	case HIT_DIR_RELATIVE_TO_PIVOT: {
		int n = instigator ? signi(victim->pos.x - instigator->pos.x) : normalDirection;
		if (n == 0)
			return charHitDirection(HIT_DIR_FACING, instigator, victim, normalDirection);
		return n;
	}
	case HIT_DIR_DISPLACEMENT: {
		// (any Actor2d: projectiles move by their displacement too)
		const Character* ic = (instigator && (instigator->kind == OBJ_PLAYER || instigator->kind == OBJ_ENEMY ||
		                                      instigator->kind == OBJ_PROJECTILE))
		                          ? (const Character*)instigator
		                          : NULL;
		int n = signi(ic ? ic->speed.x : (float)normalDirection);
		if (n == 0)
			return charHitDirection(HIT_DIR_FACING, instigator, victim, normalDirection);
		return n;
	}
	case HIT_DIR_VICTIM_BACKWARDS:
		return -(victim ? (victim->flipped ? -1 : 1) : normalDirection);
	case HIT_DIR_ALWAYS_LEFT:
		return -1;
	case HIT_DIR_ALWAYS_RIGHT:
		return 1;
	default:
		return 0;
	}
}

static bool isShieldBoxName(const char* n) { return !strcmp(n, "ShieldBox") || !strcmp(n, "BodyShieldBox"); }

static bool wasHitInValidShieldBox(const Character* c, const SceneObject* attacker, int vulnIndex)
{
	const char* n = charVulnBoxName(c, vulnIndex);
	if (!strcmp(n, "ShieldBox")) {
		if (attacker && (attacker->kind == OBJ_PLAYER || attacker->kind == OBJ_ENEMY)) {
			const Character* a = (const Character*)attacker;
			if (!charIsOnGround(a) && a->speed.x != 0)
				return (a->speed.x < 0) == !c->obj.flipped;
		}
		if (attacker) {
			if (charIsFacing(c, attacker)) {
				const Character* a = (const Character*)attacker;
				return charIsFacing(a, &c->obj);
			}
			return false;
		}
		return true;
	}
	return !strcmp(n, "BodyShieldBox");
}

// Character.ProcessVulnerabilityBoxCollisionsDetected (shield blocker setup).
void charFilterVulnerabilityHits(Character* c, const DamageInfo* d, int* boxes, int count)
{
	if (!d->canBeBlocked)
		return;
	int shield = -1;
	for (int i = 0; i < count; i++) {
		if (wasHitInValidShieldBox(c, d->owner, boxes[i])) {
			shield = boxes[i];
			break;
		}
	}
	if (shield == -1)
		return;
	for (int i = 0; i < count; i++)
		if (boxes[i] != shield)
			boxes[i] = -1;
}

bool attackResultDidDamage(const AttackResult* r)
{
	switch (r->result) {
	case RESULT_HURT: case RESULT_POKE_HURT: case RESULT_KNOCKDOWN: case RESULT_JUGGLE: case RESULT_ARMORED:
	case RESULT_FALL_IN_HOLE: case RESULT_FROZEN: case RESULT_PARADOX_CRYSTAL_FROZEN: case RESULT_BURNT:
	case RESULT_ELECTROCUTED: case RESULT_SQUISHED:
		return true;
	default:
		return false;
	}
}

static void internalProcessAttackResult(Character* c, Scene* s, AttackResult* r, int prevHP)
{
	(void)prevHP;
	c->pendingHit = *r;
	c->cvt->processAttackResult(c, s, r, true);
	sceneBroadcast(s, &c->obj, MSG_ATTACK_RESULT, r);
}

void charProcessAttackResult(Character* c, Scene* s, const AttackResult* r, bool local)
{
	(void)local;
	if (r->result == RESULT_KNOCKDOWN && r->damage.isKnockdownThrown && c->thrownAttack) {
		c->isThrownByOpponent = true;
		c->currentAttackDamage = damageInfoGenerate(c->thrownAttack, &c->obj);
	}
	// PlayProcessedAttackSounds (CanDie is true for everyone ported)
	bool flag = r->victimHasJustDied;
	if (!charIsDead(c) || flag) {
		if (r->result == RESULT_HURT || r->result == RESULT_JUGGLE || r->result == RESULT_ARMORED)
			scenePlaySound(s, c->cls->hurtSound);
		else if (r->result == RESULT_KNOCKDOWN)
			scenePlaySound(s, c->cls->knockdownSound);
	}
	if (charIsDead(c) && flag)
		scenePlaySound(s, c->cls->deathSound);
	if (charIsDead(c) && !flag && r->damage.valid && r->damage.damageType != DAMAGE_NO_KO)
		scenePlaySound(s, c->cls->hurtSound);
}

static void internalHurt(Character* c, Scene* s, const DamageInfo* dIn, AttackResult* r)
{
	bool wasAlive = !charIsDead(c);
	int currentHP = c->hp;
	DamageInfo dmg = *dIn;
	float damage = getDamage(&dmg, c);
	bool noKO = c->hasArmorNoKO || (c->currentAttack && c->currentAttack->attackerEffect == ATTACKER_EFFECT_ARMOR_NO_KO);
	if (canBeArmored(c) && noKO && (float)c->hp <= damage) {
		if (c->obj.kind == OBJ_PLAYER) {
			dmg.hasDamagePlayer = true;
			dmg.damagePlayer = (float)(c->hp - 1);
		} else {
			dmg.damage = (float)(c->hp - 1);
		}
	}
	if (!c->cvt->hurt(c, s, &dmg))
		return;
	bool ko = charIsDead(c);
	uint8_t t = dmg.damageType;
	if (!ko && charIsCurrentlyArmored(c) && t != DAMAGE_HOLE && t != DAMAGE_SQUISHED)
		r->result = RESULT_ARMORED;
	else if (t == DAMAGE_DIZZY)
		r->result = RESULT_DIZZY;
	else if (t == DAMAGE_HOLE)
		r->result = RESULT_FALL_IN_HOLE;
	else if (t != DAMAGE_NORMAL && t != DAMAGE_POKE_DAMAGE && t != DAMAGE_STOMACH && t != DAMAGE_NO_KO &&
	         t != DAMAGE_NO_KO_GRAB_ANTIC && t != DAMAGE_FREEZE && t != DAMAGE_PARADOX_CRYSTAL_FREEZE && t != DAMAGE_BURN &&
	         t != DAMAGE_ELECTRIC && t != DAMAGE_SQUISHED)
		r->result = RESULT_KNOCKDOWN;
	else if ((t == DAMAGE_FREEZE || t == DAMAGE_PARADOX_CRYSTAL_FREEZE || t == DAMAGE_BURN || t == DAMAGE_ELECTRIC ||
	          t == DAMAGE_SQUISHED) && 0)
		r->result = RESULT_KNOCKDOWN; // (no character ported takes these specially)
	else if (c->cvt->isInStateKnockdown(c) && (c->cls->juggleHitLimit >= 0 || c->juggleHitCount < c->cls->juggleHitLimit)) {
		c->juggleHitCount++;
		r->result = RESULT_JUGGLE;
	} else if (ko && t == DAMAGE_NO_KO_GRAB_ANTIC && !c->cls->canBeGrabbed)
		r->result = RESULT_KNOCKDOWN;
	else if (ko && t != DAMAGE_NO_KO && t != DAMAGE_NO_KO_GRAB_ANTIC)
		r->result = RESULT_KNOCKDOWN;
	else if (t == DAMAGE_POKE_DAMAGE)
		r->result = RESULT_POKE_HURT;
	else if (c->cls->canKnockdown && t != DAMAGE_NO_KO && t != DAMAGE_NO_KO_GRAB_ANTIC &&
	         c->knockdownPostRecoveryIgnoreTimer <= 0 &&
	         (dmg.isKnockdown || (c->cls->knockdownThreshold >= 0 && c->hitsTowardKnockdown >= c->cls->knockdownThreshold)))
		r->result = RESULT_KNOCKDOWN;
	else if (!c->cvt->isInStateKO(c))
		r->result = RESULT_HURT;
	else
		r->result = RESULT_UNAFFECTED;
	r->wasOnGround = charIsOnGround(c);
	r->victimHasJustDied = c->obj.kind != OBJ_BREAKABLE && charIsDead(c) && wasAlive; // (Breakable.CanDie is false)
	internalProcessAttackResult(c, s, r, currentHP);
}

AttackResult charApplyAttack(Character* c, Scene* s, Character* attacker, int attackBoxIndex, const DamageInfo* d,
                             int vulnIndex)
{
	AttackResult r = { 0 };
	r.result = RESULT_UNAFFECTED;
	if (shouldIgnoreAttack(c, d))
		return r; // AttackResult.Unaffected (no victim)
	// CreateDefaultAttackResult
	r.valid = true;
	r.victim = &c->obj;
	r.damage = *d;
	r.result = RESULT_UNAFFECTED;
	Rect attackBox = { 0 };
	if (attacker) {
		attackBox = charAttackBox(attacker, attackBoxIndex);
		// GetAdjustedIncomingAttackBox (3D): moved by the depth difference.
		attackBox.y += (int)(c->obj.pos.y - attacker->obj.pos.y);
	}
	r.overlap = rectIntersect(charVulnBox(c, vulnIndex, true), attackBox);
	int reaction = d->attack ? d->attack->hitDirectionType : HIT_DIR_RELATIVE_TO_PIVOT;
	r.normal = (Vec3){ 1.0f * (float)charHitDirection(reaction, d->owner, &c->obj, signi(c->obj.pos.x - attacker->obj.pos.x)), 0, 0 };
	c->lastAttacker = &attacker->obj;
	if (d->canBeBlocked && wasHitInValidShieldBox(c, d->owner, vulnIndex)) {
		charAddHitToProcessed(c, d);
		charBlockIncomingAttack(c, s, &r);
		return r;
	}
	if (isShieldBoxName(charVulnBoxName(c, vulnIndex))) {
		if (!d->canBeBlocked && !strcmp(charVulnBoxName(c, vulnIndex), "ShieldBox")) {
			AttackResult u = { 0 };
			u.result = RESULT_UNAFFECTED;
			return u;
		}
		charAddHitToProcessed(c, d);
		charBlockIncomingAttack(c, s, &r);
		return r;
	}
	charAddHitToProcessed(c, d);
	bool hurts = ((int)getDamage(d, c) > 0 && !(d->damageProperties & DAMAGE_FLAG_CUSTOM_HURT)) ||
	             (d->damageProperties & DAMAGE_FLAG_ALWAYS_HURT);
	bool notInvincible = !c->currentAttack || !attackIsInvincible(c->currentAttack);
	if (hurts && notInvincible) {
		if (getDamage(d, c) > 0)
			charRegisterHit(c);
		internalHurt(c, s, d, &r);
	} else if (d->damageType == DAMAGE_SLIP) {
		r.result = RESULT_SLIPPED;
		internalProcessAttackResult(c, s, &r, c->hp);
	} else if (d->damageType == DAMAGE_POKE_TRIGGER) {
		r.result = RESULT_POKE_TRIGGERED;
		internalProcessAttackResult(c, s, &r, c->hp);
	}
	return r;
}

bool charIsShieldBox(const Character* c, int vulnIndex)
{
	return vulnIndex >= 0 && vulnIndex < charVulnBoxCount(c) && isShieldBoxName(charVulnBoxName(c, vulnIndex));
}

bool charApplyAttackDirect(Character* c, Scene* s, Vec3 origin, const DamageInfo* d, int vulnIndex)
{
	if (shouldIgnoreAttack(c, d))
		return false;
	if (charIsShieldBox(c, vulnIndex))
		return false;
	AttackResult r = { 0 };
	r.valid = true;
	r.victim = &c->obj;
	r.damage = *d;
	r.result = RESULT_UNAFFECTED;
	int reaction = d->attack ? d->attack->hitDirectionType : HIT_DIR_RELATIVE_TO_PIVOT;
	r.normal = (Vec3){ 1.0f * (float)charHitDirection(reaction, d->owner, &c->obj, signi(c->obj.pos.x - origin.x)), 0, 0 };
	charAddHitToProcessed(c, d);
	c->lastAttacker = d->owner;
	bool hurts = (int)getDamage(d, c) > 0 || (d->damageProperties & DAMAGE_FLAG_ALWAYS_HURT);
	bool notInvincible = !c->currentAttack || !attackIsInvincible(c->currentAttack);
	// (A projectile's owner only: no projectile hits directly.)
	if (hurts && notInvincible) {
		if (getDamage(d, c) > 0)
			charRegisterHit(c);
		internalHurt(c, s, d, &r);
		return true;
	}
	return false;
}

// Character.BlockIncomingAttack (OnAttackBlock / StartBlockedHit)
void charBlockIncomingAttack(Character* c, Scene* s, AttackResult* r)
{
	charInitializePushback(c, r->damage.pushbackImpulse, r->normal);
	charApplyPushback(c, (Character*)attackResultInstigator(r));
	c->hasStartedHitReaction = true;
	if (c->obj.visibleOnScreen)
		scenePlaySound(s, c->cls->blockSound);
	r->result = RESULT_BLOCKED;
	c->pendingHit = *r;
	c->cvt->processAttackResult(c, s, r, true);
}

void charOnAttackOutcome(Character* c, Scene* s, const AttackResult* r)
{
	if (r->result == RESULT_UNAFFECTED)
		return;
	attackResultSpawnHitFX(s, r);
	if (!r->valid || !r->victim || (!attackResultDidDamage(r) && r->result != RESULT_BLOCKED))
		return;
	if (c->currentAttackDamage.valid)
		c->currentAttackDamage.hasHit = true;
	const AttackStats* a = c->currentAttack;
	if (a) {
		if (a->displacementStopOnImpact) {
			c->speed.x = 0;
			c->maxSpeed.x = 0;
		}
		if (a->attackerVerticalImpulseOnHit > 0)
			c->speed.z = a->attackerVerticalImpulseOnHit;
		if (a->attackerHorizontalSpeedFactorOnHit != 1) {
			float f = a->attackerHorizontalSpeedFactorOnHit;
			c->speed = (Vec3){ c->speed.x * f, c->speed.y * f, c->speed.z };
			c->maxSpeed = (Vec3){ c->maxSpeed.x * f, c->maxSpeed.y * f, c->maxSpeed.z };
		}
	}
}

static void applyHitFreeze(Character* c, Scene* s, const AttackResult* r)
{
	(void)s;
	float duration = r->damage.valid ? r->damage.freezeDuration : 0;
	if (!(duration > 0))
		return;
	if (c->cvt->canBeFrozen(c)) {
		bool ok = charStartFreeze(c, duration, false);
		if (ok && c->syncedReactionTarget)
			charStartFreeze(c->syncedReactionTarget, duration, true);
	}
	SceneObject* inst = attackResultInstigator(r);
	if (inst && (inst->kind == OBJ_PLAYER || inst->kind == OBJ_ENEMY)) {
		Character* ic = (Character*)inst;
		if (ic->cvt->canBeFrozen(ic)) {
			bool ok = charStartFreeze(ic, duration, false);
			if (ok && ic->cvt->isInSynchronizedAttackAsVictim(ic) && ic->syncedReactionInstigator)
				charStartFreeze(ic->syncedReactionInstigator, duration, true);
		}
	} else if (charObjectIsFreezable(inst)) {
		charStartFreeze((Character*)inst, duration, false); // (a freezable projectile: no character checks)
	}
}

void charStartNormalHit(Character* c, Scene* s, bool isInstantaneous)
{
	AttackResult pending = c->pendingHit;
	if (isInstantaneous) {
		c->instantaneousHit = pending;
		if (c->instantaneousHit.valid)
			c->instantaneousHit.isInstantaneous = true;
	} else {
		c->currentHit = pending;
	}
	if (pending.valid) {
		applyHitFreeze(c, s, &pending);
		charInitializePushback(c, pending.damage.pushbackImpulse, pending.normal);
		c->hurtDuration = pending.damage.hurtDuration * c->cls->hurtDurationFactor;
		if (pending.damage.attack)
			sceneCameraShake(s, pending.damage.attack->cameraShakeIntensity[0], pending.damage.attack->cameraShakeIntensity[1],
			                 pending.damage.attack->cameraShakeDuration);
	}
	c->hasStartedHitReaction = false;
	if (!isInstantaneous && c->cameraCollisionsEnabledBeforeHit < 0)
		c->cameraCollisionsEnabledBeforeHit = (c->collisionMask & COL_CAMERA) != 0;
}

void charUpdateNormalHit(Character* c, Scene* s, float dt)
{
	(void)s;
	(void)dt;
	if (charIsFrozen(c) || c->hasStartedHitReaction)
		return;
	if (!charIsDead(c) || c->cls->applyPushbackOnKO) {
		bool canBePushedBack = c->canBePushedBack;
		if (c->cls->applyPushbackOnKO)
			c->canBePushedBack = true;
		charApplyPushback(c, (Character*)attackResultInstigator(&c->currentHit));
		if (c->cls->applyPushbackOnKO)
			c->canBePushedBack = canBePushedBack;
		if (!charIsDead(c) && c->cls->shakeOnHurt)
			charStartShake(c, gSettings.hitShakeDuration, gSettings.hitShakeFrequency, gSettings.hitShakeAmplitude);
	}
	if (c->obj.visibleOnScreen && c->cls->canCollideWithCamera)
		c->collisionMask |= COL_CAMERA;
	c->hasStartedHitReaction = true;
}

void charStopNormalHit(Character* c, bool isInstantaneous)
{
	if (!c->instantaneousHit.valid)
		c->currentHit.valid = false;
	else
		c->instantaneousHit.valid = false; // (_replicateInstantaneousHitReceivedResult is always false offline)
	if (!isInstantaneous) {
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		if (c->cameraCollisionsEnabledBeforeHit >= 0) {
			if (c->cameraCollisionsEnabledBeforeHit)
				c->collisionMask |= COL_CAMERA;
			c->cameraCollisionsEnabledBeforeHit = -1;
		}
	}
}

void charStartKnockdownHit(Character* c, Scene* s)
{
	c->currentHit = c->pendingHit;
	if (c->currentHit.valid) {
		applyHitFreeze(c, s, &c->currentHit);
		c->hitsTowardKnockdown = 0;
		if (c->cls->knockdownGrantInvulnerability)
			c->canBeHurt = false;
		const DamageInfo* d = &c->currentHit.damage;
		SceneObject* inst = attackResultInstigator(&c->currentHit);
		if (!d->valid || d->faceInstigatorOnHit) {
			if (d->valid && d->attack && d->attack->hitDirectionType == HIT_DIR_FACING && inst)
				charSetFlipped(c, !inst->flipped);
			else
				charFaceObject(c, inst);
		} else if (c->currentHit.normal.x != 0) {
			charSetFlipped(c, c->currentHit.normal.x > 0);
		}
		if (c->currentHit.normal.x != 0 || c->currentHit.normal.y != 0 || c->currentHit.normal.z != 0) {
			c->knockdownDirection[0] = c->currentHit.normal.x;
			c->knockdownDirection[1] = c->currentHit.normal.y;
			c->knockdownHasDirection = true;
		}
		if (d->valid && d->attack && d->attack->cameraShakeDuration > 0)
			sceneCameraShake(s, d->attack->cameraShakeIntensity[0], d->attack->cameraShakeIntensity[1], d->attack->cameraShakeDuration);
		if (d->valid && d->knockdownVerticalRepositionHeight > 0)
			c->obj.pos.z = c->obj.pos.z + d->knockdownVerticalRepositionHeight;
	}
	c->hasStartedHitReaction = false;
	c->hasBounced = false;
	if (c->cameraCollisionsEnabledBeforeHit < 0)
		c->cameraCollisionsEnabledBeforeHit = (c->collisionMask & COL_CAMERA) != 0;
}

void charUpdateKnockdownHit(Character* c, Scene* s, float dt)
{
	(void)s;
	(void)dt;
	if (charIsFrozen(c) || c->hasStartedHitReaction || c->isKnockdownHitPaused)
		return;
	if (c->currentHit.valid && c->currentHit.damage.valid) {
		const DamageInfo* d = &c->currentHit.damage;
		Impulse h = c->hasCustomKnockdownImpulses ? c->customKnockdownHorizontal : d->knockdownHorizontalImpulse;
		Impulse v = c->hasCustomKnockdownImpulses ? c->customKnockdownVertical : d->knockdownVerticalImpulse;
		float scale = c->cls->knockdownImpulseScale;
		if (!c->knockdownHasDirection)
			c->speed = (Vec3){ h.speed * (float)(-charHValue(c)) * scale, 0.0f * scale, v.speed * scale };
		else
			c->speed = (Vec3){ h.speed * c->knockdownDirection[0] * scale, h.speed * c->knockdownDirection[1] * scale, v.speed * scale };
		float mx = h.deceleration == 0 ? c->speed.x : 0;
		float my = h.deceleration == 0 ? c->speed.y : 0;
		c->maxSpeed = (Vec3){ mx * scale, my * scale, c->cls->gravityMaxSpeed };
		if (!c->knockdownHasDirection)
			c->accel = (Vec3){ h.deceleration, 0, c->cls->gravityAcceleration };
		else
			c->accel = (Vec3){ h.deceleration * fabsf(c->knockdownDirection[0]), h.deceleration * fabsf(c->knockdownDirection[1]),
			                   c->cls->gravityAcceleration };
		SceneObject* inst = attackResultInstigator(&c->currentHit);
		c->checkKnockdownPushbackMirror = (inst && (inst->kind == OBJ_PLAYER || inst->kind == OBJ_ENEMY))
		                                      ? ((Character*)inst)->canPushbackBeMirrored
		                                      : false;
		c->waitFrameForKnockdownPushbackMirror = true;
	}
	if (c->obj.visibleOnScreen && c->cls->canCollideWithCamera)
		c->collisionMask |= COL_CAMERA;
	c->hasStartedHitReaction = true;
}

// Character.BounceOffCameraBounds
static void bounceOffCameraBounds(Character* c, Scene* s)
{
	if (c->col.camera.x != 0 && c->maxSpeed.x != 0 && signi(c->maxSpeed.x) == -signi(c->col.camera.x)) {
		float k = 1.0f; // (survival camera blocks only)
		c->speed.x = -c->speed.x * k;
		c->maxSpeed.x = -c->maxSpeed.x * k;
		if (fabsf(c->speed.x) > 100) {
			Rect bounds = sceneScreenZone(s); // GetCollisionBounds
			bool left = c->obj.pos.x < s->camera->x + CAMERA_FRAME_W / 2.0f; // CenterPos
			FX* fx = fxSpawn(s, gSettings.hitVFXPath, (Vec3){ (float)(bounds.x + (!left ? bounds.w : 0)), c->obj.pos.y - 0.1f,
			                                                c->obj.pos.z + c->cls->hitSparkWallOffsetZ });
			if (fx) {
				fxPlay(fx, "Hitsparkwall");
				fx->obj.flipped = c->speed.x < 0;
			}
			scenePlaySound(s, c->cls->bounceSound);
		}
	} else if (c->col.camera.y != 0 && c->maxSpeed.y != 0 && signi(c->maxSpeed.y) == -signi(c->col.camera.y)) {
		c->speed.y = -c->speed.y;
		c->maxSpeed.y = -c->maxSpeed.y;
	}
}

static void checkKnockdownPushbackMirror(Character* c)
{
	if (!c->checkKnockdownPushbackMirror)
		return;
	if (c->waitFrameForKnockdownPushbackMirror) {
		c->waitFrameForKnockdownPushbackMirror = false;
		return;
	}
	SceneObject* inst = attackResultInstigator(&c->pendingHit);
	if (c->col.correction.x != 0 && inst && (inst->kind == OBJ_PLAYER || inst->kind == OBJ_ENEMY)) {
		Character* ic = (Character*)inst;
		if (charIsOnGround(ic) && ic->currentAttack && !impulseIsEmpty(ic->currentAttack->pushbackImpulse)) {
			charInitializePushback(ic, ic->currentAttack->pushbackImpulse, (Vec3){ 1.0f * (float)-charHValue(ic), 0, 0 });
			charApplyPushback(ic, NULL);
		}
	}
	c->checkKnockdownPushbackMirror = false;
}

static void checkWallSplat(Character* c, Scene* s)
{
	if (charIsDead(c) && c->cvt->canWallSplat(c) && c->col.correction.x != 0 && fabsf(c->speed.x) > 100) {
		FX* fx = fxSpawn(s, gSettings.hitVFXPath, (Vec3){ c->obj.pos.x, c->obj.pos.y - 0.1f, c->obj.pos.z + c->cls->hitSparkWallOffsetZ });
		if (fx) {
			fxPlay(fx, "Hitsparkwall");
			fx->obj.flipped = c->speed.x < 0;
		}
		scenePlaySound(s, c->cls->bounceSound);
		c->cvt->wallSplat(c, s);
	}
}

void charPostUpdateKnockdownHit(Character* c, Scene* s, float dt)
{
	(void)dt;
	if (c->hasStartedHitReaction) {
		bounceOffCameraBounds(c, s);
		checkKnockdownPushbackMirror(c);
		checkWallSplat(c, s);
	}
}

void charStopKnockdownHit(Character* c)
{
	if (c->cls->knockdownGrantInvulnerability)
		c->canBeHurt = true;
	c->collisionMask &= (uint16_t)~COL_CAMERA;
	if (c->cameraCollisionsEnabledBeforeHit >= 0) {
		if (c->cameraCollisionsEnabledBeforeHit)
			c->collisionMask |= COL_CAMERA;
		c->cameraCollisionsEnabledBeforeHit = -1;
	}
	c->juggleHitCount = 0;
	c->knockdownHasDirection = false;
	c->knockdownDirection[0] = c->knockdownDirection[1] = 0;
	c->knockdownPostRecoveryIgnoreTimer = c->cls->knockdownPostRecoveryIgnoreDuration;
	c->currentHit.valid = false;
	c->isThrownByOpponent = false;
	c->currentAttackDamage.valid = false;
	c->hasCustomKnockdownImpulses = false;
	c->isKnockdownHitPaused = false;
}

void charStartKnockdownBounce(Character* c, Scene* s, bool useFactor)
{
	float n = 1;
	Impulse h = c->cls->groundHorizontalBounce, v = c->cls->groundVerticalBounce;
	if (useFactor && c->currentHit.valid && c->currentHit.damage.valid) {
		const DamageInfo* d = &c->currentHit.damage;
		n = d->knockdownGroundBounceFactor;
		if (!impulseIsEmpty(d->knockdownGroundHorizontalBounceOverride))
			h = d->knockdownGroundHorizontalBounceOverride;
		if (!impulseIsEmpty(d->knockdownGroundVerticalBounceOverride))
			v = d->knockdownGroundVerticalBounceOverride;
	}
	float scale = c->cls->knockdownImpulseScale;
	c->speed = (Vec3){ h.speed * signf(c->speed.x) * n * scale, 0.0f * scale, v.speed * n * scale };
	c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
	c->accel = (Vec3){ h.deceleration, 0, c->cls->gravityAcceleration };
	c->hasBounced = true;
	scenePlaySound(s, c->cls->bounceSound);
}

void charStartWallSplat(Character* c)
{
	charResetSpeed(c);
	c->canBeHurt = false;
	c->localTimer = gSettings.wallSplatDuration;
}

bool charUpdateWallSplat(Character* c, float dt)
{
	if (c->localTimer > 0) {
		c->localTimer -= dt;
		if (c->localTimer <= 0) {
			c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
			c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
			return true;
		}
	}
	return false;
}

void charEndWallSplat(Character* c) { c->canBeHurt = true; }

void charApplyThrownImpulse(Character* c)
{
	charSetFlipped(c, !c->obj.flipped);
	c->speed = (Vec3){ c->thrownHorizontalImpulse.speed * (float)(-charHValue(c)) * c->thrownImpulseFactors[0],
	                   c->thrownDepthImpulse.speed, c->thrownVerticalImpulse.speed * c->thrownImpulseFactors[1] };
	c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, c->cls->gravityMaxSpeed };
	c->accel = (Vec3){ c->thrownHorizontalImpulse.deceleration, c->thrownDepthImpulse.deceleration, c->cls->gravityAcceleration };
}

void charStartThrownBounce(Character* c, Scene* s)
{
	float scale = c->cls->knockdownImpulseScale;
	Impulse h = c->cls->thrownBounceHorizontalBounce, v = c->cls->thrownBounceVerticalBounce;
	c->speed = (Vec3){ h.speed * signf(c->speed.x) * scale, 0.0f * scale, v.speed * scale };
	c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
	c->accel = (Vec3){ h.deceleration, 0, c->cls->gravityAcceleration };
	sceneCameraShake(s, gSettings.thrownBounceShakeIntensity[0], gSettings.thrownBounceShakeIntensity[1],
	                 gSettings.thrownBounceShakeDuration);
	c->cvt->hurt(c, s, &c->reactionDamage);
	if (charIsDead(c)) {
		SceneObject* o = sceneSpawnByPath(s, sceneSelectRandomizedFX(s, &gSettings.particleGroundKOVFXPath),
		                                  (Vec3){ c->obj.pos.x, c->obj.pos.y - 0.1f, c->obj.pos.z });
		if (o)
			sceneSetObjectFlipped(o, c->obj.flipped);
	}
	c->hasBounced = true;
	scenePlaySound(s, c->cls->bounceSound);
}

void charStopThrown(Character* c)
{
	c->collisionMask &= (uint16_t)~COL_CAMERA;
	if (c->cameraCollisionsEnabledBeforeHit >= 0) {
		if (c->cameraCollisionsEnabledBeforeHit)
			c->collisionMask |= COL_CAMERA;
		c->cameraCollisionsEnabledBeforeHit = -1;
	}
	c->isThrownByOpponent = false;
	c->syncedReactionInstigator = NULL;
	c->currentAttackDamage.valid = false;
}

void charUpdateGrabReaction(Character* c, Scene* s, float dt)
{
	(void)s;
	(void)dt;
	// Without playfield passive speeds (conveyors), only a player grabber moves its victim along.
	if (c->grabInstigator && c->grabInstigator->obj.kind == OBJ_PLAYER)
		c->obj.pos = charGrabVictimPosition(c->grabInstigator);
}

Vec3 charGrabVictimPosition(const Character* c)
{
	float ox = c->cls->grabVictimOffset[0], oy = c->cls->grabVictimOffset[1];
	if (c->obj.flipped)
		ox = -ox;
	return (Vec3){ c->obj.pos.x + ox, c->obj.pos.y + oy, c->obj.pos.z + 0 };
}

// Character.IsGrabVictimInRange
bool charIsGrabVictimInRange(const Character* c, const Character* victim)
{
	if (victim->obj.pos.z != c->obj.pos.z)
		return false;
	float dx = victim->obj.pos.x - c->obj.pos.x, dy = victim->obj.pos.y - c->obj.pos.y;
	float d = dx * dx + dy * dy;
	float reach = fmaxf(c->cls->grabReach[0], c->cls->grabReach[1]) + fmaxf(victim->cls->grabZone[0], victim->cls->grabZone[1]);
	return d < reach * reach && ellipseCollide(c->obj.pos.x, c->obj.pos.y, c->cls->grabReach[0], c->cls->grabReach[1],
	                                           victim->obj.pos.x, victim->obj.pos.y, victim->cls->grabZone[0],
	                                           victim->cls->grabZone[1]);
}

void charStartGrabReactionV(Character* c, Scene* s, Character* attacker)
{
	if (c->cvt->startGrabReaction)
		c->cvt->startGrabReaction(c, s, attacker);
	else
		charStartGrabReaction(c, s, attacker);
}

void charStopGrabReactionV(Character* c, Scene* s, int reason)
{
	if (c->cvt->stopGrabReaction)
		c->cvt->stopGrabReaction(c, s, reason);
	else
		charStopGrabReaction(c, s, reason);
}

void charStopGrabV(Character* c, Scene* s, int reason)
{
	if (c->cvt->stopGrab)
		c->cvt->stopGrab(c, s, reason);
	else
		charStopGrab(c, s, reason);
}

bool charStartGrab(Character* c, Scene* s)
{
	if (c->grabTarget)
		charStartGrabReactionV(c->grabTarget, s, c);
	return true;
}

void charStopGrab(Character* c, Scene* s, int reason)
{
	if ((reason == STOP_GRAB_ATTACKER_INTERRUPTED || reason == STOP_GRAB_AUTHORITATIVE_REPLICATION) && c->grabTarget &&
	    c->grabTarget->obj.active)
		charStopGrabReactionV(c->grabTarget, s, reason);
	c->grabTarget = NULL;
}

void charStartGrabReaction(Character* c, Scene* s, Character* attacker)
{
	if (!attacker)
		return;
	if (c->grabInstigator != attacker) {
		if (c->grabInstigator)
			charStopGrabV(c->grabInstigator, s, STOP_GRAB_SIMULTANEOUS_ARBITRATION);
		c->grabInstigator = attacker;
	}
	charSetFlipped(c, !attacker->obj.flipped);
	c->obj.pos = charGrabVictimPosition(attacker);
}

void charStopGrabReaction(Character* c, Scene* s, int reason)
{
	if (reason == STOP_GRAB_VICTIM_INTERRUPTED && c->grabInstigator && c->grabInstigator->obj.active)
		charStopGrabV(c->grabInstigator, s, reason);
	charRepositionOutsideWalls(c, s);
	c->grabInstigator = NULL;
}

static void enableCameraCollisionsForThrow(Character* c)
{
	if (c->cameraCollisionsEnabledBeforeHit < 0)
		c->cameraCollisionsEnabledBeforeHit = (c->collisionMask & COL_CAMERA) != 0;
	if (c->cls->canCollideWithCamera)
		c->collisionMask |= COL_CAMERA;
}

void charStartThrown(Character* c, Scene* s, Character* instigator, Vec3 startPosition, float dir, Impulse horizontal,
                     Impulse vertical, const float impulseFactors[2], Impulse depth, const DamageInfo* throwDamage)
{
	(void)dir;
	if (instigator) {
		c->obj.pos = startPosition;
		charRepositionOutsideWalls(c, s);
		charSetFlipped(c, instigator->obj.flipped);
		c->syncedReactionInstigator = instigator;
	}
	charResetSpeed(c);
	c->hasBounced = false;
	c->isThrownByOpponent = true;
	c->thrownHorizontalImpulse = horizontal;
	c->thrownVerticalImpulse = vertical;
	c->thrownImpulseFactors[0] = impulseFactors[0];
	c->thrownImpulseFactors[1] = impulseFactors[1];
	c->thrownDepthImpulse = depth;
	c->reactionDamage = *throwDamage;
	c->currentAttackDamage = damageInfoGenerate(c->thrownAttack, &c->obj);
	enableCameraCollisionsForThrow(c);
}

void charUpdateThrown(Character* c, Scene* s, float dt)
{
	charUpdateGrabReaction(c, s, dt);
	bounceOffCameraBounds(c, s);
}

bool charStartSlammed(Character* c, Scene* s, const DamageInfo* slamDamage)
{
	(void)s;
	Character* g = c->grabInstigator;
	if (!g)
		return false;
	c->obj.pos = (Vec3){ g->obj.pos.x, g->obj.pos.y - 0.1f, g->obj.pos.z };
	charSetFlipped(c, g->obj.flipped);
	c->syncedReactionInstigator = g;
	charResetSpeed(c);
	c->isThrownByOpponent = true;
	c->reactionDamage = *slamDamage;
	c->currentAttackDamage = damageInfoGenerate(c->slammedAttack, &c->obj);
	return true;
}

bool charUpdateSlammed(Character* c, Scene* s, float dt)
{
	charUpdateGrabReaction(c, s, dt);
	if (c->anim.finished) {
		c->cvt->hurt(c, s, &c->reactionDamage);
		return true;
	}
	return false;
}

void charStopSlammed(Character* c, Scene* s)
{
	c->isThrownByOpponent = false;
	c->syncedReactionInstigator = NULL;
	c->currentAttackDamage.valid = false;
	charRepositionOutsideWalls(c, s);
}

bool charStartTossed(Character* c)
{
	Character* g = c->grabInstigator;
	if (!g)
		return false;
	c->obj.pos = (Vec3){ g->obj.pos.x, g->obj.pos.y - 0.1f, g->obj.pos.z };
	charSetFlipped(c, !g->obj.flipped);
	c->syncedReactionInstigator = g;
	charResetSpeed(c);
	c->tossScaleTimer = 0;
	c->tossScaleStepCount = 0;
	return true;
}

bool charUpdateTossed(Character* c, Scene* s, float dt)
{
	const TanmAnim* an = &c->anim.set->anims[c->anim.anim];
	if (c->anim.frame == (int)an->frameCount - 1 && c->tossScaleTimer == 0)
		c->tossScaleTimer = gSettings.tossScaleStepDuration;
	if (c->tossScaleTimer <= 0) {
		charUpdateGrabReaction(c, s, dt);
	} else {
		c->tossScaleTimer -= dt;
		if (c->tossScaleTimer <= 0) {
			c->tossScaleStepCount++;
			if (c->tossScaleStepCount <= (float)gSettings.tossScaleStepCount) {
				// Easing.EaseIn (quadratic) from the smallest to the largest scale; the pivot offset is zero for
				// every character, so the hitboxes don't move.
				float t = c->tossScaleStepCount / (float)gSettings.tossScaleStepCount;
				c->scale = gSettings.tossScaleValues.min + (gSettings.tossScaleValues.max - gSettings.tossScaleValues.min) * t * t;
				c->renderLayer = "AboveForeground"; // GameSettings.TossedOverridePriority
				c->tossScaleTimer = gSettings.tossScaleStepDuration;
			}
		}
	}
	return c->tossScaleStepCount > (float)gSettings.tossScaleStepCount;
}

void charStopTossed(Character* c)
{
	c->scale = 1;
	c->renderLayer = NULL;
	c->isThrownByOpponent = false;
	c->syncedReactionInstigator = NULL;
}

void charStartSuplexed(Character* c, float dir, const DamageInfo* suplexDamage)
{
	Character* g = c->grabInstigator;
	if (g) {
		c->obj.pos = (Vec3){ g->obj.pos.x, g->obj.pos.y - 0.1f, g->obj.pos.z };
		charSetFlipped(c, dir > 0);
	}
	c->syncedReactionInstigator = g;
	charResetSpeed(c);
	c->hasBounced = false;
	c->isThrownByOpponent = true;
	c->reactionDamage = *suplexDamage;
	c->reactionDamage.faceInstigatorOnHit = false;
	c->currentAttackDamage = damageInfoGenerate(c->suplexedAttack, &c->obj);
	c->currentAttackDamage.faceInstigatorOnHit = false;
}

bool charUpdateSuplexed(Character* c, Scene* s, float dt)
{
	charUpdateGrabReaction(c, s, dt);
	if (c->anim.finished) {
		c->hasBounced = true;
		return true;
	}
	return false;
}

void charStopSuplexed(Character* c)
{
	c->isThrownByOpponent = false;
	c->syncedReactionInstigator = NULL;
	c->currentAttackDamage.valid = false;
}

void charStartSyncedAnimSync(Character* c) { c->syncReactionInstigatorAnim = true; }

void charUpdateSyncedAnimSync(Character* c, Character* instigator, float dt)
{
	if (!c->syncReactionInstigatorAnim)
		return;
	if (instigator && !sceneTickedBefore(&c->obj, &instigator->obj)) {
		animatorSetFrame(&c->anim, instigator->anim.frame);
		c->anim.delay = instigator->anim.delay + dt;
	}
	c->syncReactionInstigatorAnim = false;
}

// RigidBody.FindPositionOutsideWalls3D (moving down the screen until on floor)
void charRepositionOutsideWalls(Character* c, Scene* s)
{
	const CollisionMap* m = s->map;
	Vec3 position = c->obj.pos;
	float vx = position.x, vy = position.y;
	int layerW = m->width * m->tileSize, layerH = m->height * m->tileSize;
	BodyBox b = c->box;
	for (int n = 32; n > 0; n--) {
		int bx = b.x + (int)vx, by = b.y + (int)vy;
		bool inside = 0 <= bx && bx + b.w <= layerW && 0 <= by && by + b.h <= layerH;
		if (!inside) {
			if (0 > bx)
				vx = 0;
			else if (bx + b.w > layerW)
				vx = (float)(layerW - b.w);
			if (0 > by)
				vy = 0;
			else if (by + b.h > layerH)
				vy = (float)(layerH - b.h);
		}
		uint16_t flags;
		bool empty;
		int16_t h = physicsFindFloor(m, b, vx, vy, &flags, &empty);
		if (empty)
			break;
		if ((flags & 0x0100) && h < 32767 && (float)h - position.z < 8) {
			c->obj.pos = (Vec3){ vx, vy, position.z };
			return;
		}
		vx += 0.0f * 4.0f;
		vy += 1.0f * 4.0f;
	}
	c->obj.pos = position;
}

// ---- Attacking ----

// Character.SetupHomingTarget
bool charSetupHomingTarget(Character* c, Scene* s, const AttackStats* a, int homing)
{
	if (!a || !attackIsMelee(a) || !(a->homingRadius > 0) || !(a->homingLength > 0))
		return false;
	Vec3 p = c->obj.pos;
	Rect r = { (int)(c->obj.flipped ? (p.x - a->homingLength - 1.0f) : (p.x + 1.0f)), (int)(p.y - a->homingRadius),
	           (int)a->homingLength, (int)a->homingRadius * 2 };
	float best = FLT_MAX;
	Character* target = NULL;
	Character* list[SCENE_MAX_OBJECTS];
	int n = sceneHomingCandidates(s, c, list, SCENE_MAX_OBJECTS);
	for (int i = 0; i < n; i++) {
		Character* t = list[i];
		Vec3 tp = t->obj.pos;
		if (!rectContainsPoint(r, tp.x, tp.y)) // Position2D is (X, Y)
			continue;
		float dx = p.x - tp.x, dy = p.y - tp.y, dz = p.z - tp.z;
		float d2 = dx * dx + dy * dy + dz * dz;
		// Angle between facing and the direction to the target (on screen), under 45 degrees.
		float fx = 1.0f * (float)charHValue(c), fy = 0.0f * (float)charHValue(c);
		float tx = tp.x - p.x, ty = tp.y - p.y;
		if (t->obj.active && t->bodyEnabled && !charIsDead(t) && tp.z <= p.z && d2 < best &&
		    fabsf(parisAngleBetween(fx, fy, tx, ty)) < 0.7853982f) {
			best = d2;
			target = t;
		}
	}
	if (!target)
		return false;
	float num3;
	if (!charOnGround(c)) {
		num3 = (float)sqrt((double)(2.0f * charCurrentJumpHeight(c) / c->accel.z));
	} else {
		num3 = animTimeUntilMessage(&c->anim, "StartOfRecovery");
		if (num3 <= 0)
			num3 = animCurrentDuration(&c->anim);
	}
	if (num3 > 0) {
		c->homingSpeedY[homing] = (target->obj.pos.y - p.y) / num3;
		c->homingSpeedY[homing] += target->speed.y * 0.5f;
		c->hasHomingTimer[homing] = true;
		c->homingTimer[homing] = num3;
		c->homingTarget[homing] = target;
		return true;
	}
	return false;
}

void charStartAttack(Character* c, Scene* s, const AttackStats* a, int homing, bool checkHoming)
{
	if (a && attackIsMelee(a) && !a->keepCurrentSpeedDuringAntic)
		c->maxSpeed = (Vec3){ c->maxSpeed.x * 0.0f, c->maxSpeed.y * 0.0f, c->maxSpeed.z * 1.0f };
	if (a) {
		if (a->anim[0])
			charPlayAnimation(c, a->anim, false, 1);
		else if (a->animLoop[0])
			charPlayAnimation(c, a->animLoop, false, 1);
		c->currentAttackDamage = damageInfoGenerate(a, &c->obj);
	}
	if (checkHoming && charSetupHomingTarget(c, s, a, homing)) {
		c->speed.y = c->homingSpeedY[homing];
		c->maxSpeed.y = c->homingSpeedY[homing];
	}
	resetMirroredPushback(c);
	c->attackState = ATTACK_STATE_ANTIC;
	c->isArmorActive = true;
}

bool charUpdateAttack(Character* c, Scene* s, float dt, int homing)
{
	const AttackStats* a = c->currentAttack;
	if (!a)
		return true;
	if (c->hasHomingTimer[homing]) {
		c->homingTimer[homing] -= dt;
		if (c->homingTimer[homing] <= 0) {
			c->speed.y = 0;
			c->maxSpeed.y = 0;
			c->hasHomingTimer[homing] = false;
		}
	}
	if (c->anim.finished) {
		const char* name = animatorName(&c->anim);
		if (equalsIgnoreCase(name, a->anim)) {
			if (!a->animLoop[0])
				return true;
			if (c->attackState != ATTACK_STATE_DELIVERY)
				c->cvt->onAttackAnticEnd(c, s);
			charPlayAnimation(c, a->animLoop, false, 1);
		} else if (equalsIgnoreCase(name, a->animRecovery)) {
			return true;
		}
	}
	if (equalsIgnoreCase(animatorName(&c->anim), a->animLoop) && c->hasAttackLoopTimer && !charIsFrozen(c)) {
		c->attackLoopTimer -= dt;
		if (c->attackLoopTimer <= 0) {
			if (!a->animRecovery[0])
				return true;
			if (c->attackState != ATTACK_STATE_RECOVERY)
				c->cvt->onAttackRecoveryStart(c, s);
			charPlayAnimation(c, a->animRecovery, false, 1);
		}
	}
	return false;
}

void charOnAttackAnticEnd(Character* c, Scene* s)
{
	(void)s;
	c->attackState = ATTACK_STATE_DELIVERY;
	const AttackStats* a = c->currentAttack;
	if (charIsOnGround(c) && a && !impulseIsEmpty(a->displacement)) {
		charInitializePushback(c, a->displacement, (Vec3){ 1.0f * (float)charHValue(c), 0.0f * (float)charHValue(c), 0.0f * (float)charHValue(c) });
		charApplyPushback(c, NULL);
	}
}

void charOnAttackRecoveryStart(Character* c, Scene* s)
{
	(void)s;
	c->attackState = ATTACK_STATE_RECOVERY;
}

void charStopAttack(Character* c, Scene* s, bool isContinuingAttack)
{
	(void)s;
	if (!isContinuingAttack)
		c->currentAttack = NULL;
	if (c->currentAttackDamage.valid)
		damageInfoReset(&c->currentAttackDamage);
	c->currentAttackDamage.valid = false;
	c->attackState = ATTACK_STATE_NONE;
	c->hasAttackLoopTimer = false;
	for (int i = 0; i < 2; i++) {
		c->hasHomingTimer[i] = false;
		c->homingTarget[i] = NULL;
		c->homingSpeedY[i] = 0;
	}
	c->isArmorActive = true;
}

// AnimatedObject2d.GetAttackBoxReach over an animation (boxes named "").
static Rect animAttackReach(const AnimSet* set, const char* animName)
{
	int ai = animFind(set, animName);
	Rect r = { 0, 0, 0, 0 };
	if (ai < 0)
		return r;
	const TanmAnim* an = &set->anims[ai];
	for (int f = 0; f < an->frameCount; f++) {
		const TanmFrame* fr = &set->frames[an->firstFrame + f];
		for (int i = 0; i < fr->attackCount; i++) {
			const TanmBox* b = &set->boxes[fr->boxFirst + i];
			if (animString(set, b->name)[0] != 0)
				continue;
			Rect br = { b->x, b->y, b->w, b->h };
			r = rectIsEmpty(r) ? br : rectUnion(r, br);
		}
	}
	return r;
}

// Character.GetAnimationAttackReach
static Rect animationAttackReach(const Character* c, const char* animName)
{
	if (animFind(c->anim.set, animName) < 0)
		return (Rect){ 0, 0, 0, 0 };
	Rect r = animAttackReach(c->anim.set, animName);
	const LvlEquipPair* pair = c->hasEquip ? findEquipPair(c, animName) : NULL;
	if (pair && animFind(c->equip.set, pair->equipmentAnim) >= 0)
		r = rectUnion(r, animAttackReach(c->equip.set, pair->equipmentAnim));
	return r;
}

Rect charGetAttackReach(const Character* c, const AttackStats* a)
{
	Rect r = { 0, 0, 0, 0 };
	if (!a)
		return r;
	if (a->anim[0])
		r = rectUnion(r, animationAttackReach(c, a->anim));
	if (a->animLoop[0])
		r = rectUnion(r, animationAttackReach(c, a->animLoop));
	if (a->animRecovery[0])
		r = rectUnion(r, animationAttackReach(c, a->animRecovery));
	return r;
}

// ---- Boxes ----

static const TanmFrame* curFrame(const Character* c) { return &c->anim.set->frames[animatorFrame(&c->anim)]; }

// AnimatedObject2d.TransformBox at the animator's position (the object's, plus its animation offset).
static Rect transformBox(const Character* c, const TanmBox* b, bool global)
{
	Rect r = { b->x, b->y, b->w, b->h };
	if (r.w > 0) {
		if (c->obj.flipped)
			r.x = -r.w - r.x;
		if (global) {
			Vec3 p = { c->obj.pos.x + c->animOffset.x, c->obj.pos.y + c->animOffset.y, c->obj.pos.z + c->animOffset.z };
			r.x += (int)p.x;
			r.y += (int)(p.y - p.z);
		}
	}
	return r;
}

Rect charAnimVulnBox(const Character* c, const char* anim, int frame, int index)
{
	const AnimSet* set = c->anim.set;
	int a = animFind(set, anim);
	if (a < 0 || frame >= (int)set->anims[a].frameCount)
		return (Rect){ 0, 0, 0, 0 };
	const TanmFrame* f = &set->frames[set->anims[a].firstFrame + frame];
	if (index >= f->vulnCount)
		return (Rect){ 0, 0, 0, 0 };
	return transformBox(c, &set->boxes[f->boxFirst + f->attackCount + index], true);
}

static const TanmFrame* equipFrame(const Character* c) { return &c->equip.set->frames[animatorFrame(&c->equip)]; }
static bool equipShown(const Character* c) { return c->hasEquip && c->equip.visible; }

int charAttackBoxCount(const Character* c)
{
	return curFrame(c)->attackCount + (equipShown(c) ? equipFrame(c)->attackCount : 0);
}

// The i-th attack box: the character's own, then the equipment's.
static bool attackBoxAt(const Character* c, int i, const AnimSet** set, const TanmBox** box)
{
	const TanmFrame* f = curFrame(c);
	if (i < 0)
		return false;
	if (i < f->attackCount) {
		*set = c->anim.set;
		*box = &c->anim.set->boxes[f->boxFirst + i];
		return true;
	}
	i -= f->attackCount;
	if (!c->hasEquip)
		return false;
	const TanmFrame* e = equipFrame(c);
	if (i >= e->attackCount)
		return false;
	*set = c->equip.set;
	*box = &c->equip.set->boxes[e->boxFirst + i];
	return true;
}

Rect charAttackBox(const Character* c, int i)
{
	const AnimSet* set;
	const TanmBox* b;
	return attackBoxAt(c, i, &set, &b) ? transformBox(c, b, true) : (Rect){ 0, 0, 0, 0 };
}

const char* charAttackBoxName(const Character* c, int i)
{
	const AnimSet* set;
	const TanmBox* b;
	return attackBoxAt(c, i, &set, &b) ? animString(set, b->name) : "";
}

int charVulnBoxCount(const Character* c)
{
	return curFrame(c)->vulnCount + (equipShown(c) && c->equipmentVulnerable ? equipFrame(c)->vulnCount : 0);
}

static bool vulnBoxAt(const Character* c, int i, const AnimSet** set, const TanmBox** box)
{
	const TanmFrame* f = curFrame(c);
	if (i < 0)
		return false;
	if (i < f->vulnCount) {
		*set = c->anim.set;
		*box = &c->anim.set->boxes[f->boxFirst + f->attackCount + i];
		return true;
	}
	i -= f->vulnCount;
	if (!c->hasEquip)
		return false;
	const TanmFrame* e = equipFrame(c);
	if (i >= e->vulnCount)
		return false;
	*set = c->equip.set;
	*box = &c->equip.set->boxes[e->boxFirst + e->attackCount + i];
	return true;
}

Rect charVulnBox(const Character* c, int i, bool global)
{
	const AnimSet* set;
	const TanmBox* b;
	return vulnBoxAt(c, i, &set, &b) ? transformBox(c, b, global) : (Rect){ 0, 0, 0, 0 };
}

const char* charVulnBoxName(const Character* c, int i)
{
	const AnimSet* set;
	const TanmBox* b;
	return vulnBoxAt(c, i, &set, &b) ? animString(set, b->name) : "";
}

// Character.GetAttackBoxDamageInfo (no body, poke or equipment attacks yet)
const DamageInfo* charAttackBoxDamage(const Character* c, int i)
{
	if (!c->canDoDamage || !c->cvt->canCurrentlyDoDamage(c))
		return NULL;
	const char* n = charAttackBoxName(c, i);
	if (!strcmp(n, "BodyAttackBox") || !strcmp(n, "PokeTriggerBox") || !strcmp(n, "PokeAttackBox"))
		return NULL;
	return c->currentAttackDamage.valid ? &c->currentAttackDamage : NULL;
}

Range charAttackBoxDepth(const Character* c, int i)
{
	(void)i;
	if (c->currentAttackDamage.valid)
		return rangeOffset(c->currentAttackDamage.depth, c->obj.pos.y);
	return (Range){ 0, 0 };
}

Range charVulnBoxDepth(const Character* c) { return rangeOffset(c->cls->vulnerabilityBoxDepth, c->obj.pos.y); }

// Character.GetProjectileSpawnPosition: the current frame's first anchor, or the top of the frame.
Vec3 charProjectileSpawnPositionAt(const Character* c, int anchorIndex)
{
	const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
	if (f->anchorCount == 0 || anchorIndex == 0)
		return charProjectileSpawnPosition(c);
	float ax = c->obj.pos.x + c->animOffset.x, ay = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z);
	float vx = ax, vy = ay + c->obj.pos.z; // (GetAnchorPoint past the last: the animator's position)
	if (anchorIndex > 0 && anchorIndex < f->anchorCount) {
		const TanmAnchor* a = &c->anim.set->anchors[f->anchorFirst + anchorIndex];
		vx = ax + (c->obj.flipped ? -a->x : a->x);
		vy = ay + a->y + c->obj.pos.z;
	}
	return (Vec3){ vx, c->obj.pos.y, c->obj.pos.z - (vy - c->obj.pos.y) };
}

Vec3 charProjectileSpawnPosition(const Character* c)
{
	const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
	float ax = c->obj.pos.x + c->animOffset.x, ay = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z);
	float vx, vy;
	if (f->anchorCount > 0) {
		const TanmAnchor* a = &c->anim.set->anchors[f->anchorFirst];
		vx = ax + (c->obj.flipped ? -a->x : a->x);
		vy = ay + a->y + c->obj.pos.z;
	} else {
		vx = c->obj.pos.x;
		vy = c->obj.pos.y - (float)f->rectH;
	}
	return (Vec3){ vx, c->obj.pos.y, c->obj.pos.z - (vy - c->obj.pos.y) };
}

// ---- Setup and frame ----

static void onAnimationEvent(void* ctx, const Animator* a, const char* event)
{
	Character* c = ctx;
	// AnimatedGameObject.AnimationMessageReceived: SpawnFX messages first.
	fxSpawnFromMessage(c->scene, event, c->obj.pos, a, c->obj.flipped, c->obj.flipped);
	if (c->cvt->onAnimationEvent)
		c->cvt->onAnimationEvent(c, c->scene, event);
}

void charInit(Character* c, const CharacterVT* cvt, const CharClass* cls, const AnimSet* set, Scene* s)
{
	c->cvt = cvt;
	c->cls = cls;
	c->scene = s;
	c->scale = 1;
	c->cameraMarginOverrideX = -1;
	c->shadowVisible = true;
	animatorInit(&c->anim, set);
	c->anim.audible = &c->obj.visibleOnScreen; // (IsAudibleOnScreen: on screen)
	c->anim.onEvent = onAnimationEvent;
	c->anim.eventCtx = c;
	c->box = cls->collisionBox;
	c->state = c->previousState = c->nextState = STATE_NONE;
	c->obj.initialized = true;
	c->maxHP = cls->maxHP;
	c->canBePushedBack = true;
	c->canPushbackBeMirrored = true;
	c->pbSpeedFactor = cls->pushbackSpeedFactor;
	c->cameraCollisionsEnabledBeforeHit = -1;
	c->displacementEnabled = true;
	c->collideWithBoundaryX = c->collideWithBoundaryY = true;
	c->collideWithCameraTop = true;
}

void charOnThrowImpactEvent(Character* c, Scene* s, const char* event)
{
	const float frameStep = 1.0f / 60.0f; // Paris.FrameStep
	bool slam = !strcmp(event, "Slam") || !strcmp(event, "Slammed");
	bool suplex = !strcmp(event, "Suplex") || !strcmp(event, "Suplexed");
	if (!slam && !suplex)
		return;
	bool instigator = !strcmp(event, "Slam") || !strcmp(event, "Suplex");
	Character* other = instigator ? c->syncedReactionTarget : c->syncedReactionInstigator;
	if (other && !sceneTickedBefore(&c->obj, &other->obj)) {
		const float* shake = slam ? gSettings.slamShakeIntensity : gSettings.suplexShakeIntensity;
		float freeze = slam ? gSettings.slamFreezeDuration : gSettings.suplexFreezeDuration;
		sceneCameraShake(s, shake[0], shake[1], slam ? gSettings.slamShakeDuration : gSettings.suplexShakeDuration);
		charStartFreeze(c, freeze, true);
		charStartFreeze(other, freeze - frameStep, true);
	}
	if (!strcmp(event, "Suplexed") && c->cvt->hurt) {
		c->cvt->hurt(c, s, &c->reactionDamage);
		if (charIsDead(c)) {
			// The ground KO burst at its anchor.
			const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
			float ax = 0, ay = 0;
			if (fr->anchorCount > 0) {
				ax = c->anim.set->anchors[fr->anchorFirst].x;
				ay = c->anim.set->anchors[fr->anchorFirst].y;
			}
			SceneObject* o = sceneSpawnByPath(s, sceneSelectRandomizedFX(s, &gSettings.particleGroundKOVFXPath),
			                                  (Vec3){ c->obj.pos.x + (c->obj.flipped ? -ax : ax), c->obj.pos.y - 0.1f,
			                                          c->obj.pos.z - ay });
			if (o)
				sceneSetObjectFlipped(o, c->obj.flipped);
		}
	}
}

void charStartTintedFlash(Character* c, const FlashAnim* anim, uint8_t loop)
{
	flashStart(&c->flash, anim, loop);
}

void charStartTintedFlashUninterruptible(Character* c, const FlashAnim* anim, uint8_t loop)
{
	charStartTintedFlash(c, anim, loop);
	c->flash.interruptible = false;
}

void charForceStartTintedFlash(Character* c, const FlashAnim* anim, uint8_t loop)
{
	c->flash.interruptible = true;
	charStartTintedFlashUninterruptible(c, anim, loop);
}

void charReset(Character* c, Scene* s)
{
	// GameObject2d.Reset: active as it starts, back where it started; AnimatedGameObject/Actor2d.Reset: facing
	// as it starts, with its body reset.
	c->obj.active = c->obj.startActive;
	sceneInvalidate(s, &c->obj);
	c->obj.pos = c->obj.initialPos;
	c->obj.flipped = !c->faceRightOnStart;
	c->hitCount = 0;
	c->scale = 1; // (AnimatedObject2d.Reset)
	c->shadowVisible = true; // Character.Reset: _shadow.Visible = HasShadow (true for every ported class)
	// RigidBody.Reset
	c->speed = c->accel = c->maxSpeed = (Vec3){ 0, 0, 0 };
	c->hasOverrideDecel = false;
	c->displacementEnabled = true;
	c->bodyEnabled = c->obj.startActive;
	c->collideWithBoundaryX = c->collideWithBoundaryY = true;
	c->collideWithCameraTop = c->collideWithCameraBottom = true;
	c->col = (CollisionResult){ 0 };
	c->previousPos = c->obj.pos;
	c->affectedByPassiveSpeed = true;
	// Actor2d
	c->timeOffGround = 0;
	c->localTimer = 0;
	// AnimatedGameObject: the animator restarts its current animation (a pooled object respawns with the one it had).
	animatorReset(&c->anim);
	c->animRotation = 0; // (AnimatedObject2d.Reset)
	c->anim.onEvent = onAnimationEvent;
	c->anim.eventCtx = c;
	if (c->hasEquip) {
		animatorReset(&c->equip);
		animatorStop(&c->equip);
	}
	c->equipmentVulnerable = true;
	flashStop(&c->flash);
	c->invisibleFromBlinking = false;
	c->visible = true;
	// Character.Reset
	c->currentAttack = NULL;
	c->currentAttackDamage.valid = false;
	c->hp = c->maxHP; // DamageTaker.Reset
	c->minHP = 0;
	c->canBeHurt = true;
	c->isInvulnerable = false;
	c->blinkAccumulatedTime = 0;
	c->freezeTimer = 0;
	c->waitingForFreezableFrame = false;
	c->freezeIgnoreTimer = 0;
	charSetPaused(c, false);
	c->pbDir = c->pbInitialSpeed = c->pbLastPosition = (Vec3){ 0, 0, 0 };
	c->pbImpulse = (Impulse){ 0, 0 };
	c->pbInstigator = NULL;
	c->pbIsMirrored = c->pbCheckForMirror = c->pbWaitFrameForMirror = false;
	c->pbDecelOverrideTimer = 0;
	c->shakeTimer = 0;
	c->animOffset = (Vec3){ 0, 0, 0 };
	c->shakeDir = 0;
	c->attackState = ATTACK_STATE_NONE;
	c->pendingHit.valid = c->currentHit.valid = c->instantaneousHit.valid = false;
	c->hasCustomKnockdownImpulses = false;
	c->hasStartedHitReaction = false;
	c->isKnockdownHitPaused = false;
	c->hitsTowardKnockdown = 0;
	c->canDoDamage = true;
	c->hasArmor = false;
	c->isArmorActive = true;
	c->turningAround = false;
	c->lastAttacker = NULL;
	c->knockdownPostRecoveryIgnoreTimer = 0;
	c->juggleHitCount = 0;
	c->grabInstigator = c->grabTarget = NULL;
	c->syncedReactionInstigator = c->syncedReactionTarget = NULL;
	c->isThrownByOpponent = false;
	c->reactionDamage.valid = false;
	c->canBeMovedByClientAttack = true;
	c->wasStateInterrupted = false;
	c->canCurrentlyBeFrozen = true;
	c->speed = (Vec3){ 0, 0, 0 };
	c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
	c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
}

void charPreTick(Character* c, Scene* s)
{
	(void)s;
	c->stateChanged = false;
}

void charTick(Character* c, Scene* s, float dt)
{
	c->previouslyOnGround = charOnGround(c);
	if (c->hasEquip)
		animatorTick(&c->equip, dt);
	flashTick(&c->flash, dt);
	if (c->knockdownPostRecoveryIgnoreTimer > 0)
		c->knockdownPostRecoveryIgnoreTimer -= dt;
	// Actor2d.UpdateGroundDetection
	if (c->displacementEnabled) {
		if (c->col.correction.z < 0 && goingTowardsTheFloor(c))
			c->timeOffGround = 0;
		else
			c->timeOffGround += dt;
	}
	if (c->cvt->tickComponents)
		c->cvt->tickComponents(c, dt);
	// AnimatedGameObject.Tick, GameObject2d.Tick (hits taken count down), Actor2d.Tick (the state)
	animatorTick(&c->anim, dt);
	for (int i = 0; i < c->hitCount; i++)
		if (c->hits[i].multi && c->hits[i].multiHitTimer > 0)
			c->hits[i].multiHitTimer -= dt;
	runState(c, s, c->state, STEP_TICK, dt);
	tickDamageTaker(c, dt);
	tickFreezable(c, dt);
	tickPushback(c, s, dt);
	tickShake(c, dt);
	if (updateTurnAround(c))
		charPlayAnimation(c, c->cvt->idleAnim(c), false, 1);
}

// Vector3Displacement.UpdateSpeed: speed moves toward maxSpeed by the acceleration.
static float updateSpeed(float dt, float speed, float accel, float decel, float maxSpeed)
{
	bool over = fabsf(speed) > fabsf(maxSpeed);
	float a = speed < maxSpeed ? fabsf(over ? decel : accel) : -fabsf(over ? decel : accel);
	if (a != 0) {
		speed += a * dt;
		if ((a > 0 && speed > maxSpeed) || (a < 0 && speed < maxSpeed))
			speed = maxSpeed;
	} else {
		speed = maxSpeed;
	}
	return speed;
}

// The camera bounds that hold this body (CollisionManager.TestCameraCollisions / RigidBody.DoCameraCollision).
static bool cameraBounds(const Character* c, const Scene* s, CameraBounds* out)
{
	const StageCamera* cam = s->camera;
	if (!cam)
		return false;
	*out = (CameraBounds){
		.x = (int)cam->x, .y = (int)cam->y, .w = CAMERA_FRAME_W, .h = CAMERA_FRAME_H,
		.marginX = c->cameraMarginOverrideX >= 0 ? c->cameraMarginOverrideX : c->cls->cameraMarginX,
		.marginY = c->cls->cameraMarginY,
		.ignoreTop = !c->collideWithCameraTop, .ignoreBottom = !c->collideWithCameraBottom,
	};
	return true;
}

// ParisMath.GetMinimumIntersectionDepth (one axis)
static float intersectionDepth(float posA, float widthA, float posB, float widthB)
{
	float ha = widthA / 2.0f, hb = widthB / 2.0f;
	float d = (posA + ha) - (posB + hb);
	float m = fabsf(ha) + fabsf(hb);
	if (fabsf(d) >= m)
		return 0;
	return !(d > 0) ? 0 - m - d : m - d;
}

static bool depth2D(Vec3 a, BodyBox ra, Vec3 b, BodyBox rb, float* dx, float* dy)
{
	*dx = intersectionDepth(a.x + (float)ra.x, (float)ra.w, b.x + (float)rb.x, (float)rb.w);
	*dy = intersectionDepth(a.y + (float)ra.y, (float)ra.h, b.y + (float)rb.y, (float)rb.h);
	if (*dx == 0 || *dy == 0) {
		*dx = *dy = 0;
		return false;
	}
	return true;
}

// CollisionManager.TestBodyCollisions for one body against the static obstructions (bumpers): the move
// from the previous position is redone along Y, then X, pushed out of whatever it runs into.
static Vec3 bodyCollisions(Character* c, Scene* s, Vec3 previous, Vec3 current)
{
	Vec3 newPos = previous;
	Vec3 offset = { current.x - previous.x, current.y - previous.y, current.z - previous.z };
	Vec3 position = current;
	int qx = (int)position.x >> 8, qy = (int)position.y >> 8;
	for (int j = 0; j < 2; j++) {
		bool vertical = j == 0;
		if (vertical)
			newPos.y += offset.y;
		else
			newPos.x += offset.x;
		for (int i = 0; i < s->objectCount; i++) {
			SceneObject* o = s->objects[i];
			if (o->kind != OBJ_BUMPER)
				continue;
			Bumper* b = (Bumper*)o;
			if (!b->bodyEnabled || !o->active)
				continue;
			int nx = ((c->box.w + b->box.w) >> 8) + 1, ny = ((c->box.h + b->box.h) >> 8) + 1;
			int bx = (int)o->pos.x >> 8, by = (int)o->pos.y >> 8;
			if (abs(qx - bx) > nx || abs(qy - by) > ny)
				continue;
			float dx, dy;
			if (!depth2D(position, c->box, o->pos, b->box, &dx, &dy))
				continue;
			if (c->cvt->onCollision && !c->cvt->onCollision(c, o))
				continue;
			if (vertical && fabsf(dx) < fabsf(dy) && fabsf(dy) > fabsf(offset.y))
				continue;
			// SolveCollision (a static PLAYFIELD body: no previous displacement to follow)
			float ex, ey;
			bool solved = false;
			if (depth2D(newPos, c->box, o->pos, b->box, &ex, &ey)) {
				if (vertical && fabsf(ex) >= 0 && !b->disableRepulseOnY) {
					newPos.y += ey;
					if (fabsf(ey) > fabsf(c->col.correction.y) || ey < 0)
						c->col.correction.y = ey;
					solved = true;
				} else if (!vertical && fabsf(ey) >= 0 && !b->disableRepulseOnX) {
					newPos.x += ex;
					if (fabsf(ex) > fabsf(c->col.correction.x))
						c->col.correction.x = ex;
					solved = true;
				}
			}
			if (solved) {
				c->pushedAgainst = o; // (HasCollidedWith: nothing for the bodies ported)
				if (vertical) {
					offset.y += c->col.correction.y;
					position.y += c->col.correction.y;
				} else {
					offset.x += c->col.correction.x;
					position.x += c->col.correction.x;
				}
			}
		}
	}
	newPos.z += offset.z;
	return newPos;
}

void charCollide(Character* c, Scene* s, float dt)
{
	if (!c->bodyEnabled)
		return;
	c->previousPos = c->obj.pos;
	c->pushedAgainst = NULL;
	Vec3 moved = c->obj.pos;
	if (c->displacementEnabled) {
		Vec3 decel = c->hasOverrideDecel ? c->overrideDecel : c->accel;
		c->speed.x = updateSpeed(dt, c->speed.x, c->accel.x, decel.x, c->maxSpeed.x);
		c->speed.y = updateSpeed(dt, c->speed.y, c->accel.y, decel.y, c->maxSpeed.y);
		c->speed.z = updateSpeed(dt, c->speed.z, c->accel.z, decel.z, c->maxSpeed.z);
		if (c->speed.x != 0 || c->speed.y != 0 || c->speed.z != 0) {
			moved.x += c->speed.x * dt;
			moved.y += c->speed.y * dt;
			moved.z += c->speed.z * dt;
		}
	}
	// RigidBody.Tick: a passive push (a special's vacuum) moves it on top, once.
	if (c->affectedByPassiveSpeed && (c->passiveSpeed.x != 0 || c->passiveSpeed.y != 0 || c->passiveSpeed.z != 0)) {
		moved.x += c->passiveSpeed.x * dt;
		moved.y += c->passiveSpeed.y * dt;
		moved.z += c->passiveSpeed.z * dt;
		c->passiveSpeed = (Vec3){ 0, 0, 0 };
	}
	CameraBounds bounds;
	bool withCamera = (c->collisionMask & COL_CAMERA) && cameraBounds(c, s, &bounds);
	if (c->collisionMask & COL_PLAYFIELD) {
		// CollisionManager.Tick for this body: camera, playfield, other bodies, playfield again.
		CollisionResult* res = &c->col;
		*res = (CollisionResult){ 0 };
		Vec3 start = c->obj.pos;
		Vec3 pos = withCamera ? physicsCameraCollision(c->box, moved, c->floorHeight, c->obj.pos.z, &bounds, res) : moved;
		pos = physicsCollideEx(s->map, c->box, start, pos, c->collideWithBoundaryX, c->collideWithBoundaryY, res);
		Vec3 intermediate = pos;
		pos = bodyCollisions(c, s, c->previousPos, pos);
		pos = physicsCollideEx(s->map, c->box, intermediate, pos, c->collideWithBoundaryX, c->collideWithBoundaryY, res);
		c->floorHeight = physicsBodyFloorHeight(s->map, c->box, pos);
		c->obj.pos = pos;
	} else {
		c->col = (CollisionResult){ 0 };
		if (withCamera)
			moved = physicsCameraCollision(c->box, moved, c->floorHeight, c->obj.pos.z, &bounds, &c->col);
		c->obj.pos = moved;
	}
}

// Character.DetectStep: the highest ground along the edge the body ran into.
static bool detectStep(const Character* c, const CollisionMap* m, float* stepHeight)
{
	*stepHeight = c->obj.pos.z;
	Vec3 col = c->col.correction;
	if (!(c->speed.z <= 0 && (col.x != 0 || col.y != 0)))
		return false;
	int left = (int)c->obj.pos.x + c->box.x, top = (int)c->obj.pos.y + c->box.y;
	int right = left + c->box.w, bottom = top + c->box.h;
	float ts = (float)m->tileSize;
	if (col.y != 0) {
		float step = fminf(fmaxf((float)c->box.w, 1), ts);
		float y = col.y > 0 ? (float)top - col.y : (float)bottom - col.y;
		float x = (float)left;
		for (bool done = false; !done;) {
			if (x == (float)right)
				done = true;
			*stepHeight = fmaxf(*stepHeight, (float)physicsHeightAt(m, x, y, NULL));
			x += step;
			if (x > (float)right)
				x = (float)right;
		}
		return true;
	}
	float step = fminf(fmaxf((float)c->box.h, 1), ts);
	float x = col.x > 0 ? (float)left - col.x : (float)right - col.x;
	float y = (float)top;
	for (bool done = false; !done;) {
		if (y == (float)bottom)
			done = true;
		*stepHeight = fmaxf(*stepHeight, (float)physicsHeightAt(m, x, y, NULL));
		y += step;
		if (y > (float)bottom)
			y = (float)bottom;
	}
	return true;
}

bool charDetectStep(const Character* c, const Scene* s, float* stepHeight) { return detectStep(c, s->map, stepHeight); }

void charPostTick(Character* c, Scene* s, float dt)
{
	runState(c, s, c->state, STEP_POSTTICK, dt);
	if (c->col.correction.z < 0 && c->speed.z < 0)
		c->speed.z = 0;
	float stepHeight;
	if (c->canStepHop && detectStep(c, s->map, &stepHeight) && c->obj.pos.z + gSettings.maxHopStepSize >= stepHeight)
		c->obj.pos.z = stepHeight;
}

void charTickFreezeFrame(Character* c, Scene* s, float dt)
{
	(void)c;
	(void)s;
	(void)dt;
}

Rect charEquipFrameRect(const Character* c, bool global)
{
	const TanmFrame* f = &c->equip.set->frames[animatorFrame(&c->equip)];
	Rect r = { f->rectX, f->rectY, f->rectW, f->rectH };
	if (r.w > 0) {
		if (c->obj.flipped)
			r.x = -r.w - r.x;
		if (global) {
			r.x += (int)(c->obj.pos.x + c->animOffset.x);
			r.y += (int)((c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z));
		}
	}
	return r;
}

// GameObject2d.UpdateScreenVisibility with the current frame's rectangle (at the animator's position).
void charUpdateVisibility(Character* c, Scene* s)
{
	const TanmAnim* an = &c->anim.set->anims[c->anim.anim];
	float ax = c->obj.pos.x + c->animOffset.x, ay = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z);
	int x, y, w, h;
	if (c->anim.frame < (int)an->frameCount) {
		const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
		x = f->rectX, y = f->rectY, w = f->rectW, h = f->rectH;
		if (w > 0) {
			if (c->obj.flipped)
				x = -w - x;
			x += (int)ax;
			y += (int)ay;
		}
	} else {
		x = (int)ax, y = (int)ay, w = 20, h = 20;
	}
	// Character.GetVisibilityZone: with the shown weapon's.
	if (c->hasEquip && c->equip.visible) {
		Rect r = rectUnion((Rect){ x, y, w, h }, charEquipFrameRect(c, true));
		x = r.x, y = r.y, w = r.w, h = r.h;
	}
	const StageCamera* cam = s->camera;
	int cx = (int)cam->x, cy = (int)cam->y;
	c->obj.visibleOnScreen = !cam->forceReset && x < cx + CAMERA_FRAME_W && cx < x + w && y < cy + CAMERA_FRAME_H &&
	                         cy < y + h;
}

// A class from the level data.
void charClassFromLevel(CharClass* d, const LvlCharClass* s)
{
	d->gravityAcceleration = s->gravityAcceleration;
	d->gravityMaxSpeed = s->gravityMaxSpeed;
	d->jumpGravityAcceleration = s->jumpGravityAcceleration;
	d->walkSpeed = s->walkSpeed;
	d->walkAcceleration = s->walkAcceleration;
	d->runSpeed = s->runSpeed;
	d->runAcceleration = s->runAcceleration;
	strcpy(d->idleAnim, s->idleAnim);
	strcpy(d->runAnim, s->runAnim);
	strcpy(d->turnAnim, s->turnAnim);
	d->collisionBox = (BodyBox){ s->collisionBox.x, s->collisionBox.y, s->collisionBox.w, s->collisionBox.h };
	d->cameraMarginX = s->cameraMarginX;
	d->cameraMarginY = s->cameraMarginY;
	d->vulnerabilityBoxDepth = s->vulnerabilityBoxDepth;
	d->maxHP = s->maxHP;
	d->flashOnHurt = s->flashOnHurt;
	d->shakeOnHurt = s->shakeOnHurt;
	d->canKnockdown = s->canKnockdown;
	d->knockdownGrantInvulnerability = s->knockdownGrantInvulnerability;
	d->canBeGrabbed = s->canBeGrabbed;
	d->canGrab = s->canGrab;
	d->applyPushbackOnKO = s->applyPushbackOnKO;
	d->canCollideWithCamera = s->canCollideWithCamera;
	d->hasPermanentArmor = s->hasPermanentArmor;
	d->knockdownThreshold = s->knockdownThreshold;
	d->juggleHitLimit = s->juggleHitLimit;
	d->knockdownImpulseScale = s->knockdownImpulseScale;
	d->knockdownPostRecoveryIgnoreDuration = s->knockdownPostRecoveryIgnoreDuration;
	d->pushbackSpeedFactor = s->pushbackSpeedFactor;
	d->hurtDurationFactor = s->hurtDurationFactor;
	d->hitSparkWallOffsetZ = s->hitSparkWallOffsetZ;
	d->groundHorizontalBounce = s->groundHorizontalBounce;
	d->groundVerticalBounce = s->groundVerticalBounce;
	d->thrownBounceHorizontalBounce = s->thrownBounceHorizontalBounce;
	d->thrownBounceVerticalBounce = s->thrownBounceVerticalBounce;
	memcpy(d->grabReach, s->grabReach, sizeof(d->grabReach));
	memcpy(d->grabZone, s->grabZone, sizeof(d->grabZone));
	memcpy(d->grabVictimOffset, s->grabVictimOffset, sizeof(d->grabVictimOffset));
	d->preDeathDuration = s->preDeathDuration;
	d->hasPreDeathFX = s->hasPreDeathFX;
	d->hasDeathFX = s->hasDeathFX;
	strcpy(d->hurtSound, s->hurtSound);
	strcpy(d->knockdownSound, s->knockdownSound);
	strcpy(d->bounceSound, s->bounceSound);
	strcpy(d->deathSound, s->deathSound);
	strcpy(d->blockSound, s->blockSound);
	d->height = s->height;
}
