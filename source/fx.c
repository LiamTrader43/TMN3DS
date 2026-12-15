#include <stdlib.h>
#include <stdio.h>
#include "fx.h"
#include "snapshot.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "camblock.h"
#include "enemy.h"
#include "particles.h"
#include "player.h"
#include "survival.h"
#include <strings.h>
#include "settings.h"

static int animIndex(const Animator* a, const char* name) { return name && name[0] ? animFind(a->set, name) : -1; }

// FX.ShouldStop
static bool shouldStop(const FX* fx)
{
	if (fx->anim.finished && fx->dieOnAnimationFinish)
		return true;
	return fx->timer >= fx->timeLimit && fx->data->dieOnTimeLimit;
}

// FX.Stop
static void fxStop(FX* fx)
{
	fx->dead = true;
	if (!fx->data->persistent)
		fx->obj.active = false; // (HandleLinkedFXParticleCleanup: nothing links to an FX, SpawnLinkFX being unused)
}

void fxStopFX(FX* fx) { fxStop(fx); }

static void fxReset(SceneObject* o, Scene* s)
{
	FX* fx = (FX*)o;
	fx->flat = false;
	// GameObject2d.Reset, with FX's Active setter: back to its first frame, playing.
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
	if (o->active) {
		animatorSetFrame(&fx->anim, 0);
		fx->anim.paused = false;
	}
	// AnimatedGameObject.Reset
	animatorReset(&fx->anim);
	fx->alpha = 1; // (AnimColor back to white)
	o->flipped = !fx->data->faceRightOnStart;
	fx->link = NULL; // (GameObject2d.Reset)
	fx->linkType = 0;
	fx->linkAttachmentOffset = (Vec3){ 0, 0, 0 };
	fx->dieOnAnimationFinish = fx->data->dieOnAnimationFinish;
	// FX.Reset
	int start = animIndex(&fx->anim, fx->data->startAnimation);
	animatorSetAnim(&fx->anim, start >= 0 ? start : 0);
	animatorSetFrame(&fx->anim, 0);
	fx->anim.paused = false;
	fx->timer = 0;
	fx->dead = false;
	fx->timeLimit = sceneRandomFloat(s, "FX.Reset", fx->data->timeLimitMin, fx->data->timeLimitMax);
}

// GameObject2d.UpdateScreenVisibility (on spawning, JustSpawned, and after every frame): whether its animation's
// sounds are heard.
static void fxVisibility(SceneObject* o, Scene* s) { sceneUpdateAnimVisibility(s, o, &((FX*)o)->anim); }

static void fxTick(SceneObject* o, Scene* s, float dt)
{
	FX* fx = (FX*)o;
	animatorTick(&fx->anim, dt); // (AnimationFinished does nothing for FX)
	if (!fx->dead) {
		fx->timer += dt;
		if (shouldStop(fx))
			fxStop(fx);
	}
}

// GameObject2d.UpdateLink: a linked FX moves as much as its parent did (drawing only).
static void fxPostTick(SceneObject* o, Scene* s, float dt)
{
	(void)s;
	(void)dt;
	FX* fx = (FX*)o;
	if (!fx->link || !fx->link->active)
		return;
	Vec3 p = fxChildPosition(fx);
	o->pos.x += p.x - fx->linkPrevious.x;
	o->pos.y += p.y - fx->linkPrevious.y;
	o->pos.z += p.z - fx->linkPrevious.z;
	fx->linkPrevious = p;
}

// FX.LoseFocus: stopped, unless it lasts
static void fxLoseFocus(SceneObject* o, Scene* s)
{
	(void)s;
	FX* fx = (FX*)o;
	if (!fx->data->persistent)
		fxStop(fx);
}

static const ObjectVT fxVT = {
	.loseFocus = fxLoseFocus,
	.reset = fxReset,
	.tick = fxTick,
	.postTick = fxPostTick,
	.updateVisibility = fxVisibility,
};

Vec3 sceneChildAttachmentPoint(const SceneObject* parent, int linkType)
{
	if (linkType == 1 && sceneHasBody(parent)) // (Character: VehiclePosition)
		return (Vec3){ parent->pos.x, parent->pos.y, ((const Character*)parent)->floorHeight };
	return parent->pos;
}

Vec3 fxChildPosition(const FX* fx)
{
	Vec3 p = sceneChildAttachmentPoint(fx->link, fx->linkType);
	return (Vec3){ p.x + fx->linkAttachmentOffset.x, p.y + fx->linkAttachmentOffset.y, p.z + fx->linkAttachmentOffset.z };
}

void fxSetLink(FX* fx, SceneObject* parent)
{
	fx->link = parent;
	if (parent)
		fx->linkPrevious = fxChildPosition(fx); // ResetLinkPosition
}

void fxInit(FX* fx, const LvlFX* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(fx, 0, sizeof(*fx));
	fx->alpha = 1;
	fx->obj.vt = &fxVT;
	fx->obj.kind = OBJ_FX;
	fx->obj.name = obj->name;
	fx->obj.startActive = fx->obj.active = obj->startActive;
	fx->obj.initialPos = fx->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	fx->obj.initialized = true;
	fx->obj.pooled = (obj->flags & LVL_OBJ_POOLED) != 0;
	fx->obj.disposed = fx->obj.pooled;
	fx->data = data;
	animatorInit(&fx->anim, set);
	fx->anim.audible = &fx->obj.animAudible;
	if (!fx->obj.pooled) // (a pooled one joins the scene when it's spawned)
		sceneAdd(s, &fx->obj);
}

FX* fxSpawn(Scene* s, const char* path, Vec3 pos)
{
	SceneObject* o = sceneSpawnByPath(s, path, pos);
	return o && o->kind == OBJ_FX ? (FX*)o : NULL;
}

void fxPlay(FX* fx, const char* anim) { animatorPlay(&fx->anim, anim, false, 1); }

void fxSetAnimation(FX* fx, const char* anim)
{
	int i = animIndex(&fx->anim, anim);
	if (i >= 0)
		animatorSetAnim(&fx->anim, i);
}

int scenePoolIndex(const Scene* s, const char* path)
{
	for (int i = 0; i < s->poolCount; i++)
		if (s->pools[i].key && !strcmp(s->pools[i].key, path))
			return i;
	return -1;
}

SceneObject* sceneSpawnByPath(Scene* s, const char* path, Vec3 pos)
{
	return sceneSpawnPooled(s, scenePoolIndex(s, path), pos);
}

// GameInfo._randomizedFXSequences: the game's for the whole session (every stage, room and survival dimension's)
static RandomizedFX gRandomizedFX[SCENE_MAX_RANDOMIZED_FX];
static int          gRandomizedFXCount;

void fxForgetRandomized(void) { gRandomizedFXCount = 0; }

void fxSnapStatics(void)
{
	SNAP_STATIC(gRandomizedFX, RandomizedFX);
	SNAP_STATIC(gRandomizedFXCount, int);
}

const char* sceneSelectRandomizedFX(Scene* s, const LvlPathList* list)
{
	if (list->count <= 0)
		return "";
	// The list's sequence (by list).
	RandomizedFX* seq = NULL;
	for (int i = 0; i < gRandomizedFXCount && !seq; i++)
		if (gRandomizedFX[i].list == list)
			seq = &gRandomizedFX[i];
	if (!seq) {
		if (gRandomizedFXCount >= SCENE_MAX_RANDOMIZED_FX)
			return list->paths[0];
		seq = &gRandomizedFX[gRandomizedFXCount++];
		seq->list = list;
		seq->orderCount = 0;
	}
	// (LastPath is never set, so a pick is never redrawn: one pass of the loop.)
	if (seq->orderCount == 0) {
		for (int i = 0; i < list->count; i++)
			seq->order[seq->orderCount++] = i;
		// Helpers.Shuffle
		for (int n = seq->orderCount - 1; n > 0; n--) {
			int r = sceneRandomInt(s, "Helpers.Shuffle", 0, n);
			int t = seq->order[r];
			seq->order[r] = seq->order[n];
			seq->order[n] = t;
		}
	}
	return list->paths[seq->order[--seq->orderCount]];
}

void sceneSetObjectFlipped(SceneObject* o, bool flipped)
{
	if (o->kind == OBJ_PARTICLEFX)
		particleFXSetFlipped((ParticleFX*)o, flipped);
	else
		o->flipped = flipped;
}

// AnimatedObject2d.TryGetAnchorPointByName (local): the current frame's anchor with that name.
static bool anchorByName(const AnimSet* set, uint32_t frame, const char* name, float* x, float* y)
{
	const TanmFrame* f = &set->frames[frame];
	for (int i = 0; i < f->anchorCount; i++) {
		const TanmAnchor* a = &set->anchors[f->anchorFirst + i];
		if (!strcmp(animString(set, a->name), name)) {
			*x = a->x;
			*y = a->y;
			return true;
		}
	}
	return false;
}

SceneObject* fxSpawnFromMessage(Scene* s, const char* message, Vec3 spawnPos, const Animator* animator, bool animatorFlipped,
                                bool parentFlipped)
{
	bool link = !strncmp(message, "SpawnLinkFX:", 12);
	if (strncmp(message, "SpawnFX:", 8) != 0 && !link)
		return NULL;
	// ParseSpawnFXMessage: SpawnFX:<name>[:<animation>[:<flip>[:<anchor>]]]
	char parts[5][64] = { { 0 } };
	int n = 0;
	for (const char* p = message; n < 5; n++) {
		const char* colon = strchr(p, ':');
		size_t len = colon ? (size_t)(colon - p) : strlen(p);
		if (len >= sizeof(parts[n]))
			len = sizeof(parts[n]) - 1;
		memcpy(parts[n], p, len);
		parts[n][len] = 0;
		if (!colon) {
			n++;
			break;
		}
		p = colon + 1;
	}
	char path[80];
	snprintf(path, sizeof(path), "FX\\%s", parts[1]);
	const char* anim = n >= 3 ? parts[2] : NULL;
	const char* anchor = n >= 5 ? parts[4] : parts[1];
	// FlipSettings (an unknown setting keeps Parent)
	int flip = 0;
	if (n >= 4) {
		static const char* const kFlips[] = { "Parent", "InvertParent", "Flip", "NoFlip" };
		for (int i = 0; i < 4; i++)
			if (!strcmp(parts[3], kFlips[i]))
				flip = i;
	}
	Vec3 v = { 0, 0, 0 };
	float ax, ay;
	if ((anchor[0] && anchorByName(animator->set, animatorFrame(animator), anchor, &ax, &ay)) ||
	    anchorByName(animator->set, animatorFrame(animator), "FX", &ax, &ay))
		v = (Vec3){ animatorFlipped ? -ax : ax, 0, -ay }; // To3D().InvertFacing(!flipped)
	v.y += 0.1f;
	SceneObject* o = sceneSpawnByPath(s, path, (Vec3){ spawnPos.x + v.x, spawnPos.y + v.y, spawnPos.z + v.z });
	if (!o)
		return NULL;
	if (anim && anim[0] && o->kind == OBJ_FX)
		fxSetAnimation((FX*)o, anim);
	// (SpawnLinkFX would attach it to the spawner; no animation of the game's uses it.)
	bool flipped = flip == 1 ? !parentFlipped : flip == 2 ? true : flip == 3 ? false : parentFlipped;
	sceneSetObjectFlipped(o, flipped);
	return o;
}

// AttackResultEx.SpawnHitFX: a spark where the boxes overlapped (a blocked spark, or hit particles).
void attackResultSpawnHitFX(Scene* s, const AttackResult* r)
{
	if (!r->valid || rectIsEmpty(r->overlap))
		return;
	const SceneObject* victim = r->victim;
	bool sideways = !(r->normal.x == 0 && r->normal.y == 0 && r->normal.z == 0) && fabsf(r->normal.x) > fabsf(r->normal.y);
	switch (r->result) {
	case RESULT_BLOCKED:
		if (victim) {
			Rect ov = r->overlap;
			if (sideways && r->normal.x < 0)
				ov.x = ov.x + ov.w - 1;
			ov.w = 1;
			ov.y = (int)victim->pos.y - ov.y - ov.h;
			int rx = sceneRandomInt(s, "AttackResultEx.SpawnHitFX", ov.x, ov.x + ov.w);
			int ry = sceneRandomInt(s, "AttackResultEx.SpawnHitFX", ov.y, ov.y + ov.h);
			FX* fx = fxSpawn(s, gSettings.hitVFXPath, (Vec3){ (float)rx, victim->pos.y + 0.1f, (float)ry - 0.1f });
			if (fx) {
				extern bool enemyIsBlockingWithMutagen(const SceneObject* o);
				fxPlay(fx, enemyIsBlockingWithMutagen(victim) ? "Superblocked" : "Hitblocked"); // (Super Shredder's: mutagen)
				if (sideways)
					fx->obj.flipped = r->normal.x > 0;
			}
		}
		return;
	case RESULT_POKE_TRIGGERED:
	case RESULT_POKE_HURT:
		return;
	}
	if (!victim)
		return;
	Rect ov = r->overlap;
	ov.y = (int)victim->pos.y - ov.y - ov.h;
	int rx = sceneRandomInt(s, "AttackResultEx.SpawnHitFX", ov.x, ov.x + ov.w);
	int ry = sceneRandomInt(s, "AttackResultEx.SpawnHitFX", ov.y, ov.y + ov.h);
	Vec3 pos = { (float)rx, victim->pos.y + 0.1f, (float)ry - 0.1f };
	bool heavy = r->damage.valid && r->damage.attack && r->damage.attack->isHeavyHit;
	extern bool playerIsMutationApplied(const struct Player* p);
	if (r->damage.valid && victim->kind == OBJ_PLAYER && playerIsMutationApplied((const struct Player*)victim) &&
	    (r->damage.damageType == DAMAGE_FREEZE || r->damage.damageType == DAMAGE_PARADOX_CRYSTAL_FREEZE)) {
		FX* ice = fxSpawn(s, gSettings.hitstunFrozenVFXPath, (Vec3){ victim->pos.x, victim->pos.y + 0.1f, victim->pos.z });
		if (ice) {
			fxPlay(ice, r->damage.damageType == DAMAGE_PARADOX_CRYSTAL_FREEZE ? "HitstunFrozenCrystalEndVfx" : "HitstunFrozenEndVfx");
			ice->obj.flipped = victim->flipped;
		}
	}
	// Enemy.CanUseKOHitVFX: not FootMotorcycle.
	bool koVFX = victim->kind != OBJ_ENEMY || enemyCanUseKOHitVFX((const struct Enemy*)victim);
	const char* path = koVFX && r->victimHasJustDied ? sceneSelectRandomizedFX(s, &gSettings.particleKOVFXPath)
	                   : heavy            ? sceneSelectRandomizedFX(s, &gSettings.particleHitHeavyVFXPath)
	                                      : sceneSelectRandomizedFX(s, &gSettings.particleHitLightVFXPath);
	SceneObject* o = sceneSpawnByPath(s, path, pos);
	if (o && sideways)
		sceneSetObjectFlipped(o, r->normal.x < 0);
}

// ---- The camera blocks' triggered fade ----

enum { FADED_IN, FADING_IN, FADING_OUT, FADED_OUT }; // (FadeState)

static float clampUnit(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// Init's AddMessageLinks: only an object whose triggered color differs from its own listens
static void fadeInit(TriggeredFade* f, uint8_t own, uint8_t triggered, SceneObject* o, Scene* s)
{
	f->own = own;
	f->triggered = triggered;
	if (own != triggered) {
		sceneLink(s, MSG_CAMBLOCK_ACTIVE_START, o);
		sceneLink(s, MSG_CAMBLOCK_ACTIVE_END, o);
	}
}

// Reset: faded in, its own color
static void fadeReset(TriggeredFade* f, float* alpha)
{
	f->duration = 0;
	f->state = FADED_IN;
	*alpha = f->own / 255.0f;
}

// ProcessMessage: StartTriggeredFade fades out (from wherever a fade in had got to), StopTriggeredFade back in
static void fadeMessage(TriggeredFade* f, int message)
{
	if (message == MSG_CAMBLOCK_ACTIVE_START && f->state != FADED_OUT && f->state != FADING_OUT) {
		float k = 1;
		if (f->duration != 0)
			k = 1 - clampUnit(f->duration / gSettings.stopTriggeredFadeDuration);
		f->duration = gSettings.startTriggeredFadeDuration * k;
		f->state = FADING_OUT;
	} else if (message == MSG_CAMBLOCK_ACTIVE_END && f->state != FADING_IN) {
		float k = 1;
		if (f->duration != 0)
			k = 1 - clampUnit(f->duration / gSettings.startTriggeredFadeDuration);
		f->duration = gSettings.stopTriggeredFadeDuration * k;
		f->state = FADING_IN;
	}
}

// UpdateFade: while it runs, the color lerps (both ways over StopTriggeredFadeDuration, as the game has it)
static void fadeUpdate(TriggeredFade* f, float dt, float* alpha)
{
	if (!(f->duration > 0))
		return;
	f->duration -= dt;
	bool in = f->state == FADING_IN;
	uint8_t from = in ? f->triggered : f->own, to = in ? f->own : f->triggered;
	float step = clampUnit(1 - f->duration / gSettings.stopTriggeredFadeDuration);
	// Color.Lerp: ParisMath.Lerp of the bytes, over 255, into Color(float...) (times 255, truncated)
	float v = (float)((double)((int)to - (int)from) * (double)step + (double)from);
	float a = v / 255.0f * 255.0f;
	*alpha = (float)(uint8_t)(a < 0 ? 0 : a > 255 ? 255 : a) / 255.0f;
	if (f->duration <= 0) {
		f->duration = 0;
		f->state = in ? FADED_IN : FADED_OUT;
	}
}

// ---- BasicAnimatedGameObject ----

static void basicAnimEvent(void* ctx, const Animator* a, const char* event)
{
	BasicAnim* b = ctx;
	// AnimatedGameObject.AnimationMessageReceived (GetSpawnFXPosition is the object's position)
	fxSpawnFromMessage(b->scene, event, b->obj.pos, a, b->obj.flipped, b->obj.flipped);
}

// BasicSurvivalBackgroundObject.UpdateCharacterVisibility: gone (inactive) while a player plays the character it is
// (HideWhenCharacterInScene: Mona Lisa's and Mondo Gecko's cameos)
static void survivalBackgroundVisibility(BasicAnim* b, Scene* s)
{
	const char* who = b->data->hideWhenCharacterInScene;
	if (!b->data->isSurvivalBackground || !who[0] || !b->obj.active)
		return;
	for (int i = 0; i < s->playerCount; i++) {
		const Player* p = s->players[i];
		if (p && p->chr && !strcasecmp(p->chr->name, who)) {
			sceneSetActive(s, &b->obj, false);
			return;
		}
	}
}

// BasicSurvivalBackgroundObject.GetSurvivalAnim: its victory animation while the arena's cleared (the celebration, the
// reward and control panel portals), its defeat one at game over, else its own
static int survivalBackgroundAnim(const BasicAnim* b)
{
	const char* name = b->data->currentAnimation;
	if (gSurvival && b->data->victoryAnimation[0] && survivalIsInVictoryState(gSurvival))
		name = b->data->victoryAnimation;
	else if (gSurvival && b->data->defeatAnimation[0] && survivalIsInGameOverState(gSurvival))
		name = b->data->defeatAnimation;
	int anim = name[0] ? animFind(b->anim.set, name) : -1;
	return anim < 0 ? b->anim.anim : anim;
}

static void basicAnimReset(SceneObject* o, Scene* s)
{
	BasicAnim* b = (BasicAnim*)o;
	// GameObject2d, AnimatedGameObject
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
	if (!b->anim.set) {
		// (No animation set: an animator without data, no frames. Its random frame is still drawn, between 0 and
		// a frame count of 0 less one.)
		o->flipped = b->data->horizontalFlip;
		b->anim.visible = o->startActive && b->data->startVisible;
		fadeReset(&b->fade, &b->alpha); // (and AnimColor its AnimationColor)
		b->scale = 1;
		if (b->data->useRandomFrame)
			sceneRandomInt(s, "BasicAnimatedGameObject.Reset", 0, -1);
		return;
	}
	animatorReset(&b->anim);
	o->flipped = false; // (FaceRightOnStart)
	// BasicAnimatedGameObject.Reset
	bool visible = o->startActive && b->data->startVisible;
	int anim = b->data->currentAnimation[0] ? animFind(b->anim.set, b->data->currentAnimation) : -1;
	if (anim >= 0)
		animatorSetAnim(&b->anim, anim);
	animatorSetFrame(&b->anim, b->data->initialFrame);
	o->flipped = b->data->horizontalFlip;
	b->anim.visible = visible;
	fadeReset(&b->fade, &b->alpha); // (and AnimColor its AnimationColor)
	b->scale = 1; // (Animator.Reset)
	if (b->data->useRandomFrame) {
		int frames = b->anim.set->anims[b->anim.anim].frameCount;
		animatorSetFrame(&b->anim, sceneRandomInt(s, "BasicAnimatedGameObject.Reset", 0, frames - 1));
	}
	// CutsceneTenderizer.Reset
	b->hasAppeared = false;
	b->timeOutsideScreen = 0;
	memset(b->dust, 0, sizeof(b->dust));
	survivalBackgroundVisibility(b, s); // (BasicSurvivalBackgroundObject.Reset)
}

static void basicAnimVisibility(SceneObject* o, Scene* s) { sceneUpdateAnimVisibility(s, o, &((BasicAnim*)o)->anim); }


void basicAnimOnSetActive(BasicAnim* b, bool active)
{
	if (active || !b->dust[0])
		return;
	for (int i = 0; i < 3; i++)
		if (b->dust[i])
			particleFXStopEmitters(b->dust[i]);
	memset(b->dust, 0, sizeof(b->dust));
}

// CutsceneTenderizer.Tick (after BasicAnimatedGameObject's): once it's been on screen, gone half a second after it's
// left it; and on screen, its dust (FX\TenderizerDust at its "Spawn1"-"Spawn3" anchors, following it)
static void cutsceneTenderizerTick(BasicAnim* b, Scene* s, float dt)
{
	SceneObject* o = &b->obj;
	if (o->visibleOnScreen) {
		b->hasAppeared = true;
	} else {
		if (b->hasAppeared)
			b->timeOutsideScreen += dt;
		if (b->timeOutsideScreen >= 0.5f) {
			sceneSetActive(s, o, false);
			return;
		}
	}
	if (!b->hasAppeared || b->dust[0])
		return;
	for (int i = 0; i < 3; i++) {
		// GetSpawnFXPosition (its position), the anchor's offset To3D, InvertFacing(!flipped), a little in front
		Vec3 v = { 0, 0, 0 };
		char name[8];
		snprintf(name, sizeof(name), "Spawn%d", i + 1);
		float ax, ay;
		if (b->anim.set && anchorByName(b->anim.set, animatorFrame(&b->anim), name, &ax, &ay))
			v = (Vec3){ o->flipped ? -ax : ax, 0, -ay };
		v.y += 0.1f;
		SceneObject* d = sceneSpawnByPath(s, "FX\\TenderizerDust", (Vec3){ o->pos.x + v.x, o->pos.y + v.y, o->pos.z + v.z });
		if (!d || d->kind != OBJ_PARTICLEFX)
			continue;
		ParticleFX* p = (ParticleFX*)d;
		p->linkType = 0; // (GetSpawnFXLinkType: the object's position)
		p->linkAttachmentOffset = v;
		particleFXSetLink(p, o);
		particleFXSetFlipped(p, false);
		b->dust[i] = p;
	}
}

static void basicAnimTick(SceneObject* o, Scene* s, float dt)
{
	BasicAnim* b = (BasicAnim*)o;
	if (b->anim.set)
		animatorTick(&b->anim, dt);
	fadeUpdate(&b->fade, dt, &b->alpha); // (BasicAnimatedGameObject.Tick: after the animator's)
	if (!b->anim.set)
		return;
	// TriggerableBasicAnim.Tick: its trigger animation over, back to its own (unless it stays triggered)
	if (b->data->isTriggerable && !b->data->stayTriggered && b->anim.finished &&
	    b->anim.anim == animFind(b->anim.set, b->data->triggerAnimation)) {
		int anim = animFind(b->anim.set, b->data->currentAnimation);
		animatorSetAnim(&b->anim, anim < 0 ? 0 : anim);
	}
	if (b->data->cutsceneTenderizer)
		cutsceneTenderizerTick(b, s, dt);
	if (b->data->isSurvivalBackground) { // BasicSurvivalBackgroundObject.Tick
		int anim = survivalBackgroundAnim(b);
		if (b->anim.anim != anim)
			animatorSetAnim(&b->anim, anim);
		survivalBackgroundVisibility(b, s);
	}
}

// TriggerableBasicAnim.ProcessMessage: a wave starting with it (message 33) plays its trigger animation (the
// freezer door opening for the Foot coming out).
static void basicAnimMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	(void)s;
	(void)sender;
	(void)param;
	BasicAnim* b = (BasicAnim*)o;
	fadeMessage(&b->fade, message);
	if (message == MSG_WAVE_START && b->data->isTriggerable && b->anim.set) {
		int anim = animFind(b->anim.set, b->data->triggerAnimation);
		animatorSetAnim(&b->anim, anim < 0 ? 0 : anim);
	}
}

// (Init's AddMessageLinks again: an object whose triggered color differs from its own)
static void fadeRelink(const TriggeredFade* f, SceneObject* o, Scene* s)
{
	if (f->own != f->triggered) {
		sceneLink(s, MSG_CAMBLOCK_ACTIVE_START, o);
		sceneLink(s, MSG_CAMBLOCK_ACTIVE_END, o);
	}
}

static void basicAnimAddMessageLinks(SceneObject* o, Scene* s) { fadeRelink(&((BasicAnim*)o)->fade, o, s); }

static const ObjectVT basicAnimVT = {
	.addMessageLinks = basicAnimAddMessageLinks,
	.reset = basicAnimReset,
	.tick = basicAnimTick,
	.message = basicAnimMessage,
	.updateVisibility = basicAnimVisibility,
};

void basicAnimInit(BasicAnim* b, const LvlBasicAnim* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(b, 0, sizeof(*b));
	b->obj.vt = &basicAnimVT;
	b->obj.kind = OBJ_BASICANIM;
	b->obj.name = obj->name;
	b->obj.startActive = b->obj.active = obj->startActive;
	b->obj.initialPos = b->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	b->obj.initialized = true;
	b->data = data;
	b->scene = s;
	if (set)
		animatorInit(&b->anim, set);
	b->anim.audible = &b->obj.animAudible;
	b->anim.onEvent = basicAnimEvent;
	b->anim.eventCtx = b;
	sceneAdd(s, &b->obj);
	fadeInit(&b->fade, data->animationColor[3], data->triggeredColor[3], &b->obj, s);
	b->alpha = data->animationColor[3] / 255.0f;
}

// ---- TextureGameObject (with a triggered fade) ----

static void textureReset(SceneObject* o, Scene* s)
{
	TextureObject* t = (TextureObject*)o;
	o->active = o->startActive; // (GameObject2d)
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
	fadeReset(&t->fade, &t->alpha); // (and its color its TextureColor)
}

static void textureTick(SceneObject* o, Scene* s, float dt)
{
	(void)s;
	TextureObject* t = (TextureObject*)o;
	fadeUpdate(&t->fade, dt, &t->alpha);
}

static void textureMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	(void)s;
	(void)sender;
	(void)param;
	fadeMessage(&((TextureObject*)o)->fade, message);
}

static void textureAddMessageLinks(SceneObject* o, Scene* s) { fadeRelink(&((TextureObject*)o)->fade, o, s); }

static const ObjectVT textureVT = {
	.addMessageLinks = textureAddMessageLinks,
	.reset = textureReset,
	.tick = textureTick,
	.message = textureMessage,
};

void textureObjectInit(TextureObject* t, const LvlTexture* data, const LvlObject* obj, Scene* s)
{
	memset(t, 0, sizeof(*t));
	t->obj.vt = &textureVT;
	t->obj.kind = OBJ_TEXTURE;
	t->obj.name = obj->name;
	t->obj.startActive = t->obj.active = obj->startActive;
	t->obj.initialPos = t->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	t->obj.initialized = true;
	t->data = data;
	sceneAdd(s, &t->obj);
	fadeInit(&t->fade, data->textureColor[3], data->triggeredColor[3], &t->obj, s);
	t->alpha = data->textureColor[3] / 255.0f;
}
