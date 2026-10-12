// The Stage's rooms: a stage of several scenes (Stage_07's three parts) going from one to the next through a
// RoomExit: the exit's delay, the fade out, the switch (the old room out of play, the new one back in, its players
// coming in) and the fade in. Pure C with no 3DS dependencies; the caller owns the rooms' scenes and makes the new
// one current.
#pragma once
#include <stdbool.h>

#include "scene.h"
#include "../include/level_format.h"

typedef struct {
	const LvlRoomExit* roomExit;      // _roomExit, its delay running
	float              delayRoomExit;
	int                nextRoom;      // _nextScenePath's room (-1: none)
	const char*        nextEntrance;
	bool               nextWaitingForFadeOut;
	float              nextDelayTimer;
} StageRooms;

void stageRoomsReset(StageRooms* st);
// Stage.ProcessMessage 114 (a RoomExit)
void stageRoomsOnRoomExit(StageRooms* st, Scene* s, const LvlRoomExit* exit);
// Stage.Tick before the scene's: the exit's delay (then RequestSceneSwitch, fading out)
void stageRoomsTickBefore(StageRooms* st, Scene* s, float dt);
// Stage.Tick after the scene's: the room to switch to now, faded out (CompleteSceneSwitch; -1 if none), and its
// entrance
int stageRoomsTickAfter(StageRooms* st, Scene* s, float dt, const char** entrance);
// Stage.CompleteSceneSwitch's part on the scenes: the old one out of play, the new one back in, its players in by its
// cutscene (one that starts with it, or the one in the camera block around the entrance at entrancePos) or at its
// spawn point, the camera snapped to the spawn point and the fade in. The player must be out of `from` already.
void stageRoomsSwitch(Scene* from, Scene* to, Vec3 entrancePos);
