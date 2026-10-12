// The game's RoomExit (a Trigger) and RoomEntrance: a stage of several rooms (scenes) sends its players on to the
// next one when one of them walks into an exit. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "scene.h"
#include "../include/level_format.h"

typedef struct RoomExit {
	SceneObject        obj;
	const LvlRoomExit* data;
} RoomExit;

void roomExitInit(RoomExit* x, const LvlRoomExit* data, const LvlObject* obj, Scene* s);
// CollisionManager.Tick, the exit's body: a player's body in its zone triggers it (Trigger.OnCollision)
struct Player;
void roomExitCollide(RoomExit* x, Scene* s, struct Player* p);
