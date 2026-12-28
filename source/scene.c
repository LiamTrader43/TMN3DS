#include <stdio.h>
#include "scene.h"
#include "snapshot.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "breakable.h"
#include "character.h"
#include "pickup.h"
#include "roomexit.h"
#include "spawncoord.h"
#include "spawner.h"
#include "particles.h"
#include "enemy.h"
#include "player.h"
#include "settings.h"
#include "survival.h"
#ifdef __3DS__
#include <malloc.h>
#endif

void* sceneObjectsAlloc(size_t count, size_t size, const char* type)
{
#ifdef __3DS__
	void* p = memalign(32, count * size);
	if (p)
		memset(p, 0, count * size);
#else
	void* p = calloc(count, size);
#endif
	snapTrack(p, count, size, type);
	return p;
}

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
	for (int i = 0; i < s->poolCount; i++)
		if (s->pools[i].ownsObjects)
			SNAP_FREE(s->pools[i].objects);
	for (int i = 0; i < 256; i++)
		SNAP_FREE(s->links[i]);
	memset(s->links, 0, sizeof(s->links));
	SNAP_FREE(s->unlinkPending);
	s->unlinkPending = NULL;
	s->unlinkPendingCount = s->unlinkPendingCap = 0;
}

// The passes of sceneTick an object takes part in (Scene.objectInfo, above its kind)
enum {
	INFO_TICK = 0x40,  // a pre-tick or a tick
	INFO_POST = 0x80,  // a post-tick
	INFO_VIS = 0x100,  // a visibility update
	INFO_BODY = 0x200, // a body (sceneHasBody)
};

static uint16_t infoOf(const SceneObject* o)
{
	return (uint16_t)(o->kind | (o->vt->preTick || o->vt->tick ? INFO_TICK : 0) | (o->vt->postTick ? INFO_POST : 0) |
	                  (o->vt->updateVisibility ? INFO_VIS : 0) | (sceneHasBody(o) ? INFO_BODY : 0));
}

// (the list's object at i gone: the ones after it, and their infos, a place down)
static void listRemoveAt(Scene* s, int i)
{
	memmove(&s->objects[i], &s->objects[i + 1], (size_t)(s->objectCount - i - 1) * sizeof(SceneObject*));
	memmove(&s->objectInfo[i], &s->objectInfo[i + 1], (size_t)(s->objectCount - i - 1) * sizeof(uint16_t));
	s->objectCount--;
}

// Scene2d._players' enumeration: its entries in order, the free ones skipped
static void playersEnumerate(Scene* s)
{
	int n = 0;
	for (int i = 0; i < s->playerEntryCount; i++)
		if (s->playerEntries[i])
			s->players[n++] = s->playerEntries[i];
	s->playerCount = n;
}

// Dictionary.Add: the last entry freed, else a new one at the end
static void playersAdd(Scene* s, struct Player* p)
{
	int i;
	bool fromFree = s->playerFreeHead > 0;
	if (fromFree) {
		i = s->playerFreeHead - 1;
		s->playerFreeHead = s->playerFreeNext[i];
	} else if (s->playerEntryCount < SCENE_MAX_PLAYERS) {
		i = s->playerEntryCount++;
	} else {
		return;
	}
	s->playerEntries[i] = p;
	s->lastPlayerSlot = (int8_t)i;
	s->lastPlayerFromFree = fromFree;
	playersEnumerate(s);
}

void sceneAdd(Scene* s, SceneObject* o)
{
	if (s->objectCount >= SCENE_MAX_OBJECTS)
		return;
	s->staticBodies = NULL; // (the collision pass's list: out of date)
	o->index = s->objectCount;
	s->objectInfo[s->objectCount] = infoOf(o);
	s->objects[s->objectCount++] = o;
	if (!o->pooled || !o->animAudibleSet) { // (a pooled one's animator keeps what it last had: JustSpawned redoes it)
		o->animAudible = true;
		o->animAudibleSet = true;
	}
	if (!s->started)
		s->level[s->levelCount++] = o;
	if (o->kind == OBJ_PLAYER)
		playersAdd(s, (struct Player*)o);
}

void sceneAddTransient(Scene* s, SceneObject* o)
{
	if (s->objectCount >= SCENE_MAX_OBJECTS)
		return;
	o->transient = true;
	s->staticBodies = NULL;
	o->index = s->objectCount;
	s->objectInfo[s->objectCount] = infoOf(o);
	s->objects[s->objectCount++] = o;
	o->animAudible = true;
}

void sceneRemoveObject(Scene* s, SceneObject* o)
{
	int i = o->index;
	if (i < 0 || i >= s->objectCount || s->objects[i] != o)
		return;
	o->active = false;
	s->staticBodies = NULL;
	listRemoveAt(s, i);
	for (; i < s->objectCount; i++)
		s->objects[i]->index = i;
	o->index = -1;
}

void sceneRemoveEntries(Scene* s, SceneObject* o)
{
	int first = -1;
	for (int i = s->objectCount - 1; i >= 0; i--)
		if (s->objects[i] == o) {
			listRemoveAt(s, i);
			first = i;
		}
	if (first < 0)
		return;
	s->staticBodies = NULL;
	for (int i = first; i < s->objectCount; i++)
		s->objects[i]->index = i;
	o->index = -1;
}

void sceneLoseFocus(Scene* s)
{
	for (int i = s->objectCount - 1; i >= 0; i--) {
		SceneObject* o = s->objects[i];
		if (o->vt && o->vt->loseFocus)
			o->vt->loseFocus(o, s);
	}
}

static void playfieldPostTick(Scene* s, float dt);

void sceneRegainFocus(Scene* s)
{
	for (int i = s->objectCount - 1; i >= 0; i--) {
		SceneObject* o = s->objects[i];
		if (o->vt && o->vt->regainFocus)
			o->vt->regainFocus(o, s);
	}
	for (int i = s->objectCount - 1; i >= 0; i--) {
		SceneObject* o = s->objects[i];
		if (o->vt && o->vt->postRegainFocus)
			o->vt->postRegainFocus(o, s);
	}
	playfieldPostTick(s, 0); // (Scene2d.RegainFocus ends with Playfield.PostTick(0))
}

void sceneRemovePlayer(Scene* s, struct Player* p)
{
	for (int i = 0; i < s->playerEntryCount; i++)
		if (s->playerEntries[i] == p) { // (Dictionary.Remove: the entry onto the free list)
			s->playerEntries[i] = NULL;
			s->playerFreeNext[i] = s->playerFreeHead;
			s->playerFreeHead = (int8_t)(i + 1);
			playersEnumerate(s);
			return;
		}
}

void sceneUnaddPlayer(Scene* s, struct Player* p)
{
	int i = s->lastPlayerSlot;
	if (i < 0 || i >= s->playerEntryCount || s->playerEntries[i] != p) {
		sceneRemovePlayer(s, p);
		return;
	}
	s->playerEntries[i] = NULL;
	if (s->lastPlayerFromFree) // (back at the free list's head, its chain as it was)
		s->playerFreeHead = (int8_t)(i + 1);
	else
		s->playerEntryCount--;
	s->lastPlayerSlot = -1;
	playersEnumerate(s);
}

// GroupAttackDelayManager.CanStart / Start (AttackDelayGroup.FootWhip)
bool sceneWhipAttackCanStart(const Scene* s, const struct Player* p)
{
	for (int i = 0; i < s->whipDelayCount; i++)
		if (s->whipDelayPlayers[i] == p)
			return s->whipDelayTimers[i] <= 0;
	return true;
}

void sceneWhipAttackStart(Scene* s, struct Player* p)
{
	for (int i = 0; i < s->whipDelayCount; i++)
		if (s->whipDelayPlayers[i] == p) {
			s->whipDelayTimers[i] = gSettings.footWhipGroupAttackDelay;
			return;
		}
	if (s->whipDelayCount < SCENE_MAX_PLAYERS) {
		s->whipDelayPlayers[s->whipDelayCount] = p;
		s->whipDelayTimers[s->whipDelayCount++] = gSettings.footWhipGroupAttackDelay;
	}
}

// ---- Scene2d's player spawner ----

void sceneAddSpawnPoint(Scene* s, int playerIndex, Vec3 pos)
{
	if (s->spawnPointCount >= SCENE_MAX_SPAWN_POINTS)
		return;
	s->spawnPointIndex[s->spawnPointCount] = playerIndex;
	s->spawnPoints[s->spawnPointCount++] = pos;
}

void sceneRequestSpawnerDisabled(Scene* s, SceneObject* o)
{
	for (int i = 0; i < s->spawnDisablerCount; i++)
		if (s->spawnDisablers[i] == o)
			return;
	if (s->spawnDisablerCount < SCENE_MAX_SPAWN_DISABLERS)
		s->spawnDisablers[s->spawnDisablerCount++] = o;
}

void sceneStopRequestSpawnerDisabled(Scene* s, SceneObject* o)
{
	for (int i = 0; i < s->spawnDisablerCount; i++)
		if (s->spawnDisablers[i] == o) {
			memmove(&s->spawnDisablers[i], &s->spawnDisablers[i + 1], (size_t)(s->spawnDisablerCount - i - 1) * sizeof(SceneObject*));
			s->spawnDisablerCount--;
			break;
		}
	if (s->spawnDisablerCount == 0)
		s->delayEnableSpawn = 0.1f;
}

// Scene2d.SpawnerEnabled (SpawnerEnabledOnStart: on)
static bool spawnerEnabled(const Scene* s) { return !s->spawnerOff && s->spawnDisablerCount == 0 && s->delayEnableSpawn <= 0; }

// Playfield.GetPlayfieldFlagAtPos: the flag of the cell under a point (its own, no diagonal split), the cell clamped
// into the map; FLOOR with no heightmap
static uint16_t playfieldFlagAt(const CollisionMap* m, float x, float y)
{
	if (!m || !m->width || !m->height)
		return 0x0100;
	int ty = (int)y / m->tileSize, tx = (int)x / m->tileSize;
	ty = ty < 0 ? 0 : ty > m->height - 1 ? m->height - 1 : ty;
	tx = tx < 0 ? 0 : tx > m->width - 1 ? m->width - 1 : tx;
	return mapFlags(m, ty * m->width + tx);
}

// Scene2d.GetSpawnPosition: the first spawn point, or the player's own, where it is (or on screen); else where the
// first player in the scene is; with no one there either, a floor found from the screen's bottom up. Not at a spawn
// point (a player joining or coming back once the scene has spawned its players), a screen's height above the floor
// there: they drop in.
static bool spawnPosition(const Scene* s, int index, bool atSpawnPoint, Vec3* out)
{
	Rect z = sceneScreenZone(s);
	bool found = false, any = false;
	for (int i = 0; i < s->spawnPointCount; i++) {
		if (s->spawnPointIndex[i] == index || !any) {
			any = true;
			const Vec3* p = &s->spawnPoints[i];
			if (atSpawnPoint || ((float)z.x <= p->x && p->x < (float)(z.x + z.w) && (float)z.y <= p->y &&
			                     p->y < (float)(z.y + z.h))) { // (Rectangle.Contains(Position2D))
				found = true;
				*out = *p;
			}
		}
	}
	if (!found && s->playerCount > 0) { // (_players' first: the one spawned first)
		*out = ((const SceneObject*)s->players[0])->pos;
		found = true;
	}
	if (!found && s->map && s->map->width && s->map->height) {
		// (from the camera's center column, the screen's bottom edge upwards a cell at a time: a floor cell with floor
		// a cell above and below it; once one is found, on up to the screen's middle, the last found kept; off the
		// map's top, the column a cell to the left)
		const float tile = (float)s->map->tileSize; // (Playfield.CollisionLayer.TileScale)
		const uint16_t want = s->allowSpawningOverPits ? 0x0300 : 0x0100; // FLOOR (and PIT)
		const float centerY = s->camera->y + (float)CAMERA_FRAME_H / 2.0f;
		float px = s->camera->x + (float)CAMERA_FRAME_W / 2.0f, py = s->camera->y + (float)z.h;
		bool floor = false;
		while (!floor || py > centerY) {
			if ((playfieldFlagAt(s->map, px, py) & want) && (playfieldFlagAt(s->map, px, py + 16.0f) & want) &&
			    (playfieldFlagAt(s->map, px, py - 16.0f) & want)) {
				float h = fmaxf((float)physicsHeightAt(s->map, px, py, NULL), 0.0f);
				if (h < 32767.0f) {
					floor = true;
					*out = (Vec3){ px, py, h + (float)z.h };
				}
			}
			py -= tile;
			if (py < 0.0f) {
				px -= tile;
				py = s->camera->y + (float)z.h;
				if (px < 0.0f && !floor) // (the game would look on forever)
					break;
			}
		}
		found = floor;
	}
	if (found && !atSpawnPoint && s->map)
		out->z = fmaxf((float)physicsHeightAt(s->map, out->x, out->y, NULL), 0.0f) + 270.0f; // (+ GameResolution.Y)
	return found;
}

struct Player* scenePlayerById(const Scene* s, int id)
{
	for (int i = 0; i < s->playerCount; i++)
		if (s->players[i]->playerId == id)
			return s->players[i];
	return NULL;
}

static bool hasPlayerId(const Scene* s, int id) { return scenePlayerById(s, id) != NULL; }

void sceneSetSession(Scene* s, int count, const int8_t* ids)
{
	s->sessionPlayerCount = count;
	for (int i = 0; i < count && i < SCENE_MAX_PLAYERS; i++)
		s->sessionIds[i] = ids[i];
	s->sessionIdsSet = true;
}

// Scene2d.SpawnPlayers / SpawnPlayer: each of PlayerManager's players (PlayerIDs in join order) not in the scene yet,
// if the host has it spawn (its CanCurrentlySpawn)
static void spawnPlayers(Scene* s, bool atSpawnPoint);
void sceneSpawnPlayers(Scene* s, bool atSpawnPoint) { spawnPlayers(s, atSpawnPoint); }
static void spawnPlayers(Scene* s, bool atSpawnPoint)
{
	for (int i = 0; i < sceneSessionPlayers(s); i++) {
		int id = sceneSessionId(s, i);
		if (!spawnerEnabled(s) || !s->spawnPlayer || hasPlayerId(s, id) || (s->sessionPicking >> id & 1))
			continue;
		Vec3 pos;
		if (!spawnPosition(s, id, atSpawnPoint, &pos))
			continue;
		s->spawningNotAtStart = !atSpawnPoint;
		bool spawned = s->spawnPlayer(s, id, pos, false, s->spawnPlayerCtx);
		s->spawningNotAtStart = false;
		if (spawned)
			sceneBroadcast(s, NULL, MSG_PLAYER_SPAWNED, s->players[s->playerCount - 1]);
	}
	if (spawnerEnabled(s))
		s->attemptedToSpawnPlayersOnce = true;
}

void sceneTickSpawner(Scene* s, float dt)
{
	spawnPlayers(s, !s->attemptedToSpawnPlayersOnce);
	// CleanUpCutsceneLockRequests
	if (s->delayEnableSpawn > 0)
		s->delayEnableSpawn -= dt;
	for (int i = s->spawnDisablerCount - 1; i >= 0; i--)
		if (!s->spawnDisablers[i]->active) {
			memmove(&s->spawnDisablers[i], &s->spawnDisablers[i + 1], (size_t)(s->spawnDisablerCount - i - 1) * sizeof(SceneObject*));
			s->spawnDisablerCount--;
		}
}

bool gDisableCameraShake;

void sceneReset(Scene* s)
{
	s->whipDelayCount = 0; // (GameInfo.SceneReset: GroupAttackDelayManager.Reset)
	s->hudCutsceneActive = false; // (Scene2d.Reset: MainHUD.Reset)
	s->disableCameraShake = gDisableCameraShake; // (and the shaking as the options have it)
	memset(s->bubbles, 0, sizeof(s->bubbles)); // (the pooled speech bubbles back to their pool)
	// (Scene2d.Reset: the spawner back to on (SpawnerEnabledOnStart), nothing disabling it, before the objects reset)
	s->spawnerOff = s->spawnerOffOnStart;
	s->spawnDisablerCount = 0;
	s->attemptedToSpawnPlayersOnce = false;
	s->allowSpawningOverPits = false; // (then the autoscroll controller's reset, with the objects)
	// (Scene2d.Reset: the ambient colors back to transparent; ColorOverlayGameObject.Reset: no flash)
	memset(s->backgroundAmbient, 0, sizeof(s->backgroundAmbient));
	memset(s->foregroundAmbient, 0, sizeof(s->foregroundAmbient));
	memset(&s->backgroundOverlay, 0, sizeof(s->backgroundOverlay));
	memset(&s->foregroundOverlay, 0, sizeof(s->foregroundOverlay));
	// (GameCamera2d.Reset: Fader.Reset)
	s->faderState = FADER_FADED_IN;
	s->faderDuration = s->faderTimer = 0;
	memcpy(s->faderColor, (const uint8_t[4]){ 0, 0, 0, 255 }, 4);
	// GameObjectLayer.Reset: spawned pool objects go back to their pools (Unspawn) and other unsaved ones go
	// (Uninit); every other object resets, then post-resets, last to first (unsaved ones added meanwhile neither);
	// then the screen visibility.
	for (int i = s->objectCount - 1; i >= 0; i--) {
		SceneObject* o = s->objects[i];
		if (!o->pooled && !o->transient)
			continue;
		o->active = false;
		o->disposed = o->pooled;
		if (o->transient)
			o->index = -1;
		s->staticBodies = NULL;
		listRemoveAt(s, i);
	}
	for (int i = 0; i < s->objectCount; i++)
		s->objects[i]->index = i;
	for (int i = s->objectCount - 1; i >= 0; i--)
		if (s->objects[i]->vt->reset)
			s->objects[i]->vt->reset(s->objects[i], s);
	for (int i = s->objectCount - 1; i >= 0; i--)
		if (!s->objects[i]->transient && s->objects[i]->vt->postReset)
			s->objects[i]->vt->postReset(s->objects[i], s);
	// (NeedsVisibilityCheck: only the active ones; an inactive one keeps what it had, not visible from the start)
	for (int i = 0; i < s->objectCount; i++)
		if (s->objects[i]->active && s->objects[i]->vt->updateVisibility) {
			s->objects[i]->vt->updateVisibility(s->objects[i], s);
			s->objects[i]->animAudible = s->objects[i]->visibleOnScreen; // (its animator told)
		}
	s->started = true;
	// GameInfo.SceneReset: SnapCameraToSpawnPosition (the first spawn point's closest spot on the camera's path)
	if (s->camera && s->spawnPointCount > 0)
		cameraSnapToClosestWaypoint(s->camera, s->spawnPoints[0].x, s->spawnPoints[0].y);
	spawnPlayers(s, true); // (Scene2d.Reset's end)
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
	if (!o && s->growPool && p->count > 0) {
		// All in use: GameObjectPoolManager makes a fifth more (rounded up), then spawns from them
		int n = (int)ceil((double)((float)p->count * 0.2f));
		SceneObject** grown = SNAP_CALLOC(p->count + n, SceneObject*);
		if (grown) {
			memcpy(grown, p->objects, (size_t)p->count * sizeof(SceneObject*));
			int made = s->growPool(s, pool, grown + p->count, n, s->growPoolCtx);
			if (p->ownsObjects)
				SNAP_FREE(p->objects);
			p->objects = grown;
			p->ownsObjects = true;
			p->count += made;
			for (int i = 0; i < p->count && !o; i++)
				if (p->objects[i]->disposed)
					o = p->objects[i];
		}
	}
	if (!o)
		return NULL;
	// (The pools are the stage's: one made in a room's scene may join another's.)
	if (sceneHasBody(o))
		((Character*)o)->scene = s;
	else if (o->kind == OBJ_SPAWNER)
		((AnimatedSpawner*)o)->scene = s;
	else if (o->kind == OBJ_PARTICLEFX)
		particleFXSetScene((ParticleFX*)o, s);
	else if (o->kind == OBJ_SPAWN_COORDINATOR)
		((SpawnCoordinator*)o)->scene = s;
	sceneAdd(s, o);
	o->disposed = false;
	o->initialPos = pos;
	o->startActive = true;
	if (o->kind == OBJ_ENEMY) // (Creator = null)
		((Enemy*)o)->creator = NULL;
	if (o->vt->reset)
		o->vt->reset(o, s);
	if (o->vt->postReset)
		o->vt->postReset(o, s);
	// JustSpawned (RecomputeVisibleAudibleOnScreen only: OnMovedOutsideScene is the layer's tick's)
	if (o->vt->updateVisibility) {
		s->justSpawning = true;
		o->vt->updateVisibility(o, s);
		o->animAudible = o->visibleOnScreen;
		s->justSpawning = false;
	}
	if (o->kind == OBJ_BREAKABLE) {
		extern void breakableJustSpawned(struct Breakable * b, Scene * s);
		breakableJustSpawned((struct Breakable*)o, s);
	}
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
			s->staticBodies = NULL;
			listRemoveAt(s, i);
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

int sceneRandomNext(Scene* s, const char* site)
{
	for (;;) { // (MersenneTwister.Next: [0, int.MaxValue))
		uint32_t v = s->randomUnrecorded ? s->randomUnrecorded(s->randomCtx, site) : sceneRandomU32(s, site);
		int n = (int)(v >> 1);
		if (n != 0x7FFFFFFF)
			return n;
	}
}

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
	if (s->unlinkPendingCount)
		sceneUnlinkFlush(s);
	if (message < 0 || message >= 256)
		return;
	if (s->linkCount[message] == s->linkCap[message]) {
		int cap = s->linkCap[message] ? s->linkCap[message] * 2 : 32;
		SceneObject** links = SNAP_REALLOC(s->links[message], cap, SceneObject*);
		if (!links)
			return;
		s->links[message] = links;
		s->linkCap[message] = cap;
	}
	s->links[message][s->linkCount[message]++] = o;
}

static int byPointer(const void* a, const void* b)
{
	uintptr_t x = (uintptr_t) * (SceneObject* const*)a, y = (uintptr_t) * (SceneObject* const*)b;
	return x < y ? -1 : x > y;
}

void sceneUnlinkFlush(Scene* s)
{
	int n = s->unlinkPendingCount;
	if (!n)
		return;
	s->unlinkPendingCount = 0;
	SceneObject** gone = s->unlinkPending;
	qsort(gone, (size_t)n, sizeof(gone[0]), byPointer);
	for (int m = 0; m < 256; m++) {
		int kept = 0;
		for (int i = 0; i < s->linkCount[m]; i++) {
			SceneObject* o = s->links[m][i];
			int lo = 0, hi = n;
			while (lo < hi) {
				int mid = (lo + hi) / 2;
				if ((uintptr_t)gone[mid] < (uintptr_t)o)
					lo = mid + 1;
				else
					hi = mid;
			}
			if (lo == n || gone[lo] != o)
				s->links[m][kept++] = o;
		}
		s->linkCount[m] = kept;
	}
}

void sceneUnlinkLater(Scene* s, SceneObject* o)
{
	if (s->unlinkPendingCount == s->unlinkPendingCap) {
		int cap = s->unlinkPendingCap ? s->unlinkPendingCap * 2 : 256;
		SceneObject** p = SNAP_REALLOC(s->unlinkPending, cap, SceneObject*);
		if (!p) {
			sceneUnlinkAll(s, o); // (now, the ones before it first)
			return;
		}
		s->unlinkPending = p;
		s->unlinkPendingCap = cap;
	}
	s->unlinkPending[s->unlinkPendingCount++] = o;
}

void sceneUnlinkAll(Scene* s, SceneObject* o)
{
	if (s->unlinkPendingCount)
		sceneUnlinkFlush(s);
	for (int m = 0; m < 256; m++) {
		int n = 0;
		for (int i = 0; i < s->linkCount[m]; i++)
			if (s->links[m][i] != o)
				s->links[m][n++] = s->links[m][i];
		s->linkCount[m] = n;
	}
}

void sceneRelink(Scene* s, SceneObject* o)
{
	if (o->vt && o->vt->addMessageLinks)
		o->vt->addMessageLinks(o, s);
}

void sceneSendTo(Scene* s, SceneObject* sender, SceneObject* recipient, int message, const void* param)
{
	if (recipient && recipient->initialized && recipient->vt->message)
		recipient->vt->message(recipient, s, sender, message, param);
}

void sceneBroadcast(Scene* s, SceneObject* sender, int message, const void* param)
{
	if (s->unlinkPendingCount)
		sceneUnlinkFlush(s);
	if (message < 0 || message >= 256)
		return;
	if (message == MSG_CUTSCENE_LOCK || message == MSG_CUTSCENE_UNLOCK) // (MainHUD's: linked to both)
		s->hudCutsceneActive = message == MSG_CUTSCENE_LOCK;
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
	extern bool breakableIsGroundDud(const SceneObject* o);
	extern bool breakableIsShredderClone(const SceneObject* o);
	if (breakableIsGroundDud(o) || breakableIsShredderClone(o)) // (MetalheadGroundDud, SuperShredderClone: hit as an enemy)
		return COL_ENEMY;
	return o->kind == OBJ_PLAYER ? COL_PLAYER : o->kind == OBJ_ENEMY ? COL_ENEMY : o->kind == OBJ_BREAKABLE ? COL_BREAKABLE : 0;
}

uint16_t enemyAttackBoxType(const Character* c);
uint16_t projectileAttackBoxType(const Character* c);
uint16_t hazardAttackBoxType(const Character* c);
void hazardOnAttackOutcome(Character* c, Scene* s, const AttackResult* r);
void projectileOnAttackOutcome(Character* c, Scene* s, const AttackResult* r);
const SceneObject* projectileIgnored(const Character* c);

static uint16_t attackType(const SceneObject* o)
{
	if (o->kind == OBJ_PLAYER) // (Player.GetAttackBoxDefaultType: thrown by an enemy, it hits players)
		return ((const Character*)o)->isThrownByOpponent ? (COL_PLAYER | COL_BREAKABLE) : (COL_ENEMY | COL_BREAKABLE);
	if (o->kind == OBJ_ENEMY)
		return enemyAttackBoxType((const Character*)o);
	if (o->kind == OBJ_PROJECTILE)
		return projectileAttackBoxType((const Character*)o);
	if (o->kind == OBJ_HAZARD)
		return hazardAttackBoxType((const Character*)o);
	if (o->kind == OBJ_BAXTER_LASER) // (StaticHazard.GetAttackBoxDefaultType)
		return COL_PLAYER;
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

// The victims' vulnerability boxes as the attack box pass worked them out (charVulnBoxCount, charVulnBox, its depth),
// kept for the next attacker's boxes: the same until a hit lands (charApplyAttack and all it sets off are what changes a
// character in the pass) or Chrome Dome's box puts him at his fist's depth (attackBoxBase). Speed only: a stampede's
// rats test the player's boxes, each one in turn.
#define VULN_CACHE       4
#define VULN_CACHE_BOXES 16
typedef struct {
	const Character* victim;
	uint32_t         serial;
	int              count;
	uint16_t         known; // (bit j: box j worked out)
	Rect             box[VULN_CACHE_BOXES];
	Range            depth[VULN_CACHE_BOXES];
} VulnCache;
static VulnCache gVulnCache[VULN_CACHE];
static uint32_t  gVulnSerial; // (a new one: every box kept before stale)
static int       gVulnNext;

static VulnCache* vulnCacheFor(const Character* v)
{
	for (int i = 0; i < VULN_CACHE; i++)
		if (gVulnCache[i].victim == v && gVulnCache[i].serial == gVulnSerial)
			return &gVulnCache[i];
	VulnCache* e = &gVulnCache[gVulnNext];
	gVulnNext = (gVulnNext + 1) % VULN_CACHE;
	e->victim = v;
	e->serial = gVulnSerial;
	e->count = charVulnBoxCount(v);
	e->known = 0;
	return e;
}

static bool vulnBoxCached(VulnCache* e, int j, Rect* box, Range* depth)
{
	if (j >= VULN_CACHE_BOXES) {
		*box = charVulnBox(e->victim, j, true);
		*depth = charVulnBoxDepthAt(e->victim, j);
		return !rectIsEmpty(*box);
	}
	if (!(e->known & (1u << j))) {
		e->box[j] = charVulnBox(e->victim, j, true);
		e->depth[j] = rectIsEmpty(e->box[j]) ? (Range){ 0, 0 } : charVulnBoxDepthAt(e->victim, j);
		e->known |= (uint16_t)(1u << j);
	}
	*box = e->box[j];
	*depth = e->depth[j];
	return !rectIsEmpty(*box);
}

static void doSingleAttackBox(Scene* s, Character* attacker, int boxIndex)
{
	Rect box = charAttackBox(attacker, boxIndex);
	if (attacker->boxAnimFirstPerson) // (his box set his depth: his own boxes kept are stale)
		gVulnSerial++;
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
	// (the DamageInfo the game took before the loop: the same object to the end of it, whatever the hits change in it. A
	// hit whose outcome starts another attack (FootTorch's poke, set off by one of two players at once) leaves the
	// port's slot with that attack's, or empty: the damage as the hits before left it, for the rest, then)
	DamageInfo snap = *dmgRef;
	const AttackStats* a0 = dmgRef->attack;
	int qx = box.x >> 8, qy = box.y >> 8; // Rectangle.Origin: the top-left corner
	int nx = (box.w >> 8) + 1, ny = (box.h >> 8) + 1;
	Range attDepth = { 0, 0 };
	uint32_t attDepthSerial = gVulnSerial - 1;
	for (int i = 0; i < *count; i++) {
		SceneObject* vo = list[i];
		if (!isCharacter(vo))
			continue;
		Character* victim = (Character*)vo;
		int vx = (int)vo->pos.x >> 8, vy = (int)vo->pos.y >> 8;
		if ((vx > qx ? vx - qx : qx - vx) > nx || (vy > qy ? vy - qy : qy - vy) > ny)
			continue;
		// (what doesn't change from one of its boxes to the next, before them: none of them can hit)
		if (vo == &attacker->obj || !attacker->obj.active || type == 0 ||
		    (attacker->obj.kind == OBJ_PROJECTILE && projectileIgnored(attacker) == vo))
			continue;
		uint16_t vt = vulnerabilityType(vo);
		if (!vo->active || vt == 0 || !(vt & type))
			continue;
		int hits[16], nhits = 0;
		VulnCache* vcache = vulnCacheFor(victim);
		if (attDepthSerial != gVulnSerial) { // (the attacker's depth: again after a hit)
			attDepth = charAttackBoxDepth(attacker, boxIndex);
			attDepthSerial = gVulnSerial;
		}
		for (int j = 0; j < vcache->count && nhits < 16; j++) {
			Rect vb;
			Range vd;
			if (!vulnBoxCached(vcache, j, &vb, &vd))
				continue;
			if (intersectHitboxes(box, attacker->obj.pos.y, attDepth, vb, vo->pos.y, vd))
				hits[nhits++] = j;
		}
		if (nhits == 0)
			continue;
		// ProcessAttackBoxCollisionsDetected (JumperGrabber's: its bite only touches its target)
		if (attacker->obj.kind == OBJ_ENEMY && enemyMeleeOnlyHitsTarget((const Enemy*)attacker, victim))
			continue;
		// (Player's: a sandwich attack only touches its victim)
		if (attacker->obj.kind == OBJ_PLAYER && playerSandwichOnlyHitsVictim((const Player*)attacker, victim))
			continue;
		gVulnSerial++; // (the hits change what they hit, and more)
		bool same = dmgRef->valid && dmgRef->attack == a0;
		DamageInfo dmg = same ? *dmgRef : snap;
		charFilterVulnerabilityHits(victim, &dmg, hits, nhits);
		for (int k = 0; k < nhits; k++) {
			if (hits[k] == -1)
				continue;
			const DamageInfo* d = charAttackBoxDamage(attacker, boxIndex);
			if (d && d->attack != a0)
				d = NULL; // (another attack's)
			if (!d)
				d = &dmg;
			AttackResult r = charApplyAttack(victim, s, attacker, boxIndex, d, hits[k]);
			if (vo->kind == OBJ_ENEMY)
				enemyAfterApplyAttack((Enemy*)vo, s, attacker, &r);
			if (attacker->obj.kind == OBJ_PROJECTILE)
				projectileOnAttackOutcome(attacker, s, &r);
			else if (attacker->obj.kind == OBJ_HAZARD)
				hazardOnAttackOutcome(attacker, s, &r);
			else if (attacker->obj.kind == OBJ_BAXTER_LASER) // (GameObject2d.OnAttackOutcome: nothing)
				;
			else {
				charOnAttackOutcome(attacker, s, &r);
				if (attacker->cvt->onAttackOutcome)
					attacker->cvt->onAttackOutcome(attacker, s, &r);
			}
			if (dmgRef->valid && dmgRef->attack == a0)
				snap = *dmgRef; // (as this hit left it)
		}
	}
}

// CollisionManager.DoAttackBoxCollision
static void doAttackBoxCollision(Scene* s)
{
	gVulnSerial++; // (since the last pass, everything moved)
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


// SpeechBubbleFX.Tick: its FSM (Opening 0.2 s, Opened 1.2 s with its shake, Closing: shrinking over 0.2 s, gone
// after 0.5 s)
static void speechBubbleChangeState(SpeechBubble* b, int state)
{
	b->state = state;
	b->localTimer = 0;
	if (state == BUBBLE_HIDDEN) {
		b->progress = 0;
	} else if (state == BUBBLE_OPENED) {
		b->progress = 1;
		if (b->shakeOnMessage)
			b->shakeTimer = 0.1f;
	}
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void speechBubbleTick(SpeechBubble* b, float dt)
{
	switch (b->state) {
	case BUBBLE_OPENING:
		b->localTimer += dt;
		b->progress = clamp01(b->localTimer / 0.2f);
		if (b->localTimer >= 0.2f)
			speechBubbleChangeState(b, BUBBLE_OPENED);
		break;
	case BUBBLE_OPENED:
		b->localTimer += dt;
		b->shakeTimer = fmaxf(b->shakeTimer - dt, 0);
		if (b->localTimer >= 1.2f)
			speechBubbleChangeState(b, BUBBLE_CLOSING);
		break;
	case BUBBLE_CLOSING:
		b->localTimer += dt;
		b->progress = clamp01(1 - b->localTimer / 0.2f);
		if (b->localTimer >= 0.5f)
			b->active = false; // (DisappearOnDone)
		break;
	}
}

void sceneSpawnSpeechBubble(Scene* s, float x, float y, const char* locId, bool shake)
{
	for (int i = 0; i < SCENE_MAX_BUBBLES; i++) {
		SpeechBubble* b = &s->bubbles[i];
		if (b->active)
			continue;
		// (Reset, then Start)
		memset(b, 0, sizeof(*b));
		b->active = true;
		b->x = x;
		b->y = y;
		snprintf(b->locId, sizeof(b->locId), "%s", locId);
		b->shakeOnMessage = shake;
		speechBubbleChangeState(b, BUBBLE_OPENING);
		return;
	}
}

// The static bodies as the last collision pass left them (what a body's collision with them depends on): any change,
// and what still bodies found then (StillCollision) is stale.
#define MAX_STATIC_STATES 128 // (the most a stage's recordings have: 78, Stage 3; Stage 10 has 70)
static StaticBodyState gStaticStates[MAX_STATIC_STATES];
static int             gStaticStateCount;
static const Scene*    gStaticStateScene;

static void staticBodyState(const SceneObject* o, StaticBodyState* st)
{
	memset(st, 0, sizeof(*st)); // (compared whole, padding too)
	st->o = o;
	st->kind = o->kind;
	st->pos = o->pos;
	st->active = o->active;
	if (o->kind == OBJ_BUMPER) {
		const Bumper* b = (const Bumper*)o;
		st->box = b->box;
		st->enabled = b->bodyEnabled;
		st->repulseX = !b->disableRepulseOnX;
		st->repulseY = !b->disableRepulseOnY;
	} else {
		const Breakable* b = (const Breakable*)o;
		st->box = b->c.box;
		st->enabled = b->c.bodyEnabled;
		st->type = b->c.collisionType;
		st->repulseX = !b->data->b.disableRepulseOnX;
		st->repulseY = !b->data->b.disableRepulseOnY;
	}
	// (One no body collides with, disabled, inactive or a breakable that's no PLAYFIELD body (crates, turrets): kept
	// as only that, so it moving, shaking or breaking leaves what still bodies found as it was. keptStaticBody turns
	// it down all the same.)
	if (!st->enabled || !st->active || (st->kind != OBJ_BUMPER && !(st->type & COL_PLAYFIELD))) {
		memset(st, 0, sizeof(*st));
		st->o = o;
		st->kind = o->kind;
	}
}

// At the pass's start (and after anything in it that could change them): the list against the last one's
static void checkStaticBodies(Scene* s, SceneObject* const* list, int count)
{
	bool same = gStaticStateScene == s && gStaticStateCount == count && count <= MAX_STATIC_STATES;
	for (int i = 0; i < count && i < MAX_STATIC_STATES; i++) {
		StaticBodyState st;
		staticBodyState(list[i], &st);
		if (same && memcmp(&st, &gStaticStates[i], sizeof(st)) != 0)
			same = false;
		memcpy(&gStaticStates[i], &st, sizeof(st));
	}
	gStaticStateScene = s;
	gStaticStateCount = count;
	if (!same)
		s->staticEpoch++;
}

// One of them after its own collision (it may have moved)
static void recheckStaticBody(Scene* s, const SceneObject* o)
{
	for (int i = 0; gStaticStateScene == s && i < gStaticStateCount && i < MAX_STATIC_STATES; i++)
		if (gStaticStates[i].o == o) {
			StaticBodyState st;
			staticBodyState(o, &st);
			if (memcmp(&st, &gStaticStates[i], sizeof(st)) != 0) {
				memcpy(&gStaticStates[i], &st, sizeof(st));
				s->staticEpoch++;
			}
			return;
		}
	s->staticEpoch++; // (not among them: more than are kept)
}

const StaticBodyState* sceneStaticBodyStates(const Scene* s, int* count)
{
	if (!s->staticBodies || gStaticStateScene != s || gStaticStateCount != s->staticBodyCount ||
	    gStaticStateCount > MAX_STATIC_STATES)
		return NULL;
	*count = gStaticStateCount;
	return gStaticStates;
}

void sceneTick(Scene* s, float dt)
{
	// GameInfo.Tick (the frame before's, after its stage tick): GroupAttackDelayManager's timers
	for (int i = 0; i < s->whipDelayCount; i++)
		s->whipDelayTimers[i] -= dt;
	s->tickSerial++; // (Scene2d.Tick: ResetCache)
	// (GetGameObjectsOfType<Player>: the scene list's players, in its order; Scene2d._players' order can differ once
	// players have left and come back)
	s->tickPlayerCount = 0;
	for (int i = 0; i < s->objectCount && s->tickPlayerCount < SCENE_MAX_PLAYERS; i++)
		if (s->objects[i]->kind == OBJ_PLAYER && s->objects[i]->active)
			s->tickPlayers[s->tickPlayerCount++] = (struct Player*)s->objects[i];
	// Scene2d.TickFreezeFrame: the whole scene holds (objects only get their freeze-frame tick).
	s->frozeThisFrame = s->freezeFrameDuration > 0;
	if (s->freezeFrameDuration > 0) {
		s->freezeFrameDuration -= dt;
		for (int i = 0; i < s->objectCount; i++) {
			SceneObject* o = s->objects[i];
			if (o->active && o->vt->tickFreezeFrame)
				o->vt->tickFreezeFrame(o, s, dt);
		}
		if (s->hudTick && s->hudTickInFreezeFrame) // (HUD.IgnoreFreezeFrame: the How To Play's; not MainHUD)
			s->hudTick(s, dt, s->hudTickCtx);
		return;
	}
	// (the speech bubbles, pooled objects that tick with the others: only their own state; spawned this frame, from
	// the next one, as objects added during the tick)
	for (int i = 0; i < SCENE_MAX_BUBBLES; i++)
		if (s->bubbles[i].active)
			speechBubbleTick(&s->bubbles[i], dt);
	// GameObjectLayer.Tick: the objects that may tick this frame pre-tick, then tick (one with neither: nothing to do).
	static SceneObject* toTick[SCENE_MAX_OBJECTS];
	int n = 0;
	for (int i = 0; i < s->objectCount; i++)
		if ((s->objectInfo[i] & INFO_TICK) && s->objects[i]->active)
			toTick[n++] = s->objects[i];
	for (int i = 0; i < n; i++)
		if (toTick[i]->vt->preTick)
			toTick[i]->vt->preTick(toTick[i], s);
	for (int i = 0; i < n; i++)
		if (toTick[i]->vt->tick)
			toTick[i]->vt->tick(toTick[i], s, dt);
	// CollisionManager.Tick: every enabled body moves and collides. (UpdateBodiesCache first: a body invalidated since,
	// enabled with something to collide with, is tested from then on, until it's found disabled; one isn't tested
	// otherwise, even with a mask set since.)
	for (int i = 0; i < s->invalidatedCount; i++) {
		SceneObject* o = s->invalidated[i];
		if (!sceneHasBody(o))
			continue;
		Character* c = (Character*)o;
		if (!c->bodyEnabled)
			c->inBodyTest = false;
		else if (c->collisionMask != 0)
			c->inBodyTest = true;
	}
	// (the static bodies every body collides with: listed once, in the tick list's place, which is done with)
	int statics = 0;
	for (int i = 0; i < s->objectCount; i++) {
		ObjectKind kind = sceneKindAt(s, i);
		if (kind == OBJ_BUMPER || kind == OBJ_BREAKABLE)
			toTick[statics++] = s->objects[i];
	}
	s->staticBodies = toTick;
	s->staticBodyCount = statics;
	checkStaticBodies(s, toTick, statics);
	for (int i = 0; i < s->objectCount; i++) {
		uint16_t info = s->objectInfo[i];
		ObjectKind kind = (ObjectKind)(info & SCENE_INFO_KIND);
		if (info & INFO_BODY) {
			SceneObject* o = s->objects[i];
			charCollide((Character*)o, s, dt);
			if (kind == OBJ_PLAYER && s->staticBodies)
				checkStaticBodies(s, s->staticBodies, s->staticBodyCount);
			// (a body's collision moves only itself: a static one may have)
			if (kind == OBJ_BREAKABLE && s->staticBodies)
				recheckStaticBody(s, o);
		} else if (kind == OBJ_PICKUP && s->objects[i]->active) {
			pickupMove((Pickup*)s->objects[i], dt);
		}
	}
	s->staticBodies = NULL;
	// (TestBodyCollisions, once every body has moved: a player's body touches the room exits' triggers, where they
	// all are now; the exit's players set off from there)
	for (int i = 0; i < s->objectCount; i++)
		if ((s->objectInfo[i] & INFO_BODY) && (ObjectKind)(s->objectInfo[i] & SCENE_INFO_KIND) == OBJ_PLAYER)
			for (int k = 0; k < s->objectCount; k++)
				if (sceneKindAt(s, k) == OBJ_ROOM_EXIT)
					roomExitCollide((RoomExit*)s->objects[k], s, (struct Player*)s->objects[i]);
	doAttackBoxCollision(s);
	if (s->hudTick)
		s->hudTick(s, dt, s->hudTickCtx);
	if (!s->skipPostTick) // (Scene2d.Tick: not once the HUD's tick has paused the scene)
		playfieldPostTick(s, dt);
}

void scenePostTick(Scene* s, float dt) { playfieldPostTick(s, dt); }

// Playfield.PostTick: GameObjectLayer.PostTick, then screen visibility and the held objects' links
static void playfieldPostTick(Scene* s, float dt)
{
	processRemoval(s);
	for (int i = 0; i < s->objectCount; i++) {
		if (!(s->objectInfo[i] & INFO_POST))
			continue;
		SceneObject* o = s->objects[i];
		if (o->active && o->initialized)
			o->vt->postTick(o, s, dt);
	}
	for (int i = 0; i < s->objectCount; i++) {
		if (!(s->objectInfo[i] & INFO_VIS))
			continue;
		SceneObject* o = s->objects[i];
		if (o->active) {
			o->vt->updateVisibility(o, s);
			o->animAudible = o->visibleOnScreen; // (AnimatedGameObject.IsAudibleOnScreen: its animator told)
		}
	}
	// GameObject2d.UpdateChildLink: held objects follow their holders' moves
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (!o->active)
			continue;
		SceneObject* l = o->link;
		if (!l || !l->active)
			continue;
		if (l->pos.x != o->linkPrevious.x || l->pos.y != o->linkPrevious.y || l->pos.z != o->linkPrevious.z) {
			o->pos.x += l->pos.x - o->linkPrevious.x;
			o->pos.y += l->pos.y - o->linkPrevious.y;
			o->pos.z += l->pos.z - o->linkPrevious.z;
			o->linkPrevious = l->pos;
			sceneInvalidate(s, o);
		}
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
	if (duration > 0 && !s->disableCameraShake) {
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

// ---- ColorOverlayGameObject ----

void colorOverlayStartFlash(ColorOverlay* o, const uint8_t blendStart[4], const uint8_t blendEnd[4], float blendDuration,
                            float opacity, float totalDuration)
{
	o->flashTimer = o->flashBlendTimer = 0;
	memcpy(o->flashBlendStart, blendStart, 4);
	memcpy(o->flashBlendEnd, blendEnd, 4);
	o->flashBlendDuration = blendDuration;
	o->flashOpacity = opacity;
	o->flashDuration = totalDuration;
}

// ColorHelper.AlphaBlendMerge
static void alphaBlendMerge(uint8_t out[4], const uint8_t dest[4], const uint8_t source[4], int opacity)
{
	int num = source[3] * opacity / 255;
	int num2 = num + (255 - num) * dest[3] / 255;
	num = num2 != 0 ? num * 255 / num2 : 0;
	uint8_t r[4];
	for (int k = 0; k < 3; k++)
		r[k] = (uint8_t)(((255 - num) * dest[k] + num * source[k]) / 255);
	r[3] = (uint8_t)(num2 > 255 ? 255 : num2);
	memcpy(out, r, 4);
}

static float clamp01f(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// ColorOverlayGameObject.TickFlash
static void colorOverlayTick(ColorOverlay* o, const uint8_t ambient[4], float dt)
{
	o->flashTimer += dt;
	o->flashBlendTimer += dt;
	uint8_t color[4];
	memcpy(color, ambient, 4);
	if (o->flashTimer < o->flashDuration) {
		float b = o->flashBlendDuration > 0 ? o->flashBlendTimer * 255.0f / o->flashBlendDuration : 255.0f;
		b = b < 0 ? 0 : b > 255 ? 255 : b;
		uint8_t c2[4];
		alphaBlendMerge(c2, o->flashBlendStart, o->flashBlendEnd, (int)b);
		// (Color.WithAlpha: the float color's alpha, as a byte)
		c2[3] = (uint8_t)(clamp01f(o->flashDuration > 0 ? o->flashTimer / o->flashDuration * o->flashOpacity : 1) * 255.0f);
		alphaBlendMerge(color, color, c2, 255);
	}
	memcpy(o->output, color, 4);
}

void sceneTickColorOverlays(Scene* s, float dt)
{
	colorOverlayTick(&s->backgroundOverlay, s->backgroundAmbient, dt);
	colorOverlayTick(&s->foregroundOverlay, s->foregroundAmbient, dt);
}

void sceneUpdateCameraShake(Scene* s, float dt)
{
	if (s->shakeTimer <= 0 || s->disableCameraShake) {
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

void sceneFaderStart(Scene* s, float duration, const uint8_t color[4])
{
	if (duration > 0) {
		s->faderDuration = duration;
		s->faderTimer = duration;
		s->faderState = FADER_FADING_OUT;
	} else {
		s->faderState = FADER_FADED_OUT;
	}
	memcpy(s->faderColor, color, 4);
}

void sceneFaderStop(Scene* s, float duration, const uint8_t color[4])
{
	if (duration > 0) {
		s->faderState = FADER_FADING_IN;
		s->faderDuration = duration;
		s->faderTimer = duration;
	} else {
		s->faderState = FADER_FADED_IN;
	}
	memcpy(s->faderColor, color, 4);
}

void sceneFaderTick(Scene* s, float dt)
{
	if (s->faderState == FADER_FADING_IN || s->faderState == FADER_FADING_OUT) {
		s->faderTimer -= dt;
		if (s->faderTimer <= 0)
			s->faderState = s->faderState != FADER_FADING_IN ? FADER_FADED_OUT : FADER_FADED_IN;
	}
}

float sceneFaderIntensity(const Scene* s)
{
	float progress = 0;
	if (s->faderDuration != 0) {
		progress = s->faderTimer / s->faderDuration;
		progress = progress < 0 ? 0 : progress > 1 ? 1 : progress;
	}
	switch (s->faderState) {
	case FADER_FADED_OUT: return 1;
	case FADER_FADING_OUT: return 1 - progress;
	case FADER_FADING_IN: return progress;
	default: return 0;
	}
}

ContextFade gContextFade;

void fxSnapStatics(void);
void combatSnapStatics(void);
void enemySnapStatics(void);

void sceneSnapStatics(void)
{
	SNAP_STATIC(gContextFade, ContextFade);
	SNAP_STATIC(gRandom, Random);
	SNAP_STATIC(gSettings, GameSettings); // (the randomized effects' lists are shuffled in it)
	SNAP_STATIC(gContextLoading, bool);   // (the animations' sounds off while it's on: their picks draw from gRandom)
	fxSnapStatics();
	combatSnapStatics();
	enemySnapStatics();
}

void sceneSnapCachesClear(void)
{
	memset(gVulnCache, 0, sizeof(gVulnCache));
	gVulnSerial++;
	gVulnNext = 0;
	gStaticStateCount = 0;
	gStaticStateScene = NULL;
}

void sceneSnapRestored(void)
{
	sceneSnapCachesClear();
	if (gSurvival) // (survival's objects found by address: at new ones now)
		survivalSnapRestored(gSurvival);
}

void contextFadeReset(void)
{
	memset(&gContextFade, 0, sizeof(gContextFade));
	gContextFade.state = FADER_FADED_IN;
	gContextFade.color[3] = 255;
}

void contextFadeOut(float duration, const uint8_t color[4])
{
	gContextFade.changed = true; // (the Fadestate setter)
	gContextFade.requestFadeOut = true;
	if (duration > 0) {
		gContextFade.duration = duration;
		gContextFade.timer = duration;
		gContextFade.state = FADER_FADING_OUT;
	} else {
		gContextFade.state = FADER_FADED_OUT;
	}
	memcpy(gContextFade.color, color, 4);
}

void contextFadeIn(float duration)
{
	gContextFade.changed = true;
	gContextFade.requestFadeOut = false;
	if (duration > 0) {
		gContextFade.state = FADER_FADING_IN;
		gContextFade.duration = duration;
		gContextFade.timer = duration;
	} else {
		gContextFade.state = FADER_FADED_IN;
	}
}

void contextFadeTick(float dt)
{
	gContextFade.changed = false;
	if (gContextFade.state == FADER_FADING_IN || gContextFade.state == FADER_FADING_OUT) {
		gContextFade.timer -= dt;
		if (gContextFade.timer <= 0) {
			gContextFade.state = gContextFade.state != FADER_FADING_IN ? FADER_FADED_OUT : FADER_FADED_IN;
			gContextFade.changed = true;
		}
	}
}

float contextFadeIntensity(void)
{
	float progress = 0;
	if (gContextFade.duration != 0) {
		progress = gContextFade.timer / gContextFade.duration;
		progress = progress < 0 ? 0 : progress > 1 ? 1 : progress;
	}
	switch (gContextFade.state) {
	case FADER_FADED_OUT: return 1;
	case FADER_FADING_OUT: return 1 - progress;
	case FADER_FADING_IN: return progress;
	default: return 0;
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

// ParisMath.GetMinimumIntersectionDepth on one axis: zero unless the spans overlap.
static bool spansOverlap(float a, float wa, float b, float wb)
{
	float ha = wa / 2.0f, hb = wb / 2.0f;
	float d = (a + ha) - (b + hb);
	float m = fabsf(ha) + fabsf(hb);
	if (fabsf(d) >= m)
		return false;
	return (d > 0 ? m - d : -m - d) != 0;
}

bool sceneRectCollidesWithPlayfield(const Scene* s, Rect r, uint16_t mask) { return sceneRectCollidesWithPlayfieldEx(s, r, mask, false); }

static bool rectCollides(const Scene* s, Rect r, uint16_t mask, bool ignoreFallThru, bool testWithObjects);
bool sceneRectCollidesWithPlayfieldEx(const Scene* s, Rect r, uint16_t mask, bool ignoreFallThru)
{
	return rectCollides(s, r, mask, ignoreFallThru, true);
}

bool sceneRectCollidesWithTiles(const Scene* s, Rect r, uint16_t mask, bool ignoreFallThru)
{
	return rectCollides(s, r, mask, ignoreFallThru, false);
}

static bool rectCollides(const Scene* s, Rect r, uint16_t mask, bool ignoreFallThru, bool testWithObjects)
{
	const CollisionMap* m = s->map;
	int ts = m->tileSize;
	float bottom = (float)(r.y + r.h > r.y ? r.y + r.h : r.y);
	int x0 = (int)((float)r.x / (float)ts);
	int y0 = (int)((bottom - (float)abs(r.h)) / (float)ts);
	x0 = x0 < 0 ? 0 : x0;
	y0 = y0 < 0 ? 0 : y0;
	int x1 = (int)ceilf((float)(r.x + r.w) / (float)ts) - 1, y1 = (int)ceilf(bottom / (float)ts) - 1;
	int mx = m->width > 0 ? m->width - 1 : 0, my = m->height > 0 ? m->height - 1 : 0;
	x1 = x1 < mx ? x1 : mx;
	y1 = y1 < my ? y1 : my;
	for (int i = y0; i <= y1; i++)
		for (int j = x0; j <= x1; j++) {
			uint16_t t = mapTileMask(m, i * m->width + j);
			if (!(t & mask) || (t & 0x0040) || (t & 0x0010) || (ignoreFallThru && (t & 0x0008))) // (QUICKSAND, MODIFY_SPEED, FALLTHRU)
				continue;
			if (spansOverlap((float)r.x, (float)r.w, (float)(j * ts), (float)ts) &&
			    spansOverlap((float)r.y, (float)r.h, (float)(i * ts), (float)ts))
				return true;
		}
	// testWithObjects: the PLAYFIELD bodies too (bumpers and playfield breakables: PHYSICALS, which every caller's
	// mask shares)
	for (int i = 0; testWithObjects && i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		BodyBox b;
		if (o->kind == OBJ_BUMPER && ((const Bumper*)o)->bodyEnabled)
			b = ((const Bumper*)o)->box;
		else if (o->kind == OBJ_BREAKABLE && ((const Character*)o)->bodyEnabled && (((const Character*)o)->collisionType & COL_PLAYFIELD))
			b = ((const Character*)o)->box;
		else
			continue;
		if (spansOverlap((float)r.x, (float)r.w, o->pos.x + (float)b.x, (float)b.w) &&
		    spansOverlap((float)r.y, (float)r.h, o->pos.y + (float)b.y, (float)b.h))
			return true;
	}
	return false;
}
