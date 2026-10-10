#include "camblock.h"

#include <stdlib.h>
#include <string.h>

#include "enemy.h"
#include "breakable.h"
#include "projectile.h"
#include "spawner.h"

// WaveDifficulty for the number of players (CameraBlockTrigger.GetCurrentDifficulty).
static int currentDifficulty(const Scene* s)
{
	int n = s->playerCount;
	return n <= 1 ? 1 : n <= 3 ? 2 : 4;
}

void sceneSetActive(Scene* s, SceneObject* o, bool active)
{
	if (o->kind == OBJ_ENEMY) {
		enemySetActive((Enemy*)o, s, active);
		return;
	}
	if (o->kind == OBJ_PROJECTILE || o->kind == OBJ_BREAKABLE) // Actor2d: the body follows
		charSetBodyEnabled((Character*)o, s, active);
	sceneInvalidate(s, o);
	o->active = active;
}

static void objReset(Scene* s, SceneObject* o)
{
	if (o->vt && o->vt->reset)
		o->vt->reset(o, s);
}

static void objPostReset(Scene* s, SceneObject* o)
{
	if (o->vt && o->vt->postReset)
		o->vt->postReset(o, s);
}

static const LvlGroup* group(const CamBlock* b, int index)
{
	return index >= 0 && index < b->groups->groupCount ? &b->groups->groups[index] : NULL;
}

static SceneObject* member(const CamBlock* b, Scene* s, const LvlGroup* g, int i)
{
	return sceneLevelObject(s, b->groups->members[g->firstMember + i]);
}

// ICameraBlockWaveObject: whether an object still holds the wave up.
static bool shouldCountWaveObject(const SceneObject* o)
{
	if (!o)
		return false;
	if (o->kind == OBJ_ENEMY)
		return o->active && ((const Enemy*)o)->isActiveInWave; // (CanBlockCameraWhenInactive: spawn coordinators only)
	if (o->kind == OBJ_PROJECTILE)
		return o->active && projectileIsBlockingWave((const Projectile*)o);
	if (o->kind == OBJ_BREAKABLE)
		return o->active && breakableIsBlockingWave((const Breakable*)o);
	if (o->kind == OBJ_SPAWNER)
		return o->active && !((const AnimatedSpawner*)o)->hasSpawned;
	if ((o->kind == OBJ_OTHER || o->kind == OBJ_CUTSCENE) && o->vt && ((const WaveProxy*)o)->isWaveObject)
		return o->active && ((const WaveProxy*)o)->blocking;
	return false;
}

bool camBlockDone(const CamBlock* b) { return b->state == CAMBLOCK_DONE && !b->data->neverUnlockCamera; }

static void changeState(CamBlock* b, Scene* s, uint8_t st);

static int getNextWaveIndex(const CamBlock* b)
{
	int i = b->currentWaveIndex;
	for (i++; i < b->data->waveCount; i++)
		if (((b->waves[i].availableDifficulty & b->difficulty) || b->waves[i].startActive) && !b->disabled[i])
			break;
	return i;
}

static const LvlWave* currentWave(const CamBlock* b)
{
	if (b->data->introWave >= 0 && !b->hasPlayedIntroWave)
		return NULL; // (no intro waves on this stage)
	if (b->currentWaveIndex < 0 || b->currentWaveIndex >= b->data->waveCount)
		return NULL;
	return &b->waves[b->currentWaveIndex];
}

static void cleanupWave(CamBlock* b)
{
	for (int i = b->contentCount - 1; i >= 0; i--) {
		if (!shouldCountWaveObject(b->content[i])) {
			memmove(&b->content[i], &b->content[i + 1], (size_t)(b->contentCount - i - 1) * sizeof(SceneObject*));
			b->contentCount--;
		}
	}
	b->forceDelayNextWave = false;
}

static bool shouldWaveForceDelayNext(const CamBlock* b, Scene* s, const LvlWave* w)
{
	const LvlGroup* g = group(b, w->group);
	if (!g)
		return false;
	for (int i = 0; i < g->memberCount; i++)
		if (shouldCountWaveObject(member(b, s, g, i)))
			return false;
	return true;
}

static bool internalStartWave(CamBlock* b, Scene* s)
{
	cleanupWave(b);
	const LvlWave* w = currentWave(b);
	if (!w)
		return false;
	const LvlGroup* g = group(b, w->group);
	if (g) {
		if (!b->duplicate[b->currentWaveIndex]) {
			SceneObject* toPostReset[CAMBLOCK_MAX_CONTENT];
			int n = 0;
			for (int i = 0; i < g->memberCount; i++) {
				SceneObject* o = member(b, s, g, i);
				if (!o)
					continue;
				if (b->contentCount < CAMBLOCK_MAX_CONTENT)
					b->content[b->contentCount++] = o;
				if (!w->startActive) {
					objReset(s, o);
					sceneSetActive(s, o, true);
					if (n < CAMBLOCK_MAX_CONTENT)
						toPostReset[n++] = o;
				}
				sceneSendTo(s, &b->obj, o, MSG_WAVE_START, NULL);
			}
			for (int i = 0; i < n; i++)
				objPostReset(s, toPostReset[i]);
		}
		else {
			// A wave repeating a group: pooled copies of its members (GameObjectPoolManager.SpawnInstancedGroup).
			SceneObject* spawned[CAMBLOCK_MAX_CONTENT];
			int n = 0;
			for (int i = 0; i < g->memberCount; i++) {
				int idx = b->groups->members[g->firstMember + i];
				SceneObject* src = sceneLevelObject(s, idx);
				if (!src)
					continue;
				int pool = -1;
				for (int k = 0; k < s->poolCount && pool < 0; k++)
					if (s->pools[k].sceneObject == idx)
						pool = k;
				SceneObject* o = sceneSpawnPooled(s, pool, src->initialPos);
				if (o && n < CAMBLOCK_MAX_CONTENT)
					spawned[n++] = o;
			}
			for (int i = 0; i < n; i++)
				camBlockAddToWave(b, spawned[i]);
			for (int i = 0; i < n; i++) {
				if (!w->startActive)
					sceneSetActive(s, spawned[i], true);
				sceneSendTo(s, &b->obj, spawned[i], MSG_WAVE_START, NULL);
			}
		}
	}
	if (w->delayToNextWave > 0) {
		b->forceDelayNextWave = shouldWaveForceDelayNext(b, s, w);
		b->delayNextWaveTimer = w->delayToNextWave;
	}
	return true;
}

static bool startWave(CamBlock* b, Scene* s)
{
	if (b->data->introWave < 0 || b->hasPlayedIntroWave)
		b->currentWaveIndex = getNextWaveIndex(b);
	return internalStartWave(b, s);
}

void camBlockAddToWave(CamBlock* b, SceneObject* o)
{
	if (b->contentCount < CAMBLOCK_MAX_CONTENT)
		b->content[b->contentCount++] = o;
}

void camBlockTrigger(CamBlock* b, Scene* s)
{
	extern bool cameraObjectTriggerBlock(Scene * s, CamBlock * b);
	if (b->obj.active && b->state == CAMBLOCK_IDLE && cameraObjectTriggerBlock(s, b))
		changeState(b, s, CAMBLOCK_ACTIVATING);
}

static void runState(CamBlock* b, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case CAMBLOCK_IDLE:
		break; // (with a camera path, blocks are triggered by the camera)
	case CAMBLOCK_ACTIVATING:
		if (step == 0) {
			b->difficulty = currentDifficulty(s);
			b->localTimer = b->data->delayStart;
		} else if (step == 1) {
			if (b->data->isManagedManually) {
				changeState(b, s, CAMBLOCK_ACTIVE);
				break;
			}
			if (b->localTimer > 0) {
				b->localTimer -= dt;
				break;
			}
			float cx = s->camera->x + CAMERA_FRAME_W / 2.0f, cy = s->camera->y + CAMERA_FRAME_H / 2.0f;
			Rect r = { b->data->zone.x + (int)b->obj.pos.x, b->data->zone.y + (int)b->obj.pos.y, b->data->zone.w, b->data->zone.h };
			r = rectInflate(r, -(CAMERA_FRAME_W / 2 - 24), -(CAMERA_FRAME_H / 2 - 24));
			if (b->obj.startActive || rectContainsPoint(r, cx, cy)) {
				b->currentWaveIndex = -1;
				changeState(b, s, startWave(b, s) ? CAMBLOCK_ACTIVE : CAMBLOCK_DONE);
			}
		}
		break;
	case CAMBLOCK_ACTIVE:
		if (step == 0) {
			sceneBroadcast(s, &b->obj, MSG_CAMBLOCK_ACTIVE_START, NULL);
		} else if (step == 1) {
			b->delayNextWaveTimer -= dt;
			if (b->data->isManagedManually)
				break;
			bool next = true;
			const LvlWave* w = currentWave(b);
			if (w) {
				int n = 0;
				for (int i = 0; i < b->contentCount; i++)
					if (shouldCountWaveObject(b->content[i]))
						n++;
				if (n > w->enemyThresholdToNextWave || b->forceDelayNextWave)
					next = false;
				if (w->delayToNextWave > 0 && b->delayNextWaveTimer <= 0)
					next = true;
			}
			if (!next || s->currentCameraBlock != &b->obj)
				break;
			if (!startWave(b, s))
				changeState(b, s, CAMBLOCK_DONE);
		} else if (step == 3) {
			sceneBroadcast(s, &b->obj, MSG_CAMBLOCK_ACTIVE_END, NULL);
		}
		break;
	case CAMBLOCK_DONE:
		// (End-of-block activations and cameos: none of this stage's blocks use them.)
		if (step == 0 && !b->data->neverUnlockCamera)
			scenePlayMusic(s);
		break;
	}
}

static void changeState(CamBlock* b, Scene* s, uint8_t st)
{
	runState(b, s, b->state, 3, 0);
	b->state = st;
	runState(b, s, st, 0, 0);
}

// CameraBlockTrigger.ResetWave (PostReset): wave members start active only in waves that start active.
static void resetWaves(CamBlock* b, Scene* s)
{
	for (int i = 0; i < b->data->waveCount; i++) {
		const LvlWave* w = &b->waves[i];
		b->disabled[i] = false;
		if (b->disabled[i] || (w->startActive && !(w->availableDifficulty & b->difficulty))) {
			b->disabled[i] = true;
			bool dup = false;
			for (int j = 0; j < b->data->waveCount; j++)
				if (j != i && b->waves[j].group == w->group)
					dup = true;
			if (dup)
				continue;
		}
		const LvlGroup* g = group(b, w->group);
		if (!g)
			continue;
		bool flag = w->startActive && !b->disabled[i] && !b->debugDisabled;
		for (int k = 0; k < g->memberCount; k++) {
			SceneObject* o = member(b, s, g, k);
			if (!o)
				continue;
			sceneSetActive(s, o, flag);
			o->startActive = flag;
			sceneSendTo(s, &b->obj, o, MSG_WAVE_RESET, NULL);
		}
	}
}

static void blockReset(SceneObject* o, Scene* s)
{
	CamBlock* b = (CamBlock*)o;
	o->active = o->startActive;
	sceneInvalidate(s, o);
	b->hasPlayedIntroWave = false;
	// HandleMultipleInstanceOfGroups: later waves repeating a group with an overlapping difficulty spawn copies.
	memset(b->duplicate, 0, sizeof(b->duplicate));
	for (int i = 0; i < b->data->waveCount; i++) {
		if (b->duplicate[i])
			continue;
		for (int j = i + 1; j < b->data->waveCount; j++)
			if (b->waves[i].group == b->waves[j].group && (b->waves[i].availableDifficulty & b->waves[j].availableDifficulty))
				b->duplicate[j] = true;
	}
	b->state = CAMBLOCK_IDLE; // FSM.SetState(Idle): nothing to construct
}

static void blockPostReset(SceneObject* o, Scene* s)
{
	CamBlock* b = (CamBlock*)o;
	b->contentCount = 0;
	b->currentWaveIndex = 0;
	b->difficulty = currentDifficulty(s);
	resetWaves(b, s);
	// ToggleEndOfBlock(false): no end-of-block activations on this stage.
}

static void blockTick(SceneObject* o, Scene* s, float dt)
{
	CamBlock* b = (CamBlock*)o;
	runState(b, s, b->state, 1, dt);
}

static const ObjectVT blockVT = {
	.reset = blockReset,
	.postReset = blockPostReset,
	.tick = blockTick,
};

void camBlockInit(CamBlock* b, const LvlCamBlock* data, const LvlWave* waves, const LevelGroups* groups,
                  const LvlObject* obj, Scene* s)
{
	memset(b, 0, sizeof(*b));
	b->obj.vt = &blockVT;
	b->obj.kind = OBJ_CAMBLOCK;
	b->obj.name = obj->name;
	b->obj.startActive = obj->startActive;
	b->obj.initialPos = b->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	b->obj.initialized = true;
	b->data = data;
	b->waves = waves;
	b->groups = groups;
	b->difficulty = 1;
	sceneAdd(s, &b->obj);
}

// ---- The camera object ----

bool cameraObjectTriggerBlock(Scene* s, CamBlock* b)
{
	if (s->currentCameraBlock)
		return false;
	s->currentCameraBlock = &b->obj;
	const int zone[4] = { b->data->zone.x + (int)b->obj.pos.x, b->data->zone.y + (int)b->obj.pos.y, b->data->zone.w, b->data->zone.h };
	cameraSetBlock(s->camera, zone, b->data->pathMin, b->data->pathMax);
	return true;
}

static int compareRatio(const void* a, const void* b)
{
	float x = (*(CamBlock* const*)a)->data->pathPosRatio, y = (*(CamBlock* const*)b)->data->pathPosRatio;
	return x < y ? -1 : x > y ? 1 : 0;
}

void cameraObjectCollectBlocks(CameraObject* c, Scene* s)
{
	c->blockCount = 0;
	for (int i = 0; i < s->objectCount && c->blockCount < 32; i++)
		if (s->objects[i]->kind == OBJ_CAMBLOCK)
			c->blocks[c->blockCount++] = (CamBlock*)s->objects[i];
	qsort(c->blocks, (size_t)c->blockCount, sizeof(c->blocks[0]), compareRatio);
	s->currentCameraBlock = NULL;
}

// BeatEmUpCamera.Tick
static void cameraTick(SceneObject* o, Scene* s, float dt)
{
	(void)dt;
	CameraObject* c = (CameraObject*)o;
	if (s->currentCameraBlock) {
		if (camBlockDone((CamBlock*)s->currentCameraBlock)) {
			cameraClearBlock(s->camera);
			s->currentCameraBlock = NULL;
		}
		return;
	}
	if (c->blockCount <= 0 || (s->cameraInCutscene && s->camera->takenOver))
		return;
	CamBlock* b = c->blocks[0];
	if (b->data->pathPosRatio < s->camera->pathRatio || b->data->triggerPoint == TRIGGERED_AT_IGNORE_WAYPOINTS) {
		camBlockTrigger(b, s);
		memmove(&c->blocks[0], &c->blocks[1], (size_t)(c->blockCount - 1) * sizeof(c->blocks[0]));
		c->blockCount--;
	}
}

static const ObjectVT cameraVT = { .tick = cameraTick };

void cameraObjectInit(CameraObject* c, const LvlObject* obj, Scene* s)
{
	memset(c, 0, sizeof(*c));
	c->obj.vt = &cameraVT;
	c->obj.kind = OBJ_CAMERA;
	c->obj.name = obj->name;
	c->obj.active = c->obj.startActive = true;
	c->obj.initialized = true;
	sceneAdd(s, &c->obj);
}

// ---- Proxies ----

static const ObjectVT proxyVT = { 0 };

void waveProxyInit(WaveProxy* w, const LvlObject* obj, bool isWaveObject, Scene* s)
{
	memset(w, 0, sizeof(*w));
	w->obj.vt = &proxyVT;
	w->obj.kind = OBJ_OTHER;
	w->obj.name = obj->name;
	w->obj.startActive = w->obj.active = obj->startActive;
	w->obj.initialPos = w->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	w->obj.initialized = true;
	w->isWaveObject = isWaveObject;
	sceneAdd(s, &w->obj);
}
