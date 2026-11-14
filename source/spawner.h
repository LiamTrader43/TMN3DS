// The game's AnimatedSpawner: a scene prop (on the first stage, the receptionist) that plays its spawn
// animation when its wave starts and, at the animation's "Spawn" event, brings a pooled enemy into the
// fight. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "animdata.h"
#include "scene.h"
#include "../include/level_format.h"

// AnimatedSpawner's FSM
enum { SPAWNER_IDLE, SPAWNER_STARTED };

typedef struct AnimatedSpawner {
	SceneObject       obj;
	const LvlSpawner* data;
	Scene*            scene;
	Animator          anim;
	uint8_t           state;
	bool              hasSpawned;      // IsBlockingWaveCompletion while false
	bool              isPartOfCamBlock;
	Animator          equip;           // _equipmentAnimator (EquipmentAnimationSet: the spear it holds; drawing only)
	bool              hasEquip;
} AnimatedSpawner;

void spawnerInit(AnimatedSpawner* sp, const LvlSpawner* data, const LvlObject* obj, const AnimSet* set, Scene* s);
// Its EquipmentAnimationSet's data (the host loads it; drawing only)
void spawnerSetEquipment(AnimatedSpawner* sp, const AnimSet* set);
