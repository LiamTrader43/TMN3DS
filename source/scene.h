// A stage's running scene: its objects in the game's order (the scene's object list, which is also the
// order they tick in), the camera, and the frame loop (Scene2d.Tick with its playfield layer and
// collision manager). Pure C with no 3DS dependencies; tools/scene_test checks it against traces of the
// original game.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "camera.h"
#include "snapshot.h"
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
	MSG_TRIGGER = 10,
	MSG_CUTSCENE_LOCK = 14,
	MSG_PLAYER_SPAWNED = 16, // (param: the Player)
	MSG_CUTSCENE_UNLOCK = 15,
	MSG_CAMBLOCK_ACTIVE_START = 20, // (StartTriggeredFade)
	MSG_CAMBLOCK_ACTIVE_END = 21,   // (StopTriggeredFade)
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
	OBJ_SPAWN_COORDINATOR, // AnimatedSpawnCoordinator (spawncoord.h)
	OBJ_HAZARD,       // Hazard and Boulder (hazard.h: a Character underneath)
	OBJ_AUTOSCROLL,   // AutoScrollController (autoscroll.h)
	OBJ_SEQUENCER,    // CameraBlockSequencer (autoscroll.h)
	OBJ_ARRANGEMENT,  // AutoScrollArrangement (autoscroll.h)
	OBJ_VEHICLE_SPAWNER, // VehicleSpawner (autoscroll.h)
	OBJ_STATIC_HAZARD, // StaticHazard and Thrower (statichazard.h)
	OBJ_ROOM_EXIT,    // RoomExit (roomexit.h)
	OBJ_LEATHERHEAD_TRAP, // LeatherheadTrap (exotic.h)
	OBJ_FROG_COASTER, // LeatherheadFrogCoaster (exotic.h: a Character underneath)
	OBJ_VACUUM_PORTAL, // VacuumPortal (exotic.h)
	OBJ_MOUSER_FACTORY, // MouserFactory (exotic.h)
	OBJ_FIRE_LINK_PARTICLE, // SuperShredderFireLinkParticle (exotic.h)
	OBJ_BAXTER_LASER, // BaxterLaser (statichazard.h: a Character underneath)
	OBJ_TEXTURE,      // TextureGameObject with a triggered fade (fx.h)
	OBJ_HOWTOPLAY_SEQUENCE, // HowToPlaySequence (howtoplay.h)
	OBJ_SURVIVAL_PORTAL, // SurvivalPortal and SurvivalSpawnPortal (survival.h)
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
	// Optional: its scene going out of play (another room's turn) and back (LoseFocus, RegainFocus, PostRegainFocus)
	void (*loseFocus)(SceneObject* o, Scene* s);
	void (*regainFocus)(SceneObject* o, Scene* s);
	void (*postRegainFocus)(SceneObject* o, Scene* s);
	// Optional: its Init's AddMessageLinks again (survival puts wave members back in the scene's list: Init relinks them)
	void (*addMessageLinks)(SceneObject* o, Scene* s);
} ObjectVT;

// GameObject2d: what every object in the scene has.
// (Everything the passes over the list read of most objects in its first 32 bytes, one cache line on the 3DS (the
// objects are allocated 32-byte aligned): its vtable, kind, flags, position and link. The rest only now and then.)
struct SceneObject {
	const ObjectVT* vt;
	ObjectKind      kind;
	bool            active, startActive, initialized;
	bool            flipped;        // HorizontalFlipped
	// Pooled objects (GameObjectPoolManager) join the scene when spawned and leave it once inactive.
	bool            pooled, disposed, keepFromPoolRemoval, markForRemove;
	bool            visibleOnScreen;
	// Its main animator's own IsAudibleOnScreen (AnimatedGameObject's, which its sounds go by): true from the animator's
	// constructor until the object's first visibility check (an inactive one has none), then the object's audibility (no
	// audibility zones here: its visibility). Other animators (weapons, overlays, layers) are never told: always audible.
	bool            animAudible;
	bool            scrollEncountered; // AutoScrollController._encounteredObjects: seen on screen while active
	Vec3            pos;
	// GameObject2d.Link: held by another object, it moves along with it (each move since the last link pass)
	SceneObject*    link;
	int             index;          // place in the scene's list
	const char*     name;
	Vec3            initialPos;
	Vec3            linkPrevious;
	bool            animAudibleSet; // (animAudible given its first value)
	// Added while playing and not saved with the stage (GameObjectData.Saveable false): gone at the next reset
	bool            transient;
};

// (The 3DS's cache line: a type laid out for it starts on one (a Character, and with it every kind built on one), and
// arrays of them come from sceneObjectsAlloc. Nothing else depends on it.)
#ifdef __3DS__
#define CACHE_ALIGNED __attribute__((aligned(32)))
#else
#define CACHE_ALIGNED
#endif
// calloc for an array of scene objects, the first on a cache line on the 3DS (freed with SNAP_FREE): registered with the
// snapshot as count of the type named
void* sceneObjectsAlloc(size_t count, size_t size, const char* type);
#define SCENE_OBJECTS_ALLOC(n, T) ((T*)sceneObjectsAlloc((n), sizeof(T), #T))

// Objects with a body and boxes (a Character underneath).
static inline bool sceneHasBody(const SceneObject* o)
{
	return o->kind == OBJ_PLAYER || o->kind == OBJ_ENEMY || o->kind == OBJ_PROJECTILE || o->kind == OBJ_BREAKABLE ||
	       o->kind == OBJ_HAZARD || o->kind == OBJ_FROG_COASTER || o->kind == OBJ_BAXTER_LASER;
}

#define SCENE_MAX_OBJECTS 1536 // (a survival dimension: ~1100 level objects, its pools' spawned ones)
// The port's player cap, the same on both systems (the game allows 6; the Old 3DS has memory for 2 at most).
// How To Play never has more than 2 in the scene: a sequence's player + second player, despawned before the next.
#define SCENE_MAX_PLAYERS 2
// EngineSettings.MaxPlayers, the game's data's (MultiplayerInt's 6 too): what some per-player tables are sized by
#define ENGINE_MAX_PLAYERS 6

// Scene.objectInfo: an object's kind in its low bits (above them: scene.c's passes)
#define SCENE_INFO_KIND 0x3F
_Static_assert(OBJ_SURVIVAL_PORTAL <= SCENE_INFO_KIND, "an object's kind fits in Scene.objectInfo");

struct Character;
struct Player;

// GameObjectPoolManager's pool for one template: objects ready to spawn, in pool order.
#define SCENE_MAX_POOLS          512 // (a survival dimension: up to 446)
#define SCENE_MAX_POOLED_OBJECTS 3072 // (all the pools' objects, one after another in Scene.poolObjects)
typedef struct {
	const char*   key;
	SceneObject** objects;      // its slice of Scene.poolObjects
	int           count;
	int          sceneObject;  // SceneInstance pools: the level object they copy (-1 for others)
	bool         ownsObjects;  // grown: `objects` is its own allocation (sceneFree frees it)
} ScenePool;

// SpeechBubbleFX (FX\SpeechBubbleFX, pooled: EngineSettings.MaxPlayers of them): a line over a spot that opens,
// shakes, holds and closes. Only its state here; drawn by the game (its text by its LocID).
#define SCENE_MAX_BUBBLES 6
enum { BUBBLE_HIDDEN, BUBBLE_OPENING, BUBBLE_OPENED, BUBBLE_CLOSING };
typedef struct {
	bool  active;
	int   state;
	float x, y;                       // Position2D
	float localTimer, shakeTimer, progress; // _localTimer, _shakeTimer, _bubbleProgress
	bool  shakeOnMessage;
	char  locId[64];                  // _message
} SpeechBubble;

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

// ColorOverlayGameObject (the playfield's two: behind the actors and over everything): its ambient color (the
// scene's BackgroundAmbientColor / ForegroundAmbientColor) with a flash blended over it; drawing only.
typedef struct ColorOverlay {
	float   flashTimer, flashBlendTimer;
	uint8_t flashBlendStart[4], flashBlendEnd[4];
	float   flashBlendDuration, flashOpacity, flashDuration;
	uint8_t output[4]; // _outputRawColor (drawn alpha-blended: its premultiplied color)
} ColorOverlay;

#define SCENE_MAX_SPAWN_DISABLERS 8
#define SCENE_MAX_SPAWN_POINTS    8

struct Scene {
	SceneObject*        objects[SCENE_MAX_OBJECTS]; // the scene's list, in tick order
	int                 objectCount;
	// Each object's kind and passes (scene.c's INFO_*, from its functions; neither changes while it's in the list):
	// set when it joins, moved along with it. The loops over the list each frame read these first, so an object a loop
	// has nothing to do with isn't read at all (on the Old 3DS each object read is a cache miss).
	uint16_t            objectInfo[SCENE_MAX_OBJECTS];
	// During sceneTick's collision pass: the objects that are bumpers or breakables, in the scene's order (the static
	// bodies every body collides with; sceneTick's scratch list). NULL otherwise, and once an object comes or goes.
	SceneObject**       staticBodies;
	int                 staticBodyCount;
	uint32_t            staticEpoch; // goes up whenever the static bodies change (StillCollision: what was is stale)
	// The level's own objects by their index in the level file (the scene's list as loaded, before anything
	// spawns or leaves it).
	SceneObject*        level[SCENE_MAX_OBJECTS];
	int                 levelCount;
	bool                started;
	ScenePool           pools[SCENE_MAX_POOLS];
	int                 poolCount;
	uint32_t            tickSerial;    // Scene2d.Tick's count (GetGameObjectsOfType's cache lasts one)
	SceneObject*        poolObjects[SCENE_MAX_POOLED_OBJECTS];
	int                 poolObjectCount;
	struct Player*      players[SCENE_MAX_PLAYERS]; // (Scene2d._players' values, in its enumeration order)
	int                 playerCount;
	// Scene2d._players is a Dictionary: its entries (NULL: free), the next free one ( _freeList + 1; 0: none) and the
	// chain of free ones; an add takes the last entry freed, else a new one at the end; it enumerates in entry order.
	// (a survival arena's cleanup removes the players and their next spawns add them back the other way round)
	struct Player*      playerEntries[SCENE_MAX_PLAYERS];
	int8_t              playerFreeNext[SCENE_MAX_PLAYERS];
	int8_t              playerFreeHead, playerEntryCount;
	int8_t              lastPlayerSlot;      // (the last add's entry and whether it came off the free list: undone by
	bool                lastPlayerFromFree;  // sceneUnaddPlayer)
	// PlayerManager's players: their characters' internal names, in the scene yet or not (set by the game; none: the
	// scene's players stand in)
	const char*         sessionCharacters[SCENE_MAX_PLAYERS];
	int                 sessionCharacterCount;
	// PlayerManager.Players.Count: the players in the game, in the scene yet or not (0: one, as before co-op). The
	// spawner brings them in; what scales with the number of players reads it (sceneSessionPlayers).
	int                 sessionPlayerCount;
	// ...and their PlayerIDs, in PlayerManager's order (sessionIdsSet false: 0 to sessionPlayerCount - 1). A player
	// that's left the game isn't in it any more (PlayerManager.RemovePlayer), the others keeping theirs.
	int8_t              sessionIds[SCENE_MAX_PLAYERS];
	bool                sessionIdsSet;
	// ...those of them whose hero isn't picked yet (a bit by PlayerID: GamePlayerInfo.GetActorTemplate empty, a player
	// joining as it goes picking it): the spawner leaves them be
	uint32_t            sessionPicking;
	// The PlayerID of this console's own player (its save's stats count its moves only; 0 until co-op sets it)
	int                 localPlayerId;
	// (GetGameObjectsOfType<Player>'s cache for this tick: the players in the list as the tick began, kept even if
	// one leaves it later in the frame)
	struct Player*      tickPlayers[SCENE_MAX_PLAYERS];
	int                 tickPlayerCount;
	StageCamera*        camera;
	const CollisionMap* map;
	const AttackList*   attacks;
	struct SceneObject* currentCameraBlock;          // BeatEmUpCamera.CameraBlock
	bool                cameraInCutscene;
	float               freezeFrameDuration;
	// GroupAttackDelayManager (GameInfo's), its one group (FootWhip): per player, the time until another whip may
	// start on them
	struct Player*      whipDelayPlayers[SCENE_MAX_PLAYERS];
	float               whipDelayTimers[SCENE_MAX_PLAYERS];
	int                 whipDelayCount;
	bool                frozeThisFrame;      // this frame was a freeze frame (the camera and decorations hold too)
	bool                skipPostTick;        // (the frame MainHUD's tick pauses: Playfield.PostTick waits for the resume)
	uint8_t             backgroundAmbient[4], foregroundAmbient[4]; // Scene2d's ambient colors (specials, cutscene fades)
	ColorOverlay        backgroundOverlay, foregroundOverlay;        // (drawing only)
	// Scene2d.SpawnPlayer, for cutscenes that bring the players in (the game sets it up): true if it did.
	bool              (*spawnPlayer)(Scene* s, int playerId, Vec3 pos, bool forced, void* ctx);
	void*               spawnPlayerCtx;
	// (set while Scene2d.SpawnPlayers spawns players after its first try: SpawnIn's spawnAtStart false, they drop in)
	bool                spawningNotAtStart;
	// The scene's own HUD ticking with it (Scene2d.Tick's HUD.Tick: after the objects and the collisions): the How To
	// Play's, survival's MainHUD parts. NULL: none (a stage's MainHUD ticks outside). In a freeze frame, only a HUD with
	// IgnoreFreezeFrame (the How To Play's: hudTickInFreezeFrame) ticks, after the objects' freeze-frame tick.
	void              (*hudTick)(Scene* s, float dt, void* ctx);
	void*               hudTickCtx;
	bool                hudTickInFreezeFrame;
	// Scene2d.CurrentCamera is a plain GameCamera2d (the How To Play's), not a stage's BeatEmUpCamera: players' camera
	// collisions are left as they are
	bool                plainCamera;
	// The host's part of GameObjectPoolManager.AddPoolInternal: `count` new objects like the pool's (set up, disposed,
	// inactive) into `out`; how many it made. NULL: pools don't grow.
	int               (*growPool)(Scene* s, int pool, SceneObject** out, int count, void* ctx);
	void*               growPoolCtx;
	// Stage.ProcessMessage 114: a RoomExit sending everyone on (the stage's part), and Stage.IsSwitchingScene
	void              (*roomExit)(Scene* s, const LvlRoomExit* exit, void* ctx);
	void*               roomExitCtx;
	bool                switchingScene;
	// Scene2d.AllowSpawningOverPits (a hover board stage's): pits count as floor where things are placed
	bool                allowSpawningOverPits;
	// Scene2d's player spawner: off while objects ask it (a level start cutscene), and a moment after the last
	// lets go; the player spawn points (PlayerSpawnPoint: their player index and position)
	struct SceneObject* spawnDisablers[SCENE_MAX_SPAWN_DISABLERS];
	int                 spawnDisablerCount;
	float               delayEnableSpawn;
	bool                attemptedToSpawnPlayersOnce;
	bool                spawnerOff;                  // Scene2d._spawnerEnabled false (survival turns it off and on)
	bool                justSpawning;                // (GameObject2d.JustSpawned: only the visibility, no OnMovedOutsideScene)
	bool                spawnerOffOnStart;           // (SpawnerEnabledOnStart false: what Scene2d.Reset sets it back to)
	int                 spawnPointCount;
	int                 spawnPointIndex[SCENE_MAX_SPAWN_POINTS];
	Vec3                spawnPoints[SCENE_MAX_SPAWN_POINTS];
	int                 difficulty;                  // Difficulty: 0 easy, 1 normal, 2 hard
	bool                story;                       // GameInfo.GameMode: Story (else Arcade)
	struct Challenges*  challenges;                  // story mode: the stage's challenges (challenge.h), or NULL
	// A boss's outro is over: the HUD's level completion screen is due, then this post-credit cutscene.
	bool                levelCompletionRequested;
	const char*         postCreditCutscene;
	// GameInfo.TimeInStage (the game adds each unpaused frame), and GameInfo.CreateLevelCompleteInfo's tally when
	// the level complete message went out (the player fills it).
	float               timeInStage;
	bool                hudCutsceneActive; // MainHUD._cutsceneActive: message 14 (a cutscene's lock) seen, 15 not since
	char                music[48], musicIntro[48]; // Scene2d.Music, MusicIntro: the stage's music
	int                 stageNumber;               // StageData.Index (the HUD's: 0 when unknown)
	bool                levelCompleted;
	bool                disablePitRendering;         // GameObjectLayer.DisablePitRendering (hover board stages)
	bool                disableCameraShake;          // Scene2d.DisableCameraShake (the Shaking Effects option off)
	SpeechBubble        bubbles[SCENE_MAX_BUBBLES];  // the SpeechBubbleFX pool's
	// GameInfo.CreateLevelCompleteInfo's (Game.LevelCompletedExtraInfo), made as the level complete message goes out
	// (levelCompleteInfo; survival's message has none): the stage's time, the award (Game.AwardType, AWARD_COUNT: none)
	// and its winner's PlayerID (-1: none), every player's hits, the longest hit streak and who had it (a bit per
	// PlayerID), each PlayerID's KOs (-1: not in the scene)
	bool                levelCompleteInfo;
	float               levelCompleteTime;
	int                 levelCompleteAward, levelCompleteAwardWinner;
	int                 levelCompleteHits, levelCompleteStreak;
	uint8_t             levelCompleteStreakWinners;
	int                 levelCompleteKOs[SCENE_MAX_PLAYERS];
	// Message links, in registration order (MessageSystem.Link); broadcasts go to them last first.
	SceneObject**       links[256];
	int                 linkCount[256], linkCap[256];
	// (objects out of every list whose lists aren't cut yet: sceneUnlinkLater's, cut before the lists are next used)
	SceneObject**       unlinkPending;
	int                 unlinkPendingCount, unlinkPendingCap;
	// CollisionManager's attack caches (ListOfUnique), and the objects invalidated since the last update.
	SceneObject*        attackerCache[SCENE_MAX_OBJECTS];
	int                 attackerCount;
	SceneObject*        defenderCache[SCENE_MAX_OBJECTS], *enemyCache[SCENE_MAX_OBJECTS], *friendlyCache[SCENE_MAX_OBJECTS];
	int                 defenderCount, enemyCount, friendlyCount;
	SceneObject*        invalidated[SCENE_MAX_OBJECTS];
	int                 invalidatedCount;
	RandomOverrideFn    randomOverride;
	// (Replays: the draws a recording can't see, MersenneTwister.Next()'s: the generator's outputs between its
	// recorded ones)
	uint32_t          (*randomUnrecorded)(void* ctx, const char* site);
	void*               randomCtx;
	// GameCamera2d's shake: it only moves the picture, by shakeOffset.
	float               shakeX, shakeY, shakeTimer, shakePerTickX, shakePerTickY;
	float               shakeOffsetX, shakeOffsetY;
	// GameCamera2d.Fader (a ColorFadeFX): FADER_* state, its timer and color.
	uint8_t             faderState;
	float               faderDuration, faderTimer;
	uint8_t             faderColor[4];
};

// The kind of the object at i in the list (without reading the object)
static inline ObjectKind sceneKindAt(const Scene* s, int i) { return (ObjectKind)(s->objectInfo[i] & SCENE_INFO_KIND); }

void sceneInit(Scene* s, StageCamera* camera, const CollisionMap* map, const AttackList* attacks);
void sceneFree(Scene* s);
// The snapshot (snapshot.h): the shared game logic's statics registered (once, at start), and its speed-only caches emptied
// after the state was copied in (what they keep is keyed by objects' addresses)
void sceneSnapStatics(void);
void sceneSnapRestored(void);
void sceneSnapCachesClear(void); // (the caches alone: a copy given up halfway, snapApplyAbort)
void sceneAdd(Scene* s, SceneObject* o);
// Scene2d.AddGameObject of an object not saved with the stage (a SelfTriggerHazard's trigger): at the list's end.
void sceneAddTransient(Scene* s, SceneObject* o);
// Scene2d.RemoveGameObject (uninit: inactive); nothing if it isn't in the list.
void sceneRemoveObject(Scene* s, SceneObject* o);
// Every entry o has in the list taken out (its index field aside: found by looking)
void sceneRemoveEntries(Scene* s, SceneObject* o);
// !SettingsSaveGame.StaticShakingEnabled: each scene's disableCameraShake at its reset (false unless the options say)
extern bool gDisableCameraShake;
// Scene2d.Reset for the objects (each object's Reset, then PostReset).
void sceneReset(Scene* s);
// GroupAttackDelayManager.CanStart / Start for the FootWhip group
bool sceneWhipAttackCanStart(const Scene* s, const struct Player* p);
void sceneWhipAttackStart(Scene* s, struct Player* p);
// One frame (Scene2d.Tick).
void sceneTick(Scene* s, float dt);
// Playfield.PostTick alone: a pause's resume, its frame's PostTick held back as it paused (Scene.skipPostTick)
void scenePostTick(Scene* s, float dt);
// GameObjectPoolManager.SpawnObject: the pool's first free object joins the scene (at the end of its list)
// at a position, reset; NULL if every one is in use.
SceneObject* sceneSpawnPooled(Scene* s, int pool, Vec3 pos);
// A level object by its index in the level file (NULL if none).
SceneObject* sceneLevelObject(const Scene* s, int index);

// The game's random generator (ParisMath), tagged with the calling game method.
uint32_t sceneRandomU32(Scene* s, const char* site);
double sceneRandomDouble(Scene* s, const char* site);                    // ParisMath.GetRandom()
int sceneRandomNext(Scene* s, const char* site);                         // ParisMath.GetRandomInt(): Next()
int sceneRandomInt(Scene* s, const char* site, int start, int end);      // GetRandom(int, int), inclusive
float sceneRandomFloat(Scene* s, const char* site, float start, float end); // GetRandom(float, float) / Range.GetRandomFloat

// MessageSystem
void sceneLink(Scene* s, int message, SceneObject* o);
void sceneSendTo(Scene* s, SceneObject* sender, SceneObject* recipient, int message, const void* param);
void sceneBroadcast(Scene* s, SceneObject* sender, int message, const void* param);
// MessageSystem.UnlinkAll (ParisObject.Uninit), and the object's AddMessageLinks again (its Init: at the lists' ends)
void sceneUnlinkAll(Scene* s, SceneObject* o);
void sceneRelink(Scene* s, SceneObject* o);
// MessageSystem.UnlinkAll for many objects in a row (survival's arena cleanup), each list cut once for all of them:
// every one is out of every list, as sceneUnlinkAll leaves it, before the lists are next used (a broadcast, a link,
// an unlink) or at sceneUnlinkFlush
void sceneUnlinkLater(Scene* s, SceneObject* o);
void sceneUnlinkFlush(Scene* s);

// CollisionManager.InvalidateGameObject: the object's attack/defense eligibility is rechecked before the
// next attack collisions.
void sceneInvalidate(Scene* s, SceneObject* o);

// The static bodies (bumpers and breakables) as the collision pass has them: what a body's collision with them reads,
// kept up to date through the pass (each one's after its own collision), in the pass's list order. A body's
// collisions read these, not the objects themselves: a few cache lines, not one or more an object, on an Old 3DS
// (StillCollision also compares them, to know what still bodies found is stale).
typedef struct {
	const SceneObject* o;
	int                kind;
	Vec3               pos;
	BodyBox            box;
	uint16_t           type;
	bool               active, enabled, repulseX, repulseY;
} StaticBodyState;
// NULL outside the collision pass, or when there are more than are kept
const StaticBodyState* sceneStaticBodyStates(const Scene* s, int* count);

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

// CollisionManager.IsRectCollidingWithPlayfield (the collision tiles of the mask's kinds; the scene's playfield
// bodies aren't ported).
bool sceneRectCollidesWithPlayfield(const Scene* s, Rect r, uint16_t mask);
// CollisionManager.IsRectCollidingWithPlayfield with ignoreFallThru (fall-through tiles ignored)
bool sceneRectCollidesWithPlayfieldEx(const Scene* s, Rect r, uint16_t mask, bool ignoreFallThru);
// The same with testWithObjects off: the tiles only
bool sceneRectCollidesWithTiles(const Scene* s, Rect r, uint16_t mask, bool ignoreFallThru);

// Scene2d.LoseFocus / RegainFocus (then PostRegainFocus): its objects', last first (another room's turn, and back)
void sceneLoseFocus(Scene* s);
void sceneRegainFocus(Scene* s);
// Scene2d.RemovePlayer: a player out of this scene's list
void sceneRemovePlayer(Scene* s, struct Player* p);
// (the host's setup: the player just added by sceneAdd taken back out, as if it never was)
void sceneUnaddPlayer(Scene* s, struct Player* p);
// Scene2d.GetPlayer of the player info with that PlayerID: the scene's player (NULL: not in the scene)
struct Player* scenePlayerById(const Scene* s, int id);
// PlayerManager.Players.Count (sessionPlayerCount, one when the host hasn't set it)
static inline int sceneSessionPlayers(const Scene* s) { return s->sessionPlayerCount > 0 ? s->sessionPlayerCount : 1; }
// PlayerManager.Players[i].PlayerID (i below sceneSessionPlayers)
static inline int sceneSessionId(const Scene* s, int i) { return s->sessionIdsSet ? s->sessionIds[i] : i; }
// Whether a PlayerID's in PlayerManager.Players
static inline bool sceneSessionHas(const Scene* s, int id)
{
	for (int i = 0; i < sceneSessionPlayers(s); i++)
		if (sceneSessionId(s, i) == id)
			return true;
	return false;
}
// PlayerManager's players set: their PlayerIDs in its order
void sceneSetSession(Scene* s, int count, const int8_t* ids);
// MultiplayerInt/Float.Get: a level value's for PlayerManager's player count (1 to 6; more: 0)
static inline int sceneMultiplayerInt(const Scene* s, const int32_t v[6])
{
	int n = sceneSessionPlayers(s);
	return n <= 6 ? v[n - 1] : 0;
}
static inline float sceneMultiplayerFloat(const Scene* s, const float v[6])
{
	int n = sceneSessionPlayers(s);
	return n <= 6 ? v[n - 1] : 0;
}
// Scene2d.SpawnPlayers (at their spawn point, or where the camera is)
void sceneSpawnPlayers(Scene* s, bool atSpawnPoint);

// The camera's screen zone (GameCamera2d.GetScreenZone).
Rect sceneScreenZone(const Scene* s);
// Scene2d.ApplyGeneralCameraShake (GameCamera2d.ApplyCameraShake): only moves the picture.
void sceneCameraShake(Scene* s, float x, float y, float duration);
// GameObjectPoolManager.SpawnObject(SpeechBubbleFX, pos).Start(message, shake): the pool's first one not in use (none:
// nothing)
void sceneSpawnSpeechBubble(Scene* s, float x, float y, const char* locId, bool shake);
// GameCamera2d.UpdateCameraShake, from the camera's PostTick (after the scene's frame): a new random offset
// within the shrinking shake.
void sceneUpdateCameraShake(Scene* s, float dt);
// FadeState
enum { FADER_FADED_IN, FADER_FADING_OUT, FADER_FADED_OUT, FADER_FADING_IN };
// FadeFX.StartFade / StopFade (fade to the color / back from it), Tick (the camera's PostTick) and
// CurrentFadeIntensity.
void sceneFaderStart(Scene* s, float duration, const uint8_t color[4]);
void sceneFaderStop(Scene* s, float duration, const uint8_t color[4]);
void sceneFaderTick(Scene* s, float dt);
float sceneFaderIntensity(const Scene* s);
// ContextManager's fade (_fadeFX): the whole screen's, the game's rather than a room's, ticked at the start of the
// game's frame (before the stage's); while it's faded out, nothing of the game is drawn (ChromeDome's first-person
// attack fades through it)
typedef struct ContextFade {
	uint8_t state;
	float   timer, duration;
	uint8_t color[4];
	bool    changed;       // FadeFX.FadeStateChanged: its state set since the last tick began
	bool    requestFadeOut; // ContextManager._requestFadeOut: faded out on request (not for a context switch)
} ContextFade;
extern ContextFade gContextFade;
void  contextFadeReset(void);                                 // (FadeFX.Reset)
void  contextFadeOut(float duration, const uint8_t color[4]); // RequestFadeOut (StartFade)
void  contextFadeIn(float duration);                          // RequestFadeIn (StopFade)
void  contextFadeTick(float dt);
float contextFadeIntensity(void);
// ColorOverlayGameObject.StartFlash
void colorOverlayStartFlash(ColorOverlay* o, const uint8_t blendStart[4], const uint8_t blendEnd[4], float blendDuration,
                            float opacity, float totalDuration);
// The two overlays' Tick (and TickFreezeFrame: every frame): their colors to draw
void sceneTickColorOverlays(Scene* s, float dt);
// Scene2d.RequestSpawnerDisabled / StopRequestSpawnerDisabled
void sceneRequestSpawnerDisabled(Scene* s, struct SceneObject* o);
void sceneStopRequestSpawnerDisabled(Scene* s, struct SceneObject* o);
// The end of Scene2d.Tick (not on freeze frames): SpawnPlayers (the player in once the spawner's on), then
// CleanUpCutsceneLockRequests
void sceneTickSpawner(Scene* s, float dt);
// A player spawn point (from the level's objects)
void sceneAddSpawnPoint(Scene* s, int playerIndex, Vec3 pos);
