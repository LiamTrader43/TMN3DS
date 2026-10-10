// Play mode: a character fighting through a stage: the stage's scene (its enemies, camera blocks, spawners,
// breakables and projectiles, from the level file) with collision and the stage's camera path.
//
// The game's controls, laid out by button position like a standard controller (A bottom = jump,
// X left = attack, B right = dodge):
//   Circle Pad / D-pad  move (double-tap a side to sprint)
//   B                   jump (tap again quickly for a super jump)
//   Y                   attack (hold for a heavy swing; with jump for a rising kick)
//   A                   dodge (backflip; toward where you face, a round-off)
//   START               pause menu: stage and character choice, collision overlay, quit
// (Special and taunt, the game's top face button and right shoulder, come with their moves.)
#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "anim.h"
#include "audio.h"
#include "hud.h"
#include "titlecard.h"
#include "ending.h"
#include "breakable.h"
#include "camblock.h"
#include "camera.h"
#include "completion.h"
#include "character_format.h"
#include "data.h"
#include "enemy.h"
#include "player.h"
#include "projectile.h"
#include "scene.h"
#include "settings.h"
#include "fx.h"
#include "particles.h"
#include "font.h"
#include "pickup.h"
#include "cutscene.h"
#include "spawner.h"
#include "trigger.h"
#include "stage.h"
#include "viewers.h"
#include "../include/level_format.h"

// GamePlayerInfo.SelectedPalette starts at 1 (row 0 is the editor's debug palette).
#define DEFAULT_PALETTE 1
// BasicAnimatedGameObject.ShaderPaletteIndex's default, for objects without their own.
#define OBJECT_PALETTE 1
// Effects and particles: AnimatedGameObject.Reset's CurrentAnimationTextureID (0).
#define FX_PALETTE 0
// The original runs a fixed 60 updates per second; so does this, one per 3DS frame.
#define FRAME_TIME (1.0f / 60.0f)
#define VIEW_FOLLOW 10.0f  // how quickly the 3DS view slides within the camera frame
// How much of the player the 3DS view keeps visible when sliding within the frame.
#define VIEW_SIDE_ROOM 48
#define VIEW_HEAD_ROOM 72
#define VIEW_FEET_ROOM 12
// Global settings and the characters' class settings are the same in every level; stages without a level
// file of their own (not ported yet) take them from this one.
#define SETTINGS_LEVEL "level/Stage_01.lvl"

// ---- Input ----

// Face buttons for the game's player actions.
#define BUTTON_JUMP     KEY_B
#define BUTTON_ATTACK   KEY_Y
#define BUTTON_BACKFLIP KEY_A
#define BUTTON_SPECIAL  KEY_X // (the pad's top face button, as in the game)
#define BUTTON_TAUNT    KEY_L

// The game reads the movement stick through FNA's circular dead zone, then counts each direction once
// its axis passes 0.5 (the player input actions' dead zone); "just pressed" is an axis passing it this
// frame. The Circle Pad stands in for the stick.
#define STICK_RANGE 156.0f
#define FNA_STICK_DEAD_ZONE (7849.0f / 32768.0f)
#define STICK_ACTION_DEAD_ZONE 0.5f

static float signf(float v) { return (float)((v > 0) - (v < 0)); }

static void readStick(float* x, float* y)
{
	circlePosition cp;
	hidCircleRead(&cp);
	float sx = cp.dx / STICK_RANGE, sy = cp.dy / STICK_RANGE;
	float len = sqrtf(sx * sx + sy * sy);
	if (len <= FNA_STICK_DEAD_ZONE) {
		*x = *y = 0;
		return;
	}
	float k = fminf((len - FNA_STICK_DEAD_ZONE) / (1 - FNA_STICK_DEAD_ZONE), 1) / len;
	*x = sx * k;
	*y = sy * k;
}

// InputManagerBase.GetDirectionFromStick for one axis.
static float stickAxis(float v, float old, bool justPressed)
{
	const float t = STICK_ACTION_DEAD_ZONE;
	if (v < -t) {
		if (!justPressed || signf(v) != (old > -t ? 0 : signf(old)))
			return v;
	} else if (v > t && (!justPressed || signf(v) != (old < t ? 0 : signf(old)))) {
		return v;
	}
	return 0;
}

static PlayerInput readInput(float* oldStickX, float* oldStickY)
{
	PlayerInput in = { 0 };
	u32 held = hidKeysHeld(), down = hidKeysDown();
	float sx, sy;
	readStick(&sx, &sy);
	in.analogX = stickAxis(sx, *oldStickX, false);
	in.analogY = stickAxis(sy, *oldStickY, false);
	in.analogPressedX = stickAxis(sx, *oldStickX, true);
	in.analogPressedY = stickAxis(sy, *oldStickY, true);
	*oldStickX = sx;
	*oldStickY = sy;
	in.digitalX = ((held & KEY_DRIGHT) ? 1 : 0) - ((held & KEY_DLEFT) ? 1 : 0);
	in.digitalY = ((held & KEY_DUP) ? 1 : 0) - ((held & KEY_DDOWN) ? 1 : 0);
	in.digitalPressedX = ((down & KEY_DRIGHT) ? 1 : 0) - ((down & KEY_DLEFT) ? 1 : 0);
	in.digitalPressedY = ((down & KEY_DUP) ? 1 : 0) - ((down & KEY_DDOWN) ? 1 : 0);
	static const struct { u32 key; uint8_t button; } kButtons[] = {
		{ BUTTON_JUMP, PLAYER_BUTTON_JUMP }, { BUTTON_ATTACK, PLAYER_BUTTON_ATTACK }, { BUTTON_BACKFLIP, PLAYER_BUTTON_BACKFLIP },
		{ BUTTON_SPECIAL, PLAYER_BUTTON_SPECIAL }, { BUTTON_TAUNT, PLAYER_BUTTON_TAUNT },
	};
	for (size_t i = 0; i < sizeof(kButtons) / sizeof(kButtons[0]); i++) {
		if (held & kButtons[i].key)
			in.held |= kButtons[i].button;
		if (down & kButtons[i].key)
			in.pressed |= kButtons[i].button;
	}
	return in;
}

// ---- Animation sets ----

// Game logic needs only a set's data, loaded with the level. Drawing needs its sheets in the object's
// palette row: loaded the first time something is drawn with them (the level's pools reference many sets,
// mostly projectiles that never appear), except the enemies', loaded up front so fights don't stall.
#define MAX_DATA_SETS  160
#define MAX_SHEET_SETS 256

typedef struct {
	char    path[96];
	AnimSet set;
	bool    ok;
} DataSet;

typedef struct {
	const AnimSet* data;
	int            row;
	AnimSet        view;
	bool           ok;
} SheetSet;

static DataSet  gDataSets[MAX_DATA_SETS];
static int      gDataSetCount;
static SheetSet gSheetSets[MAX_SHEET_SETS];
static int      gSheetSetCount;

static const AnimSet* dataSet(const char* path)
{
	for (int i = 0; i < gDataSetCount; i++)
		if (!strcmp(gDataSets[i].path, path))
			return gDataSets[i].ok ? &gDataSets[i].set : NULL;
	if (gDataSetCount >= MAX_DATA_SETS)
		return NULL;
	DataSet* d = &gDataSets[gDataSetCount++];
	snprintf(d->path, sizeof(d->path), "%s", path);
	size_t size;
	void* blob = dataReadFile(path, &size);
	d->ok = blob && animDataParse(&d->set, blob, size); // (a failed parse frees the blob)
	return d->ok ? &d->set : NULL;
}

// The palette rows the level draws each paletted set in (its enemies' ShaderPaletteIndex): a set drawn in
// several shares one copy of its sheets between them (animLoadSheetsShared).
#define MAX_SET_ROWS 64
typedef struct {
	const AnimSet* data;
	int            rows[8];
	int            count;
} SetRows;
static SetRows gSetRows[MAX_SET_ROWS];
static int     gSetRowsCount;

static void useSetRow(const AnimSet* data, int row)
{
	if (!data || !data->palettes)
		return;
	SetRows* e = NULL;
	for (int i = 0; i < gSetRowsCount && !e; i++)
		if (gSetRows[i].data == data)
			e = &gSetRows[i];
	if (!e) {
		if (gSetRowsCount >= MAX_SET_ROWS)
			return;
		e = &gSetRows[gSetRowsCount++];
		*e = (SetRows){ .data = data };
	}
	for (int i = 0; i < e->count; i++)
		if (e->rows[i] == row)
			return;
	if (e->count < (int)(sizeof(e->rows) / sizeof(e->rows[0])))
		e->rows[e->count++] = row;
}

static const AnimSet* sheetSet(const AnimSet* data, int row)
{
	if (!data)
		return NULL;
	for (int i = 0; i < gSheetSetCount; i++)
		if (gSheetSets[i].data == data && gSheetSets[i].row == row)
			return gSheetSets[i].ok ? &gSheetSets[i].view : NULL;
	if (gSheetSetCount >= MAX_SHEET_SETS)
		return NULL;
	SheetSet* v = &gSheetSets[gSheetSetCount++];
	v->data = data;
	v->row = row;
	const SetRows* e = NULL;
	for (int i = 0; i < gSetRowsCount && !e; i++)
		if (gSetRows[i].data == data)
			e = &gSetRows[i];
	bool listed = false;
	for (int i = 0; e && i < e->count; i++)
		listed |= e->rows[i] == row;
	if (listed && e->count > 1) {
		// Another of its rows already loaded: share its sheets.
		const AnimSet* owner = NULL;
		for (int i = 0; i < gSheetSetCount - 1 && !owner; i++)
			if (gSheetSets[i].data == data && gSheetSets[i].ok && !gSheetSets[i].view.sharesSheets)
				for (int k = 0; k < e->count; k++)
					if (e->rows[k] == gSheetSets[i].row)
						owner = &gSheetSets[i].view;
		v->ok = animLoadSheetsShared(&v->view, data, row, e->rows, e->count, owner);
	} else {
		v->ok = animLoadSheets(&v->view, data, row);
	}
	return v->ok ? &v->view : NULL;
}

// Out of memory for a sheet: frees the effects' sheet drawn longest ago (not this frame or the last). Effects
// come and go; characters' and the stage's sheets stay.
static bool evictEffectSheet(void)
{
	uint32_t now = animFrameStamp(), best = UINT32_MAX;
	AnimSet* bestSet = NULL;
	int bestSheet = -1;
	for (int i = 0; i < gSheetSetCount; i++) {
		AnimSet* v = &gSheetSets[i].view;
		if (!gSheetSets[i].ok || gSheetSets[i].row != FX_PALETTE || !v->sheetState || v->masks || v->sharesSheets)
			continue;
		for (int k = 0; k < v->hdr->sheetCount; k++)
			if (v->sheetState[k] == 1 && v->sheetUsed[k] + 1 < now && v->sheetUsed[k] < best) {
				best = v->sheetUsed[k];
				bestSet = v;
				bestSheet = k;
			}
	}
	if (!bestSet)
		return false;
	C3D_TexDelete(&((C3D_Tex*)bestSet->sheets)[bestSheet]);
	memset(&((C3D_Tex*)bestSet->sheets)[bestSheet], 0, sizeof(C3D_Tex));
	bestSet->sheetState[bestSheet] = 0;
	return true;
}

// Loads a set's sheets up front: all of them, or (anims non-NULL) those of the named animations.
static void preloadSheets(const AnimSet* data, int row, const char* const* anims, int animCount)
{
	AnimSet* v = (AnimSet*)sheetSet(data, row);
	if (!v)
		return;
	if (!anims) {
		animLoadAllSheets(v);
		return;
	}
	for (int i = 0; i < animCount; i++)
		animLoadAnimSheets(v, animFind(v, anims[i]));
}

static void preloadAllSheets(const AnimSet* data, int row) { preloadSheets(data, row, NULL, 0); }

static void freeSets(void)
{
	for (int i = 0; i < gSheetSetCount; i++)
		if (gSheetSets[i].ok)
			animFreeSheets(&gSheetSets[i].view);
	for (int i = 0; i < gDataSetCount; i++)
		if (gDataSets[i].ok)
			animDataFree(&gDataSets[i].set);
	gSheetSetCount = gDataSetCount = 0;
	gSetRowsCount = 0;
}

// ---- Level ----

typedef struct {
	void*                blob;        // the level file
	const LvlHeader*     lh;
	const LvlPlayerClass* classes;
	LevelGroups          groups;
	Enemy*               enemies;
	Projectile*          projectiles;
	Breakable*           breakables;
	AnimatedSpawner*     spawners;
	CamBlock*            blocks;
	WaveProxy*           proxies;
	Bumper*              bumpers;
	Trigger3D*           triggers;
	FX*                  fxs;
	ParticleFX*          particleFXs;
	BasicAnim*           basicAnims;
	Pickup*              pickups;
	const char**         basicLayers;  // each BasicAnim's render priority, once linked to its stage anim (else NULL)
	int*                 basicRows;    // ...and its palette row
	CutscenePlayer*      cutscenePlayers;
	CutsceneLibrary      cutsceneLib;
	const AnimSet**      patternSets;
	ParticleLibrary      particles;
	CameraObject         camObj;
} Level;
static Level gLevel;

static void* readLevel(const char* path)
{
	size_t size;
	LvlHeader* lh = dataReadFile(path, &size);
	if (lh && (size < sizeof(*lh) || lh->magic != LVL_MAGIC || lh->version != LVL_VERSION)) {
		free(lh);
		lh = NULL;
	}
	return lh;
}

static void levelFree(Level* L)
{
	if (L->enemies)
		for (uint32_t i = 0; i < L->lh->enemyCount; i++)
			free(L->enemies[i].c.hits);
	if (L->projectiles)
		for (uint32_t i = 0; i < L->lh->projectileCount; i++) {
			free(L->projectiles[i].c.hits);
			projectileFree(&L->projectiles[i]);
		}
	if (L->breakables)
		for (uint32_t i = 0; i < L->lh->breakableCount; i++)
			free(L->breakables[i].c.hits);
	free(L->enemies);
	free(L->projectiles);
	free(L->breakables);
	free(L->spawners);
	free(L->blocks);
	free(L->proxies);
	free(L->bumpers);
	free(L->triggers);
	if (L->particleFXs)
		for (uint32_t i = 0; i < L->lh->particleFXCount; i++)
			particleFXFree(&L->particleFXs[i]);
	free(L->fxs);
	free(L->particleFXs);
	free(L->basicAnims);
	free(L->pickups);
	free(L->basicLayers);
	free(L->basicRows);
	if (L->cutscenePlayers)
		for (uint32_t i = 0; i < L->lh->cutscenePlayerCount; i++)
			cutscenePlayerFree(&L->cutscenePlayers[i]);
	free(L->cutscenePlayers);
	free((void*)L->patternSets);
	free(L->blob);
	memset(L, 0, sizeof(*L));
}

// Level objects not ported yet that still take part in waves (ICameraBlockWaveObject).
static bool isWaveObjectType(const char* type)
{
	return !strcmp(type, "CutscenePlayer") || !strcmp(type, "AnimatedSpawner") || !strcmp(type, "Breakable") ||
	       !strcmp(type, "Throwable");
}

static const LvlPlayerClass* levelPlayerClass(const Level* L, const char* name)
{
	for (uint32_t k = 0; L->lh && k < L->lh->playerClassCount; k++)
		if (!strcmp(L->classes[k].name, name))
			return &L->classes[k];
	return NULL;
}

// Loads the sheets of a pool's effect up front (an FX's animation set, or only the named animations of it; or a
// ParticleFX's particles').
static void preloadFXAnims(const Level* L, Scene* s, const char* path, const char* const* anims, int animCount)
{
	int pool = scenePoolIndex(s, path);
	if (pool < 0 || s->pools[pool].count == 0)
		return;
	const SceneObject* o = s->pools[pool].objects[0];
	if (o->kind == OBJ_FX) {
		preloadSheets(((const FX*)o)->anim.set, FX_PALETTE, anims, animCount);
	} else if (o->kind == OBJ_PARTICLEFX) {
		const ParticleFX* pfx = (const ParticleFX*)o;
		for (int i = 0; i < pfx->systemCount; i++) {
			const LvlParticleProject* pr = pfx->systems[i].project;
			for (int q = 0; q < pr->particlePatternCount; q++)
				preloadSheets(L->patternSets[pr->firstParticlePattern + q], FX_PALETTE, NULL, 0);
		}
	}
}

static void preloadFX(const Level* L, Scene* s, const char* path) { preloadFXAnims(L, s, path, NULL, 0); }

// The sheets of the projectile an attack shoots (directly, or through its projectile attack).
static void preloadAttackProjectile(const Level* L, Scene* s, const AttackStats* a)
{
	for (int k = 0; k < 2 && a; k++) {
		if (a->projectilePath[0]) {
			int pool = scenePoolIndex(s, a->projectilePath);
			if (pool >= 0 && s->pools[pool].count > 0 && s->pools[pool].objects[0]->kind == OBJ_PROJECTILE) {
				const Projectile* pr = (const Projectile*)s->pools[pool].objects[0];
				preloadSheets(pr->c.anim.set, OBJECT_PALETTE, NULL, 0);
				// (and its trail's particles)
				if (pr->hasTrail) {
					const LvlParticleProject* tp = pr->trail.systems[0].project;
					for (int q = 0; q < tp->particlePatternCount; q++)
						preloadSheets(L->patternSets[tp->firstParticlePattern + q], FX_PALETTE, NULL, 0);
				}
			}
		}
		a = a->projectileAttack >= 0 ? attackAt(s->attacks, a->projectileAttack) : NULL;
	}
}

// ...and those of every effect an animation set's "SpawnFX:" events spawn.
static void preloadAnimEventFX(const Level* L, Scene* s, const AnimSet* set)
{
	if (!set)
		return;
	for (uint32_t i = 0; i < set->hdr->msgCount; i++) {
		if (set->msgs[i].kind != TANM_MSG_EVENT)
			continue;
		const char* ev = animString(set, set->msgs[i].data);
		if (strncmp(ev, "SpawnFX:", 8) != 0)
			continue;
		char path[80];
		const char* end = strchr(ev + 8, ':');
		snprintf(path, sizeof(path), "FX\\%.*s", end ? (int)(end - (ev + 8)) : (int)strlen(ev + 8), ev + 8);
		preloadFX(L, s, path);
	}
}

// The level file's settings and classes; with `objects`, also its objects, joining the scene in the game's
// order, and its pools. Returns false (with the path that failed) when an animation set can't be read.
static bool levelLoad(Level* L, void* blob, bool objects, Scene* s, const AttackList* attacks, const char** failed)
{
	memset(L, 0, sizeof(*L));
	L->blob = blob;
	const uint8_t* lvl = blob;
	const LvlHeader* lh = L->lh = blob;
	L->classes = (const LvlPlayerClass*)(lvl + lh->playerClassesOffset);
	gSettings = *(const LvlSettings*)(lvl + lh->settingsOffset);
	flashBuildSettingsAnims();
	if (!objects)
		return true;

	const LvlObject* objs = (const LvlObject*)(lvl + lh->objectsOffset);
	const LvlEnemy* enemies = (const LvlEnemy*)(lvl + lh->enemiesOffset);
	const LvlCamBlock* blocks = (const LvlCamBlock*)(lvl + lh->camBlocksOffset);
	const LvlWave* waves = (const LvlWave*)(lvl + lh->wavesOffset);
	const LvlSpawner* spawnerData = (const LvlSpawner*)(lvl + lh->spawnersOffset);
	const LvlPool* poolData = (const LvlPool*)(lvl + lh->poolsOffset);
	const LvlProjectile* projData = (const LvlProjectile*)(lvl + lh->projectilesOffset);
	const LvlBreakable* brkData = (const LvlBreakable*)(lvl + lh->breakablesOffset);
	const LvlEquipPair* equipPairs = (const LvlEquipPair*)(lvl + lh->equipPairsOffset);
	const LvlTrigger3D* trigData = (const LvlTrigger3D*)(lvl + lh->trigger3DsOffset);
	const LvlFX* fxData = (const LvlFX*)(lvl + lh->fxOffset);
	const LvlParticleFX* pfxData = (const LvlParticleFX*)(lvl + lh->particleFXOffset);
	const LvlBasicAnim* basicData = (const LvlBasicAnim*)(lvl + lh->basicAnimsOffset);
	enemySetBossGroups(&L->groups);
	enemySetDizzySet(dataSet("anim/FX/Dizzy/Dizzy.anm"));
	L->groups = (LevelGroups){ (const LvlGroup*)(lvl + lh->groupsOffset), (const int32_t*)(lvl + lh->groupMembersOffset),
	                           (int)lh->groupCount };
	int nall = (int)lh->objectCount, nobj = 0; // all objects (pooled ones last); the scene's own
	while (nobj < nall && !(objs[nobj].flags & LVL_OBJ_POOLED))
		nobj++;
	L->enemies = calloc(lh->enemyCount ? lh->enemyCount : 1, sizeof(Enemy));
	L->projectiles = calloc(lh->projectileCount ? lh->projectileCount : 1, sizeof(Projectile));
	L->breakables = calloc(lh->breakableCount ? lh->breakableCount : 1, sizeof(Breakable));
	L->spawners = calloc(lh->spawnerCount ? lh->spawnerCount : 1, sizeof(AnimatedSpawner));
	L->blocks = calloc(lh->camBlockCount ? lh->camBlockCount : 1, sizeof(CamBlock));
	L->proxies = calloc(nobj ? nobj : 1, sizeof(WaveProxy));
	L->bumpers = calloc(nobj ? nobj : 1, sizeof(Bumper));
	L->triggers = calloc(lh->trigger3DCount ? lh->trigger3DCount : 1, sizeof(Trigger3D));
	L->fxs = calloc(lh->fxCount ? lh->fxCount : 1, sizeof(FX));
	L->particleFXs = calloc(lh->particleFXCount ? lh->particleFXCount : 1, sizeof(ParticleFX));
	L->basicAnims = calloc(lh->basicAnimCount ? lh->basicAnimCount : 1, sizeof(BasicAnim));
	L->pickups = calloc(lh->pickupCount ? lh->pickupCount : 1, sizeof(Pickup));
	L->basicLayers = calloc(lh->basicAnimCount ? lh->basicAnimCount : 1, sizeof(const char*));
	L->basicRows = calloc(lh->basicAnimCount ? lh->basicAnimCount : 1, sizeof(int));
	L->cutscenePlayers = calloc(lh->cutscenePlayerCount ? lh->cutscenePlayerCount : 1, sizeof(CutscenePlayer));
	L->cutsceneLib = (CutsceneLibrary){
		(const LvlCutscene*)(lvl + lh->cutscenesOffset), (const LvlCutsceneCast*)(lvl + lh->cutsceneCastsOffset),
		(const LvlCutsceneAction*)(lvl + lh->cutsceneActionsOffset),
		(const LvlCutsceneVO*)(lvl + lh->cutsceneVOsOffset),
	};
	L->patternSets = calloc(lh->particlePatternCount ? lh->particlePatternCount : 1, sizeof(AnimSet*));
	if (!L->fxs || !L->particleFXs || !L->basicAnims || !L->pickups || !L->patternSets || !L->triggers || !L->enemies || !L->projectiles || !L->breakables || !L->spawners || !L->blocks || !L->proxies || !L->bumpers) {
		*failed = "(out of memory)";
		return false;
	}
	// The particle systems' data, with each pattern's animation set.
	L->particles = (ParticleLibrary){
		.projects = (const LvlParticleProject*)(lvl + lh->particleProjectsOffset),
		.emitterInstances = (const LvlEmitterInstance*)(lvl + lh->emitterInstancesOffset),
		.emitterPatterns = (const LvlEmitterPattern*)(lvl + lh->emitterPatternsOffset),
		.particleInstances = (const LvlParticleInstance*)(lvl + lh->particleInstancesOffset),
		.particlePatterns = (const LvlParticlePattern*)(lvl + lh->particlePatternsOffset),
		.patternSets = L->patternSets,
	};
	for (uint32_t i = 0; i < lh->particlePatternCount; i++)
		if (L->particles.particlePatterns[i].animSet[0])
			L->patternSets[i] = dataSet(L->particles.particlePatterns[i].animSet);
	for (int i = 0; i < nall; i++) {
		const LvlObject* o = &objs[i];
		const char* path = NULL;
		const AnimSet* set = NULL;
		switch (o->kind) {
		case LVL_OBJ_ENEMY: {
			const LvlEnemy* e = &enemies[o->data];
			const AnimSet* equip = NULL;
			if (!(set = dataSet(path = e->e.animSet)) ||
			    (e->e.equipmentAnimSet[0] && !(equip = dataSet(path = e->e.equipmentAnimSet))))
				break;
			enemyInit(&L->enemies[o->data], e, o, set, equip, equipPairs, attacks, s);
			if (e->e.boss >= 0 && (uint32_t)e->e.boss < lh->bossCount) {
				const LvlBoss* bd = (const LvlBoss*)(lvl + lh->bossesOffset) + e->e.boss;
				const AnimSet* blast = bd->blastFXAnimSet[0] ? dataSet(bd->blastFXAnimSet) : NULL;
				enemyInitBoss(&L->enemies[o->data], bd, blast, attacks);
				preloadSheets(blast, OBJECT_PALETTE, NULL, 0); // (Bebop's blast charging, drawn over him)
			}
			break;
		}
		case LVL_OBJ_CAMBLOCK: {
			const LvlCamBlock* b = &blocks[o->data];
			camBlockInit(&L->blocks[o->data], b, waves + b->firstWave, &L->groups, o, s);
			set = (const AnimSet*)1;
			break;
		}
		case LVL_OBJ_BUMPER:
			bumperInit(&L->bumpers[i], s, o->name, (Vec3){ o->pos[0], o->pos[1], o->pos[2] }, o->startActive,
			           (BodyBox){ o->box.x, o->box.y, o->box.w, o->box.h }, o->flags);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_CAMERA:
			cameraObjectInit(&L->camObj, o, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_PROJECTILE: {
			const LvlProjectile* pd = &projData[o->data];
			if ((set = dataSet(path = pd->animSet)))
				projectileInit(&L->projectiles[o->data], pd, o, set, attacks, &L->particles, s);
			break;
		}
		case LVL_OBJ_BREAKABLE: {
			const LvlBreakable* bd = &brkData[o->data];
			if ((set = dataSet(path = bd->b.animSet)))
				breakableInit(&L->breakables[o->data], bd, o, set, attacks, s);
			break;
		}
		case LVL_OBJ_FX:
			if ((set = dataSet(path = fxData[o->data].animSet)))
				fxInit(&L->fxs[o->data], &fxData[o->data], o, set, s);
			break;
		case LVL_OBJ_PARTICLEFX:
			particleFXInit(&L->particleFXs[o->data], &pfxData[o->data], o, &L->particles, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_BASICANIM:
			if ((set = dataSet(path = basicData[o->data].animSet)))
				basicAnimInit(&L->basicAnims[o->data], &basicData[o->data], o, set, s);
			break;
		case LVL_OBJ_PICKUP: {
			const LvlPickup* pd = (const LvlPickup*)(lvl + lh->pickupsOffset) + o->data;
			if ((set = dataSet(path = pd->animSet)))
				pickupInit(&L->pickups[o->data], pd, o, set, s);
			break;
		}
		case LVL_OBJ_TRIGGER3D:
			trigger3DInit(&L->triggers[o->data], &trigData[o->data], o, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_CUTSCENE_PLAYER:
			cutscenePlayerInit(&L->cutscenePlayers[o->data],
			                   (const LvlCutscenePlayer*)(lvl + lh->cutscenePlayersOffset) + o->data, &L->cutsceneLib, o,
			                   dataSet, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_SPAWNER: {
			const LvlSpawner* sd = &spawnerData[o->data];
			if ((set = dataSet(path = sd->animSet)))
				spawnerInit(&L->spawners[o->data], sd, o, set, s);
			break;
		}
		default:
			if (i < nobj) // (only the scene's own objects; pools hold enemies and projectiles)
				waveProxyInit(&L->proxies[i], o, isWaveObjectType(o->type), s);
			set = (const AnimSet*)1;
			break;
		}
		if (!set) {
			*failed = path;
			return false;
		}
	}
	// The pools.
	for (uint32_t i = 0; i < lh->poolCount && i < SCENE_MAX_POOLS; i++) {
		ScenePool* sp = &s->pools[s->poolCount++];
		sp->key = poolData[i].key;
		sp->sceneObject = poolData[i].sceneObject;
		for (int k = 0; k < poolData[i].count && k < SCENE_MAX_POOL_SIZE; k++) {
			const LvlObject* o = &objs[poolData[i].firstObject + k];
			sp->objects[sp->count++] = o->kind == LVL_OBJ_PROJECTILE ? &L->projectiles[o->data].c.obj
			                         : o->kind == LVL_OBJ_FX         ? &L->fxs[o->data].obj
			                         : o->kind == LVL_OBJ_PARTICLEFX ? &L->particleFXs[o->data].obj
			                                                         : &L->enemies[o->data].c.obj;
		}
	}
	// The game resets the stage's scene twice while it loads (Stage.Reset, then again after losing focus).
	// Cutscene.Init: the casts find their objects.
	for (uint32_t i = 0; i < lh->cutscenePlayerCount; i++)
		cutscenePlayerResolve(&L->cutscenePlayers[i]);
	sceneReset(s);
	sceneReset(s);
	cameraObjectCollectBlocks(&L->camObj, s);

	// The common effects' sheets, up front (hit sparks, dust, the heavy swing's glow, ninja power and super
	// jump), and their particles'.
	const char* common[] = { gSettings.hitVFXPath, gSettings.environmentalVFXPath, gSettings.heavyAttackChargeFX,
	                         gSettings.heavyAttackChargeSparkFX, gSettings.ninjaPowerFlashFXPath, gSettings.superJumpFX };
	for (unsigned k = 0; k < sizeof(common) / sizeof(common[0]); k++)
		preloadFX(L, s, common[k]);
	// The super dive kick's lines and impacts (the special's spark is the player's, loaded with it).
	static const char* const diveKick[] = { "Speedlines", "Impact1", "Impact2" };
	preloadFXAnims(L, s, gSettings.superDiveKickFX, diveKick, 3);
	const LvlPathList* lists[] = { &gSettings.particleHitLightVFXPath, &gSettings.particleHitHeavyVFXPath,
	                               &gSettings.particleKOVFXPath, &gSettings.particleGroundKOVFXPath };
	for (unsigned k = 0; k < sizeof(lists) / sizeof(lists[0]); k++)
		for (int j = 0; j < lists[k]->count; j++)
			preloadFX(L, s, lists[k]->paths[j]);
	// Throwables' breaking effects, and what the enemies' animation events spawn (their weapons' too).
	for (uint32_t i = 0; i < lh->projectileCount; i++)
		if (projData[i].isThrowable) {
			preloadFX(L, s, projData[i].deathParticleFXPath);
			preloadFX(L, s, projData[i].postDeathParticleFXPath);
		}
	for (uint32_t i = 0; i < lh->enemyCount; i++) {
		preloadAnimEventFX(L, s, L->enemies[i].c.anim.set);
		if (L->enemies[i].c.hasEquip)
			preloadAnimEventFX(L, s, L->enemies[i].c.equip.set);
	}
	// The enemies' sheets, up front (their weapons' too); a set in several palette rows shares one copy.
	for (uint32_t i = 0; i < lh->enemyCount; i++)
		useSetRow(L->enemies[i].c.anim.set, enemies[i].e.shaderPaletteIndex);
	for (uint32_t i = 0; i < lh->enemyCount; i++) {
		const Character* c = &L->enemies[i].c;
		preloadSheets(c->anim.set, enemies[i].e.shaderPaletteIndex, NULL, 0);
		if (c->hasEquip)
			preloadSheets(c->equip.set, OBJECT_PALETTE, NULL, 0);
	}
	// So nothing loads mid-level: throwables', breakables' and spawners' sheets, and those of the projectiles the
	// enemies and breakables here can shoot (the player's are loaded with it; the level's pools hold every
	// character's).
	for (uint32_t i = 0; i < lh->projectileCount; i++)
		if (projData[i].isThrowable && L->projectiles[i].c.anim.set)
			preloadSheets(L->projectiles[i].c.anim.set, OBJECT_PALETTE, NULL, 0);
	for (uint32_t i = 0; i < lh->enemyCount; i++) {
		const Enemy* e = &L->enemies[i];
		const AttackStats* used[] = { e->defaultAttack, e->attack2, e->attackFinisher, e->jumpKickAttack,
		                              e->groundPoundAttack, e->counterPunchAttack, e->meleeAttack, e->throwAttack,
		                              e->jumpStabAttack, e->jumpStabAttackStrategy };
		for (unsigned k = 0; k < sizeof(used) / sizeof(used[0]); k++)
			preloadAttackProjectile(L, s, used[k]);
	}
	for (uint32_t i = 0; i < lh->breakableCount; i++) {
		const Character* c = &L->breakables[i].c;
		if (c->anim.set)
			preloadSheets(c->anim.set, OBJECT_PALETTE, NULL, 0);
		if (c->hasEquip && c->equip.set)
			preloadSheets(c->equip.set, OBJECT_PALETTE, NULL, 0);
		preloadAttackProjectile(L, s, L->breakables[i].attackOnDeath);
		preloadAttackProjectile(L, s, L->breakables[i].attackOnDeath2);
	}
	for (uint32_t i = 0; i < lh->spawnerCount; i++)
		if (L->spawners[i].anim.set)
			preloadSheets(L->spawners[i].anim.set, OBJECT_PALETTE, NULL, 0);
	preloadSheets(dataSet("anim/FX/Dizzy/Dizzy.anm"), FX_PALETTE, NULL, 0); // (the enemies' dizzy stars)
	{
		static const char* const ok[] = { "OkWhite" }; // (the completion screen's Accept prompt)
		preloadSheets(dataSet("anim/Menu/Common/Icons/Icons.anm"), OBJECT_PALETTE, ok, 1);
	}
	// The pickups (in their palette and their flashing one; an opened box's steam) and the heal's effect.
	for (uint32_t i = 0; i < lh->pickupCount; i++) {
		const Pickup* p = &L->pickups[i];
		if (!p->data)
			continue;
		useSetRow(p->anim.set, p->data->shaderPaletteIndex);
		useSetRow(p->anim.set, p->data->flashPalette);
	}
	for (uint32_t i = 0; i < lh->pickupCount; i++) {
		const Pickup* p = &L->pickups[i];
		if (!p->data)
			continue;
		preloadSheets(p->anim.set, p->data->shaderPaletteIndex, NULL, 0);
		preloadSheets(p->anim.set, p->data->flashPalette, NULL, 0);
		if (p->steam.set)
			preloadSheets(p->steam.set, p->data->shaderPaletteIndex, NULL, 0);
	}
	preloadFX(L, s, gSettings.healFXPath);
	// What the overlay cutscenes show (the boss's name banner): the animations its casts start with and are told
	// to play (a banner set holds every boss's).
	for (uint32_t i = 0; i < lh->cutscenePlayerCount; i++) {
		const CutscenePlayer* cp = &L->cutscenePlayers[i];
		if (!cp->data || !cp->data->renderedAsOverlay || !cp->casts)
			continue;
		for (int k = 0; k < cp->cs->castCount; k++) {
			const CutsceneCast* c = &cp->casts[k];
			if (c->data->kind != CS_CAST_ANIMATION || !c->anim.set)
				continue;
			const char* anims[32];
			int n = 0;
			if (c->data->startAnimation[0])
				anims[n++] = c->data->startAnimation;
			for (int a = 0; a < cp->cs->actionCount && n < 32; a++)
				if (cp->actionData[a].cast == k && cp->actionData[a].anim[0])
					anims[n++] = cp->actionData[a].anim;
			preloadSheets(c->anim.set, OBJECT_PALETTE, anims, n);
		}
	}
	return true;
}

// ---- Drawing ----

static C2D_TextBuf gTextBuf;

// The game's fonts the cutscenes and the completion screen use (FontID names), loaded with the game.
static const char* const kFontNames[] = { "HamatoYoshiOutline", "NutshellNewsOutline", "BigAppleEmboss",
                                          "BigAppleOutline", "AverageJoe" };
static GameFont gFonts[sizeof(kFontNames) / sizeof(kFontNames[0])];

// The HUD's Accept button glyph (tools/pack_buttons.py: the game's Switch A, Nintendo's layout like the 3DS's).
static struct {
	C3D_Tex tex;
	int     w, h;
	bool    ok;
} gButtonA;

static void loadButtonGlyphs(void)
{
	size_t size;
	uint16_t* wh = dataReadFile("menu/ButtonA.btn", &size);
	if (wh && size >= 4 && dataLoadTexture("menu/ButtonA.t3x", &gButtonA.tex)) {
		gButtonA.w = wh[0];
		gButtonA.h = wh[1];
		gButtonA.ok = true;
	}
	free(wh);
}

static void freeButtonGlyphs(void)
{
	if (gButtonA.ok)
		C3D_TexDelete(&gButtonA.tex);
	gButtonA.ok = false;
}

static const char kIconsSet[] = "anim/Menu/Common/Icons/Icons.anm";

// MainHUD's ButtonDisplay with only Accept active (the completion screen waiting for A): the A button, then the
// OK icon, at the game screen's bottom right, 9 pixels in (ButtonDisplay.RefreshLayout and Render, horizontal).
// (ox, oy): where the game screen's (0, 0) is drawn.
static void drawAcceptPrompt(float ox, float oy)
{
	const AnimSet* icons = sheetSet(dataSet(kIconsSet), OBJECT_PALETTE);
	int icon = icons ? animFind(icons, "OkWhite") : -1;
	if (!gButtonA.ok || icon < 0)
		return;
	uint32_t iconFrame = icons->anims[icon].firstFrame;
	const float* bo = gSettings.buttonDisplayButtonOffset;
	const float* to = gSettings.buttonDisplayTextOffset;
	const float* io = gSettings.buttonDisplayIconOffset;
	// RefreshLayout: from the origin, left by the icon (no text with an icon), the offsets and the button
	float x = (float)CAMERA_FRAME_W - 9, y = (float)CAMERA_FRAME_H - 9;
	x -= (float)((int)icons->frames[iconFrame].rectW + (int)bo[0] + (int)to[0] + gButtonA.w);
	x += bo[0] + to[0];
	// Render: the button (ButtonRender.Render: its bottom a pixel above the baseline), then the icon
	float by = gSettings.buttonDisplayButtonVerticalCenter ? (float)(int)((float)gButtonA.h / 4.0f) + bo[1] : bo[1];
	float bx = floorf(x), btop = floorf(y + by) - (float)gButtonA.h - 1;
	Tex3DS_SubTexture sub = {
		.width = (u16)gButtonA.w, .height = (u16)gButtonA.h,
		.left = 0, .right = (float)gButtonA.w / gButtonA.tex.width,
		.top = 1.0f, .bottom = 1.0f - (float)gButtonA.h / gButtonA.tex.height,
	};
	C2D_Image img = { &gButtonA.tex, &sub };
	C2D_DrawImageAt(img, ox + bx, oy + btop, 0.9f, NULL, 1.0f, 1.0f);
	x += (float)gButtonA.w + io[0];
	animDrawFrame(icons, 0, iconFrame, ox + x, oy + y + io[1], 0.9f, false);
}

static const GameFont* fontNamed(const char* name)
{
	for (unsigned i = 0; i < sizeof(kFontNames) / sizeof(kFontNames[0]); i++)
		if (!strcmp(kFontNames[i], name) && gFonts[i].ok)
			return &gFonts[i];
	return NULL;
}

// Text in the system font with an outline (the game's outlined fonts aren't ported), centered on (x, y) when
// centered, else from its top left.
static void drawOutlinedText(const char* str, float x, float y, float scale, u32 color, u32 outline, bool centered)
{
	if (!gTextBuf)
		gTextBuf = C2D_TextBufNew(512);
	C2D_TextBufClear(gTextBuf);
	C2D_Text t;
	C2D_TextParse(&t, gTextBuf, str);
	C2D_TextOptimize(&t);
	float w, h;
	C2D_TextGetDimensions(&t, scale, scale, &w, &h);
	if (centered) {
		x -= w / 2;
		y -= h / 2;
	}
	for (int dy = -1; dy <= 1; dy++)
		for (int dx = -1; dx <= 1; dx++)
			if (dx || dy)
				C2D_DrawText(&t, C2D_WithColor, x + dx * 2, y + dy * 2, 0.6f, scale, scale, outline);
	C2D_DrawText(&t, C2D_WithColor, x, y, 0.6f, scale, scale, color);
}

// CutscenePlayer.RenderOverlay: a playing cutscene drawn over everything, its casts placed on the screen (the
// boss banners: their sprites and text).
static void drawCutsceneOverlays(const Scene* s, float camX, float camY, float viewX, float viewY)
{
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		if (o->kind != OBJ_CUTSCENE || !o->active)
			continue;
		const CutscenePlayer* cp = (const CutscenePlayer*)o;
		if (!cp->data->renderedAsOverlay || cp->state != 1)
			continue;
		for (int k = 0; k < cp->cs->castCount; k++) {
			const CutsceneCast* c = &cp->casts[k];
			if (!c->visible || c->alpha <= 0)
				continue;
			float x = camX + c->pos.x + c->offset.x - viewX, y = camY + c->pos.y + c->offset.y - viewY;
			if (c->data->kind == CS_CAST_ANIMATION && c->anim.set && c->anim.visible) {
				const AnimSet* set = sheetSet(c->anim.set, OBJECT_PALETTE);
				if (!set)
					continue;
				C2D_ImageTint tint;
				C2D_PlainImageTint(&tint, C2D_Color32f(1, 1, 1, c->alpha), 0);
				animDrawFrameTinted(set, 0, animatorFrame(&c->anim), x, y, 0.6f, c->flipped, c->alpha < 1 ? &tint : NULL);
			} else if (c->data->kind == CS_CAST_TEXT && c->data->text[0]) {
				const uint8_t* tc = c->data->textColor, *oc = c->data->outlineColor;
				u32 color = C2D_Color32(tc[0], tc[1], tc[2], (u8)(tc[3] * c->alpha));
				u32 outline = C2D_Color32(oc[0], oc[1], oc[2], (u8)(oc[3] * c->alpha));
				const GameFont* font = fontNamed(c->data->font);
				if (font) {
					// Renderer.DrawTextAligned: centered or right-aligned on x only (y is the baseline)
					float scale = c->data->scale > 0 ? c->data->scale : 1;
					float w = fontMeasureWidth(font, c->data->text);
					if (c->data->alignment == 1)
						x -= ceilf(w * 0.5f) * scale;
					else if (c->data->alignment == 2)
						x -= w * scale;
					fontDraw(font, c->data->text, x, y, scale, color, outline, 0.6f);
				} else {
					// (No such font packed: the system font stands in.)
					float scale = (strstr(c->data->font, "HamatoYoshi") ? 0.85f : 0.5f) * c->data->scale;
					drawOutlinedText(c->data->text, x, y, scale, color, outline, c->data->alignment == 1);
				}
			}
		}
	}
}

static void completionShake(void* ctx, float x, float y, float duration) { sceneCameraShake((Scene*)ctx, x, y, duration); }

// MainHUD.CanShowCompletionHUD: the player is on the ground (or celebrating), and not down with lives left.
static bool canShowCompletionHUD(const Player* pl)
{
	const Character* c = &pl->c;
	if (!c->obj.active)
		return true;
	bool ko = c->state == PLAYER_STATE_KO || c->state == PLAYER_STATE_KO + 1;
	return !((!charIsOnGround(c) && c->state != PLAYER_STATE_LEVEL_CELEBRATION) || (ko && pl->lifeCount > 0));
}

// ---- MainHUD's go arrow (UpdateGoArrow) ----
// Once an enemy is down, a player in control and the camera free but standing still a while, the HUD flashes an
// arrow the way the camera path goes (announced by "Go!" the first time after each camera block).

static const char kGoArrowSet[] = "anim/HUD/Go/Go.anm";
static const float kGoArrowPos[2] = { 396, 73 }; // (the HUD's GoArrow control, on its 480x270 screen)

static struct {
	Animator anim;
	bool     visible, foundPlayer, unlocked, hasCameraPos, playedVO, killedOneEnemy;
	float    cameraX, cameraY;
	float    initialNagTimer, repeatNagTimer;
	int      repeatNagCount;
} gGo;

static void goArrowReset(void)
{
	const AnimSet* set = dataSet(kGoArrowSet);
	memset(&gGo, 0, sizeof(gGo));
	if (set) {
		animatorInit(&gGo.anim, set);
		gGo.anim.visible = false; // (hidden: its sound isn't heard as it loads)
		int a = animFind(set, "Go"); // (StartAnim)
		if (a >= 0)
			animatorSetAnim(&gGo.anim, a);
	}
	gGo.unlocked = true;
	gGo.initialNagTimer = 3.5f;
	if (set)
		preloadSheets(set, 0, NULL, 0); // (preloaded with the level)
}

// The arrow's animation for the camera path where the screen is: up or down where it climbs or drops more than it
// goes along, else across.
static const char* goArrowAnim(const StageCamera* cam)
{
	const char* anim = "Go";
	int sx = (int)cam->x, sy = (int)cam->y; // GetScreenZone
	for (int i = 1; i < cam->waypointCount; i++) {
		float x0 = cam->waypoints[i - 1][0], y0 = cam->waypoints[i - 1][1];
		float vx = cam->waypoints[i][0] - x0, vy = cam->waypoints[i][1] - y0;
		int rx = (int)x0, ry = vy < 0 ? (int)(y0 + vy) : (int)y0, rw = (int)vx, rh = (int)fabsf(vy);
		if (!(rx < sx + CAMERA_FRAME_W && sx < rx + rw && ry < sy + CAMERA_FRAME_H && sy < ry + rh)) // (Intersects)
			continue;
		anim = "Go";
		float len = sqrtf(vx * vx + vy * vy);
		if (len > 0) {
			vx /= len;
			vy /= len;
		}
		if (!(fabsf(vy) >= fabsf(vx)))
			continue;
		if (vy < 0)
			anim = "Goup";
		else if (gGo.anim.set && animFind(gGo.anim.set, "Godown") >= 0)
			anim = "Godown";
	}
	return anim;
}

static void goArrowUpdate(Scene* s, const StageCamera* cam, bool hudBusy, float dt)
{
	if (!gGo.anim.set)
		return;
	// (_goArrowCanBeDisplayed: a camera path, no auto scroll, not survival: this stage's)
	if (gGo.visible) // (the HUD's own tick of the arrow)
		animatorTick(&gGo.anim, dt);
	bool foundPlayerBefore = gGo.foundPlayer, unlockedBefore = gGo.unlocked;
	bool hadCameraPos = gGo.hasCameraPos;
	float cameraXBefore = gGo.cameraX, cameraYBefore = gGo.cameraY;
	gGo.foundPlayer = false; // IsAnyPlayerInControl
	for (int i = 0; i < s->playerCount; i++) {
		if (playerHasControl(s->players[i]))
			gGo.foundPlayer = true;
		if (s->players[i]->enemiesDefeated > 0)
			gGo.killedOneEnemy = true;
	}
	gGo.unlocked = !cam->blocked;
	gGo.cameraX = cam->x;
	gGo.cameraY = cam->y;
	gGo.hasCameraPos = true;
	if (!foundPlayerBefore && gGo.foundPlayer && gGo.killedOneEnemy) {
		cameraXBefore = gGo.cameraX;
		cameraYBefore = gGo.cameraY;
		hadCameraPos = true;
	}
	if (cutsceneDetectLock(s) || hudBusy) // (a cutscene, or the completion screen)
		gGo.unlocked = false;
	if (gGo.unlocked && gGo.foundPlayer && gGo.killedOneEnemy) {
		if (!unlockedBefore) {
			gGo.initialNagTimer = 0.35f;
			gGo.repeatNagTimer = 0;
			gGo.playedVO = false;
		}
		if (hadCameraPos && (gGo.cameraX != cameraXBefore || gGo.cameraY != cameraYBefore)) {
			gGo.initialNagTimer = 3.5f;
			gGo.repeatNagTimer = 0;
			gGo.repeatNagCount = 0;
		} else {
			gGo.initialNagTimer -= dt;
		}
		if (gGo.initialNagTimer <= 0 && !gGo.visible) {
			gGo.repeatNagTimer -= dt;
			if (gGo.repeatNagTimer <= 0) {
				if (!gGo.playedVO) {
					audioPlayName("VO\\GoMessage");
					gGo.playedVO = true;
				}
				gGo.visible = true;
				gGo.anim.visible = true;
				animatorReplay(&gGo.anim);
				// Play: only a different animation starts over
				const char* anim = goArrowAnim(cam);
				if (strcmp(animatorName(&gGo.anim), anim) != 0)
					animatorSetAnim(&gGo.anim, animFind(gGo.anim.set, anim));
				gGo.repeatNagTimer = 0.7f;
				if (++gGo.repeatNagCount >= 3) {
					gGo.repeatNagTimer = 3;
					gGo.repeatNagCount = 0;
				}
			}
		}
	} else {
		gGo.initialNagTimer = 3.5f;
		gGo.repeatNagCount = 0;
		gGo.visible = false;
	}
	if (gGo.visible && gGo.anim.finished)
		gGo.visible = false;
}

static void goArrowDraw(float ox, float oy)
{
	if (!gGo.visible || !gGo.anim.set)
		return;
	const AnimSet* set = sheetSet(gGo.anim.set, 0); // (its control's palette)
	if (set)
		animDrawFrame(set, 0, animatorFrame(&gGo.anim), ox + kGoArrowPos[0], oy + kGoArrowPos[1], 0.9f, false);
}

// MainHUD at the level's end: the level complete message gives the completion screen its tally; once the boss's
// outro is over it shows (when the player can), A has it disappear, then the post-credit cutscene plays.
// The stage's end (message 75, GameInfo.OnEndStage): the screen fades to black over a second (the context
// switch: the stage stops ticking meanwhile, and the music fades out with the screen), then the stage unloads,
// fading its music out over 1.5 s (Stage.Uninit), and the CutsceneContext plays the stage's endings (its general
// one, then the player's character's if it has them: stages.txt, tools/pack_stagelist.py); once they're over, the
// context switch to the next arcade stage fades the music out over a second, the screen black, then that stage
// loads (state 10). (After the last stage the arcade's leaderboard isn't ported: the screen stays black.)
#define END_STAGE_FADE 1.0f
static float gEndStageFade;
static Ending* gEnding;
static char gEndings[2][64]; // CutsceneContext.CutscenesToLoad
static int gEndingCount, gEndingNext;
static int gNextStage; // CutsceneContext.NextContext: the next arcade stage's number (0: none)

// The stage's line of stages.txt: its endings (for the character) and its arcade successor.
static void readStageEnd(int stage, const char* character)
{
	gEndingCount = gEndingNext = gNextStage = 0;
	size_t size;
	char* text = dataReadFile("stages.txt", &size);
	if (!text)
		return;
	char* t = realloc(text, size + 1);
	if (!t) {
		free(text);
		return;
	}
	t[size] = 0;
	for (char* line = strtok(t, "\n"); line; line = strtok(NULL, "\n")) {
		char* f[5] = { line, NULL, NULL, NULL, NULL };
		for (int k = 1; k < 5; k++) {
			char* tab = f[k - 1] ? strchr(f[k - 1], '\t') : NULL;
			if (tab) {
				*tab = 0;
				f[k] = tab + 1;
			}
		}
		if (atoi(f[0]) != stage || !f[3])
			continue;
		gNextStage = f[1] ? atoi(f[1]) : 0;
		if (f[2][0])
			snprintf(gEndings[gEndingCount++], sizeof(gEndings[0]), "%s", f[2]);
		if (f[3][0]) // (StageData.GetCharacterEnding)
			snprintf(gEndings[gEndingCount++], sizeof(gEndings[0]), "%s%s", f[3], character);
	}
	free(t);
}

// CutsceneContext: the next ending that's there (NULL once they're over).
static Ending* nextEnding(void)
{
	while (gEndingNext < gEndingCount) {
		Ending* e = endingCreate(gEndings[gEndingNext++]);
		if (e)
			return e;
	}
	return NULL;
}

static int tickLevelEnd(Scene* s, Player* pl, CompletionHUD* hud, int state, bool* postCreditStarted, u32 down,
                        int stageIndex, char* const* stagePaths)
{
	// (message 74 comes once: not again after the screen has gone, which clears its tally)
	if (s->levelCompleted && !hud->hasInfo && state == 0) {
		LevelCompleteInfo info = { s->levelCompleteTime, s->levelCompleteHits, s->levelCompleteStreak, s->levelCompleteKOs };
		// (GameInfo.CurrentStageData.Index: the stage's number)
		const char* n = strstr(stagePaths[stageIndex], "Stage_");
		completionSetInfo(hud, &info, n ? atoi(n + 6) : 1);
		audioPlayMusic(gSettings.completionMusic, "", false, false, 1); // (MainHUD on message 74)
	}
	if (s->levelCompletionRequested && canShowCompletionHUD(pl)) {
		if (state != 4) {
			state = 4;
			completionShow(hud);
		}
		s->levelCompletionRequested = false;
	}
	if (state == 4) {
		if (down & KEY_A)
			completionConfirm(hud); // (MainHUD.Accept)
		completionTick(hud, FRAME_TIME, completionShake, s);
		if (completionIsDisappearing(hud)) {
			// MainHUD.StateCompletionHUD's destructor resets the screen: it's gone at once (its own disappearing,
			// a part at a time, never gets to show).
			completionReset(hud);
			state = 5;
			*postCreditStarted = false;
		}
	} else if (state == 5) {
		completionTick(hud, FRAME_TIME, completionShake, s);
		if (!completionOnScreen(hud) && !*postCreditStarted) {
			SceneObject* o = s->postCreditCutscene ? sceneFindByName(s, s->postCreditCutscene) : NULL;
			if (o)
				sceneSetActive(s, o, true);
			*postCreditStarted = true;
		} else if (*postCreditStarted) {
			SceneObject* o = s->postCreditCutscene ? sceneFindByName(s, s->postCreditCutscene) : NULL;
			if (!o || !o->active || o->kind != OBJ_CUTSCENE || cutscenePlayerIsDone((CutscenePlayer*)o)) {
				state = 6; // (message 75: the stage ends)
				gEndStageFade = 0;
				audioStopMusic(END_STAGE_FADE); // (CutsceneContext.SwitchTo: fadeOutMusic)
			}
		}
	} else if (state == 6) {
		gEndStageFade += FRAME_TIME;
		if (gEndStageFade >= END_STAGE_FADE) {
			audioStopMusic(1.5f);
			readStageEnd(s->stageNumber, pl->pf->internalName);
			gEnding = nextEnding();
			state = 8;
		}
	} else if (state == 8) {
		endingTick(gEnding, FRAME_TIME);
		if (endingIsDone(gEnding)) {
			endingDestroy(gEnding);
			gEnding = nextEnding();
			if (!gEnding) {
				// SwitchToContext(NextContext, 1 s black, fadeOutMusicEnd)
				audioStopMusic(END_STAGE_FADE);
				gEndStageFade = 0;
				state = 9;
			}
		}
	} else if (state == 9) {
		gEndStageFade += FRAME_TIME;
		if (gEndStageFade >= END_STAGE_FADE)
			state = gNextStage > 0 ? 10 : 7;
	}
	return state;
}

// Draws the heightmap over the stage: walls red, raised ground yellow, pits blue.
static void drawCollision(const Stage* st, float viewX, float viewY)
{
	const TstgHeader* h = st->hdr;
	int ts = h->hmTileSize;
	for (int ty = (int)viewY / ts; ty <= (int)(viewY + 240) / ts && ty < h->hmHeight; ty++) {
		for (int tx = (int)viewX / ts; tx <= (int)(viewX + 400) / ts && tx < h->hmWidth; tx++) {
			int16_t height;
			uint16_t flags;
			if (!stageCell(st, tx, ty, &height, &flags))
				continue;
			u32 color;
			if (height >= TSTG_HM_WALL_HEIGHT)
				color = C2D_Color32(255, 40, 40, 90);
			else if (height <= TSTG_HM_PIT_HEIGHT)
				color = C2D_Color32(40, 80, 255, 110);
			else if (height > 0)
				color = C2D_Color32(255, 220, 0, (u8)(60 + (height > 120 ? 120 : height)));
			else
				continue;
			C2D_DrawRectSolid(tx * ts - viewX, ty * ts - viewY, 0.9f, ts, ts, color);
		}
	}
}

static int findStageIndex(char* const* paths, int count, const char* needle)
{
	for (int i = 0; i < count; i++)
		if (strstr(paths[i], needle))
			return i;
	return 0;
}

// The level file for a stage: level/<the stage's folder>.lvl.
// ---- Sound ----

// The scene's random generator for the sounds' picks (the game's shared one).
static int audioRandInt(void* ctx, const char* site, int start, int end) { return sceneRandomInt(ctx, site, start, end); }
static float audioRandFloat(void* ctx, const char* site, float start, float end)
{
	return sceneRandomFloat(ctx, site, start, end);
}

static void playSoundHook(const char* name) { audioPlayName(name); }
static void playHook(int id) { audioPlay(id, -1); }
static const AudioHooks kAudioHooks = { audioFind, audioIsLooped, playHook, audioStop, audioIsPlaying,
                                        audioPlayMusic, audioStopMusic, audioCurrentMusic };

// Stage's generic level intro line: whether it's still to come, and its retry delay.
static bool  gPlayedLevelIntroVO;
static float gDelayLevelIntroVO = 0.5f;

// A level's sounds: its bank (sound/<level>.bnk) and the player character's (sound/<its animation folder>.bnk),
// every sound's state fresh, and its stage music (Stage.Init: Scene2d.PlayMusic).
static void startLevelAudio(Scene* s, const char* levelPath, const char* charAnimSet)
{
	audioStopMusic(0);
	char name[64];
	const char* base = strrchr(levelPath, '/');
	base = base ? base + 1 : levelPath;
	snprintf(name, sizeof(name), "%.*s", (int)strcspn(base, "."), base);
	if (!audioBankLoaded(name)) // (the title card loads the level's bank before it)
		audioFreeBanks();
	audioResetAll();
	AudioRandom r = { audioRandInt, audioRandFloat, s };
	audioSetRandom(&r);
	audioLoadBank(name);
	// (the character's bank: its animation folder, anim/Players/<Folder>/<Folder>.anm)
	char folder[64] = "";
	const char* p = strstr(charAnimSet, "Players/");
	if (p) {
		p += 8;
		snprintf(folder, sizeof(folder), "%.*s", (int)strcspn(p, "/"), p);
		audioLoadBank(folder);
	}
	char txt[96];
	snprintf(txt, sizeof(txt), "sound/%s.txt", name);
	size_t size;
	char* raw = dataReadFile(txt, &size);
	if (raw) {
		char t[256];
		size_t n = size < sizeof(t) - 1 ? size : sizeof(t) - 1;
		memcpy(t, raw, n);
		t[n] = 0;
		free(raw);
		char music[64] = "", intro[64] = "";
		char* m = strstr(t, "music=");
		char* i = strstr(t, "musicIntro=");
		char* skip = strstr(t, "skipGenericIntroVO=");
		// Stage.Reset: the generic intro line plays at the stage's chance (the draw is the game's, played or not)
		gPlayedLevelIntroVO = (skip && skip[19] == '1') ||
		                      sceneRandomInt(s, "Stage.Reset", 0, 100) > gSettings.levelIntroChangeToPlay;
		gDelayLevelIntroVO = 0.5f;
		if (m)
			sscanf(m + 6, "%63[^\r\n]", music);
		if (i)
			sscanf(i + 11, "%63[^\r\n]", intro);
		snprintf(s->music, sizeof(s->music), "%s", music);
		snprintf(s->musicIntro, sizeof(s->musicIntro), "%s", intro);
		// (it starts once the title card is over: Stage.ContextFadeIn's Scene2d.PlayMusic)
	}
}

static void levelPathFor(const char* stagePath, char* out, size_t size)
{
	const char* end = strrchr(stagePath, '/');
	const char* start = end;
	while (start && start > stagePath && start[-1] != '/')
		start--;
	if (!end || !start)
		snprintf(out, size, "level/none.lvl");
	else
		snprintf(out, size, "level/%.*s.lvl", (int)(end - start), start);
}

// The 3DS shows a 400x240 window of the game camera's 480x270 frame: centered, sliding toward an edge
// only as far as needed to keep the player's sprite in view. (A 3DS-only presentation choice; gameplay
// uses the full frame, as in the original.)
typedef struct {
	float slideX, slideY; // unrounded top-left within the frame
	float x, y;           // the view actually drawn, in whole pixels
} ScreenView;

static void viewUpdate(ScreenView* v, const StageCamera* cam, const Stage* st, const Player* pl, bool snap)
{
	float wantX = cam->x + (CAMERA_FRAME_W - 400) / 2.0f, wantY = cam->y + (CAMERA_FRAME_H - 240) / 2.0f;
	if (pl) { // (before the player's in: the camera frame's middle)
		const Vec3 p = pl->c.obj.pos;
		float x = p.x, feet = p.y - pl->c.floorHeight, head = p.y - p.z - VIEW_HEAD_ROOM;
		if (x - VIEW_SIDE_ROOM < wantX) wantX = x - VIEW_SIDE_ROOM;
		if (x + VIEW_SIDE_ROOM > wantX + 400) wantX = x + VIEW_SIDE_ROOM - 400;
		if (feet + VIEW_FEET_ROOM > wantY + 240) wantY = feet + VIEW_FEET_ROOM - 240;
		if (head < wantY) wantY = head;
	}
	wantX = fminf(fmaxf(wantX, cam->x), cam->x + CAMERA_FRAME_W - 400);
	wantY = fminf(fmaxf(wantY, cam->y), cam->y + CAMERA_FRAME_H - 240);
	float k = snap ? 1.0f : 1.0f - expf(-VIEW_FOLLOW * FRAME_TIME);
	v->slideX += (wantX - v->slideX) * k;
	v->slideY += (wantY - v->slideY) * k;
	// Whole pixels only, so the 1:1 art never shimmers.
	v->x = roundf(fminf(fmaxf(v->slideX, 0), fmaxf(st->hdr->playfieldW - 400.0f, 0)));
	v->y = roundf(fminf(fmaxf(v->slideY, 0), fmaxf(st->hdr->playfieldH - 240.0f, 0)));
}

// A character as drawn by Character.Render: its animator (unless hidden or blinking), its weapon over it,
// and its shadow.
static bool characterActor(const Character* c, int row, bool shadow, StageActor* out)
{
	if (!c->visible || c->invisibleFromBlinking || !c->anim.visible)
		return false;
	const AnimSet* set = sheetSet(c->anim.set, row);
	if (!set)
		return false;
	*out = (StageActor){
		.set = set,
		.frame = animatorFrame(&c->anim),
		.x = c->obj.pos.x + c->animOffset.x, .y = c->obj.pos.y + c->animOffset.y, .z = c->obj.pos.z + c->animOffset.z,
		.flipX = c->obj.flipped,
		.scale = c->scale, // (Character.Scale: the animator and its equipment)
		.rotation = c->animRotation,
		.layer = c->renderLayer,
		.shadow = shadow && c->shadowVisible,
		.floorHeight = c->floorHeight,
	};
	if (c->hasEquip && c->equip.visible && (out->overlaySet = sheetSet(c->equip.set, OBJECT_PALETTE)))
		out->overlayFrame = animatorFrame(&c->equip);
	// The tinted flash (hurt flash, death flash and dim). Only its AlphaBlend mode, lerp(sprite, color, alpha),
	// maps onto the 3DS's tint as is; Flash mode goes through anim.c's luminance stage.
	uint8_t color[4], mode;
	bool flashing = flashCurrent(&c->flash, color, &mode);
	if (flashing && mode == FLASH_MODE_ALPHA_BLEND && color[3]) {
		out->tinted = true;
		out->tint = C2D_Color32(color[0], color[1], color[2], 255);
		out->tintBlend = color[3] / 255.0f;
	} else if (flashing && mode == FLASH_MODE_FLASH && color[3]) {
		// Flash mode (the hurt, heal and super jump flashes): each pixel toward min(its lightness + the color, 1)
		// (anim.c animBeginFlash).
		out->tinted = true;
		out->flashMode = true;
		out->tint = C2D_Color32(color[0], color[1], color[2], 255);
		out->tintBlend = color[3] / 255.0f;
	} else if (flashing && mode == FLASH_MODE_TRAIL) {
		// (Trail mode, the specials' flash: drawn as the color over the sprite's shape.)
		out->tinted = true;
		out->tint = C2D_Color32(color[0], color[1], color[2], 255);
		out->tintBlend = 1.0f;
	}
	return true;
}

// Everything in the scene to draw, in its list order.
static int sceneActors(const Scene* s, StageActor* out, int max)
{
	int n = 0;
	for (int i = 0; i < s->objectCount && n < max; i++) {
		const SceneObject* o = s->objects[i];
		if (!o->active)
			continue;
		StageActor* a = &out[n];
		bool ok = false;
		switch (o->kind) {
		case OBJ_PLAYER: {
			const Player* p = (const Player*)o;
			ok = characterActor(&p->c, DEFAULT_PALETTE, true, a);
			if (ok && p->underlayVisible && (a->underlaySet = sheetSet(p->underlay.set, DEFAULT_PALETTE)))
				a->underlayFrame = animatorFrame(&p->underlay);
			// Character.Render: the special trail's afterimages.
			if (ok) {
				PlayerTrailGhost g[3];
				int ng = playerTrailGhosts(p, g, 3);
				for (int k = 0; k < ng; k++)
					a->ghosts[k] = (__typeof__(a->ghosts[0])){ g[k].frame, g[k].x, g[k].y, g[k].flipped,
					                                           C2D_Color32(g[k].color[0], g[k].color[1], g[k].color[2], g[k].color[3]) };
				a->ghostCount = ng;
			}
			// Player.Render: the VFX layer, at the player's animation position and palette.
			if (ok && p->vfxLayer.visible && (a->vfxSet = sheetSet(p->vfxLayer.set, DEFAULT_PALETTE)))
				a->vfxFrame = animatorFrame(&p->vfxLayer);
			break;
		}
		case OBJ_ENEMY: {
			ok = characterActor((const Character*)o, ((const Enemy*)o)->data->e.shaderPaletteIndex, true, a);
			// Enemy.Render: the dizzy stars at the frame's "Dizzy" anchor (Bebop dazed or down, a spear-dizzied Foot).
			const Enemy* en = (const Enemy*)o;
			const Character* ec = &en->c;
			const AnimSet* dzSet = ok && en->hasDizzyFX ? sheetSet(en->dizzyFX.set, FX_PALETTE) : NULL;
			if (dzSet && n + 1 < max) {
				const TanmFrame* fr = &ec->anim.set->frames[animatorFrame(&ec->anim)];
				for (uint32_t k = 0; k < fr->anchorCount; k++) {
					const TanmAnchor* an = &ec->anim.set->anchors[fr->anchorFirst + k];
					if (strcmp(animString(ec->anim.set, an->name), "Dizzy") != 0)
						continue;
					float ax = ec->obj.pos.x + ec->animOffset.x + (ec->obj.flipped ? -an->x : an->x);
					float ay = (ec->obj.pos.y + ec->animOffset.y) - (ec->obj.pos.z + ec->animOffset.z) + an->y;
					n++;
					out[n] = (StageActor){ .set = dzSet, .frame = animatorFrame(&en->dizzyFX), .x = ax,
					                       .y = ec->obj.pos.y + 0.01f, .z = ec->obj.pos.y + 0.01f - ay };
					a = &out[n];
					break;
				}
			}
			// Bebop's blast charging at his gun (his first anchor), over him.
			const Animator* fx = enemyBossOverlay((const Enemy*)o);
			const AnimSet* fxSet = fx ? sheetSet(fx->set, OBJECT_PALETTE) : NULL;
			if (ok && fxSet && n + 1 < max) {
				Vec3 p = charProjectileSpawnPosition((const Character*)o);
				n++;
				out[n] = (StageActor){ .set = fxSet, .frame = animatorFrame(fx), .x = p.x, .y = p.y + 0.01f, .z = p.z + 0.01f };
				a = &out[n];
			}
			break;
		}
		case OBJ_BREAKABLE:
			ok = characterActor((const Character*)o, OBJECT_PALETTE, true, a);
			break;
		case OBJ_PROJECTILE:
			ok = characterActor((const Character*)o, OBJECT_PALETTE, ((const Projectile*)o)->data->isThrowable, a);
			break;
		case OBJ_FX: {
			const FX* fx = (const FX*)o;
			const AnimSet* set = fx->anim.visible ? sheetSet(fx->anim.set, FX_PALETTE) : NULL;
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&fx->anim), .x = o->pos.x, .y = o->pos.y, .z = o->pos.z,
				                   .flipX = o->flipped, .alpha = fx->alpha };
			break;
		}
		case OBJ_PARTICLEFX: {
			// Each live particle is drawn on its own (they sort by their own Y).
			const ParticleFX* pfx = (const ParticleFX*)o;
			for (int k = 0; k < pfx->systemCount; k++) {
				const ParticleSystem* sys = &pfx->systems[k];
				for (int j = 0; j < sys->particleCount && n < max; j++) {
					const Particle* pt = &sys->particles[j];
					if (!pt->active || pt->shouldRelease || !particleVisible(pt) || !pt->anim.set)
						continue;
					const AnimSet* set = sheetSet(pt->anim.set, FX_PALETTE);
					if (!set)
						continue;
					Vec3 pos = particlePosition(sys, pt);
					out[n++] = (StageActor){ .set = set, .frame = animatorFrame(&pt->anim), .x = pos.x, .y = pos.y, .z = pos.z,
					                         .flipX = pt->animFlipX, .flipY = pt->animFlipY, .rotation = pt->animRotation,
					                         .layer = particlePriority(pt) };
				}
			}
			break;
		}
		case OBJ_BASICANIM: {
			// A decoration or cutscene puppet: as its object is (where cutscenes move it, shown or not).
			const BasicAnim* b = (const BasicAnim*)o;
			int bi = (int)(b - gLevel.basicAnims);
			const char* layer = bi >= 0 && bi < (int)gLevel.lh->basicAnimCount ? gLevel.basicLayers[bi] : NULL;
			const AnimSet* set = layer && b->anim.visible ? sheetSet(b->anim.set, gLevel.basicRows[bi]) : NULL;
			// BasicShadowAnimatedGameObject.PostTick: its shadow lies on the floor under its detection zone (or the
			// overridden height).
			float floor = 0;
			if (set && b->data->hasShadow) {
				if (b->data->shadowFloorHeightOverride > -1)
					floor = b->data->shadowFloorHeightOverride;
				else if (s->map) {
					const Rect* z = &b->data->shadowDetectionZone;
					uint16_t flags;
					bool empty;
					floor = physicsFindFloor(s->map, (BodyBox){ z->x, z->y, z->w, z->h }, o->pos.x, o->pos.y, &flags, &empty);
				}
			}
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&b->anim), .x = o->pos.x, .y = o->pos.y, .z = o->pos.z,
				                   .flipX = o->flipped, .alpha = b->alpha < 1 ? b->alpha : 0, .layer = layer,
				                   .shadow = b->data->hasShadow, .floorHeight = floor };
			break;
		}
		case OBJ_PICKUP: {
			// A pickup (and an opened box's steam, over it); flashing, it's drawn in its flash palette.
			const Pickup* p = (const Pickup*)o;
			int row = pickupShouldRenderFlash(p) ? p->data->flashPalette : p->data->shaderPaletteIndex;
			const AnimSet* set = p->visible && p->anim.visible ? sheetSet(p->anim.set, row) : NULL;
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&p->anim), .x = o->pos.x + p->animOffset.x,
				                   .y = o->pos.y + p->animOffset.y, .z = o->pos.z + p->animOffset.z, .flipX = o->flipped };
			if (ok && p->steam.visible && n + 1 < max) {
				const AnimSet* ss = sheetSet(p->steam.set, p->data->shaderPaletteIndex);
				if (ss) {
					n++;
					out[n] = (StageActor){ .set = ss, .frame = animatorFrame(&p->steam), .x = o->pos.x, .y = o->pos.y + 0.01f,
					                       .z = o->pos.z };
					a = &out[n];
				}
			}
			break;
		}
		case OBJ_SPAWNER: {
			const AnimatedSpawner* sp = (const AnimatedSpawner*)o;
			const AnimSet* set = sp->anim.visible ? sheetSet(sp->anim.set, OBJECT_PALETTE) : NULL;
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&sp->anim), .x = o->pos.x, .y = o->pos.y,
				                   .z = o->pos.z, .flipX = o->flipped };
			break;
		}
		default:
			break;
		}
		if (ok)
			n++;
	}
	return n;
}

// ---- Play ----

typedef struct {
	void*                blob;
	const TchrHeader*    hdr;
	const TchrCharacter* chars;
} Characters;

static bool loadCharacters(Characters* c)
{
	size_t size;
	c->blob = dataReadFile("characters.bin", &size);
	c->hdr = c->blob;
	if (!c->blob || size < sizeof(TchrHeader) || c->hdr->magic != TCHR_MAGIC || c->hdr->version != TCHR_VERSION ||
	    size < sizeof(TchrHeader) + c->hdr->count * sizeof(TchrCharacter)) {
		free(c->blob);
		c->blob = NULL;
		return false;
	}
	c->chars = (const TchrCharacter*)(c->hdr + 1);
	return true;
}

static bool loadAttacks(void** blob, AttackList* attacks)
{
	size_t size;
	uint8_t* atk = *blob = dataReadFile("attacks.bin", &size);
	if (!atk || size < 12 || size < 12 + ((const uint32_t*)atk)[2] * sizeof(AttackStats)) {
		free(atk);
		*blob = NULL;
		return false;
	}
	*attacks = (AttackList){ (const AttackStats*)(atk + 12), (int)((const uint32_t*)atk)[2] };
	return true;
}

// ---- Pause menu ----

enum { MENU_RESUME, MENU_STAGE, MENU_CHARACTER, MENU_OVERLAY, MENU_QUIT, MENU_COUNT };

typedef struct {
	bool open;
	int  item;
	int  stage, character; // the choices shown, applied with A
} PauseMenu;

static void printPauseMenu(const PauseMenu* m, char* const* stagePaths, int stageCount, const Characters* chars,
                           bool overlay)
{
	consoleClear();
	printf("TMN3DS  -  Paused\n\n");
	for (int i = 0; i < MENU_COUNT; i++) {
		printf("%s ", i == m->item ? "\x1b[33m>" : " ");
		switch (i) {
		case MENU_RESUME:    printf("Resume"); break;
		case MENU_STAGE:     printf("Stage      < %s >", stageCount ? stagePaths[m->stage] + 6 : "none"); break;
		case MENU_CHARACTER: printf("Character  < %s >", chars->chars[m->character].name); break;
		case MENU_OVERLAY:   printf("Collision overlay  %s", overlay ? "on" : "off"); break;
		case MENU_QUIT:      printf("Quit to main menu"); break;
		}
		printf("\x1b[0m\n");
	}
	printf("\x1b[26;1HUp/Down choose   Left/Right change\nA select   B/START resume");
}

static void waitForStart(void)
{
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			return;
		gspWaitForVBlank();
	}
}

// The scene and everything in it (large, so not on the stack).
static Scene      gScene;
static StageCamera gCam;
static Player     gPlayer;
static Level      gLevel;
static StageActor gActors[SCENE_MAX_OBJECTS];
static bool       gPlayerIn; // the player has joined the scene (the intro brings it in)

// Scene2d.SpawnPlayer for the intro cutscene: the player (set up with the level) joins the scene there, and the
// camera starts following it.
static bool gameSpawnPlayer(Scene* s, int id, Vec3 pos, void* ctx)
{
	(void)ctx;
	if (id != 0 || gPlayerIn)
		return false;
	sceneAdd(s, &gPlayer.c.obj);
	playerLinkMessages(&gPlayer);
	playerSpawn(&gPlayer, pos.x, pos.y, pos.z);
	cameraAddTarget(&gCam, gPlayer.c.obj.pos.x, gPlayer.c.obj.pos.y, gPlayer.c.floorHeight);
	gPlayerIn = true;
	return true;
}

// Whether the level starts with a cutscene that brings the player in.
static bool levelIntroSpawnsPlayer(const Level* L)
{
	for (uint32_t i = 0; i < L->lh->cutscenePlayerCount; i++) {
		const CutscenePlayer* cp = &L->cutscenePlayers[i];
		if (!cp->proxy.obj.startActive)
			continue;
		for (int k = 0; k < cp->cs->actionCount; k++)
			if (cp->actionData[k].kind == CS_SPAWN_PLAYER)
				return true;
	}
	return false;
}

#ifdef BOSS_TEST
// Test build (make BOSS_TEST=1): the stage starts just before its boss's camera block. The intro cutscenes that
// bring the player in are off, and the camera blocks before the boss's are dropped (the camera would lock onto them).
#define BOSS_TEST_BLOCK "CamBlockBoss"
static bool bossTestSetup(Level* L, Scene* s, float* x, float* y)
{
	CamBlock* boss = NULL;
	for (int i = 0; i < s->objectCount; i++)
		if (s->objects[i]->kind == OBJ_CAMBLOCK && s->objects[i]->name && !strcmp(s->objects[i]->name, BOSS_TEST_BLOCK))
			boss = (CamBlock*)s->objects[i];
	if (!boss)
		return false;
	for (uint32_t i = 0; i < L->lh->cutscenePlayerCount; i++) {
		CutscenePlayer* cp = &L->cutscenePlayers[i];
		if (!cp->proxy.obj.startActive)
			continue;
		for (int k = 0; k < cp->cs->actionCount; k++)
			if (cp->actionData[k].kind == CS_SPAWN_PLAYER)
				cp->proxy.obj.startActive = false;
	}
	sceneReset(s);
	cameraObjectCollectBlocks(&L->camObj, s);
	CameraObject* c = &L->camObj;
	int n = 0;
	for (int i = 0; i < c->blockCount; i++)
		if (c->blocks[i]->data->pathPosRatio >= boss->data->pathPosRatio)
			c->blocks[n++] = c->blocks[i];
	c->blockCount = n;
	// (a little left of the block's zone, on the floor)
	*x = boss->obj.pos.x + boss->data->zone.x - 120;
	*y = boss->obj.pos.y + boss->data->zone.y + boss->data->zone.h - 30;
	return true;
}
#endif

// Each BasicAnim with its stage anim (same place and animation): the scene object draws it from then on, on the
// anim's layer and palette.
static void linkStageAnims(Level* L, Stage* st)
{
	for (uint32_t b = 0; b < L->lh->basicAnimCount; b++) {
		const BasicAnim* ba = &L->basicAnims[b];
		if (!ba->data)
			continue;
		for (uint32_t i = 0; i < st->hdr->animCount; i++) {
			const TstgAnim* a = &st->anims[i];
			if (st->animLive[i] || a->parallaxX != 0 || a->parallaxY != 0 || a->x != ba->obj.initialPos.x ||
			    a->y != ba->obj.initialPos.y || a->z != ba->obj.initialPos.z ||
			    strcasecmp(stageString(st, a->anim), ba->data->currentAnimation) != 0)
				continue;
			st->animLive[i] = true;
			L->basicLayers[b] = stageString(st, st->priorities[a->priority].name);
			L->basicRows[b] = a->palette;
			break;
		}
	}
}

// ---- The title card (GameContextManager, while a stage loads) ----

#define TITLE_CARD_FADE 0.5f  // (ColorFadeFX, in and out)
#define TITLE_CARD_SONG 6.0f  // (_songPlayingTimer: the card stays at least this long once in)

static void drawTitleCardFrame(C3D_RenderTarget* top, const TitleCard* tc, float fade)
{
	animNextFrame();
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	C2D_SceneBegin(top);
	titleCardDraw(tc, fade);
	C3D_FrameEnd(0);
}

// SwitchToContext to a stage and the card's ticks: the card fades in from black; once in, the title card jingle
// plays, its voice line a second later, and it stays until its song's 6 seconds are up. (The game loads the stage
// meanwhile; here the stage is loaded first, its sounds with it, then titleCardOut fades the card out.) NULL if the
// stage has no card.
static TitleCard* titleCardIn(C3D_RenderTarget* top, int stage)
{
	TitleCard* tc = titleCardCreate(stage, fontNamed);
	if (!tc)
		return NULL;
	float fade = TITLE_CARD_FADE, song = TITLE_CARD_SONG, delayVO = 1;
	bool fadedIn = false, playedJingle = false;
	while (aptMainLoop()) {
		hidScanInput();
		if (!fadedIn) {
			fade -= FRAME_TIME;
			if (fade <= 0)
				fadedIn = true;
		}
		titleCardTick(tc, FRAME_TIME);
		if (fadedIn) {
			if (!playedJingle) {
				playedJingle = true;
				audioPlayMusic("MISC_Title_Card", "", false, false, 1);
			}
			if (delayVO > 0) {
				delayVO -= FRAME_TIME;
				if (delayVO <= 0)
					audioPlayName(titleCardVO(tc));
			}
			if (song > 0)
				song -= FRAME_TIME;
		}
		audioTick(FRAME_TIME);
		drawTitleCardFrame(top, tc, fadedIn ? 0 : fade / TITLE_CARD_FADE);
		if (fadedIn && song <= 0)
			break;
	}
	return tc;
}

// The stage loaded: the card fades out to black (then the stage shows), and goes.
static void titleCardOut(C3D_RenderTarget* top, TitleCard* tc)
{
	if (!tc)
		return;
	for (float t = TITLE_CARD_FADE; t > 0 && aptMainLoop();) {
		hidScanInput();
		t -= FRAME_TIME;
		titleCardTick(tc, FRAME_TIME);
		audioTick(FRAME_TIME);
		drawTitleCardFrame(top, tc, 1 - (t > 0 ? t : 0) / TITLE_CARD_FADE);
	}
	titleCardDestroy(tc);
}

void gameRun(C3D_RenderTarget* top)
{
	consoleClear();
	Characters chars;
	void* attackBlob;
	AttackList attacks;
	if (!loadCharacters(&chars) || !loadAttacks(&attackBlob, &attacks)) {
		printf("\x1b[31mCan't read " TMN_DATA_ROOT "characters.bin or attacks.bin.\x1b[0m\nSTART for menu.\n");
		free(chars.blob);
		waitForStart();
		return;
	}
	for (unsigned i = 0; i < sizeof(gFonts) / sizeof(gFonts[0]); i++)
		fontLoad(&gFonts[i], kFontNames[i]);
	static CompletionHUD completionHUD;
	completionLoad(&completionHUD);
	loadButtonGlyphs();
	static const HudEnv hudEnv = { dataSet, sheetSet, fontNamed, preloadAllSheets };
	Hud* hud = hudCreate(&hudEnv);
	audioInit(); // (without the DSP firmware the sounds' logic still runs, silently)
	gPlaySoundHook = playSoundHook;
	gAudioHooks = &kAudioHooks;
	char* const* stagePaths;
	int stageCount = stageFindAll(&stagePaths);
	int stageIndex = findStageIndex(stagePaths, stageCount, "Stage_01/");
	int character = 0;

	Stage st;
	Player* pl = &gPlayer;
	Scene* scene = &gScene;
	StageCamera* cam = &gCam;
	CollisionMap map;
	bool stageLoaded = false, loaded = false, overlay = false, needLoad = true, quit = false, hasLevel = false;
	ScreenView view = { 0 };
	PauseMenu menu = { 0 };
	float oldStickX = 0, oldStickY = 0;
	float tickMs = 0, tickMsMax = 0, cpuMs = 0, gpuMs = 0, cpuMsMax = 0, gpuMsMax = 0;
	int maxParticles = 0, maxFX = 0, frames = 0, slowFrames = 0;
	int statusTimer = 0;
	// MainHUD's states for the level's end: 0 playing, 4 the completion screen, 5 the post-credit cutscene, 6 the
	// stage ending (fading out), 7 ended, 8 the stage's ending cutscenes, 9 switching to the next stage, 10 loading it.
	int hudState = 0;
	bool postCreditStarted = false;

	while (!quit && aptMainLoop()) {
		if (needLoad) {
			needLoad = false;
			hudState = 0;
			postCreditStarted = false;
			gEndStageFade = 0;
			endingDestroy(gEnding);
			gEnding = NULL;
			memset(&gGo, 0, sizeof(gGo)); // (its set is freed with the others: set up again once the level is in)
			completionReset(&completionHUD);
			consoleClear();
			if (loaded || stageLoaded) {
				sceneFree(scene);
				levelFree(&gLevel);
				freeSets();
			}
			if (stageLoaded)
				stageFree(&st);
			stageLoaded = loaded = false;
			if (!stageCount) {
				printf("\x1b[31mNo stages found.\x1b[0m START for the menu.\n");
			} else {
				const TchrCharacter* chr = &chars.chars[character];
				// (black while it loads: the title card comes after)
				C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
				C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
				C2D_SceneBegin(top);
				C3D_FrameEnd(0);
				printf("Loading %s...\n", stagePaths[stageIndex]);
				stageLoaded = stageLoad(&st, stagePaths[stageIndex]);
				char levelPath[96];
				levelPathFor(stagePaths[stageIndex], levelPath, sizeof(levelPath));
				void* blob = readLevel(levelPath);
				hasLevel = blob != NULL;
				if (!blob)
					blob = readLevel(SETTINGS_LEVEL);
				const AnimSet* playerSet = dataSet(chr->animSet);
				const char* failed = NULL;
				if (!stageLoaded) {
					failed = stagePaths[stageIndex];
				} else if (!blob) {
					failed = SETTINGS_LEVEL;
				} else if (!playerSet) {
					failed = chr->animSet;
				} else {
					map = stageCollisionMap(&st);
					// The game places its camera before the first frame: from the stage's camera object.
					const TstgObject* stored = stageFindObject(&st, "BeatEmUpCamera");
					cameraInit(cam, st.path, st.hdr->pathCount, (float)(st.hdr->hmWidth * st.hdr->hmTileSize),
					           (float)(st.hdr->hmHeight * st.hdr->hmTileSize), stored ? stored->x : 0,
					           stored ? stored->y : 0);
					sceneInit(scene, cam, &map, &attacks);
					if (levelLoad(&gLevel, blob, hasLevel, scene, &attacks, &failed)) {
						playerInit(pl, chr, &chars.hdr->settings, playerSet, &attacks, scene, NULL, NULL);
						const LvlPlayerClass* cls = levelPlayerClass(&gLevel, chr->name);
						if (cls)
							playerSetClass(pl, cls);
#ifdef BOSS_TEST
						float bossX = 0, bossY = 0;
						bool bossTest = hasLevel && bossTestSetup(&gLevel, scene, &bossX, &bossY);
#endif
						gPlayerIn = !hasLevel || !levelIntroSpawnsPlayer(&gLevel);
						if (!gPlayerIn) {
							// The intro brings it in: out of the scene until then (it joined it last).
							scene->objectCount--;
							scene->playerCount--;
							if (!scene->started)
								scene->levelCount--;
							scene->spawnPlayer = gameSpawnPlayer;
						}
						if (hasLevel)
							linkStageAnims(&gLevel, &st);
						for (uint32_t b = 0; hasLevel && b < gLevel.lh->basicAnimCount; b++)
							if (gLevel.basicLayers[b])
								preloadSheets(gLevel.basicAnims[b].anim.set, gLevel.basicRows[b], NULL, 0);
						// Most stages start with an intro cutscene that brings the players in; cutscenes aren't
						// ported yet, so start where it leaves the first player. Other stages use the spawn
						// point.
						if (gPlayerIn) {
							const TstgObject* spawn = stageFindObject(&st, "IntroPlayerStart");
							if (!spawn)
								spawn = stageFindObject(&st, "PlayerSpawnPoint");
							playerSpawn(pl, spawn ? spawn->x : 120, spawn ? spawn->y : st.hdr->playfieldH / 2.0f,
							            spawn ? spawn->z : 0);
#ifdef BOSS_TEST
							if (bossTest)
								playerSpawn(pl, bossX, bossY, 0);
#endif
							cameraStart(cam, pl->c.obj.pos.x, pl->c.obj.pos.y, pl->c.floorHeight);
						}
						viewUpdate(&view, cam, &st, gPlayerIn ? pl : NULL, true);
						preloadSheets(playerSet, DEFAULT_PALETTE, NULL, 0);
						if (pl->c.hasEquip && pl->c.equip.set) // (its equipment: Karai's chain)
							preloadSheets(pl->c.equip.set, OBJECT_PALETTE, NULL, 0);
						// The player's special spark (one animation of a big set of every character's).
						char spark[64];
						snprintf(spark, sizeof(spark), "Specialspark%s", pl->pf->internalName);
						const char* sparkAnims[] = { spark };
						preloadFXAnims(&gLevel, scene, gSettings.specialSparkFX, sparkAnims, 1);
						// April's and Casey's dive kick dunk
						if (!strcmp(chr->name, "April"))
							preloadFX(&gLevel, scene, gSettings.superDiveKickImpactAprilDunkFXPath);
						else if (!strcmp(chr->name, "Casey"))
							preloadFX(&gLevel, scene, gSettings.superDiveKickImpactCaseyDunkFXPath);
						// Its other layers, the effects its animations spawn, and its own effects set (if it has one).
						if (pl->underlay.set)
							preloadSheets(pl->underlay.set, DEFAULT_PALETTE, NULL, 0);
						if (pl->vfxLayer.set)
							preloadSheets(pl->vfxLayer.set, DEFAULT_PALETTE, NULL, 0);
						preloadAnimEventFX(&gLevel, scene, playerSet);
						char ownFX[64];
						snprintf(ownFX, sizeof(ownFX), "FX\\%sFX", pl->pf->internalName);
						preloadFX(&gLevel, scene, ownFX);
						for (int k = 0; k < TCHR_ATTACK_COUNT; k++)
							preloadAttackProjectile(&gLevel, scene, pl->attackStats[k]);
						// The stage's animated scenery.
						stageLoadAnimSets(&st);
						startLevelAudio(scene, levelPath, chr->animSet);
						goArrowReset();
						{
							// (StageData.Index: the stage's number)
							const char* n = strstr(stagePaths[stageIndex], "Stage_");
							scene->stageNumber = n ? atoi(n + 6) : 0;
						}
						hudStart(hud, scene, pl);
						animResetLateLoads(); // (from here on, a sheet loading is one the preload missed)
						loaded = true;
						consoleClear();
					}
				}
				if (blob && gLevel.blob != blob)
					free(blob);
				if (loaded) {
					// The stage's title card, then its music
					titleCardOut(top, titleCardIn(top, scene->stageNumber));
					scenePlayMusic(scene);
					animResetLateLoads(); // (the card's own sheets aren't the level's)
					consoleClear();
				}
				if (!loaded) {
					printf("\x1b[31mFailed to load %s.\x1b[0m\n", failed ? failed : "the stage");
					printf("Graphics memory free: %.1f MB\n", linearSpaceFree() / 1048576.0f);
					printf("START for the menu.\n");
				}
			}
			statusTimer = 0;
		}

		hidScanInput();
		u32 down = hidKeysDown();
		if (menu.open) {
			// The game is paused while the menu is open.
			bool changed = true;
			if (down & (KEY_B | KEY_START)) {
				menu.open = false;
			} else if (down & KEY_DUP) {
				menu.item = (menu.item + MENU_COUNT - 1) % MENU_COUNT;
			} else if (down & KEY_DDOWN) {
				menu.item = (menu.item + 1) % MENU_COUNT;
			} else if (down & (KEY_DLEFT | KEY_DRIGHT)) {
				int step = (down & KEY_DRIGHT) ? 1 : -1;
				if (menu.item == MENU_STAGE && stageCount)
					menu.stage = (menu.stage + step + stageCount) % stageCount;
				else if (menu.item == MENU_CHARACTER)
					menu.character = (menu.character + step + chars.hdr->count) % chars.hdr->count;
				else if (menu.item == MENU_OVERLAY)
					overlay = !overlay;
				else
					changed = false;
			} else if (down & KEY_A) {
				switch (menu.item) {
				case MENU_RESUME:
					menu.open = false;
					break;
				case MENU_STAGE:
				case MENU_CHARACTER:
					stageIndex = menu.stage;
					character = menu.character;
					needLoad = true;
					menu.open = false;
					break;
				case MENU_OVERLAY:
					overlay = !overlay;
					break;
				case MENU_QUIT:
					quit = true;
					break;
				}
			} else {
				changed = false;
			}
			if (!menu.open) {
				audioPauseAll(false);
				consoleClear();
				statusTimer = 0;
			} else if (changed) {
				printPauseMenu(&menu, stagePaths, stageCount, &chars, overlay);
			}
			if (needLoad || quit)
				continue;
		} else if (down & KEY_START) {
			audioPauseAll(true);
			menu = (PauseMenu){ .open = true, .item = MENU_RESUME, .stage = stageIndex, .character = character };
			printPauseMenu(&menu, stagePaths, stageCount, &chars, overlay);
		}

		if (!loaded) {
			gspWaitForVBlank();
			continue;
		}

		// (From the stage's end on, the context switch's fade: ContextManager doesn't tick the stage any more.)
		if (!menu.open && hudState >= 6) {
			audioTick(FRAME_TIME);
			hudState = tickLevelEnd(scene, pl, &completionHUD, hudState, &postCreditStarted, down, stageIndex,
			                        stagePaths);
			if (hudState == 10) {
				// The next arcade stage (GameInfo.CurrentStageData = its successor): loaded like any
				hudState = 7;
				char want[16];
				snprintf(want, sizeof(want), "Stage_%02d", gNextStage);
				for (int k = 0; k < stageCount; k++)
					if (strstr(stagePaths[k], want)) {
						stageIndex = k;
						needLoad = true;
						break;
					}
				continue;
			}
		} else if (!menu.open) {
			PlayerInput in = readInput(&oldStickX, &oldStickY);
			// Same order as the game: the scene's objects update (against the camera as it was), then the
			// camera follows.
			playerSetInput(pl, &in);
			u64 tickStart = svcGetSystemTick();
			sceneTick(scene, FRAME_TIME);
			// Stage.Tick: the time in the stage (a level's time stops at an hour)
			scene->timeInStage += FRAME_TIME;
			if (scene->timeInStage > 3599.99f)
				scene->timeInStage = 3599.99f;
			// ...and the generic intro line, by a random player in control (retried every half second)
			if (!gPlayedLevelIntroVO) {
				gDelayLevelIntroVO -= FRAME_TIME;
				if (gDelayLevelIntroVO <= 0) {
					Player* list[SCENE_MAX_PLAYERS];
					int n = 0;
					for (int k = 0; k < scene->playerCount; k++)
						list[n++] = scene->players[k];
					while (n > 0 && !gPlayedLevelIntroVO) {
						int r = sceneRandomInt(scene, "Stage.Tick", 0, n - 1);
						if (playerHasControl(list[r])) {
							audioPlayName(list[r]->pf->infoLevelIntroSound);
							gPlayedLevelIntroVO = true;
						} else {
							for (int j = r; j < n - 1; j++) // (RemoveAt)
								list[j] = list[j + 1];
							n--;
						}
					}
					gDelayLevelIntroVO = 0.5f;
				}
			}
			audioTick(FRAME_TIME); // (AudioManager.Tick, after the stage's in the game's frame)
			float ms = (svcGetSystemTick() - tickStart) / (float)CPU_TICKS_PER_MSEC;
			tickMs = tickMs * 0.9f + ms * 0.1f;
			if (ms > tickMsMax)
				tickMsMax = ms;
			// (A freeze frame holds the cameras and everything else but its objects' freeze-frame ticks.)
			if (!scene->frozeThisFrame) {
				if (!gPlayerIn)
					; // (no one to follow yet: the camera holds)
				else if (playerShouldCameraTarget(pl))
					cameraUpdate(cam, pl->c.obj.pos.x, pl->c.obj.pos.y, pl->c.floorHeight, FRAME_TIME);
				else
					cameraUpdateNoTarget(cam, FRAME_TIME);
				sceneUpdateCameraShake(scene, FRAME_TIME);
				stageUpdate(&st, FRAME_TIME);
			}
			viewUpdate(&view, cam, &st, gPlayerIn ? pl : NULL, false);
			hudState = tickLevelEnd(scene, pl, &completionHUD, hudState, &postCreditStarted, down, stageIndex,
			                        stagePaths);
			goArrowUpdate(scene, cam, hudState != 0 || scene->levelCompletionRequested, FRAME_TIME);
			hudButtonsPressed(hud, (down & KEY_A) != 0, (down & KEY_X) != 0);
			hudTick(hud, scene, pl, cam, hudState != 0, FRAME_TIME);
		}

		animSetSheetEvictor(evictEffectSheet);
		animNextFrame();
		u64 t0 = svcGetSystemTick();
		int actorCount = sceneActors(scene, gActors, SCENE_MAX_OBJECTS);
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		const uint8_t* bg = st.hdr->bgColor;
		C2D_TargetClear(top, C2D_Color32(bg[0], bg[1], bg[2], 255));
		C2D_SceneBegin(top);
		// The camera shake moves the whole picture (the renderer's offset).
		float drawX = view.x - scene->shakeOffsetX, drawY = view.y - scene->shakeOffsetY;
		// (the specials' dim, or a cutscene's black background ambient color)
		float ambient = scene->backgroundAmbient[3] / 255.0f;
		st.backgroundDim = scene->backgroundDim > ambient ? scene->backgroundDim : ambient;
		stageDraw(&st, drawX, drawY, cam->x + CAMERA_FRAME_W / 2.0f, cam->y + CAMERA_FRAME_H / 2.0f, gActors, actorCount);
		drawCutsceneOverlays(scene, cam->x, cam->y, drawX, drawY);
		// Player.RenderOverlay, then MainHUD's screen
		if (gPlayerIn)
			hudDrawOverlay(hud, scene, pl, drawX, drawY);
		if (loaded)
			hudDraw(hud, scene, pl);
		// The HUD is the screen's, not the stage's: the game's 480x270 screen centered on the top screen (wherever the
		// 3DS view sits within the camera's frame).
		// (The go arrow keeps to the screen's top right corner: the 3DS screen's, as the game's sits on its own.)
		goArrowDraw(400.0f - CAMERA_FRAME_W, 0);
		completionDraw(&completionHUD, (400.0f - CAMERA_FRAME_W) / 2, (240.0f - CAMERA_FRAME_H) / 2, fontNamed);
		// (The prompt hangs off the screen's bottom right corner: the 3DS screen's, not the centered game screen's.)
		if (completionIsIdle(&completionHUD))
			drawAcceptPrompt(400.0f - CAMERA_FRAME_W, 240.0f - CAMERA_FRAME_H);
		if (hudState >= 6 && !gEnding) {
			float a = hudState == 6 ? gEndStageFade / END_STAGE_FADE : 1; // (black from then on)
			C2D_DrawRectSolid(0, 0, 1, 400, 240, C2D_Color32(0, 0, 0, (u8)(255 * (a > 1 ? 1 : a))));
		}
		if (gEnding)
			endingDraw(gEnding);
		if (overlay)
			drawCollision(&st, drawX, drawY);
		C3D_FrameEnd(0);
		(void)t0;
		// citro3d's measures of the last frame: CPU time building it, GPU time drawing it. Maxima start after
		// the first seconds (when sheets are still loading).
		float cpu = C3D_GetProcessingTime(), gpu = C3D_GetDrawingTime();
		cpuMs = cpuMs * 0.9f + cpu * 0.1f;
		gpuMs = gpuMs * 0.9f + gpu * 0.1f;
		if (++frames > 180) {
			if (cpu > cpuMsMax)
				cpuMsMax = cpu;
			if (gpu > gpuMsMax)
				gpuMsMax = gpu;
			if (cpu + (tickMs > 0 ? tickMs : 0) > 16.6f || gpu > 16.6f)
				slowFrames++;
		} else {
			tickMsMax = 0;
		}

		if (!menu.open && --statusTimer <= 0) {
			statusTimer = 15;
			int enemies = 0;
			for (int i = 0; i < scene->objectCount; i++)
				if (scene->objects[i]->kind == OBJ_ENEMY && scene->objects[i]->active)
					enemies++;
			const Character* c = &pl->c;
			printf("\x1b[1;1HTMN3DS play mode\x1b[K\n\n");
			printf("stage  %s%s\x1b[K\n", stagePaths[stageIndex] + 6, hasLevel ? "" : " (no level)");
			printf("char   %s  hp %d\x1b[K\n", pl->chr->name, (int)c->hp);
			printf("state  %s\x1b[K\n", playerStateName(c->state));
			printf("anim   %s:%d\x1b[K\n", animatorName(&c->anim), c->anim.frame);
			printf("pos    %.0f, %.0f  z %.0f  floor %.0f\x1b[K\n", c->obj.pos.x, c->obj.pos.y, c->obj.pos.z,
			       c->floorHeight);
			printf("enemies %d  %s\x1b[K\n", enemies, scene->currentCameraBlock ? "camera locked" : "");
			printf("frame  %d, %d  view %d, %d\x1b[K\n\n", (int)cam->x, (int)cam->y, (int)view.x, (int)view.y);
			int particles = 0, effects = 0;
			for (int i = 0; i < scene->objectCount; i++) {
				const SceneObject* o = scene->objects[i];
				if (o->kind == OBJ_FX && o->active)
					effects++;
				if (o->kind == OBJ_PARTICLEFX && o->active)
					for (int k = 0; k < ((const ParticleFX*)o)->systemCount; k++)
						particles += ((const ParticleFX*)o)->systems[k].particleCount;
			}
			if (particles > maxParticles)
				maxParticles = particles;
			if (effects > maxFX)
				maxFX = effects;
			printf("linear free %.1f MB  sets %d/%d, sheets %d/%d\x1b[K\n", linearSpaceFree() / 1048576.0f,
			       gDataSetCount, MAX_DATA_SETS, gSheetSetCount, MAX_SHEET_SETS);
			int voicePeak, voiceFails;
			audioVoiceStats(&voicePeak, &voiceFails);
			printf("sound %s, %.1f MB, voices %d/22 (%d dropped)  %s\x1b[K\n",
			       audioHasDSP() ? "on" : "off (no /3ds/dspfirm.cdc)", audioBankBytes() / 1048576.0f, voicePeak,
			       voiceFails, audioCurrentMusic());
			const char* lastLate;
			int late = animLateLoads(&lastLate);
			printf("late sheets %d %.30s\x1b[K\n", late, late ? lastLate + (strlen(lastLate) > 30 ? strlen(lastLate) - 30 : 0) : "");
			printf("update %.1f ms (max %.1f)\x1b[K\n", tickMs, tickMsMax);
			printf("draw cpu %.1f (max %.1f) gpu %.1f (max %.1f)\x1b[K\n", cpuMs, cpuMsMax, gpuMs, gpuMsMax);
			printf("slow frames %d\x1b[K\n", slowFrames);
			printf("fx %d (max %d)  particles %d (max %d)\x1b[K\n\x1b[K", effects, maxFX, particles, maxParticles);
			printf("\x1b[25;1HMove: pad (double-tap: sprint)\nB jump   Y attack (hold: heavy)\nA dodge  X special\nL taunt  START menu");
		}
	}
	if (loaded || stageLoaded) {
		sceneFree(scene);
		levelFree(&gLevel);
		freeSets();
	}
	if (stageLoaded)
		stageFree(&st);
	for (unsigned i = 0; i < sizeof(gFonts) / sizeof(gFonts[0]); i++)
		fontFree(&gFonts[i]);
	completionFree(&completionHUD);
	hudDestroy(hud);
	freeButtonGlyphs();
	gPlaySoundHook = NULL;
	gAudioHooks = NULL;
	audioExit();
	free(attackBlob);
	free(chars.blob);
}
