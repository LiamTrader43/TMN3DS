#include "cutscene.h"
#include "survival.h"
#include "challenge.h"

#include "exotic.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "character.h"
#include "fx.h"
#include "enemy.h"
#include "player.h"

enum { CP_IDLE, CP_PLAYING, CP_FINISHED };

SceneObject* sceneFindByName(Scene* s, const char* name)
{
	for (int i = 0; i < s->objectCount; i++)
		if (s->objects[i]->name && !strcmp(s->objects[i]->name, name))
			return s->objects[i];
	return NULL;
}

// ---- Easing (Paris.System.Helper.Easing) ----

static float powEaseIn(double s, int power) { return (float)pow(s, power); }
static float powEaseOut(double s, int power)
{
	int k = power % 2 != 0 ? 1 : -1;
	return (float)((double)k * (pow(s - 1.0, power) + (double)k));
}
static float powEaseInOut(double s, int power)
{
	s *= 2.0;
	if (s < 1.0)
		return powEaseIn(s, power) / 2.0f;
	int k = power % 2 != 0 ? 1 : -1;
	return (float)((double)k / 2.0 * (pow(s - 2.0, power) + (double)(k * 2)));
}

static float bounceOut(double p)
{
	if (p < 0.3636363744735718)
		return (float)(121.0 * p * p) / 16.0f;
	if (p < 0.7272727489471436)
		return (float)(9.074999809265137 * p * p - 9.899999618530273 * p + 3.4000000953674316);
	if (p < 0.8999999761581421)
		return (float)(12.066481590270996 * p * p - 19.63545799255371 * p + 8.89806079864502);
	return (float)(10.800000190734863 * p * p - 20.520000457763672 * p + 10.720000267028809);
}

static float easeIn(double p, int type)
{
	switch (type) {
	case EASE_STEP:    return p < 0.5 ? 0.0f : 1.0f;
	case EASE_LINEAR:  return (float)p;
	case EASE_SINE:    return (float)sin(p * 1.5707963705062866 - 1.5707963705062866) + 1.0f;
	case EASE_CUBIC:   return powEaseIn(p, 3);
	case EASE_QUARTIC: return powEaseIn(p, 4);
	case EASE_QUINTIC: return powEaseIn(p, 5);
	case EASE_ELASTIC: return (float)(sin(20.420352248333657 * p) * pow(2.0, 10.0 * (p - 1.0)));
	case EASE_BOUNCE:  return 1.0f - bounceOut(1.0 - p);
	case EASE_BACK:    return (float)(p * p * p - p * sin(p * 3.141592653589793 / 4.0));
	default:           return powEaseIn(p, 2);
	}
}

static float easeOut(double p, int type)
{
	switch (type) {
	case EASE_STEP:    return p < 0.5 ? 0.0f : 1.0f;
	case EASE_LINEAR:  return (float)p;
	case EASE_SINE:    return (float)sin(p * 1.5707963705062866);
	case EASE_CUBIC:   return powEaseOut(p, 3);
	case EASE_QUARTIC: return powEaseOut(p, 4);
	case EASE_QUINTIC: return powEaseOut(p, 5);
	case EASE_ELASTIC: return (float)(sin(-20.420352248333657 * (p + 1.0)) * pow(2.0, -10.0 * p) + 1.0);
	case EASE_BOUNCE:  return bounceOut(p);
	case EASE_BACK: {
		float n = (float)(1.0 - p);
		return (float)(1.0 - ((double)(n * n * n) - (double)n * sin((double)n * 3.141592653589793 / 4.0)));
	}
	default:           return powEaseOut(p, 2);
	}
}

static float easeInOut(double p, int type)
{
	switch (type) {
	case EASE_STEP:    return p < 0.5 ? 0.0f : 1.0f;
	case EASE_LINEAR:  return (float)p;
	case EASE_SINE:    return (float)(sin(p * 3.1415927410125732 - 1.5707963705062866) + 1.0) / 2.0f;
	case EASE_CUBIC:   return powEaseInOut(p, 3);
	case EASE_QUARTIC: return powEaseInOut(p, 4);
	case EASE_QUINTIC: return powEaseInOut(p, 5);
	case EASE_ELASTIC:
		if (p < 0.5)
			return (float)(0.5 * sin(20.420352248333657 * (2.0 * p)) * pow(2.0, 10.0 * (2.0 * p - 1.0)));
		return (float)(0.5 * (sin(-20.420352248333657 * (2.0 * p - 1.0 + 1.0)) * pow(2.0, -10.0 * (2.0 * p - 1.0)) + 2.0));
	case EASE_BOUNCE:
		if (p < 0.5)
			return 0.5f * (1.0f - bounceOut(1.0 - p * 2.0));
		return 0.5f * bounceOut(p * 2.0 - 1.0) + 0.5f;
	case EASE_BACK:
		if (p < 0.5) {
			float n = (float)(2.0 * p);
			return (float)(0.5 * ((double)(n * n * n) - (double)n * sin((double)n * 3.141592653589793 / 4.0)));
		} else {
			float n = (float)(1.0 - (2.0 * p - 1.0));
			return (float)(0.5 * (1.0 - ((double)(n * n * n) - (double)n * sin((double)n * 3.141592653589793 / 4.0))) + 0.5);
		}
	default:           return powEaseInOut(p, 2);
	}
}

// Vector3.EaseTo / EaseInTo / EaseOutTo: each axis (start + (end - start) * eased, in double).
static float easeAxis(float from, float to, double step, int type, int dir)
{
	float e = dir == EASE_IN ? easeIn(step, type) : dir == EASE_OUT ? easeOut(step, type) : easeInOut(step, type);
	return (float)((double)from + ((double)to - (double)from) * (double)e);
}

float cutsceneEase(float from, float to, double step, int type, int dir) { return easeAxis(from, to, step, type, dir); }

// ---- Casts ----

static Player* playerOf(SceneObject* o) { return o && o->kind == OBJ_PLAYER ? (Player*)o : NULL; }
static BasicAnim* basicOf(SceneObject* o) { return o && o->kind == OBJ_BASICANIM ? (BasicAnim*)o : NULL; }
static bool isCharacterObject(const SceneObject* o)
{
	return o && (o->kind == OBJ_PLAYER || o->kind == OBJ_ENEMY || o->kind == OBJ_PROJECTILE || o->kind == OBJ_BREAKABLE);
}

// ICutsceneCastWithAnimator.Animator
static Animator* castAnimator(CutsceneCast* c)
{
	switch (c->data->kind) {
	case CS_CAST_ANIMATION:
		return c->anim.set ? &c->anim : NULL;
	case CS_CAST_GAMEOBJECT:
	case CS_CAST_PLAYER:
		if (basicOf(c->obj))
			return basicOf(c->obj)->anim.set ? &basicOf(c->obj)->anim : NULL;
		if (isCharacterObject(c->obj))
			return &((Character*)c->obj)->anim;
		if (c->obj && c->obj->kind == OBJ_FX)
			return &((FX*)c->obj)->anim;
		if (c->obj && c->obj->kind == OBJ_LEATHERHEAD_TRAP) // (the boss's intro closes the one it comes out of)
			return &((LeatherheadTrap*)c->obj)->anim;
		if (c->obj && c->obj->kind == OBJ_SURVIVAL_PORTAL) // (the final boss's outro opens the dimension portals)
			return &((SurvivalPortal*)c->obj)->anim;
		return NULL;
	default:
		return NULL;
	}
}

// CutsceneCast.CanDoCutsceneActions (a player cast: a living player)
static bool canDoActions(const CutsceneCast* c)
{
	if (c->data->kind == CS_CAST_PLAYER)
		return c->obj && !charIsDead(&((const Player*)c->obj)->c);
	return true;
}

static Vec3 castPosition(const CutscenePlayer* cp, const CutsceneCast* c)
{
	switch (c->data->kind) {
	case CS_CAST_GAMEOBJECT:
	case CS_CAST_PLAYER:
		if (c->obj && c->obj->kind == OBJ_CAMERA) // (the camera's position is its frame's)
			return (Vec3){ cp->scene->camera->x, cp->scene->camera->y, 0 };
		return c->obj ? c->obj->pos : (Vec3){ 0, 0, 0 };
	default:
		return c->pos;
	}
}

static void setCastPosition(const CutscenePlayer* cp, CutsceneCast* c, Vec3 p)
{
	switch (c->data->kind) {
	case CS_CAST_GAMEOBJECT:
	case CS_CAST_PLAYER:
		if (c->obj && c->obj->kind == OBJ_CAMERA)
			cameraSetPosition(cp->scene->camera, p.x, p.y);
		else if (c->obj)
			c->obj->pos = p;
		break;
	default:
		c->pos = p;
		break;
	}
}

static void setCastFlipped(CutsceneCast* c, bool flipped)
{
	if (c->data->kind == CS_CAST_ANIMATION) {
		c->flipped = flipped;
	} else if (c->data->kind == CS_CAST_GAMEOBJECT || c->data->kind == CS_CAST_PLAYER) {
		if (isCharacterObject(c->obj))
			charSetFlipped((Character*)c->obj, flipped);
		else if (c->obj)
			c->obj->flipped = flipped;
	}
}

static void setCastVisible(CutsceneCast* c, bool visible)
{
	c->visible = visible;
	if (c->data->kind == CS_CAST_GAMEOBJECT || c->data->kind == CS_CAST_PLAYER) {
		Animator* a = castAnimator(c); // (AnimatedGameObject.Animator.Visible)
		if (a)
			a->visible = visible;
		if (c->obj && c->obj->kind == OBJ_SURVIVAL_PORTAL) // (its Visible: its animator's, kept apart in this port)
			((SurvivalPortal*)c->obj)->visible = visible;
	}
}

static void setCastAlpha(CutsceneCast* c, float alpha)
{
	c->alpha = alpha;
	if (basicOf(c->obj)) // (Animator.AnimColor's alpha: drawing only)
		basicOf(c->obj)->alpha = alpha;
}

// Player cast: PlayerCast.ResolvePlayer (its PlayerID's player in the scene, 0 = P1)
static void resolvePlayer(CutscenePlayer* cp, CutsceneCast* c)
{
	c->obj = NULL;
	Player* p = scenePlayerById(cp->scene, c->data->playerId);
	if (p && p->c.obj.active)
		c->obj = &p->c.obj;
}

// CutsceneCast.Reset and its classes'
static void resetCast(CutscenePlayer* cp, CutsceneCast* c)
{
	switch (c->data->kind) {
	case CS_CAST_PLAYER:
		c->obj = NULL;
		resolvePlayer(cp, c);
		setCastVisible(c, c->data->startVisible);
		break;
	case CS_CAST_GAMEOBJECT:
		// CutsceneCast.Reset (on the object found last time), then the object again by name
		setCastVisible(c, c->data->startVisible);
		c->offset = (Vec3){ 0, 0, 0 };
		setCastAlpha(c, 1);
		c->obj = sceneFindByName(cp->scene, c->data->objectName);
		break;
	case CS_CAST_ANIMATION:
		setCastVisible(c, c->data->startVisible);
		c->offset = (Vec3){ 0, 0, 0 };
		c->pos = (Vec3){ 0, 0, 0 };
		c->alpha = 1;
		if (c->anim.set) {
			animatorReset(&c->anim);
			animatorSetAnim(&c->anim, animFind(c->anim.set, c->data->startAnimation));
			c->flipped = c->data->startHorizontalFlipped;
		}
		break;
	default:
		setCastVisible(c, c->data->startVisible);
		c->offset = (Vec3){ 0, 0, 0 };
		c->pos = (Vec3){ 0, 0, 0 };
		c->alpha = 1;
		break;
	}
}

// ---- Actions ----

enum { HOP_ANTIC, HOP_JUMP, HOP_PEAK, HOP_FALL, HOP_LAND, HOP_DONE };

// MathHelper.CatmullRom (FNA)
static float catmullRom(float v1, float v2, float v3, float v4, float amount)
{
	double sq = (double)(amount * amount);
	double cu = sq * (double)amount;
	return (float)(0.5 * (2.0 * (double)v2 + (double)((v3 - v1) * amount) +
	                      (2.0 * (double)v1 - 5.0 * (double)v2 + 4.0 * (double)v3 - (double)v4) * sq +
	                      (3.0 * (double)v2 - (double)v1 - 3.0 * (double)v3 + (double)v4) * cu));
}

// SplinePositionTween.Tick: along the curve through start and end, pulled by the control point.
static void hopTick(CutsceneActionState* st, float dt)
{
	st->hopTimer += dt;
	if (st->hopDuration != 0) {
		float t = st->hopTimer / st->hopDuration;
		st->hopProgress = t < 0 ? 0 : t > 1 ? 1 : t;
	} else {
		st->hopProgress = 1;
	}
	Vec3 c = st->hopControl, s = st->start, e = st->end;
	st->hopPos = (Vec3){ catmullRom(c.x, s.x, e.x, c.x, st->hopProgress), catmullRom(c.y, s.y, e.y, c.y, st->hopProgress),
	                     catmullRom(c.z, s.z, e.z, c.z, st->hopProgress) };
}

// ICutsceneCastWithAnimator.Play: a player plays it as its own (Player.CutscenePlayAnimation); others' animators
// switch to it (Animator.Play: no restart if it's already playing).
static void castPlay(CutsceneCast* c, const char* anim)
{
	if (c->data->kind == CS_CAST_PLAYER && playerOf(c->obj)) {
		playerCutscenePlayAnimation(playerOf(c->obj), anim);
		return;
	}
	Animator* an = castAnimator(c);
	if (an)
		animatorSetAnim(an, animFind(an->set, anim));
}

static CutsceneCast* castAt(CutscenePlayer* cp, int i) { return i >= 0 && i < cp->cs->castCount ? &cp->casts[i] : NULL; }

// ColorFade's cast's color: a character's Animator.AnimColor (RGB, kept as 255 - it: drawing only), or NULL (this port
// draws only a character's in a color: the game's one ColorFade is the final boss's outro, on him)
static uint8_t* castShade(CutsceneCast* c)
{
	return c && (c->data->kind == CS_CAST_GAMEOBJECT || c->data->kind == CS_CAST_PLAYER) && isCharacterObject(c->obj)
	           ? ((Character*)c->obj)->animShade : NULL;
}

// An action's kind as it behaves: ColorFade times out as a wait does (its color, castShade's, set around that); the
// level complete action is a PlayAnimation (that also sends the level complete message as it starts)
static int actionKind(const LvlCutsceneAction* a)
{
	return a->kind == CS_COLOR_FADE ? CS_WAIT : a->kind == CS_LEVEL_COMPLETE ? CS_PLAY_ANIMATION
	     : a->kind == CS_SURVIVAL_SPAWN_IN ? CS_HOP : a->kind; // (SurvivalSpawnInCutsceneAction: a Hop)
}

static bool actionIsDone(CutscenePlayer* cp, int i)
{
	const LvlCutsceneAction* a = &cp->actionData[i];
	CutsceneActionState* st = &cp->actions[i];
	CutsceneCast* cast = castAt(cp, a->cast);
	switch (actionKind(a)) {
	case CS_WAIT:
	case CS_EASING_TRANSLATION:
	case CS_ALPHA_FADE:
	case CS_FADE_AMBIENT_COLORS:
	case CS_ZOOM_ANIMATION:
		return st->timer >= a->duration;
	case CS_PLAY_ANIMATION: {
		if (cast && (cast->data->kind == CS_CAST_GAMEOBJECT || cast->data->kind == CS_CAST_PLAYER) &&
		    (!cast->obj || !cast->obj->active))
			return true;
		if (cast && !canDoActions(cast))
			return true;
		Animator* an = cast ? castAnimator(cast) : NULL;
		bool loops = a->loop <= 0 || st->loopCounter >= a->loop;
		if (!an)
			return true;
		return an->finished && loops;
	}
	case CS_SHAKE_CAMERA:
		return cp->scene->shakeTimer > 0; // (GameCamera2d.IsShaking)
	case CS_HOP:
		if (cast && (st->hopProgress < 1 || st->hopPhase != HOP_DONE))
			return !canDoActions(cast);
		return true;
	case CS_PLAY_SFX:
	case CS_PLAY_VOICE_OVER:
	case CS_STOP_MUSIC:
	case CS_PLAY_MUSIC:
		return false; // (kept as the recordings', whose sounds' and music's playing isn't the game's own)
	case CS_CAMERA_FADE:
		return cp->scene->faderState == FADER_FADED_IN || cp->scene->faderState == FADER_FADED_OUT; // !IsFading
	case CS_WAIT_ANIMATION_FINISH: { // (its cast's animator finished; none: done)
		Animator* an = cast ? castAnimator(cast) : NULL;
		return !an || an->finished;
	}
	default:
		return true;
	}
}

static void actionEnd(CutscenePlayer* cp, int i)
{
	const LvlCutsceneAction* a = &cp->actionData[i];
	CutsceneActionState* st = &cp->actions[i];
	CutsceneCast* cast = castAt(cp, a->cast);
	st->started = false;
	if (a->kind == CS_COLOR_FADE) { // (ColorFadeCutsceneAction.End: the target color)
		uint8_t* sh = castShade(cast);
		for (int k = 0; sh && k < 3; k++)
			sh[k] = (uint8_t)(255 - a->targetColor[k]);
	}
	switch (actionKind(a)) {
	case CS_EASING_TRANSLATION:
		if (cast && canDoActions(cast))
			setCastPosition(cp, cast, st->end);
		break;
	case CS_ALPHA_FADE:
		if (cast)
			setCastAlpha(cast, a->fadeOut ? 0.0f : 1.0f);
		break;
	case CS_HOP:
		if (cast && canDoActions(cast))
			setCastPosition(cp, cast, st->end);
		break;
	case CS_CAMERA_FADE:
		if (a->fadeOut)
			sceneFaderStart(cp->scene, 0, a->fadeColor);
		else
			sceneFaderStop(cp->scene, 0, a->fadeColor);
		break;
	default:
		break;
	}
}

// CharacterVORandomizer.GetRandomSoundID(VOs, NeedsToBeAlive): the list's sounds whose character is a player's
// (an active, not KO'd one's if it needs to be alive), one of them at random; played.
static void playVoiceOverFromList(CutscenePlayer* cp, const LvlCutsceneAction* a)
{
	Scene* s = cp->scene;
	const char* sounds[8];
	int count = 0;
	for (int i = 0; i < a->voCount && count < 8; i++) {
		const LvlCutsceneVO* vo = &cp->vos[a->firstVO + i];
		if (!a->needsToBeAlive && s->sessionCharacterCount > 0) {
			// (not needing to be alive: PlayerManager's players, whether they're in the scene yet or not)
			for (int k = 0; k < s->sessionCharacterCount; k++)
				if (s->sessionCharacters[k] && !strcmp(vo->character, s->sessionCharacters[k])) {
					sounds[count++] = vo->sound;
					break;
				}
			continue;
		}
		for (int k = 0; k < s->playerCount; k++) {
			Player* p = s->players[k];
			if (a->needsToBeAlive && (!p->c.obj.active || charIsDead(&p->c)))
				continue;
			if (!strcmp(vo->character, p->pf->internalName)) {
				sounds[count++] = vo->sound; // (every VO the lists name is one of the game's sounds)
				break;
			}
		}
	}
	if (count <= 0)
		return;
	const char* pick = sounds[sceneRandomInt(s, "CharacterVORandomizer.GetRandomSoundID", 0, count - 1)];
	if (gAudioHooks) {
		int id = gAudioHooks->find(pick);
		if (id >= 0)
			gAudioHooks->play(id);
	}
}

static void actionStart(CutscenePlayer* cp, int i)
{
	const LvlCutsceneAction* a = &cp->actionData[i];
	CutsceneActionState* st = &cp->actions[i];
	CutsceneCast* cast = castAt(cp, a->cast);
	Scene* s = cp->scene;
	st->started = true;
	if (a->kind == CS_COLOR_FADE) { // (ColorFadeCutsceneAction.Start: from its cast's color now)
		const uint8_t* sh = castShade(cast);
		for (int k = 0; k < 3; k++)
			st->colorStart[k] = (uint8_t)(255 - (sh ? sh[k] : 0));
	}
	switch (actionKind(a)) {
	case CS_WAIT:
		st->timer = 0;
		break;
	case CS_PLAY_ANIMATION: {
		if (cast && !canDoActions(cast))
			break;
		Animator* an = cast ? castAnimator(cast) : NULL;
		if (an) {
			int num = animFind(an->set, a->anim);
			if (an->anim == (num < 0 ? 0 : num) && num >= 0)
				animatorReplay(an);
			else
				animatorSetAnim(an, num);
		}
		st->loopCounter = 0;
		break;
	}
	case CS_EASING_TRANSLATION:
		if (cast && canDoActions(cast)) {
			st->start = castPosition(cp, cast);
			if (a->targetCast >= 0)
				st->end = castPosition(cp, &cp->casts[a->targetCast]);
			else
				st->end = (Vec3){ a->pos[0], a->pos[1], a->pos[2] };
		}
		st->timer = 0;
		break;
	case CS_TELEPORT:
		if (!cast || !canDoActions(cast))
			break;
		if (a->targetCast >= 0)
			setCastPosition(cp, cast, castPosition(cp, &cp->casts[a->targetCast]));
		else
			setCastPosition(cp, cast, (Vec3){ a->pos[0], a->pos[1], a->pos[2] });
		break;
	case CS_SET_VISIBILITY:
		if (cast)
			setCastVisible(cast, a->flag);
		break;
	case CS_SET_HORIZONTAL_FLIP:
		if (cast && canDoActions(cast))
			setCastFlipped(cast, a->flag);
		break;
	case CS_SPAWN_GAMEOBJECT: { // (SpawnGameObjectCutsceneAction: one of its pool, at its cast or its spot, cast as it)
		Vec3 pos = { a->pos[0], a->pos[1], a->pos[2] };
		if (a->targetCast >= 0)
			pos = castPosition(cp, &cp->casts[a->targetCast]);
		SceneObject* o = sceneSpawnPooled(s, a->pool, pos);
		if (cast && cast->data->kind == CS_CAST_GAMEOBJECT)
			cast->obj = o;
		break;
	}
	case CS_DESPAWN: // (DespawnCutsceneAction: its object gone)
		if (cast && cast->data->kind == CS_CAST_GAMEOBJECT && cast->obj)
			sceneSetActive(s, cast->obj, false);
		break;
	case CS_SET_ACTIVE: // (SetActiveCutsceneAction: its object in play)
		if (cast && cast->data->kind == CS_CAST_GAMEOBJECT && cast->obj && !cast->obj->active)
			sceneSetActive(s, cast->obj, true);
		break;
	case CS_SET_COLLISIONS:
		if (!cast || canDoActions(cast)) {
			if (cast && cast->data->kind == CS_CAST_PLAYER && playerOf(cast->obj))
				playerSetCutsceneCollisions(playerOf(cast->obj), a->flag);
			if (cast && cast->data->kind == CS_CAST_GAMEOBJECT && isCharacterObject(cast->obj))
				charSetBodyEnabled((Character*)cast->obj, s, a->flag);
		}
		break;
	case CS_SPAWN_PLAYER: {
		Vec3 pos = st->overridePos ? st->overrideTarget : (Vec3){ a->pos[0], a->pos[1], a->pos[2] };
		if (a->targetCast >= 0)
			pos = castPosition(cp, &cp->casts[a->targetCast]);
		// SpawnPlayerCutsceneAction: the cast's player (PlayerManager's with its PlayerID), not in the scene yet, comes in
		// there
		if (cast && cast->data->kind == CS_CAST_PLAYER && cast->data->playerId < sceneSessionPlayers(s)) {
			resolvePlayer(cp, cast);
			if (!cast->obj && s->spawnPlayer &&
			    s->spawnPlayer(s, cast->data->playerId, pos, true, s->spawnPlayerCtx)) {
				resolvePlayer(cp, cast);
				sceneBroadcast(s, NULL, MSG_PLAYER_SPAWNED, s->players[s->playerCount - 1]); // (Scene2d.SpawnPlayer)
			}
		}
		break;
	}
	case CS_SHAKE_CAMERA:
		sceneCameraShake(s, a->shake[0], a->shake[1], a->duration);
		break;
	case CS_ALPHA_FADE:
		st->timer = 0;
		if (cast)
			setCastAlpha(cast, a->fadeOut ? 1.0f : 0.0f);
		break;
	case CS_FADE_AMBIENT_COLORS:
		st->timer = 0;
		if (!st->startsSet) {
			memcpy(st->bgStart, a->bgStart, 4);
			memcpy(st->fgStart, a->fgStart, 4);
			st->startsSet = true;
		}
		if (a->bgFromCurrent) {
			// (as the game has it: each start from the other's current color, and kept)
			memcpy(st->fgStart, s->backgroundAmbient, 4);
			memcpy(st->bgStart, s->foregroundAmbient, 4);
		}
		break;
	case CS_PAUSE_ANIMATION: {
		Animator* an = cast ? castAnimator(cast) : NULL;
		if (an)
			an->paused = true;
		break;
	}
	case CS_HOP: {
		st->hopPhase = HOP_JUMP;
		if (cast) {
			st->start = castPosition(cp, cast);
			Animator* an = castAnimator(cast);
			if (canDoActions(cast) && an) {
				const char* names[5] = { a->anticAnim, a->jumpAnim, a->peakAnim, a->fallAnim, a->landAnim };
				for (int k = 0; k < 5; k++)
					st->hopAnims[k] = names[k][0] ? animFind(an->set, names[k]) : -1; // TryGetAnimationByName
				if (st->hopAnims[0] >= 0) {
					st->hopPhase = HOP_ANTIC;
					castPlay(cast, a->anticAnim);
				} else {
					st->hopPhase = HOP_JUMP;
					if (st->hopAnims[1] >= 0)
						castPlay(cast, a->jumpAnim);
				}
			}
			st->end = a->targetCast >= 0 ? castPosition(cp, &cp->casts[a->targetCast])
			        : st->overridePos   ? st->overrideTarget
			                            : (Vec3){ a->pos[0], a->pos[1], a->pos[2] };
		}
		st->hopControl = (Vec3){ st->end.x, st->end.y, st->end.z - a->intensity };
		st->hopTimer = 0;
		st->hopDuration = a->duration;
		hopTick(st, 0);
		break;
	}
	case CS_PLAY_SFX:
		if (gAudioHooks) {
			int id = gAudioHooks->find(a->sound);
			if (id >= 0) {
				if (gAudioHooks->isLooped(id)) {
					if (cp->loopingCount < (int)(sizeof(cp->loopingSounds) / sizeof(cp->loopingSounds[0])))
						cp->loopingSounds[cp->loopingCount++] = id;
				} else {
					gAudioHooks->play(id);
				}
			}
		}
		break;
	case CS_PLAY_VOICE_OVER:
		if (!cast || canDoActions(cast))
			playVoiceOverFromList(cp, a);
		break;
	case CS_STOP_MUSIC:
		if (gAudioHooks)
			gAudioHooks->stopMusic(a->duration > 0 ? a->duration : 0.2f);
		break;
	case CS_PLAY_MUSIC:
		if (gAudioHooks) {
			const char* cur = gAudioHooks->currentMusic();
			if ((!a->introMusic[0] || strcmp(cur, a->introMusic) != 0) && (!a->sound[0] || strcmp(cur, a->sound) != 0))
				gAudioHooks->playMusic(a->sound, a->introMusic, a->loop != 0, false, 1);
		}
		break;
	case CS_CAMERA_FADE:
		if (a->fadeOut)
			sceneFaderStart(s, a->duration, a->fadeColor);
		else
			sceneFaderStop(s, a->duration, a->fadeColor);
		break;
	case CS_REFRESH_PLAYER_CASTS: // (RefreshAllPlayerCastsCutsceneAction: every player cast resolved again)
		for (int k = 0; k < cp->cs->castCount; k++)
			if (cp->casts[k].data->kind == CS_CAST_PLAYER)
				resolvePlayer(cp, &cp->casts[k]);
		break;
	case CS_ZOOM_ANIMATION: { // (its cast's animator's scale, from what it was, over its duration; none: at once)
		st->timer = 0;
		BasicAnim* b = cast ? basicOf(cast->obj) : NULL;
		if (b) {
			if (a->duration > 0)
				st->zoomStart = b->scale;
			else
				b->scale = a->zoom;
		}
		break;
	}
	default:
		break;
	}
	if (a->kind == CS_SURVIVAL_SPAWN_IN && cast && cast->data->kind == CS_CAST_PLAYER && playerOf(cast->obj))
		playerStartSpitOutFlash(playerOf(cast->obj)); // (TintedFlashAnimation.SPITOUTSURVIVALPORTAL)
	if (a->kind == CS_SURVIVAL_GENERATE_PORTALS && gSurvival) // (message 128)
		survivalMessage(gSurvival, 128, 0);
	if (a->kind == CS_LEVEL_COMPLETE) { // (DoLevelCompleteActionCutsceneAction: its animation, then message 74)
		// GameInfo.CreateLevelCompleteInfo picks the award (and its winner) for the message.
		sceneRandomInt(s, "GameInfo.PickAward", 0, 10);
		sceneRandomInt(s, "GameInfo.PickAwardWinner", 0, sceneSessionPlayers(s) - 1); // (PlayerManager's players)
		sceneBroadcast(s, NULL, MSG_LEVEL_COMPLETE, NULL);
		challengesLevelCompleted(s); // (and the stage's challenges)
	}
}

// Color.Lerp (each channel through its int value, as the game's)
static void lerpColor(uint8_t out[4], const uint8_t a[4], const uint8_t b[4], float t)
{
	for (int k = 0; k < 4; k++) {
		float v = (float)a[k] + ((float)b[k] - (float)a[k]) * t;
		float c = v / 255.0f;
		c = c < 0 ? 0 : c > 1 ? 1 : c;
		out[k] = (uint8_t)(c * 255.0f + 0.5f);
	}
}

static void actionTick(CutscenePlayer* cp, int i, float dt)
{
	const LvlCutsceneAction* a = &cp->actionData[i];
	CutsceneActionState* st = &cp->actions[i];
	CutsceneCast* cast = castAt(cp, a->cast);
	if (a->kind == CS_COLOR_FADE && a->duration > 0) { // (ColorFadeCutsceneAction.Tick, before its timer moves on)
		uint8_t* sh = castShade(cast);
		float n = st->timer / a->duration;
		for (int k = 0; sh && k < 3; k++) { // ((int)ParisMath.Lerp((int)start, (int)target, n): in doubles, as a float)
			int v = (int)(float)(((double)a->targetColor[k] - (double)st->colorStart[k]) * (double)n +
			                     (double)st->colorStart[k]);
			sh[k] = (uint8_t)(255 - (v < 0 ? 0 : v > 255 ? 255 : v)); // (Color's constructor clamps)
		}
	}
	switch (actionKind(a)) {
	case CS_WAIT:
		st->timer += dt;
		break;
	case CS_PLAY_ANIMATION: {
		Animator* an = cast ? castAnimator(cast) : NULL;
		if (an && an->finished && a->loop > 0 && st->loopCounter < a->loop) {
			st->loopCounter++;
			animatorReplay(an);
		}
		break;
	}
	case CS_EASING_TRANSLATION:
		st->timer += dt;
		if (cast && canDoActions(cast)) {
			double step = (double)(st->timer / a->duration);
			Vec3 p = { easeAxis(st->start.x, st->end.x, step, a->easeType, a->easeDirection),
			           easeAxis(st->start.y, st->end.y, step, a->easeType, a->easeDirection),
			           easeAxis(st->start.z, st->end.z, step, a->easeType, a->easeDirection) };
			setCastPosition(cp, cast, p);
		}
		break;
	case CS_ALPHA_FADE: {
		st->timer += dt;
		float n = st->timer / a->duration;
		if (cast)
			setCastAlpha(cast, a->fadeOut ? 1.0f - n : n);
		break;
	}
	case CS_ZOOM_ANIMATION: {
		// (ParisMath.Lerp, unclamped: the last tick a hair past its zoom)
		st->timer += dt;
		BasicAnim* b = cast ? basicOf(cast->obj) : NULL;
		if (b)
			b->scale = (float)(((double)a->zoom - (double)st->zoomStart) * (double)(st->timer / a->duration) +
			                   (double)st->zoomStart);
		break;
	}
	case CS_FADE_AMBIENT_COLORS: {
		st->timer += dt;
		float t = a->duration > 0 ? st->timer / a->duration : 1.0f;
		t = t < 0 ? 0 : t > 1 ? 1 : t;
		lerpColor(cp->scene->backgroundAmbient, st->bgStart, a->bgEnd, t);
		lerpColor(cp->scene->foregroundAmbient, st->fgStart, a->fgEnd, t);
		break;
	}
	case CS_HOP: {
		if (!cast || !canDoActions(cast)) {
			if (st->hopProgress < 1)
				st->hopTimer = st->hopDuration; // (Stop)
			st->hopPhase = HOP_DONE;
			return; // (no base Tick)
		}
		Animator* an = castAnimator(cast);
		switch (st->hopPhase) {
		case HOP_ANTIC:
			if (!an || st->hopAnims[0] < 0 || an->anim != st->hopAnims[0] || an->finished) {
				st->hopPhase = HOP_JUMP;
				if (an && st->hopAnims[1] >= 0)
					castPlay(cast, a->jumpAnim);
			}
			break;
		case HOP_JUMP:
			hopTick(st, dt);
			if (!(st->hopProgress >= 0.5f))
				break;
			if (an && st->hopAnims[2] >= 0) {
				st->hopPhase = HOP_PEAK;
				castPlay(cast, a->peakAnim);
				break;
			}
			st->hopPhase = HOP_FALL;
			if (an && st->hopAnims[3] >= 0)
				castPlay(cast, a->fallAnim);
			break;
		case HOP_PEAK:
			hopTick(st, dt);
			if (!an || st->hopAnims[2] < 0 || an->anim != st->hopAnims[2] || an->finished) {
				st->hopPhase = HOP_FALL;
				if (an && st->hopAnims[3] >= 0)
					castPlay(cast, a->fallAnim);
			}
			break;
		case HOP_FALL:
			hopTick(st, dt);
			if (st->hopProgress >= 1.0f) {
				if (an && st->hopAnims[4] >= 0) {
					st->hopPhase = HOP_LAND;
					castPlay(cast, a->landAnim);
				} else {
					st->hopPhase = HOP_DONE;
				}
			}
			break;
		case HOP_LAND:
			if (!an || st->hopAnims[4] < 0 || an->anim != st->hopAnims[4] || an->finished)
				st->hopPhase = HOP_DONE;
			break;
		}
		setCastPosition(cp, cast, st->hopPos);
		break;
	}
	default:
		break;
	}
	// CutsceneAction.Tick: done, it ends
	if (st->started && actionIsDone(cp, i))
		actionEnd(cp, i);
}

// ---- Cutscene ----

static void cutsceneStop(CutscenePlayer* cp, bool sendMessage)
{
	cp->running = false;
	cp->current = -1;
	cp->waitUntilReady = false;
	cp->loopingCount = 0;
	if (sendMessage && cp->canSendCutsceneLock) {
		if (cp->lockOwner)
			sceneStopRequestSpawnerDisabled(cp->scene, &cp->proxy.obj);
		cp->lockOwner = false;
		if (cp->cs->canSendCutsceneUnlockIfLocked)
			sceneBroadcast(cp->scene, NULL, MSG_CUTSCENE_UNLOCK, NULL);
	}
}

static void startNextActions(CutscenePlayer* cp)
{
	if (!cp->running)
		return;
	while (cp->current + 1 < cp->cs->actionCount) {
		cp->current++;
		actionStart(cp, cp->current);
		if (cp->actionData[cp->current].blocking)
			return;
	}
	cutsceneStop(cp, true);
}

// Cutscene.Start(sender)
static void cutsceneStart(CutscenePlayer* cp)
{
	cp->running = true;
	cp->current = -1;
	cp->waitUntilReady = cp->cs->waitUntilPlayersReady;
	for (int i = 0; i < cp->cs->castCount; i++)
		if (cp->casts[i].data->kind == CS_CAST_PLAYER)
			resolvePlayer(cp, &cp->casts[i]);
	if (cp->canSendCutsceneLock) {
		cp->lockOwner = true;
		sceneRequestSpawnerDisabled(cp->scene, &cp->proxy.obj);
		sceneBroadcast(cp->scene, &cp->proxy.obj, MSG_CUTSCENE_LOCK, NULL);
	}
	startNextActions(cp);
}

// Scene2d.IsReadyForCutsceneLock: every player is (ready to start a cutscene, and) on the ground or out of play.
static bool sceneReadyForCutsceneLock(Scene* s)
{
	for (int i = 0; i < s->playerCount; i++)
		if (s->players[i]->c.obj.active && !playerIsReadyForCutsceneLock(s->players[i]))
			return false;
	return true;
}

static void cutsceneTick(CutscenePlayer* cp, float dt)
{
	if (cp->waitUntilReady) {
		if (cp->canSendCutsceneLock && !sceneReadyForCutsceneLock(cp->scene))
			return;
		cp->waitUntilReady = false;
	}
	for (int i = 0; i < cp->cs->castCount; i++) {
		CutsceneCast* c = &cp->casts[i];
		if (c->data->kind == CS_CAST_ANIMATION && c->visible && c->anim.set)
			animatorTick(&c->anim, dt);
	}
	for (int i = 0; i < cp->cs->actionCount; i++)
		if (cp->actions[i].started)
			actionTick(cp, i, dt);
	for (int i = 0; i < cp->loopingCount && gAudioHooks; i++)
		gAudioHooks->play(cp->loopingSounds[i]);
	if (cp->running && cp->current >= 0 && actionIsDone(cp, cp->current))
		startNextActions(cp);
}

static bool cutsceneIsDone(const CutscenePlayer* cp) { return !cp->running; }

static void cutsceneReset(CutscenePlayer* cp)
{
	for (int i = 0; i < cp->cs->actionCount; i++)
		cp->actions[i].started = false;
	for (int i = 0; i < cp->cs->castCount; i++)
		resetCast(cp, &cp->casts[i]);
	cutsceneStop(cp, false);
	cp->lockOwner = false;
}

// ---- CutscenePlayer ----

static void changeState(CutscenePlayer* cp, int state)
{
	cp->state = state;
	cp->proxy.blocking = state != CP_FINISHED; // IsBlockingWaveCompletion
	if (state == CP_PLAYING) {
		cutsceneStart(cp);
		cp->time = 0;
	}
}

static void cpReset(SceneObject* o, Scene* s)
{
	CutscenePlayer* cp = (CutscenePlayer*)o;
	(void)s;
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
	// ApplyLockIfLevelStartCutscene: a level start cutscene keeps the players from spawning (it brings them in)
	if (o->startActive && cp->data->canSendCutsceneLock)
		sceneRequestSpawnerDisabled(s, o);
	cp->canSendCutsceneLock = cp->data->canSendCutsceneLock;
	cutsceneReset(cp);
	cp->time = 0;
	if (cp->data->startOnReset && o->startActive)
		changeState(cp, CP_PLAYING);
	else {
		cp->state = CP_IDLE; // (SetState: no constructor)
		cp->proxy.blocking = true;
	}
}

static void cpTick(SceneObject* o, Scene* s, float dt)
{
	CutscenePlayer* cp = (CutscenePlayer*)o;
	(void)s;
	switch (cp->state) {
	case CP_IDLE:
		// (the audio is always ready here)
		cp->time = 0;
		changeState(cp, CP_PLAYING);
		break;
	case CP_PLAYING:
		if (cutsceneIsDone(cp)) {
			changeState(cp, CP_FINISHED);
			break;
		}
		cutsceneTick(cp, dt);
		cp->time += dt;
		break;
	default:
		break;
	}
}

static const ObjectVT cutscenePlayerVT = {
	.reset = cpReset,
	.tick = cpTick,
};

void cutscenePlayerInit(CutscenePlayer* cp, const LvlCutscenePlayer* data, const CutsceneLibrary* lib, const LvlObject* obj,
                        CutsceneSetLoader loadSet, Scene* s)
{
	memset(cp, 0, sizeof(*cp));
	cp->proxy.obj.vt = &cutscenePlayerVT;
	cp->proxy.obj.kind = OBJ_CUTSCENE;
	cp->proxy.obj.name = obj->name;
	cp->proxy.obj.startActive = cp->proxy.obj.active = obj->startActive;
	cp->proxy.obj.initialPos = cp->proxy.obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	cp->proxy.obj.initialized = true;
	cp->proxy.isWaveObject = true;
	cp->proxy.blocking = true;
	cp->data = data;
	cp->cs = &lib->cutscenes[data->cutscene];
	cp->castData = lib->casts + cp->cs->firstCast;
	cp->actionData = lib->actions + cp->cs->firstAction;
	cp->vos = lib->vos;
	cp->scene = s;
	cp->current = -1;
	cp->casts = calloc(cp->cs->castCount ? cp->cs->castCount : 1, sizeof(CutsceneCast));
	cp->actions = calloc(cp->cs->actionCount ? cp->cs->actionCount : 1, sizeof(CutsceneActionState));
	for (int i = 0; i < cp->cs->castCount; i++) {
		CutsceneCast* c = &cp->casts[i];
		c->data = &cp->castData[i];
		c->alpha = 1;
		if (c->data->kind == CS_CAST_ANIMATION && loadSet) {
			const AnimSet* set = loadSet(c->data->animSet);
			if (set)
				animatorInit(&c->anim, set);
		}
	}
	sceneAdd(s, &cp->proxy.obj);
}

void cutscenePlayerFree(CutscenePlayer* cp)
{
	for (int i = 0; i < cp->loopingCount && gAudioHooks; i++)
		gAudioHooks->stop(cp->loopingSounds[i], false);
	cp->loopingCount = 0;
	free(cp->casts);
	free(cp->actions);
	cp->casts = NULL;
	cp->actions = NULL;
}

void cutscenePlayerResolve(CutscenePlayer* cp)
{
	cutsceneReset(cp); // (Cutscene.Init ends with a Reset)
}

bool cutscenePlayerIsPlaying(const CutscenePlayer* cp) { return cp->state == CP_PLAYING && !cutsceneIsDone(cp); }
bool cutscenePlayerIsDone(const CutscenePlayer* cp) { return cp->state == CP_FINISHED; }

void cutscenePlayerStart(CutscenePlayer* cp)
{
	if (cp->cs)
		changeState(cp, CP_PLAYING);
}

SceneObject* cutsceneDetectLock(Scene* s)
{
	for (int i = 0; i < s->objectCount; i++) {
		ObjectKind kind = sceneKindAt(s, i);
		if (kind != OBJ_ENEMY && kind != OBJ_CUTSCENE)
			continue;
		SceneObject* o = s->objects[i];
		if (kind == OBJ_ENEMY) { // (the Tenderizer's intro is one too)
			if (o->active && enemyIsCutsceneController((const Enemy*)o) && enemyIsPlayingCutscene((const Enemy*)o) &&
			    enemyCanSendCutsceneLock((const Enemy*)o))
				return o;
			continue;
		}
		CutscenePlayer* cp = (CutscenePlayer*)o;
		if (o->active && cutscenePlayerIsPlaying(cp) && cp->data->canSendCutsceneLock)
			return o;
	}
	return NULL;
}
