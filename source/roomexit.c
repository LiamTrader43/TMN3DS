#include "roomexit.h"

#include <string.h>

#include "autoscroll.h"
#include "camblock.h"
#include "character.h"
#include "player.h"
#include "random.h"

static void exitReset(SceneObject* o, Scene* s)
{
	// GameObject2d.Reset (Trigger.Reset: its body, a TRIGGER only players touch)
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
}

static const ObjectVT exitVT = { .reset = exitReset };

void roomExitInit(RoomExit* x, const LvlRoomExit* data, const LvlObject* obj, Scene* s)
{
	memset(x, 0, sizeof(*x));
	x->obj.vt = &exitVT;
	x->obj.kind = OBJ_ROOM_EXIT;
	x->obj.name = obj->name;
	x->obj.startActive = x->obj.active = obj->startActive;
	x->obj.initialPos = x->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	x->obj.initialized = true;
	x->data = data;
	sceneAdd(s, &x->obj);
}

// RoomExit.DoRoomExit (in a stage): message 114 to everyone, with each player's delay before they set off (from a
// generator of their own, seeded from the game's), then it's spent.
static void doRoomExit(RoomExit* x, Scene* s)
{
	Random r;
	randomSeed(&r, (int)sceneRandomNext(s, "RoomExit.DoRoomExit")); // RoomExitExtraInfo.GeneratePlayerDelays
	float delays[ENGINE_MAX_PLAYERS];                                  // (one per player the game allows, PlayerID order)
	for (int i = 0; i < ENGINE_MAX_PLAYERS; i++)
		delays[i] = (float)randomDouble(&r);
	// (MessageSystem.SendMessage goes through the links newest first: the players in reverse of their spawning, each
	// drawing its own steps' spots)
	for (int i = s->playerCount - 1; i >= 0; i--)
		playerStartRoomExit(s->players[i], x->data, delays[s->players[i]->playerId % ENGINE_MAX_PLAYERS]);
	for (int i = 0; i < s->objectCount; i++) // (Bumper.ProcessMessage 114: its body off, so everyone walks out)
		if (s->objects[i]->kind == OBJ_BUMPER)
			((Bumper*)s->objects[i])->bodyEnabled = false;
	AutoScroll* scroll = sceneAutoScroll(s); // (AutoScrollController.ProcessMessage 114: the elevators stop)
	if (scroll)
		autoScrollOnRoomExit(scroll, x->data, s);
	if (s->roomExit)
		s->roomExit(s, x->data, s->roomExitCtx); // (Stage.ProcessMessage)
	sceneSetActive(s, &x->obj, false);
}

// ParisMath.GetMinimumIntersectionDepth on one axis: zero unless the spans overlap
static bool spansOverlap(float a, float wa, float b, float wb)
{
	float ha = wa / 2.0f, hb = wb / 2.0f;
	float d = (a + ha) - (b + hb);
	float m = ha + hb;
	return d < m && d > -m;
}

void roomExitCollide(RoomExit* x, Scene* s, struct Player* p)
{
	if (!x->obj.active)
		return;
	Rect z = x->data->zone;
	const Character* c = &p->c;
	if (!c->obj.active || !c->bodyEnabled)
		return;
	float bx = c->obj.pos.x + (float)c->box.x, by = c->obj.pos.y + (float)c->box.y;
	if (spansOverlap((float)z.x, (float)z.w, bx, (float)c->box.w) && spansOverlap((float)z.y, (float)z.h, by, (float)c->box.h))
		doRoomExit(x, s); // Trigger.OnCollision: DoTrigger (message 10 to the player: nothing it does)
}
