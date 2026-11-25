#include "credits.h"

#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "audio.h"
#include "data.h"
#include "font.h"

#define MAX_ANIMS 24
#define MAX_SETS  2
#define HUD_W     480
#define HUD_H     270
#define SCREEN_W  400
#define SCREEN_H  240
#define CREDITS_FAST_SPEED   480.0f // (CreditsMenu's constants)
#define DELAY_CONTEXT_SWITCH 2.0f
#define CREDIT_STOP_POS      147.0f
#define MUSIC_DURATION       426.0f // (the credits' music's length, as CreditsMenu.Init has it)
#define FIT_W                (SCREEN_W - 16) // (the widest a line may be on the 3DS's narrower screen)

enum { FONT_LEGAL, FONT_SECTION, FONT_NAME, FONT_COUNT }; // AverageJoe, HamatoYoshiOutline, BigAppleOutline
static const char* const kFonts[FONT_COUNT] = { "AverageJoe", "HamatoYoshiOutline", "BigAppleOutline" };

typedef struct {
	char    path[96];
	AnimSet data, view;
	bool    ok;
} CreditsSet;

typedef struct {
	int      set;
	Animator anim;
	float    x, y;
	bool     blimp; // (the TurtleBlimp: it crosses the sky)
} CreditsAnim;

// A MenuTextControl of the credit group: its text centered at its place in the group
typedef struct {
	int   font;
	u32   color;
	float x, y;
	char* text;
	bool  fitted; // (broken to fit the screen, fitText: each of its lines centered)
} CreditsLine;

struct Credits {
	CreditsSet  sets[MAX_SETS];
	int         setCount;
	CreditsAnim anims[MAX_ANIMS];
	int         animCount;
	GameFont    fonts[FONT_COUNT];
	CreditsLine* lines;
	int         lineCount, lineCap;
	float       groupY;        // the credit group's position
	float       creditLength, normalSpeed, blimpSpeed, switchTimer;
	bool        done;
};

static int loadSet(Credits* c, const char* path)
{
	for (int i = 0; i < c->setCount; i++)
		if (!strcmp(c->sets[i].path, path))
			return c->sets[i].ok ? i : -1;
	if (c->setCount >= MAX_SETS)
		return -1;
	CreditsSet* s = &c->sets[c->setCount];
	snprintf(s->path, sizeof(s->path), "%s", path);
	size_t size;
	void* blob = dataReadFile(path, &size);
	s->ok = blob && animDataParse(&s->data, blob, size) && animLoadSheets(&s->view, &s->data, 0);
	return s->ok ? c->setCount++ : (c->setCount++, -1);
}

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

// TextCase.Uppercase (String.ToUpper: the Latin letters, the accented ones too)
static char* upper(const char* s)
{
	char* out = strdup(s);
	if (!out)
		return NULL;
	unsigned char* p = (unsigned char*)out;
	for (; *p; p++) {
		if (*p >= 'a' && *p <= 'z') {
			*p = (unsigned char)(*p - 'a' + 'A');
		} else if (p[0] == 0xC3 && p[1] >= 0xA0 && p[1] <= 0xBE && p[1] != 0xB7) { // (à-þ but ÷: U+00E0-00FE)
			p[1] = (unsigned char)(p[1] - 0x20);
			p++;
		}
	}
	return out;
}

// GameFont.MeasureString's height: the tallest glyph, plus an "A"'s height for each line break
static float measureHeight(const GameFont* f, const char* text)
{
	float y = 0;
	const unsigned char* p = (const unsigned char*)text;
	while (*p) {
		uint32_t code = *p++;
		if (code >= 0xC0) { // (the UTF-8's first plane)
			int extra = code >= 0xE0 ? 2 : 1;
			code &= code >= 0xE0 ? 15 : 31;
			for (int k = 0; k < extra && *p; k++)
				code = (code << 6) | (*p++ & 63u);
		}
		if (code == '\n') {
			y += (float)fontGlyphHeight(f, 'A');
			continue;
		}
		float h = (float)fontGlyphHeight(f, code);
		if (h > y)
			y = h;
	}
	return y;
}

// GameFont.MeasureString's width: its widest line
static float measureWidth(const GameFont* f, const char* text)
{
	float w = 0;
	char buf[256];
	for (const char* s = text; *s;) {
		size_t n = strcspn(s, "\n");
		snprintf(buf, sizeof(buf), "%.*s", (int)n, s);
		float lw = fontMeasureWidth(f, buf);
		w = lw > w ? lw : w;
		s += n;
		if (*s)
			s++;
	}
	return w;
}

static void addLine(Credits* c, int font, u32 color, float x, float y, const char* text, bool toUpper, bool fitted)
{
	if (c->lineCount >= c->lineCap) {
		int cap = c->lineCap ? c->lineCap * 2 : 256;
		CreditsLine* l = realloc(c->lines, (size_t)cap * sizeof(CreditsLine));
		if (!l)
			return;
		c->lines = l;
		c->lineCap = cap;
	}
	CreditsLine* l = &c->lines[c->lineCount];
	l->text = toUpper ? upper(text) : strdup(text);
	if (!l->text)
		return;
	l->font = font;
	l->color = color;
	l->x = x;
	l->y = y;
	l->fitted = fitted;
	c->lineCount++;
}

// (Not the game's: its screen is 480 wide, the 3DS's 400.) A line wider than the screen broken at the space that
// leaves its widest part narrowest, again until every part fits; the line breaks it added.
static int fitText(const GameFont* f, char* text, bool toUpper)
{
	char* shown = toUpper ? upper(text) : strdup(text); // (the same bytes' places: only letters change)
	if (!shown)
		return 0;
	int added = 0;
	for (;;) {
		// The widest line still too wide
		char* worst = NULL;
		float worstW = FIT_W;
		for (char* line = shown; *line;) {
			size_t n = strcspn(line, "\n");
			char save = line[n];
			line[n] = 0;
			float w = fontMeasureWidth(f, line);
			line[n] = save;
			if (w > worstW) {
				worst = line;
				worstW = w;
			}
			line += n;
			if (*line)
				line++;
		}
		if (!worst)
			break;
		// ...broken at its best space
		char* best = NULL;
		float bestW = worstW;
		for (char* sp = worst; *sp && *sp != '\n'; sp++) {
			if (*sp != ' ')
				continue;
			*sp = '\n';
			size_t n = strcspn(sp + 1, "\n");
			char save = sp[1 + n];
			sp[1 + n] = 0;
			float w = measureWidth(f, worst);
			sp[1 + n] = save;
			*sp = ' ';
			if (w < bestW) {
				best = sp;
				bestW = w;
			}
		}
		if (!best)
			break; // (no space to break it at)
		*best = '\n';
		text[best - shown] = '\n';
		added++;
	}
	free(shown);
	return added;
}

typedef struct {
	bool  legal, sectionStart, hasNames;
	char* category;
	char* fields[64];
	int   fieldCount;
} Info;

// CreditsMenu.Init: the credit group's text controls laid out one under another
static void layout(Credits* c, Info* team, int n)
{
	const GameFont* nameFont = &c->fonts[FONT_NAME];
	u32 white = C2D_Color32(255, 255, 255, 255), yellow = C2D_Color32(255, 251, 63, 255);
	float px = (float)HUD_W * 0.5f, py = 0;
	for (int i = 0; i < n; i++) {
		Info* info = &team[i];
		if (info->legal) {
			py -= 24;
			for (int k = 0; k < info->fieldCount; k++) {
				int added = fitText(&c->fonts[FONT_LEGAL], info->fields[k], false);
				addLine(c, FONT_LEGAL, white, px, py, info->fields[k], false, added > 0);
				py += 12 * (1 + added);
			}
		} else {
			float ty = py;
			if (info->sectionStart) {
				const Info* next = i < n - 1 ? &team[i + 1] : NULL;
				ty += 64;
				int added = fitText(&c->fonts[FONT_SECTION], info->category, false);
				addLine(c, FONT_SECTION, white, px, ty, info->category, false, added > 0);
				py += (float)(added * fontGlyphHeight(&c->fonts[FONT_SECTION], 'A'));
				if (!next || !next->sectionStart)
					py += 80;
			} else {
				bool fitted = false;
				if (i == n - 1) {
					py += 270;
					ty = py;
				} else {
					fitted = fitText(nameFont, info->category, true) > 0; // (its height measured with the breaks)
					float h = measureHeight(nameFont, info->category);
					py += h > 24 ? h + 2 : 18;
				}
				addLine(c, FONT_NAME, yellow, px, ty, info->category, true, fitted);
			}
		}
		if (!info->legal && info->hasNames)
			for (int k = 0; k < info->fieldCount; k++) {
				int added = fitText(nameFont, info->fields[k], false);
				addLine(c, FONT_NAME, white, px, py, info->fields[k], false, added > 0);
				py += 18 * (1 + added);
			}
		if (i < n - 1)
			py += 24;
	}
	c->creditLength = py;
	c->normalSpeed = (c->creditLength - CREDIT_STOP_POS + (float)HUD_H + 32) / (MUSIC_DURATION - 2);
	c->blimpSpeed = 520.0f / (MUSIC_DURATION - 5);
}

Credits* creditsCreate(void)
{
	size_t size;
	char* raw = dataReadFile("menu/Credits.txt", &size);
	if (!raw)
		return NULL;
	char* t = realloc(raw, size + 1);
	if (!t) {
		free(raw);
		return NULL;
	}
	t[size] = 0;
	Credits* c = calloc(1, sizeof(Credits));
	Info* team = calloc(256, sizeof(Info));
	if (!c || !team) {
		free(c);
		free(team);
		free(t);
		return NULL;
	}
	for (int k = 0; k < FONT_COUNT; k++)
		fontLoad(&c->fonts[k], kFonts[k]);
	int n = 0;
	for (char* line = strtok(t, "\n"); line; line = strtok(NULL, "\n")) {
		char* f[68];
		int fc = split(line, f, 68);
		if (!strcmp(f[0], "anim") && fc >= 6 && c->animCount < MAX_ANIMS) {
			CreditsAnim* a = &c->anims[c->animCount];
			a->set = loadSet(c, f[2]);
			if (a->set < 0)
				continue;
			CreditsSet* s = &c->sets[a->set];
			animatorInit(&a->anim, &s->data);
			int k = animFind(&s->data, f[3]);
			if (k >= 0) {
				animatorSetAnim(&a->anim, k);
				animLoadAnimSheets(&s->view, k);
			}
			a->x = (float)atof(f[4]);
			a->y = (float)atof(f[5]);
			a->blimp = !strcmp(f[1], "TurtleBlimp");
			c->animCount++;
		} else if (!strcmp(f[0], "credit") && fc >= 3 && n < 256) {
			Info* info = &team[n++];
			info->sectionStart = atoi(f[1]) != 0;
			unescape(f[2]);
			info->category = f[2];
			info->hasNames = !(fc == 4 && !strcmp(f[3], "-"));
			for (int k = 3; info->hasNames && k < fc && info->fieldCount < 64; k++) {
				unescape(f[k]);
				info->fields[info->fieldCount++] = f[k];
			}
		} else if (!strcmp(f[0], "legal") && n < 256) {
			Info* info = &team[n++];
			info->legal = true;
			for (int k = 1; k < fc && info->fieldCount < 64; k++) {
				unescape(f[k]);
				info->fields[info->fieldCount++] = f[k];
			}
		}
	}
	layout(c, team, n);
	free(team);
	free(t);
	// CreditsMenu.Reset
	c->groupY = (float)HUD_H + 32;
	c->switchTimer = DELAY_CONTEXT_SWITCH;
	audioPlayMusic("Credits_Medley", "", false, false, 1);
	return c;
}

void creditsDestroy(Credits* c)
{
	if (!c)
		return;
	audioStopMusic(0); // (CreditsMenu.Uninit)
	for (int i = 0; i < c->setCount; i++)
		if (c->sets[i].ok) {
			animFreeSheets(&c->sets[i].view);
			animDataFree(&c->sets[i].data);
		}
	for (int k = 0; k < FONT_COUNT; k++)
		fontFree(&c->fonts[k]);
	for (int i = 0; i < c->lineCount; i++)
		free(c->lines[i].text);
	free(c->lines);
	free(c);
}

void creditsTick(Credits* c, float dt, bool fast)
{
	if (!c)
		return;
	for (int i = 0; i < c->animCount; i++)
		animatorTick(&c->anims[i].anim, dt);
	for (int i = 0; i < c->animCount; i++)
		if (c->anims[i].blimp)
			c->anims[i].x += dt * c->blimpSpeed;
	float stop = -(c->creditLength - CREDIT_STOP_POS);
	if (c->groupY <= stop) {
		c->groupY = stop;
		if (c->switchTimer > 0) {
			c->switchTimer -= dt;
			if (c->switchTimer <= 0)
				c->done = true; // (the arcade's leaderboard isn't ported: the menu)
		}
		return;
	}
	c->groupY -= (fast ? CREDITS_FAST_SPEED : c->normalSpeed) * dt;
	if (c->groupY < stop)
		c->groupY = stop;
}

bool creditsIsDone(const Credits* c) { return !c || c->done; }

void creditsDrawSky(const Credits* c, float ox, float oy)
{
	if (!c)
		return;
	for (int i = 0; i < c->animCount; i++) {
		const CreditsAnim* a = &c->anims[i];
		animDrawFrame(&c->sets[a->set].view, 0, animatorFrame(&a->anim), floorf(ox + a->x), floorf(oy + a->y), 1, false);
	}
}

void creditsDraw(const Credits* c)
{
	if (!c)
		return;
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	C2D_DrawRectSolid(0, 0, 1, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, 255));
	creditsDrawSky(c, ox, oy);
	// The credit group's text (Renderer.DrawTextAligned, centered on its widest line; the lines under each other)
	u32 black = C2D_Color32(0, 0, 0, 255);
	for (int i = 0; i < c->lineCount; i++) {
		const CreditsLine* l = &c->lines[i];
		const GameFont* f = &c->fonts[l->font];
		float y = oy + c->groupY + l->y;
		if (y < -64 || y > SCREEN_H + 16 || !f->ok)
			continue;
		float x = ox + l->x - ceilf(measureWidth(f, l->text) * 0.5f);
		float lineH = (float)fontGlyphHeight(f, 'A');
		char buf[256];
		for (const char* s = l->text; *s;) {
			size_t n = strcspn(s, "\n");
			snprintf(buf, sizeof(buf), "%.*s", (int)n, s);
			if (l->fitted) // (a line the port broke: each part centered)
				x = ox + l->x - ceilf(fontMeasureWidth(f, buf) * 0.5f);
			fontDraw(f, buf, roundf(x), roundf(y), 1, l->color, black, 1);
			y += lineH;
			s += n;
			if (*s)
				s++;
		}
	}
}
