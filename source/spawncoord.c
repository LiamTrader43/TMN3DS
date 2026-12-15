#include "spawncoord.h"
#include "snapshot.h"

#include <string.h>

#include "character.h"
#include "enemy.h"
#include "fx.h"

// AnimatedGameObject.AnimationMessageReceived: its SpawnFX messages (GetSpawnFXPosition is its position)
static void coordAnimEvent(void* ctx, const Animator* a, const char* event)
{
	SpawnCoordinator* sc = ctx;
	fxSpawnFromMessage(sc->scene, event, sc->obj.pos, a, sc->obj.flipped, sc->obj.flipped);
}

static void setAnim(Animator* a, const char* name)
{
	if (!a->set || !name[0])
		return;
	int i = animFind(a->set, name);
	if (i >= 0)
		animatorSetAnim(a, i);
}

// AnimatedGameObject.PlayAnimation (a new one from its start, the same one replayed)
static void play(SpawnCoordinator* sc, const char* name) { setAnim(&sc->anim, name); }

// AnimationID.IsValid
static bool valid(const SpawnCoordinator* sc, const char* name)
{
	return name[0] && sc->anim.set && animFind(sc->anim.set, name) >= 0;
}

static void runState(SpawnCoordinator* sc, Scene* s, uint8_t st, int step, float dt);

static void changeState(SpawnCoordinator* sc, Scene* s, uint8_t st)
{
	runState(sc, s, sc->state, STEP_DESTRUCTOR, 0);
	sc->state = st;
	runState(sc, s, st, STEP_CONSTRUCTOR, 0);
}

static void runState(SpawnCoordinator* sc, Scene* s, uint8_t st, int step, float dt)
{
	const LvlSpawnCoordinator* d = sc->data;
	Character* owner = sc->owner ? &sc->owner->c : NULL;
	switch (st) {
	case COORD_IDLE:
		if (step == STEP_CONSTRUCTOR && valid(sc, d->idleAnim))
			play(sc, d->idleAnim);
		break;
	case COORD_PRE_SPAWNING:
		if (step == STEP_CONSTRUCTOR) {
			if (owner) {
				charSetBodyEnabled(owner, s, false);
				enemySetActive(sc->owner, s, false);
			}
			if (valid(sc, d->preSpawnAnim))
				play(sc, d->preSpawnAnim);
			sc->timer = 0;
			if (d->preSpawnDuration > 0)
				sc->timer = d->preSpawnDuration;
		} else if (step == STEP_TICK) {
			if (d->preSpawnDuration > 0) {
				sc->timer -= dt;
				if (sc->timer <= 0)
					changeState(sc, s, COORD_POST_SPAWNING);
			} else if (sc->anim.finished) {
				changeState(sc, s, COORD_POST_SPAWNING);
			}
		}
		break;
	case COORD_POST_SPAWNING:
		if (step == STEP_CONSTRUCTOR) {
			if (owner) {
				enemySetActive(sc->owner, s, true);
				owner->obj.keepFromPoolRemoval = false;
				charSetBodyEnabled(owner, s, true);
				animatorResume(&owner->anim); // (_owner.Animator.Resume: the Animator alone)
			}
			if (valid(sc, d->postSpawnAnim))
				play(sc, d->postSpawnAnim);
			if (d->postSpawnOverlayAnim[0] && sc->overlay.set && animFind(sc->overlay.set, d->postSpawnOverlayAnim) >= 0) {
				// (Animator.CurrentAnimationName: shown and playing, from its start if it's a new one)
				sc->overlay.visible = true;
				sc->overlay.paused = false;
				int i = animFind(sc->overlay.set, d->postSpawnOverlayAnim);
				if (sc->overlay.anim != i)
					animatorSetAnim(&sc->overlay, i);
			}
			sceneCameraShake(s, d->shakeIntensity[0], d->shakeIntensity[1], d->shakeDuration);
			sc->timer = 0;
			if (d->freezeDuration > 0) {
				if (owner)
					charStartFreeze(owner, d->freezeDuration, false);
				sc->timer = d->freezeDuration;
				sc->anim.paused = true;
				sc->overlay.paused = true;
			}
		} else if (step == STEP_TICK && sc->timer > 0) {
			sc->timer -= dt;
			if (sc->timer <= 0) {
				sc->anim.paused = false;
				sc->overlay.paused = false;
			}
		}
		break;
	}
}

// AnimatedSpawnCoordinator.Reset (and AnimatedGameObject's): the animator from the start of its animation, facing
// its way; the overlay stopped (hidden); idle.
static void coordReset(SceneObject* o, Scene* s)
{
	SpawnCoordinator* sc = (SpawnCoordinator*)o;
	if (sc->anim.set)
		animatorReset(&sc->anim);
	o->flipped = !sc->data->faceRightOnStart;
	sc->timer = 0;
	if (sc->overlay.set) {
		animatorReset(&sc->overlay);
		sc->overlay.visible = false; // (Stop)
		sc->overlay.paused = true;
	}
	sc->state = COORD_IDLE; // (FSM.SetState: its constructor runs)
	runState(sc, s, COORD_IDLE, STEP_CONSTRUCTOR, 0);
}

static void coordTick(SceneObject* o, Scene* s, float dt)
{
	SpawnCoordinator* sc = (SpawnCoordinator*)o;
	if (sc->anim.set)
		animatorTick(&sc->anim, dt);
	if (sc->overlay.set)
		animatorTick(&sc->overlay, dt);
	runState(sc, s, sc->state, STEP_TICK, dt);
}

static void coordVisibility(SceneObject* o, Scene* s) { sceneUpdateAnimVisibility(s, o, &((SpawnCoordinator*)o)->anim); }

static const ObjectVT coordVT = {
	.loseFocus = coordReset, // (AnimatedSpawnCoordinator.LoseFocus: Reset)
	.reset = coordReset,
	.tick = coordTick,
	.updateVisibility = coordVisibility,
};

void spawnCoordinatorInit(SpawnCoordinator* sc, const LvlSpawnCoordinator* data, const LvlObject* obj, const AnimSet* set,
                          Scene* s)
{
	memset(sc, 0, sizeof(*sc));
	sc->obj.vt = &coordVT;
	sc->obj.kind = OBJ_SPAWN_COORDINATOR;
	sc->obj.name = obj->name;
	sc->obj.startActive = sc->obj.active = obj->startActive;
	sc->obj.initialPos = sc->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	sc->obj.initialized = true;
	sc->data = data;
	if (set) {
		animatorInit(&sc->anim, set);
		animatorInit(&sc->overlay, set);
		sc->anim.audible = &sc->obj.animAudible;
		sc->overlay.audible = NULL; // (never told its audibility: always audible)
		sc->anim.onEvent = coordAnimEvent;
		sc->anim.eventCtx = sc;
	}
	sc->scene = s;
	sceneAdd(s, &sc->obj);
}

SpawnCoordinator* spawnCoordinatorMakeCopy(SpawnCoordinator* reuse, const SpawnCoordinator* tmpl, Scene* s)
{
	SpawnCoordinator* sc = reuse ? reuse : SCENE_OBJECTS_ALLOC(1, SpawnCoordinator);
	if (!sc)
		return NULL;
	memset(sc, 0, sizeof(*sc));
	sc->obj.vt = &coordVT;
	sc->obj.kind = OBJ_SPAWN_COORDINATOR;
	sc->obj.name = tmpl->obj.name;
	sc->obj.startActive = sc->obj.active = tmpl->obj.startActive;
	sc->obj.initialPos = sc->obj.pos = tmpl->obj.initialPos;
	sc->obj.initialized = true;
	sc->data = tmpl->data;
	if (tmpl->anim.set) {
		animatorInit(&sc->anim, tmpl->anim.set);
		animatorInit(&sc->overlay, tmpl->anim.set);
		sc->anim.audible = &sc->obj.animAudible;
		sc->overlay.audible = NULL;
		sc->anim.onEvent = coordAnimEvent;
		sc->anim.eventCtx = sc;
	}
	sc->scene = s;
	sceneAdd(s, &sc->obj);
	sc->obj.transient = true; // (unsaved: the scene's reset takes it out)
	return sc;
}

void spawnCoordinatorSetup(SpawnCoordinator* sc, struct Enemy* owner, Scene* s)
{
	coordReset(&sc->obj, s);
	sc->owner = owner;
	const float* off = sc->data->offset;
	sc->obj.pos = (Vec3){ owner->c.obj.pos.x + off[0], owner->c.obj.pos.y + off[1], owner->c.obj.pos.z + off[2] };
}

void spawnCoordinatorStartSpawning(SpawnCoordinator* sc, Scene* s)
{
	if (sc->state == COORD_IDLE)
		changeState(sc, s, COORD_PRE_SPAWNING);
}

void spawnCoordinatorInitializeSpawning(SpawnCoordinator* sc, Scene* s)
{
	if (!sc->owner)
		return;
	charSetBodyEnabled(&sc->owner->c, s, false);
	charStopAnimation(&sc->owner->c);
}
