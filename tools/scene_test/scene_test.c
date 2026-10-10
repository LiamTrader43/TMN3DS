// Replays a whole-stage trace of the original game (TMNTExtract `scene`, TSCN v3 plus its TRNG random draw
// log) through the port's scene and compares every character, frame by frame.
//
//   scene_test <romfsDir> <stage.stg> <level.lvl> <character> <trace.scn> <trace.rng> [frames] [-v]
//
// The game's random draws come from one generator shared by everything, including parts the port doesn't
// have yet (particles, sounds, effects). So each call site gets its own queue of the values the game drew
// there, in order, and the test also checks that each ported call site draws as often as the game's.
// What the port can't run yet comes from the trace: the player and camera during cutscenes, and the
// wave-blocking state of cutscene players and spawners.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../include/stage_format.h"
#include "../../source/camblock.h"
#include "../../source/enemy.h"
#include "../../source/player.h"
#include "../../source/settings.h"
#include "../../source/breakable.h"
#include "../../source/projectile.h"
#include "../../source/spawner.h"
#include "../../source/trigger.h"
#include "../../source/fx.h"
#include "../../source/particles.h"
#include "../../source/cutscene.h"
#include "../../source/pickup.h"

static void* readAll(const char* path, size_t* size)
{
	FILE* f = fopen(path, "rb");
	if (!f) {
		fprintf(stderr, "can't open %s\n", path);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	*size = (size_t)ftell(f);
	fseek(f, 0, SEEK_SET);
	void* d = malloc(*size + 1);
	if (fread(d, 1, *size, f) != *size)
		exit(2);
	fclose(f);
	return d;
}

// ---- Random draw log: a queue per call site (the first game method of its recorded stack) ----

#define MAX_KEYS 512

typedef struct {
	char      key[96];
	uint32_t* values;
	int*      frames;
	int       count, next;
	bool      used;            // the port draws here
	int       portThisFrame;   // the queue position at the start of the frame
} SiteQueue;

static SiteQueue gQueues[MAX_KEYS];
static int gQueueCount;
static bool gRandomError;
static int gFrame;

// SCNSOUNDS=1: every sound the port plays, by frame (printing only: no random draws).
static void printSound(const char* name) { printf("  frame %d: sound %s\n", gFrame, name); }

static SiteQueue* queueFor(const char* key, bool create)
{
	for (int i = 0; i < gQueueCount; i++)
		if (!strcmp(gQueues[i].key, key))
			return &gQueues[i];
	if (!create || gQueueCount >= MAX_KEYS)
		return NULL;
	SiteQueue* q = &gQueues[gQueueCount++];
	memset(q, 0, sizeof(*q));
	snprintf(q->key, sizeof(q->key), "%s", key);
	return q;
}

// The game's JIT inlines some methods once it recompiles them mid-run, after which their draws show the
// caller as the first frame of the stack. These stacks belong to the inlined method.
static const struct {
	const char* stack;  // the recorded stack, from its start
	const char* site;   // the method that draws
} kInlined[] = {
	// Attack states' destructors (their only draws are StopAttack's), inlined into the state or into the FSM.
	{ "EnemySpawn.StateJumpKick < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateAttackDefault < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateAttack2 < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateAttackFinisher < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateQuickMeleeAttack < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateCounterAttack < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateGroundPound < FSM.ChangeState", "Enemy.StopAttack" },
	{ "Enemy.BaseStateAttack < FSM.ChangeState", "Enemy.StopAttack" },
	{ "FSM.ChangeState", "Enemy.StopAttack" },
	// The camera's shake, inlined into its PostTick.
	{ "GameCamera2d.PostTick", "GameCamera2d.UpdateCameraShake" },
	// FX.Reset, inlined into the pool's SpawnObject late in the run.
	{ "GameObjectPoolManager.SpawnObject", "FX.Reset" },
	// Helpers.Shuffle, inlined into GameInfo.SelectRandomizedFX.
	{ "GameInfo.SelectRandomizedFX", "Helpers.Shuffle" },
};

// The particle systems' draws all happen within a ParticleFX's tick, in one fixed order; the game's JIT
// inlines those methods into each other partway through the run, so they share one queue (which also checks
// their order).
static const char* particleKey(const char* site)
{
	return !strncmp(site, "Particle", 8) ? "Particles" : site;
}

// The queue key for a recorded stack: its first method (or the inlined one it stands for).
static const char* siteKey(char* stack)
{
	for (unsigned i = 0; i < sizeof(kInlined) / sizeof(kInlined[0]); i++)
		if (!strncmp(stack, kInlined[i].stack, strlen(kInlined[i].stack)))
			return kInlined[i].site;
	char* lt = strstr(stack, " < ");
	if (lt)
		*lt = 0;
	return particleKey(stack);
}

static void loadRandomLog(const char* path)
{
	size_t size;
	uint8_t* d = readAll(path, &size);
	if (((uint32_t*)d)[0] != 0x474E5254u) {
		fprintf(stderr, "%s: not a TRNG log\n", path);
		exit(2);
	}
	// First pass: find the site table at the end.
	size_t p = 8;
	while (*(int32_t*)(d + p) != -1)
		p += 12;
	size_t recordsEnd = p;
	p += 4;
	int nsites = *(int32_t*)(d + p);
	p += 4;
	SiteQueue** siteQueue = calloc((size_t)nsites, sizeof(*siteQueue));
	for (int i = 0; i < nsites; i++) {
		int n = 0, shift = 0;
		for (;;) {
			uint8_t b = d[p++];
			n |= (b & 0x7F) << shift;
			shift += 7;
			if (!(b & 0x80))
				break;
		}
		char name[512];
		memcpy(name, d + p, (size_t)n < sizeof(name) - 1 ? (size_t)n : sizeof(name) - 1);
		name[n < (int)sizeof(name) - 1 ? n : (int)sizeof(name) - 1] = 0;
		p += (size_t)n;
		siteQueue[i] = queueFor(siteKey(name), true);
	}
	// Second pass: count, then fill.
	for (size_t q = 8; q < recordsEnd; q += 12)
		siteQueue[*(int32_t*)(d + q + 4)]->count++;
	for (int i = 0; i < gQueueCount; i++) {
		gQueues[i].values = malloc(sizeof(uint32_t) * (size_t)(gQueues[i].count + 1));
		gQueues[i].frames = malloc(sizeof(int) * (size_t)(gQueues[i].count + 1));
		gQueues[i].count = 0;
	}
	for (size_t q = 8; q < recordsEnd; q += 12) {
		SiteQueue* sq = siteQueue[*(int32_t*)(d + q + 4)];
		sq->frames[sq->count] = *(int32_t*)(d + q);
		sq->values[sq->count++] = *(uint32_t*)(d + q + 8);
	}
	free(siteQueue);
	free(d);
}

static uint32_t replayRandom(void* ctx, const char* site)
{
	(void)ctx;
	// SCNSITEFRAME=<frame>: every draw the port makes that frame, in order.
	if (getenv("SCNSITEFRAME") && gFrame == atoi(getenv("SCNSITEFRAME")))
		fprintf(stderr, "    draw %s\n", site);
	site = particleKey(site);
	SiteQueue* q = queueFor(site, false);
	q = q ? q : queueFor(site, true);
	q->used = true;
	if (q->next >= q->count) {
		if (!gRandomError)
			printf("  frame %d: the port draws at %s, the game has no more draws there\n", gFrame, site);
		gRandomError = true;
		return 0;
	}
	return q->values[q->next++];
}

static void beginFrameDraws(void)
{
	for (int i = 0; i < gQueueCount; i++)
		gQueues[i].portThisFrame = gQueues[i].next;
}

// Every ported call site must have drawn exactly as often as the game's this frame; the draws of call
// sites the port doesn't have are skipped.
// While the intro cutscene drives the player (not ported), its animations' effects aren't the port's.
static bool gInCutscene;

static bool checkDrawCounts(int frame)
{
	bool ok = true;
	for (int i = 0; i < gQueueCount; i++) {
		SiteQueue* q = &gQueues[i];
		int start = q->portThisFrame;
		int game = 0;
		while (start + game < q->count && q->frames[start + game] == frame)
			game++;
		int port = q->next - start;
		if (q->used && game != port && !(gInCutscene && !strcmp(q->key, "FX.Reset"))) {
			printf("  frame %d: %s drew %d time(s) in the game, %d in the port\n", frame, q->key, game, port);
			ok = false;
		}
		if (!q->used || port < game)
			q->next = start + game;
	}
	return ok;
}

// Skips the game's draws before a frame (its setup resets, which the port also makes, from its own
// generator, since their values never matter).
static void skipDrawsBefore(int frame)
{
	for (int i = 0; i < gQueueCount; i++)
		while (gQueues[i].next < gQueues[i].count && gQueues[i].frames[gQueues[i].next] < frame)
			gQueues[i].next++;
}

// ---- Trace ----

enum { H_AX, H_AY, H_DX, H_DY, H_APX, H_APY, H_DPX, H_DPY, H_HELD, H_PRESSED, H_CAMX, H_CAMY, H_PATH, H_CAMBLOCK, H_CUTSCENE,
       H_FREEZE, H_DRAWS, H_COUNT };
enum { C_ID, C_ACTIVE, C_X, C_Y, C_Z, C_SX, C_SY, C_SZ, C_MX, C_MY, C_MZ, C_AX, C_AY, C_AZ, C_STATE, C_SPAWN, C_ANIM, C_FRAME,
       C_FLIP, C_HP, C_ATTACK, C_PAUSED, C_FROZEN, C_BODY, C_MASK, C_TIMER, C_TARGET, C_SLOT, C_VISIBLE, C_DELAY, C_INDEX,
       C_COUNT };
static const char* kCharColumns[C_COUNT] = { "id", "active", "x", "y", "z", "speedX", "speedY", "speedZ", "maxX", "maxY", "maxZ",
	"accX", "accY", "accZ", "state", "spawnState", "anim", "frame", "flip", "hp", "attackState", "paused", "frozen",
	"body", "mask", "localTimer", "target", "slot", "visible", "delay", "index" };

typedef struct {
	const float* head;
	int          nblocks;
	const float* blocks;   // 4 per block
	int          nwave;
	const float* wave;     // 3 per wave object
	int          nchars;
	const float* chars;    // C_COUNT per character
} Row;

typedef struct {
	int     frames;
	Row*    rows;
	char**  types;
	int     ntypes;
} Trace;

static void loadTrace(const char* path, Trace* t)
{
	size_t size;
	uint8_t* d = readAll(path, &size);
	if (((uint32_t*)d)[0] != 0x4E435354u || ((int32_t*)d)[1] != 3) {
		fprintf(stderr, "%s: not a TSCN v3 trace\n", path);
		exit(2);
	}
	size_t p = 8 + 12;
	t->frames = *(int32_t*)(d + p);
	p += 4;
	t->rows = calloc((size_t)t->frames, sizeof(Row));
	for (int f = 0; f < t->frames; f++) {
		int n = *(int32_t*)(d + p);
		p += 4;
		const float* r = (const float*)(d + p);
		p += (size_t)n * 4;
		Row* row = &t->rows[f];
		row->head = r;
		int k = H_COUNT;
		row->nblocks = (int)r[k++];
		row->blocks = r + k;
		k += row->nblocks * 4;
		row->nwave = (int)r[k++];
		row->wave = r + k;
		k += row->nwave * 3;
		row->nchars = (int)r[k++];
		row->chars = r + k;
	}
	t->ntypes = *(int32_t*)(d + p);
	p += 4;
	t->types = calloc((size_t)t->ntypes, sizeof(char*));
	for (int i = 0; i < t->ntypes; i++) {
		int n = 0, shift = 0;
		for (;;) {
			uint8_t b = d[p++];
			n |= (b & 0x7F) << shift;
			shift += 7;
			if (!(b & 0x80))
				break;
		}
		t->types[i] = malloc((size_t)n + 1);
		memcpy(t->types[i], d + p, (size_t)n);
		t->types[i][n] = 0;
		p += (size_t)n;
	}
}

// ---- Stage ----

static void loadStage(const char* path, CollisionMap* map, const float** camPath, int* pathCount, float* camX, float* camY)
{
	size_t size;
	uint8_t* stg = readAll(path, &size);
	const TstgHeader* h = (const TstgHeader*)stg;
	if (h->magic != TSTG_MAGIC || h->version != TSTG_VERSION) {
		fprintf(stderr, "%s: not a v%d stage\n", path, TSTG_VERSION);
		exit(2);
	}
	uint8_t* p = stg + sizeof(*h);
	p += h->sheetCount * 4 + h->priorityCount * sizeof(TstgPriority) + h->animSetCount * 4;
	p += h->imageCount * sizeof(TstgImage) + h->pieceCount * sizeof(TanmPiece);
	p += h->spriteCount * sizeof(TstgSprite) + h->animCount * sizeof(TstgAnim);
	const TstgObject* objects = (const TstgObject*)p;
	p += h->objectCount * sizeof(TstgObject);
	size_t cells = (size_t)h->hmWidth * h->hmHeight;
	*map = (CollisionMap){ .width = h->hmWidth, .height = h->hmHeight, .tileSize = h->hmTileSize };
	map->heights = (const int16_t*)p;          p += cells * 2;
	map->flags = (const uint16_t*)p;           p += cells * 2;
	map->pitHeights = (const int16_t*)p;       p += cells * 2;
	map->tileMasks = (const uint16_t*)p;       p += cells * 2;
	map->tileMasksFlipped = (const uint16_t*)p; p += cells * 2;
	*camPath = (const float*)p;
	*pathCount = h->pathCount;
	const char* strings = (const char*)(p + h->pathCount * 8);
	*camX = *camY = 0;
	for (uint32_t i = 0; i < h->objectCount; i++) {
		if (!strcmp(strings + objects[i].type, "BeatEmUpCamera")) {
			*camX = objects[i].x;
			*camY = objects[i].y;
		}
	}
}

typedef struct {
	char    path[128];
	AnimSet set;
} LoadedSet;

static LoadedSet gSets[256];
static int gSetCount;

static const AnimSet* loadSet(const char* romfs, const char* rel)
{
	for (int i = 0; i < gSetCount; i++)
		if (!strcmp(gSets[i].path, rel))
			return &gSets[i].set;
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", romfs, rel);
	size_t size;
	void* blob = readAll(path, &size);
	if (gSetCount >= 256) {
		fprintf(stderr, "too many animation sets\n");
		exit(2);
	}
	LoadedSet* l = &gSets[gSetCount++];
	snprintf(l->path, sizeof(l->path), "%s", rel);
	if (!animDataParse(&l->set, blob, size)) {
		fprintf(stderr, "%s: bad animation set\n", path);
		exit(2);
	}
	return &l->set;
}

// ---- Main ----

// The player, brought in by the intro cutscene (Scene2d.SpawnPlayer).
static Player gPlayer;
static bool gPlayerAdded;
static const TchrCharacter* gChr;
static const TchrHeader* gChars;
static const AnimSet* gPlayerSet;
static const AttackList* gAttacks;
static const uint8_t* gLvl;
static const char* gRomfs;

static bool spawnPlayer(Scene* s, int id, Vec3 pos, void* ctx)
{
	(void)ctx;
	if (id != 0 || gPlayerAdded)
		return false;
	const LvlHeader* lh = (const LvlHeader*)gLvl;
	playerInit(&gPlayer, gChr, &gChars->settings, gPlayerSet, gAttacks, s, NULL, NULL);
	const LvlPlayerClass* classes = (const LvlPlayerClass*)(gLvl + lh->playerClassesOffset);
	for (uint32_t k = 0; k < lh->playerClassCount; k++)
		if (!strcmp(classes[k].name, gChr->name))
			playerSetClass(&gPlayer, &classes[k]);
	playerLinkMessages(&gPlayer);
	playerSpawn(&gPlayer, pos.x, pos.y, pos.z);
	gPlayerAdded = true;
	return true;
}

static const AnimSet* loadSetForCutscene(const char* path);

static const ObjectVT puppetVT = { 0 };
static const ObjectVT* livePlayerVT;

static bool isWaveObjectType(const char* type)
{
	return !strcmp(type, "CutscenePlayer") || !strcmp(type, "AnimatedSpawner") || !strcmp(type, "Breakable") ||
	       !strcmp(type, "Throwable");
}

static const char* stateName(const SceneObject* o, int state)
{
	return o->kind == OBJ_PLAYER ? playerStateName(state) : enemyStateName(state);
}

int main(int argc, char** argv)
{
	if (argc < 7) {
		fprintf(stderr, "usage: scene_test <romfsDir> <stage.stg> <level.lvl> <character> <trace.scn> <trace.rng> [frames] [-v]\n");
		return 2;
	}
	const char* romfs = argv[1];
	int maxFrames = argc > 7 ? atoi(argv[7]) : 0;
	bool verbose = argc > 8 && !strcmp(argv[8], "-v");
	if (getenv("SCNSOUNDS"))
		gPlaySoundHook = printSound;

	CollisionMap map;
	const float* camPath;
	int pathCount;
	float camX, camY;
	loadStage(argv[2], &map, &camPath, &pathCount, &camX, &camY);

	size_t size;
	uint8_t* lvl = readAll(argv[3], &size);
	const LvlHeader* lh = (const LvlHeader*)lvl;
	if (lh->magic != LVL_MAGIC) {
		fprintf(stderr, "%s: not a level file\n", argv[3]);
		return 2;
	}
	const LvlObject* objs = (const LvlObject*)(lvl + lh->objectsOffset);
	const LvlEnemy* enemies = (const LvlEnemy*)(lvl + lh->enemiesOffset);
	const LvlCamBlock* blocks = (const LvlCamBlock*)(lvl + lh->camBlocksOffset);
	const LvlWave* waves = (const LvlWave*)(lvl + lh->wavesOffset);
	static LevelGroups groups;
	enemySetBossGroups(&groups);
	groups = (LevelGroups){ (const LvlGroup*)(lvl + lh->groupsOffset), (const int32_t*)(lvl + lh->groupMembersOffset),
	                       (int)lh->groupCount };
	gSettings = *(const LvlSettings*)(lvl + lh->settingsOffset);
	flashBuildSettingsAnims();

	char path[512];
	snprintf(path, sizeof(path), "%s/attacks.bin", romfs);
	uint8_t* atk = readAll(path, &size);
	AttackList attacks = { (const AttackStats*)(atk + 12), (int)((const uint32_t*)atk)[2] };

	snprintf(path, sizeof(path), "%s/characters.bin", romfs);
	uint8_t* chars = readAll(path, &size);
	const TchrHeader* ch = (const TchrHeader*)chars;
	const TchrCharacter* chr = NULL;
	for (int i = 0; i < ch->count; i++)
		if (!strcmp(((const TchrCharacter*)(ch + 1))[i].name, argv[4]))
			chr = &((const TchrCharacter*)(ch + 1))[i];
	if (!chr) {
		fprintf(stderr, "no character %s\n", argv[4]);
		return 2;
	}

	Trace trace;
	loadTrace(argv[5], &trace);
	loadRandomLog(argv[6]);

	// The scene, object for object in the game's order.
	static StageCamera cam;
	cameraInit(&cam, camPath, pathCount, (float)(map.width * map.tileSize), (float)(map.height * map.tileSize), camX, camY);
	static Scene scene;
	sceneInit(&scene, &cam, &map, &attacks);
	int nall = (int)lh->objectCount, nobj = 0; // all objects (pooled ones last); the scene's own
	while (nobj < nall && !(objs[nobj].flags & LVL_OBJ_POOLED))
		nobj++;
	const LvlSpawner* spawnerData = (const LvlSpawner*)(lvl + lh->spawnersOffset);
	const LvlPool* poolData = (const LvlPool*)(lvl + lh->poolsOffset);
	AnimatedSpawner* spawners = calloc(lh->spawnerCount ? lh->spawnerCount : 1, sizeof(AnimatedSpawner));
	Enemy* enemyObjs = calloc(lh->enemyCount, sizeof(Enemy));
	const LvlProjectile* projData = (const LvlProjectile*)(lvl + lh->projectilesOffset);
	Projectile* projObjs = calloc(lh->projectileCount ? lh->projectileCount : 1, sizeof(Projectile));
	const LvlBreakable* brkData = (const LvlBreakable*)(lvl + lh->breakablesOffset);
	Breakable* brkObjs = calloc(lh->breakableCount ? lh->breakableCount : 1, sizeof(Breakable));
	CamBlock* blockObjs = calloc(lh->camBlockCount, sizeof(CamBlock));
	const LvlTrigger3D* trigData = (const LvlTrigger3D*)(lvl + lh->trigger3DsOffset);
	Trigger3D* triggers = calloc(lh->trigger3DCount ? lh->trigger3DCount : 1, sizeof(Trigger3D));
	const LvlFX* fxData = (const LvlFX*)(lvl + lh->fxOffset);
	FX* fxObjs = calloc(lh->fxCount ? lh->fxCount : 1, sizeof(FX));
	const LvlBasicAnim* basicData = (const LvlBasicAnim*)(lvl + lh->basicAnimsOffset);
	BasicAnim* basicObjs = calloc(lh->basicAnimCount ? lh->basicAnimCount : 1, sizeof(BasicAnim));
	const LvlPickup* pickupData = (const LvlPickup*)(lvl + lh->pickupsOffset);
	Pickup* pickupObjs = calloc(lh->pickupCount ? lh->pickupCount : 1, sizeof(Pickup));
	gRomfs = romfs;
	CutsceneLibrary cutsceneLib = {
		(const LvlCutscene*)(lvl + lh->cutscenesOffset), (const LvlCutsceneCast*)(lvl + lh->cutsceneCastsOffset),
		(const LvlCutsceneAction*)(lvl + lh->cutsceneActionsOffset),
		(const LvlCutsceneVO*)(lvl + lh->cutsceneVOsOffset),
	};
	const LvlCutscenePlayer* cutscenePlayerData = (const LvlCutscenePlayer*)(lvl + lh->cutscenePlayersOffset);
	CutscenePlayer* cutscenePlayers = calloc(lh->cutscenePlayerCount ? lh->cutscenePlayerCount : 1, sizeof(CutscenePlayer));
	const LvlParticleFX* pfxData = (const LvlParticleFX*)(lvl + lh->particleFXOffset);
	ParticleFX* pfxObjs = calloc(lh->particleFXCount ? lh->particleFXCount : 1, sizeof(ParticleFX));
	static ParticleLibrary plib;
	plib.projects = (const LvlParticleProject*)(lvl + lh->particleProjectsOffset);
	plib.emitterInstances = (const LvlEmitterInstance*)(lvl + lh->emitterInstancesOffset);
	plib.emitterPatterns = (const LvlEmitterPattern*)(lvl + lh->emitterPatternsOffset);
	plib.particleInstances = (const LvlParticleInstance*)(lvl + lh->particleInstancesOffset);
	plib.particlePatterns = (const LvlParticlePattern*)(lvl + lh->particlePatternsOffset);
	const AnimSet** patternSets = calloc(lh->particlePatternCount ? lh->particlePatternCount : 1, sizeof(AnimSet*));
	for (uint32_t i = 0; i < lh->particlePatternCount; i++)
		if (plib.particlePatterns[i].animSet[0])
			patternSets[i] = loadSet(romfs, plib.particlePatterns[i].animSet);
	plib.patternSets = patternSets;
	WaveProxy* proxies = calloc((size_t)nobj, sizeof(WaveProxy));
	Bumper* bumpers = calloc((size_t)nobj, sizeof(Bumper));
	static CameraObject camObj;
	for (int i = 0; i < nall; i++) {
		const LvlObject* o = &objs[i];
		if (o->kind == LVL_OBJ_ENEMY) {
			const LvlEnemy* e = &enemies[o->data];
			enemyInit(&enemyObjs[o->data], e, o, loadSet(romfs, e->e.animSet),
			          e->e.equipmentAnimSet[0] ? loadSet(romfs, e->e.equipmentAnimSet) : NULL,
			          (const LvlEquipPair*)(lvl + lh->equipPairsOffset), &attacks, &scene);
			if (e->e.boss >= 0 && (uint32_t)e->e.boss < lh->bossCount) {
				const LvlBoss* bd = (const LvlBoss*)(lvl + lh->bossesOffset) + e->e.boss;
				enemyInitBoss(&enemyObjs[o->data], bd, bd->blastFXAnimSet[0] ? loadSet(romfs, bd->blastFXAnimSet) : NULL,
				              &attacks);
			}
		} else if (o->kind == LVL_OBJ_CAMBLOCK) {
			const LvlCamBlock* b = &blocks[o->data];
			camBlockInit(&blockObjs[o->data], b, waves + b->firstWave, &groups, o, &scene);
		} else if (o->kind == LVL_OBJ_BUMPER) {
			bumperInit(&bumpers[i], &scene, o->name, (Vec3){ o->pos[0], o->pos[1], o->pos[2] }, o->startActive,
			           (BodyBox){ o->box.x, o->box.y, o->box.w, o->box.h }, o->flags);
		} else if (o->kind == LVL_OBJ_CAMERA) {
			cameraObjectInit(&camObj, o, &scene);
		} else if (o->kind == LVL_OBJ_PROJECTILE) {
			const LvlProjectile* pd = &projData[o->data];
			projectileInit(&projObjs[o->data], pd, o, loadSet(romfs, pd->animSet), &attacks, &plib, &scene);
		} else if (o->kind == LVL_OBJ_BREAKABLE) {
			const LvlBreakable* bd = &brkData[o->data];
			breakableInit(&brkObjs[o->data], bd, o, loadSet(romfs, bd->b.animSet), &attacks, &scene);
		} else if (o->kind == LVL_OBJ_BASICANIM) {
			basicAnimInit(&basicObjs[o->data], &basicData[o->data], o, loadSet(romfs, basicData[o->data].animSet), &scene);
		} else if (o->kind == LVL_OBJ_PICKUP) {
			pickupInit(&pickupObjs[o->data], &pickupData[o->data], o, loadSet(romfs, pickupData[o->data].animSet), &scene);
		} else if (o->kind == LVL_OBJ_FX) {
			fxInit(&fxObjs[o->data], &fxData[o->data], o, loadSet(romfs, fxData[o->data].animSet), &scene);
		} else if (o->kind == LVL_OBJ_PARTICLEFX) {
			particleFXInit(&pfxObjs[o->data], &pfxData[o->data], o, &plib, &scene);
		} else if (o->kind == LVL_OBJ_TRIGGER3D) {
			trigger3DInit(&triggers[o->data], &trigData[o->data], o, &scene);
		} else if (o->kind == LVL_OBJ_SPAWNER) {
			const LvlSpawner* sd = &spawnerData[o->data];
			spawnerInit(&spawners[o->data], sd, o, loadSet(romfs, sd->animSet), &scene);
		} else if (o->kind == LVL_OBJ_CUTSCENE_PLAYER) {
			cutscenePlayerInit(&cutscenePlayers[o->data], &cutscenePlayerData[o->data], &cutsceneLib, o, loadSetForCutscene,
			                   &scene);
		} else {
			waveProxyInit(&proxies[i], o, isWaveObjectType(o->type), &scene);
		}
	}
	// The enemy pools.
	for (uint32_t i = 0; i < lh->poolCount && i < SCENE_MAX_POOLS; i++) {
		ScenePool* sp = &scene.pools[scene.poolCount++];
		sp->key = poolData[i].key;
		sp->sceneObject = poolData[i].sceneObject;
		for (int k = 0; k < poolData[i].count && k < SCENE_MAX_POOL_SIZE; k++) {
			const LvlObject* o = &objs[poolData[i].firstObject + k];
			sp->objects[sp->count++] = o->kind == LVL_OBJ_PROJECTILE ? &projObjs[o->data].c.obj
			                         : o->kind == LVL_OBJ_FX         ? &fxObjs[o->data].obj
			                         : o->kind == LVL_OBJ_PARTICLEFX ? &pfxObjs[o->data].obj
			                                                         : &enemyObjs[o->data].c.obj;
		}
	}
	// Cutscene.Init: the casts find their objects.
	for (uint32_t i = 0; i < lh->cutscenePlayerCount; i++)
		cutscenePlayerResolve(&cutscenePlayers[i]);
	// The intro brings the player in.
	gChr = chr;
	gChars = ch;
	gPlayerSet = loadSet(romfs, chr->animSet);
	gAttacks = &attacks;
	gLvl = lvl;
	scene.spawnPlayer = spawnPlayer;
	// The setup resets draw the game's values too (decorations start on random frames), then the rest of the
	// game's setup draws are skipped.
	scene.randomOverride = replayRandom;
	// (The game resets the stage's scene twice while it loads.)
	sceneReset(&scene);
	sceneReset(&scene);
	cameraObjectCollectBlocks(&camObj, &scene);

#define pl gPlayer
	bool playerAdded = false, playerLive = false, cameraTargeted = false;

	skipDrawsBefore(1);
	const float dt = 1.0f / 60.0f;
	int frames = maxFrames > 0 && maxFrames < trace.frames ? maxFrames : trace.frames;
	int playerIndex = -1;
	// The game's player in the trace: "<class>|POOLED_<character>_<n>".
	char playerTag[64];
	snprintf(playerTag, sizeof(playerTag), "|POOLED_%s_", argv[4]);
	for (int f = 0; f < frames; f++) {
		gFrame = f;
		const Row* r = &trace.rows[f];
		const Row* prev = f > 0 ? &trace.rows[f - 1] : r;
		// The game's player in the trace (from when its cutscene spawns it).
		for (int k = 0; k < r->nchars; k++) {
			const float* c = r->chars + k * C_COUNT;
			if ((int)c[C_INDEX] >= nobj && strstr(trace.types[(int)c[C_ID]], playerTag))
				playerIndex = (int)c[C_INDEX];
		}
		// Wave objects not ported: their state from the game (as of the previous frame).
		for (int k = 0; k < prev->nwave; k++) {
			const float* w = prev->wave + k * 3;
			int idx = (int)w[0];
			if (idx >= 0 && idx < nobj && objs[idx].kind == LVL_OBJ_OTHER) {
				proxies[idx].obj.active = w[1] != 0;
				proxies[idx].blocking = w[2] != 0;
			}
		}
		PlayerInput in = {
			.analogX = r->head[H_AX], .analogY = r->head[H_AY], .digitalX = r->head[H_DX], .digitalY = r->head[H_DY],
			.analogPressedX = r->head[H_APX], .analogPressedY = r->head[H_APY],
			.digitalPressedX = r->head[H_DPX], .digitalPressedY = r->head[H_DPY],
			.held = (uint8_t)r->head[H_HELD], .pressed = (uint8_t)r->head[H_PRESSED],
		};
		if (playerAdded)
			playerSetInput(&pl, &in);

		// SCNNP=1: always a ninja power stack, as the oracle run gave the game's player.
		if (playerLive && getenv("SCNNP") && !strcmp(getenv("SCNNP"), "1") && pl.ninjaPowerStacks == 0)
			pl.ninjaPowerStacks = 1;
		beginFrameDraws();
		sceneTick(&scene, dt);
		playerAdded = playerLive = gPlayerAdded;
		// The camera follows the player from when it's spawned (before that, it's where the game's is).
		if (playerAdded) {
			if (!cameraTargeted) {
				cameraAddTarget(&cam, pl.c.obj.pos.x, pl.c.obj.pos.y, pl.c.floorHeight);
				cameraTargeted = true;
			}
			// (A freeze frame holds the cameras.)
			if (!scene.frozeThisFrame) {
				if (playerShouldCameraTarget(&pl))
					cameraUpdate(&cam, pl.c.obj.pos.x, pl.c.obj.pos.y, pl.c.floorHeight, dt);
				else
					cameraUpdateNoTarget(&cam, dt);
				sceneUpdateCameraShake(&scene, dt);
			}
		} else {
			cam.x = r->head[H_CAMX];
			cam.y = r->head[H_CAMY];
			if (!scene.frozeThisFrame)
				sceneUpdateCameraShake(&scene, dt); // (the camera shakes before anyone's in)
		}

		// SCNSTATES=1: the player's state changes (and freeze frames).
		static int lastState = -1;
		if (playerLive && getenv("SCNSTATES") && (pl.c.state != lastState || scene.frozeThisFrame)) {
			printf("  f%d state %s%s\n", f, playerStateName(pl.c.state), scene.frozeThisFrame ? " (freeze frame)" : "");
			lastState = pl.c.state;
		}
		if (verbose && playerLive)
			printf("  f%d player pos (%.4f %.4f %.4f) spd (%.4f %.4f %.4f) max (%.4f %.4f %.4f) acc (%.4f %.4f %.4f) body %d mask %d disp %d\n",
			       f, pl.c.obj.pos.x, pl.c.obj.pos.y, pl.c.obj.pos.z, pl.c.speed.x, pl.c.speed.y, pl.c.speed.z, pl.c.maxSpeed.x,
			       pl.c.maxSpeed.y, pl.c.maxSpeed.z, pl.c.accel.x, pl.c.accel.y, pl.c.accel.z, pl.c.bodyEnabled, pl.c.collisionMask,
			       pl.c.displacementEnabled);
		if (verbose && playerLive)
			printf("  f%d camera (%.4f %.4f) dest (%.4f %.4f) path %.7f (game %.7f) pathSpeed %.4f drag %.7f target (%.4f %.4f) speed (%.4f %.4f)\n", f,
			       cam.x, cam.y, cam.destX, cam.destY, cam.pathRatio, r->head[H_PATH], cam.pathSpeed, cam.dragRatio, cam.targetX,
			       cam.targetY, cam.speedX, cam.speedY);
		// Compare.
		gInCutscene = false;
		bool bad = !checkDrawCounts(f) || gRandomError;
		if (fabsf(cam.x - r->head[H_CAMX]) > 0 || fabsf(cam.y - r->head[H_CAMY]) > 0) {
			printf("  frame %d: camera game (%.4f, %.4f) ours (%.4f, %.4f)\n", f, r->head[H_CAMX], r->head[H_CAMY], cam.x, cam.y);
			bad = true;
		}
		for (int k = 0; k < r->nchars; k++) {
			const float* c = r->chars + k * C_COUNT;
			int idx = (int)c[C_INDEX];
			SceneObject* o = NULL;
			const char* bar = strchr(trace.types[(int)c[C_ID]], '|');
			// SCNGAMESTATES=<index>: that object's state changes in the game's trace (ported or not).
			if (getenv("SCNGAMESTATES") && atoi(getenv("SCNGAMESTATES")) == idx) {
				static int lastGameState = -1, lastGameAnim = -1;
				if ((int)c[C_STATE] != lastGameState || (int)c[C_ANIM] != lastGameAnim)
					printf("  f%d game #%d %s state %d anim %d pos (%.1f %.1f %.1f) hp %d\n", f, idx, trace.types[(int)c[C_ID]],
					       (int)c[C_STATE], (int)c[C_ANIM], c[C_X], c[C_Y], c[C_Z], (int)c[C_HP]);
				lastGameState = (int)c[C_STATE];
				lastGameAnim = (int)c[C_ANIM];
			}
			if (idx >= 0 && idx < nobj && (objs[idx].kind == LVL_OBJ_ENEMY || objs[idx].kind == LVL_OBJ_BREAKABLE))
				o = sceneLevelObject(&scene, idx);
			else if (idx == playerIndex && playerLive)
				o = &pl.c.obj;
			else if (bar && !strncmp(bar + 1, "POOLED_", 7)) {
				for (int k = nobj; k < nall && !o; k++)
					if (objs[k].kind == LVL_OBJ_ENEMY && !strcmp(objs[k].name, bar + 1))
						o = &enemyObjs[objs[k].data].c.obj;
				if (!o && !strstr(bar, playerTag)) {
					printf("  frame %d: %s isn't in the port's pools\n", f, trace.types[(int)c[C_ID]]);
					printf("FAIL at frame %d of %d\n", f, frames);
					return 1;
				}
			}
			if (!o || (o->kind != OBJ_ENEMY && o->kind != OBJ_PLAYER && o->kind != OBJ_BREAKABLE))
				continue;
			const Character* pc = (const Character*)o;
			float ours[C_COUNT] = { 0 };
			ours[C_ACTIVE] = o->active;
			ours[C_X] = o->pos.x, ours[C_Y] = o->pos.y, ours[C_Z] = o->pos.z;
			ours[C_SX] = pc->speed.x, ours[C_SY] = pc->speed.y, ours[C_SZ] = pc->speed.z;
			ours[C_STATE] = pc->state;
			ours[C_SPAWN] = o->kind == OBJ_ENEMY && !enemyIsBoss((const Enemy*)o) ? ((const Enemy*)o)->spawnState : -1;
			ours[C_ANIM] = (float)pc->anim.anim;
			ours[C_FRAME] = (float)pc->anim.frame;
			ours[C_FLIP] = o->flipped;
			ours[C_HP] = (float)pc->hp;
			ours[C_ATTACK] = (float)pc->attackState;
			static const int checked[] = { C_ACTIVE, C_X, C_Y, C_Z, C_SX, C_SY, C_SZ, C_STATE, C_SPAWN, C_ANIM, C_FRAME, C_FLIP, C_HP, C_ATTACK };
			if (!c[C_ACTIVE] && !o->active)
				continue;
			// SCNWATCH=<index>: that object's state each frame, the game's and ours.
			if (getenv("SCNWATCH") && (atoi(getenv("SCNWATCH")) == idx || (!strcmp(getenv("SCNWATCH"), "all") && f >= maxFrames - 2)))
				printf("  f%d #%d game %s anim %d:%d flip %d pos (%.3f %.3f %.3f) spd (%.3f %.3f %.3f) hp %d | ours %s %s:%d flip %d pos (%.3f %.3f %.3f) spd (%.3f %.3f %.3f) hp %d\n",
				       f, idx, stateName(o, (int)c[C_STATE]), (int)c[C_ANIM], (int)c[C_FRAME], (int)c[C_FLIP], c[C_X], c[C_Y], c[C_Z],
				       c[C_SX], c[C_SY], c[C_SZ], (int)c[C_HP], stateName(o, pc->state), animatorName(&pc->anim), pc->anim.frame,
				       o->flipped, o->pos.x, o->pos.y, o->pos.z, pc->speed.x, pc->speed.y, pc->speed.z, pc->hp);
			if (getenv("SCNWATCH") && atoi(getenv("SCNWATCH")) == idx)
				printf("      hits: current %s (%d) pending %s (%d) canBeHurt %d freeze %.4f ignore %.4f paused %d | delay game %.5f ours %.5f paused game %d frozen game %d\n",
				       pc->currentHit.valid && pc->currentHit.damage.attack ? pc->currentHit.damage.attack->name : "-", pc->currentHit.result,
				       pc->pendingHit.valid && pc->pendingHit.damage.attack ? pc->pendingHit.damage.attack->name : "-", pc->pendingHit.result,
				       pc->canBeHurt, pc->freezeTimer, pc->freezeIgnoreTimer, pc->anim.paused, c[C_DELAY], pc->anim.delay,
				       (int)c[C_PAUSED], (int)c[C_FROZEN]);
			if (getenv("SCNWATCH") && atoi(getenv("SCNWATCH")) == idx)
				printf("      attack %s invulnerable %d onGround %d grabbable %d\n", pc->currentAttack ? pc->currentAttack->name : "-",
				       pc->isInvulnerable, charIsOnGround(pc), charCanCurrentlyBeGrabbed(pc));
			if (getenv("SCNWATCH") && atoi(getenv("SCNWATCH")) == idx && o->kind == OBJ_PLAYER)
				printf("      underlay %s:%d visible %d paused %d delay %.4f\n", animatorName(&((Player*)o)->underlay),
				       ((Player*)o)->underlay.frame, ((Player*)o)->underlayVisible, ((Player*)o)->underlay.paused,
				       ((Player*)o)->underlay.delay);
			for (unsigned j = 0; j < sizeof(checked) / sizeof(checked[0]); j++) {
				int col = checked[j];
				if (ours[col] != c[col]) {
					printf("  frame %d: %s #%d %s game %.6g ours %.6g (state game %s/%d ours %s/%d, anim game %d:%d ours %s:%d)\n", f,
					       trace.types[(int)c[C_ID]], idx, kCharColumns[col], c[col], ours[col], stateName(o, (int)c[C_STATE]),
					       (int)c[C_SPAWN], stateName(o, pc->state), (int)ours[C_SPAWN], (int)c[C_ANIM], (int)c[C_FRAME],
					       animatorName(&pc->anim), pc->anim.frame);
					bad = true;
					if (!verbose)
						break;
				}
			}
		}
		if (bad) {
			printf("FAIL at frame %d of %d\n", f, frames);
			return 1;
		}
	}
	if (scene.levelCompleted)
		printf("stats: hits %d streak %d kos %d score %d lives %d\n", scene.levelCompleteHits, scene.levelCompleteStreak,
		       scene.levelCompleteKOs, pl.score, pl.lifeCount);
	printf("ok: %d frames exact\n", frames);
	return 0;
}

static const AnimSet* loadSetForCutscene(const char* path) { return loadSet(gRomfs, path); }
