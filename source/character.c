#include "character.h"
#include "snapshot.h"
#include "player.h"
#include "enemy.h"
#include "survival.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "breakable.h"
#include "challenge.h"
#include "camblock.h"
#include "fx.h"
#include "projectile.h"
#include "settings.h"

struct Enemy; // (enemy.c: the enemy-specific rules some Character methods ask about)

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
	if (!enabled) {
		c->col.correction = (Vec3){ 0, 0, 0 };
		c->colIsStill = false;
	}
	c->bodyEnabled = enabled;
}

// ---- Queries ----

// Character.OnGround (a hover board at or under the ground level: on it; off a lost one: falling)
bool charOnGround(const Character* c)
{
	if (charHasFlyingVehicle(c)) {
		if (charIsVehicleDestroyed(c))
			return false;
		if (c->obj.pos.z <= 0)
			return true;
	}
	return c->col.correction.z < 0 && c->speed.z <= 0;
}

// Actor2d.GoingTowardsTheFloor / IsOnGround
static bool goingTowardsTheFloor(const Character* c) { return !c->displacementEnabled || c->speed.z <= 0; }
bool charIsOnGround(const Character* c)
{
	if (charHasFlyingVehicle(c)) { // (Character.IsOnGround)
		if (charIsVehicleDestroyed(c))
			return false;
		if (c->obj.pos.z <= 0)
			return true;
	}
	if (c->cvt && c->cvt->isOnGroundExtra && c->cvt->isOnGroundExtra(c))
		return true;
	return c->timeOffGround <= 0 && goingTowardsTheFloor(c);
}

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

// RigidBody.HasCollidedWithPlayfieldOnZ
bool charHasCollidedWithPlayfieldOnZ(const Character* c)
{
	Vec3 corr = c->col.correction;
	return corr.z != 0 && (((corr.z > 0) != (c->maxSpeed.z < 0)) ? c->speed.z != c->obj.pos.z - c->previousPos.z : true);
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

LowGravity gLowGravity;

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
	if (c->equipLocked)
		return;
	char buf[64];
	const char* use = c->cvt && c->cvt->equipmentAnimName ? c->cvt->equipmentAnimName(c, name, buf, sizeof buf) : name;
	int idx = animFind(c->equip.set, use);
	if (idx < 0) {
		animatorStop(&c->equip);
	} else {
		animatorSetAnim(&c->equip, idx);
		if (keepFrame)
			animatorSetFrame(&c->equip, c->anim.frame);
		else
			animatorReplay(&c->equip);
		c->equip.delay = c->anim.delay;
		c->equip.playSpeed = speed;
	}
	// FootArbalest.PlayEquipmentAnimation: its ammo plays "<name>Ammo" alongside (stops without one)
	if (c->ammo) {
		snprintf(buf, sizeof buf, "%sAmmo", name);
		int a = animFind(c->ammo->set, buf);
		if (a < 0) {
			animatorStop(c->ammo);
			return;
		}
		animatorSetAnim(c->ammo, a);
		if (keepFrame)
			animatorSetFrame(c->ammo, c->anim.frame);
		else
			animatorReplay(c->ammo);
		c->ammo->delay = c->anim.delay;
		c->ammo->playSpeed = speed;
	}
}

void charStopEquipmentAnimation(Character* c)
{
	animatorStop(&c->equip);
	if (c->ammo)
		animatorStop(c->ammo);
}

void charInitEquipment(Character* c, const AnimSet* set, const LvlEquipPair* pairs, int pairCount)
{
	c->hasEquip = set != NULL;
	if (!set)
		return;
	animatorInit(&c->equip, set);
	c->equip.audible = NULL; // (never told its audibility: always audible)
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
	animatorStop(&c->overlay); // (StopOverlayAnimation)
	if (c->hasEquip)
		charStopEquipmentAnimation(c);
	if (c->obj.kind == OBJ_ENEMY) // (Enemy.StopAnimation: its rank overlay's too)
		enemyRankOverlayStop((Enemy*)c);
}

// Character.ResumeAnimation: the animator, the overlay animator and the equipment's (only FootMotorcycle's code calls
// it; elsewhere the game resumes the Animator alone)
void charResumeAnimation(Character* c)
{
	animatorResume(&c->anim);
	animatorResume(&c->overlay); // (ResumeOverlayAnimation)
	if (c->hasEquip)
		animatorResume(&c->equip);
	if (c->obj.kind == OBJ_ENEMY) // (Enemy.ResumeAnimation)
		enemyRankOverlayResume((Enemy*)c);
}

void charPlayOverlayAnimation(Character* c, const char* name, bool keepFrame, float speed)
{
	Animator* o = &c->overlay;
	int anim = o->set ? animFind(o->set, name) : -1; // (TryGetAnimationByName)
	if (anim < 0) {
		animatorStop(o);
		return;
	}
	int frame = o->frame;
	float delay = o->delay;
	animatorSetAnim(o, anim); // (the CurrentAnimationID setter)
	if (keepFrame) {
		animatorSetFrame(o, frame);
		o->delay = delay;
	} else {
		animatorReplay(o); // (its first frame's messages: none for HoldArms)
		o->delay = c->anim.delay;
	}
	o->playSpeed = speed;
}

// Character.Visible's setter: the overlay and equipment animators shown with it unless paused
void charSetVisible(Character* c, bool visible)
{
	c->anim.visible = visible;
	c->overlay.visible = !c->overlay.paused && visible;
	if (c->hasEquip)
		c->equip.visible = !c->equip.paused && visible;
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
			charStopEquipmentAnimation(c);
	}
}

void charSetAnimationSpeed(Character* c, float speed)
{
	c->anim.playSpeed = speed;
	c->overlay.playSpeed = speed;
	if (c->hasEquip)
		c->equip.playSpeed = speed;
	if (c->ammo) // (FootArbalest.SetAnimationSpeed)
		c->ammo->playSpeed = speed;
}

void charSetPaused(Character* c, bool paused)
{
	c->anim.paused = paused;
	if (c->overlay.visible)
		c->overlay.paused = paused;
	if (c->hasEquip && c->equip.visible)
		c->equip.paused = paused;
	if (c->ammo && c->ammo->visible) // (FootArbalest.Paused)
		c->ammo->paused = paused;
	if (c->cvt->setPaused)
		c->cvt->setPaused(c, paused);
}

void charSetFlipped(Character* c, bool flipped)
{
	if (c->cvt->onSetFlipped && c->obj.flipped != flipped)
		c->cvt->onSetFlipped(c, flipped);
	if (c->facingLocked)
		return;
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

Vec3 charAdjustPosition(Character* c, Vec3 pos) { return c->cvt && c->cvt->adjustPosition ? c->cvt->adjustPosition(c, pos) : pos; }
void charSetPosition(Character* c, Vec3 pos) { c->obj.pos = charAdjustPosition(c, pos); }

// ---- Facing ----

// Vector3.GetFlipToTarget: whether to face left to look at the target (ties keep the right).
static bool flipToTarget(Vec3 from, Vec3 to) { return to.x < from.x; }

void charFace(Character* c, Vec3 pos) { charSetFlipped(c, flipToTarget(c->obj.pos, pos)); }

void charFaceObject(Character* c, const SceneObject* o)
{
	// A projectile: its owner (unless a trigger's, or it was deflected).
	if (o && o->kind == OBJ_PROJECTILE && !((const Projectile*)o)->wasDeflected) {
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
			c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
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
	c->accel.z = charJumpGravity(c);
	if (isNewJump)
		c->startingJumpHeight = c->obj.pos.z;
	charPlayVehicleAnimation(c, VEHICLE_ANIM_JUMP, false, 1);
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
	c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
	c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
}

// ---- Pushback ----

void charInitializePushback(Character* c, Impulse impulse, Vec3 normal)
{
	c->pbDir = normal;
	c->pbImpulse = impulse;
	c->pbCheckForMirror = false;
	c->pbWaitFrameForMirror = false;
}

static void basePushback(Character* c, Character* instigator);

// "as Character": NULL for an object that isn't one (a StaticHazard's laser)
static Character* asCharacter(SceneObject* o)
{
	return o && (o->kind == OBJ_PLAYER || o->kind == OBJ_ENEMY || o->kind == OBJ_PROJECTILE || o->kind == OBJ_BREAKABLE ||
	             o->kind == OBJ_HAZARD || o->kind == OBJ_FROG_COASTER)
	           ? (Character*)o
	           : NULL;
}

void charApplyPushback(Character* c, Character* instigator)
{
	basePushback(c, instigator);
	if (c->cvt->afterApplyPushback)
		c->cvt->afterApplyPushback(c, instigator);
}

static void basePushback(Character* c, Character* instigator)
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
	return o->kind == OBJ_PROJECTILE && projectileClassIsFreezable(((const Projectile*)o)->data->projClass);
}

// ParisMath.IntersectSphereHitbox (the box local to its owner's position, its depth along y)
static bool intersectSphereHitbox(Vec3 o, float radius, Vec3 at, Rect box, Range depth)
{
	float x = fmaxf(at.x + (float)box.x, fminf(o.x, at.x + (float)(box.x + box.w)));
	float y = fmaxf(at.y + depth.min, fminf(o.y, at.y + depth.max));
	float z = fmaxf(at.z + (float)(-(box.y + box.h)), fminf(o.z, at.z + (float)(-box.y)));
	return (x - o.x) * (x - o.x) + (y - o.y) * (y - o.y) + (z - o.z) * (z - o.z) < radius * radius;
}

bool charIntersectSphereHitbox(Vec3 origin, float radius, Vec3 at, Rect box, Range depth)
{
	return intersectSphereHitbox(origin, radius, at, box, depth);
}

// Character.DoExplodeOnCharacter: within a quadrant (256 pixels) of it, the first box the sphere touches takes it
static bool doExplodeOnCharacter(Character* t, Scene* s, SceneObject* instigator, const AttackStats* attack, Vec3 origin,
                                 float radius, const SceneObject* const* exclude, int excludeCount, const DamageInfo* dmg)
{
	if (!t->obj.active || !t->bodyEnabled || charIsDead(t))
		return false;
	for (int i = 0; i < excludeCount; i++)
		if (exclude[i] == &t->obj)
			return false;
	int qx = ((int)t->obj.pos.x >> 8) - ((int)instigator->pos.x >> 8), qy = ((int)t->obj.pos.y >> 8) - ((int)instigator->pos.y >> 8);
	if (abs(qx) > 1 || abs(qy) > 1)
		return false;
	for (int i = 0; i < charVulnBoxCount(t); i++) {
		Rect b = charVulnBox(t, i, false);
		const char* name = charVulnBoxName(t, i);
		if (t->obj.active && b.w > 0 && b.h > 0 && strcmp(name, "ShieldBox") != 0 && strcmp(name, "BodyShieldBox") != 0 &&
		    intersectSphereHitbox(origin, radius, t->obj.pos, b, t->cls->vulnerabilityBoxDepth)) {
			DamageInfo d = dmg ? *dmg : damageInfoGenerate(attack, instigator);
			charApplyAttackDirect(t, s, origin, &d, i);
			return true;
		}
	}
	return false;
}

// charExplodeOnCharactersEx's targets from a place in its order on (hits counted in *n): the players from `player` on,
// then the camera block's wave from its last; or, `b` given, that block's wave from `content` down
static void explodeTargetsFrom(Scene* s, SceneObject* instigator, const AttackStats* attack, Vec3 origin, float radius,
                               int targetType, const SceneObject* const* exclude, int excludeCount, const DamageInfo* dmg,
                               SceneObject** out, int maxOut, int* n, int player, const CamBlock* b, int content)
{
	if (!b) {
		if (targetType == ATTACK_TARGET_PLAYERS_AND_ENEMIES || targetType == ATTACK_TARGET_PLAYERS)
			for (int i = player; i < s->playerCount; i++)
				if (doExplodeOnCharacter((Character*)s->players[i], s, instigator, attack, origin, radius, exclude, excludeCount, dmg)) {
					if (*n < maxOut)
						out[*n] = (SceneObject*)s->players[i]; // (a Player starts with its Character, which starts with its object)
					(*n)++;
				}
		if (!((targetType == ATTACK_TARGET_PLAYERS_AND_ENEMIES || targetType == ATTACK_TARGET_ENEMIES) && s->currentCameraBlock))
			return;
		b = (const CamBlock*)s->currentCameraBlock;
		content = b->contentCount - 1;
	}
	for (int i = content; i >= 0; i--)
		if (i < b->contentCount && b->content[i]->kind == OBJ_ENEMY &&
		    doExplodeOnCharacter((Character*)b->content[i], s, instigator, attack, origin, radius, exclude, excludeCount, dmg)) {
			if (*n < maxOut)
				out[*n] = b->content[i];
			(*n)++;
		}
}

int charExplodeOnCharactersEx(Scene* s, SceneObject* instigator, const AttackStats* attack, Vec3 origin, float radius,
                              int targetType, const SceneObject* const* exclude, int excludeCount, const DamageInfo* dmg,
                              SceneObject** out, int maxOut)
{
	int n = 0;
	if (!instigator || (!attack && !dmg))
		return 0;
	explodeTargetsFrom(s, instigator, attack, origin, radius, targetType, exclude, excludeCount, dmg, out, maxOut, &n, 0, NULL, 0);
	return n < maxOut ? n : maxOut;
}

// A row's targets (charExplodeRowOnCharacters): those that pass doExplodeOnCharacter's checks that don't depend on where
// the explosion is, in charExplodeOnCharactersEx's order, each with its boxes that can take a hit (and where it is in
// that order, to go on from after a hit). One row at a time (another while one's made: the plain checks).
#define ROW_TARGETS 24
#define ROW_BOXES   8
static struct {
	int             count;
	const CamBlock* block; // (the camera block whose wave they're from)
	struct {
		Character* t;
		bool       player; // players[at], or block->content[at]
		int        at;
		Vec3       pos;
		Range      depth;
		int        boxCount;
		int        index[ROW_BOXES];
		Rect       box[ROW_BOXES];
	} target[ROW_TARGETS];
} gRow;
static bool gRowBusy;

// (-1: more targets or boxes than the row holds)
static int rowAdd(Character* t, const SceneObject* instigator, const SceneObject* const* exclude, int excludeCount,
                  bool player, int at)
{
	if (!t->obj.active || !t->bodyEnabled || charIsDead(t))
		return 0;
	for (int i = 0; i < excludeCount; i++)
		if (exclude[i] == &t->obj)
			return 0;
	int qx = ((int)t->obj.pos.x >> 8) - ((int)instigator->pos.x >> 8), qy = ((int)t->obj.pos.y >> 8) - ((int)instigator->pos.y >> 8);
	if (abs(qx) > 1 || abs(qy) > 1)
		return 0;
	if (gRow.count >= ROW_TARGETS)
		return -1;
	__typeof__(gRow.target[0])* e = &gRow.target[gRow.count];
	e->boxCount = 0;
	for (int i = 0; i < charVulnBoxCount(t); i++) {
		Rect b = charVulnBox(t, i, false);
		const char* name = charVulnBoxName(t, i);
		if (t->obj.active && b.w > 0 && b.h > 0 && strcmp(name, "ShieldBox") != 0 && strcmp(name, "BodyShieldBox") != 0) {
			if (e->boxCount >= ROW_BOXES)
				return -1;
			e->index[e->boxCount] = i;
			e->box[e->boxCount++] = b;
		}
	}
	if (!e->boxCount) // (nothing of it the sphere could touch)
		return 0;
	e->t = t;
	e->player = player;
	e->at = at;
	e->pos = t->obj.pos;
	e->depth = t->cls->vulnerabilityBoxDepth;
	gRow.count++;
	return 1;
}

static bool rowMake(Scene* s, const SceneObject* instigator, int targetType, const SceneObject* const* exclude,
                    int excludeCount)
{
	gRow.count = 0;
	gRow.block = NULL;
	if (targetType == ATTACK_TARGET_PLAYERS_AND_ENEMIES || targetType == ATTACK_TARGET_PLAYERS)
		for (int i = 0; i < s->playerCount; i++)
			if (rowAdd((Character*)s->players[i], instigator, exclude, excludeCount, true, i) < 0)
				return false;
	if ((targetType == ATTACK_TARGET_PLAYERS_AND_ENEMIES || targetType == ATTACK_TARGET_ENEMIES) && s->currentCameraBlock) {
		const CamBlock* b = (const CamBlock*)s->currentCameraBlock;
		gRow.block = b;
		for (int i = b->contentCount - 1; i >= 0; i--)
			if (b->content[i]->kind == OBJ_ENEMY &&
			    rowAdd((Character*)b->content[i], instigator, exclude, excludeCount, false, i) < 0)
				return false;
	}
	return true;
}

int charExplodeRowOnCharacters(CharExplodeRow* row, Scene* s, SceneObject* instigator, const AttackStats* attack,
                               Vec3 origin, float radius, int targetType, const SceneObject* const* exclude,
                               int excludeCount, const DamageInfo* dmg, SceneObject** out, int maxOut)
{
	if (!instigator || (!attack && !dmg))
		return 0;
	if (row->state == 0) { // (the row's first: its targets)
		row->state = 2;
		if (!gRowBusy) {
			gRowBusy = true;
			if (rowMake(s, instigator, targetType, exclude, excludeCount))
				row->state = 1;
			else
				gRowBusy = false;
		}
	}
	if (row->state != 1)
		return charExplodeOnCharactersEx(s, instigator, attack, origin, radius, targetType, exclude, excludeCount, dmg, out,
		                                 maxOut);
	for (int j = 0; j < gRow.count; j++)
		for (int k = 0; k < gRow.target[j].boxCount; k++) {
			if (!intersectSphereHitbox(origin, radius, gRow.target[j].pos, gRow.target[j].box[k], gRow.target[j].depth))
				continue;
			// A hit (doExplodeOnCharacter's): what it changes is checked again, by the rest of this explosion (from the
			// target after it) and the row's next ones
			Character* t = gRow.target[j].t;
			bool player = gRow.target[j].player;
			int at = gRow.target[j].at, vi = gRow.target[j].index[k];
			const CamBlock* b = gRow.block;
			row->state = 2;
			gRowBusy = false;
			DamageInfo d = dmg ? *dmg : damageInfoGenerate(attack, instigator);
			charApplyAttackDirect(t, s, origin, &d, vi);
			int n = 0;
			if (n < maxOut)
				out[n] = &t->obj;
			n++;
			if (player)
				explodeTargetsFrom(s, instigator, attack, origin, radius, targetType, exclude, excludeCount, dmg, out, maxOut,
				                   &n, at + 1, NULL, 0);
			else
				explodeTargetsFrom(s, instigator, attack, origin, radius, targetType, exclude, excludeCount, dmg, out, maxOut,
				                   &n, 0, b, at - 1);
			return n < maxOut ? n : maxOut;
		}
	return 0;
}

void charExplodeRowEnd(CharExplodeRow* row)
{
	if (row->state == 1)
		gRowBusy = false;
	row->state = 0;
}

void charExplodeOnCharacters(Scene* s, SceneObject* instigator, const AttackStats* attack, Vec3 origin, float radius,
                             int targetType)
{
	charExplodeOnCharactersEx(s, instigator, attack, origin, radius, targetType, NULL, 0, NULL, NULL, 0);
}

SceneObject* charStartDeathFX(Character* c, Scene* s)
{
	if (!c->cls->deathFXPath[0])
		return NULL;
	SceneObject* o = sceneSpawnByPath(s, c->cls->deathFXPath, c->obj.pos);
	if (o && c->cls->deathFXInheritFlip)
		sceneSetObjectFlipped(o, c->obj.flipped);
	return o;
}

bool gCharShakingEnabled = true;

void charStartShake(Character* c, float duration, float frequency, float amplitude)
{
	if (!gCharShakingEnabled) // (Character.StartShake / StartHitShake / StartBlockShake: the Shaking option)
		return;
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

static void hpChanged(Character* c)
{
	if (c->cvt && c->cvt->hpChanged)
		c->cvt->hpChanged(c);
}

static void setHP(Character* c, int hp)
{
	c->hp = hp < c->minHP ? c->minHP : hp > c->maxHP ? c->maxHP : hp;
	hpChanged(c);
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

// DamageInfoEx.GetDamage (Hard doubles damage to players; survival: the Brute and All In perks, enemy ranks)
// DamageInfoEx.CanDealMutationFallbackDamage (a grab, or a freeze) with its DamageMutationFallback, on a mutated player
static bool mutationFallback(const DamageInfo* d, const Character* victim)
{
	bool canDeal = d->canInitiateGrab || d->damageType == DAMAGE_FREEZE || d->damageType == DAMAGE_PARADOX_CRYSTAL_FREEZE;
	return victim->obj.kind == OBJ_PLAYER && playerIsMutationApplied((const Player*)victim) && canDeal &&
	       d->hasDamageMutationFallback;
}

static float getDamage(const DamageInfo* d, const Character* victim)
{
	bool victimIsPlayer = victim->obj.kind == OBJ_PLAYER;
	const SceneObject* owner = d->owner;
	float n = mutationFallback(d, victim) ? d->damageMutationFallback
	        : (victimIsPlayer && d->hasDamagePlayer) ? d->damagePlayer : d->damage;
	if (victimIsPlayer && victim->scene && victim->scene->difficulty == 2)
		n *= 2.0f;
	else if (gSurvival && victimIsPlayer && playerHasStatusEffect((const Player*)victim, PLAYER_STATUS_BRUTE))
		n *= gSurvival->data->bruteEnemyDamageMulti;
	else if (gSurvival && victimIsPlayer && playerHasStatusEffect((const Player*)victim, PLAYER_STATUS_ALL_IN))
		n *= gSurvival->data->allInEnemyDamageMulti;
	else if (gSurvival && victim->obj.kind == OBJ_ENEMY && owner && owner->kind == OBJ_PLAYER &&
	         playerHasStatusEffect((const Player*)owner, PLAYER_STATUS_BRUTE))
		n *= gSurvival->data->brutePlayerDamageMulti;
	if (owner && owner->kind == OBJ_ENEMY) {
		const Enemy* e = (const Enemy*)owner;
		if (e->rank == 2)
			n *= e->data->e.rank2DamageMulti;
		else if (e->rank == 3)
			n *= e->data->e.rank3DamageMulti;
	}
	return n;
}

// Character.CurrentKnockdownImpulseScale (survival's bouncing enemies modifier: more)
float charKnockdownImpulseScale(const Character* c)
{
	if (!gSurvival || !gSurvival->info->modifierBouncingEnemies)
		return c->cls->knockdownImpulseScale;
	return c->cls->knockdownImpulseScale * gSurvival->data->bouncingEnemiesPushbackFactor;
}

// Character.SetupPushback (Init's; survival's bouncing enemies modifier: more)
void charSetupPushback(Character* c)
{
	float k = gSurvival && gSurvival->info->modifierBouncingEnemies ? gSurvival->data->bouncingEnemiesPushbackFactor : 1.0f;
	c->pbSpeedFactor = c->cls->pushbackSpeedFactor * k;
}

void charHurtDirect(Character* c, int damage) { setHP(c, c->hp - damage); }

float charGetDamage(const DamageInfo* d, const Character* victim) { return getDamage(d, victim); }

bool charHurt(Character* c, Scene* s, const DamageInfo* d)
{
	(void)s;
	if (!d || !d->valid)
		return false;
	int damage = (int)getDamage(d, c);
	// (CanForceImmediateDamage: a mutation's fallback damage is dealt at once, even by a freeze)
	if ((d->damageProperties & DAMAGE_FLAG_NO_IMMEDIATE_DAMAGE) && !mutationFallback(d, c))
		damage = 0;
	if (c->hurtOwner) { // (KrangTorso.Hurt: its owner's HurtDirect; its owner beaten, both flash)
		extern void enemyOnOwnerHurt(Character* c);
		charHurtDirect(c->hurtOwner, damage);
		enemyOnOwnerHurt(c);
		return true;
	}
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
	hpChanged(c);
	c->canBeHurt = true;
	c->isInvulnerable = false;
	c->blinkAccumulatedTime = 0;
	c->canDoDamage = true;
}

void charStartPreDeath(Character* c, Scene* s)
{
	// (Everyone ported has a body.)
	if (c->cls->hasPreDeathFX) {
		SceneObject* o = sceneSpawnByPath(s, c->cls->preDeathFXPath, c->obj.pos);
		if (o && c->cls->preDeathFXInheritFlip)
			sceneSetObjectFlipped(o, c->obj.flipped);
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

// Character.SnapInsideCameraBounds: back inside the camera's frame (less its margins), up or down
static void snapInsideCameraBounds(Character* c)
{
	const StageCamera* cam = c->scene ? c->scene->camera : NULL;
	if (!cam)
		return;
	int mx = c->cameraMarginOverrideX >= 0 ? c->cameraMarginOverrideX : c->cls->cameraMarginX, my = c->cls->cameraMarginY;
	mx = mx > 1 ? mx : 1;
	my = my > 1 ? my : 1;
	int top = (int)cam->y + my, bottom = (int)cam->y + CAMERA_FRAME_H - my; // (the screen zone, inflated inward)
	int boxTop = (int)(c->obj.pos.y - c->obj.pos.z) + c->box.y, boxBottom = boxTop + c->box.h;
	if (boxTop < top && c->collideWithCameraTop)
		c->obj.pos.y += (float)(top - boxTop);
	else if (boxBottom > bottom && c->collideWithCameraBottom)
		c->obj.pos.y += (float)(bottom - boxBottom);
}

void charEnableFallOffBottomIfKO(Character* c)
{
	// A hover board's rider back inside the frame; KO'd characters off a ride (or with it gone) stop being held by
	// the camera's bottom edge.
	if (charHasFlyingVehicle(c))
		snapInsideCameraBounds(c);
	if (charIsDead(c) && (c->vehicleType == VEHICLE_NONE || charIsVehicleDestroyed(c)))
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
		HitEvent* h = SNAP_REALLOC(c->hits, cap, HitEvent);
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
	// A projectile never hits its owner, nor what it was told to ignore (unless it was deflected).
	if (d->owner && d->owner->kind == OBJ_PROJECTILE) {
		const Projectile* p = (const Projectile*)d->owner;
		if (!p->wasDeflected && (p->owner == &c->obj || p->ignore == &c->obj))
			return true;
	}
	if ((d->multiHitCount > 0 || damageMultiHitInfinite(d)) && d->multiHitBossOnly && h && h->multi)
		return true;
	extern bool enemyRatKingIgnoresDamage(const struct Enemy* e, const DamageInfo* d);
	if (c->obj.kind == OBJ_ENEMY && enemyRatKingIgnoresDamage((const struct Enemy*)c, d)) // (RatKing.ShouldIgnoreAttack)
		return true;
	extern bool enemySlashIgnoresDamage(const struct Enemy* e, const DamageInfo* d);
	if (c->obj.kind == OBJ_ENEMY && enemySlashIgnoresDamage((const struct Enemy*)c, d)) // (Slash.ShouldIgnoreAttack)
		return true;
	extern bool breakableIgnoresDamage(const Character* c, const DamageInfo* d);
	if (c->obj.kind == OBJ_BREAKABLE && breakableIgnoresDamage(c, d)) // (MetalheadGroundDud.ShouldIgnoreAttack)
		return true;
	extern bool enemyTempestraBossIgnoresDamage(const struct Enemy* e, const DamageInfo* d);
	if (c->obj.kind == OBJ_ENEMY && enemyTempestraBossIgnoresDamage((const struct Enemy*)c, d)) // (Tokka's, Tempestra's)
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
		// (a Projectile, a Throwable too: the way it's flying across)
		if (attacker && attacker->kind == OBJ_PROJECTILE) {
			const Character* a = (const Character*)attacker;
			if (a->speed.x != 0)
				return (a->speed.x < 0) == !c->obj.flipped;
		}
		// (a Character, a player, an enemy or a breakable (a NonPlayerCharacter), in the air: the way it's flying across)
		if (attacker && (attacker->kind == OBJ_PLAYER || attacker->kind == OBJ_ENEMY || attacker->kind == OBJ_BREAKABLE)) {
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
	if (c->shieldWeakSpots) { // (WeakSpots setup: with a weak spot hit too, the shield box's hit is dropped)
		bool other = false;
		int shield = -1;
		for (int i = 0; i < count; i++) {
			if (wasHitInValidShieldBox(c, d->owner, boxes[i]))
				shield = boxes[i];
			else
				other = true;
		}
		if (!other || shield == -1)
			return;
		for (int i = 0; i < count; i++)
			if (boxes[i] == shield)
				boxes[i] = -1;
		return;
	}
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
	int hpLoss = prevHP - c->hp; // (AttackResultExtraInfo.HPLoss, before the result's processed)
	c->pendingHit = *r;
	c->cvt->processAttackResult(c, s, r, true);
	sceneBroadcast(s, &c->obj, MSG_ATTACK_RESULT, r);
	if (s->challenges) // (and the stage's: its challenges)
		challengesAttackResult(s, c->obj.kind == OBJ_PLAYER, hpLoss, r->damage.valid ? r->damage.damageType : 0,
		                       r->damage.valid && r->damage.attack ? r->damage.attack->name : NULL);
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
	int currentHP = c->hurtOwner ? c->hurtOwner->hp : c->hp; // (CurrentHP: KrangTorso's its owner's)
	DamageInfo dmg = *dIn;
	float damage = getDamage(&dmg, c);
	bool noKO = c->hasArmorNoKO || (c->currentAttack && c->currentAttack->attackerEffect == ATTACKER_EFFECT_ARMOR_NO_KO);
	if (canBeArmored(c) && noKO && (float)currentHP <= damage) {
		if (c->obj.kind == OBJ_PLAYER) {
			dmg.hasDamagePlayer = true;
			dmg.damagePlayer = (float)(currentHP - 1);
		} else {
			dmg.damage = (float)(currentHP - 1);
		}
	}
	if (!c->cvt->hurt(c, s, &dmg))
		return;
	bool ko = charIsDead(c);
	uint8_t t = dmg.damageType;
	// CanGetFreezeDamage, CanGetBurnDamage, CanGetElectricDamage, CanGetSquishedDamage: players only, not mutated
	bool special = c->obj.kind == OBJ_PLAYER && !playerIsMutationApplied((const Player*)c);
	if (!ko && charIsCurrentlyArmored(c) && t != DAMAGE_HOLE && t != DAMAGE_SQUISHED)
		r->result = RESULT_ARMORED;
	else if (t == DAMAGE_DIZZY)
		r->result = RESULT_DIZZY;
	else if (!ko && (t == DAMAGE_FREEZE || t == DAMAGE_PARADOX_CRYSTAL_FREEZE) && special)
		r->result = t == DAMAGE_PARADOX_CRYSTAL_FREEZE ? RESULT_PARADOX_CRYSTAL_FROZEN : RESULT_FROZEN;
	else if (t == DAMAGE_BURN && special)
		r->result = RESULT_BURNT;
	else if (t == DAMAGE_ELECTRIC && special)
		r->result = RESULT_ELECTROCUTED;
	else if (!ko && t == DAMAGE_SQUISHED && charIsOnGround(c) && special)
		r->result = RESULT_SQUISHED;
	else if (t == DAMAGE_HOLE)
		r->result = RESULT_FALL_IN_HOLE;
	else if (t != DAMAGE_NORMAL && t != DAMAGE_POKE_DAMAGE && t != DAMAGE_STOMACH && t != DAMAGE_NO_KO &&
	         t != DAMAGE_NO_KO_GRAB_ANTIC)
		r->result = RESULT_KNOCKDOWN;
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
	if (attacker && c->cvt->ignoresAttacker && c->cvt->ignoresAttacker(c, attacker))
		return r;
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
	int reaction = d->attack ? d->attack->hitDirectionType : HIT_DIR_RELATIVE_TO_PIVOT;
	r.normal = (Vec3){ 1.0f * (float)charHitDirection(reaction, d->owner, &c->obj, signi(c->obj.pos.x - attacker->obj.pos.x)), 0, 0 };
	c->lastAttacker = &attacker->obj;
	// (TriceratonEnforcer.ApplyAttack, Zorax's: a shield breaker breaks the shield before base.ApplyAttack's
	// CreateDefaultAttackResult, so the overlap is with its Death animation's box: none, no hit spark. A block's
	// result is made before the block, the shield as it was: the checks change nothing.)
	bool blocked = attacker && c->cvt->blocksAttack && c->cvt->blocksAttack(c, attacker, d);
	r.overlap = rectIntersect(charVulnBox(c, vulnIndex, true), attackBox);
	if (blocked) {
		charAddHitToProcessed(c, d);
		charBlockIncomingAttack(c, s, &r);
		return r;
	}
	if ((d->canBeBlocked || (c->cvt->canAlwaysBlock && c->cvt->canAlwaysBlock(c))) &&
	    wasHitInValidShieldBox(c, d->owner, vulnIndex)) {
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

// Character.OnAttackBlock (StartBlockedHit), and its overrides
void charOnAttackBlock(Character* c, Scene* s, const AttackResult* r)
{
	charInitializePushback(c, r->damage.pushbackImpulse, r->normal);
	charApplyPushback(c, asCharacter(attackResultInstigator(r)));
	c->hasStartedHitReaction = true;
	if (c->obj.visibleOnScreen)
		scenePlaySound(s, c->cls->blockSound);
	if (c->cvt->onAttackBlock)
		c->cvt->onAttackBlock(c, s, r);
}

// Character.BlockIncomingAttack
void charBlockIncomingAttack(Character* c, Scene* s, AttackResult* r)
{
	charOnAttackBlock(c, s, r);
	r->result = RESULT_BLOCKED;
	c->pendingHit = *r;
	c->cvt->processAttackResult(c, s, r, true);
}

void charOnAttackOutcome(Character* c, Scene* s, const AttackResult* r)
{
	if (c->cvt->replaceAttackOutcome && c->cvt->replaceAttackOutcome(c, s, r))
		return;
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
	// The attacker: any Character (a thrown breakable too)
	SceneObject* inst = attackResultInstigator(r);
	if (inst && (inst->kind == OBJ_PLAYER || inst->kind == OBJ_ENEMY || inst->kind == OBJ_BREAKABLE)) {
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
		charApplyPushback(c, asCharacter(attackResultInstigator(&c->currentHit)));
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
			c->obj.pos = charAdjustPosition(c, (Vec3){ c->obj.pos.x, c->obj.pos.y, c->obj.pos.z + d->knockdownVerticalRepositionHeight });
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
		float scale = charKnockdownImpulseScale(c);
		if (!c->knockdownHasDirection)
			c->speed = (Vec3){ h.speed * (float)(-charHValue(c)) * scale, 0.0f * scale, v.speed * scale };
		else
			c->speed = (Vec3){ h.speed * c->knockdownDirection[0] * scale, h.speed * c->knockdownDirection[1] * scale, v.speed * scale };
		float mx = h.deceleration == 0 ? c->speed.x : 0;
		float my = h.deceleration == 0 ? c->speed.y : 0;
		c->maxSpeed = (Vec3){ mx * scale, my * scale, charGravityMax(c) };
		if (!c->knockdownHasDirection)
			c->accel = (Vec3){ h.deceleration, 0, charGravityAccel(c) };
		else
			c->accel = (Vec3){ h.deceleration * fabsf(c->knockdownDirection[0]), h.deceleration * fabsf(c->knockdownDirection[1]),
			                   charGravityAccel(c) };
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
		// (a survival camera block's CameraBounceFactor; 1 for the others)
		float k = s->currentCameraBlock && s->currentCameraBlock->kind == OBJ_CAMBLOCK
		              ? ((const CamBlock*)s->currentCameraBlock)->data->cameraBounceFactor : 1.0f;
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
	float scale = charKnockdownImpulseScale(c);
	c->speed = (Vec3){ h.speed * signf(c->speed.x) * n * scale, 0.0f * scale, v.speed * n * scale };
	c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
	c->accel = (Vec3){ h.deceleration, 0, charGravityAccel(c) };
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
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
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
	c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, charGravityMax(c) };
	c->accel = (Vec3){ c->thrownHorizontalImpulse.deceleration, c->thrownDepthImpulse.deceleration, charGravityAccel(c) };
}

void charStartThrownBounce(Character* c, Scene* s)
{
	float scale = charKnockdownImpulseScale(c);
	Impulse h = c->cls->thrownBounceHorizontalBounce, v = c->cls->thrownBounceVerticalBounce;
	c->speed = (Vec3){ h.speed * signf(c->speed.x) * scale, 0.0f * scale, v.speed * scale };
	c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
	c->accel = (Vec3){ h.deceleration, 0, charGravityAccel(c) };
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

static bool isZero(Vec3 v) { return v.x == 0 && v.y == 0 && v.z == 0; }

// Character.UpdateGrabReaction: the victim follows its grabber (a player: to its hands, where its conveyor is taking
// it), unless a conveyor is taking the victim itself; keeping its own, it's the victim that moves the grabber along
void charUpdateGrabReactionEx(Character* c, Scene* s, float dt, bool keepOwnPlayfieldPassiveSpeed)
{
	(void)s;
	Character* g = c->grabInstigator;
	Character* sync = c->syncedReactionInstigator;
	Vec3 own = c->passiveSpeed;
	if (keepOwnPlayfieldPassiveSpeed) {
		if (g && isZero(g->passiveSpeed))
			g->obj.pos = (Vec3){ g->obj.pos.x + own.x * dt, g->obj.pos.y + own.y * dt, g->obj.pos.z + own.z * dt };
		else if (sync && isZero(sync->passiveSpeed))
			sync->obj.pos = (Vec3){ sync->obj.pos.x + own.x * dt, sync->obj.pos.y + own.y * dt, sync->obj.pos.z + own.z * dt };
		return;
	}
	if (!isZero(own))
		return;
	if (g) {
		Vec3 gp = g->passiveSpeed;
		if (g->obj.kind == OBJ_PLAYER) {
			Vec3 v = charGrabVictimPosition(g);
			c->obj.pos = (Vec3){ v.x + gp.x * dt, v.y + gp.y * dt, v.z + gp.z * dt };
		} else {
			c->obj.pos = (Vec3){ c->obj.pos.x + gp.x * dt, c->obj.pos.y + gp.y * dt, c->obj.pos.z + gp.z * dt };
		}
	} else if (sync) {
		Vec3 sp = sync->passiveSpeed;
		c->obj.pos = (Vec3){ c->obj.pos.x + sp.x * dt, c->obj.pos.y + sp.y * dt, c->obj.pos.z + sp.z * dt };
	}
}

void charUpdateGrabReaction(Character* c, Scene* s, float dt) { charUpdateGrabReactionEx(c, s, dt, false); }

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
		if ((flags & (s->allowSpawningOverPits ? 0x0300 : 0x0100)) && h < 32767 && (float)h - position.z < 8) { // (FLOOR, PIT)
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
static Animator* attackAnimator(Character* c, const AttackStats* a);

bool charSetupHomingTarget(Character* c, Scene* s, const AttackStats* a, int homing)
{
	if (!a || !attackIsMelee(a) || !(a->homingRadius > 0) || !(a->homingLength > 0))
		return false;
	Vec3 p = c->obj.pos;
	Rect r = { (int)(c->obj.flipped ? (p.x - a->homingLength - 1.0f) : (p.x + 1.0f)), (int)(p.y - a->homingRadius),
	           (int)a->homingLength, (int)a->homingRadius * 2 };
	float best = FLT_MAX;
	Character* target = NULL;
	static Character* list[SCENE_MAX_OBJECTS]; // (static: off the stack)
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
		Animator* an = attackAnimator(c, a); // (GetAttackAnimator: a mutation's own)
		num3 = animTimeUntilMessage(an, "StartOfRecovery");
		if (num3 <= 0)
			num3 = animCurrentDuration(an);
	}
#ifdef SURVIVAL_DEBUG
	if (getenv("SCNHOMING")) {
		extern int gSurvivalDebugFrame;
		printf("  f%d homing %s -> %s ty %.9g py %.9g num3 %.9g tspeedy %.9g jumpH %.9g accz %.9g ground %d\n", gSurvivalDebugFrame,
		       c->obj.name ? c->obj.name : "?", target->obj.name ? target->obj.name : "?", (double)target->obj.pos.y, (double)p.y,
		       (double)num3, (double)target->speed.y, (double)charCurrentJumpHeight(c), (double)c->accel.z, charOnGround(c));
	}
#endif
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

// GetAttackAnimator / PlayAttackAnimation: the character's own animator unless its class says otherwise
static Animator* attackAnimator(Character* c, const AttackStats* a)
{
	return c->cvt->attackAnimator ? c->cvt->attackAnimator(c, a) : &c->anim;
}

// Character.GetAttackAnimations: the attack's own, unless the class picks others
static void attackAnimations(const Character* c, const AttackStats* a, const char** anim, const char** loop,
                             const char** recovery)
{
	if (c->cvt && c->cvt->attackAnimations && c->cvt->attackAnimations(c, a, anim, loop, recovery))
		return;
	*anim = a->anim;
	*loop = a->animLoop;
	*recovery = a->animRecovery;
}

static void playAttackAnimation(Character* c, const AttackStats* a, const char* name)
{
	Animator* an = attackAnimator(c, a);
	if (an == &c->anim)
		charPlayAnimation(c, name, false, 1);
	else // (CurrentAnimationName's setter)
		animatorSetAnim(an, animFind(an->set, name));
}

void charStartAttack(Character* c, Scene* s, const AttackStats* a, int homing, bool checkHoming)
{
	if (a && attackIsMelee(a) && !a->keepCurrentSpeedDuringAntic)
		c->maxSpeed = (Vec3){ c->maxSpeed.x * 0.0f, c->maxSpeed.y * 0.0f, c->maxSpeed.z * 1.0f };
	if (a) {
		const char* anim, *loop, *recovery;
		attackAnimations(c, a, &anim, &loop, &recovery);
		if (anim[0])
			playAttackAnimation(c, a, anim);
		else if (loop[0])
			playAttackAnimation(c, a, loop);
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
	Animator* an = attackAnimator(c, a);
	const char* anim, *loop, *recovery;
	attackAnimations(c, a, &anim, &loop, &recovery);
	if (an->finished) {
		const char* name = animatorName(an);
		if (equalsIgnoreCase(name, anim)) {
			if (!loop[0])
				return true;
			if (c->attackState != ATTACK_STATE_DELIVERY)
				c->cvt->onAttackAnticEnd(c, s);
			playAttackAnimation(c, a, loop);
		} else if (equalsIgnoreCase(name, recovery)) {
			return true;
		}
	}
	if (equalsIgnoreCase(animatorName(an), loop) && c->hasAttackLoopTimer && !charIsFrozen(c)) {
		c->attackLoopTimer -= dt;
		if (c->attackLoopTimer <= 0) {
			if (!recovery[0])
				return true;
			if (c->attackState != ATTACK_STATE_RECOVERY)
				c->cvt->onAttackRecoveryStart(c, s);
			playAttackAnimation(c, a, recovery);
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
	if (set->attackReach) // (worked out with the set: animdata.c's buildAttackReach, the loop below)
		return (Rect){ set->attackReach[ai * 4], set->attackReach[ai * 4 + 1], set->attackReach[ai * 4 + 2],
		               set->attackReach[ai * 4 + 3] };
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
static Rect animationAttackReach(const Character* c, const Animator* an, const char* animName)
{
	if (animFind(an->set, animName) < 0)
		return (Rect){ 0, 0, 0, 0 };
	Rect r = animAttackReach(an->set, animName);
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
	const Animator* an = attackAnimator((Character*)c, a);
	const char* anim, *loop, *recovery;
	attackAnimations(c, a, &anim, &loop, &recovery);
	if (anim[0])
		r = rectUnion(r, animationAttackReach(c, an, anim));
	if (loop[0])
		r = rectUnion(r, animationAttackReach(c, an, loop));
	if (recovery[0])
		r = rectUnion(r, animationAttackReach(c, an, recovery));
	return r;
}

// ---- Boxes ----

// (GetAttackBox / GetVulnerabilityBox: its own animator's, or the one the class puts in its place)
static const Animator* ownBoxAnim(const Character* c)
{
	const Animator* a = c->cvt && c->cvt->ownBoxAnimator ? c->cvt->ownBoxAnimator(c) : NULL;
	return a ? a : &c->anim;
}
static bool ownBoxOverridden(const Character* c) { return ownBoxAnim(c) != &c->anim; }
static const TanmFrame* curFrame(const Character* c) { const Animator* a = ownBoxAnim(c); return &a->set->frames[animatorFrame(a)]; }

// (float)rint((double)v), half to even: under 2^22 the sum with 1.5 * 2^23 is a float with no fraction bits left, so the
// addition rounds v to a whole number (the default rounding) and the subtraction is exact (every float checked; the
// only difference, a zero's sign, compares and converts the same). A stampede's scaled rats' boxes, cheaply.
static inline float rintFloat(float v)
{
	if (fabsf(v) < 4194304.0f) {
		float t = v + 12582912.0f;
		return t - 12582912.0f;
	}
	return (float)rint((double)v);
}

// AnimatedObject2d.TransformBox at the animator's position (the object's, plus its animation offset).
// ParisMath.PivotPoint: the rectangle grown to take in a scaled corner (rounded half to even; x, y rounded already)
static Rect pivotPoint(float x, float y, Rect r)
{
	if (x < (float)r.x) {
		r.w += (int)((float)r.x - x);
		r.x = (int)x;
	}
	if (y < (float)r.y) {
		r.h += (int)((float)r.y - y);
		r.y = (int)y;
	}
	if (x > (float)(r.x + r.w))
		r.w += (int)(x - (float)(r.x + r.w));
	if (y > (float)(r.y + r.h))
		r.h += (int)(y - (float)(r.y + r.h));
	return r;
}

// ParisMath.TransformBox scaled: the corners' box, grown from an empty one at the origin (its animator's Scale)
static Rect scaleBox(const Character* c, Rect r)
{
	if (r.w <= 0 || c->scale == 0 || c->scale == 1)
		return r;
	// (each corner's two coordinates, rounded once each)
	float x0 = rintFloat((float)r.x * c->scale), x1 = rintFloat((float)(r.x + r.w) * c->scale);
	float y0 = rintFloat((float)r.y * c->scale), y1 = rintFloat((float)(r.y + r.h) * c->scale);
	Rect e = { 0, 0, 0, 0 };
	e = pivotPoint(x0, y0, e);
	e = pivotPoint(x1, y0, e);
	e = pivotPoint(x0, y1, e);
	e = pivotPoint(x1, y1, e);
	return e;
}

// The facing a box of `set` takes: a separate own-box animator's own (a mutation's, set only at its Reset and Render)
static bool boxSetFlipped(const Character* c, const AnimSet* set)
{
	const Animator* a = ownBoxAnim(c);
	if (a != &c->anim && set == a->set && c->cvt->ownBoxFlipped)
		return c->cvt->ownBoxFlipped(c);
	return c->obj.flipped;
}

static Rect transformBoxEx(const Character* c, const TanmBox* b, bool global, bool flipped)
{
	Rect r = scaleBox(c, (Rect){ b->x, b->y, b->w, b->h });
	if (r.w > 0) {
		if (flipped)
			r.x = -r.w - r.x;
		if (c->obj.kind == OBJ_PROJECTILE && ((const Projectile*)c)->verticalFlipped) // (VerticalFlipped: a projectile's)
			r.y = -r.h - r.y;
		if (global) {
			Vec3 p = { c->obj.pos.x + c->animOffset.x, c->obj.pos.y + c->animOffset.y, c->obj.pos.z + c->animOffset.z };
			r.x += (int)p.x;
			r.y += (int)(p.y - p.z);
		}
	}
	return r;
}

static Rect transformBox(const Character* c, const TanmBox* b, bool global)
{
	return transformBoxEx(c, b, global, c->obj.flipped);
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

static bool boxAnimShown(const Character* c) { return c->boxAnimator && c->boxAnimator->visible; }
static const TanmFrame* boxAnimFrame(const Character* c) { return &c->boxAnimator->set->frames[animatorFrame(c->boxAnimator)]; }

static int baseAttackBoxCount(const Character* c)
{
	if (ownBoxOverridden(c))
		return curFrame(c)->attackCount;
	return curFrame(c)->attackCount + (equipShown(c) ? equipFrame(c)->attackCount : 0) +
	       (boxAnimShown(c) ? boxAnimFrame(c)->attackCount : 0);
}

// ---- Box layers ----

static const TanmFrame* layerFrame(const CharBoxLayer* l) { return &l->anim->set->frames[animatorFrame(l->anim)]; }
static bool layerShown(const CharBoxLayer* l) { return l->anim && l->anim->set && l->anim->visible; }

// The box layer of the i-th box past `base` (vuln: of the vulnerability boxes), its box within (NULL: none)
static const CharBoxLayer* layerBoxAt(const Character* c, int i, int base, bool vuln, const TanmBox** box)
{
	i -= base;
	if (i < 0)
		return NULL;
	for (int k = 0; k < c->boxLayerCount; k++) {
		const CharBoxLayer* l = &c->boxLayers[k];
		if (!layerShown(l))
			continue;
		const TanmFrame* f = layerFrame(l);
		int n = vuln ? f->vulnCount : f->attackCount;
		if (i < n) {
			*box = &l->anim->set->boxes[f->boxFirst + (vuln ? f->attackCount : 0) + i];
			return l;
		}
		i -= n;
	}
	return NULL;
}

static int layerBoxCount(const Character* c, bool vuln)
{
	int n = 0;
	for (int k = 0; k < c->boxLayerCount; k++)
		if (layerShown(&c->boxLayers[k]))
			n += vuln ? layerFrame(&c->boxLayers[k])->vulnCount : layerFrame(&c->boxLayers[k])->attackCount;
	return n;
}

// AnimatedObject2d.TransformBox (global) at the layer's position and facing
static Rect layerBox(const CharBoxLayer* l, const TanmBox* b, bool global)
{
	Rect r = { b->x, b->y, b->w, b->h };
	if (r.w > 0) {
		if (l->flipped)
			r.x = -r.w - r.x;
		if (global) {
			r.x += (int)l->x;
			r.y += (int)l->y;
		}
	}
	return r;
}

int charAttackBoxCount(const Character* c) { return baseAttackBoxCount(c) + layerBoxCount(c, false); }

// The i-th attack box: the character's own, then the equipment's, then the extra animator's (*extra true).
static bool attackBoxAtEx(const Character* c, int i, const AnimSet** set, const TanmBox** box, bool* extra)
{
	const TanmFrame* f = curFrame(c);
	*extra = false;
	if (i < 0)
		return false;
	if (i < f->attackCount) {
		*set = ownBoxAnim(c)->set;
		*box = &ownBoxAnim(c)->set->boxes[f->boxFirst + i];
		return true;
	}
	i -= f->attackCount;
	if (ownBoxOverridden(c))
		return false;
	if (equipShown(c)) {
		const TanmFrame* e = equipFrame(c);
		if (i < e->attackCount) {
			*set = c->equip.set;
			*box = &c->equip.set->boxes[e->boxFirst + i];
			return true;
		}
		i -= e->attackCount;
	} else if (!boxAnimShown(c) && c->hasEquip) { // (the weapon's own box list, as before)
		const TanmFrame* e = equipFrame(c);
		if (i >= e->attackCount)
			return false;
		*set = c->equip.set;
		*box = &c->equip.set->boxes[e->boxFirst + i];
		return true;
	}
	if (!boxAnimShown(c))
		return false;
	const TanmFrame* x = boxAnimFrame(c);
	if (i >= x->attackCount)
		return false;
	*set = c->boxAnimator->set;
	*box = &c->boxAnimator->set->boxes[x->boxFirst + i];
	*extra = true;
	return true;
}

static bool attackBoxAt(const Character* c, int i, const AnimSet** set, const TanmBox** box)
{
	bool extra;
	return attackBoxAtEx(c, i, set, box, &extra);
}

static Rect attackBoxBase(const Character* c, int i)
{
	const AnimSet* set;
	const TanmBox* b;
	bool extra;
	const CharBoxLayer* l = c->boxLayerCount ? layerBoxAt(c, i, baseAttackBoxCount(c), false, &b) : NULL;
	if (l)
		return layerBox(l, b, true);
	if (!attackBoxAtEx(c, i, &set, &b, &extra))
		return (Rect){ 0, 0, 0, 0 };
	if (!extra)
		return transformBoxEx(c, b, true, boxSetFlipped(c, set));
	Rect r = { b->x, b->y, b->w, b->h }; // (TransformBox at the extra animator's own position and facing)
	if (c->boxAnimFirstPerson) { // (ChromeDome.GetAttackBox: his fist's own box, then on the fist, his depth with it)
		if (r.w > 0 && c->boxAnimFlipped)
			r.x = -r.w - r.x;
		r.x += (int)c->boxAnimPos[0] - 3;
		int num = (int)c->boxAnimPos[1] + 41;
		((Character*)c)->obj.pos.y = (float)(r.y + num);
		r.y += num - r.h;
		return r;
	}
	if (r.w > 0) {
		if (c->boxAnimFlipped)
			r.x = -r.w - r.x;
		r.x += (int)c->boxAnimPos[0];
		r.y += (int)c->boxAnimPos[1];
	}
	return r;
}

Rect charAttackBox(const Character* c, int i)
{
	Rect r = attackBoxBase(c, i);
	if (c->attackBoxesInflated) { // (Rectangle.Inflate(480, 480))
		r.x -= 480;
		r.y -= 480;
		r.w += 960;
		r.h += 960;
	}
	return r;
}

const char* charAttackBoxName(const Character* c, int i)
{
	const AnimSet* set;
	const TanmBox* b;
	const CharBoxLayer* l = c->boxLayerCount ? layerBoxAt(c, i, baseAttackBoxCount(c), false, &b) : NULL;
	if (l)
		return animString(l->anim->set, b->name);
	return attackBoxAt(c, i, &set, &b) ? animString(set, b->name) : "";
}

static bool vulnAnimShown(const Character* c) { return c->vulnAnimator && c->vulnAnimator->visible; }
static const TanmFrame* vulnAnimFrame(const Character* c) { return &c->vulnAnimator->set->frames[animatorFrame(c->vulnAnimator)]; }

static int baseVulnBoxCount(const Character* c)
{
	if (ownBoxOverridden(c))
		return curFrame(c)->vulnCount;
	return curFrame(c)->vulnCount + (equipShown(c) && c->equipmentVulnerable ? equipFrame(c)->vulnCount : 0);
}

static int ownVulnBoxCount(const Character* c) { return baseVulnBoxCount(c) + (vulnAnimShown(c) ? vulnAnimFrame(c)->vulnCount : 0); }

int charVulnBoxCount(const Character* c) { return ownVulnBoxCount(c) + layerBoxCount(c, true); }

// The extra animator's i-th vulnerability box (after the character's own)
static bool extraVulnBoxAt(const Character* c, int i, const AnimSet** set, const TanmBox** box)
{
	i -= baseVulnBoxCount(c);
	if (i < 0 || !vulnAnimShown(c))
		return false;
	const TanmFrame* x = vulnAnimFrame(c);
	if (i >= x->vulnCount)
		return false;
	*set = c->vulnAnimator->set;
	*box = &c->vulnAnimator->set->boxes[x->boxFirst + x->attackCount + i];
	return true;
}

static bool vulnBoxAt(const Character* c, int i, const AnimSet** set, const TanmBox** box)
{
	const TanmFrame* f = curFrame(c);
	if (i < 0)
		return false;
	if (i >= baseVulnBoxCount(c))
		return extraVulnBoxAt(c, i, set, box);
	if (i < f->vulnCount) {
		*set = ownBoxAnim(c)->set;
		*box = &ownBoxAnim(c)->set->boxes[f->boxFirst + f->attackCount + i];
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
	extern bool enemyHasNoVulnerability(const struct Enemy* e);
	if (c->obj.kind == OBJ_ENEMY && enemyHasNoVulnerability((const struct Enemy*)c)) // (Rat.GetVulnerabilityBox)
		return (Rect){ 0, 0, 0, 0 };
	const CharBoxLayer* l = c->boxLayerCount ? layerBoxAt(c, i, ownVulnBoxCount(c), true, &b) : NULL;
	if (l)
		return layerBox(l, b, global);
	if (extraVulnBoxAt(c, i, &set, &b)) { // (at the extra animator's own position and facing)
		Rect r = { b->x, b->y, b->w, b->h };
		if (r.w > 0) {
			if (c->vulnAnimFlipped)
				r.x = -r.w - r.x;
			if (global) {
				r.x += (int)c->vulnAnimPos[0];
				r.y += (int)c->vulnAnimPos[1];
			}
		}
		return r;
	}
	return vulnBoxAt(c, i, &set, &b) ? transformBoxEx(c, b, global, boxSetFlipped(c, set)) : (Rect){ 0, 0, 0, 0 };
}

Rect charVulnBoxDirect(const Character* c, int i, bool global)
{
	const TanmFrame* f = curFrame(c);
	if (i < (int)f->vulnCount)
		return charVulnBox(c, i, global);
	if (!c->hasEquip || !c->equip.set)
		return (Rect){ 0, 0, 0, 0 };
	const TanmFrame* e = equipFrame(c);
	int k = i - (int)f->vulnCount;
	if (k < 0 || k >= (int)e->vulnCount)
		return (Rect){ 0, 0, 0, 0 };
	return transformBox(c, &c->equip.set->boxes[e->boxFirst + e->attackCount + k], global);
}

const char* charVulnBoxName(const Character* c, int i)
{
	const AnimSet* set;
	const TanmBox* b;
	const CharBoxLayer* l = c->boxLayerCount ? layerBoxAt(c, i, ownVulnBoxCount(c), true, &b) : NULL;
	if (l)
		return animString(l->anim->set, b->name);
	return vulnBoxAt(c, i, &set, &b) ? animString(set, b->name) : "";
}

// Character.GetAttackBoxDamageInfo (no body, poke or equipment attacks yet)
const DamageInfo* charAttackBoxDamage(const Character* c, int i)
{
	if (!c->canDoDamage || !c->cvt->canCurrentlyDoDamage(c))
		return NULL;
	const char* n = charAttackBoxName(c, i);
	if (!strcmp(n, "BodyAttackBox"))
		return c->currentBodyAttackDamage.valid ? &c->currentBodyAttackDamage : NULL;
	if (!strcmp(n, "PokeTriggerBox"))
		return c->currentPokeTriggerDamage.valid ? &c->currentPokeTriggerDamage : NULL;
	if (!strcmp(n, "PokeAttackBox"))
		return c->currentPokeAttackDamage.valid ? &c->currentPokeAttackDamage : NULL;
	return c->currentAttackDamage.valid ? &c->currentAttackDamage : NULL;
}

static Range attackBoxDepthBase(const Character* c, int i);
Range charAttackBoxDepth(const Character* c, int i)
{
	Range r = attackBoxDepthBase(c, i);
	if (c->attackBoxesInflated) {
		r.min -= 480;
		r.max += 480;
	}
	return r;
}

static Range attackBoxDepthBase(const Character* c, int i)
{
	const char* name = charAttackBoxName(c, i); // (looked up once)
	if (!strcmp(name, "BodyAttackBox")) {
		if (c->currentBodyAttackDamage.valid)
			return rangeOffset(c->currentBodyAttackDamage.depth, c->obj.pos.y);
		return (Range){ 0, 0 };
	}
	if (!strcmp(name, "PokeTriggerBox") || !strcmp(name, "PokeAttackBox")) {
		const DamageInfo* d = name[4] == 'T' ? &c->currentPokeTriggerDamage : &c->currentPokeAttackDamage;
		if (d->valid)
			return rangeOffset(d->depth, c->obj.pos.y);
		return (Range){ 0, 0 };
	}
	Range r;
	const TanmBox* lb;
	const CharBoxLayer* l = c->boxLayerCount ? layerBoxAt(c, i, baseAttackBoxCount(c), false, &lb) : NULL;
	if (l) // (a layer's: the current attack's depth about its own Y)
		return c->currentAttackDamage.valid ? rangeOffset(c->currentAttackDamage.depth, l->depthY) : (Range){ 0, 0 };
	if (c->cvt && c->cvt->attackBoxDepth && c->cvt->attackBoxDepth(c, i, &r))
		return r;
	if (c->currentAttackDamage.valid)
		return rangeOffset(c->currentAttackDamage.depth, c->obj.pos.y);
	return (Range){ 0, 0 };
}

void charStartBodyAttack(Character* c, const AttackStats* a)
{
	c->currentBodyAttack = a;
	if (a) {
		c->currentBodyAttackDamage = damageInfoGenerate(a, &c->obj);
		c->currentBodyAttackDamage.attackId = ATTACK_ID_MULTIHIT;
	}
}

void charStopBodyAttack(Character* c) { c->currentBodyAttack = NULL; }

Range charVulnBoxDepth(const Character* c) { return rangeOffset(c->cls->vulnerabilityBoxDepth, c->obj.pos.y); }

Range charVulnBoxDepthAt(const Character* c, int i)
{
	const TanmBox* b;
	const CharBoxLayer* l = c->boxLayerCount ? layerBoxAt(c, i, ownVulnBoxCount(c), true, &b) : NULL;
	return l ? rangeOffset(l->vulnDepth, l->depthY) : charVulnBoxDepth(c);
}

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
	// Character.AnimationMessageReceived's "ArmorOff": the attack's armor ends there (the Foot Axe's swing)
	if (!strcmp(event, "ArmorOff"))
		c->isArmorActive = false;
	if (c->cvt->onAnimationEvent)
		c->cvt->onAnimationEvent(c, c->scene, event);
}

void charOnAnimationEvent(Character* c, const Animator* a, const char* event) { onAnimationEvent(c, a, event); }

void charInit(Character* c, const CharacterVT* cvt, const CharClass* cls, const AnimSet* set, Scene* s)
{
	c->cvt = cvt;
	c->cls = cls;
	c->scene = s;
	c->scale = 1;
	c->cameraMarginOverrideX = -1;
	c->shadowVisible = true;
	animatorInit(&c->anim, set);
	c->anim.audible = &c->obj.animAudible; // (AnimatedGameObject's IsAudibleOnScreen)
	c->anim.onEvent = onAnimationEvent;
	c->anim.eventCtx = c;
	// The overlay animator on the same set (its setup's messages: no handler, no sounds before its Init); always
	// audible, its events unheard
	animatorInit(&c->overlay, set);
	c->overlay.audible = NULL;
	c->overlay.onEvent = NULL;
	// (stopped as the Reset that always comes before the game's first tick or render leaves it: the port's players,
	// projectiles and hazards don't go through charReset)
	animatorStop(&c->overlay);
	c->box = cls->collisionBox;
	c->state = c->previousState = c->nextState = STATE_NONE;
	c->obj.initialized = true;
	c->maxHP = cls->maxHP;
	c->hp = 1; // (Character's constructor: MinHP 0, MaxHP 1, so HP 1 until its first reset; a pooled one's not dead then)
	c->canBePushedBack = true;
	c->canPushbackBeMirrored = true;
	charSetupPushback(c); // (Character.Init's SetupPushback: survival's bouncing enemies modifier too)
	c->cameraCollisionsEnabledBeforeHit = -1;
	c->displacementEnabled = true;
	c->collideWithBoundaryX = c->collideWithBoundaryY = true;
	c->collideWithCameraTop = true;
	c->canAutoScrollOverride = -1;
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

// (Player.StartTintedFlashEffect / SetTintedFlashEffectInterruptible: a mutated player's mutation flashes the same,
// drawing only)
static TintedFlash* mutationFlashOf(Character* c)
{
	return c->obj.kind == OBJ_PLAYER && playerIsMutationApplied((Player*)c) ? &((Player*)c)->mutation.flash : NULL;
}

void charStartTintedFlash(Character* c, const FlashAnim* anim, uint8_t loop)
{
	flashStart(&c->flash, anim, loop);
	TintedFlash* mf = mutationFlashOf(c);
	if (mf)
		flashStart(mf, anim, loop);
}

void charStartTintedFlashUninterruptible(Character* c, const FlashAnim* anim, uint8_t loop)
{
	charStartTintedFlash(c, anim, loop);
	c->flash.interruptible = false;
	TintedFlash* mf = mutationFlashOf(c);
	if (mf)
		mf->interruptible = false;
}

void charForceStartTintedFlash(Character* c, const FlashAnim* anim, uint8_t loop)
{
	c->flash.interruptible = true;
	TintedFlash* mf = mutationFlashOf(c);
	if (mf)
		mf->interruptible = true;
	charStartTintedFlashUninterruptible(c, anim, loop);
}

void charReset(Character* c, Scene* s)
{
	// GameObject2d.Reset: active as it starts, back where it started; AnimatedGameObject/Actor2d.Reset: facing
	// as it starts, with its body reset.
	c->obj.active = c->obj.startActive;
	sceneInvalidate(s, &c->obj);
	c->obj.pos = c->cvt->adjustPosition ? c->cvt->adjustPosition(c, c->obj.initialPos) : c->obj.initialPos; // (its setter)
	if (c->cvt->onSetFlipped && c->obj.flipped != !c->faceRightOnStart)
		c->cvt->onSetFlipped(c, !c->faceRightOnStart);
	c->obj.flipped = !c->faceRightOnStart;
	c->hitCount = 0;
	c->scale = 1; // (AnimatedObject2d.Reset)
	c->shadowVisible = true; // Character.Reset: _shadow.Visible = HasShadow (true for every ported class)
	c->shadowAnimTime = 0;   // (_shadow.Reset: its blob or reticle animator from its start)
	// RigidBody.Reset
	c->speed = c->accel = c->maxSpeed = (Vec3){ 0, 0, 0 };
	c->hasOverrideDecel = false;
	c->displacementEnabled = true;
	c->bodyEnabled = c->obj.startActive;
	c->collideWithBoundaryX = c->collideWithBoundaryY = true;
	c->ignoreWalls = false;
	c->collideWithNoTiles = false;
	c->collideWithCameraTop = c->collideWithCameraBottom = true;
	c->col = (CollisionResult){ 0 };
	c->colIsStill = false;
	c->previousPos = c->obj.pos;
	c->affectedByPassiveSpeed = true;
	// Actor2d
	c->timeOffGround = 0;
	c->localTimer = 0;
	// AnimatedGameObject: the animator restarts its current animation (a pooled object respawns with the one it had).
	animatorReset(&c->anim);
	c->animRotation = 0; // (AnimatedObject2d.Reset)
	c->textureFade = 0; // (its AnimColor)
	memset(c->animShade, 0, sizeof(c->animShade));
	c->anim.onEvent = onAnimationEvent;
	c->anim.eventCtx = c;
	// (Character.Reset: the overlay animator restarted on its animation, then stopped; the equipment's the same)
	animatorReset(&c->overlay);
	animatorStop(&c->overlay);
	if (c->hasEquip) {
		animatorReset(&c->equip);
		animatorStop(&c->equip);
	}
	c->equipmentVulnerable = true;
	charVehicleReset(c);
	flashStop(&c->flash);
	c->invisibleFromBlinking = false;
	c->visible = true;
	// Character.Reset
	c->currentAttack = NULL;
	c->currentAttackDamage.valid = false;
	c->currentBodyAttack = NULL;
	c->currentBodyAttackDamage.valid = false;
	c->currentPokeTriggerDamage.valid = false;
	c->currentPokeAttackDamage.valid = false;
	c->hp = c->maxHP; // DamageTaker.Reset
	hpChanged(c);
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
	c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
	c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
}

void charPreTick(Character* c, Scene* s)
{
	(void)s;
	if (!c->canChangeBetweenTicks)
		c->stateChanged = false;
}

void charTick(Character* c, Scene* s, float dt)
{
	c->previouslyOnGround = charOnGround(c);
	c->shadowAnimTime += dt; // (ShadowRenderer.Tick: its blob or reticle animator)
	animatorTick(&c->overlay, dt); // (Character.Tick: the overlay animator, then the equipment's)
	if (c->hasEquip)
		animatorTick(&c->equip, dt);
	charUpdateVehicle(c, s, dt);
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
float charUpdateSpeed(float dt, float speed, float accel, float decel, float maxSpeed)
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

float charTimeToReachPosition(float pos, float accel, float speed, float maxSpeed, float end)
{
	const float dt = 1.0f / 60.0f;
	float t = 0;
	bool up = pos < end;
	for (;;) {
		t += dt;
		speed = charUpdateSpeed(dt, speed, accel, accel, maxSpeed);
		pos += speed * dt;
		if (up ? (pos >= end || maxSpeed < 0) : (pos <= end || maxSpeed > 0))
			break;
	}
	return t;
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

// RigidBody.DoCameraCollision on its own (outside the collision tick): held inside the camera's bounds now, its
// CameraCollision set; the owner follows only when it was moved (as the tubular spin's thrown player has it)
void charDoCameraCollision(Character* c, Scene* s)
{
	c->col.camera = (Vec3){ 0, 0, 0 };
	c->colIsStill = false; // (its col no longer the last collision's)
	CameraBounds bounds;
	if (!(c->collisionMask & COL_CAMERA) || !cameraBounds(c, s, &bounds))
		return;
	Vec3 pos = physicsCameraCollision(c->box, c->obj.pos, c->floorHeight, c->obj.pos.z, &bounds, &c->col);
	if (c->col.camera.x != 0 || c->col.camera.y != 0 || c->col.camera.z != 0)
		c->obj.pos = pos;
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

// One of the static PLAYFIELD bodies a body collides with (a bumper, or a breakable that's part of the playfield),
// and its box and repulsion; false for anything else
static bool staticBody(const Character* c, SceneObject* o, BodyBox* box, bool* repulseX, bool* repulseY)
{
	if (o->kind == OBJ_BUMPER) {
		const Bumper* b = (const Bumper*)o;
		if (!b->bodyEnabled || !o->active || !(c->collisionMask & COL_PLAYFIELD)) // (a PLAYFIELD body: in its mask?)
			return false;
		*box = b->box;
		*repulseX = !b->disableRepulseOnX;
		*repulseY = !b->disableRepulseOnY;
		return true;
	}
	if (o->kind == OBJ_BREAKABLE && o != &c->obj) {
		const Breakable* b = (const Breakable*)o;
		if (!b->c.bodyEnabled || !o->active || !(b->c.collisionType & COL_PLAYFIELD & c->collisionMask))
			return false;
		*box = b->c.box;
		*repulseX = !b->data->b.disableRepulseOnX;
		*repulseY = !b->data->b.disableRepulseOnY;
		return true;
	}
	return false;
}

// staticBody from the collision pass's kept state of it (sceneStaticBodyStates)
static bool keptStaticBody(const Character* c, const StaticBodyState* st, BodyBox* box, bool* repulseX, bool* repulseY)
{
	if (st->kind == OBJ_BUMPER) {
		if (!st->enabled || !st->active || !(c->collisionMask & COL_PLAYFIELD))
			return false;
	} else if (st->kind == OBJ_BREAKABLE && st->o != &c->obj) {
		if (!st->enabled || !st->active || !(st->type & COL_PLAYFIELD & c->collisionMask))
			return false;
	} else {
		return false;
	}
	*box = st->box;
	*repulseX = st->repulseX;
	*repulseY = st->repulseY;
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
	// (The scene holds hundreds of objects, a few dozen of them static bodies: the Y pass goes through the collision
	// pass's kept state of them (sceneStaticBodyStates), or its list of them (the same objects in the same order), or
	// the whole scene; the X pass through those the Y pass found, as nothing in it changes which they are. More than
	// fit here: the X pass goes through the same as the Y pass.)
	int stateCount = 0;
	const StaticBodyState* states = sceneStaticBodyStates(s, &stateCount);
	SceneObject* const* all = s->staticBodies ? s->staticBodies : s->objects;
	int allCount = states ? stateCount : s->staticBodies ? s->staticBodyCount : s->objectCount;
	uint16_t found[128];
	int foundCount = 0;
	bool overflow = false;
	for (int j = 0; j < 2; j++) {
		bool vertical = j == 0;
		if (vertical)
			newPos.y += offset.y;
		else
			newPos.x += offset.x;
		bool scan = vertical || overflow;
		int count = scan ? allCount : foundCount;
		for (int i = 0; i < count; i++) {
			int k = scan ? i : found[i];
			SceneObject* o;
			Vec3 opos;
			BodyBox obox;
			bool repulseX, repulseY;
			if (states) {
				if (!keptStaticBody(c, &states[k], &obox, &repulseX, &repulseY))
					continue;
				o = (SceneObject*)states[k].o;
				opos = states[k].pos;
			} else {
				o = all[k];
				if (!staticBody(c, o, &obox, &repulseX, &repulseY))
					continue;
				opos = o->pos;
			}
			if (vertical) {
				if (foundCount < (int)(sizeof(found) / sizeof(found[0])))
					found[foundCount++] = (uint16_t)k;
				else
					overflow = true;
			}
			int nx = ((c->box.w + obox.w) >> 8) + 1, ny = ((c->box.h + obox.h) >> 8) + 1;
			int bx = (int)opos.x >> 8, by = (int)opos.y >> 8;
			if (abs(qx - bx) > nx || abs(qy - by) > ny)
				continue;
			float dx, dy;
			if (!depth2D(position, c->box, opos, obox, &dx, &dy))
				continue;
			if (c->cvt->onCollision && !c->cvt->onCollision(c, o))
				continue;
			if (vertical && fabsf(dx) < fabsf(dy) && fabsf(dy) > fabsf(offset.y))
				continue;
			// SolveCollision (a static PLAYFIELD body: no previous displacement to follow; only for a body whose
			// CollideWithTiles has its playfield type: not one colliding with no tiles)
			float ex, ey;
			bool solved = false;
			if (!c->collideWithNoTiles && depth2D(newPos, c->box, opos, obox, &ex, &ey)) {
				if (vertical && fabsf(ex) >= 0 && repulseY) {
					newPos.y += ey;
					if (fabsf(ey) > fabsf(c->col.correction.y) || ey < 0)
						c->col.correction.y = ey;
					solved = true;
				} else if (!vertical && fabsf(ey) >= 0 && repulseX) {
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

Vec3 charBodyStaticCollisions(Scene* s, BodyBox box, uint16_t collisionMask, Vec3 previous, Vec3 current, CollisionResult* col)
{
	// (bodyCollisions with a stand-in body: the box and mask given, no OnCollision of its own, its corrections out)
	static const CharacterVT noVT = { 0 };
	static Character body;
	memset(&body, 0, sizeof(body));
	body.cvt = &noVT;
	body.box = box;
	body.collisionMask = collisionMask;
	body.col = *col;
	Vec3 r = bodyCollisions(&body, s, previous, current);
	*col = body.col;
	return r;
}

void charCollide(Character* c, Scene* s, float dt)
{
	if (!c->bodyEnabled) {
		if (c->hasPendingBodyPos) // (only then written: most disabled bodies' lines stay clean)
			c->hasPendingBodyPos = false;
		return;
	}
	c->hasPendingBodyPos = false;
	c->previousPos = c->obj.pos;
	c->pushedAgainst = NULL;
	Vec3 moved = c->obj.pos;
	bool displaced = false;
	if (c->displacementEnabled) {
		Vec3 decel = c->hasOverrideDecel ? c->overrideDecel : c->accel;
		c->speed.x = charUpdateSpeed(dt, c->speed.x, c->accel.x, decel.x, c->maxSpeed.x);
		c->speed.y = charUpdateSpeed(dt, c->speed.y, c->accel.y, decel.y, c->maxSpeed.y);
		c->speed.z = charUpdateSpeed(dt, c->speed.z, c->accel.z, decel.z, c->maxSpeed.z);
		if (c->speed.x != 0 || c->speed.y != 0 || c->speed.z != 0) {
			moved.x += c->speed.x * dt;
			moved.y += c->speed.y * dt;
			moved.z += c->speed.z * dt;
			displaced = true;
		}
	}
	// RigidBody.Tick: a passive push (a special's vacuum) moves it on top, once.
	if (c->affectedByPassiveSpeed && (c->passiveSpeed.x != 0 || c->passiveSpeed.y != 0 || c->passiveSpeed.z != 0)) {
		moved.x += c->passiveSpeed.x * dt;
		moved.y += c->passiveSpeed.y * dt;
		moved.z += c->passiveSpeed.z * dt;
		c->passiveSpeed = (Vec3){ 0, 0, 0 };
		displaced = true;
	}
	CameraBounds bounds;
	bool withCamera = (c->collisionMask & COL_CAMERA) && cameraBounds(c, s, &bounds);
	if (c->collisionMask & COL_PLAYFIELD) {
		// CollisionManager.Tick for this body: camera, playfield, other bodies, playfield again.
		CollisionResult* res = &c->col;
		Vec3 start = c->obj.pos;
		bool bx = c->collideWithBoundaryX && !c->collideWithNoTiles, by = c->collideWithBoundaryY && !c->collideWithNoTiles;
		// (Standing still where it stood the last time, with nothing changed: the same outcome as then.)
		StillCollision* still = c->still && !displaced && !withCamera && s->staticBodies &&
		                        !(c->cvt && (c->cvt->adjustPosition || c->cvt->onCollision)) ? c->still : NULL;
		if (still && still->valid && still->scene == s && still->staticEpoch == s->staticEpoch &&
		    still->start.x == start.x && still->start.y == start.y && still->start.z == start.z &&
		    still->box.x == c->box.x && still->box.y == c->box.y && still->box.w == c->box.w && still->box.h == c->box.h &&
		    still->mask == c->collisionMask && still->ignoreWalls == c->ignoreWalls && still->boundaryX == bx &&
		    still->boundaryY == by) {
			if (!c->colIsStill) { // (already its col: as the last collision left both)
				*res = still->col;
				c->colIsStill = true;
			}
			c->pushedAgainst = still->pushedAgainst;
			if (res->hasPassiveSpeed)
				c->passiveSpeed = res->passiveSpeed;
			c->floorHeight = still->floorHeight;
			c->obj.pos = still->pos;
			return;
		}
		*res = (CollisionResult){ 0 };
		c->colIsStill = false;
		Vec3 pos = withCamera ? physicsCameraCollision(c->box, moved, c->floorHeight, c->obj.pos.z, &bounds, res) : moved;
		// (Each step sets the owner's Position: its setter has its say.)
		physicsSetIgnoreWalls(c->ignoreWalls);
		physicsSetBodySpeed(c->speed);
		pos = charAdjustPosition(c, physicsCollideEx(s->map, c->box, start, pos, bx, by, res));
		Vec3 intermediate = pos;
#ifdef SURVIVAL_DEBUG
		Vec3 rawBodies = bodyCollisions(c, s, c->previousPos, pos);
		pos = charAdjustPosition(c, rawBodies);
		Vec3 afterBodies = pos;
		extern int gSurvivalDebugFrame;
		if (getenv("SCNCOLDBG") && c->obj.name && strstr(c->obj.name, getenv("SCNCOLDBG")) && getenv("SCNCOLF") &&
		    gSurvivalDebugFrame == atoi(getenv("SCNCOLF")))
			printf("     raw bodies (%.4f %.4f) mask %x type %x prev (%.4f %.4f)\n", rawBodies.x, rawBodies.y, c->collisionMask,
			       c->collisionType, c->previousPos.x, c->previousPos.y);
#else
		pos = charAdjustPosition(c, bodyCollisions(c, s, c->previousPos, pos));
#endif
		// (Not moved by the bodies, and no position setter of its own: the playfield again would be a move of
		// nothing from where the first one left it, the same pit and the same boundaries. Most bodies stand still.)
		if (pos.x != intermediate.x || pos.y != intermediate.y || pos.z != intermediate.z ||
		    (c->cvt && c->cvt->adjustPosition)) {
			physicsSetBodySpeed(c->speed);
			pos = charAdjustPosition(c, physicsCollideEx(s->map, c->box, intermediate, pos, bx, by, res));
		}
		physicsSetBodySpeed((Vec3){ 0, 0, 0 });
		physicsSetIgnoreWalls(false);
#ifdef SURVIVAL_DEBUG
		{
			extern int gSurvivalDebugFrame;
			const char* want = getenv("SCNCOLDBG");
			if (want && c->obj.name && strstr(c->obj.name, want) && getenv("SCNCOLF") && gSurvivalDebugFrame == atoi(getenv("SCNCOLF")))
				printf("  col %s start (%.4f %.4f) moved (%.4f %.4f) cam %d [%d %d %d %d m %d %d] inter (%.4f %.4f) final (%.4f %.4f) "
				       "camcol (%.2f %.2f) corr (%.2f %.2f) bx %d by %d\n",
				       c->obj.name, start.x, start.y, moved.x, moved.y, withCamera, bounds.x, bounds.y, bounds.w, bounds.h,
				       bounds.marginX, bounds.marginY, intermediate.x, intermediate.y, pos.x, pos.y, res->camera.x, res->camera.y,
				       res->correction.x, res->correction.y, bx, by),
				printf("     bodies (%.4f %.4f) noTiles %d bX %d bY %d ignoreWalls %d adjust %d disp %d freeze %.4f spd (%.1f %.1f %.1f) state %d\n",
				       afterBodies.x, afterBodies.y, c->collideWithNoTiles, c->collideWithBoundaryX, c->collideWithBoundaryY,
				       c->ignoreWalls, c->cvt && c->cvt->adjustPosition, c->displacementEnabled, c->freezeTimer, c->speed.x,
				       c->speed.y, c->speed.z, c->state);
		}
#endif
		if (res->hasPassiveSpeed) // (RigidBody.PlayfieldPassiveSpeed: next frame's push)
			c->passiveSpeed = res->passiveSpeed;
		c->floorHeight = physicsBodyFloorHeight(s->map, c->box, pos);
		c->obj.pos = pos;
		if (still) {
			*still = (StillCollision){
				.valid = true, .scene = s, .staticEpoch = s->staticEpoch, .start = start, .box = c->box,
				.mask = c->collisionMask, .ignoreWalls = c->ignoreWalls, .boundaryX = bx, .boundaryY = by,
				.pos = pos, .floorHeight = c->floorHeight, .col = *res, .pushedAgainst = c->pushedAgainst,
			};
			c->colIsStill = true;
		} else if (c->still)
			c->still->valid = false;
	} else {
		c->col = (CollisionResult){ 0 };
		c->colIsStill = false;
		if (withCamera)
			moved = physicsCameraCollision(c->box, moved, c->floorHeight, c->obj.pos.z, &bounds, &c->col);
		if (c->collisionMask != 0 && c->inBodyTest) {
			// (no playfield collision, but it takes part in the body collisions: those set its position)
			c->obj.pos = charAdjustPosition(c, bodyCollisions(c, s, c->previousPos, moved));
			moved = c->obj.pos;
		} else {
			// (no collisions at all: the object follows its body only in PostTick)
			c->hasPendingBodyPos = true;
			c->pendingBodyPos = moved;
			c->stalePos = c->obj.pos;
		}
		// (RigidBody.PostTick: the floor under the body found every frame, its playfield collision or not; a flier's
		// camera collision reads it)
		c->floorHeight = physicsBodyFloorHeight(s->map, c->box, moved);
	}
}

void charSyncBodyPosition(Character* c)
{
	// (Actor2d.PostTick: Position = BodyComponent.Position, its setter included, for any enabled body.)
	if (!c->hasPendingBodyPos) {
		if (c->bodyEnabled)
			c->obj.pos = charAdjustPosition(c, c->obj.pos);
		return;
	}
	c->hasPendingBodyPos = false;
	// (A Position set since moved the body too; a disabled body leaves the object where it is.)
	Vec3 a = c->obj.pos, b = c->stalePos;
	if (c->bodyEnabled)
		c->obj.pos = charAdjustPosition(c, a.x == b.x && a.y == b.y && a.z == b.z ? c->pendingBodyPos : a);
}

// Character.DetectStep: the highest ground along the edge the body ran into.
static bool detectStep(const Character* c, const CollisionMap* m, float* stepHeight)
{
	*stepHeight = c->obj.pos.z;
	Vec3 col = c->col.correction;
	// (PlayfieldCollisionType: pushed by a tile or the map's edge; a static body's push alone doesn't count)
	if (!(c->speed.z <= 0 && c->col.type != 0 && (col.x != 0 || col.y != 0)))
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
	c->canChangeBetweenTicks = false; // (FSM.PostTick)
	charSyncBodyPosition(c);
	if (c->col.correction.z < 0 && c->speed.z < 0)
		c->speed.z = 0;
	float stepHeight;
	if (c->canStepHop && detectStep(c, s->map, &stepHeight) && c->obj.pos.z + gSettings.maxHopStepSize >= stepHeight)
		c->obj.pos.z = stepHeight;
	charVehiclePostTick(c, s);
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

// Character.GetVisibilityZone: its current frame's rectangle (at the animator's position), with the shown weapon's
// and board's
Rect charVisibilityZone(const Character* c)
{
	Rect fixed;
	if (c->cvt->fixedVisibilityZone && c->cvt->fixedVisibilityZone(c, &fixed))
		return fixed;
	const TanmAnim* an = &c->anim.set->anims[c->anim.anim];
	float ax = c->obj.pos.x + c->animOffset.x, ay = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z);
	int x, y, w, h;
	if (c->anim.frame < (int)an->frameCount) {
		const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
		Rect fr = scaleBox(c, (Rect){ f->rectX, f->rectY, f->rectW, f->rectH });
		x = fr.x, y = fr.y, w = fr.w, h = fr.h;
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
	Rect board; // (and the shown board's)
	if (charVehicleFrameRect(c, &board)) {
		Rect r = rectUnion((Rect){ x, y, w, h }, board);
		x = r.x, y = r.y, w = r.w, h = r.h;
	}
	if (c->cvt->visibilityZone)
		return c->cvt->visibilityZone(c, (Rect){ x, y, w, h });
	return (Rect){ x, y, w, h };
}

// GameObject2d.UpdateScreenVisibility with its visibility zone.
void charUpdateVisibility(Character* c, Scene* s)
{
	Rect vz = charVisibilityZone(c);
	int x = vz.x, y = vz.y, w = vz.w, h = vz.h;
	const StageCamera* cam = s->camera;
	int cx = (int)cam->x, cy = (int)cam->y;
	c->obj.visibleOnScreen = !cam->forceReset && x < cx + CAMERA_FRAME_W && cx < x + w && y < cy + CAMERA_FRAME_H &&
	                         cy < y + h;
	c->obj.animAudible = c->obj.visibleOnScreen; // (RecomputeVisibleAudibleOnScreen: its animator told)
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
	strcpy(d->preDeathFXPath, s->preDeathFXPath);
	d->preDeathFXInheritFlip = s->preDeathFXInheritFlip;
	strcpy(d->deathFXPath, s->deathFXPath);
	d->ignoreAutoScrollWithoutVehicle = s->ignoreAutoScrollWithoutVehicle;
	d->vehicleStartingType = (uint8_t)s->vehicleStartingType;
	strcpy(d->vehicleRunStartAnim, s->vehicleRunStartAnim);
	strcpy(d->vehicleRunAnim, s->vehicleRunAnim);
	strcpy(d->vehicleRunToIdleAnim, s->vehicleRunToIdleAnim);
	d->deathFXInheritFlip = s->deathFXInheritFlip;
	strcpy(d->hurtSound, s->hurtSound);
	strcpy(d->knockdownSound, s->knockdownSound);
	strcpy(d->bounceSound, s->bounceSound);
	strcpy(d->deathSound, s->deathSound);
	strcpy(d->blockSound, s->blockSound);
	d->height = s->height;
}
