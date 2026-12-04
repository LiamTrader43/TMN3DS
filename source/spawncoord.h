// The game's AnimatedSpawnCoordinator: the scenery an enemy spawns through (on the second stage, a window it
// jumps out of, a bush). The enemy makes it at its first reset (the level file has it among the scene's objects,
// where that leaves it); it stays inactive until its wave starts, then the coordinator plays its pre-spawn
// animation, brings it in with a shake and a freeze, and shows its broken state. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "animdata.h"
#include "scene.h"
#include "../include/level_format.h"

struct Enemy;

// AnimatedSpawnCoordinator's FSM
enum { COORD_IDLE, COORD_PRE_SPAWNING, COORD_POST_SPAWNING };

typedef struct SpawnCoordinator {
	SceneObject                obj;
	const LvlSpawnCoordinator* data;
	Animator                   anim;
	Animator                   overlay;  // its overlay animator (the shards), drawn just behind it
	uint8_t                    state;
	float                      timer;
	struct Enemy*              owner;
	Scene*                     scene;
} SpawnCoordinator;

void spawnCoordinatorInit(SpawnCoordinator* sc, const LvlSpawnCoordinator* data, const LvlObject* obj, const AnimSet* set,
                          Scene* s);
// EnemySpawn.Reset of a pooled copy of an enemy with one (a camera block's repeated wave): its own, made now from the
// original's (`reuse`: the memory of the one the scene's last reset took out, or NULL), at the end of the scene's
// objects, unsaved (the scene's next reset takes it out again)
SpawnCoordinator* spawnCoordinatorMakeCopy(SpawnCoordinator* reuse, const SpawnCoordinator* tmpl, Scene* s);
// The owner's Reset: the coordinator resets and moves to it (Setup: the owner's position plus its offset).
void spawnCoordinatorSetup(SpawnCoordinator* sc, struct Enemy* owner, Scene* s);
// The owner's wave started (message 33): it spawns, if it hasn't.
void spawnCoordinatorStartSpawning(SpawnCoordinator* sc, Scene* s);
// InitializeSpawning: the owner waits for it, bodiless and still.
void spawnCoordinatorInitializeSpawning(SpawnCoordinator* sc, Scene* s);
// IsBlockingWaveCompletion: until the owner is out.
static inline bool spawnCoordinatorIsBlocking(const SpawnCoordinator* sc) { return sc->state != COORD_POST_SPAWNING; }
