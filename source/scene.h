// A stage's running scene: its objects in the game's order (the scene's object list, which is also the
// order they tick in), the camera, and the frame loop (Scene2d.Tick with its playfield layer and
// collision manager). Pure C with no 3DS dependencies; tools/scene_test checks it against traces of the
// original game.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "camera.h"
#include "combat.h"
#include "physics.h"
#include "random.h"

typedef struct Scene Scene;
typedef struct SceneObject SceneObject;

// CollisionFlag
enum {
	COL_PLAYFIELD = 0x1, COL_PLAYER = 0x2, COL_ENEMY = 0x4, COL_PROJECTILE = 0x8, COL_TRIGGER = 0x10, COL_PICKUP = 0x20,
	COL_BREAKABLE = 0x80, COL_CAMERA = 0x400,
};

// Message types (the game's message ids) the port uses.
enum {
	MSG_CUTSCENE_LOCK = 14,
	MSG_CUTSCENE_UNLOCK = 15,
	MSG_CAMBLOCK_ACTIVE_START = 20,
	MSG_CAMBLOCK_ACTIVE_END = 21,
	MSG_COMBAT_SLOT_RELEASED = 24,
	MSG_ATTACK_RESULT = 27,
	MSG_LEVEL_COMPLETE = 74,
	MSG_BOSS_STARTED = 122,
	MSG_BOSS_DEFEATED = 123,
	MSG_WAVE_RESET = 32,
	MSG_WAVE_START = 33,
	MSG_SPAWN_UNPAUSE = 83,
};

typedef enum {
	OBJ_OTHER,
	OBJ_PLAYER,
	OBJ_ENEMY,
	OBJ_CAMBLOCK,
	OBJ_CAMERA,
	OBJ_BUMPER,
	OBJ_SPAWNER,
	OBJ_PROJECTILE,   // Projectile and Throwable (a Character underneath, for its body and boxes)
	OBJ_BREAKABLE,    // Breakable (a Character)
	OBJ_TRIGGER3D,
	OBJ_FX,           // FX (fx.h)
	OBJ_PARTICLEFX,   // ParticleFX (particles.h)
	OBJ_BASICANIM,    // BasicAnimatedGameObject (fx.h)
	OBJ_CUTSCENE,     // CutscenePlayer (cutscene.h; a WaveProxy underneath)
	OBJ_PICKUP,       // Pickup (pickup.h)
} ObjectKind;

typedef struct {
	void (*reset)(SceneObject* o, Scene* s);
	void (*postReset)(SceneObject* o, Scene* s);
	void (*preTick)(SceneObject* o, Scene* s);
	void (*tick)(SceneObject* o, Scene* s, float dt);
	void (*tickFreezeFrame)(SceneObject* o, Scene* s, float dt);
	void (*postTick)(SceneObject* o, Scene* s, float dt);
	void (*updateVisibility)(SceneObject* o, Scene* s);
	void (*message)(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param);
} ObjectVT;

// GameObject2d: what every object in the scene has.
struct SceneObject {
	const ObjectVT* vt;
	ObjectKind      kind;
	int             index;          // place in the scene's list
	const char*     name;
	bool            active, startActive, initialized;
	bool            flipped;        // HorizontalFlipped
	Vec3            pos;
	Vec3            initialPos;
	bool            visibleOnScreen;
	// Pooled objects (GameObjectPoolManager) join the scene when spawned and leave it once inactive.
	bool            pooled, disposed, keepFromPoolRemoval, markForRemove;
};

// Objects with a body and boxes (a Character underneath).
static inline bool sceneHasBody(const SceneObject* o)
{
	return o->kind == OBJ_PLAYER || o->kind == OBJ_ENEMY || o->kind == OBJ_PROJECTILE || o->kind == OBJ_BREAKABLE;
}

#define SCENE_MAX_OBJECTS 512
#define SCENE_MAX_PLAYERS 4

struct Character;
struct Player;

// GameObjectPoolManager's pool for one template: objects ready to spawn, in pool order.
#define SCENE_MAX_POOLS     256
#define SCENE_MAX_POOL_SIZE 64
typedef struct {
	const char*  key;
	SceneObject* objects[SCENE_MAX_POOL_SIZE];
	int          count;
	int          sceneObject;  // SceneInstance pools: the level object they copy (-1 for others)
} ScenePool;

// GameInfo's randomized FX sequence for one list (fx.h).
#define SCENE_MAX_RANDOMIZED_FX 8
typedef struct {
	const void* list;
	int         order[8];
	int         orderCount;
} RandomizedFX;

// Random draws are tagged with the game method that makes them (see tools/scene_test). In the game they
// all come from one generator; tests can hand each call site its own recorded values instead.
typedef uint32_t (*RandomOverrideFn)(void* ctx, const char* site);

struct Scene {
	SceneObject*        objects[SCENE_MAX_OBJECTS]; // the scene's list, in tick order
	int                 objectCount;
	// The level's own objects by their index in the level file (the scene's list as loaded, before anything
	// spawns or leaves it).
	SceneObject*        level[SCENE_MAX_OBJECTS];
	int                 levelCount;
	bool                started;
	ScenePool           pools[SCENE_MAX_POOLS];
	int                 poolCount;
	struct Player*      players[SCENE_MAX_PLAYERS];
	int                 playerCount;
	StageCamera*        camera;
	const CollisionMap* map;
	const AttackList*   attacks;
	struct SceneObject* currentCameraBlock;          // BeatEmUpCamera.CameraBlock
	bool                cameraInCutscene;
	float               freezeFrameDuration;
	bool                frozeThisFrame;      // this frame was a freeze frame (the camera and decorations hold too)
	float               backgroundDim;       // BackgroundAmbientColor's black opacity (drawing only)
	uint8_t             backgroundAmbient[4], foregroundAmbient[4]; // Scene2d's ambient colors (cutscene fades)
	// Scene2d.SpawnPlayer, for cutscenes that bring the players in (the game sets it up): true if it did.
	bool              (*spawnPlayer)(Scene* s, int playerId, Vec3 pos, void* ctx);
	void*               spawnPlayerCtx;
	int                 difficulty;                  // Difficulty: 0 easy, 1 normal, 2 hard
	// A boss's outro is over: the HUD's level completion screen is due, then this post-credit cutscene.
	bool                levelCompletionRequested;
	const char*         postCreditCutscene;
	// GameInfo.TimeInStage (the game adds each unpaused frame), and GameInfo.CreateLevelCompleteInfo's tally when
	// the level complete message went out (the player fills it).
	float               timeInStage;
	char                music[48], musicIntro[48]; // Scene2d.Music, MusicIntro: the stage's music
	int                 stageNumber;               // StageData.Index (the HUD's: 0 when unknown)
	bool                levelCompleted;
	float               levelCompleteTime;
	int                 levelCompleteHits, levelCompleteStreak, levelCompleteKOs;
	// Message links, in registration order (MessageSystem.Link); broadcasts go to them last first.
	SceneObject**       links[256];
	int                 linkCount[256], linkCap[256];
	// CollisionManager's attack caches (ListOfUnique), and the objects invalidated since the last update.
	SceneObject*        attackerCache[SCENE_MAX_OBJECTS];
	int                 attackerCount;
	SceneObject*        defenderCache[SCENE_MAX_OBJECTS], *enemyCache[SCENE_MAX_OBJECTS], *friendlyCache[SCENE_MAX_OBJECTS];
	int                 defenderCount, enemyCount, friendlyCount;
	SceneObject*        invalidated[SCENE_MAX_OBJECTS];
	int                 invalidatedCount;
	RandomOverrideFn    randomOverride;
	void*               randomCtx;
	RandomizedFX        randomizedFX[SCENE_MAX_RANDOMIZED_FX];
	int                 randomizedFXCount;
	// GameCamera2d's shake: it only moves the picture, by shakeOffset.
	float               shakeX, shakeY, shakeTimer, shakePerTickX, shakePerTickY;
	float               shakeOffsetX, shakeOffsetY;
};

void sceneInit(Scene* s, StageCamera* camera, const CollisionMap* map, const AttackList* attacks);
void sceneFree(Scene* s);
void sceneAdd(Scene* s, SceneObject* o);
// Scene2d.Reset for the objects (each object's Reset, then PostReset).
void sceneReset(Scene* s);
// One frame (Scene2d.Tick).
void sceneTick(Scene* s, float dt);
// GameObjectPoolManager.SpawnObject: the pool's first free object joins the scene (at the end of its list)
// at a position, reset; NULL if every one is in use.
SceneObject* sceneSpawnPooled(Scene* s, int pool, Vec3 pos);
// A level object by its index in the level file (NULL if none).
SceneObject* sceneLevelObject(const Scene* s, int index);

// The game's random generator (ParisMath), tagged with the calling game method.
uint32_t sceneRandomU32(Scene* s, const char* site);
double sceneRandomDouble(Scene* s, const char* site);                    // ParisMath.GetRandom()
int sceneRandomInt(Scene* s, const char* site, int start, int end);      // GetRandom(int, int), inclusive
float sceneRandomFloat(Scene* s, const char* site, float start, float end); // GetRandom(float, float) / Range.GetRandomFloat

// MessageSystem
void sceneLink(Scene* s, int message, SceneObject* o);
void sceneSendTo(Scene* s, SceneObject* sender, SceneObject* recipient, int message, const void* param);
void sceneBroadcast(Scene* s, SceneObject* sender, int message, const void* param);

// CollisionManager.InvalidateGameObject: the object's attack/defense eligibility is rechecked before the
// next attack collisions.
void sceneInvalidate(Scene* s, SceneObject* o);

// Whether a comes before b in the scene's list (GameObject2d.IsTickedBefore).
static inline bool sceneTickedBefore(const SceneObject* a, const SceneObject* b) { return a->index < b->index; }

// AudioManager.PlaySound: sound groups draw from the game's random generator.
void scenePlaySound(Scene* s, const char* sound);
// Scene2d.PlayMusic: the stage's music, unless it's already on.
void scenePlayMusic(Scene* s);
// GameObject2d.UpdateScreenVisibility for an object drawn by one animator (an effect, a decoration): its current
// frame's rectangle at the object's position against the camera (what its animation's sounds need).
struct Animator;
void sceneUpdateAnimVisibility(Scene* s, SceneObject* o, const struct Animator* a);
// The characters an attacker's homing considers: enemies for players, players for enemies.
int sceneHomingCandidates(Scene* s, const struct Character* attacker, struct Character** out, int max);

// The game's Bumper: an invisible wall body (of the PLAYFIELD collision type) that stops characters.
typedef struct {
	SceneObject obj;
	BodyBox     box;
	bool        bodyEnabled;
	bool        permitAirEnemies, disableRepulseOnX, disableRepulseOnY, permitProjectiles;
} Bumper;

void bumperInit(Bumper* b, Scene* s, const char* name, Vec3 pos, bool startActive, BodyBox box, int flags);

// The camera's screen zone (GameCamera2d.GetScreenZone).
Rect sceneScreenZone(const Scene* s);
// Scene2d.ApplyGeneralCameraShake (GameCamera2d.ApplyCameraShake): only moves the picture.
void sceneCameraShake(Scene* s, float x, float y, float duration);
// GameCamera2d.UpdateCameraShake, from the camera's PostTick (after the scene's frame): a new random offset
// within the shrinking shake.
void sceneUpdateCameraShake(Scene* s, float dt);
