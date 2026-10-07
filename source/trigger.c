#include "trigger.h"

#include <string.h>

#include "player.h"
#include "projectile.h"

#define ACTIVATION_COOLDOWN 0.2f

// ZoneAtWorldPos: Zone.OffsetExt(Position)
static Rect zoneAtWorldPos(const Trigger3D* t)
{
	Rect r = t->data->zone;
	r.x += (int)t->obj.pos.x;
	r.y += (int)t->obj.pos.y;
	return r;
}

static bool canActivate(const Trigger3D* t)
{
	return (!t->data->onlyWhenVisibleOnScreen || t->obj.visibleOnScreen) && t->activationCooldownTimer <= 0;
}

// The targets that listen for triggers (ITrigger3DListener): throwables.
static Projectile* listener(Scene* s, int index)
{
	SceneObject* o = sceneLevelObject(s, index);
	return o && o->kind == OBJ_PROJECTILE ? (Projectile*)o : NULL;
}

// ParisMath.IntersectHitboxes
static bool intersectHitboxes(Rect a, float posYA, Range depthA, Rect b, float posYB, Range depthB)
{
	if (!(a.x < b.x + b.w && b.x < a.x + a.w))
		return false;
	float na = posYA - (float)a.y, nb = posYB - (float)b.y;
	return na > nb - (float)b.h && nb > na - (float)a.h && depthB.min < depthA.max && depthA.min < depthB.max;
}

static void triggerReset(SceneObject* o, Scene* s)
{
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
}

// PostReset: SetupTriggerables
static void triggerPostReset(SceneObject* o, Scene* s)
{
	Trigger3D* t = (Trigger3D*)o;
	for (int i = 0; i < t->data->targetCount; i++) {
		Projectile* p = listener(s, t->data->targets[i]);
		if (p)
			throwableOnTriggerSetup(p, s);
	}
}

static void triggerTick(SceneObject* o, Scene* s, float dt)
{
	Trigger3D* t = (Trigger3D*)o;
	t->activationCooldownTimer -= dt;
	if (!canActivate(t))
		return;
	Rect zone = zoneAtWorldPos(t);
	Range depth = { t->data->depth.min + o->pos.y, t->data->depth.max + o->pos.y };
	for (int k = 0; k < s->playerCount; k++) {
		const Character* c = &s->players[k]->c;
		// Player.Trigger3DActivatorHitbox / Trigger3DActivatorDepth
		Rect box = charVulnBox(c, 0, true);
		box.y += (int)c->obj.pos.z;
		Range boxDepth = { c->cls->vulnerabilityBoxDepth.min + c->obj.pos.y, c->cls->vulnerabilityBoxDepth.max + c->obj.pos.y };
		if (intersectHitboxes(zone, o->pos.y, depth, box, c->obj.pos.y, boxDepth)) {
			// NotifyTriggerables
			for (int i = 0; i < t->data->targetCount; i++) {
				Projectile* p = listener(s, t->data->targets[i]);
				if (p)
					throwableOnTriggered(p, s, o);
			}
			t->activationCooldownTimer = ACTIVATION_COOLDOWN;
			break;
		}
	}
}

// GameObject2d.UpdateScreenVisibility with GetVisibilityZone = ZoneAtWorldPos (Scene2d.IsVisibleOnScreen)
static void triggerVisibility(SceneObject* o, Scene* s)
{
	Rect r = zoneAtWorldPos((Trigger3D*)o), z = sceneScreenZone(s);
	o->visibleOnScreen = !s->camera->forceReset && r.x < z.x + z.w && z.x < r.x + r.w && r.y < z.y + z.h && z.y < r.y + r.h;
}

static const ObjectVT triggerVT = {
	.reset = triggerReset,
	.postReset = triggerPostReset,
	.tick = triggerTick,
	.updateVisibility = triggerVisibility,
};

void trigger3DInit(Trigger3D* t, const LvlTrigger3D* data, const LvlObject* obj, Scene* s)
{
	memset(t, 0, sizeof(*t));
	t->obj.vt = &triggerVT;
	t->obj.kind = OBJ_TRIGGER3D;
	t->obj.name = obj->name;
	t->obj.startActive = t->obj.active = obj->startActive;
	t->obj.initialPos = t->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	t->obj.initialized = true;
	t->data = data;
	sceneAdd(s, &t->obj);
}
