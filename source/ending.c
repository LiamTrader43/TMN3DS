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
#include "font.h"
#include "dialog.h"

#define MAX_CASTS   32  // (SurvivalStoryIntro has 25)
#define MAX_ACTIONS 128 // (SurvivalStoryIntro has 115)
#define MAX_SETS    8
#define MAX_FONTS   2
#define HUD_W       480
#define HUD_H       270
#define SCREEN_W    400
#define SCREEN_H    240

enum { A_MUSIC, A_SFX, A_FOLLOW, A_TELEPORT, A_EASE, A_FADE, A_WAIT, A_VISIBLE, A_ANIM, A_ALPHA, A_SHAKE, A_DIALOG };
enum { FADED_IN, FADING_IN, FADING_OUT, FADED_OUT }; // (FadeFX.Fadestate)

typedef struct {
	char    path[96];
	AnimSet data, view;
	bool    ok;
} EndingSet;

typedef struct {
	char     name[32];
	GameFont font;
} EndingFont;

// A DialogCutsceneCast: its Dialog, and how it draws its text
typedef struct {
	Dialog d;
	int    font;                       // its EndingFont (-1: none)
	bool   center;
	u32    textColor, shadowColor;
	float  shadowX, shadowY;
} TextBox;

typedef struct {
	int      set;       // its EndingSet (-1: none)
	Animator anim;
	float    x, y;      // Position
	bool     visible;
	int      follow;    // the cast it follows (-1: none)
	float    alpha;     // Alpha (Animator.AnimColor's)
	TextBox* dialog;    // a DialogCutsceneCast's (NULL: an AnimationCutsceneCast)
} Cast;

typedef struct {
	int   kind, cast;
	bool  blocking;
	char  text[64], text2[48]; // music: song, intro; sfx: sound; anim: its name
	char* longText;            // dialog: its text (UTF-8)
	float x, y, duration;
	float x2, y2, shakeTime;   // shake: the max shake (x, y the min)
	int   value, easeType, easeDir; // music: loop; follow: the cast; fade: 1 out, 0 in; visible: 1/0; anim: loop count
	// state
	bool  started;
	float timer, startX, startY, shakeTimer;
	int   sound, loopCounter;
} Action;

struct Ending {
	EndingSet  sets[MAX_SETS];
	int        setCount;
	EndingFont fonts[MAX_FONTS];
	int        fontCount;
	Cast       casts[MAX_CASTS];
	int        castCount;
	Action     actions[MAX_ACTIONS];
	int        actionCount;
	int        current;  // the action the cutscene waits on (its enumerator's)
	bool       running;
	bool       waiting;  // CutscenePlayer's StateWaiting: the cutscene starts at its first tick
	bool       done;     // CutscenePlayer's done (StateFinished): the tick after its last action ended
	int        fadeState;
	float      fadeTimer, fadeDuration;
	float      renderOffsetX, renderOffsetY; // Cutscene.RenderOffset (a shake's)
	char       skipPrompt[64];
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

static int loadFont(Ending* e, const char* name)
{
	for (int i = 0; i < e->fontCount; i++)
		if (!strcmp(e->fonts[i].name, name))
			return e->fonts[i].font.ok ? i : -1;
	if (e->fontCount >= MAX_FONTS)
		return -1;
	EndingFont* f = &e->fonts[e->fontCount];
	snprintf(f->name, sizeof(f->name), "%s", name);
	fontLoad(&f->font, name);
	return f->font.ok ? e->fontCount++ : (e->fontCount++, -1);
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

// The packer's "\n" back to line breaks
static void unescape(char* s)
{
	char* o = s;
	for (; *s; s++) {
		if (s[0] == '\\' && s[1] == 'n') {
			*o++ = '\n';
			s++;
		} else {
			*o++ = *s;
		}
	}
	*o = 0;
}

static u32 hexColor(const char* s)
{
	unsigned long v = strtoul(s, NULL, 16); // RRGGBBAA
	return C2D_Color32((v >> 24) & 0xFF, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

// Renderer.MeasureString's width, whole pixels (DialogMeasure)
static int measure(void* ctx, const uint32_t* s, int n)
{
	const GameFont* f = ctx;
	if (!f || n <= 0)
		return 0;
	char buf[DIALOG_MAX_TEXT * 4 + 1];
	dialogUtf8Encode(s, n, buf, sizeof(buf));
	return (int)fontMeasureWidth(f, buf);
}

static const GameFont* textBoxFont(const Ending* e, const TextBox* t) { return t->font >= 0 ? &e->fonts[t->font].font : NULL; }

// Dialog.Render: the box's lines so far (the line being typed up to its letter), each centered on the text width
static void dialogDraw(const Ending* e, const Cast* c, float ox, float oy)
{
	const TextBox* tb = c->dialog;
	const Dialog* d = &tb->d;
	const GameFont* f = textBoxFont(e, tb);
	if (d->done || !f)
		return;
	float vx = c->x + d->textOffsetX, vy = c->y + d->textOffsetY;
	if (d->lineCount <= 0)
		return;
	if (tb->center)
		vx += ceilf(d->textWidth / 2.0f);
	for (int i = 0; i < d->linesPerBox && i <= d->currentLine; i++) {
		int n3 = d->linesPerBox * d->currentBlock + i;
		if (n3 >= d->lineCount)
			break;
		int n = 0;
		if (i == d->currentLine && !d->waitForNext) {
			if (d->currentLetter > 0)
				n = d->currentLetter + 1 < d->lineLength[n3] ? d->currentLetter + 1 : d->lineLength[n3];
		} else {
			n = d->lineLength[n3];
		}
		float zx = 0;
		if (tb->center)
			zx = -floorf((float)measure((void*)f, &d->lines[d->lineStart[n3]], d->lineLength[n3]) / 2.0f);
		char buf[DIALOG_MAX_TEXT * 4 + 1];
		dialogUtf8Encode(&d->lines[d->lineStart[n3]], n, buf, sizeof(buf));
		if (tb->shadowX != 0 || tb->shadowY != 0)
			fontDraw(f, buf, roundf(ox + vx + zx + tb->shadowX), roundf(oy + vy + tb->shadowY), 1, tb->shadowColor, 0, 1);
		fontDraw(f, buf, roundf(ox + vx + zx), roundf(oy + vy), 1, tb->textColor, 0, 1);
		vx += d->lineOffsetX;
		vy += d->lineOffsetY;
	}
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
		char* f[20];
		int n = split(line, f, 20);
		if (!strcmp(f[0], "skip") && n >= 2) {
			snprintf(e->skipPrompt, sizeof(e->skipPrompt), "%s", f[1]);
			continue;
		}
		if (!strcmp(f[0], "cast") && n >= 7 && e->castCount < MAX_CASTS) {
			Cast* c = &e->casts[e->castCount++];
			c->set = loadSet(e, f[2]);
			c->x = (float)atof(f[4]);
			c->y = (float)atof(f[5]);
			c->visible = atoi(f[6]) != 0;
			c->follow = -1;
			c->alpha = 1;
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
		if (!strcmp(f[0], "dialogcast") && n >= 18 && e->castCount < MAX_CASTS) {
			Cast* c = &e->casts[e->castCount++];
			c->set = -1;
			c->follow = -1;
			c->alpha = 1;
			c->dialog = calloc(1, sizeof(TextBox));
			if (!c->dialog) {
				e->castCount--;
				continue;
			}
			TextBox* tb = c->dialog;
			Dialog* d = &tb->d;
			d->boxW = (float)atof(f[2]);
			d->boxH = (float)atof(f[3]);
			d->textOffsetX = (float)atof(f[4]);
			d->textOffsetY = (float)atof(f[5]);
			d->lineOffsetX = (float)atof(f[6]);
			d->lineOffsetY = (float)atof(f[7]);
			tb->center = atoi(f[8]) != 0;
			tb->font = loadFont(e, f[9]);
			d->textSpeed = (float)atof(f[10]);
			tb->textColor = hexColor(f[11]);
			tb->shadowX = (float)atof(f[12]);
			tb->shadowY = (float)atof(f[13]);
			tb->shadowColor = hexColor(f[14]);
			c->x = (float)atof(f[15]);
			c->y = (float)atof(f[16]);
			c->visible = atoi(f[17]) != 0;
			d->done = true;
			dialogUpdateTextWidth(d);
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
		} else if (!strcmp(f[0], "visible") && n >= 4) {
			a->kind = A_VISIBLE;
			a->value = atoi(f[3]);
		} else if (!strcmp(f[0], "anim") && n >= 5) {
			a->kind = A_ANIM;
			snprintf(a->text, sizeof(a->text), "%s", f[3]);
			a->value = atoi(f[4]);
		} else if (!strcmp(f[0], "alpha") && n >= 4) {
			a->kind = A_ALPHA;
			a->x = (float)atof(f[3]);
		} else if (!strcmp(f[0], "shake") && n >= 9) {
			a->kind = A_SHAKE;
			a->x = (float)atof(f[3]);
			a->y = (float)atof(f[4]);
			a->x2 = (float)atof(f[5]);
			a->y2 = (float)atof(f[6]);
			a->shakeTime = (float)atof(f[7]);
			a->duration = (float)atof(f[8]);
		} else if (!strcmp(f[0], "dialog") && n >= 5) {
			a->kind = A_DIALOG;
			a->duration = (float)atof(f[3]);
			unescape(f[4]);
			a->longText = strdup(f[4]);
		} else {
			continue;
		}
		e->actionCount++;
	}
	free(t);
	// (the animations the actions play: their sheets now, on the black screen)
	for (int i = 0; i < e->actionCount; i++) {
		const Action* a = &e->actions[i];
		const Cast* c = a->cast >= 0 && a->cast < e->castCount ? &e->casts[a->cast] : NULL;
		if (a->kind == A_ANIM && c && c->set >= 0) {
			int k = animFind(&e->sets[c->set].data, a->text);
			if (k >= 0)
				animLoadAnimSheets(&e->sets[c->set].view, k);
		}
	}
	// (CutscenePlayer.Reset, StartOnReset off: waiting; its fade faded in)
	e->fadeState = FADED_IN;
	e->waiting = true;
	e->current = -1;
	return e;
}

bool endingPreload(Ending* e)
{
	bool ok = true;
	for (int i = 0; e && i < e->setCount; i++)
		if (e->sets[i].ok && !animLoadAllSheets(&e->sets[i].view))
			ok = false;
	return ok;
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
	for (int i = 0; i < e->fontCount; i++)
		fontFree(&e->fonts[i].font);
	for (int i = 0; i < e->castCount; i++)
		free(e->casts[i].dialog);
	for (int i = 0; i < e->actionCount; i++)
		free(e->actions[i].longText);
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
	case A_VISIBLE: // SetVisibilityCutsceneAction
		if (c)
			c->visible = a->value != 0;
		break;
	case A_ANIM: // PlayAnimationCutsceneAction: replayed if it's on already
		if (c && c->set >= 0) {
			int num = animFind(&e->sets[c->set].data, a->text);
			if (c->anim.anim == (num < 0 ? 0 : num) && num >= 0)
				animatorReplay(&c->anim);
			else
				animatorSetAnim(&c->anim, num);
		}
		a->loopCounter = 0;
		break;
	case A_ALPHA: // SetAlphaCutsceneAction
		if (c)
			c->alpha = a->x;
		break;
	case A_SHAKE:
		a->shakeTimer = a->shakeTime;
		break;
	case A_DIALOG: // DialogAction
		if (c && c->dialog)
			dialogPlay(&c->dialog->d, a->longText ? a->longText : "", a->duration, measure, (void*)textBoxFont(e, c->dialog));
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
	case A_WAIT:
	case A_SHAKE:
	case A_DIALOG: return a->timer >= a->duration;
	case A_FADE: return !fading(e);
	case A_ANIM: {
		const Cast* c = a->cast >= 0 && a->cast < e->castCount ? &e->casts[a->cast] : NULL;
		if (!c || c->set < 0)
			return true;
		return c->anim.finished && (a->value <= 0 || a->loopCounter >= a->value);
	}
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
	} else if (a->kind == A_SHAKE) {
		e->renderOffsetX = e->renderOffsetY = 0;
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
	if (e->waiting) { // (StateWaiting's tick: Start; StatePlaying's constructor: Cutscene.Start, its first actions)
		e->waiting = false;
		e->running = true;
		e->current = -1;
		startNextActions(e);
		return;
	}
	if (!e->running) { // (StatePlaying's tick: Cutscene.IsDone, StateFinished)
		e->done = true;
		return;
	}
	// Cutscene.Tick: the casts, the started actions (each ending once done), the casts following others
	for (int i = 0; i < e->castCount; i++) {
		Cast* c = &e->casts[i];
		if (!c->visible)
			continue;
		if (c->dialog)
			dialogTick(&c->dialog->d, dt);
		else if (c->set >= 0)
			animatorTick(&c->anim, dt);
	}
	for (int i = 0; i < e->actionCount; i++) {
		Action* a = &e->actions[i];
		if (!a->started)
			continue;
		Cast* c = castOf(e, a);
		if (a->kind == A_EASE || a->kind == A_WAIT || a->kind == A_DIALOG)
			a->timer += dt;
		if (a->kind == A_EASE && c && a->duration > 0) {
			double step = (double)(a->timer / a->duration);
			c->x = cutsceneEase(a->startX, a->x, step, a->easeType, a->easeDir);
			c->y = cutsceneEase(a->startY, a->y, step, a->easeType, a->easeDir);
		}
		if (a->kind == A_ANIM && c && c->set >= 0 && c->anim.finished && a->value > 0 && a->loopCounter < a->value) {
			a->loopCounter++;
			animatorReplay(&c->anim);
		}
		if (a->kind == A_SHAKE) { // (ShakeCutsceneAction.Tick: a new offset now and then, growing to its max)
			a->shakeTimer -= dt;
			if (a->shakeTimer <= 0) {
				float k = a->duration > 0 ? a->timer / a->duration : 1;
				float mx = a->x + (a->x2 - a->x) * k, my = a->y + (a->y2 - a->y) * k;
				e->renderOffsetX = (float)rand() / (float)RAND_MAX * mx;
				e->renderOffsetY = (float)rand() / (float)RAND_MAX * my;
				a->shakeTimer = a->shakeTime;
			}
			a->timer += dt;
			if (a->timer >= a->duration)
				e->renderOffsetX = e->renderOffsetY = 0;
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

bool endingIsDone(const Ending* e) { return !e || e->done; }

const char* endingSkipPrompt(const Ending* e) { return e ? e->skipPrompt : ""; }

void endingDraw(const Ending* e)
{
	if (!e)
		return;
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	C2D_DrawRectSolid(0, 0, 1, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, 255));
	for (int i = 0; i < e->castCount; i++) {
		const Cast* c = &e->casts[i];
		if (!c->visible)
			continue;
		if (c->dialog) { // (Dialog.Render: at its own place, not the cutscene's offset)
			dialogDraw(e, c, ox, oy);
			continue;
		}
		if (c->set < 0)
			continue;
		float x = floorf(ox + c->x + e->renderOffsetX), y = floorf(oy + c->y + e->renderOffsetY);
		if (c->alpha >= 1)
			animDrawFrame(&e->sets[c->set].view, 0, animatorFrame(&c->anim), x, y, 1, false);
		else if (c->alpha > 0)
			animDrawFrameColored(&e->sets[c->set].view, 0, animatorFrame(&c->anim), x, y, 1, false, -1,
			                     C2D_Color32(255, 255, 255, (u8)(255.0f * c->alpha)));
	}
	// FadeFX.CurrentFadeIntensity
	float k = e->fadeState == FADED_OUT ? 1 : e->fadeState == FADING_OUT ? 1 - e->fadeTimer / e->fadeDuration
	        : e->fadeState == FADING_IN ? e->fadeTimer / e->fadeDuration : 0;
	k = k < 0 ? 0 : k > 1 ? 1 : k;
	if (k > 0)
		C2D_DrawRectSolid(0, 0, 1, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, (u8)(255 * k)));
}

// ---- HoldToSkipControl ----

static GameFont gSkipFont;
static bool gSkipFontTried;

void holdToSkipReset(HoldToSkip* h)
{
	h->heldTimer = 0;
	h->renderTimer = 0;
}

void holdToSkipTick(HoldToSkip* h, u32 held, float dt)
{
	if (held) // (pressing something: its prompt shows a while)
		h->renderTimer = 2;
	else if (h->renderTimer > 0)
		h->renderTimer -= dt;
	if (held & KEY_START) { // (MenuPause held)
		h->heldTimer += dt;
		if (h->heldTimer > 1)
			h->heldTimer = 1;
	} else {
		h->heldTimer = 0;
	}
}

bool holdToSkipTriggered(const HoldToSkip* h) { return h->heldTimer >= 1; }

// The 3DS's START button (tools/pack_buttons.py ButtonStart3DS), loaded with the font
static struct {
	C3D_Tex tex;
	int     w, h;
	bool    ok;
} gSkipButton;

static void loadSkipButton(void)
{
	size_t size;
	uint16_t* wh = dataReadFile("menu/ButtonStart3DS.btn", &size);
	if (wh && size >= 4 && dataLoadTexture("menu/ButtonStart3DS.t3x", &gSkipButton.tex)) {
		gSkipButton.w = wh[0];
		gSkipButton.h = wh[1];
		gSkipButton.ok = true;
	}
	free(wh);
}

static void upperAscii(char* s)
{
	for (; *s; s++)
		if (*s >= 'a' && *s <= 'z')
			*s = (char)(*s - 'a' + 'A');
}

// HoldToSkipControl.Render: "HOLD [START] TO SKIP" (upper case, white outlined blue) right-aligned at the screen's
// bottom right, the button inline (GameFont.Render: centered on the 'A's height), its gauge 8 px under the text, 2 px
// left of the button and 4 px wider
void holdToSkipDraw(const HoldToSkip* h, const char* prompt)
{
	// (its place from the game screen's bottom right, here the 3DS screen's, as the HUD's prompts are)
	holdToSkipDrawAt(h, prompt, 452 + (float)(SCREEN_W - HUD_W), 254 + (float)(SCREEN_H - HUD_H));
}

void holdToSkipDrawAt(const HoldToSkip* h, const char* prompt, float px, float py)
{
	if (!(h->renderTimer > 0) || !prompt || !prompt[0])
		return;
	if (!gSkipFontTried) {
		gSkipFontTried = true;
		fontLoad(&gSkipFont, "NutshellNewsOutline");
		loadSkipButton();
	}
	if (!gSkipFont.ok)
		return;
	char before[64] = "", after[64] = "";
	const char* open = strstr(prompt, "[");
	const char* close = open ? strchr(open, ']') : NULL;
	bool button = open && close && gSkipButton.ok;
	if (button) {
		snprintf(before, sizeof(before), "%.*s", (int)(open - prompt), prompt);
		snprintf(after, sizeof(after), "%s", close + 1);
	} else {
		snprintf(before, sizeof(before), "%s", prompt);
	}
	upperAscii(before);
	upperAscii(after);
	float bw = button ? (float)gSkipButton.w : 0;
	float wBefore = fontMeasureWidth(&gSkipFont, before), wAfter = fontMeasureWidth(&gSkipFont, after);
	float x = roundf(px - (wBefore + bw + wAfter)), y = roundf(py);
	u32 white = C2D_Color32(255, 255, 255, 255), outline = C2D_Color32(0, 80, 208, 255);
	fontDraw(&gSkipFont, before, x, y, 1, white, outline, 1);
	if (button) {
		int ah = fontGlyphHeight(&gSkipFont, 'A');
		float top = y - (float)gSkipButton.h - (float)(int)((float)(ah - gSkipButton.h) / 2.0f);
		Tex3DS_SubTexture sub = {
			.width = (u16)gSkipButton.w, .height = (u16)gSkipButton.h,
			.left = 0, .right = (float)gSkipButton.w / gSkipButton.tex.width,
			.top = 1.0f, .bottom = 1.0f - (float)gSkipButton.h / gSkipButton.tex.height,
		};
		C2D_Image img = { &gSkipButton.tex, &sub };
		C2D_DrawImageAt(img, floorf(x + wBefore), floorf(top), 1, NULL, 1.0f, 1.0f);
	}
	fontDraw(&gSkipFont, after, x + wBefore + bw, y, 1, white, outline, 1);
	if (!button)
		return;
	float gx = floorf(px - wAfter - bw - 2), gy = floorf(py + 8);
	float gw = floorf(bw) + 4;
	C2D_DrawRectSolid(gx, gy, 1, gw, 5, C2D_Color32(0, 0, 0, 255));
	C2D_DrawRectSolid(gx + 1, gy + 1, 1, gw - 2, 3, C2D_Color32(30, 42, 89, 255));
	float k = h->heldTimer / 1.0f;
	if (k > 0)
		C2D_DrawRectSolid(gx + 1, gy + 1, 1, ceilf((gw - 2) * k), 3, C2D_Color32(255, 251, 63, 255));
}
