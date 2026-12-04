#include "vehicle.h"

#include <math.h>
#include <string.h>

#include "character.h"
#include "fx.h"
#include "particles.h"
#include "scene.h"
#include "settings.h"

// Character.VEHICILE_ANIM_INFOS: each board's animations and effects
typedef struct {
	const char* idleAnim, *brakeAnim, *jumpAnim;
	const char* (*vfxPath)(void);
	const char* brakeStart, *brakeLoop, *brakeEnd;
	const char* hardBrakeStart, *hardBrakeLoop, *hardBrakeEnd;
	const char* sprintFrontStart, *sprintFrontLoop, *sprintFrontEnd;
	const char* sprintBackStart, *sprintBackLoop, *sprintBackEnd;
	bool        renderFrontVFXFlat, allowFlip;
} VehicleInfo;

static const char* footboardFX(void) { return gSettings.footboardFXPath; }
static const char* cheapskateFX(void) { return gSettings.cheapskateFXPath; }
static const char* footboardFlyingFX(void) { return gSettings.footboardFlyingFXPath; }
static const char* cheapskateFlyingFX(void) { return gSettings.cheapskateFlyingFXPath; }

static const VehicleInfo kInfos[] = {
	[VEHICLE_CHEAPSKATE_FOOT] = { "Idle", "Idle", "", footboardFX, "", "", "", "", "CheapskateHardbrakefxLoop",
	                              "CheapskateHardbrakefxEnd", "", "CheapskateSprintfxLoop", "CheapskateSprintfxEnd", "",
	                              "CheapskateSprintfx2Loop", "CheapskateSprintfx2End", false, false },
	[VEHICLE_CHEAPSKATE_PLAYER] = { "Idle", "Idle", "Jump", cheapskateFX, "BrakefxStart", "BrakefxLoop", "BrakefxEnd",
	                                "HardbrakefxStart", "HardbrakefxLoop", "HardbrakefxEnd", "SprintfxStart", "SprintfxLoop",
	                                "SprintfxEnd", "Sprintfx2Start", "Sprintfx2Loop", "Sprintfx2End", false, false },
	[VEHICLE_HOVER_CHEAPSKATE_FOOT] = { "Idle", "Idle", "", footboardFlyingFX, "", "", "", "CheapskateHardbrakefxStart",
	                                    "CheapskateHardbrakefxLoop", "CheapskateHardbrakefxEnd", "CheapskateSprintfxStart",
	                                    "CheapskateSprintfxLoop", "CheapskateSprintfxEnd", NULL, NULL, NULL, true, false },
	[VEHICLE_HOVER_CHEAPSKATE_PLAYER] = { "CheapskateIdle", "CheapskateIdle", "CheapskateJump", cheapskateFlyingFX, "", "",
	                                      "", "CheapskateHardbrakefxStart", "CheapskateHardbrakefxLoop",
	                                      "CheapskateHardbrakefxEnd", "CheapskateSprintfxStart", "CheapskateSprintfxLoop",
	                                      "CheapskateSprintfxEnd", NULL, NULL, NULL, true, false },
};

static const AnimSet* gSets[5];

void vehicleSetAnimSet(int type, const AnimSet* set)
{
	if (type > VEHICLE_NONE && type <= VEHICLE_HOVER_CHEAPSKATE_PLAYER)
		gSets[type] = set;
}

static const VehicleInfo* info(const Character* c)
{
	return c->vehicleType > VEHICLE_NONE && c->vehicleType <= VEHICLE_HOVER_CHEAPSKATE_PLAYER ? &kInfos[c->vehicleType] : NULL;
}

bool charHasFlyingVehicle(const Character* c)
{
	return c->vehicleType == VEHICLE_HOVER_CHEAPSKATE_PLAYER || c->vehicleType == VEHICLE_HOVER_CHEAPSKATE_FOOT;
}
static bool hasFlyingVehicle(const Character* c) { return charHasFlyingVehicle(c); }

static bool empty(const char* s) { return !s || !s[0]; }

bool charIsVehicleDestroyed(const Character* c)
{
	if (c->vehicleType == VEHICLE_NONE)
		return false;
	// Player's: down and not waiting for a revive (KO_BNO, 63: its CanBeRevived)
	if (c->obj.kind == OBJ_PLAYER)
		return c->cvt->isInStateKO(c) && c->state != 63;
	return charIsDead(c);
}

void charPlayVehicleAnimation(Character* c, uint8_t state, bool keepFrame, float speed)
{
	CharVehicle* v = &c->vehicle;
	v->animState = state;
	if (!v->hasAnim)
		return;
	const VehicleInfo* vi = info(c);
	if (!vi) {
		animatorStop(&v->anim);
		return;
	}
	const char* name = state == VEHICLE_ANIM_IDLE ? vi->idleAnim : state == VEHICLE_ANIM_BRAKE ? vi->brakeAnim : vi->jumpAnim;
	int a = empty(name) ? -1 : animFind(v->anim.set, name);
	if (a < 0)
		return;
	int frame = v->anim.frame;
	float delay = v->anim.delay;
	animatorSetAnim(&v->anim, a);
	if (keepFrame) {
		animatorSetFrame(&v->anim, frame);
		v->anim.delay = delay;
	} else {
		animatorReplay(&v->anim);
	}
	v->anim.playSpeed = speed;
}

// The board animator's messages: to the character, once for each handler the board animator has collected
static void vehicleOnEvent(void* ctx, const Animator* a, const char* event)
{
	Character* c = ctx;
	for (int i = 0; i < c->vehicle.handlers; i++)
		if (c->anim.onEvent)
			c->anim.onEvent(c->anim.eventCtx, a, event); // (AnimationMessageReceived)
}

void charSetVehicleType(Character* c, uint8_t type)
{
	CharVehicle* v = &c->vehicle;
	if (c->vehicleType == type)
		return;
	c->vehicleType = type;
	const VehicleInfo* vi = info(c);
	if (!vi || !gSets[type])
		return;
	if (!v->hasAnim) { // (a new AnimatedObject2d: unflipped, at the origin, no handlers)
		v->animFlipped = false;
		v->animPos[0] = v->animPos[1] = 0;
		animatorInit(&v->anim, gSets[type]);
		v->anim.onEvent = vehicleOnEvent;
		v->anim.eventCtx = c;
	} else {
		// (the animator it has, given the set: its first frame's messages go to the handlers it already has)
		animatorSetData(&v->anim, gSets[type]);
	}
	v->anim.visible = true; // (Init)
	v->anim.audible = NULL; // (never told its audibility: always audible)
	v->handlers++;
	v->hasAnim = true;
	v->previousFacing = c->obj.flipped;
	void (*onEvent)(void*, const Animator*, const char*) = v->anim.onEvent;
	v->anim.onEvent = NULL; // (EnableAnimationMessages off while it starts)
	charPlayVehicleAnimation(c, v->animState, false, 1);
	v->anim.onEvent = onEvent;
	// (A hover board drops the shadow: game.c draws none for its rider.)
}

void charVehicleReset(Character* c)
{
	CharVehicle* v = &c->vehicle;
	charSetVehicleType(c, c->cls->vehicleStartingType);
	v->canSpawnFX = true;
	v->offset[0] = v->offset[1] = 0;
	v->animState = VEHICLE_ANIM_IDLE;
	v->brakeTime = 0;
	v->previousFacing = c->obj.flipped;
	v->deathTimer = 0;
	if (v->hasAnim) {
		void (*onEvent)(void*, const Animator*, const char*) = v->anim.onEvent;
		v->anim.onEvent = NULL;
		charPlayVehicleAnimation(c, v->animState, false, 1);
		v->anim.onEvent = onEvent;
	}
	v->idleParticleActive = false;
	v->idleParticle = NULL;
	v->sparkParticleActive = v->sparkParticleStopping = false;
	v->sparkParticleTimer = 0;
	v->sparkParticle = NULL;
	v->customAnim = false;
}

// The board's anchor by name, on its current frame, else on its first animation's first frame (local, facing as the
// board does: its render flips it with the character only if its info allows)
static Vec3 boardAnchor(const Character* c, const char* name)
{
	const CharVehicle* v = &c->vehicle;
	bool flipped = v->animFlipped;
	const AnimSet* set = v->anim.set;
	const TanmFrame* frames[2] = { &set->frames[animatorFrame(&v->anim)], &set->frames[set->anims[0].firstFrame] };
	for (int k = 0; k < 2; k++) {
		const TanmFrame* f = frames[k];
		for (uint32_t i = 0; i < f->anchorCount; i++) {
			const TanmAnchor* an = &set->anchors[f->anchorFirst + i];
			if (strcmp(animString(set, an->name), name) == 0) // (To3D, then facing as the board does)
				return (Vec3){ flipped ? -(float)an->x : (float)an->x, 0, -(float)an->y };
		}
	}
	return (Vec3){ 0, 0, 0 };
}

void charVehicleOnDeactivated(Character* c)
{
	CharVehicle* v = &c->vehicle;
	if (v->idleParticle) {
		v->idleParticleActive = false;
		particleFXStopEmitters(v->idleParticle);
		v->idleParticle = NULL;
	}
	if (v->sparkParticle) {
		v->sparkParticleActive = false;
		v->sparkParticleTimer = 0;
		particleFXStopEmitters(v->sparkParticle);
		v->sparkParticle = NULL;
	}
}

bool charVehicleRefreshForRender(Character* c, float shadowX, float shadowY)
{
	CharVehicle* v = &c->vehicle;
	if (!v->hasAnim || !v->anim.visible || !c->visible) // (IsVehicleVisibleAndRendered: the character's animator shown)
		return false;
	if (charIsVehicleDestroyed(c)) {
		double t = (double)v->deathTimer, i = (double)gSettings.deathBlinkVehicleInterval;
		if (!(v->deathTimer <= gSettings.deathBlinkVehicleDuration && fmod(t, i * 2.0) < i))
			return false;
	}
	if (!v->customAnim) {
		const VehicleInfo* vi = info(c);
		v->animFlipped = (!vi || vi->allowFlip) && c->obj.flipped;
	}
	v->animPos[0] = shadowX + v->offset[0];
	v->animPos[1] = shadowY + v->offset[1];
	return true;
}

bool charVehicleFrameRect(const Character* c, Rect* out)
{
	const CharVehicle* v = &c->vehicle;
	if (!v->hasAnim || !v->anim.visible)
		return false;
	const TanmFrame* f = &v->anim.set->frames[animatorFrame(&v->anim)];
	Rect r = { f->rectX, f->rectY, f->rectW, f->rectH };
	if (r.w > 0) { // (TransformBox)
		if (v->animFlipped)
			r.x = -r.w - r.x;
		r.x += (int)v->animPos[0];
		r.y += (int)v->animPos[1];
	}
	*out = r;
	return true;
}

// GetSpawnFXPosition for the board: its position on the ground
static Vec3 vehiclePosition(const Character* c)
{
	return (Vec3){ c->obj.pos.x + c->vehicle.offset[0], c->obj.pos.y + c->vehicle.offset[1], c->floorHeight };
}

// A board particle effect (its dust, its sparks) linked to the board at the named anchor
static ParticleFX* spawnBoardParticles(Character* c, Scene* s, const char* path, const char* anchor)
{
	Vec3 at = boardAnchor(c, anchor);
	at.y += 0.1f;
	Vec3 base = vehiclePosition(c);
	SceneObject* o = sceneSpawnByPath(s, path, (Vec3){ base.x + at.x, base.y + at.y, base.z + at.z });
	if (!o || o->kind != OBJ_PARTICLEFX)
		return NULL;
	ParticleFX* p = (ParticleFX*)o;
	p->linkType = 1; // (GetSpawnFXLinkType for the board)
	p->linkAttachmentOffset = at;
	particleFXSetLink(p, &c->obj);
	particleFXSetFlipped(p, false);
	return p;
}

void charUpdateVehicle(Character* c, Scene* s, float dt)
{
	CharVehicle* v = &c->vehicle;
	if (!v->hasAnim || !v->anim.visible)
		return;
	animatorTick(&v->anim, dt);
	if (charIsOnGround(c) && c->obj.visibleOnScreen) {
		if (!v->idleParticleActive) {
			if (!v->idleParticle || !v->idleParticle->obj.active)
				v->idleParticle = spawnBoardParticles(c, s, "FX\\CheapskateParticlesEnemy", "DustParticle");
			if (v->idleParticle)
				particleFXStartEmitters(v->idleParticle);
			v->idleParticleActive = true;
		}
	} else if (v->idleParticleActive) {
		if (v->idleParticle)
			particleFXStopEmitters(v->idleParticle);
		v->idleParticleActive = false;
	}
	if (v->sparkParticleActive) {
		v->sparkParticleTimer += dt;
		if (v->sparkParticleStopping && v->sparkParticleTimer >= 0.5f) {
			if (v->sparkParticle)
				particleFXStopEmitters(v->sparkParticle);
			v->sparkParticleActive = false;
			v->sparkParticleStopping = false;
		}
	}
	if (charIsDead(c)) {
		v->deathTimer += dt;
		if (v->animState != VEHICLE_ANIM_IDLE)
			charPlayVehicleAnimation(c, VEHICLE_ANIM_IDLE, false, 1);
		return;
	}
	v->deathTimer = 0;
	if (v->anim.finished && v->animState == VEHICLE_ANIM_JUMP && !v->customAnim)
		charPlayVehicleAnimation(c, VEHICLE_ANIM_IDLE, false, 1);
	int hv = c->obj.flipped ? -1 : 1;
	if (c->obj.flipped != v->previousFacing || (c->speed.x != 0 && ((c->speed.x > 0) - (c->speed.x < 0)) != hv))
		v->brakeTime = 0.3f;
	if (v->brakeTime > 0) {
		v->brakeTime -= dt;
		if (v->animState == VEHICLE_ANIM_IDLE && !v->customAnim)
			charPlayVehicleAnimation(c, VEHICLE_ANIM_BRAKE, false, 1);
	} else if (v->animState == VEHICLE_ANIM_BRAKE && !v->customAnim) {
		charPlayVehicleAnimation(c, VEHICLE_ANIM_IDLE, false, 1);
	}
	v->previousFacing = c->obj.flipped;
}

void charVehiclePostTick(Character* c, Scene* s)
{
	if (c->vehicleType == VEHICLE_NONE || charIsVehicleDestroyed(c))
		return;
	scenePlaySound(s, hasFlyingVehicle(c) ? "Object_FlyingSkate_Roll" : "Object_CheapSkate_Roll");
	// A hover board never goes below the ground level (the pits under it too): back up, landed
	if (hasFlyingVehicle(c) && c->obj.pos.z < 0) {
		c->obj.pos.z = 0;
		c->speed.z = 0;
		c->col.correction.z = -1; // (PlayfieldCollision.Z)
		c->colIsStill = false;
		c->timeOffGround = 0;
	}
}

void charDespawnVehicleSparkFX(Character* c)
{
	CharVehicle* v = &c->vehicle;
	v->sparkParticleStopping = true;
	if (v->sparkFront && v->sparkFront->obj.active)
		v->sparkFront->obj.active = false;
	if (v->sparkBack && v->sparkBack->obj.active)
		v->sparkBack->obj.active = false;
}

// SpawnVehicleSparkFX(animInfo, front, back, dieOnAnimationFinish): the board's spark effects (front, and a flat one
// behind), and the spark particles of the sprints and hard brakes
static void spawnSparks(Character* c, Scene* s, const VehicleInfo* vi, const char* front, const char* back, bool dieOnFinish)
{
	CharVehicle* v = &c->vehicle;
	if (!empty(front) || !empty(back))
		charDespawnVehicleSparkFX(c);
	if (!v->canSpawnFX)
		return;
	Vec3 base = vehiclePosition(c);
	if (!empty(front)) {
		FX* fx = fxSpawn(s, vi->vfxPath(), (Vec3){ base.x, base.y + 0.02f, base.z });
		if (fx) {
			fx->linkAttachmentOffset = (Vec3){ 0, 0.02f, 0 };
			fx->linkType = 1;
			fxSetLink(fx, &c->obj);
			fxPlay(fx, front);
			fx->dieOnAnimationFinish = dieOnFinish;
			fx->obj.flipped = false;
			// (AnimatorOrientation and Visible: drawing only)
		}
		v->sparkFront = fx;
	}
	if (!hasFlyingVehicle(c) && front &&
	    (strstr(front, "SprintfxStart") || strstr(front, "SprintfxLoop") || strstr(front, "HardbrakefxStart") ||
	     strstr(front, "HardbrakefxLoop"))) {
		if (!v->sparkParticleActive) {
			if (!v->sparkParticle || !v->sparkParticle->obj.active)
				v->sparkParticle = spawnBoardParticles(c, s, "FX\\CheapskateParticles", "SparkParticle");
			if (v->sparkParticle)
				particleFXStartEmitters(v->sparkParticle);
			v->sparkParticleActive = true;
		}
		v->sparkParticleStopping = false;
		v->sparkParticleTimer = 0;
	} else {
		v->sparkParticleStopping = true;
	}
	if (!empty(back)) {
		FX* fx = fxSpawn(s, vi->vfxPath(), (Vec3){ base.x, base.y - 0.02f, base.z });
		if (fx) {
			fx->linkAttachmentOffset = (Vec3){ 0, -0.02f, 0 };
			fx->linkType = 1;
			fxSetLink(fx, &c->obj);
			fxPlay(fx, back);
			fx->dieOnAnimationFinish = dieOnFinish;
			fx->obj.flipped = false;
			fx->flat = true; // (Flat, Visible false: its rider draws it with its shadow, under its board)
		}
		v->sparkBack = fx;
	}
}

void charSpawnVehicleSparkFX(Character* c, Scene* s, int type, int phase)
{
	const VehicleInfo* vi = info(c);
	if (!vi)
		return;
	const CharVehicle* v = &c->vehicle;
	const char* start, *loop, *end, *bStart = "", *bLoop = "", *bEnd = "";
	if (type == VEHICLE_SPARK_BRAKE) {
		start = vi->brakeStart, loop = vi->brakeLoop, end = vi->brakeEnd;
	} else if (type == VEHICLE_SPARK_HARD_BRAKE) {
		start = vi->hardBrakeStart, loop = vi->hardBrakeLoop, end = vi->hardBrakeEnd;
	} else {
		start = vi->sprintFrontStart, loop = vi->sprintFrontLoop, end = vi->sprintFrontEnd;
		bStart = vi->sprintBackStart, bLoop = vi->sprintBackLoop, bEnd = vi->sprintBackEnd;
	}
	switch (phase) {
	case VEHICLE_SPARK_START:
		spawnSparks(c, s, vi, start, bStart, false);
		break;
	case VEHICLE_SPARK_LOOP:
		// (once the start has played through: its loop, if it isn't already)
		if (!empty(start) && (!v->sparkFront || (v->sparkFront->anim.finished && strcmp(animatorName(&v->sparkFront->anim), start) == 0)))
			spawnSparks(c, s, vi, loop, bLoop, false);
		break;
	case VEHICLE_SPARK_END:
		spawnSparks(c, s, vi, end, bEnd, true);
		break;
	}
}

// ---- Walking and running ----

// Facing left (or turning from facing right): the board brakes
static bool braking(const Character* c) { return (!c->turningAround && c->obj.flipped) || (c->turningAround && !c->obj.flipped); }

void charStartWalking(Character* c, Scene* s)
{
	if (braking(c))
		charSpawnVehicleSparkFX(c, s, VEHICLE_SPARK_BRAKE, VEHICLE_SPARK_START);
}

void charUpdateWalking(Character* c, Scene* s)
{
	if (braking(c))
		charSpawnVehicleSparkFX(c, s, VEHICLE_SPARK_BRAKE, VEHICLE_SPARK_LOOP);
}

void charEndWalking(Character* c, Scene* s)
{
	if (braking(c))
		charSpawnVehicleSparkFX(c, s, VEHICLE_SPARK_BRAKE, VEHICLE_SPARK_END);
	else
		charDespawnVehicleSparkFX(c);
}

const char* charVehicleRunAnim(const Character* c, const char* runAnim, const char* idleAnim)
{
	if (c->vehicleType == VEHICLE_NONE)
		return runAnim;
	return !empty(c->cls->vehicleRunAnim) ? c->cls->vehicleRunAnim : idleAnim;
}

void charStartRunning(Character* c, Scene* s, const char* runAnim)
{
	if (c->vehicleType != VEHICLE_NONE && !empty(c->cls->vehicleRunStartAnim))
		charPlayAnimation(c, c->cls->vehicleRunStartAnim, false, 1);
	else
		charPlayAnimation(c, runAnim, false, 1);
	charSpawnVehicleSparkFX(c, s, c->obj.flipped ? VEHICLE_SPARK_HARD_BRAKE : VEHICLE_SPARK_SPRINT, VEHICLE_SPARK_START);
}

void charUpdateRunning(Character* c, Scene* s)
{
	const CharClass* k = c->cls;
	if (c->anim.finished && !empty(k->vehicleRunStartAnim) && charAnimIs(c, k->vehicleRunStartAnim) && !empty(k->vehicleRunAnim))
		charPlayAnimation(c, k->vehicleRunAnim, false, 1);
	charSpawnVehicleSparkFX(c, s, c->obj.flipped ? VEHICLE_SPARK_HARD_BRAKE : VEHICLE_SPARK_SPRINT, VEHICLE_SPARK_LOOP);
}

void charEndRunning(Character* c, Scene* s)
{
	charSpawnVehicleSparkFX(c, s, c->obj.flipped ? VEHICLE_SPARK_HARD_BRAKE : VEHICLE_SPARK_SPRINT, VEHICLE_SPARK_END);
}

void charStartHandleRunToIdle(Character* c, const char* idleAnim)
{
	const CharClass* k = c->cls;
	if (c->vehicleType != VEHICLE_NONE && !empty(k->vehicleRunAnim) && charAnimIs(c, k->vehicleRunAnim) &&
	    !empty(k->vehicleRunToIdleAnim))
		charPlayAnimation(c, k->vehicleRunToIdleAnim, false, 1);
	else
		charPlayAnimation(c, idleAnim, false, 1);
}

bool charUpdateHandleRunToIdle(Character* c, const char* idleAnim)
{
	const CharClass* k = c->cls;
	if (!empty(k->vehicleRunToIdleAnim) && charAnimIs(c, k->vehicleRunToIdleAnim)) {
		if (!c->anim.finished)
			return true;
		charPlayAnimation(c, idleAnim, false, 1);
	}
	return false;
}
