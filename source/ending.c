#include "ending.h"

#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "audio.h"
#include "cutscene.h"
#include "data.h"

#define MAX_CASTS   16
#define MAX_ACTIONS 48
#define MAX_SETS    4
#define HUD_W       480
#define HUD_H       270
#define SCREEN_W    400
#define SCREEN_H    240

enum { A_MUSIC, A_SFX, A_FOLLOW, A_TELEPORT, A_EASE, A_FADE, A_WAIT };
enum { FADED_IN, FADING_IN, FADING_OUT, FADED_OUT }; // (FadeFX.Fadestate)

typedef struct {
	char    path[96];
	AnimSet data, view;
	bool    ok;
} EndingSet;

typedef struct {
	int      set;       // its EndingSet (-1: none)
	Animator anim;
	float    x, y;      // Position
	bool     visible;
	int      follow;    // the cast it follows (-1: none)
} Cast;

typedef struct {
	int   kind, cast;
	bool  blocking;
	char  text[64], text2[48]; // music: song, intro; sfx: sound
	float x, y, duration;
	int   value, easeType, easeDir; // music: loop; follow: the cast; fade: 1 out, 0 in
	// state
	bool  started;
	float timer, startX, startY;
	int   sound;
} Action;

struct Ending {
	EndingSet sets[MAX_SETS];
	int       setCount;
	Cast      casts[MAX_CASTS];
	int       castCount;
	Action    actions[MAX_ACTIONS];
	int       actionCount;
	int       current;  // the action the cutscene waits on (its enumerator's)
	bool      running;
	int       fadeState;
	float     fadeTimer, fadeDuration;
};

static int loadSet(Ending* e, const char* path)
{
	for (int i = 0; i < e->setCount; i++)
		if (!strcmp(e->sets[i].path, path))
			return e->sets[i].ok ? i : -1;
	if (e->setCount >= MAX_SETS)
		return -1;
	EndingSet* s = &e->sets[e->setCount];
	snprintf(s->path, sizeof(s->path), "%s", path);
	size_t size;
	void* blob = dataReadFile(path, &size);
	s->ok = blob && animDataParse(&s->data, blob, size) && animLoadSheets(&s->view, &s->data, 0);
	return s->ok ? e->setCount++ : (e->setCount++, -1);
}

// One line of cutscene/<Name>.txt, split at its tabs.
static int split(char* line, char** f, int max)
{
	int n = 0;
	f[n++] = line;
	for (char* p = line; *p && n < max; p++)
		if (*p == '\t') {
			*p = 0;
			f[n++] = p + 1;
		}
	return n;
}

static void startNextActions(Ending* e);

Ending* endingCreate(const char* name)
{
	char path[96];
	snprintf(path, sizeof(path), "cutscene/%s.txt", name);
	size_t size;
	char* text = dataReadFile(path, &size);
	if (!text)
		return NULL;
	char* t = realloc(text, size + 1);
	if (!t) {
		free(text);
		return NULL;
	}
	t[size] = 0;
	Ending* e = calloc(1, sizeof(Ending));
	if (!e) {
		free(t);
		return NULL;
	}
	for (char* line = strtok(t, "\n"); line; line = strtok(NULL, "\n")) {
		char* f[12];
		int n = split(line, f, 12);
		if (!strcmp(f[0], "cast") && n >= 7 && e->castCount < MAX_CASTS) {
			Cast* c = &e->casts[e->castCount++];
			c->set = loadSet(e, f[2]);
			c->x = (float)atof(f[4]);
			c->y = (float)atof(f[5]);
			c->visible = atoi(f[6]) != 0;
			c->follow = -1;
			if (c->set >= 0) {
				EndingSet* s = &e->sets[c->set];
				animatorInit(&c->anim, &s->data);
				int a = f[3][0] ? animFind(&s->data, f[3]) : 0;
				if (a >= 0) {
					animatorSetAnim(&c->anim, a);
					animLoadAnimSheets(&s->view, a);
				}
			}
			continue;
		}
		if (n < 3 || e->actionCount >= MAX_ACTIONS)
			continue;
		Action* a = &e->actions[e->actionCount];
		a->cast = atoi(f[1]);
		a->blocking = atoi(f[2]) != 0;
		if (!strcmp(f[0], "music") && n >= 6) {
			a->kind = A_MUSIC;
			snprintf(a->text, sizeof(a->text), "%s", f[3]);
			snprintf(a->text2, sizeof(a->text2), "%s", f[4]);
			a->value = atoi(f[5]);
		} else if (!strcmp(f[0], "sfx") && n >= 4) {
			a->kind = A_SFX;
			snprintf(a->text, sizeof(a->text), "%s", f[3]);
		} else if (!strcmp(f[0], "follow") && n >= 4) {
			a->kind = A_FOLLOW;
			a->value = atoi(f[3]);
		} else if (!strcmp(f[0], "teleport") && n >= 5) {
			a->kind = A_TELEPORT;
			a->x = (float)atof(f[3]);
			a->y = (float)atof(f[4]);
		} else if (!strcmp(f[0], "ease") && n >= 8) {
			a->kind = A_EASE;
			a->x = (float)atof(f[3]);
			a->y = (float)atof(f[4]);
			a->duration = (float)atof(f[5]);
			a->easeType = atoi(f[6]);
			a->easeDir = atoi(f[7]);
		} else if (!strcmp(f[0], "fade") && n >= 5) {
			a->kind = A_FADE;
			a->value = !strcmp(f[3], "out");
			a->duration = (float)atof(f[4]);
		} else if (!strcmp(f[0], "wait") && n >= 4) {
			a->kind = A_WAIT;
			a->duration = (float)atof(f[3]);
		} else {
			continue;
		}
		e->actionCount++;
	}
	free(t);
	// Cutscene.Start (its player's fade: faded in)
	e->fadeState = FADED_IN;
	e->running = true;
	e->current = -1;
	startNextActions(e);
	return e;
}

void endingDestroy(Ending* e)
{
	if (!e)
		return;
	for (int i = 0; i < e->setCount; i++)
		if (e->sets[i].ok) {
			animFreeSheets(&e->sets[i].view);
			animDataFree(&e->sets[i].data);
		}
	free(e);
}

static Cast* castOf(Ending* e, const Action* a) { return a->cast >= 0 && a->cast < e->castCount ? &e->casts[a->cast] : NULL; }

static void actionStart(Ending* e, Action* a)
{
	Cast* c = castOf(e, a);
	a->started = true;
	a->timer = 0;
	switch (a->kind) {
	case A_MUSIC: // PlayMusicCutsceneAction: unless it's on already
		if (strcmp(audioCurrentMusic(), a->text) != 0 && (!a->text2[0] || strcmp(audioCurrentMusic(), a->text2) != 0))
			audioPlayMusic(a->text, a->text2, a->value != 0, false, 1);
		break;
	case A_SFX:
		a->sound = audioFind(a->text);
		if (a->sound >= 0)
			audioPlay(a->sound, -1);
		break;
	case A_FOLLOW:
		if (c)
			c->follow = a->value;
		break;
	case A_TELEPORT:
		if (c) {
			c->x = a->x;
			c->y = a->y;
		}
		break;
	case A_EASE:
		if (c) {
			a->startX = c->x;
			a->startY = c->y;
		}
		break;
	case A_FADE: // ScreenFadeCutsceneAction: StopFade (in) / StartFade (out)
		if (a->duration > 0) {
			e->fadeState = a->value ? FADING_OUT : FADING_IN;
			e->fadeDuration = e->fadeTimer = a->duration;
		} else {
			e->fadeState = a->value ? FADED_OUT : FADED_IN;
		}
		break;
	default:
		break;
	}
}

static bool fading(const Ending* e) { return e->fadeState == FADING_IN || e->fadeState == FADING_OUT; }

static bool actionDone(const Ending* e, const Action* a)
{
	switch (a->kind) {
	case A_SFX: return a->started && !audioIsPlaying(a->sound);
	case A_EASE:
	case A_WAIT: return a->timer >= a->duration;
	case A_FADE: return !fading(e);
	default: return true;
	}
}

static void actionEnd(Ending* e, Action* a)
{
	Cast* c = castOf(e, a);
	a->started = false;
	if (a->kind == A_EASE && c) {
		c->x = a->x;
		c->y = a->y;
	} else if (a->kind == A_FADE) {
		e->fadeState = a->value ? FADED_OUT : FADED_IN;
	}
}

static void startNextActions(Ending* e)
{
	if (!e->running)
		return;
	while (e->current + 1 < e->actionCount) {
		e->current++;
		actionStart(e, &e->actions[e->current]);
		if (e->actions[e->current].blocking)
			return;
	}
	e->running = false; // (the enumerator's end: Stop)
	e->current = -1;
}

void endingTick(Ending* e, float dt)
{
	if (!e)
		return;
	// The player's FadeFX
	if (fading(e)) {
		e->fadeTimer -= dt;
		if (e->fadeTimer <= 0)
			e->fadeState = e->fadeState == FADING_IN ? FADED_IN : FADED_OUT;
	}
	if (!e->running)
		return;
	// Cutscene.Tick: the casts, the started actions (each ending once done), the casts following others
	for (int i = 0; i < e->castCount; i++)
		if (e->casts[i].visible && e->casts[i].set >= 0)
			animatorTick(&e->casts[i].anim, dt);
	for (int i = 0; i < e->actionCount; i++) {
		Action* a = &e->actions[i];
		if (!a->started)
			continue;
		if (a->kind == A_EASE || a->kind == A_WAIT)
			a->timer += dt;
		Cast* c = castOf(e, a);
		if (a->kind == A_EASE && c && a->duration > 0) {
			double step = (double)(a->timer / a->duration);
			c->x = cutsceneEase(a->startX, a->x, step, a->easeType, a->easeDir);
			c->y = cutsceneEase(a->startY, a->y, step, a->easeType, a->easeDir);
		}
		if (actionDone(e, a))
			actionEnd(e, a);
	}
	for (int i = 0; i < e->castCount; i++)
		if (e->casts[i].follow >= 0 && e->casts[i].follow < e->castCount) {
			e->casts[i].x = e->casts[e->casts[i].follow].x;
			e->casts[i].y = e->casts[e->casts[i].follow].y;
		}
	if (e->current >= 0 && actionDone(e, &e->actions[e->current]))
		startNextActions(e);
}

bool endingIsDone(const Ending* e) { return !e || !e->running; }

void endingDraw(const Ending* e)
{
	if (!e)
		return;
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	C2D_DrawRectSolid(0, 0, 1, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, 255));
	for (int i = 0; i < e->castCount; i++) {
		const Cast* c = &e->casts[i];
		if (!c->visible || c->set < 0)
			continue;
		animDrawFrame(&e->sets[c->set].view, 0, animatorFrame(&c->anim), floorf(ox + c->x), floorf(oy + c->y), 1,
		              false);
	}
	// FadeFX.CurrentFadeIntensity
	float k = e->fadeState == FADED_OUT ? 1 : e->fadeState == FADING_OUT ? 1 - e->fadeTimer / e->fadeDuration
	        : e->fadeState == FADING_IN ? e->fadeTimer / e->fadeDuration : 0;
	k = k < 0 ? 0 : k > 1 ? 1 : k;
	if (k > 0)
		C2D_DrawRectSolid(0, 0, 1, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, (u8)(255 * k)));
}
