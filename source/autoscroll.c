#include "autoscroll.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "breakable.h"
#include "camblock.h"
#include "character.h"
#include "enemy.h"
#include "hazard.h"
#include "particles.h"
#include "pickup.h"
#include "player.h"
#include "projectile.h"
#include "settings.h"

// ---- The scroll ----

// Vector3Displacement.UpdateSpeed: toward the max speed by the acceleration (straight to it without one).
static float updateSpeed(float dt, float speed, float accel, float maxSpeed)
{
	// (No deceleration override: the acceleration either way.)
	float n = speed < maxSpeed ? fabsf(accel) : -fabsf(accel);
	if (n != 0) {
		speed += n * dt;
		if ((n > 0 && speed > maxSpeed) || (n < 0 && speed < maxSpeed))
			speed = maxSpeed;
	} else {
		speed = maxSpeed;
	}
	return speed;
}

AutoScroll* sceneAutoScroll(const Scene* s)
{
	for (int i = 0; i < s->objectCount; i++)
		if (s->objects[i]->kind == OBJ_AUTOSCROLL)
			return (AutoScroll*)s->objects[i];
	return NULL;
}

// Character.CanAutoScroll: along with the scroll unless riding (or without a ride, for those that need one), when
// only a body lying on the ground goes along.
static bool charCanAutoScroll(const Character* c)
{
	if (c->canAutoScrollOverride >= 0)
		return c->canAutoScrollOverride != 0;
	if (c->vehicleType != VEHICLE_NONE || c->cls->ignoreAutoScrollWithoutVehicle)
		return c->cvt->isInStateKO(c) ? charIsOnGround(c) : false;
	return true;
}

// Character.AutoScrollSpeedFactor
static float charAutoScrollSpeedFactor(const Character* c)
{
	if (!c->cvt->isInStateKO(c) || !charIsOnGround(c))
		return gSettings.autoScrollActiveCharacterSpeedFactor;
	return gSettings.autoScrollDeadCharacterSpeedFactor;
}

// IAutoScrollObject: whether the object goes along with the scroll, may be dropped once it's left behind, and at
// what share of the scroll's speed. False for objects that aren't IAutoScrollObjects.
static bool autoScrollObject(const SceneObject* o, bool* can, bool* canDespawn, float* factor)
{
	switch (o->kind) {
	case OBJ_PLAYER: {
		// Player: while falling into a hole too, never while waiting to be revived; never dropped
		const Character* c = (const Character*)o;
		*can = (charCanAutoScroll(c) || c->state == PLAYER_STATE_FALL_IN_HOLE) && c->state != 63;
		*canDespawn = false;
		*factor = charAutoScrollSpeedFactor(c);
		return true;
	}
	case OBJ_ENEMY: {
		const Enemy* e = (const Enemy*)o;
		const Character* c = &e->c;
		*can = charCanAutoScroll(c);
		// FootMotorcycle: its slide too
		if (!*can && e->data->e.kind == ENEMY_FOOT_MOTORCYCLE)
			*can = c->state == 40;
		// Tenderizer: not once KO (its death drives it off on its own); Wingnut: never
		if (e->data->e.kind == ENEMY_TENDERIZER && c->state == 15)
			*can = false;
		if (e->data->e.kind == ENEMY_WINGNUT)
			*can = false;
		// EnemySpawn: dropped only once in combat (a Boss isn't one: Character's, CanAutoScroll); FootBlimp: never
		*canDespawn = *can && (!enemyHasSpawnFSM(e) || e->spawnState == SPAWN_COMBAT) && e->data->e.kind != ENEMY_FOOT_BLIMP &&
		              e->data->e.kind != ENEMY_WINGNUT;
		*factor = charAutoScrollSpeedFactor(c);
		return true;
	}
	case OBJ_BREAKABLE: {
		// Breakable: still while bumped, or while flying off after breaking
		const Breakable* b = (const Breakable*)o;
		const Character* c = &b->c;
		*can = charCanAutoScroll(c);
		*canDespawn = *can;
		const LvlBreakableFields* d = &b->data->b;
		if (c->state == BREAKABLE_BUMPED ||
		    ((d->deathHorizontalImpulse.speed != 0 || d->deathVerticalSpeed != 0) && (c->cvt->isInStateKO(c) || b->bumpCooldown > 0)))
			*factor = 0;
		else
			*factor = charAutoScrollSpeedFactor(c);
		return true;
	}
	case OBJ_HAZARD: {
		const Hazard* h = (const Hazard*)o;
		*can = !h->data->ignoreAutoScroll;
		*canDespawn = h->c.state != HAZARD_WAITING_FOR_TRIGGER;
		*factor = gSettings.autoScrollGroundHazardSpeedFactor;
		return true;
	}
	case OBJ_PROJECTILE: {
		const Projectile* p = (const Projectile*)o;
		int t = p->data->autoScrollType;
		*can = t != AUTOSCROLL_TYPE_NONE;
		*canDespawn = true;
		if (p->data->isThrowable) { // (Throwable: only once activated, not warning or waiting)
			int st = p->c.state;
			bool activated = st != THROWABLE_WARNING && st != THROWABLE_WAITING_FOR_ACTIVATION_DELAY && st != THROWABLE_WAITING_FOR_TRIGGER;
			*can = *can && activated;
			*canDespawn = activated;
		}
		*factor = t == AUTOSCROLL_TYPE_AIR_HAZARD ? gSettings.autoScrollAirHazardSpeedFactor
		        : t == AUTOSCROLL_TYPE_GROUND_HAZARD ? gSettings.autoScrollGroundHazardSpeedFactor : 0.0f;
		return true;
	}
	case OBJ_PICKUP: // Pickup: always along with the scroll, and dropped once left behind
		*can = true;
		*canDespawn = true;
		*factor = gSettings.autoScrollPickupScrollSpeedFactor;
		return true;
	case OBJ_PARTICLEFX: {
		*can = ((const ParticleFX*)o)->canAutoScroll;
		*canDespawn = true;
		*factor = gSettings.autoScrollParticleSpeedFactor;
		return true;
	}
	default:
		return false;
	}
}

// IAutoScrollObject.ApplyAutoScrollMotion: a body's passive speed (RigidBody.ApplyAutoScrollMotion: and the
// playfield's sides no longer hold it), a particle effect's systems'.
static void applyMotion(SceneObject* o, Vec3 speed)
{
	if (sceneHasBody(o)) {
		Character* c = (Character*)o;
		c->passiveSpeed = speed;
		c->collideWithBoundaryX = c->collideWithBoundaryY = false;
	} else if (o->kind == OBJ_PICKUP) {
		((Pickup*)o)->passiveSpeed = speed;
	} else if (o->kind == OBJ_PARTICLEFX) {
		ParticleFX* p = (ParticleFX*)o;
		for (int i = 0; i < p->systemCount; i++)
			p->systems[i].passiveSpeed = speed;
	}
}

// GameObject2d.Despawn (EnemySpawn's: inactive and despawning)
static void despawn(Scene* s, SceneObject* o)
{
	if (o->kind == OBJ_ENEMY)
		enemyDespawn((Enemy*)o, s);
	else
		sceneSetActive(s, o, false);
}

// ---- The backdrop (AutoScrollLayer, AutoScrollSprite) ----

#define GAME_RES_X 480.0f
#define GAME_RES_Y 270.0f

static float signf_(float v) { return (float)((v > 0) - (v < 0)); }

// Rectangle.Intersects
static bool rectsIntersect(Rect a, Rect b)
{
	return b.x < a.x + a.w && a.x < b.x + b.w && b.y < a.y + a.h && a.y < b.y + b.h;
}

// The layer's RepeatEnabled: repeating along a direction, with a spacing
static bool layerRepeatEnabled(const ScrollLayer* l)
{
	const LvlScrollLayer* li = l->info;
	return li->repeatEnabled && (li->repeatSpacing[0] != 0 || li->repeatSpacing[1] != 0) &&
	       (l->repeatDirection[0] != 0 || l->repeatDirection[1] != 0);
}

// AutoScrollSprite.Setup (AutoScrollLayer.SpawnSprite: an inactive one, or a new one)
static void layerSpawnSprite(ScrollLayer* l, float x, float y, const char* animation)
{
	ScrollSprite* sp = NULL;
	for (int i = 0; i < l->spriteCount && !sp; i++)
		if (!l->sprites[i].active)
			sp = &l->sprites[i];
	if (!sp) {
		if (l->spriteCount >= SCROLL_LAYER_MAX_SPRITES)
			return; // (more than the game ever has at once)
		sp = &l->sprites[l->spriteCount++];
		animatorInit(&sp->anim, l->set);
		sp->anim.audible = NULL;
	}
	sp->active = true;
	sp->pos[0] = x;
	sp->pos[1] = y;
	animatorSetAnim(&sp->anim, animFind(l->set, animation)); // (TryGetAnimationByName, CurrentAnimationID)
}

// AutoScrollLayer.SpawnSpriteArea: sprites over an area, from its corner along the repeat direction (the first
// row or column of a transition gets the transition's animation)
static void layerSpawnSpriteArea(ScrollLayer* l, float ox, float oy, float sizeX, float sizeY)
{
	if (!l->repeatActive && !l->transitionActive)
		return;
	const LvlScrollLayer* li = l->info;
	float spX = fabsf(li->repeatSpacing[0]), spY = fabsf(li->repeatSpacing[1]);
	float dirX = l->repeatDirection[0], dirY = l->repeatDirection[1];
	float rowX = ox, rowY = oy;
	float num = sizeY;
	bool vertical = l->transitionActive && li->transitionAxis == TRANSITION_AXIS_VERTICAL;
	while (num > 0) {
		float px = rowX, py = rowY;
		float num2 = sizeX;
		bool horizontal = l->transitionActive && li->transitionAxis == TRANSITION_AXIS_HORIZONTAL;
		while (num2 > 0) {
			if (horizontal || vertical || l->repeatActive)
				layerSpawnSprite(l, px, py, (horizontal || vertical) ? l->transitionAnimation : l->animation);
			if (dirX == 0 || spX == 0)
				break;
			px += signf_(dirX) * spX;
			num2 -= spX;
			horizontal = false;
		}
		if (l->repeatDirection[1] == 0 || spY == 0)
			break;
		rowY += signf_(dirY) * spY;
		num -= spY;
		vertical = false;
	}
	l->transitionActive = false;
}

// AutoScrollLayer.SetupInitialScroll: the layer laid out afresh from its initial position
static void layerSetupInitialScroll(ScrollLayer* l)
{
	if (!l->visible || !l->set)
		return;
	const LvlScrollLayer* li = l->info;
	l->pos[0] = l->initialPos[0];
	l->pos[1] = l->initialPos[1];
	float dirX = l->repeatDirection[0], dirY = l->repeatDirection[1];
	float spX = fabsf(li->repeatSpacing[0]), spY = fabsf(li->repeatSpacing[1]);
	float vx = (float)(-(int)signf_(dirX) * (!(dirX < 0) ? 1 : 2)) * spX;
	float vy = (float)(-(int)signf_(dirY) * (!(dirY < 0) ? 1 : 2)) * spY;
	float x = l->pos[0] + l->spawnOffset[0] + vx, y = l->pos[1] + l->spawnOffset[1] + vy;
	l->transitionActive = l->transitionAnimation[0] != 0;
	l->spriteCount = 0; // (its sprites dropped)
	if (!layerRepeatEnabled(l))
		layerSpawnSprite(l, x, y, l->animation);
	else
		layerSpawnSpriteArea(l, x, y, l->repeatLength[0], l->repeatLength[1]);
	l->lastSpawnPos[0] = x;
	l->lastSpawnPos[1] = y;
}

// AutoScrollLayer.Reset
static void layerReset(ScrollLayer* l, const AutoScroll* a)
{
	const LvlScrollLayer* li = l->info;
	l->visible = li->visible;
	l->repeatActive = li->repeatEnabled;
	l->repeatDirection[0] = li->repeatDirection[0];
	l->repeatDirection[1] = li->repeatDirection[1];
	l->animation = li->animation;
	l->transitionAnimation = li->transitionAnimation;
	int sx = (int)li->repeatSpacing[0], sy = (int)li->repeatSpacing[1];
	l->repeatLength[0] = (float)(((int)(GAME_RES_X + li->repeatSpacing[0] - 1.0f) / (sx > 1 ? sx : 1) + 1) * sx);
	l->repeatLength[1] = (float)(((int)(GAME_RES_Y + li->repeatSpacing[1] - 1.0f) / (sy > 1 ? sy : 1) + 1) * sy);
	l->spawnOffset[0] = li->offset[0];
	l->spawnOffset[1] = li->offset[1];
	l->initialPos[0] = a->pos.x * li->parallaxFactor[0];
	l->initialPos[1] = a->pos.y * li->parallaxFactor[1];
	layerSetupInitialScroll(l);
}

// AutoScrollLayer.SpawnIncomingSprites: the next column (or row) whenever the layer has scrolled a spacing on
static void layerSpawnIncomingSprites(ScrollLayer* l)
{
	if (!layerRepeatEnabled(l))
		return;
	const LvlScrollLayer* li = l->info;
	float spX = li->repeatSpacing[0], spY = li->repeatSpacing[1];
	if (l->repeatDirection[0] > 0) {
		while (l->pos[0] - l->lastSpawnPos[0] >= spX) {
			layerSpawnSpriteArea(l, l->lastSpawnPos[0] + l->repeatLength[0], l->lastSpawnPos[1], spX, l->repeatLength[1]);
			l->lastSpawnPos[0] += spX;
		}
	} else if (l->repeatDirection[0] < 0) {
		while (l->lastSpawnPos[0] - l->pos[0] >= spX) {
			layerSpawnSpriteArea(l, l->lastSpawnPos[0] - l->repeatLength[0], l->lastSpawnPos[1], spX, l->repeatLength[1]);
			l->lastSpawnPos[0] -= spX;
		}
	}
	if (l->repeatDirection[1] > 0) {
		while (l->pos[1] - l->lastSpawnPos[1] >= spY) {
			layerSpawnSpriteArea(l, l->lastSpawnPos[0], l->lastSpawnPos[1] + l->repeatLength[1], l->repeatLength[0], spY * 2.0f);
			l->lastSpawnPos[1] += spY;
		}
	} else if (l->repeatDirection[1] < 0) {
		while (l->lastSpawnPos[1] - l->pos[1] >= spY) {
			layerSpawnSpriteArea(l, l->lastSpawnPos[0], l->lastSpawnPos[1] - l->repeatLength[1], l->repeatLength[0], spY);
			l->lastSpawnPos[1] -= spY;
		}
	}
}

// A sprite's frame rect (GetCurrentFrameRect, not global) at its position
static Rect spriteRect(const ScrollSprite* sp)
{
	const TanmFrame* f = &sp->anim.set->frames[animatorFrame(&sp->anim)];
	return (Rect){ f->rectX + (int)sp->pos[0], f->rectY + (int)sp->pos[1], f->rectW, f->rectH };
}

// AutoScrollLayer.Tick: on by the scroll (times its parallax factor); sprites gone past the screen are dropped
static void layerTick(ScrollLayer* l, const AutoScroll* a, float dt)
{
	if (!l->set)
		return;
	const LvlScrollLayer* li = l->info;
	Rect zone = { (int)l->pos[0], (int)l->pos[1], (int)GAME_RES_X, (int)GAME_RES_Y }; // ParallaxScreenZone
	l->pos[0] += a->speed.x * li->parallaxFactor[0] * dt;
	l->pos[1] += a->speed.y * li->parallaxFactor[1] * dt;
	bool repeat = layerRepeatEnabled(l);
	for (int i = 0; i < l->spriteCount; i++) {
		ScrollSprite* sp = &l->sprites[i];
		if (!sp->active)
			continue;
		animatorTick(&sp->anim, dt);
		Rect r = spriteRect(sp);
		if (rectsIntersect(zone, r))
			continue;
		if (!repeat)
			sp->active = false;
		else if ((l->repeatDirection[0] > 0 && r.x + r.w < zone.x) || (l->repeatDirection[0] < 0 && zone.x + zone.w < r.x) ||
		         (l->repeatDirection[1] > 0 && r.y + r.h < zone.y) || (l->repeatDirection[1] < 0 && zone.y + zone.h < r.y))
			sp->active = false;
	}
	layerSpawnIncomingSprites(l);
}

void autoScrollLoadLayers(AutoScroll* a, const AnimSet* (*load)(const char* path))
{
	for (int i = 0; i < a->layerCount; i++)
		a->layers[i].set = a->layers[i].info->animSet[0] ? load(a->layers[i].info->animSet) : NULL;
	for (int i = 0; i < a->layerCount; i++)
		layerReset(&a->layers[i], a);
}

int autoScrollSprites(const AutoScroll* a, ScrollSpriteDraw* out, int max)
{
	int n = 0;
	for (int i = 0; i < a->layerCount; i++) {
		const ScrollLayer* l = &a->layers[i];
		if (!l->visible || !l->set)
			continue;
		for (int k = 0; k < l->spriteCount && n < max; k++) {
			const ScrollSprite* sp = &l->sprites[k];
			if (!sp->active)
				continue;
			// AutoScrollSprite.Render: (Position - Layer.Position) floored, from the controller's position
			out[n++] = (ScrollSpriteDraw){ l->set, animatorFrame(&sp->anim), floorf(sp->pos[0] - l->pos[0]) + a->obj.pos.x,
			                               floorf(sp->pos[1] - l->pos[1]) + a->obj.pos.y, l->info->priority };
		}
	}
	return n;
}

static void asReset(SceneObject* o, Scene* s)
{
	(void)s;
	AutoScroll* a = (AutoScroll*)o;
	const LvlAutoScroll* d = a->data;
	o->active = o->startActive;
	o->pos = o->initialPos;
	a->pos = (Vec3){ 0, 0, 0 };
	a->accel = (Vec3){ d->initialAcceleration[0], d->initialAcceleration[1], d->initialAcceleration[2] };
	a->speed = (Vec3){ d->initialSpeed[0], d->initialSpeed[1], d->initialSpeed[2] };
	a->maxSpeed = (Vec3){ d->initialMaxSpeed[0], d->initialMaxSpeed[1], d->initialMaxSpeed[2] };
	for (int i = 0; i < s->objectCount; i++)
		s->objects[i]->scrollEncountered = false;
	// (the stage's rides hover boards: things may be placed over its pits)
	for (int i = 0; i < s->objectCount; i++)
		if (s->objects[i]->kind == OBJ_VEHICLE_SPAWNER) {
			int t = ((const VehicleSpawner*)s->objects[i])->data->vehicleStartingType;
			if (t == VEHICLE_HOVER_CHEAPSKATE_FOOT || t == VEHICLE_HOVER_CHEAPSKATE_PLAYER)
				s->allowSpawningOverPits = true;
			break;
		}
	for (int i = 0; i < a->layerCount; i++)
		layerReset(&a->layers[i], a);
}

Vec3 autoScrollEffectiveSpeed(const AutoScroll* a, float factor)
{
	return (Vec3){ -a->speed.x * factor, -a->speed.y * factor, -a->speed.z * factor };
}

// AutoScrollController.ProcessMessage(114) from a RoomExit: its RoomExitSound (the elevators' stop), and with
// StopAutoScroll the scroll slowing to a stop (max speed 0, its acceleration the speed's direction, positive, times
// DecelerateAutoScroll)
void autoScrollOnRoomExit(AutoScroll* a, const LvlRoomExit* x, Scene* s)
{
	scenePlaySound(s, a->data->roomExitSound);
	if (!x->stopAutoScroll)
		return;
	a->maxSpeed = (Vec3){ 0, 0, 0 };
	Vec3 v = a->speed;
	if (v.x != 0 || v.y != 0 || v.z != 0) { // (NormalizedOrZero: Vector3.Normalize)
		float k = 1.0f / (float)sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
		v = (Vec3){ v.x * k, v.y * k, v.z * k };
	}
	float d = x->decelerateAutoScroll;
	a->accel = (Vec3){ fabsf(v.x) * d, fabsf(v.y) * d, fabsf(v.z) * d };
}

// AutoScrollController.Tick
static void asTick(SceneObject* o, Scene* s, float dt)
{
	AutoScroll* a = (AutoScroll*)o;
	// Vector3Displacement.Tick
	a->speed.x = updateSpeed(dt, a->speed.x, a->accel.x, a->maxSpeed.x);
	a->speed.y = updateSpeed(dt, a->speed.y, a->accel.y, a->maxSpeed.y);
	a->speed.z = updateSpeed(dt, a->speed.z, a->accel.z, a->maxSpeed.z);
	if (a->speed.x != 0 || a->speed.y != 0 || a->speed.z != 0) {
		a->pos.x += a->speed.x * dt;
		a->pos.y += a->speed.y * dt;
		a->pos.z += a->speed.z * dt;
	}
	for (int i = 0; i < a->layerCount; i++) // (its layers, the backdrop: drawing only)
		layerTick(&a->layers[i], a, dt);
	if (!a->data->canApplyPassiveSpeed)
		return;
	const float halfW = CAMERA_FRAME_W / 2.0f, halfH = CAMERA_FRAME_H / 2.0f;
	Vec3 max = a->maxSpeed;
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* g = s->objects[i];
		if (!g->active) {
			g->scrollEncountered = false;
			continue;
		}
		if (g->visibleOnScreen)
			g->scrollEncountered = true;
		bool can, canDespawn;
		float factor;
		if (!autoScrollObject(g, &can, &canDespawn, &factor))
			continue;
		if (can) // GetEffectiveScrollSpeed
			applyMotion(g, (Vec3){ -a->speed.x * factor, -a->speed.y * factor, -a->speed.z * factor });
		if (!canDespawn)
			continue;
		// Left behind: past the screen's edge by the despawn border on the side the scroll leaves (the game compares
		// the vertical with the horizontal speed's sign)
		float vx = (g->pos.x - s->camera->x) - halfW, vy = (g->pos.y - s->camera->y) - halfH;
		float border = gSettings.autoScrollDespawnBorder;
		int smx = (max.x > 0) - (max.x < 0);
		if (g->scrollEncountered && !g->visibleOnScreen &&
		    ((fabsf(vx) >= halfW + border && ((vx > 0) - (vx < 0)) == -smx && max.x != 0) ||
		     (fabsf(vy) >= halfH + border && ((vy > 0) - (vy < 0)) == -smx && max.y != 0))) {
			despawn(s, g);
		}
	}
}

static const ObjectVT asVT = { .reset = asReset, .tick = asTick };

void autoScrollInit(AutoScroll* a, const LvlAutoScroll* data, const LvlObject* obj, Scene* s)
{
	memset(a, 0, sizeof(*a));
	a->data = data;
	a->obj.vt = &asVT;
	a->obj.kind = OBJ_AUTOSCROLL;
	a->obj.name = obj->name;
	a->obj.startActive = obj->startActive;
	a->obj.initialPos = a->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	a->obj.initialized = true;
	a->layerCount = data->layerCount < AUTOSCROLL_MAX_LAYERS ? data->layerCount : AUTOSCROLL_MAX_LAYERS;
	for (int i = 0; i < a->layerCount; i++) {
		a->layers[i].info = &data->layers[i];
		a->layers[i].animation = a->layers[i].transitionAnimation = "";
	}
	sceneAdd(s, &a->obj);
}

// ---- CameraBlockSequencer ----

// CameraBlockSequencer.Reset. (Its ResetWaveInfos moves each block's wave objects where the first block is, and
// those that come from the scrolling edge to just past it, once: the level export is the scene after that, so the
// level file has them there already.)
static void seqReset(SceneObject* o, Scene* s)
{
	Sequencer* q = (Sequencer*)o;
	o->active = o->startActive;
	o->pos = o->initialPos;
	for (int i = 0; i < q->blockCount; i++) {
		q->blocks[i]->obj.startActive = false;
		sceneSetActive(s, &q->blocks[i]->obj, false);
	}
}

// CameraBlockSequencer.PostReset: every block where the first one is
static void seqPostReset(SceneObject* o, Scene* s)
{
	(void)s;
	Sequencer* q = (Sequencer*)o;
	if (q->blockCount == 0)
		return;
	Vec3 at = q->blocks[0]->obj.initialPos;
	for (int i = 0; i < q->blockCount; i++)
		q->blocks[i]->obj.initialPos = q->blocks[i]->obj.pos = at;
}

// CameraBlockSequencer.PostTick: each block in turn, activated once the ones before it are done
static void seqPostTick(SceneObject* o, Scene* s, float dt)
{
	(void)dt;
	Sequencer* q = (Sequencer*)o;
	q->currentBlock = 0;
	for (int i = 0; i < q->blockCount; i++) {
		CamBlock* b = q->blocks[i];
		if (b->obj.active) {
			if (!camBlockDone(b))
				break;
		} else {
			sceneSetActive(s, &b->obj, true);
			break;
		}
		q->currentBlock++;
	}
}

static const ObjectVT seqVT = { .reset = seqReset, .postReset = seqPostReset, .postTick = seqPostTick };

void sequencerInit(Sequencer* q, const LvlSequencer* data, const LvlObject* obj, Scene* s)
{
	memset(q, 0, sizeof(*q));
	q->data = data;
	q->obj.vt = &seqVT;
	q->obj.kind = OBJ_SEQUENCER;
	q->obj.name = obj->name;
	q->obj.startActive = obj->startActive;
	q->obj.initialPos = q->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	q->obj.initialized = true;
	sceneAdd(s, &q->obj);
}

void sequencerSetup(Sequencer* q, Scene* s)
{
	const int32_t* list = &q->data->camBlock0;
	q->blockCount = 0;
	for (int i = 0; i < q->data->camBlockCount && i < SEQUENCER_MAX_BLOCKS; i++) {
		SceneObject* o = sceneLevelObject(s, list[i]);
		if (o && o->kind == OBJ_CAMBLOCK)
			q->blocks[q->blockCount++] = (CamBlock*)o;
	}
	for (int i = 0; i < q->blockCount; i++) {
		q->blocks[i]->obj.startActive = false;
		sceneSetActive(s, &q->blocks[i]->obj, false);
	}
}

// ---- AutoScrollArrangement ----

// AutoScrollController.ApplyArrangement: the scroll's new speed (its layers' changes and color flash: drawing)
static void applyArrangement(Arrangement* r, Scene* s)
{
	AutoScroll* a = sceneAutoScroll(s);
	if (!a)
		return;
	if (r->data->colorFlashEnabled) // (the foreground overlay's flash)
		colorOverlayStartFlash(&s->foregroundOverlay, r->data->colorFlashStartColor, r->data->colorFlashEndColor,
		                       r->data->colorFlashColorBlendDuration, r->data->colorFlashAlpha, r->data->colorFlashTotalDuration);
	// Its layers' changes, by name
	for (int i = 0; i < a->layerCount; i++) {
		ScrollLayer* l = &a->layers[i];
		for (int k = 0; k < r->data->layerChangeCount && k < ARRANGEMENT_MAX_LAYER_CHANGES; k++) {
			const LvlLayerChange* ch = &r->data->layerChanges[k];
			if (strcmp(ch->name, l->info->name) != 0)
				continue;
			bool setup = (!l->visible && ch->visible) || ch->offsetChange || ch->repeatDirectionChange;
			l->visible = ch->visible;
			if (ch->offsetChange) {
				l->initialPos[0] = a->pos.x * l->info->parallaxFactor[0];
				l->initialPos[1] = a->pos.y * l->info->parallaxFactor[1];
				l->spawnOffset[0] = ch->offset[0];
				l->spawnOffset[1] = ch->offset[1];
			}
			if (ch->repeatDirectionChange) {
				l->repeatDirection[0] = ch->repeatDirection[0];
				l->repeatDirection[1] = ch->repeatDirection[1];
			}
			if (ch->animation[0])
				l->animation = ch->animation;
			if (ch->transitionAnimation[0]) {
				l->transitionActive = true;
				l->transitionAnimation = ch->transitionAnimation;
			}
			if (setup)
				layerSetupInitialScroll(l);
			l->repeatActive = ch->repeatActive;
			if (ch->animationForceImmediately && l->set) // ApplyAnimationImmediately
				for (int j = 0; j < l->spriteCount; j++)
					if (l->sprites[j].active)
						animatorSetAnim(&l->sprites[j].anim, animFind(l->set, l->animation));
		}
	}
	a->maxSpeed = (Vec3){ r->data->maxSpeed[0], r->data->maxSpeed[1], 0 };
	a->accel = (Vec3){ r->data->acceleration[0], r->data->acceleration[1], 0 };
}

static void arrSwitchState(Arrangement* r, Scene* s, uint8_t st)
{
	r->state = st;
	r->stateTimer = 0;
	// (No arrangement on these stages fades the camera.)
	if (st == ARRANGEMENT_POST_WAIT && !r->data->cameraFadeEnabled)
		applyArrangement(r, s);
	else if (st == ARRANGEMENT_FADED_OUT)
		applyArrangement(r, s);
}

static void arrReset(SceneObject* o, Scene* s)
{
	Arrangement* r = (Arrangement*)o;
	o->active = o->startActive;
	o->pos = o->initialPos;
	arrSwitchState(r, s, ARRANGEMENT_WAIT_FOR_ACTIVATION);
}

static void arrTick(SceneObject* o, Scene* s, float dt)
{
	Arrangement* r = (Arrangement*)o;
	switch (r->state) {
	case ARRANGEMENT_WAIT_FOR_ACTIVATION:
		arrSwitchState(r, s, r->data->cameraFadeEnabled ? ARRANGEMENT_FADING_OUT : ARRANGEMENT_POST_WAIT);
		break;
	case ARRANGEMENT_POST_WAIT:
		r->stateTimer += dt;
		if (r->stateTimer >= r->data->postWaitDuration)
			sceneSetActive(s, o, false);
		break;
	default:
		break;
	}
}

static const ObjectVT arrVT = { .reset = arrReset, .tick = arrTick };

void arrangementInit(Arrangement* r, const LvlArrangement* data, const LvlObject* obj, Scene* s)
{
	memset(r, 0, sizeof(*r));
	r->data = data;
	r->obj.vt = &arrVT;
	r->obj.kind = OBJ_ARRANGEMENT;
	r->obj.name = obj->name;
	r->obj.startActive = obj->startActive;
	r->obj.initialPos = r->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	r->obj.initialized = true;
	sceneAdd(s, &r->obj);
}

// ---- VehicleSpawner ----

static void vsReset(SceneObject* o, Scene* s)
{
	o->active = o->startActive;
	o->pos = o->initialPos;
	// (A hover board stage: nothing's drawn inside the pits it rides over)
	if (((VehicleSpawner*)o)->data->vehicleStartingType == VEHICLE_HOVER_CHEAPSKATE_PLAYER)
		s->disablePitRendering = true;
}

static void vsMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	(void)s;
	(void)sender;
	if (message != MSG_PLAYER_SPAWNED || !param)
		return;
	playerSetVehicle((Player*)param, (uint8_t)((VehicleSpawner*)o)->data->vehicleStartingType);
}

static const ObjectVT vsVT = { .reset = vsReset, .message = vsMessage };

void vehicleSpawnerInit(VehicleSpawner* v, const LvlVehicleSpawner* data, const LvlObject* obj, Scene* s)
{
	memset(v, 0, sizeof(*v));
	v->data = data;
	v->obj.vt = &vsVT;
	v->obj.kind = OBJ_VEHICLE_SPAWNER;
	v->obj.name = obj->name;
	v->obj.startActive = obj->startActive;
	v->obj.initialPos = v->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	v->obj.initialized = true;
	sceneAdd(s, &v->obj);
	sceneLink(s, MSG_PLAYER_SPAWNED, &v->obj);
}

// CameraBlockSequencer.GetLevelProgression
float sequencerLevelProgression(const SceneObject* o)
{
	const Sequencer* q = (const Sequencer*)o;
	return q->blockCount > 0 ? (float)q->currentBlock / (float)q->blockCount : 0.0f;
}
