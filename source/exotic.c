#include "exotic.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "breakable.h"
#include "camblock.h"
#include "enemy.h"
#include "pickup.h"
#include "settings.h"

// ---- LeatherheadTrap ----

static void trapSetAnim(LeatherheadTrap* t, const char* name) { animatorSetAnim(&t->anim, animFind(t->anim.set, name)); }
// (AnimationID.IsValid: named and in the set)
static bool trapValid(const LeatherheadTrap* t, const char* name) { return name[0] && animFind(t->anim.set, name) >= 0; }
static bool trapAnimIs(const LeatherheadTrap* t, const char* name) { return t->anim.anim == animFind(t->anim.set, name); }

bool leatherheadTrapIsOpen(const LeatherheadTrap* t) { return trapAnimIs(t, t->data->openAnim); }

void leatherheadTrapOpen(LeatherheadTrap* t, float speed)
{
	const LvlExotic* d = t->data;
	if ((!trapValid(t, d->openingAnim) || !trapAnimIs(t, d->openingAnim)) &&
	    (!trapValid(t, d->openAnim) || !trapAnimIs(t, d->openAnim))) {
		trapSetAnim(t, d->openingAnim);
		t->anim.playSpeed = speed;
	}
}

void leatherheadTrapClose(LeatherheadTrap* t)
{
	const LvlExotic* d = t->data;
	if ((!trapValid(t, d->closingAnim) || !trapAnimIs(t, d->closingAnim)) &&
	    (!trapValid(t, d->closedAnim) || !trapAnimIs(t, d->closedAnim))) {
		trapSetAnim(t, d->closingAnim);
		t->anim.playSpeed = 1;
	}
}

static void trapReset(SceneObject* o, Scene* s)
{
	LeatherheadTrap* t = (LeatherheadTrap*)o;
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
	animatorReset(&t->anim);
	o->flipped = !t->data->faceRightOnStart;
	trapSetAnim(t, t->data->startOpen ? t->data->openAnim : t->data->closedAnim);
}

static void trapTick(SceneObject* o, Scene* s, float dt)
{
	(void)s;
	LeatherheadTrap* t = (LeatherheadTrap*)o;
	const LvlExotic* d = t->data;
	animatorTick(&t->anim, dt);
	if (!t->anim.finished)
		return;
	if (trapValid(t, d->openingAnim) && trapAnimIs(t, d->openingAnim)) {
		if (trapValid(t, d->openAnim) && !trapAnimIs(t, d->openAnim))
			animatorPlay(&t->anim, d->openAnim, false, 1);
	} else if (trapValid(t, d->closingAnim) && trapAnimIs(t, d->closingAnim) && trapValid(t, d->closedAnim) &&
	           !trapAnimIs(t, d->closedAnim)) {
		animatorPlay(&t->anim, d->closedAnim, false, 1);
	}
}

static void trapVisibility(SceneObject* o, Scene* s)
{
	LeatherheadTrap* t = (LeatherheadTrap*)o;
	const TanmFrame* f = &t->anim.set->frames[animatorFrame(&t->anim)];
	int x = f->rectX, w = f->rectW;
	if (o->flipped && w > 0)
		x = -w - x;
	Rect r = { x + (int)o->pos.x, f->rectY + (int)(o->pos.y - o->pos.z), w, f->rectH };
	o->visibleOnScreen = rectIntersects(r, sceneScreenZone(s));
}

static const ObjectVT trapVT = {
	.reset = trapReset,
	.tick = trapTick,
	.updateVisibility = trapVisibility,
};

void leatherheadTrapInit(LeatherheadTrap* t, const LvlExotic* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(t, 0, sizeof(*t));
	t->data = data;
	t->obj.vt = &trapVT;
	t->obj.kind = OBJ_LEATHERHEAD_TRAP;
	t->obj.name = obj->name;
	t->obj.startActive = t->obj.active = obj->startActive;
	t->obj.initialPos = t->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	t->obj.initialized = true;
	animatorInit(&t->anim, set);
	t->anim.audible = &t->obj.animAudible;
	sceneAdd(s, &t->obj);
}

// ---- VacuumPortal ----

static void portalReset(SceneObject* o, Scene* s)
{
	VacuumPortal* p = (VacuumPortal*)o;
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
	animatorReset(&p->anim);
	o->flipped = !p->data->faceRightOnStart;
	p->open = true;
	animatorSetAnim(&p->anim, animFind(p->anim.set, "Idle"));
}

static void portalTick(SceneObject* o, Scene* s, float dt)
{
	VacuumPortal* p = (VacuumPortal*)o;
	animatorTick(&p->anim, dt);
	if (!p->open || !s->currentCameraBlock) // (the camera's CameraBlock)
		return;
	const CamBlock* b = (const CamBlock*)s->currentCameraBlock;
	for (int i = 0; i < b->contentCount; i++) { // (its WaveContent)
		SceneObject* e = b->content[i];
		if (e->kind != OBJ_ENEMY || !e->active || !enemyCanSuckInPortal((const Enemy*)e))
			continue;
		float dx = e->pos.x - o->pos.x, dy = e->pos.y - o->pos.y;
		if ((float)sqrt((double)(dx * dx + dy * dy)) < p->data->reach)
			enemySuckInPortal((Enemy*)e, s, p);
	}
}

static void portalMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	(void)s;
	(void)sender;
	(void)param;
	VacuumPortal* p = (VacuumPortal*)o;
	if (message == MSG_WAVE_START) { // (message 33: shut down)
		p->open = false;
		animatorSetAnim(&p->anim, animFind(p->anim.set, "Shutdown"));
	}
}

static void portalVisibility(SceneObject* o, Scene* s)
{
	VacuumPortal* p = (VacuumPortal*)o;
	const TanmFrame* f = &p->anim.set->frames[animatorFrame(&p->anim)];
	int x = f->rectX, w = f->rectW;
	if (o->flipped && w > 0)
		x = -w - x;
	Rect r = { x + (int)o->pos.x, f->rectY + (int)(o->pos.y - o->pos.z), w, f->rectH };
	o->visibleOnScreen = rectIntersects(r, sceneScreenZone(s));
}

static const ObjectVT portalVT = {
	.reset = portalReset,
	.tick = portalTick,
	.message = portalMessage,
	.updateVisibility = portalVisibility,
};

void vacuumPortalInit(VacuumPortal* p, const LvlExotic* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(p, 0, sizeof(*p));
	p->data = data;
	p->obj.vt = &portalVT;
	p->obj.kind = OBJ_VACUUM_PORTAL;
	p->obj.name = obj->name;
	p->obj.startActive = p->obj.active = obj->startActive;
	p->obj.initialPos = p->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	p->obj.initialized = true;
	animatorInit(&p->anim, set);
	p->anim.audible = &p->obj.animAudible;
	sceneAdd(s, &p->obj);
}

// ---- MouserFactory ----

static int frameRight(const Animator* a) // (GetFrameRect(anim, 0, global: false).Right)
{
	if (a->anim < 0 || !a->set)
		return 0;
	const TanmFrame* f = &a->set->frames[a->set->anims[a->anim].firstFrame];
	return f->rectX + f->rectW;
}

static bool factoryDoneSpawning(const MouserFactory* f) { return f->totalSpawned >= f->data->spawnAmountMax; }

bool mouserFactoryIsBlocking(const MouserFactory* f) { return f->data->blockWaveCompletion && !factoryDoneSpawning(f); }

// MouserFactory.ComputeVisibilityZone: from its left pulley, across its conveyor, to its right pulley
static void factoryComputeZone(MouserFactory* f)
{
	const LvlExotic* d = f->data;
	Vec3 p = f->obj.pos;
	f->rightGearX = p.x + (float)(f->gearLeftRenderWidth + d->size * f->conveyorRenderWidth);
	f->rightGearY = p.y - p.z;
	f->hookPositionStartX = p.x + (float)f->gearLeftRenderWidth - d->hookDistanceIntoGearSprite;
	f->hookPositionBoundX = f->rightGearX + d->hookDistanceIntoGearSprite;
	const Animator* a = &f->gearLeft;
	Rect r = { 0, 0, 0, 0 };
	int ai = animFind(a->set, d->gearLeftAnimation);
	if (ai >= 0) {
		const TanmFrame* fr = &a->set->frames[a->set->anims[ai].firstFrame];
		r = (Rect){ fr->rectX, fr->rectY, fr->rectW, fr->rectH };
	} else {
		r = (Rect){ 0, 0, 20, 20 };
	}
	r.w += d->size * f->conveyorRenderWidth + f->gearRightRenderWidth;
	r.x += (int)p.x; // (Offset(Position.To2D().ToPoint()))
	r.y += (int)(p.y - p.z);
	f->visibilityZone = r;
}

// ShouldForceSpawn: blocking its wave and nothing else of the wave left but it and its mousers
static bool factoryShouldForceSpawn(const MouserFactory* f, Scene* s)
{
	if (!mouserFactoryIsBlocking(f) || !s->currentCameraBlock)
		return false;
	const CamBlock* b = (const CamBlock*)s->currentCameraBlock;
	int found = -1;
	for (int i = 0; i < b->contentCount; i++) {
		const SceneObject* o = b->content[i];
		if (o == &f->obj && found < 0) {
			found = 1;
		} else if (found >= 0 && o != &f->obj && camBlockShouldCountWaveObject(o)) {
			bool mine = false;
			for (int k = 0; k < f->spawnedCount; k++)
				if (&f->spawned[k]->c.obj == o)
					mine = true;
			if (!mine) {
				found = 0;
				break;
			}
		}
	}
	return found == 1;
}

static void factoryReset(SceneObject* o, Scene* s)
{
	MouserFactory* f = (MouserFactory*)o;
	const LvlExotic* d = f->data;
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
	Animator* as[4] = { &f->gearLeft, &f->gearRight, &f->conveyor, &f->hook };
	const char* names[4] = { d->gearLeftAnimation, d->gearRightAnimation, d->conveyorAnimation, d->hookAnimation };
	for (int i = 0; i < 4; i++) {
		animatorReset(as[i]);
		animatorSetAnim(as[i], animFind(as[i]->set, names[i]));
	}
	f->gearLeftRenderWidth = frameRight(&f->gearLeft);
	f->gearRightRenderWidth = frameRight(&f->gearRight);
	f->conveyorRenderWidth = frameRight(&f->conveyor);
	factoryComputeZone(f);
	f->hookAmount = (int)(((float)(f->conveyorRenderWidth * d->size) + d->hookDistanceIntoGearSprite * 2.0f) / d->spacing) + 1;
	f->totalSpawned = 0;
	f->progress = 0;
	f->dropTimer = sceneRandomFloat(s, "MouserFactory.Reset", d->dropDelay.min, d->dropDelay.max);
}

static void factoryTick(SceneObject* o, Scene* s, float dt)
{
	MouserFactory* f = (MouserFactory*)o;
	const LvlExotic* d = f->data;
	animatorTick(&f->gearLeft, dt);
	animatorTick(&f->gearRight, dt);
	animatorTick(&f->conveyor, dt);
	animatorTick(&f->hook, dt);
	f->progress += dt * (d->speed / d->spacing);
	if (f->progress >= 1) {
		f->progress -= 1;
		if (o->visibleOnScreen && d->mouserPool >= 0 && !factoryDoneSpawning(f) && f->spawnedCount < d->activeSpawnAmountMax &&
		    (sceneRandomDouble(s, "MouserFactory.Tick") < (double)d->spawnChance || factoryShouldForceSpawn(f, s))) {
			float num = f->hookPositionStartX + f->progress * d->spacing;
			Vec3 at = d->moveRight ? (Vec3){ num + d->mouserSpawnOffset[0], o->pos.y, o->pos.z + d->mouserSpawnOffset[1] }
			                       : (Vec3){ f->hookPositionBoundX - (num - f->hookPositionStartX) + d->mouserSpawnOffset[0],
			                                 o->pos.y, o->pos.z + d->mouserSpawnOffset[1] };
			Enemy* m = (Enemy*)sceneSpawnPooled(s, d->mouserPool, at);
			if (m && m->c.obj.kind == OBJ_ENEMY) {
				if (d->addMousersToCurrentWave && s->currentCameraBlock)
					camBlockAddToWave((CamBlock*)s->currentCameraBlock, &m->c.obj);
				enemySetupHooked(m, s, !d->moveRight, d->speed, d->mouserSpawnRenderPriority);
				if (f->spawnedCount < MOUSER_FACTORY_MAX)
					f->spawned[f->spawnedCount++] = m;
				f->totalSpawned++;
			}
		}
	}
	if (f->spawnedCount <= 0)
		return;
	f->dropTimer -= dt;
	if (f->dropTimer <= 0) {
		for (int i = 0; i < f->spawnedCount; i++)
			if (f->spawned[i] && f->spawned[i]->c.obj.active)
				enemyDropHooked(f->spawned[i], s);
		f->dropTimer = sceneRandomFloat(s, "MouserFactory.Tick", d->dropDelay.min, d->dropDelay.max);
		if (factoryShouldForceSpawn(f, s))
			f->dropTimer *= 0.5f;
	}
	for (int i = 0; i < f->spawnedCount; i++)
		if (!f->spawned[i] || !f->spawned[i]->c.obj.active) {
			memmove(&f->spawned[i], &f->spawned[i + 1], (size_t)(f->spawnedCount - i - 1) * sizeof(f->spawned[0]));
			f->spawnedCount--;
			break;
		}
}

static void factoryVisibility(SceneObject* o, Scene* s)
{
	MouserFactory* f = (MouserFactory*)o;
	o->visibleOnScreen = rectIntersects(f->visibilityZone, sceneScreenZone(s));
}

static const ObjectVT factoryVT = {
	.reset = factoryReset,
	.loseFocus = factoryReset,
	.tick = factoryTick,
	.updateVisibility = factoryVisibility,
};

void mouserFactoryInit(MouserFactory* f, const LvlExotic* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(f, 0, sizeof(*f));
	f->data = data;
	f->obj.vt = &factoryVT;
	f->obj.kind = OBJ_MOUSER_FACTORY;
	f->obj.name = obj->name;
	f->obj.startActive = f->obj.active = obj->startActive;
	f->obj.initialPos = f->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	f->obj.initialized = true;
	animatorInit(&f->gearLeft, set);
	animatorInit(&f->gearRight, set);
	animatorInit(&f->conveyor, set);
	animatorInit(&f->hook, set);
	f->gearLeft.audible = f->gearRight.audible = f->conveyor.audible = f->hook.audible = NULL; // (never told its audibility: always audible)
	sceneAdd(s, &f->obj);
}

// ---- SuperShredderFireLinkParticle ----

static void flpAnimName(const FireLinkParticle* p, const char* suffix, char* buf, size_t n)
{
	snprintf(buf, n, "Firelinkparticle%d%s", p->variant, suffix);
}
static bool flpAnimIs(const FireLinkParticle* p, const char* suffix)
{
	char buf[48];
	flpAnimName(p, suffix, buf, sizeof(buf));
	return p->anim.anim == animFind(p->anim.set, buf);
}
static void flpPlay(FireLinkParticle* p, const char* suffix)
{
	char buf[48];
	flpAnimName(p, suffix, buf, sizeof(buf));
	animatorPlay(&p->anim, buf, false, 1);
}

// SuperShredderFireLinkParticle.Reset: where it is, one of its three looks, starting
static void flpReset(SceneObject* o, Scene* s)
{
	FireLinkParticle* p = (FireLinkParticle*)o;
	animatorReset(&p->anim); // (AnimatedGameObject.Reset)
	p->start = p->end = o->pos;
	p->timer = 0;
	p->cloneIndex = -1;
	p->variant = sceneRandomInt(s, "SuperShredderFireLinkParticle.Reset", 1, 3);
	flpPlay(p, "Start");
}

static void flpTick(SceneObject* o, Scene* s, float dt)
{
	FireLinkParticle* p = (FireLinkParticle*)o;
	animatorTick(&p->anim, dt);
	if (p->anim.finished) {
		if (flpAnimIs(p, "End"))
			sceneSetActive(s, o, false);
		else if (flpAnimIs(p, "Start"))
			flpPlay(p, "");
	} else if (!flpAnimIs(p, "End") && 3.0f - p->timer <= 0.5f) {
		flpPlay(p, "End");
	}
	p->timer += dt;
	float t = p->timer / 3.0f;
	double k = t < 0 ? 0 : t > 1 ? 1 : t;
	o->pos = (Vec3){ (float)((p->end.x - p->start.x) * k + p->start.x), (float)((p->end.y - p->start.y) * k + p->start.y),
	                 (float)((p->end.z - p->start.z) * k + p->start.z) }; // (ParisMath.Lerp)
	sceneInvalidate(s, o);
}

void fireLinkParticleThrow(FireLinkParticle* p, Vec3 target)
{
	p->start = p->obj.pos;
	p->end = target;
}

// SuperShredderFireLinkParticle.Deactivate: it stops where it is and fades
void fireLinkParticleDeactivate(FireLinkParticle* p)
{
	if (!flpAnimIs(p, "End")) {
		p->start = p->end = p->obj.pos;
		char buf[48];
		flpAnimName(p, "End", buf, sizeof(buf));
		animatorSetAnim(&p->anim, animFind(p->anim.set, buf)); // (CurrentAnimationName)
	}
}

static const ObjectVT flpVT = { .reset = flpReset, .tick = flpTick };

void fireLinkParticleInit(FireLinkParticle* p, const LvlExotic* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(p, 0, sizeof(*p));
	p->data = data;
	p->obj.vt = &flpVT;
	p->obj.kind = OBJ_FIRE_LINK_PARTICLE;
	p->obj.name = obj->name;
	p->obj.startActive = p->obj.active = obj->startActive;
	p->obj.initialPos = p->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	p->obj.initialized = true;
	p->obj.pooled = (obj->flags & LVL_OBJ_POOLED) != 0;
	p->obj.disposed = p->obj.pooled;
	p->cloneIndex = -1;
	animatorInit(&p->anim, set);
	p->anim.audible = &p->obj.animAudible;
	if (!p->obj.pooled) // (a pooled one joins the scene when it's spawned)
		sceneAdd(s, &p->obj);
}

// ---- Held items ----

void heldItemHold(SceneObject* item, Scene* s, SceneObject* owner)
{
	item->link = owner; // (Link: from where its holder is now)
	item->linkPrevious = owner->pos;
	if (item->kind == OBJ_BREAKABLE) { // Breakable.HoldItem
		Breakable* b = (Breakable*)item;
		charSetBodyEnabled(&b->c, s, false);
		charChangeState(&b->c, s, BREAKABLE_HELD_BY_NPC);
	} else if (item->kind == OBJ_PICKUP) { // Pickup.HoldItem
		pickupHold((Pickup*)item);
	}
}

void heldItemThrow(SceneObject* item, Scene* s, Vec3 accel, Vec3 speed, Vec3 maxSpeed)
{
	item->link = NULL;
	if (item->kind == OBJ_BREAKABLE) { // Breakable.ThrowItem: it breaks where it lands
		Breakable* b = (Breakable*)item;
		charSetBodyEnabled(&b->c, s, true);
		b->c.displacementEnabled = true;
		b->c.accel = accel;
		b->c.speed = speed;
		b->c.maxSpeed = maxSpeed;
		b->destroyOnLanding = true;
		charChangeState(&b->c, s, BREAKABLE_IDLE);
	} else if (item->kind == OBJ_PICKUP) {
		pickupThrow((Pickup*)item, accel, speed, maxSpeed);
	}
}

// ---- LeatherheadFrogCoaster ----

enum { COASTER_WAITING, COASTER_ACTIVE };

static FrogCoaster* FC(const void* o) { return (FrogCoaster*)o; }

static void prepareNextDrop(FrogCoaster* f)
{
	f->dropIndex++;
	if (f->dropIndex < f->data->dropCount) {
		f->dropInfo = &f->data->drops[f->dropIndex];
		f->loopsUntilNextDrop = f->dropInfo->loopCountRequirement;
	} else {
		f->dropInfo = NULL;
	}
}

static void setAnim(FrogCoaster* f, const char* name) { animatorSetAnim(&f->c.anim, animFind(f->c.anim.set, name)); }

static float bossHPRatio(const struct Enemy* e)
{
	const Character* c = (const Character*)e;
	return c->maxHP > 0 ? (float)c->hp / (float)c->maxHP : 0;
}

static void stateWaiting(FrogCoaster* f, Scene* s, int step, float dt)
{
	Character* c = &f->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->localTimer = sceneRandomFloat(s, "LeatherheadFrogCoaster.StateWaiting", f->data->waitDuration.min,
		                                 f->data->waitDuration.max);
		setAnim(f, f->data->idleAnim);
		charResetSpeed(c);
		c->obj.pos = c->obj.initialPos;
		sceneInvalidate(s, &c->obj);
		animatorStop(&c->anim);
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0 && f->boss && ((Character*)f->boss)->obj.active)
			charChangeState(c, s, COASTER_ACTIVE);
		break;
	case STEP_DESTRUCTOR:
		animatorResume(&c->anim);
		break;
	}
}

static void stateActive(FrogCoaster* f, Scene* s, int step, float dt)
{
	Character* c = &f->c;
	const LvlExotic* d = f->data;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		scenePlaySound(s, "VO\\RollerCoaster");
		float h = c->obj.flipped ? -1.0f : 1.0f; // (Vector3.UnitX.InvertFacing)
		c->accel = (Vec3){ h * d->moveAcceleration, 0, 0 };
		c->speed = (Vec3){ h * d->moveStartSpeed, 0, 0 };
		c->maxSpeed = (Vec3){ h * d->moveMaxSpeed, 0, 0 };
		f->loopsUntilNextDrop--;
		f->shouldDropItem = false;
		const Character* bc = (const Character*)f->boss;
		if (f->loopsUntilNextDrop > 0 || !f->boss || !f->dropInfo || charIsDead(bc) ||
		    f->dropInfo->healthRatioRequirement < bossHPRatio(f->boss)) {
			setAnim(f, d->idleAnim);
		} else {
			setAnim(f, d->preThrowAnim);
			c->localTimer = charTimeToReachPosition(c->obj.pos.x, c->accel.x, c->speed.x, c->maxSpeed.x, f->throwPosition.x);
			f->shouldDropItem = true;
			// Its first anchor (global, its height added back), else above its frame; then the throw's height offset
			const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
			float vx, vy;
			if (fr->anchorCount > 0) {
				const TanmAnchor* an = &c->anim.set->anchors[fr->anchorFirst];
				vx = c->obj.pos.x + (c->obj.flipped ? -(float)an->x : (float)an->x);
				vy = (c->obj.pos.y - c->obj.pos.z) + (float)an->y + c->obj.pos.z;
			} else {
				vx = c->obj.pos.x;
				vy = c->obj.pos.y - (float)fr->rectH;
			}
			Vec3 at = { vx, c->obj.pos.y, c->obj.pos.z - (vy - c->obj.pos.y) };
			at.y += (float)d->throwHeightOffset;
			at.z += (float)d->throwHeightOffset;
			f->heldItem = sceneSpawnPooled(s, f->dropInfo->pool, at);
			if (f->heldItem)
				heldItemHold(f->heldItem, s, &c->obj);
		}
		f->wasVisible = false;
		break;
	}
	case STEP_TICK:
		c->localTimer -= dt;
		if (f->shouldDropItem && c->localTimer <= 0 && f->heldItem) {
			heldItemThrow(f->heldItem, s, (Vec3){ d->throwAcceleration[0], d->throwAcceleration[1], d->throwAcceleration[2] },
			              (Vec3){ d->throwSpeed[0], d->throwSpeed[1], d->throwSpeed[2] },
			              (Vec3){ d->throwMaxSpeed[0], d->throwMaxSpeed[1], d->throwMaxSpeed[2] });
			f->heldItem = NULL;
			setAnim(f, d->throwAnim);
			prepareNextDrop(f);
		}
		if (c->anim.anim == animFind(c->anim.set, d->throwAnim) && c->anim.finished)
			setAnim(f, d->postThrowAnim);
		if (c->obj.visibleOnScreen)
			f->wasVisible = true;
		else if (f->wasVisible)
			charChangeState(c, s, COASTER_WAITING);
		break;
	}
}

static void runState(Character* c, Scene* s, uint8_t st, int step, float dt)
{
	if (st == COASTER_WAITING)
		stateWaiting(FC(c), s, step, dt);
	else if (st == COASTER_ACTIVE)
		stateActive(FC(c), s, step, dt);
}

static bool cvtFalse(const Character* c) { (void)c; return false; }
static const char* idleAnim(const Character* c) { return FC(c)->data->idleAnim; }

static const CharacterVT coasterVT = {
	.runState = runState,
	.idleAnim = idleAnim,
	.isInStateKO = cvtFalse,
	.isInStateKnockdown = cvtFalse,
	.isInStateHurt = cvtFalse,
	.canWallSplat = cvtFalse,
	.canBeFrozen = cvtFalse,
	.canCurrentlyDoDamage = cvtFalse,
	.isInSynchronizedAttackAsVictim = cvtFalse,
	.canCurrentlyBeGrabbed = cvtFalse,
};

static void fcReset(SceneObject* o, Scene* s)
{
	FrogCoaster* f = FC(o);
	Character* c = &f->c;
	// GameObject2d, AnimatedGameObject, Actor2d
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = c->previousPos = o->initialPos;
	animatorReset(&c->anim);
	c->visible = true;
	o->flipped = !f->data->faceRightOnStart;
	charResetSpeed(c);
	c->col = (CollisionResult){ 0 };
	c->colIsStill = false;
	charSetBodyEnabled(c, s, o->startActive);
	c->displacementEnabled = true;
	// LeatherheadFrogCoaster.Reset: the scene's first boss, the traps' center
	f->loopsUntilNextDrop = 0;
	f->dropIndex = -1;
	f->dropInfo = NULL;
	f->heldItem = NULL;
	f->boss = NULL;
	for (int i = 0; i < s->objectCount && !f->boss; i++)
		if (s->objects[i]->kind == OBJ_ENEMY && enemyIsBoss((const struct Enemy*)s->objects[i]))
			f->boss = (struct Enemy*)s->objects[i];
	int n = 0;
	Vec3 sum = { 0, 0, 0 };
	for (int i = 0; i < s->objectCount; i++)
		if (s->objects[i]->kind == OBJ_LEATHERHEAD_TRAP) {
			sum.x += s->objects[i]->pos.x;
			sum.y += s->objects[i]->pos.y;
			sum.z += s->objects[i]->pos.z;
			n++;
		}
	if (n > 0) { // (Vector3 / float: times its inverse)
		float inv = 1.0f / (float)n;
		sum = (Vec3){ sum.x * inv, sum.y * inv, sum.z * inv };
	}
	f->throwPosition = sum;
	prepareNextDrop(f);
	c->collisionMask = 0; // (CollideWithTiles NONE too)
	charResetSpeed(c);
	charSetState(c, s, COASTER_WAITING);
}

static void fcTick(SceneObject* o, Scene* s, float dt)
{
	Character* c = &FC(o)->c;
	animatorTick(&c->anim, dt); // (AnimatedGameObject.Tick, then Actor2d's state)
	charRunState(c, s, STEP_TICK, dt);
}

static void fcPostTick(SceneObject* o, Scene* s, float dt)
{
	Character* c = &FC(o)->c;
	charRunState(c, s, STEP_POSTTICK, dt);
	charSyncBodyPosition(c);
}

static void fcVisibility(SceneObject* o, Scene* s) { charUpdateVisibility(&FC(o)->c, s); }

static const ObjectVT coasterObjVT = {
	.reset = fcReset,
	.tick = fcTick,
	.postTick = fcPostTick,
	.updateVisibility = fcVisibility,
};

void frogCoasterInit(FrogCoaster* f, const LvlExotic* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(f, 0, sizeof(*f));
	f->data = data;
	f->cls.maxHP = 1;
	f->cls.pushbackSpeedFactor = 1;
	f->cls.gravityAcceleration = gSettings.gravityAcceleration;
	f->cls.gravityMaxSpeed = gSettings.gravityMaxSpeed;
	Character* c = &f->c;
	c->obj.vt = &coasterObjVT;
	c->obj.kind = OBJ_FROG_COASTER;
	c->obj.name = obj->name;
	c->obj.startActive = obj->startActive;
	c->obj.initialPos = c->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	charInit(c, &coasterVT, &f->cls, set, s);
	c->canDoDamage = false;
	c->canBeHurt = false;
	sceneAdd(s, &c->obj);
}
