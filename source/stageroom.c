#include "stageroom.h"

#include <string.h>

#include "autoscroll.h"
#include "camblock.h"
#include "camera.h"
#include "cutscene.h"

void stageRoomsReset(StageRooms* st)
{
	memset(st, 0, sizeof(*st));
	st->nextRoom = -1;
}

// Stage.RequestSceneSwitch: the camera fades out (slower on a scrolling stage), then the switch
static void requestSceneSwitch(StageRooms* st, Scene* s, int room, const char* entrance)
{
	if (st->nextRoom >= 0)
		return;
	st->nextRoom = room;
	st->nextEntrance = entrance;
	st->nextWaitingForFadeOut = true;
	st->nextDelayTimer = 0.1f;
	s->switchingScene = true; // (IsSwitchingScene)
	float duration = sceneAutoScroll(s) ? 1.0f : 0.3f;
	static const uint8_t black[4] = { 0, 0, 0, 255 };
	if (s->faderState != FADER_FADED_OUT && s->faderState != FADER_FADING_OUT)
		sceneFaderStart(s, duration, black);
}

void stageRoomsOnRoomExit(StageRooms* st, Scene* s, const LvlRoomExit* exit)
{
	if (exit->roomExitDelay > 0) {
		st->roomExit = exit;
		st->delayRoomExit = exit->roomExitDelay;
	} else {
		requestSceneSwitch(st, s, exit->targetRoom, exit->targetEntrance);
	}
}

void stageRoomsTickBefore(StageRooms* st, Scene* s, float dt)
{
	if (!st->roomExit)
		return;
	st->delayRoomExit -= dt;
	if (st->delayRoomExit <= 0) {
		requestSceneSwitch(st, s, st->roomExit->targetRoom, st->roomExit->targetEntrance);
		st->roomExit = NULL;
	}
}

int stageRoomsTickAfter(StageRooms* st, Scene* s, float dt, const char** entrance)
{
	if (st->nextRoom < 0)
		return -1;
	if (s->faderState == FADER_FADED_OUT)
		st->nextWaitingForFadeOut = false;
	if (st->nextWaitingForFadeOut)
		return -1;
	st->nextDelayTimer -= dt;
	if (st->nextDelayTimer > 0)
		return -1;
	int room = st->nextRoom;
	*entrance = st->nextEntrance;
	st->nextRoom = -1;
	st->nextEntrance = NULL;
	return room;
}

void stageRoomsSwitch(Scene* from, Scene* to, Vec3 entrancePos)
{
	// Scene2d.SwitchToScene
	sceneLoseFocus(from);
	from->switchingScene = false;
	// (GameInfo's randomized FX sequences belong to the game, not the room: they go on where they were)
	memcpy(to->randomizedFX, from->randomizedFX, sizeof(to->randomizedFX));
	to->randomizedFXCount = from->randomizedFXCount;
	sceneRegainFocus(to);
	// GameInfo.DetectCutsceneSpawnAtEntrance: a cutscene starting with the room, else the one opening the camera
	// block around the entrance, brings the players in; otherwise they spawn at the spawn point.
	SceneObject* cutscene = NULL;
	for (int i = 0; i < to->objectCount && !cutscene; i++) {
		SceneObject* o = to->objects[i];
		if (o->kind == OBJ_CUTSCENE && o->startActive)
			cutscene = o;
	}
	if (!cutscene)
		cutscene = camBlockEntranceCutscene(to, entrancePos);
	if (cutscene)
		sceneRequestSpawnerDisabled(to, cutscene);
	else
		sceneSpawnPlayers(to, true);
	// GameInfo.SnapCameraToSpawnPosition (the first spawn point), then the fade back in
	if (to->spawnPointCount > 0)
		cameraSnapToClosestWaypoint(to->camera, to->spawnPoints[0].x, to->spawnPoints[0].y);
	sceneFaderStop(to, 0.3f, to->faderColor);
}
