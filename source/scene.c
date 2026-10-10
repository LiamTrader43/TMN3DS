#include "scene.h"

#include <stdlib.h>
#include <string.h>

#include "breakable.h"
#include "character.h"

void sceneInit(Scene* s, StageCamera* camera, const CollisionMap* map, const AttackList* attacks)
{
	memset(s, 0, sizeof(*s));
	s->camera = camera;
	s->map = map;
	s->attacks = attacks;
	s->difficulty = 1;
}

void sceneFree(Scene* s)
{
	for (int i = 0; i < 256; i++)
		free(s->links[i]);
	memset(s->links, 0, sizeof(s->links));
}

void sceneAdd(Scene* s, SceneObject* o)
{
	if (s->objectCount >= SCENE_MAX_OBJECTS)
		return;
	o->index = s->objectCount;
	s->objects[s->objectCount++] = o;
	if (!s->started)
		s->level[s->levelCount++] = o;
	if (o->kind == OBJ_PLAYER && s->playerCount < SCENE_MAX_PLAYERS)
		s->players[s->playerCount++] = (struct Player*)o;
}

void sceneReset(Scene* s)
{
	// GameObjectLayer.Reset: spawned pool objects go back to their pools (Unspawn); every other object resets,
	// then post-resets, last to first; then the screen visibility.
	for (int i = s->objectCount - 1; i >= 0; i--) {
		SceneObject* o = s->objects[i];
		if (!o->pooled)
			continue;
		o->active = false;
		o->disposed = true;
		memmove(&s->objects[i], &s->objects[i + 1], (size_t)(s->objectCount - i - 1) * sizeof(SceneObject*));
		s->objectCount--;
	}
	for (int i = 0; i < s->objectCount; i++)
		s->objects[i]->index = i;
	for (int i = s->objectCount - 1; i >= 0; i--)
		if (s->objects[i]->vt->reset)
			s->objects[i]->vt->reset(s->objects[i], s);
	for (int i = s->objectCount - 1; i >= 0; i--)
		if (s->objects[i]->vt->postReset)
			s->objects[i]->vt->postReset(s->objects[i], s);
	for (int i = 0; i < s->objectCount; i++)
		if (s->objects[i]->vt->updateVisibility)
			s->objects[i]->vt->updateVisibility(s->objects[i], s);
	s->started = true;
}

SceneObject* sceneLevelObject(const Scene* s, int index)
{
	return index >= 0 && index < s->levelCount ? s->level[index] : NULL;
}

SceneObject* sceneSpawnPooled(Scene* s, int pool, Vec3 pos)
{
	if (pool < 0 || pool >= s->poolCount)
		return NULL;
	ScenePool* p = &s->pools[pool];
	SceneObject* o = NULL;
	for (int i = 0; i < p->count && !o; i++)
		if (p->objects[i]->disposed)
			o = p->objects[i];
	if (!o)
		return NULL; // (the game grows the pool; this stage's pools are big enough)
	sceneAdd(s, o);
	o->disposed = false;
	o->initialPos = pos;
	o->startActive = true;
	if (o->vt->reset)
		o->vt->reset(o, s);
	if (o->vt->postReset)
		o->vt->postReset(o, s);
	// JustSpawned
	if (o->vt->updateVisibility)
		o->vt->updateVisibility(o, s);
	return o;
}

// GameObjectLayer.ProcessRemoval: pooled objects that have gone inactive (and objects marked for removal)
// leave the scene's list.
static void processRemoval(Scene* s)
{
	bool removed = false;
	for (int i = s->objectCount - 1; i >= 0; i--) {
		SceneObject* o = s->objects[i];
		if (o->markForRemove || (o->pooled && !o->active && !o->keepFromPoolRemoval)) {
			if (o->pooled)
				o->disposed = true;
			memmove(&s->objects[i], &s->objects[i + 1], (size_t)(s->objectCount - i - 1) * sizeof(SceneObject*));
			s->objectCount--;
			removed = true;
		}
	}
	if (removed)
		for (int i = 0; i < s->objectCount; i++)
			s->objects[i]->index = i;
}

// ---- Random ----

uint32_t sceneRandomU32(Scene* s, const char* site)
{
	if (s->randomOverride)
		return s->randomOverride(s->randomCtx, site);
	return randomU32(&gRandom);
}

double sceneRandomDouble(Scene* s, const char* site) { return (double)sceneRandomU32(s, site) * 2.3283064365386963E-10; }

int sceneRandomInt(Scene* s, const char* site, int start, int end)
{
	if (start > end) {
		int t = start;
		start = end;
		end = t;
	}
	// Next(start, end + 1) through DoSampleInteger (end + 1 is never int.MaxValue here)
	return (int)(sceneRandomDouble(s, site) * (double)(end + 1 - start)) + start;
}

float sceneRandomFloat(Scene* s, const char* site, float start, float end)
{
	if (start > end) {
		float t = start;
		start = end;
		end = t;
	}
	return (float)sceneRandomDouble(s, site) * (end - start) + start;
}

// ---- Messages ----

void sceneLink(Scene* s, int message, SceneObject* o)
{
	if (message < 0 || message >= 256)
		return;
	if (s->linkCount[message] == s->linkCap[message]) {
		int cap = s->linkCap[message] ? s->linkCap[message] * 2 : 32;
		SceneObject** links = realloc(s->links[message], (size_t)cap * sizeof(SceneObject*));
		if (!links)
			return;
		s->links[message] = links;
		s->linkCap[message] = cap;
	}
	s->links[message][s->linkCount[message]++] = o;
}

void sceneSendTo(Scene* s, SceneObject* sender, SceneObject* recipient, int message, const void* param)
{
	if (recipient && recipient->initialized && recipient->vt->message)
		recipient->vt->message(recipient, s, sender, message, param);
}

void sceneBroadcast(Scene* s, SceneObject* sender, int message, const void* param)
{
	if (message < 0 || message >= 256)
		return;
	for (int i = s->linkCount[message] - 1; i >= 0; i--) {
		SceneObject* o = s->links[message][i];
		if (!o->disposed && o->vt->message)
			o->vt->message(o, s, sender, message, param);
	}
}

// ---- Collision manager (attack boxes) ----

void sceneInvalidate(Scene* s, SceneObject* o)
{
	for (int i = 0; i < s->invalidatedCount; i++)
		if (s->invalidated[i] == o)
			return;
	if (s->invalidatedCount < SCENE_MAX_OBJECTS)
		s->invalidated[s->invalidatedCount++] = o;
}

static void listAdd(SceneObject** list, int* count, SceneObject* o)
{
	for (int i = 0; i < *count; i++)
		if (list[i] == o)
			return;
	list[(*count)++] = o;
}

static void listRemove(SceneObject** list, int* count, SceneObject* o)
{
	for (int i = 0; i < *count; i++) {
		if (list[i] == o) {
			memmove(&list[i], &list[i + 1], (size_t)(*count - i - 1) * sizeof(*list));
			(*count)--;
			return;
		}
	}
}

static bool isCharacter(const SceneObject* o) { return o->kind == OBJ_PLAYER || o->kind == OBJ_ENEMY || o->kind == OBJ_BREAKABLE; }

// GetVulnerabilityBoxDefaultType / GetAttackBoxDefaultType for the characters ported.
static uint16_t vulnerabilityType(const SceneObject* o)
{
	return o->kind == OBJ_PLAYER ? COL_PLAYER : o->kind == OBJ_ENEMY ? COL_ENEMY : o->kind == OBJ_BREAKABLE ? COL_BREAKABLE : 0;
}

uint16_t enemyAttackBoxType(const Character* c);
uint16_t projectileAttackBoxType(const Character* c);
void projectileOnAttackOutcome(Character* c, Scene* s, const AttackResult* r);
const SceneObject* projectileIgnored(const Character* c);

static uint16_t attackType(const SceneObject* o)
{
	if (o->kind == OBJ_PLAYER)
		return COL_ENEMY | COL_BREAKABLE;
	if (o->kind == OBJ_ENEMY)
		return enemyAttackBoxType((const Character*)o);
	if (o->kind == OBJ_PROJECTILE)
		return projectileAttackBoxType((const Character*)o);
	if (o->kind == OBJ_BREAKABLE) {
		// Breakable.GetAttackBoxDefaultType
		int t = ((const Breakable*)o)->data->b.attackTargets;
		return t == ATTACK_TARGET_PLAYERS ? COL_PLAYER : t == ATTACK_TARGET_ENEMIES ? COL_ENEMY : (COL_PLAYER | COL_ENEMY);
	}
	return 0;
}

// CollisionManager.UpdateAttackCache
static void updateAttackCache(Scene* s)
{
	for (int i = 0; i < s->invalidatedCount; i++) {
		SceneObject* o = s->invalidated[i];
		bool disabled = sceneHasBody(o) && !((Character*)o)->bodyEnabled;
		uint16_t vt = vulnerabilityType(o);
		if (!o->active || disabled || vt == 0) {
			listRemove(s->defenderCache, &s->defenderCount, o);
			listRemove(s->enemyCache, &s->enemyCount, o);
			listRemove(s->friendlyCache, &s->friendlyCount, o);
		} else {
			listAdd(s->defenderCache, &s->defenderCount, o);
			if (vt & (COL_ENEMY | COL_BREAKABLE))
				listAdd(s->enemyCache, &s->enemyCount, o);
			if (vt & COL_PLAYER)
				listAdd(s->friendlyCache, &s->friendlyCount, o);
		}
		uint16_t at = attackType(o);
		if (!o->active || disabled || at == 0)
			listRemove(s->attackerCache, &s->attackerCount, o);
		else
			listAdd(s->attackerCache, &s->attackerCount, o);
	}
	s->invalidatedCount = 0;
}

// ParisMath.IntersectHitboxes
static bool intersectHitboxes(Rect a, float ya, Range da, Rect b, float yb, Range db)
{
	if (a.x < b.x + b.w && b.x < a.x + a.w) {
		float na = ya - (float)a.y, nb = yb - (float)b.y;
		if (na > nb - (float)b.h && nb > na - (float)a.h && rangeIntersects(da, db))
			return true;
	}
	return false;
}

static void doSingleAttackBox(Scene* s, Character* attacker, int boxIndex)
{
	Rect box = charAttackBox(attacker, boxIndex);
	if (rectIsEmpty(box))
		return;
	const DamageInfo* dmgRef = charAttackBoxDamage(attacker, boxIndex);
	if (!dmgRef)
		return;
	// The game passes the damage info by reference; a hit can't replace it mid-loop for the boxes ported.
	uint16_t type = attackType(&attacker->obj);
	SceneObject** list;
	int* count;
	if (type == (COL_ENEMY | COL_BREAKABLE)) {
		list = s->enemyCache;
		count = &s->enemyCount;
	} else if (type == COL_PLAYER) {
		list = s->friendlyCache;
		count = &s->friendlyCount;
	} else {
		list = s->defenderCache;
		count = &s->defenderCount;
	}
	int qx = box.x >> 8, qy = box.y >> 8; // Rectangle.Origin: the top-left corner
	int nx = (box.w >> 8) + 1, ny = (box.h >> 8) + 1;
	for (int i = 0; i < *count; i++) {
		SceneObject* vo = list[i];
		if (!isCharacter(vo))
			continue;
		Character* victim = (Character*)vo;
		int vx = (int)vo->pos.x >> 8, vy = (int)vo->pos.y >> 8;
		if ((vx > qx ? vx - qx : qx - vx) > nx || (vy > qy ? vy - qy : qy - vy) > ny)
			continue;
		int hits[16], nhits = 0;
		int vc = charVulnBoxCount(victim);
		for (int j = 0; j < vc && nhits < 16; j++) {
			if (vo == &attacker->obj || !attacker->obj.active || type == 0 ||
			    (attacker->obj.kind == OBJ_PROJECTILE && projectileIgnored(attacker) == vo))
				continue;
			uint16_t vt = vulnerabilityType(vo);
			if (!vo->active || vt == 0 || !(vt & type))
				continue;
			Rect vb = charVulnBox(victim, j, true);
			if (rectIsEmpty(vb))
				continue;
			if (intersectHitboxes(box, attacker->obj.pos.y, charAttackBoxDepth(attacker, boxIndex), vb, vo->pos.y,
			                      charVulnBoxDepth(victim)))
				hits[nhits++] = j;
		}
		if (nhits == 0)
			continue;
		// (ProcessAttackBoxCollisionsDetected only matters online.)
		DamageInfo dmg = *dmgRef;
		charFilterVulnerabilityHits(victim, &dmg, hits, nhits);
		for (int k = 0; k < nhits; k++) {
			if (hits[k] == -1)
				continue;
			const DamageInfo* d = charAttackBoxDamage(attacker, boxIndex);
			if (!d)
				d = &dmg;
			AttackResult r = charApplyAttack(victim, s, attacker, boxIndex, d, hits[k]);
			if (attacker->obj.kind == OBJ_PROJECTILE)
				projectileOnAttackOutcome(attacker, s, &r);
			else {
				charOnAttackOutcome(attacker, s, &r);
				if (attacker->cvt->onAttackOutcome)
					attacker->cvt->onAttackOutcome(attacker, s, &r);
			}
		}
	}
}

// CollisionManager.DoAttackBoxCollision
static void doAttackBoxCollision(Scene* s)
{
	updateAttackCache(s);
	for (int i = 0; i < s->attackerCount; i++) {
		SceneObject* o = s->attackerCache[i];
		if (!sceneHasBody(o))
			continue;
		Character* c = (Character*)o;
		int n = charAttackBoxCount(c);
		for (int j = 0; j < n; j++)
			doSingleAttackBox(s, c, j);
	}
}

// ---- Frame ----

void sceneTick(Scene* s, float dt)
{
	// Scene2d.TickFreezeFrame: the whole scene holds (objects only get their freeze-frame tick).
	s->frozeThisFrame = s->freezeFrameDuration > 0;
	if (s->freezeFrameDuration > 0) {
		s->freezeFrameDuration -= dt;
		for (int i = 0; i < s->objectCount; i++) {
			SceneObject* o = s->objects[i];
			if (o->active && o->vt->tickFreezeFrame)
				o->vt->tickFreezeFrame(o, s, dt);
		}
		return;
	}
	// GameObjectLayer.Tick: the objects that may tick this frame pre-tick, then tick.
	static SceneObject* toTick[SCENE_MAX_OBJECTS];
	int n = 0;
	for (int i = 0; i < s->objectCount; i++)
		if (s->objects[i]->active)
			toTick[n++] = s->objects[i];
	for (int i = 0; i < n; i++)
		if (toTick[i]->vt->preTick)
			toTick[i]->vt->preTick(toTick[i], s);
	for (int i = 0; i < n; i++)
		if (toTick[i]->vt->tick)
			toTick[i]->vt->tick(toTick[i], s, dt);
	// CollisionManager.Tick: every enabled body moves and collides.
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (sceneHasBody(o))
			charCollide((Character*)o, s, dt);
	}
	doAttackBoxCollision(s);
	// GameObjectLayer.PostTick, then screen visibility.
	processRemoval(s);
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->active && o->initialized && o->vt->postTick)
			o->vt->postTick(o, s, dt);
	}
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->active && o->vt->updateVisibility)
			o->vt->updateVisibility(o, s);
	}
}

// ---- Odds and ends ----

Rect sceneScreenZone(const Scene* s)
{
	return (Rect){ (int)s->camera->x, (int)s->camera->y, CAMERA_FRAME_W, CAMERA_FRAME_H };
}

static void clearCameraShake(Scene* s)
{
	s->shakeOffsetX = s->shakeOffsetY = 0;
	s->shakeTimer = 0;
}

void sceneCameraShake(Scene* s, float x, float y, float duration)
{
	if (duration > 0) {
		s->shakeTimer = duration;
		s->shakeX = x;
		s->shakeY = y;
		s->shakePerTickX = x / duration;
		s->shakePerTickY = y / duration;
		s->shakeOffsetX = x;
		s->shakeOffsetY = y;
	} else {
		clearCameraShake(s);
	}
}

void sceneUpdateCameraShake(Scene* s, float dt)
{
	if (s->shakeTimer <= 0) {
		clearCameraShake(s);
		return;
	}
	s->shakeTimer -= dt;
	if (s->shakeTimer > 0) {
		s->shakeX -= s->shakePerTickX * dt;
		s->shakeY -= s->shakePerTickY * dt;
		// new Rectangle(-x, -y, x * 2, y * 2).GetRandom()
		int rx = (int)(0.0f - s->shakeX), ry = (int)(0.0f - s->shakeY);
		int rw = (int)(s->shakeX * 2.0f), rh = (int)(s->shakeY * 2.0f);
		s->shakeOffsetX = (float)sceneRandomInt(s, "GameCamera2d.UpdateCameraShake", rx, rx + rw);
		s->shakeOffsetY = (float)sceneRandomInt(s, "GameCamera2d.UpdateCameraShake", ry, ry + rh);
	}
}

void sceneUpdateAnimVisibility(Scene* s, SceneObject* o, const Animator* a)
{
	if (!a->set || !s->camera)
		return;
	const TanmAnim* an = &a->set->anims[a->anim < 0 ? 0 : a->anim];
	float ax = o->pos.x, ay = o->pos.y - o->pos.z;
	int x = (int)ax, y = (int)ay, w = 20, h = 20;
	if (a->frame < (int)an->frameCount) {
		const TanmFrame* f = &a->set->frames[animatorFrame(a)];
		x = f->rectX, y = f->rectY, w = f->rectW, h = f->rectH;
		if (w > 0) {
			if (o->flipped)
				x = -w - x;
			x += (int)ax;
			y += (int)ay;
		}
	}
	int cx = (int)s->camera->x, cy = (int)s->camera->y;
	o->visibleOnScreen = !s->camera->forceReset && x < cx + CAMERA_FRAME_W && cx < x + w && y < cy + CAMERA_FRAME_H &&
	                     cy < y + h;
}

void scenePlaySound(Scene* s, const char* sound)
{
	(void)s;
	// AudioManager.PlaySound (the game's hook; the tests play none)
	if (gPlaySoundHook && sound && sound[0])
		gPlaySoundHook(sound);
}

void scenePlayMusic(Scene* s)
{
	if (gAudioHooks && s->music[0] && strcmp(gAudioHooks->currentMusic(), s->music) != 0)
		gAudioHooks->playMusic(s->music, s->musicIntro, true, false, 1);
}

int sceneHomingCandidates(Scene* s, const Character* attacker, Character** out, int max)
{
	int n = 0;
	if (attacker->obj.kind == OBJ_PLAYER) {
		for (int i = 0; i < s->objectCount && n < max; i++)
			if (s->objects[i]->kind == OBJ_ENEMY)
				out[n++] = (Character*)s->objects[i];
	} else {
		for (int i = 0; i < s->playerCount && n < max; i++)
			out[n++] = (Character*)s->players[i];
	}
	return n;
}

// ---- Bumper ----

static void bumperReset(SceneObject* o, Scene* s)
{
	Bumper* b = (Bumper*)o;
	o->active = o->startActive;
	o->pos = o->initialPos;
	sceneInvalidate(s, o);
	b->bodyEnabled = true;
}

static const ObjectVT bumperVT = { .reset = bumperReset };

void bumperInit(Bumper* b, Scene* s, const char* name, Vec3 pos, bool startActive, BodyBox box, int flags)
{
	memset(b, 0, sizeof(*b));
	b->obj.vt = &bumperVT;
	b->obj.kind = OBJ_BUMPER;
	b->obj.name = name;
	b->obj.initialPos = b->obj.pos = pos;
	b->obj.startActive = b->obj.active = startActive;
	b->obj.initialized = true;
	b->box = box;
	b->permitAirEnemies = flags & 1;
	b->disableRepulseOnX = (flags & 2) != 0;
	b->disableRepulseOnY = (flags & 4) != 0;
	b->permitProjectiles = (flags & 8) != 0;
	sceneAdd(s, &b->obj);
}
