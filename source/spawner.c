#include "spawner.h"

#include <string.h>
#include <strings.h>

#include "camblock.h"
#include "enemy.h"

static void changeState(AnimatedSpawner* sp, uint8_t st)
{
	sp->state = st;
	if (st == SPAWNER_STARTED) {
		// StateStarted's constructor
		int anim = sp->data->spawnAnim[0] ? animFind(sp->anim.set, sp->data->spawnAnim) : -1;
		if (anim >= 0)
			animatorSetAnim(&sp->anim, anim);
		if (sp->hasEquip) { // (its equipment's spawn animation, unless it's already on it; else stopped)
			int e = sp->data->spawnEquipmentAnimation[0] ? animFind(sp->equip.set, sp->data->spawnEquipmentAnimation) : -1;
			if (e >= 0) {
				if (!sp->equip.visible || sp->equip.anim != e)
					animatorSetAnim(&sp->equip, e);
			} else {
				animatorStop(&sp->equip);
			}
		}
	}
}

// AnimatedSpawner.Spawn
static void spawn(AnimatedSpawner* sp, Scene* s, Vec3 pos)
{
	SceneObject* o = sceneSpawnPooled(s, sp->data->pool, pos);
	if (o) {
		if (o->kind == OBJ_ENEMY) {
			Enemy* e = (Enemy*)o;
			charSetFlipped(&e->c, sp->data->spawnHorizontalFlipped);
			e->strategy = sp->data->spawnStrategy;
			e->jumpToPositionAngleVertical = sp->data->jumpToPositionAngleVertical;
			e->jumpToPositionAngleHorizontal = sp->data->jumpToPositionAngleHorizontal;
			enemyInitState(e, s);
		}
		// (Message 63, ActorSpawned, only matters online.)
		if (sp->data->addSpawneeToWave && s->currentCameraBlock)
			camBlockAddToWave((CamBlock*)s->currentCameraBlock, o);
	}
	sp->hasSpawned = true;
}

// AnimationMessageReceived
static void onAnimEvent(void* ctx, const Animator* a, const char* event)
{
	AnimatedSpawner* sp = ctx;
	if (strcmp(event, "Spawn") != 0 || sp->hasSpawned)
		return;
	// The frame's first anchor point (unflipped), from sprite space (y down) to the world (z up).
	const TanmFrame* fr = &a->set->frames[animatorFrame(a)];
	float ax = 0, ay = 0;
	if (fr->anchorCount > 0) {
		ax = a->set->anchors[fr->anchorFirst].x;
		ay = a->set->anchors[fr->anchorFirst].y;
	}
	spawn(sp, sp->scene, (Vec3){ sp->obj.pos.x + ax, sp->obj.pos.y, sp->obj.pos.z - ay });
}

static void spawnerReset(SceneObject* o, Scene* s)
{
	AnimatedSpawner* sp = (AnimatedSpawner*)o;
	o->active = o->startActive;
	sceneInvalidate(s, o);
	sp->hasSpawned = false;
	o->pos = o->initialPos;
	// BasicAnimatedGameObject.Reset: the animator restarts on the object's animation.
	animatorInit(&sp->anim, sp->anim.set);
	sp->anim.audible = &sp->obj.animAudible;
	sp->anim.onEvent = onAnimEvent;
	sp->anim.eventCtx = sp;
	int anim = sp->data->currentAnimation[0] ? animFind(sp->anim.set, sp->data->currentAnimation) : -1;
	if (anim >= 0)
		animatorSetAnim(&sp->anim, anim);
	sp->anim.visible = o->startActive && sp->data->startVisible; // (the spawn animation shows it again)
	o->flipped = sp->data->horizontalFlip;
	if (sp->hasEquip) { // (its equipment's own animation, else stopped)
		animatorReset(&sp->equip);
		int e = sp->data->currentEquipmentAnimation[0] ? animFind(sp->equip.set, sp->data->currentEquipmentAnimation) : -1;
		if (e >= 0)
			animatorSetAnim(&sp->equip, e);
		else
			animatorStop(&sp->equip);
	}
	sp->state = SPAWNER_IDLE; // (Idle has no constructor)
}

void spawnerSetEquipment(AnimatedSpawner* sp, const AnimSet* set)
{
	if (!set)
		return;
	animatorInit(&sp->equip, set);
	sp->equip.audible = &sp->obj.animAudible;
	sp->hasEquip = true;
}

static void spawnerTick(SceneObject* o, Scene* s, float dt)
{
	(void)s;
	AnimatedSpawner* sp = (AnimatedSpawner*)o;
	animatorTick(&sp->anim, dt);
	if (sp->hasEquip && sp->equip.visible) // (after its FSM in the game: the order doesn't matter, drawing only)
		animatorTick(&sp->equip, dt);
	switch (sp->state) {
	case SPAWNER_IDLE:
		if (!sp->isPartOfCamBlock && o->visibleOnScreen)
			changeState(sp, SPAWNER_STARTED);
		break;
	case SPAWNER_STARTED:
		if (sp->anim.finished && sp->hasSpawned)
			o->active = false;
		break;
	}
	if (sp->hasSpawned && sp->anim.finished)
		o->active = false;
}

static void spawnerMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	(void)s;
	(void)sender;
	(void)param;
	AnimatedSpawner* sp = (AnimatedSpawner*)o;
	if (message == MSG_WAVE_RESET)
		sp->isPartOfCamBlock = true;
	else if (message == MSG_WAVE_START)
		changeState(sp, SPAWNER_STARTED);
}

static const ObjectVT spawnerVT = {
	.loseFocus = spawnerReset, // (AnimatedSpawner.LoseFocus: Reset)
	.reset = spawnerReset,
	.tick = spawnerTick,
	.message = spawnerMessage,
};

void spawnerInit(AnimatedSpawner* sp, const LvlSpawner* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(sp, 0, sizeof(*sp));
	sp->obj.vt = &spawnerVT;
	sp->obj.kind = OBJ_SPAWNER;
	sp->obj.name = obj->name;
	sp->obj.startActive = obj->startActive;
	sp->obj.initialPos = sp->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	sp->obj.initialized = true;
	sp->obj.pooled = (obj->flags & LVL_OBJ_POOLED) != 0; // (a wave's copy: it joins the scene when it's spawned)
	sp->obj.disposed = sp->obj.pooled;
	if (sp->obj.pooled)
		sp->obj.active = sp->obj.startActive = false;
	sp->data = data;
	sp->scene = s;
	animatorInit(&sp->anim, set);
	sp->anim.audible = &sp->obj.animAudible;
	if (!sp->obj.pooled)
		sceneAdd(s, &sp->obj);
}
