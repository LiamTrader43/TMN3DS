#include <stdio.h>
#include <stdlib.h>
#include "camblock.h"
#include "exotic.h"

#include "autoscroll.h"

#include <stdlib.h>
#include <string.h>

#include "enemy.h"
#include "breakable.h"
#include "projectile.h"
#include "spawner.h"
#include "cutscene.h"
#include "spawncoord.h"
#include "hazard.h"
#include "fx.h"
#include "survival.h"

// WaveDifficulty for the number of players (CameraBlockTrigger.GetCurrentDifficulty: PlayerManager's, in the scene yet
// or not; survival's GameInfo.SurvivalHighestPlayerCount, the most the HUD has seen ready at once, 0 before the first
// spawn), clamped to EngineSettings.MaxPlayers: 1 One, 2 TwoOrThree, 4 FourOrMore
int camBlockCurrentDifficulty(const Scene* s)
{
	int n = gSurvival ? gSurvival->info->highestPlayerCount : sceneSessionPlayers(s);
	n = n < 0 ? 0 : n > ENGINE_MAX_PLAYERS ? ENGINE_MAX_PLAYERS : n;
	return n <= 1 ? 1 : n <= 3 ? 2 : 4;
}
static int currentDifficulty(const Scene* s) { return camBlockCurrentDifficulty(s); }

void sceneSetActive(Scene* s, SceneObject* o, bool active)
{
	if (o->kind == OBJ_ENEMY) {
		enemySetActive((Enemy*)o, s, active);
		return;
	}
	if (o->kind == OBJ_PROJECTILE || o->kind == OBJ_BREAKABLE || o->kind == OBJ_HAZARD || o->kind == OBJ_BAXTER_LASER) // Actor2d (BaxterLaser: its own): the body follows
		charSetBodyEnabled((Character*)o, s, active);
	sceneInvalidate(s, o);
	o->active = active;
	if (o->kind == OBJ_HAZARD) {
		extern void hazardOnSetActive(struct Hazard * h, bool active);
		hazardOnSetActive((struct Hazard*)o, active);
	}
	if (o->kind == OBJ_BASICANIM)
		basicAnimOnSetActive((BasicAnim*)o, active);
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
	if (o->kind == OBJ_ENEMY) {
		// (CanBlockCameraWhenInactive and IsBlockingWaveCompletion: until its spawn coordinator has brought it out)
		const Enemy* e = (const Enemy*)o;
		bool coordinating = e->coordinator && spawnCoordinatorIsBlocking(e->coordinator);
		return (o->active || coordinating) && (e->isActiveInWave || coordinating);
	}
	if (o->kind == OBJ_PROJECTILE)
		return o->active && projectileIsBlockingWave((const Projectile*)o);
	if (o->kind == OBJ_BREAKABLE)
		return o->active && breakableIsBlockingWave((const Breakable*)o);
	if (o->kind == OBJ_HAZARD) { // CanBlockWaveCompletion
		const LvlHazard* d = ((const Hazard*)o)->data;
		return o->active && ((d->blockWaveCompletion && ((const Hazard*)o)->isAutoScrollLevel) || d->blockWaveCompletionNonAutoScroll);
	}
	if (o->kind == OBJ_ARRANGEMENT) // (IsBlockingWaveCompletion: while it's active)
		return o->active;
	if (o->kind == OBJ_SPAWNER)
		return o->active && !((const AnimatedSpawner*)o)->hasSpawned;
	if (o->kind == OBJ_MOUSER_FACTORY)
		return mouserFactoryIsBlocking((const MouserFactory*)o);
	if ((o->kind == OBJ_OTHER || o->kind == OBJ_CUTSCENE) && o->vt && ((const WaveProxy*)o)->isWaveObject)
		return o->active && ((const WaveProxy*)o)->blocking;
	return false;
}

bool camBlockShouldCountWaveObject(const SceneObject* o) { return shouldCountWaveObject(o); }

bool camBlockDone(const CamBlock* b) { return b->state == CAMBLOCK_DONE && !b->data->neverUnlockCamera; }

SceneObject* camBlockEntranceCutscene(Scene* s, Vec3 pos)
{
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind != OBJ_CAMBLOCK)
			continue;
		CamBlock* b = (CamBlock*)o;
		Rect z = { b->data->zone.x + (int)o->pos.x, b->data->zone.y + (int)o->pos.y, b->data->zone.w, b->data->zone.h };
		if (!o->startActive || !o->active || camBlockDone(b) || b->data->waveCount <= 0 ||
		    !((float)z.x <= pos.x && pos.x < (float)(z.x + z.w) && (float)z.y <= pos.y && pos.y < (float)(z.y + z.h)))
			continue;
		const LvlGroup* g = group(b, b->waves[0].group);
		for (int k = 0; g && k < g->memberCount; k++) {
			SceneObject* m = member(b, s, g, k);
			if (m && m->kind == OBJ_CUTSCENE)
				return m;
		}
	}
	return NULL;
}

static void changeState(CamBlock* b, Scene* s, uint8_t st);
static void toggleEndOfBlock(CamBlock* b, Scene* s, bool active);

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
		return &b->waves[b->data->introWave]; // (survival's: the intro cutscene)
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
	bool intro = b->data->introWave >= 0 && w == &b->waves[b->data->introWave];
	if (g) {
		if (intro || !b->duplicate[b->currentWaveIndex]) {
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
	if (g && gSurvival) // (survival: the wave's enemies get their ranks)
		survivalApplyEnemyRanks(gSurvival);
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

// HasNextWave
static bool hasNextWave(const CamBlock* b)
{
	if (b->data->introWave >= 0 && !b->hasPlayedIntroWave)
		return true;
	int n = getNextWaveIndex(b);
	return n >= 0 && n < b->data->waveCount;
}

void camBlockForceStartIntroWave(CamBlock* b, Scene* s)
{
	b->hasPlayedIntroWave = false;
	b->currentWaveIndex = -1;
	startWave(b, s);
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
		// (with a camera path, blocks are triggered by the camera; without one, once its center is well inside; survival's
		// are triggered by its manager)
		if (step == 1 && !(gSurvival && gSurvival->info->manuallyTriggerCameraBlocks) && s->camera->waypointCount == 0 &&
		    (!s->currentCameraBlock || s->currentCameraBlock == &b->obj)) {
			float cx = s->camera->x + CAMERA_FRAME_W / 2.0f, cy = s->camera->y + CAMERA_FRAME_H / 2.0f;
			Rect r = { b->data->zone.x + (int)b->obj.pos.x, b->data->zone.y + (int)b->obj.pos.y, b->data->zone.w, b->data->zone.h };
			if (rectContainsPoint(rectInflate(r, -96, -96), cx, cy))
				camBlockTrigger(b, s);
		}
		break;
	case CAMBLOCK_ACTIVATING:
		if (step == 0) {
			b->difficulty = currentDifficulty(s);
			enemySetWanderScreenOffsets(b->data->wanderScreenOffsetPositionTop, b->data->wanderScreenOffsetPositionMiddle,
			                            b->data->wanderScreenOffsetPositionBottom);
			b->localTimer = b->data->delayStart;
		} else if (step == 1) {
			if (b->managedManually) {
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
			if (b->obj.startActive || sceneAutoScroll(s) || rectContainsPoint(r, cx, cy)) {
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
			if (b->managedManually)
				break;
			bool next = true;
			const LvlWave* w = currentWave(b);
			if (w) {
				int n = 0;
				for (int i = 0; i < b->contentCount; i++)
					if (shouldCountWaveObject(b->content[i]))
						n++;
				// (survival: a block's last wave waits for every one of its enemies)
				int threshold = !gSurvival || hasNextWave(b) ? w->enemyThresholdToNextWave : 0;
				if (n > threshold || b->forceDelayNextWave)
					next = false;
				if (w->delayToNextWave > 0 && b->delayNextWaveTimer <= 0)
					next = true;
			}
			if (!next || s->currentCameraBlock != &b->obj)
				break;
			if (b->data->introWave >= 0 && w == &b->waves[b->data->introWave])
				b->hasPlayedIntroWave = true;
			if (!startWave(b, s))
				changeState(b, s, CAMBLOCK_DONE);
		} else if (step == 3) {
			sceneBroadcast(s, &b->obj, MSG_CAMBLOCK_ACTIVE_END, NULL);
		}
		break;
	case CAMBLOCK_DONE:
		// (Cameos to free are story mode's. Message 61 goes to the block itself, which ignores it.)
		if (step == 0) {
			enemySetWanderScreenOffsets(0, 0, 0);
			toggleEndOfBlock(b, s, true);
			if (!b->data->neverUnlockCamera)
				scenePlayMusic(s);
		}
		break;
	}
}

// CameraBlockTrigger.ToggleEndOfBlock: the groups to activate once the block is done (each member active then, or
// if it starts active; the active ones told the wave started, or reset).
static void toggleEndOfBlock(CamBlock* b, Scene* s, bool active)
{
	for (int i = 0; i < b->data->endBlockCount; i++) {
		const LvlWave* e = &b->endBlocks[i];
		const LvlGroup* g = group(b, e->group);
		if (!g)
			continue;
		for (int k = 0; k < g->memberCount; k++) {
			SceneObject* o = member(b, s, g, k);
			if (!o)
				continue;
			sceneSetActive(s, o, active || e->startActive);
			if (o->active)
				sceneSendTo(s, &b->obj, o, active ? MSG_WAVE_START : MSG_WAVE_RESET, NULL);
		}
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
	toggleEndOfBlock(b, s, false);
}

static void blockTick(SceneObject* o, Scene* s, float dt)
{
	CamBlock* b = (CamBlock*)o;
	runState(b, s, b->state, 1, dt);
}

static const ObjectVT blockVT = {
	.postRegainFocus = blockPostReset, // (CameraBlockTrigger.PostRegainFocus: the same as its PostReset)
	.reset = blockReset,
	.postReset = blockPostReset,
	.tick = blockTick,
};

void camBlockInit(CamBlock* b, const LvlCamBlock* data, const LvlWave* waves, const LvlWave* endBlocks,
                  const LevelGroups* groups, const LvlObject* obj, Scene* s)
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
	b->endBlocks = endBlocks;
	b->groups = groups;
	b->difficulty = 1;
	b->managedManually = data->isManagedManually;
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

static int compareRatio(const CamBlock* a, const CamBlock* b)
{
	float x = a->data->pathPosRatio, y = b->data->pathPosRatio;
	return x < y ? -1 : x > y ? 1 : 0;
}

// .NET's List.Sort (ArraySortHelper's introsort, unstable: blocks at the same ratio keep its order, not qsort's)
static void swapIfGreater(CamBlock** k, int i, int j)
{
	if (i != j && compareRatio(k[i], k[j]) > 0) {
		CamBlock* t = k[i];
		k[i] = k[j];
		k[j] = t;
	}
}

static void swapBlocks(CamBlock** k, int i, int j)
{
	CamBlock* t = k[i];
	k[i] = k[j];
	k[j] = t;
}

static void downHeap(CamBlock** k, int i, int n, int lo)
{
	CamBlock* d = k[lo + i - 1];
	while (i <= n / 2) {
		int child = 2 * i;
		if (child < n && compareRatio(k[lo + child - 1], k[lo + child]) < 0)
			child++;
		if (!(compareRatio(d, k[lo + child - 1]) < 0))
			break;
		k[lo + i - 1] = k[lo + child - 1];
		i = child;
	}
	k[lo + i - 1] = d;
}

static void introSort(CamBlock** k, int lo, int hi, int depthLimit)
{
	while (hi > lo) {
		int size = hi - lo + 1;
		if (size <= 16) {
			if (size == 2) {
				swapIfGreater(k, lo, hi);
			} else if (size == 3) {
				swapIfGreater(k, lo, hi - 1);
				swapIfGreater(k, lo, hi);
				swapIfGreater(k, hi - 1, hi);
			} else {
				for (int i = lo; i < hi; i++) {
					int j = i;
					CamBlock* t = k[i + 1];
					while (j >= lo && compareRatio(t, k[j]) < 0) {
						k[j + 1] = k[j];
						j--;
					}
					k[j + 1] = t;
				}
			}
			return;
		}
		if (depthLimit == 0) {
			int n = size;
			for (int i = n / 2; i >= 1; i--)
				downHeap(k, i, n, lo);
			for (int i = n; i > 1; i--) {
				swapBlocks(k, lo, lo + i - 1);
				downHeap(k, 1, i - 1, lo);
			}
			return;
		}
		depthLimit--;
		int mid = lo + ((hi - lo) >> 1);
		swapIfGreater(k, lo, mid);
		swapIfGreater(k, lo, hi);
		swapIfGreater(k, mid, hi);
		CamBlock* pivot = k[mid];
		swapBlocks(k, mid, hi - 1);
		int left = lo, right = hi - 1;
		while (left < right) {
			while (compareRatio(k[++left], pivot) < 0) {}
			while (compareRatio(pivot, k[--right]) < 0) {}
			if (left >= right)
				break;
			swapBlocks(k, left, right);
		}
		if (left != hi - 1)
			swapBlocks(k, left, hi - 1);
		introSort(k, left + 1, hi, depthLimit);
		hi = left - 1;
	}
}

void cameraObjectCollectBlocks(CameraObject* c, Scene* s)
{
	c->blockCount = 0;
	for (int i = 0; i < s->objectCount && c->blockCount < 32; i++)
		if (s->objects[i]->kind == OBJ_CAMBLOCK)
			c->blocks[c->blockCount++] = (CamBlock*)s->objects[i];
	if (c->blockCount > 1) {
		int log2 = 0;
		while ((2 << log2) <= c->blockCount)
			log2++;
		introSort(c->blocks, 0, c->blockCount - 1, 2 * (log2 + 1));
	}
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
			if (gSurvival)
				survivalOnWaveCleared(gSurvival);
		}
		return;
	}
	if (c->blockCount <= 0 || (s->cameraInCutscene && s->camera->takenOver))
		return;
	CamBlock* b = c->blocks[0];
	if (b->data->pathPosRatio < s->camera->pathRatio || b->data->triggerPoint == TRIGGERED_AT_IGNORE_WAYPOINTS) {
		if (!gSurvival)
			camBlockTrigger(b, s);
		memmove(&c->blocks[0], &c->blocks[1], (size_t)(c->blockCount - 1) * sizeof(c->blocks[0]));
		c->blockCount--;
	}
}

// BeatEmUpCamera.Reset: a cutscene that doesn't start active is forgotten. Without a camera path, the camera starts
// on the camera block sequencer's first block.
static void cameraReset(SceneObject* o, Scene* s)
{
	CameraObject* c = (CameraObject*)o;
	if (c->cutscene && !c->cutscene->startActive) {
		c->cutscene = NULL;
		s->cameraInCutscene = false;
		s->camera->takenOver = false;
	}
	if (s->camera->waypointCount == 0)
		for (int i = 0; i < s->objectCount; i++)
			if (s->objects[i]->kind == OBJ_SEQUENCER) {
				const Sequencer* q = (const Sequencer*)s->objects[i];
				if (q->blockCount > 0)
					cameraSetPosition(s->camera, q->blocks[0]->obj.pos.x, q->blocks[0]->obj.pos.y);
				break;
			}
}

// BeatEmUpCamera.ProcessMessage: a cutscene starting (14) or over (15). One with TakeoverCamera moves the camera
// itself meanwhile.
static void cameraMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	(void)param;
	CameraObject* c = (CameraObject*)o;
	if (message == MSG_CUTSCENE_LOCK) {
		// (sender as ICutsceneController: a cutscene player, or the Tenderizer, which never takes the camera over)
		c->cutscene = sender && (sender->kind == OBJ_CUTSCENE ||
		                         (sender->kind == OBJ_ENEMY && enemyIsCutsceneController((const Enemy*)sender))) ? sender : NULL;
		s->cameraInCutscene = c->cutscene != NULL;
		s->camera->takenOver = c->cutscene && c->cutscene->kind == OBJ_CUTSCENE && ((CutscenePlayer*)c->cutscene)->data->takeoverCamera;
	} else if (message == MSG_CUTSCENE_UNLOCK) {
		cameraEndTakeover(s->camera);
		c->cutscene = NULL;
		s->cameraInCutscene = false;
	}
}

// GameCamera2d.PostTick: its shake, in its turn among the scene's objects (one started by an object after it in the list
// shakes from this frame on; one before it, from the next)
static void cameraPostTick(SceneObject* o, Scene* s, float dt)
{
	(void)o;
	sceneUpdateCameraShake(s, dt);
	sceneFaderTick(s, dt);
}

static const ObjectVT cameraVT = { .reset = cameraReset, .tick = cameraTick, .postTick = cameraPostTick, .message = cameraMessage };

void cameraObjectInit(CameraObject* c, const LvlObject* obj, Scene* s)
{
	memset(c, 0, sizeof(*c));
	c->obj.vt = &cameraVT;
	c->obj.kind = OBJ_CAMERA;
	c->obj.name = obj->name;
	c->obj.active = c->obj.startActive = true;
	c->obj.initialized = true;
	sceneAdd(s, &c->obj);
	// (AddMessageLinks: 56 and 57 are for online play)
	sceneLink(s, MSG_CUTSCENE_LOCK, &c->obj);
	sceneLink(s, MSG_CUTSCENE_UNLOCK, &c->obj);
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
