#include <stdio.h>
#include <stdlib.h>
#include "particles.h"
#include "snapshot.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "fx.h"

enum { STATE_START, STATE_IDLE, STATE_END };

#define BLINK_NEAR_DEATH_INTERVAL 0.06f
#define BLINK_NEAR_DEATH_DURATION 0.42f
#define PI_D 3.14159265358979323846
#define PI_F ((float)PI_D)

// ---- Math (ParisMath, AnglePair, Vector3) ----

static float degToRad(float d) { return PI_F / 180.0f * d; }
static AnglePair apRad(AnglePair a) { return (AnglePair){ degToRad(a.direction), degToRad(a.tilt) }; }
static AnglePair apAdd(AnglePair a, AnglePair b) { return (AnglePair){ a.direction + b.direction, a.tilt + b.tilt }; }
static AnglePair apScale(AnglePair a, float k) { return (AnglePair){ a.direction * k, a.tilt * k }; }
static bool apIsZero(AnglePair a) { return a.direction == 0 && a.tilt == 0; }
static Vec3 v3(const float f[3]) { return (Vec3){ f[0], f[1], f[2] }; }
static Vec3 vAdd(Vec3 a, Vec3 b) { return (Vec3){ a.x + b.x, a.y + b.y, a.z + b.z }; }
static Vec3 vSub(Vec3 a, Vec3 b) { return (Vec3){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static Vec3 vScale(Vec3 a, float k) { return (Vec3){ a.x * k, a.y * k, a.z * k }; }
static Vec3 vMul(Vec3 a, Vec3 b) { return (Vec3){ a.x * b.x, a.y * b.y, a.z * b.z }; }
static bool vIsZero(Vec3 a) { return a.x == 0 && a.y == 0 && a.z == 0; }
static bool vEq(Vec3 a, Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
static Vec3 invertFacing(Vec3 v, bool facingRight) { return facingRight ? v : (Vec3){ -v.x, v.y, v.z }; }

static float signOf(float v) { return (float)((v > 0) - (v < 0)); }

// Vector3.ClampToAbsoluteMin
static Vec3 clampToAbsoluteMin(Vec3 v, Vec3 min)
{
	if (fabsf(v.x) < fabsf(min.x))
		v.x = fabsf(min.x) * signOf(v.x != 0 ? v.x : min.x);
	if (fabsf(v.y) < fabsf(min.y))
		v.y = fabsf(min.y) * signOf(v.y != 0 ? v.y : min.y);
	if (fabsf(v.z) < fabsf(min.z))
		v.z = fabsf(min.z) * signOf(v.z != 0 ? v.z : min.z);
	return v;
}

// ParisMath.Vector3FromAnglePair
static Vec3 vector3FromAnglePair(AnglePair a)
{
	float cx = (float)cos((double)a.direction), sy = (float)sin((double)a.direction);
	if (fabsf(cx) < 1e-7f)
		cx = 0;
	if (fabsf(sy) < 1e-7f)
		sy = 0;
	double t = (double)a.tilt + PI_D / 2.0;
	if (fabs(t) < 1.0000000116860974E-07)
		t = 0;
	float s = (float)sin(t), z = -(float)cos(t);
	return (Vec3){ cx * s, sy * s, z };
}

// Vector3.GetAnglePair: (Vector2.Angle, ElevationAngle)
static AnglePair getAnglePair(Vec3 v)
{
	float dir = (float)atan2((double)v.y, (double)v.x);
	if (fabsf(dir - PI_F * 2.0f) < 1.401298464e-45f)
		dir = 0;
	if (dir < 0)
		dir += PI_F * 2.0f;
	float tilt = 0;
	if (!vIsZero(v)) {
		float len = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
		float c = -v.z / len;
		c = c < -1 ? -1 : c > 1 ? 1 : c;
		tilt = (float)acos((double)c) - PI_F / 2.0f;
		if (fabsf(tilt) < 1e-7f)
			tilt = 0;
	}
	return (AnglePair){ dir, tilt };
}

// ParisMath.SnapAngleToQuarterTau
static float snapAngleToQuarterTau(float r)
{
	float q = PI_F / 2.0f;
	float n = fmodf(r, q);
	return n < PI_F / 4.0f ? r - n : r + q - n;
}

static float rndF(Scene* s, const char* site, float a, float b) { return sceneRandomFloat(s, site, a, b); }
static Vec3 rndV(Scene* s, const char* site, Vec3 a, Vec3 b)
{
	float x = rndF(s, site, a.x, b.x);
	float y = rndF(s, site, a.y, b.y);
	float z = rndF(s, site, a.z, b.z);
	return (Vec3){ x, y, z };
}
static AnglePair rndAP(Scene* s, const char* site, AnglePair a, AnglePair b)
{
	float d = rndF(s, site, a.direction, b.direction);
	float t = rndF(s, site, a.tilt, b.tilt);
	return (AnglePair){ d, t };
}

// ---- Particle ----

static const LvlParticleInstance* emitterInstanceAt(const ParticleSystem* sys, const ParticleEmitter* e, int i)
{
	return &sys->lib->particleInstances[e->pattern->firstParticleInstance + i];
}

static const AnimSet* patternSet(const ParticleSystem* sys, const LvlParticlePattern* pp)
{
	return sys->lib->patternSets[pp - sys->lib->particlePatterns];
}

Vec3 particlePosition(const ParticleSystem* sys, const Particle* pt)
{
	return vAdd(pt->instance->attachToSystem ? sys->position : pt->initialPosition, pt->offset);
}

static float updateSpeed(float dt, float speed, float accel, float maxSpeed)
{
	if (accel != 0) {
		float a = speed < maxSpeed ? fabsf(accel) : -fabsf(accel);
		speed += a * dt;
		if ((a > 0 && speed > maxSpeed) || (a < 0 && speed < maxSpeed))
			speed = maxSpeed;
	} else {
		speed = maxSpeed;
	}
	return speed;
}

static int animIndex(const AnimSet* set, const char* name) { return set && name[0] ? animFind(set, name) : -1; }

static void particleReset(ParticleSystem* sys, Particle* pt)
{
	Scene* s = sys->scene;
	const LvlParticlePattern* pp = pt->pattern;
	const LvlParticleInstance* in = pt->instance;
	pt->active = true;
	pt->shouldRelease = false;
	pt->offset = pt->initialOffset;
	pt->angle = pt->initialAngle;
	if (in->targetEnabled)
		pt->angle = getAnglePair(vSub(v3(in->targetOffset), pt->initialOffset));
	pt->hasDir = false;
	const AnimSet* set = patternSet(sys, pp);
	if (set) {
		// Init, Reset: a fresh animator on its first animation.
		animatorInit(&pt->anim, set);
	}
	pt->speed = vScale(v3(pp->startSpeed), pt->speedRatio);
	pt->maxSpeed = pp->enableMidSpeedAdjust ? v3(pp->midSpeed) : v3(pp->endSpeed);
	pt->angularSpeed = apScale(apRad(pp->startAngularSpeed), pt->speedRatio);
	pt->angularMaxSpeed = apRad(pp->enableMidSpeedAdjust ? pp->midAngularSpeed : pp->endAngularSpeed);
	pt->reachedMidSpeed = !pp->enableMidSpeedAdjust;
	pt->reachedEndSpeed = false;
	pt->accel = v3(pp->startAccel);
	pt->accelDelay = pp->startAccelDelay;
	pt->angularAccel = apRad(pp->startAngularAccel);
	pt->gravitySpeed = !vIsZero(v3(pp->gravityEndSpeed))
		? rndV(s, "Particle.Reset", v3(pp->gravityStartSpeedMin), v3(pp->gravityStartSpeedMax))
		: (Vec3){ 0, 0, 0 };
	pt->bounceCount = 0;
	pt->bounceLimit = sceneRandomInt(s, "Particle.Reset", in->bounceLimitMin, in->bounceLimitMax);
	pt->rotation = degToRad(in->rotationAngle);
	pt->animRotation = pp->rotationSnap90 ? snapAngleToQuarterTau(pt->rotation) : pt->rotation;
	pt->animFlipX = (in->horizontalFlipped != 0) ^ pt->flipped;
	pt->animFlipY = in->verticalFlipped != 0;
	pt->audioEnabled = pp->audioMessageEnabled; // (sounds only from the patterns that allow them)
	pt->anim.audible = &pt->audioEnabled;
	pt->rotationDelay = pt->initialRotationDelay;
	pt->state = pp->startAnimationEnabled ? STATE_START : STATE_IDLE;
	if (set) {
		int a = animIndex(set, pp->startAnimationEnabled ? pp->startAnimation : pp->idleAnimation);
		if (a < 0)
			a = 0; // (AnimationID.GetAnimID of a missing name)
		if (pt->anim.anim == a)
			animatorReplay(&pt->anim);
		else
			animatorSetAnim(&pt->anim, a);
	}
	pt->idleLoopCounter = 0;
	pt->timeAlive = 0;
	pt->timeLimit = in->timeLimitOverrideEnabled ? rndF(s, "Particle.Reset", in->timeLimitOverrideMin, in->timeLimitOverrideMax)
	                                              : rndF(s, "Particle.Reset", pp->timeLimitMin, pp->timeLimitMax);
	pt->deathBlinkTimer = 0;
}

static ParticleEmitter* spawnEmitter(ParticleSystem* sys, const LvlEmitterInstance* ei, Vec3 position);

static void particleTick(ParticleSystem* sys, Particle* pt, float dt)
{
	Scene* s = sys->scene;
	const LvlParticlePattern* pp = pt->pattern;
	const LvlParticleInstance* in = pt->instance;
	Vec3 offset = pt->offset;
	Vec3 position = particlePosition(sys, pt);
	pt->timeAlive += dt;
	if (pp->blinkNearDeath && pt->timeAlive >= pt->timeLimit - BLINK_NEAR_DEATH_DURATION)
		pt->deathBlinkTimer += dt;
	if (pt->timeAlive >= pt->timeLimit || in->disabled || pp->disabled)
		pt->state = STATE_END;
	pt->accelDelay -= dt;
	if (pt->accelDelay <= 0) {
		pt->speed.x = updateSpeed(dt, pt->speed.x, pt->accel.x * pt->speedRatio, pt->maxSpeed.x * pt->speedRatio);
		pt->speed.y = updateSpeed(dt, pt->speed.y, pt->accel.y * pt->speedRatio, pt->maxSpeed.y * pt->speedRatio);
		pt->speed.z = updateSpeed(dt, pt->speed.z, pt->accel.z * pt->speedRatio, pt->maxSpeed.z * pt->speedRatio);
	}
	pt->angularSpeed.direction = updateSpeed(dt, pt->angularSpeed.direction, pt->angularAccel.direction * pt->speedRatio,
	                                         pt->angularMaxSpeed.direction * pt->speedRatio);
	pt->angularSpeed.tilt = updateSpeed(dt, pt->angularSpeed.tilt, pt->angularAccel.tilt * pt->speedRatio,
	                                    pt->angularMaxSpeed.tilt * pt->speedRatio);
	Vec3 gravityEnd = v3(pp->gravityEndSpeed);
	if (!vIsZero(gravityEnd)) {
		pt->gravitySpeed.x = updateSpeed(dt, pt->gravitySpeed.x, pp->gravityAccel[0], gravityEnd.x);
		pt->gravitySpeed.y = updateSpeed(dt, pt->gravitySpeed.y, pp->gravityAccel[1], gravityEnd.y);
		pt->gravitySpeed.z = updateSpeed(dt, pt->gravitySpeed.z, pp->gravityAccel[2], gravityEnd.z);
	}
	// (The same angle, bit for bit, gives the same direction: its four double sines and cosines only when it turned.)
	if (!pt->hasDir) {
		pt->dir = vector3FromAnglePair(pt->angle);
		pt->hasDir = true;
	}
	Vec3 dir = pt->dir;
	AnglePair turned = apAdd(pt->angle, apScale(pt->angularSpeed, dt));
	if (memcmp(&turned, &pt->angle, sizeof(turned)) != 0)
		pt->hasDir = false;
	pt->angle = turned;
	pt->offset = vAdd(pt->offset, vScale(vAdd(vMul(invertFacing(pt->speed, !pt->flipped), dir), pt->gravitySpeed), dt));
	pt->offset = vAdd(pt->offset, vScale(sys->passiveSpeed, dt));
	Vec3 position2 = particlePosition(sys, pt);
	if (in->bounceEnabled) {
		float height = (float)physicsHeightAt(s->map, position2.x, position2.y, NULL);
		float below = position2.z - height;
		if (below <= 0) {
			pt->offset.z -= below;
			pt->bounceCount++;
			float height2 = (float)physicsHeightAt(s->map, position.x, position.y, NULL);
			if (height > height2) {
				if (position.x != position2.x)
					dir.x *= -1;
				if (position.y != position2.y)
					dir.y *= -1;
				pt->angle = getAnglePair(dir);
				pt->hasDir = false;
				pt->offset = offset;
			} else if (pt->bounceCount < pt->bounceLimit) {
				float surface = rndF(s, "Particle.Tick", in->bounceSurfaceSpeedRatioMin, in->bounceSurfaceSpeedRatioMax);
				float perpendicular = rndF(s, "Particle.Tick", in->bouncePerpendicularSpeedRatioMin, in->bouncePerpendicularSpeedRatioMax);
				pt->speed = vMul(pt->speed, (Vec3){ surface, surface, -perpendicular });
				pt->gravitySpeed.z *= -perpendicular;
			}
		}
	}
	if (pt->reachedMidSpeed) {
		if (vEq(pt->speed, v3(pp->endSpeed)) && !pt->reachedEndSpeed) {
			pt->reachedEndSpeed = true;
			if (pp->disappearAtEndSpeed)
				pt->state = STATE_END;
		}
	} else if (vEq(pt->speed, v3(pp->midSpeed))) {
		pt->maxSpeed = v3(pp->endSpeed);
		pt->accel = v3(pp->midAccel);
		pt->angularMaxSpeed = apRad(pp->endAngularSpeed);
		pt->angularSpeed = apRad(pp->midAngularSpeed);
		pt->angularAccel = apRad(pp->midAngularAccel);
		pt->reachedMidSpeed = true;
	}
	if (pp->rotationSpeed > 0) {
		pt->rotationDelay -= dt;
		if (pt->rotationDelay <= 0) {
			pt->rotation += dt * degToRad(pp->rotationSpeed) * (in->rotationClockwise ? 1.0f : -1.0f);
			pt->animRotation = pp->rotationSnap90 ? snapAngleToQuarterTau(pt->rotation) : pt->rotation;
		}
	}
	const AnimSet* set = patternSet(sys, pp);
	if (set) {
		pt->anim.audible = &pt->audioEnabled; // (the particles move in their array)
		animatorTick(&pt->anim, dt);
	}
	bool finished = set ? pt->anim.finished : true;
	switch (pt->state) {
	case STATE_START:
		if (finished) {
			int a = animIndex(set, pp->idleAnimation);
			if (set)
				animatorSetAnim(&pt->anim, a < 0 ? 0 : a);
			pt->state = STATE_IDLE;
		}
		break;
	case STATE_IDLE:
		if (!finished)
			break;
		pt->idleLoopCounter++;
		if (pp->idleAnimationLoopCount > 0 && pt->idleLoopCounter >= pp->idleAnimationLoopCount) {
			if (pp->endAnimationEnabled && set) {
				int a = animIndex(set, pp->endAnimation);
				animatorSetAnim(&pt->anim, a < 0 ? 0 : a);
			}
			pt->state = STATE_END;
		}
		break;
	case STATE_END:
		if (pp->endAnimationEnabled && !finished)
			break;
		if (pp->spawnEmitterOnDeathClusterId > 0) {
			const LvlParticleProject* pr = sys->project;
			for (int i = 0; i < pr->emitterInstanceCount; i++) {
				const LvlEmitterInstance* ei = &sys->lib->emitterInstances[pr->firstEmitterInstance + i];
				if (ei->clusterId == pp->spawnEmitterOnDeathClusterId)
					spawnEmitter(sys, ei, particlePosition(sys, pt));
			}
		}
		pt->shouldRelease = true;
		break;
	}
}

bool particleVisible(const Particle* pt)
{
	if (pt->instance->hidden || pt->pattern->hidden)
		return false;
	return !(pt->pattern->blinkNearDeath && pt->deathBlinkTimer > 0 &&
	         fmodf(pt->deathBlinkTimer, BLINK_NEAR_DEATH_INTERVAL * 2) >= BLINK_NEAR_DEATH_INTERVAL);
}

const char* particlePriority(const Particle* pt) { return pt->instance->priority; }

// ---- ParticleEmitter ----

static void resetEntry(ParticleSystem* sys, ParticleEmitter* e, int i)
{
	const LvlParticleInstance* in = emitterInstanceAt(sys, e, i);
	ParticleEntry* en = &e->entries[i];
	en->hasEnded = false;
	en->timer = in->particleInstanceDelay;
	en->currentOffset = v3(in->offset);
	en->spawnLoopCount = 0;
	en->hasLastSpawnOffset = false;
}

static void rebalanceEntries(ParticleSystem* sys, ParticleEmitter* e)
{
	int n = e->pattern->particleInstanceCount;
	if (n > PARTICLE_MAX_ENTRIES)
		n = PARTICLE_MAX_ENTRIES;
	while (e->entryCount < n) {
		memset(&e->entries[e->entryCount], 0, sizeof(ParticleEntry));
		resetEntry(sys, e, e->entryCount++);
	}
	if (e->entryCount > n)
		e->entryCount = n;
}

static ParticleEmitter* spawnEmitter(ParticleSystem* sys, const LvlEmitterInstance* ei, Vec3 position)
{
	if (sys->emitterCount >= sys->emitterCap) {
		int cap = sys->emitterCap ? sys->emitterCap * 2 : 4;
		ParticleEmitter* m = SNAP_REALLOC(sys->emitters, cap, ParticleEmitter);
		if (!m)
			return NULL;
		sys->emitters = m;
		sys->emitterCap = cap;
	}
	ParticleEmitter* e = &sys->emitters[sys->emitterCount++];
	memset(e, 0, sizeof(*e));
	e->pattern = &sys->lib->emitterPatterns[sys->project->firstEmitterPattern + ei->patternId];
	e->instance = ei;
	e->initialPosition = position;
	e->initialOffset = invertFacing(v3(ei->offset), !sys->flipped);
	// Reset
	e->active = true;
	e->shouldRelease = false;
	e->stopped = false;
	e->offset = e->initialOffset;
	rebalanceEntries(sys, e);
	for (int i = 0; i < e->entryCount; i++)
		resetEntry(sys, e, i);
	e->timeAlive = 0;
	return e;
}

static Particle* spawnRawParticle(ParticleSystem* sys, const LvlParticleInstance* in, const ParticleEmitter* e,
                                  Vec3 emitterOffset, AnglePair spawnAngle, Vec3 spawnOffset)
{
	const LvlParticlePattern* pp = &sys->lib->particlePatterns[sys->project->firstParticlePattern + in->patternId];
	if (in->disabled || pp->disabled)
		return NULL;
	if (sys->particleCount >= sys->particleCap) {
		int cap = sys->particleCap ? sys->particleCap * 2 : 8;
		Particle* m = SNAP_REALLOC(sys->particles, cap, Particle);
		if (!m)
			return NULL;
		sys->particles = m;
		sys->particleCap = cap;
	}
	Particle* pt = &sys->particles[sys->particleCount++];
	memset(pt, 0, sizeof(*pt));
	pt->pattern = pp;
	pt->instance = in;
	pt->flipped = sys->flipped;
	pt->speedRatio = rndF(sys->scene, "ParticleSystem.SpawnRawParticle", in->speedRatioMin, in->speedRatioMax);
	pt->initialPosition = e->instance->attachToSystem || in->attachSpawnPointToSystem ? sys->position : e->initialPosition;
	pt->initialAngle = spawnAngle;
	pt->initialRotationDelay = rndF(sys->scene, "ParticleSystem.SpawnRawParticle", in->rotationDelayMin, in->rotationDelayMax);
	pt->initialRawSpawnOffset = spawnOffset;
	pt->initialOffset = vAdd(spawnOffset, emitterOffset);
	particleReset(sys, pt);
	return pt;
}

// ParticleSystem.GetRandomParticleAngle (comparing the tilt scatter against the last direction, as the game does)
static AnglePair randomParticleAngle(ParticleSystem* sys, const LvlParticleInstance* in, const ParticleEntry* en)
{
	Scene* s = sys->scene;
	AnglePair a;
	int n = 10;
	do {
		AnglePair spread = rndAP(s, "ParticleSystem.GetRandomParticleAngle", apRad(in->angleSpreadMin), apRad(in->angleSpreadMax));
		float sign = !(sceneRandomDouble(s, "ParticleSystem.GetRandomParticleAngle") < 0.5) ? 1.0f : -1.0f;
		a = apAdd(apAdd(apRad(in->angle), sys->angleOffset), apScale(spread, sign));
	} while ((!en->hasLastAngle || !(fabsf(a.direction - en->lastAngle.direction) >= degToRad(in->angleScatter.direction)) ||
	          !(fabsf(a.direction - en->lastAngle.tilt) >= degToRad(in->angleScatter.tilt))) &&
	         --n > 0);
	return a;
}

static Particle* spawnParticle(ParticleSystem* sys, const LvlParticleInstance* in, const ParticleEmitter* e, Vec3 emitterOffset,
                               const ParticleEntry* en)
{
	Scene* s = sys->scene;
	const LvlParticlePattern* pp = &sys->lib->particlePatterns[sys->project->firstParticlePattern + in->patternId];
	if (in->disabled || pp->disabled)
		return NULL;
	Vec3 rangeMax = v3(in->spawnRangeMax), rangeMin = v3(in->spawnRangeMin);
	AnglePair angle = randomParticleAngle(sys, in, en);
	bool found = false;
	int n = 10;
	Vec3 spawnOffset = { 0, 0, 0 };
	while (--n > 0 && !found) {
		spawnOffset = invertFacing(en->currentOffset, !sys->flipped);
		if (in->spawnShape == SPAWN_SHAPE_SPHERE) {
			Vec3 value = vScale(rangeMax, (float)sceneRandomDouble(s, "ParticleSystem.SpawnParticle"));
			float a1 = (float)(sceneRandomDouble(s, "ParticleSystem.SpawnParticle") * PI_D * 2.0);
			float a2 = (float)(sceneRandomDouble(s, "ParticleSystem.SpawnParticle") * PI_D * 2.0);
			if (!vIsZero(rangeMin))
				value = clampToAbsoluteMin(value, rangeMin);
			float c1 = (float)cos((double)a1), s1 = (float)sin((double)a1), c2 = (float)cos((double)a2), s2 = (float)sin((double)a2);
			spawnOffset = vAdd(spawnOffset, (Vec3){ value.x * c1 * s2, value.y * s1 * s2, value.z * c2 });
		} else {
			Vec3 v = rndV(s, "ParticleSystem.SpawnParticle", vScale(rangeMax, -1), rangeMax);
			if (!vIsZero(rangeMin))
				v = clampToAbsoluteMin(v, rangeMin);
			spawnOffset = vAdd(spawnOffset, v);
		}
		Vec3 scatter = v3(in->spawnScatter);
		if (!en->hasLastSpawnOffset || (scatter.x > 0 && fabsf(en->lastSpawnOffset.x - spawnOffset.x) >= scatter.x) ||
		    (scatter.y > 0 && fabsf(en->lastSpawnOffset.y - spawnOffset.y) >= scatter.y))
			found = true;
	}
	return spawnRawParticle(sys, in, e, emitterOffset, angle, spawnOffset);
}

static void emitterTick(ParticleSystem* sys, int index, float dt)
{
	Scene* s = sys->scene;
	ParticleEmitter* e = &sys->emitters[index];
	if (e->instance->stopped || e->pattern->stopped) {
		e->shouldRelease = true;
		return;
	}
	e->timeAlive += dt;
	rebalanceEntries(sys, e);
	if (!(e->timeAlive > e->pattern->emitterClassDelay + e->instance->emitterInstanceDelay))
		return;
	for (int i = 0; i < e->entryCount; i++) {
		const LvlParticleInstance* in = emitterInstanceAt(sys, e, i);
		ParticleEntry* en = &e->entries[i];
		if (en->hasEnded || in->disabled)
			continue;
		en->timer -= dt;
		if (!(en->timer <= 0))
			continue;
		bool spawn = true;
		if (in->spawnChance < 1 && sceneRandomDouble(s, "ParticleEmitter.Tick") > (double)in->spawnChance)
			spawn = false;
		if (spawn) {
			// (Spawning can grow the system's particle list; the emitter list stays put.)
			Particle* pt = spawnParticle(sys, in, e, e->offset, en);
			if (pt) {
				AnglePair first = pt->initialAngle;
				Vec3 raw = pt->initialRawSpawnOffset, initialOffset = pt->initialOffset;
				AnglePair extra = apRad(in->angleSpreadPerExtraParticle);
				for (int j = 0; j < in->spawnExtraParticlesPerEmit; j++) {
					int k = (j / 2 + 1) * ((en->spawnLoopCount + j) % 2 != 0 ? 1 : -1);
					spawnRawParticle(sys, in, e, e->offset, apAdd(first, apScale(extra, (float)k)), raw);
				}
				if (!apIsZero(in->angleScatter)) {
					en->hasLastAngle = true;
					en->lastAngle = first;
				}
				en->hasLastSpawnOffset = true;
				en->lastSpawnOffset = initialOffset;
			}
		}
		en->currentOffset = vAdd(en->currentOffset, v3(in->offsetStep));
		en->spawnLoopCount++;
		if (in->spawnMaxLoops > 0 && en->spawnLoopCount >= in->spawnMaxLoops)
			en->hasEnded = true;
		if (e->pattern->looping)
			en->timer += rndF(s, "ParticleEmitter.Tick", in->spawnIntervalMin, in->spawnIntervalMax);
		else
			en->hasEnded = true;
	}
	bool any = false;
	for (int k = 0; k < e->entryCount; k++)
		if (!e->entries[k].hasEnded && !emitterInstanceAt(sys, e, k)->disabled)
			any = true;
	if (!any)
		e->shouldRelease = true;
}

// ---- ParticleSystem ----

static void systemReset(ParticleSystem* sys)
{
	sys->emitterCount = 0; // ReleaseSystem
	sys->particleCount = 0;
	sys->finished = false;
	sys->position = sys->initialPosition;
	sys->paused = false;
	// SpawnStartEmitters
	const LvlParticleProject* pr = sys->project;
	for (int i = 0; i < pr->emitterInstanceCount; i++) {
		const LvlEmitterInstance* ei = &sys->lib->emitterInstances[pr->firstEmitterInstance + i];
		if (ei->clusterId <= 0)
			spawnEmitter(sys, ei, sys->position);
	}
}

static void systemTick(ParticleSystem* sys, float dt)
{
	if (sys->paused)
		return;
	// (Each list ticked from its end, as the game does, and its released ones taken out after it in one pass that
	// keeps the others in order: what taking out each in turn leaves, without moving all after it down once per
	// release (a burst's particles, ~270 bytes each, end a few a frame). A tick changes only its own emitter's or
	// particle's flags and adds none to its own list.)
	bool running = false;
	for (int i = sys->emitterCount - 1; i >= 0; i--) {
		ParticleEmitter* e = &sys->emitters[i];
		if (e->active) {
			bool stopped = e->stopped;
			if (!stopped)
				emitterTick(sys, i, dt);
			if (!stopped || !sys->shouldFinishWhenStopped)
				running = true;
		}
	}
	int kept = 0;
	for (int i = 0; i < sys->emitterCount; i++) {
		const ParticleEmitter* e = &sys->emitters[i];
		if (e->shouldRelease || !e->active)
			continue;
		if (kept != i)
			memcpy(&sys->emitters[kept], e, sizeof(ParticleEmitter));
		kept++;
	}
	sys->emitterCount = kept;
	int count = sys->emitterCount;
	for (int i = sys->particleCount - 1; i >= 0; i--) {
		Particle* pt = &sys->particles[i];
		if (pt->active)
			particleTick(sys, pt, dt);
	}
	kept = 0;
	for (int i = 0; i < sys->particleCount; i++) {
		const Particle* pt = &sys->particles[i];
		if (pt->shouldRelease || !pt->active)
			continue;
		if (kept != i)
			memcpy(&sys->particles[kept], pt, sizeof(Particle));
		kept++;
	}
	sys->particleCount = kept;
	sys->passiveSpeed = (Vec3){ 0, 0, 0 };
	if (!running && sys->emitterCount == count && sys->particleCount == 0)
		sys->finished = true;
}

// ---- ParticleFX ----

void particleFXSetFlipped(ParticleFX* p, bool flipped)
{
	p->obj.flipped = flipped;
	for (int i = 0; i < p->systemCount; i++)
		p->systems[i].flipped = flipped;
}

void particleFXSetScene(ParticleFX* p, Scene* s)
{
	for (int i = 0; i < p->systemCount; i++)
		p->systems[i].scene = s;
}

void particleFXStopEmitters(ParticleFX* p)
{
	for (int i = 0; i < p->systemCount; i++)
		for (int k = 0; k < p->systems[i].emitterCount; k++)
			p->systems[i].emitters[k].stopped = true;
}

void particleFXStartEmitters(ParticleFX* p)
{
	for (int i = 0; i < p->systemCount; i++)
		for (int k = 0; k < p->systems[i].emitterCount; k++)
			p->systems[i].emitters[k].stopped = false;
}

void particleFXSetPosition(ParticleFX* p, Vec3 pos)
{
	p->obj.pos = pos;
	for (int i = 0; i < p->systemCount; i++)
		p->systems[i].position = pos;
}

void particleFXSetAngleOffset(ParticleFX* p, AnglePair a)
{
	for (int i = 0; i < p->systemCount; i++)
		p->systems[i].angleOffset = a;
}

void particleFXInitOwned(ParticleFX* p, int project, const ParticleLibrary* lib, Scene* s)
{
	memset(p, 0, sizeof(*p));
	p->obj.kind = OBJ_PARTICLEFX;
	p->obj.initialized = true;
	if (project < 0 || !lib)
		return;
	ParticleSystem* sys = &p->systems[p->systemCount++];
	sys->lib = lib;
	sys->project = &lib->projects[project];
	sys->scene = s;
}

void particleFXOwnedReset(ParticleFX* p, Vec3 pos)
{
	p->obj.active = true;
	p->obj.initialPos = p->obj.pos = pos;
	particleFXSetFlipped(p, false); // (GameObject2d.Reset)
	for (int i = 0; i < p->systemCount; i++) {
		ParticleSystem* sys = &p->systems[i];
		sys->angleOffset = (AnglePair){ 0, 0 };
		sys->initialPosition = pos;
		sys->position = pos;
		sys->shouldFinishWhenStopped = true;
		systemReset(sys);
		p->timeAlive[i] = 0;
	}
}

void particleFXOwnedTick(ParticleFX* p, float dt)
{
	bool finished = true;
	for (int i = 0; i < p->systemCount; i++) {
		p->timeAlive[i] += dt; // (no time limit)
		systemTick(&p->systems[i], dt);
		if (!p->systems[i].finished)
			finished = false;
	}
	if (finished)
		p->obj.active = false;
}

static Vec3 pfxChildPosition(const ParticleFX* p)
{
	Vec3 a = sceneChildAttachmentPoint(p->link, p->linkType);
	return (Vec3){ a.x + p->linkAttachmentOffset.x, a.y + p->linkAttachmentOffset.y, a.z + p->linkAttachmentOffset.z };
}

void particleFXSetLink(ParticleFX* p, SceneObject* parent)
{
	p->link = parent;
	if (parent)
		p->linkPrevious = pfxChildPosition(p); // ResetLinkPosition
}

// GameObject2d.UpdateLink: a linked effect moves as much as its parent did
static void pfxPostTick(SceneObject* o, Scene* s, float dt)
{
	(void)s;
	(void)dt;
	ParticleFX* p = (ParticleFX*)o;
	if (!p->link || !p->link->active)
		return;
	Vec3 c = pfxChildPosition(p);
	particleFXSetPosition(p, (Vec3){ o->pos.x + c.x - p->linkPrevious.x, o->pos.y + c.y - p->linkPrevious.y,
	                                 o->pos.z + c.z - p->linkPrevious.z });
	p->linkPrevious = c;
}

static void pfxReset(SceneObject* o, Scene* s)
{
	ParticleFX* p = (ParticleFX*)o;
	o->active = o->startActive;
	p->link = NULL; // (GameObject2d.Reset)
	p->linkType = 0;
	p->linkAttachmentOffset = (Vec3){ 0, 0, 0 };
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
	particleFXSetFlipped(p, false); // (GameObject2d.Reset: facing right)
	p->canAutoScroll = p->data->startWithAutoScroll;
	for (int i = 0; i < p->systemCount; i++) {
		ParticleSystem* sys = &p->systems[i];
		sys->angleOffset = (AnglePair){ 0, 0 };
		sys->initialPosition = o->pos;
		sys->position = o->pos;
		sys->shouldFinishWhenStopped = p->data->shouldFinishWhenStopped;
		systemReset(sys);
		p->timeAlive[i] = 0;
	}
}

static void pfxTick(SceneObject* o, Scene* s, float dt)
{
	(void)s;
	ParticleFX* p = (ParticleFX*)o;
	bool finished = true;
	for (int i = 0; i < p->systemCount; i++) {
		ParticleSystem* sys = &p->systems[i];
		// ParticleSystemInstance.Tick
		float before = p->timeAlive[i];
		p->timeAlive[i] += dt;
		float limit = p->data->timeLimit;
		if (limit > 0 && p->timeAlive[i] >= limit && before < limit)
			for (int k = 0; k < sys->emitterCount; k++)
				sys->emitters[k].stopped = true;
		systemTick(sys, dt);
		if (!sys->finished)
			finished = false;
	}
	if (finished)
		o->active = false;
}

// ParticleFX.LoseFocus: a pooled one stops and is put away
static void pfxLoseFocus(SceneObject* o, Scene* s)
{
	(void)s;
	if (o->pooled) {
		particleFXStopEmitters((ParticleFX*)o);
		o->active = false;
	}
}

static const ObjectVT pfxVT = {
	.loseFocus = pfxLoseFocus,
	.reset = pfxReset,
	.tick = pfxTick,
	.postTick = pfxPostTick,
};

void particleFXInit(ParticleFX* p, const LvlParticleFX* data, const LvlObject* obj, const ParticleLibrary* lib, Scene* s)
{
	memset(p, 0, sizeof(*p));
	p->obj.vt = &pfxVT;
	p->obj.kind = OBJ_PARTICLEFX;
	p->obj.name = obj->name;
	p->obj.startActive = p->obj.active = obj->startActive;
	p->obj.initialPos = p->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	p->obj.initialized = true;
	p->obj.pooled = (obj->flags & LVL_OBJ_POOLED) != 0;
	p->obj.disposed = p->obj.pooled;
	p->data = data;
	const int32_t projects[4] = { data->project0, data->project1, data->project2, data->project3 };
	for (int i = 0; i < data->definitionCount && i < PARTICLEFX_MAX_SYSTEMS; i++) {
		if (projects[i] < 0)
			continue;
		ParticleSystem* sys = &p->systems[p->systemCount++];
		sys->lib = lib;
		sys->project = &lib->projects[projects[i]];
		sys->scene = s;
	}
	if (!p->obj.pooled) // (a pooled one joins the scene when it's spawned)
		sceneAdd(s, &p->obj);
}

void particleFXFree(ParticleFX* p)
{
	for (int i = 0; i < p->systemCount; i++) {
		SNAP_FREE(p->systems[i].emitters);
		SNAP_FREE(p->systems[i].particles);
		p->systems[i].emitters = NULL;
		p->systems[i].particles = NULL;
	}
}
