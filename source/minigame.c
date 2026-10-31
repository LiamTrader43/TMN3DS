#include "minigame.h"

#include <string.h>

#include "achievements.h"
#include "pickup.h"
#include "settings.h"

enum { MINIGAME_START, MINIGAME_PLAYING, MINIGAME_END };

static void setBlocking(BalloonCoordinator* b) { b->proxy.blocking = b->state != MINIGAME_END; }

static void stateConstructor(BalloonCoordinator* b)
{
	if (b->state == MINIGAME_START) {
		b->localTimer = 1;
		b->countDown = 4;
	} else if (b->state == MINIGAME_PLAYING) {
		b->localTimer = 1;
		for (int i = 0; i < b->pumpCount; i++)
			b->pumps[i]->miniGameStarted = true;
	}
}

static void changeState(BalloonCoordinator* b, uint8_t st)
{
	b->state = st;
	setBlocking(b);
	stateConstructor(b);
}

// ProcessMessage(UpdateBalloonMiniGame): the count down's end starts it; a winner (or none) ends it. (MainHUD's title
// and count down: balloonCoordinatorHUD.)
static void onUpdate(BalloonCoordinator* b, int value)
{
	if (value == 0 && b->state == MINIGAME_START)
		changeState(b, MINIGAME_PLAYING);
	else if (value <= -1) {
		changeState(b, MINIGAME_END);
		if (value < -1) // (a player won: its PlayerID + -100)
			achievementUnlock(ACH_BUTTON_MASHER);
	}
}

static void bcReset(SceneObject* o, Scene* s)
{
	BalloonCoordinator* b = (BalloonCoordinator*)o;
	o->active = o->startActive;
	o->pos = o->initialPos;
	// Its pumps: every BalloonMiniGame in the scene
	b->pumpCount = 0;
	for (int i = 0; i < s->objectCount && b->pumpCount < BALLOON_MAX_PUMPS; i++) {
		SceneObject* p = s->objects[i];
		if (p->kind == OBJ_BREAKABLE && ((Breakable*)p)->data->b.isBalloon)
			b->pumps[b->pumpCount++] = (Breakable*)p;
	}
	b->state = MINIGAME_START; // (FSM.SetState: its constructor too)
	setBlocking(b);
	stateConstructor(b);
}

static void bcTick(SceneObject* o, Scene* s, float dt)
{
	BalloonCoordinator* b = (BalloonCoordinator*)o;
	if (b->state == MINIGAME_START) {
		b->localTimer -= dt;
		if (b->localTimer < 0) {
			b->localTimer = 1;
			b->countDown--;
			onUpdate(b, b->countDown);
		}
	} else if (b->state == MINIGAME_PLAYING) {
		if (b->localTimer > 0)
			b->localTimer -= dt; // (its end shows the HUD's "go")
		for (int i = 0; i < b->pumpCount; i++) {
			Breakable* p = b->pumps[i];
			if (!charIsDead(&p->c))
				continue;
			int value = -1;
			if (p->deathInstigator && p->deathInstigator->kind == OBJ_PLAYER)
				value = 0 + -100; // (its PlayerID + -100: the one player's is 0)
			if (b->pickupPool >= 0) {
				Vec3 at = { p->c.obj.pos.x, p->c.obj.pos.y, p->c.obj.pos.z + 80 };
				SceneObject* prize = sceneSpawnPooled(s, b->pickupPool, at);
				if (prize && prize->kind == OBJ_PICKUP)
					pickupThrow((Pickup*)prize, (Vec3){ 0, 0, gSettings.gravityAcceleration }, (Vec3){ 0, 0, 0 },
					            (Vec3){ 0, 0, gSettings.gravityMaxSpeed });
			}
			onUpdate(b, value);
			break;
		}
	}
}

static const ObjectVT coordinatorVT = {
	.reset = bcReset,
	.tick = bcTick,
};

bool balloonCoordinatorIs(const SceneObject* o) { return o->vt == &coordinatorVT; }

// MainHUD on UpdateBalloonMiniGame (message 42), as the coordinator's messages leave it: the title from its wave's start
// (4) until a winner (-1 or under); the count down under 4: 3, 2, 1 counting down, 0 (Start!) until a second into the
// game (4 again).
bool balloonCoordinatorHUD(const SceneObject* o, bool* countDownVisible, int* countDown)
{
	const BalloonCoordinator* b = (const BalloonCoordinator*)o;
	*countDownVisible = (b->state == MINIGAME_START && b->countDown < 4) || (b->state == MINIGAME_PLAYING && b->localTimer > 0);
	*countDown = b->state == MINIGAME_START ? b->countDown : 0;
	return o->active && b->state != MINIGAME_END;
}

void balloonCoordinatorInit(BalloonCoordinator* b, const LvlObject* obj, Scene* s)
{
	memset(b, 0, sizeof(*b));
	b->proxy.obj.vt = &coordinatorVT;
	b->proxy.obj.kind = OBJ_OTHER;
	b->proxy.obj.name = obj->name;
	b->proxy.obj.startActive = b->proxy.obj.active = obj->startActive;
	b->proxy.obj.initialPos = b->proxy.obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	b->proxy.obj.initialized = true;
	b->proxy.isWaveObject = true;
	b->pickupPool = obj->data;
	sceneAdd(s, &b->proxy.obj);
}
