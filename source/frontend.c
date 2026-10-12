#include "frontend.h"

#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "audio.h"
#include "data.h"
#include "dialog.h"
#include "font.h"
#include "menu.h"

#define FRAME_TIME (1.0f / 60.0f)
#define HUD_W      480
#define HUD_H      270
#define SCREEN_W   400
#define SCREEN_H   240
#define DEPTH      0.9f // (everything here at one depth: drawn in order, as the menus are)
#define MAX_SETS   128 // (preloaded: the menus' sets and each character's portrait in each palette row)
#define MAX_FONTS  10
#define MAX_CHARS  16
#define MAX_STRINGS 32
#define MAX_DIALOGS 8
#define MAX_PANELS 6

// ---- Loaded data: animation sets (each in a palette row), fonts, Frontend.txt ----

typedef struct {
	char    path[96];
	int     row;
	AnimSet data, view;
	bool    ok;
	bool    pinned; // (preloaded: kept until the menus are done)
} FeSet;

typedef struct {
	char internalName[24], animProject[24], fullName[32], selectSound[32];
	u32  menuColor, starA, starB;
	int  stats[3]; // range, speed, throw
	int  survivalPalettes[5];
} FeChar;

typedef struct {
	char  menu[24], name[32];
	float boxW, boxH, textOffsetX, textOffsetY, lineOffsetX, lineOffsetY;
	bool  center;
} FeDialogDef;

static FeSet       gSets[MAX_SETS];
static struct { char name[24]; GameFont font; bool tried; } gFonts[MAX_FONTS];
static FeChar      gChars[MAX_CHARS];
static int         gCharCount;
static struct { char id[32]; char* text; } gStrings[MAX_STRINGS];
static int         gStringCount;
static FeDialogDef gDialogDefs[MAX_DIALOGS];
static int         gDialogDefCount;

static const char* str(const char* id)
{
	for (int i = 0; i < gStringCount; i++)
		if (!strcmp(gStrings[i].id, id))
			return gStrings[i].text;
	return "";
}

static const GameFont* font(const char* name)
{
	if (!name || !name[0])
		return NULL;
	for (int i = 0; i < MAX_FONTS; i++) {
		if (gFonts[i].tried && !strcmp(gFonts[i].name, name))
			return gFonts[i].font.ok ? &gFonts[i].font : NULL;
		if (!gFonts[i].tried) {
			gFonts[i].tried = true;
			snprintf(gFonts[i].name, sizeof(gFonts[i].name), "%s", name);
			fontLoad(&gFonts[i].font, name);
			return gFonts[i].font.ok ? &gFonts[i].font : NULL;
		}
	}
	return NULL;
}

static u32 hexColor(const char* s)
{
	unsigned long v = strtoul(s, NULL, 16); // RRGGBBAA
	return C2D_Color32((v >> 24) & 0xFF, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

static u32 withAlpha(u32 c, float a)
{
	a = a < 0 ? 0 : a > 1 ? 1 : a;
	return (c & 0x00FFFFFF) | ((u32)((float)(c >> 24) * a + 0.5f) << 24);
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

static bool loadFrontendData(void)
{
	size_t size;
	char* raw = dataReadFile("menu/Frontend.txt", &size);
	if (!raw)
		return false;
	char* t = realloc(raw, size + 1);
	if (!t) {
		free(raw);
		return false;
	}
	t[size] = 0;
	for (char* line = strtok(t, "\n"); line; line = strtok(NULL, "\n")) {
		char* f[20];
		int n = split(line, f, 20);
		if (!strcmp(f[0], "string") && n >= 3 && gStringCount < MAX_STRINGS) {
			unescape(f[2]);
			snprintf(gStrings[gStringCount].id, sizeof(gStrings[0].id), "%s", f[1]);
			gStrings[gStringCount++].text = strdup(f[2]);
		} else if (!strcmp(f[0], "character") && n >= 16 && gCharCount < MAX_CHARS) {
			FeChar* c = &gChars[gCharCount++];
			snprintf(c->internalName, sizeof(c->internalName), "%s", f[1]);
			snprintf(c->animProject, sizeof(c->animProject), "%s", f[2]);
			unescape(f[3]);
			snprintf(c->fullName, sizeof(c->fullName), "%s", f[3]);
			c->menuColor = hexColor(f[4]);
			c->starA = hexColor(f[5]);
			c->starB = hexColor(f[6]);
			for (int k = 0; k < 3; k++)
				c->stats[k] = atoi(f[7 + k]);
			snprintf(c->selectSound, sizeof(c->selectSound), "%s", f[10]);
			for (int k = 0; k < 5; k++)
				c->survivalPalettes[k] = atoi(f[11 + k]);
		} else if (!strcmp(f[0], "dialog") && n >= 10 && gDialogDefCount < MAX_DIALOGS) {
			FeDialogDef* d = &gDialogDefs[gDialogDefCount++];
			snprintf(d->menu, sizeof(d->menu), "%s", f[1]);
			snprintf(d->name, sizeof(d->name), "%s", f[2]);
			d->boxW = (float)atof(f[3]);
			d->boxH = (float)atof(f[4]);
			d->textOffsetX = (float)atof(f[5]);
			d->textOffsetY = (float)atof(f[6]);
			d->lineOffsetX = (float)atof(f[7]);
			d->lineOffsetY = (float)atof(f[8]);
			d->center = atoi(f[9]) != 0;
		}
	}
	free(t);
	return gCharCount > 0;
}

static void freeFrontendData(void)
{
	for (int i = 0; i < gStringCount; i++)
		free(gStrings[i].text);
	gStringCount = gCharCount = gDialogDefCount = 0;
	for (int i = 0; i < MAX_FONTS; i++) {
		if (gFonts[i].font.ok)
			fontFree(&gFonts[i].font);
		gFonts[i].tried = false;
	}
}

// ---- A menu's controls as the port runs them ----

typedef struct {
	int      set;        // its FeSet (-1: none)
	Animator anim;
	bool     visible;
	u32      color;      // Animator.AnimColor
	u32      textColor, outlineColor;
	u32      textColor2, innerColor, outerColor; // (a MenuTitleHeader's)
	float    alpha;      // (MenuTitleHeader.RenderTargetColor's alpha)
	char     text[96];   // what it shows (OverrideString or its text)
	Dialog*  dialog;     // a DialogControl's laid out text
	bool     center;     // (its dialog's)
	float    textOffsetX, textOffsetY;
	float    dx, dy;     // drawn this far from its place (a portrait sliding in, a corner piece at the 3DS's corner)
} FeCtl;

typedef struct FeMenu {
	Menu   menu;
	FeCtl* ctl;
	int    count;
	char   name[24];
	// (the character select on the 3DS: only the player's panel, moved to the screen's middle)
	int    shiftRoot, shiftOk; // its panel and its OK bubble: drawn shiftX further right, shiftY lower
	int    clipA, clipB;       // the empty panels' strip and their intro: only the player's slanted panel of them
	float  shiftX, shiftY;
	// (a SelectionMenuControl: drawn by the screen that runs it, at its place)
	void (*drawSelection)(struct FeMenu* m, int i, float x, float y);
} FeMenu;

static FeMenu* gMenus[2];

static void freeUnusedSets(void)
{
	for (int s = 0; s < MAX_SETS; s++) {
		// (the prompts' icons and the lists' cursor and stripes stay)
		if (!gSets[s].path[0] || gSets[s].pinned || !strcmp(gSets[s].path, "anim/Menu/Common/Icons/Icons.anm") ||
		    !strcmp(gSets[s].path, "anim/Menu/Common/Cursor/Cursor.anm") ||
		    !strcmp(gSets[s].path, "anim/Menu/Common/Stripes/Stripes.anm"))
			continue;
		bool used = false;
		for (int m = 0; m < 2 && !used; m++)
			for (int i = 0; gMenus[m] && i < gMenus[m]->count && !used; i++)
				used = gMenus[m]->ctl[i].set == s;
		if (used)
			continue;
		if (gSets[s].ok) {
			animFreeSheets(&gSets[s].view);
			animDataFree(&gSets[s].data);
		}
		memset(&gSets[s], 0, sizeof(gSets[s]));
	}
}

static int loadSet(const char* path, int row)
{
	for (int s = 0; s < MAX_SETS; s++)
		if (gSets[s].path[0] && gSets[s].row == row && !strcmp(gSets[s].path, path))
			return gSets[s].ok ? s : -1;
	int slot = -1;
	for (int s = 0; s < MAX_SETS && slot < 0; s++)
		if (!gSets[s].path[0])
			slot = s;
	if (slot < 0) {
		freeUnusedSets();
		for (int s = 0; s < MAX_SETS && slot < 0; s++)
			if (!gSets[s].path[0])
				slot = s;
	}
	if (slot < 0)
		return -1;
	FeSet* e = &gSets[slot];
	snprintf(e->path, sizeof(e->path), "%s", path);
	e->row = row;
	size_t size;
	void* blob = dataReadFile(path, &size);
	e->ok = blob && animDataParse(&e->data, blob, size) && animLoadSheets(&e->view, &e->data, row);
	return e->ok ? slot : -1;
}

static void freeAllSets(void)
{
	for (int s = 0; s < MAX_SETS; s++) {
		if (gSets[s].ok) {
			animFreeSheets(&gSets[s].view);
			animDataFree(&gSets[s].data);
		}
		memset(&gSets[s], 0, sizeof(gSets[s]));
	}
}

// AnimatedObjectControl.AnimationPath's setter (Animator.Init: the animation index kept, clamped, in the new set) in
// a palette row; the same set in another row: just its colors (CurrentAnimationTextureID)
static void ctlSetSet(FeCtl* c, const char* path, int row)
{
	int s = loadSet(path, row);
	if (s < 0) {
		c->set = -1;
		return;
	}
	bool samePath = c->set >= 0 && !strcmp(gSets[c->set].path, path);
	if (samePath) { // (only the texture row: same animation, same frame)
		c->anim.set = &gSets[s].data;
		c->set = s;
		return;
	}
	int prev = c->set >= 0 ? c->anim.anim : 0;
	c->set = s;
	animatorInit(&c->anim, &gSets[s].data);
	int count = (int)gSets[s].data.hdr->animCount;
	animatorSetAnim(&c->anim, prev < 0 ? 0 : prev >= count ? count - 1 : prev);
}


// AnimatedObjectControl.PlayAnimation (Animator.CurrentAnimationName)
static void ctlPlay(FeCtl* c, const char* name)
{
	if (c->set < 0)
		return;
	int a = animFind(&gSets[c->set].data, name);
	if (a >= 0) {
		animatorSetAnim(&c->anim, a);
		animLoadAnimSheets(&gSets[c->set].view, a);
	}
}

static int paletteRows(const FeCtl* c) { return c->set >= 0 ? gSets[c->set].data.hdr->paletteRows : 0; }

// Renderer.MeasureString's width (DialogMeasure)
static int measure(void* ctx, const uint32_t* s, int n)
{
	if (!ctx || n <= 0)
		return 0;
	char buf[DIALOG_MAX_TEXT * 4 + 1];
	dialogUtf8Encode(s, n, buf, sizeof(buf));
	return (int)fontMeasureWidth(ctx, buf);
}

// TextCase.Uppercase (String.ToUpper: the Latin letters, the accented ones too)
static void upper(char* s)
{
	unsigned char* p = (unsigned char*)s;
	for (; *p; p++) {
		if (*p >= 'a' && *p <= 'z') {
			*p = (unsigned char)(*p - 'a' + 'A');
		} else if (p[0] == 0xC3 && p[1] >= 0xA0 && p[1] <= 0xBE && p[1] != 0xB7) {
			p[1] = (unsigned char)(p[1] - 0x20);
			p++;
		}
	}
}

// The text's button codes as the 3DS's button names ("[action=MenuStart]": START)
static void buttonNames(const char* in, char* out, size_t max)
{
	size_t k = 0;
	for (const char* p = in; *p && k + 1 < max;) {
		if (!strncmp(p, "[action=", 8)) {
			const char* end = strchr(p, ']');
			if (end) {
				const char* name = !strncmp(p + 8, "MenuStart", 9) || !strncmp(p + 8, "MenuPause", 9) ? "START"
				                 : !strncmp(p + 8, "MenuAccept", 10) ? "A" : !strncmp(p + 8, "MenuCancel", 10) ? "B" : "";
				for (const char* q = name; *q && k + 1 < max; q++)
					out[k++] = *q;
				p = end + 1;
				continue;
			}
		}
		out[k++] = *p++;
	}
	out[k] = 0;
}

static void setDialogText(FeMenu* m, int i, const char* text)
{
	FeCtl* c = &m->ctl[i];
	const MenuControlData* d = &m->menu.controls[i];
	if (!c->dialog)
		return;
	char buf[512];
	buttonNames(text, buf, sizeof(buf));
	int textCase = m->menu.ext ? m->menu.ext[i].textCase : 0;
	if (textCase == 2)
		upper(buf);
	dialogPlay(c->dialog, buf, 0, measure, (void*)font(d->font));
	dialogGoToEndOfBlock(c->dialog);
}

// The menu, only its top-level controls named in `keep` (comma separated; NULL: all) and what's in them: the others
// hidden, their animations not loaded
static FeMenu* menuOpen(const char* name, const char* keep)
{
	FeMenu* m = calloc(1, sizeof(FeMenu));
	if (!m)
		return NULL;
	if (!menuLoad(&m->menu, name)) {
		free(m);
		return NULL;
	}
	snprintf(m->name, sizeof(m->name), "%s", name);
	m->shiftRoot = m->shiftOk = m->clipA = m->clipB = -1;
	m->count = m->menu.count;
	m->ctl = calloc((size_t)(m->count ? m->count : 1), sizeof(FeCtl));
	if (!m->ctl) {
		menuFree(&m->menu);
		free(m);
		return NULL;
	}
	for (int i = 0; i < m->count; i++) {
		const MenuControlData* d = &m->menu.controls[i];
		const MenuControlExt* x = m->menu.ext ? &m->menu.ext[i] : NULL;
		FeCtl* c = &m->ctl[i];
		c->set = -1;
		c->visible = d->visible != 0;
		if (keep) {
			int root = i;
			for (int guard = 0; m->menu.controls[root].parent >= 0 && guard < 16; guard++)
				root = m->menu.controls[root].parent;
			const char* rn = m->menu.controls[root].name;
			size_t len = strlen(rn);
			bool kept = false;
			for (const char* p = keep; *p && !kept;) {
				const char* e = strchr(p, ',');
				size_t n = e ? (size_t)(e - p) : strlen(p);
				kept = n == len && !strncmp(p, rn, n);
				p += n + (e ? 1 : 0);
			}
			if (!kept) {
				c->visible = false;
				continue;
			}
		}
		c->alpha = 1;
		c->textColor = menuColor(d->textColor);
		c->outlineColor = menuColor(d->outlineColor);
		c->textColor2 = menuColor(d->textColor2);
		c->innerColor = menuColor(d->innerOutlineColor);
		c->outerColor = menuColor(d->outerOutlineColor);
		snprintf(c->text, sizeof(c->text), "%s", d->overrideString[0] ? d->overrideString : d->text);
		c->color = x && (x->startAnimColor[0] | x->startAnimColor[1] | x->startAnimColor[2] | x->startAnimColor[3])
		               ? menuColor(x->startAnimColor) : C2D_Color32(255, 255, 255, 255);
		if (x && x->animPath[0]) {
			ctlSetSet(c, x->animPath, x->palette > 0 ? x->palette : 1);
			if (x->startAnim[0])
				ctlPlay(c, x->startAnim);
		}
		if (!strcmp(d->type, "DialogControl"))
			for (int k = 0; k < gDialogDefCount; k++)
				if (!strcmp(gDialogDefs[k].menu, name) && !strcmp(gDialogDefs[k].name, d->name)) {
					const FeDialogDef* dd = &gDialogDefs[k];
					c->dialog = calloc(1, sizeof(Dialog));
					if (!c->dialog)
						break;
					c->dialog->boxW = dd->boxW;
					c->dialog->boxH = dd->boxH;
					c->dialog->textOffsetX = c->textOffsetX = dd->textOffsetX;
					c->dialog->textOffsetY = c->textOffsetY = dd->textOffsetY;
					c->dialog->lineOffsetX = dd->lineOffsetX;
					c->dialog->lineOffsetY = dd->lineOffsetY;
					c->dialog->textSpeed = 0.015f;
					c->center = dd->center;
					// (DialogControl.ResetText: its text, the whole first box shown)
					setDialogText(m, i, d->text[0] ? d->text : str(!strcmp(d->name, "LegalLines") ? "mnuTitleLegal" : ""));
					break;
				}
	}
	return m;
}

static void menuClose(FeMenu* m)
{
	if (!m)
		return;
	for (int i = 0; i < m->count; i++)
		free(m->ctl[i].dialog);
	free(m->ctl);
	menuFree(&m->menu);
	free(m);
}

static int find(FeMenu* m, const char* name, int parent) { return menuFind(&m->menu, name, parent); }

// Shown: the control and the controls it's in
static bool shown(const FeMenu* m, int i)
{
	for (int k = i, guard = 0; k >= 0 && guard < 16; k = m->menu.controls[k].parent, guard++)
		if (!m->ctl[k].visible)
			return false;
	return true;
}

static void menuTick(FeMenu* m, float dt)
{
	for (int i = 0; i < m->count; i++)
		if (m->ctl[i].set >= 0 && shown(m, i))
			animatorTick(&m->ctl[i].anim, dt);
}

// GameMenu.Render: the controls in their order, each kind as it draws itself
static void menuDraw(FeMenu* m, float ox, float oy)
{
	for (int i = 0; i < m->count; i++) {
		if (!shown(m, i))
			continue;
		const MenuControlData* d = &m->menu.controls[i];
		FeCtl* c = &m->ctl[i];
		float x = ox + d->x + c->dx, y = oy + d->y + c->dy;
		bool shifted = m->shiftRoot >= 0 && (i == m->shiftRoot || i == m->shiftOk || menuIsInside(&m->menu, i, m->shiftRoot));
		if (shifted) {
			x += m->shiftX;
			y += m->shiftY;
		}
		if (m->drawSelection && !strcmp(d->type, "SelectionMenuControl")) {
			m->drawSelection(m, i, x, y);
			continue;
		}
		if (c->set >= 0 && (i == m->clipA || i == m->clipB)) {
			// The first of the slanted panels only (the empty panels' strip at (9, 28) in the game's coordinates: its
			// rows 28 to 204, its right edge at 116.5 - (row - 28) / 4, mid-gap to the next one), in bands of 4
			// rows, moved over by shiftX
			const AnimSet* v = &gSets[c->set].view;
			for (int row = 28; row < 204; row += 4) {
				float right = 116.5f - (float)(row + 3 - 28) / 4.0f;
				animDrawFrameRect(v, animatorFrame(&c->anim), floorf(x + m->shiftX), floorf(y + m->shiftY), DEPTH, -1000,
				                  oy + m->shiftY + (float)row, ox + m->shiftX + right, oy + m->shiftY + (float)(row + 4));
			}
			continue;
		}
		if (c->set >= 0) {
			const AnimSet* v = &gSets[c->set].view;
			if (c->color == C2D_Color32(255, 255, 255, 255))
				animDrawFrame(v, 0, animatorFrame(&c->anim), floorf(x), floorf(y), DEPTH, false);
			else if (c->color >> 24)
				animDrawFrameColored(v, 0, animatorFrame(&c->anim), floorf(x), floorf(y), DEPTH, false, -1, c->color);
			continue;
		}
		const GameFont* f = font(d->font);
		if (!f)
			continue;
		if (!strcmp(d->type, "MenuTitleHeader")) { // (DisplayedTitle: upper case)
			char buf[128];
			snprintf(buf, sizeof(buf), "%s", c->text);
			upper(buf);
			menuDrawTitle(f, buf, x, y, d->alignment, d->scale > 0 ? d->scale : 1, withAlpha(c->textColor, c->alpha),
			              withAlpha(c->textColor2, c->alpha), withAlpha(c->innerColor, c->alpha), withAlpha(c->outerColor, c->alpha));
		} else if (!strcmp(d->type, "MenuTextControl")) {
			char buf[128];
			snprintf(buf, sizeof(buf), "%s", c->text);
			int textCase = m->menu.ext ? m->menu.ext[i].textCase : 0;
			if (textCase == 2)
				upper(buf);
			menuDrawTextAligned(f, buf, x, y, d->alignment, d->scale > 0 ? d->scale : 1, c->textColor,
			                    (c->outlineColor >> 24) ? c->outlineColor : 0);
		} else if (c->dialog && !c->dialog->done) { // (Dialog.Render: its box's lines, each centered)
			const Dialog* g = c->dialog;
			float vx = x + c->textOffsetX, vy = y + c->textOffsetY;
			if (c->center)
				vx += ceilf(g->textWidth / 2.0f);
			for (int k = 0; k < g->linesPerBox && k <= g->currentLine; k++) {
				int n3 = g->linesPerBox * g->currentBlock + k;
				if (n3 >= g->lineCount)
					break;
				char buf[DIALOG_MAX_TEXT * 4 + 1];
				dialogUtf8Encode(&g->lines[g->lineStart[n3]], g->lineLength[n3], buf, sizeof(buf));
				float zx = c->center ? -floorf((float)measure((void*)f, &g->lines[g->lineStart[n3]], g->lineLength[n3]) / 2.0f) : 0;
				fontDraw(f, buf, roundf(vx + zx), roundf(vy), 1, c->textColor, (c->outlineColor >> 24) ? c->outlineColor : 0, DEPTH);
				vx += g->lineOffsetX;
				vy += g->lineOffsetY;
			}
		}
	}
}

static void playSound(const char* name)
{
	int id = audioFind(name);
	if (id >= 0)
		audioPlay(id, -1);
}

// ContextManager's fade (black): 0 clear, 1 black
typedef struct {
	float level, target, speed;
} Fade;

static void fadeTo(Fade* f, float target, float duration)
{
	f->target = target;
	f->speed = duration > 0 ? 1.0f / duration : 1000;
}

static void fadeTick(Fade* f, float dt)
{
	if (f->level < f->target)
		f->level = fminf(f->target, f->level + f->speed * dt);
	else if (f->level > f->target)
		f->level = fmaxf(f->target, f->level - f->speed * dt);
}

static void frameBegin(C3D_RenderTarget* top)
{
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	C2D_SceneBegin(top);
	C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, 255));
}


static void frameEnd(const Fade* f)
{
	// (the bottom screen's graphics memory line, kept current: twice a second)
	static int memoryTimer;
	if (--memoryTimer <= 0) {
		memoryTimer = 30;
		dataPrintMemoryFree();
	}
	if (f->level > 0)
		C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, (u8)(255.0f * fminf(f->level, 1))));
	C3D_FrameEnd(0);
	animNextFrame();
}

// ---- ButtonDisplay (MenuBase's button prompts: the button, then its icon) ----

typedef struct {
	C3D_Tex tex;
	int     w, h;
	bool    ok;
} ButtonGlyph;

static ButtonGlyph gButtonA, gButtonB;

static void loadGlyph(ButtonGlyph* g, const char* name)
{
	char path[64];
	snprintf(path, sizeof(path), "menu/%s.btn", name);
	size_t size;
	uint16_t* wh = dataReadFile(path, &size);
	snprintf(path, sizeof(path), "menu/%s.t3x", name);
	if (wh && size >= 4 && dataLoadTexture(path, &g->tex)) {
		g->w = wh[0];
		g->h = wh[1];
		g->ok = true;
	}
	free(wh);
}

static void freeGlyph(ButtonGlyph* g)
{
	if (g->ok)
		C3D_TexDelete(&g->tex);
	g->ok = false;
}

// EngineSettings.ButtonDisplay*: the button's offset (and centering), the text's, the icon's
static const float kButtonOffset[2] = { 0, 2 }, kTextOffset[2] = { -1, -3 }, kIconOffset[2] = { 2, 0 };

// ButtonDisplay.RefreshLayout and Render, horizontal, its origin 9 pixels in from the screen's bottom right (the 3DS
// screen's, as the HUD's prompts are): Accept (A, the OK icon) then, with `cancel`, Cancel (B, the Back icon)
static void drawButtonPrompts(bool cancel)
{
	int n = cancel ? 2 : 1;
	int iconSet = loadSet("anim/Menu/Common/Icons/Icons.anm", 1);
	if (iconSet < 0 || !gButtonA.ok || !gButtonB.ok)
		return;
	const AnimSet* icons = &gSets[iconSet].view;
	const ButtonGlyph* glyphs[2] = { &gButtonA, &gButtonB };
	const char* iconNames[2] = { "OkWhite", "BackWhite" };
	uint32_t frames[2];
	for (int k = 0; k < 2; k++) {
		int a = animFind(&gSets[iconSet].data, iconNames[k]);
		if (a < 0)
			return;
		frames[k] = gSets[iconSet].data.anims[a].firstFrame;
	}
	float x = (float)SCREEN_W - 9, y = (float)SCREEN_H - 9;
	for (int k = 0; k < n; k++) // (no text with an icon)
		x -= (float)((int)icons->frames[frames[k]].rectW + (int)kButtonOffset[0] + (int)kTextOffset[0] + glyphs[k]->w);
	x += kButtonOffset[0] + kTextOffset[0];
	for (int k = 0; k < n; k++) {
		const ButtonGlyph* g = glyphs[k];
		// (ButtonRender: its bottom a pixel above the baseline, centered a quarter of its height down)
		float by = (float)(int)((float)g->h / 4.0f) + kButtonOffset[1];
		Tex3DS_SubTexture sub = {
			.width = (u16)g->w, .height = (u16)g->h,
			.left = 0, .right = (float)g->w / g->tex.width,
			.top = 1.0f, .bottom = 1.0f - (float)g->h / g->tex.height,
		};
		C2D_Image img = { (C3D_Tex*)&g->tex, &sub };
		C2D_DrawImageAt(img, floorf(x), floorf(y + by) - (float)g->h - 1, DEPTH, NULL, 1.0f, 1.0f);
		x += (float)g->w + kIconOffset[0];
		animDrawFrame(icons, 0, frames[k], x, y + kIconOffset[1], DEPTH, false);
		x += (float)icons->frames[frames[k]].rectW + kButtonOffset[0];
	}
}

// ---- The title screen (MainMenu.StateTitleScreen) ----

#define PRESS_START_OUTLINE C2D_Color32(91, 53, 140, 255)
#define ANY_BUTTON (KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_ZL | KEY_ZR | KEY_START | KEY_SELECT)

// ParisMath.SnapToFraction(v, 32)
static float snap32(double v) { return (float)(floor(v * 32.0 + 0.5) / 32.0); }

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

// (the 3DS's title, everything on its screen and unscaled: the logo, its banner and the prompt 32 px left (the logo ran
// 28 px off the right edge); the legal lines in a box the screen's width less 4 px a side, the copyright's second and
// third lines one paragraph wrapped evenly, the last line's lowest pixels 4 px above the bottom: tools/mock_screens.py
// title_fit)
#define TITLE_LOGO_SHIFT   (-32.0f)
#define TITLE_LEGAL_MARGIN 4.0f
#define WRAP_MAX_WORDS     64

// The words of one paragraph (UTF-8) in as few lines no wider than `width` as fit, the longest line as short as can
// be: appended to out, a '\n' before each but the first one out gets. False if a word alone is too wide.
static bool balancedWrap(const GameFont* f, const char* text, float width, char* out, size_t max)
{
	char buf[512];
	snprintf(buf, sizeof(buf), "%s", text);
	const char* words[WRAP_MAX_WORDS];
	int n = 0;
	for (char* p = strtok(buf, " "); p && n < WRAP_MAX_WORDS; p = strtok(NULL, " "))
		words[n++] = p;
	if (n == 0)
		return true;
	// w[i][j]: words i to j - 1 as one line
	static float w[WRAP_MAX_WORDS + 1][WRAP_MAX_WORDS + 1];
	static float best[WRAP_MAX_WORDS + 1][WRAP_MAX_WORDS + 1]; // best[i][k]: the shortest longest line, words i on in k
	static int brk[WRAP_MAX_WORDS + 1][WRAP_MAX_WORDS + 1];    // (and the first line's end)
	char line[512];
	for (int i = 0; i < n; i++) {
		line[0] = 0;
		for (int j = i + 1; j <= n; j++) {
			size_t len = strlen(line);
			snprintf(line + len, sizeof(line) - len, "%s%s", j > i + 1 ? " " : "", words[j - 1]);
			w[i][j] = fontMeasureWidth(f, line);
		}
	}
	for (int k = 1; k <= n; k++)
		for (int i = 0; i < n; i++) {
			best[i][k] = INFINITY;
			brk[i][k] = n;
			if (k == 1) {
				if (w[i][n] <= width)
					best[i][k] = w[i][n];
				continue;
			}
			for (int j = i + 1; j <= n - k + 1 && w[i][j] <= width; j++) {
				float m = fmaxf(w[i][j], best[j][k - 1]);
				if (m < best[i][k]) {
					best[i][k] = m;
					brk[i][k] = j;
				}
			}
		}
	int lines = 1;
	while (lines <= n && best[0][lines] == INFINITY)
		lines++;
	if (lines > n)
		return false;
	for (int i = 0, k = lines; k > 0; k--) {
		int j = brk[i][k];
		for (int q = i; q < j; q++) {
			size_t len = strlen(out);
			const char* sep = q > i ? " " : len ? "\n" : ""; // (a space within a line, a line break before one)
			snprintf(out + len, max - len, "%s%s", sep, words[q]);
		}
		i = j;
	}
	return true;
}

// true: a button was pressed (the press start), false: the app is closing
static bool runTitle(C3D_RenderTarget* top)
{
	FeMenu* m = menuOpen("MainMenu", "TitleScreen"); // (the title covers the main menu's other parts)
	gMenus[0] = m;
	if (!m)
		return aptMainLoop();
	int title = find(m, "TitleScreen", -1), banner = find(m, "StartBanner", -1), label = find(m, "PressAnyButton", -1);
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	// (the 3DS's title layout: see TITLE_LOGO_SHIFT)
	int logo = find(m, "TitleLogo", -1), legal = find(m, "LegalLines", -1);
	if (logo >= 0)
		m->ctl[logo].dx = TITLE_LOGO_SHIFT;
	if (banner >= 0)
		m->ctl[banner].dx = TITLE_LOGO_SHIFT;
	if (label >= 0)
		m->ctl[label].dx = TITLE_LOGO_SHIFT;
	const GameFont* legalFont = legal >= 0 ? font(m->menu.controls[legal].font) : NULL;
	if (legalFont && m->ctl[legal].dialog) {
		Dialog* g = m->ctl[legal].dialog;
		const MenuControlData* d = &m->menu.controls[legal];
		float width = (float)SCREEN_W - 2 * TITLE_LEGAL_MARGIN;
		char text[512], paragraph[512], wrapped[600] = "";
		snprintf(text, sizeof(text), "%s", str("mnuTitleLegal"));
		char* second = strchr(text, '\n');
		char* third = second ? strchr(second + 1, '\n') : NULL;
		if (third)
			*third = ' '; // (the copyright's second and third lines: one paragraph)
		bool ok = true;
		for (char* p = text; p && ok;) {
			char* nl = strchr(p, '\n');
			snprintf(paragraph, sizeof(paragraph), "%.*s", nl ? (int)(nl - p) : (int)strlen(p), p);
			ok = balancedWrap(legalFont, paragraph, width, wrapped, sizeof(wrapped));
			p = nl ? nl + 1 : NULL;
		}
		if (ok) {
			int lines = 1;
			for (const char* q = wrapped; *q; q++)
				lines += *q == '\n';
			g->boxW = width;
			g->boxH = g->textOffsetY * 2 + g->lineOffsetY * (float)lines;
			setDialogText(m, legal, wrapped);
			m->ctl[legal].dx = TITLE_LEGAL_MARGIN - (ox + d->x);
			float last = oy + d->y + g->textOffsetY + g->lineOffsetY * (float)(lines - 1); // (its last baseline)
			m->ctl[legal].dy = ((float)SCREEN_H - TITLE_LEGAL_MARGIN - 3) - last;
		}
	}
	Fade fade = { 1, 0, 2 }; // (the fade in: 0.5 s)
	bool result = false, pressed = false, playedVO = false;
	float timer = 0, leaveTimer = 0;
	int titleVO = audioFind("VO\\TitleScreen");
	audioStopMusic(0);
	while (aptMainLoop()) {
		hidScanInput();
		u32 down = hidKeysDown();
		if (!pressed) {
			// (StateTitleScreen.Tick)
			if (!playedVO) {
				if (titleVO >= 0)
					audioPlay(titleVO, -1);
				playedVO = true;
			}
			float a = snap32(clampd(cos((double)(timer * 4.0f)) * 0.5 + 0.6000000238418579, 0.0, 1.0));
			float a2 = snap32(clampd(cos((double)(timer * 2.0f)) * 0.30000001192092896 + 0.6000000238418579, 0.6000000238418579, 1.0));
			if (label >= 0) {
				m->ctl[label].textColor = withAlpha(m->ctl[label].textColor | 0xFF000000, a);
				m->ctl[label].outlineColor = withAlpha(PRESS_START_OUTLINE, a);
			}
			if (banner >= 0)
				m->ctl[banner].color = withAlpha(C2D_Color32(255, 255, 255, 255), a2);
			timer += FRAME_TIME;
			if ((down & ANY_BUTTON) && fade.level <= 0) {
				if (label >= 0) {
					m->ctl[label].textColor |= 0xFF000000;
					m->ctl[label].outlineColor |= 0xFF000000;
				}
				if (banner >= 0)
					m->ctl[banner].color = C2D_Color32(255, 255, 255, 255);
				playSound("Menus\\MainMenu_Confirm");
				if (titleVO >= 0)
					audioStop(titleVO, true); // (cut off at once, not left to finish its line)
				playSound("VO\\TitlePressStart");
				pressed = true;
				fadeTo(&fade, 1, 0.5f); // (StateFadeToSection: RequestFadeOut(0.5))
			} else if (timer >= 30) { // (to the logo screen, not ported: the title over again)
				timer = 0;
				playedVO = false;
			}
		} else {
			// (StateFadeToSection: the prompt blinking out while the screen fades)
			leaveTimer += FRAME_TIME;
			bool vis = fmod((double)leaveTimer, 0.048) < 0.024000000208616257 && leaveTimer < 0.24f;
			if (label >= 0)
				m->ctl[label].visible = vis;
			if (banner >= 0)
				m->ctl[banner].visible = vis;
			if (fade.level >= 1) {
				result = true;
				break;
			}
		}
		fadeTick(&fade, FRAME_TIME);
		menuTick(m, FRAME_TIME);
		audioTick(FRAME_TIME);
		frameBegin(top);
		if (title >= 0)
			menuDraw(m, ox, oy);
		frameEnd(&fade);
	}
	gMenus[0] = NULL;
	menuClose(m);
	freeUnusedSets();
	return result;
}

// ---- The difficulty select (MainMenu.StateDifficulty, as Arcade's Start Game opens it: the main menu's sky,
// corners and portraits with the Difficulty list; its MenuTitle is hidden from Init on, only its text changes) ----

#define MENU_TEXT_SELECTED   C2D_Color32(255, 251, 63, 255)  // GameColors.TextSelected (and GetMenuSelectionColor's)
#define MENU_TEXT_DESELECTED C2D_Color32(255, 255, 255, 255) // GameColors.TextDeselected

static const char* const kDifficultyIds[3] = { "mnuEasy", "mnuNormal", "mnuHard" }; // (DifficultyItems)

static struct {
	int      selection;
	int      cursorSet, stripesSet;
	uint32_t cursorFrame, stripesFrame;
} gDifficultyList;

// The list's cursor or stripes ("Right" in its set)
static int loadListAnim(const char* path, uint32_t* frame)
{
	int s = loadSet(path, 1);
	int a = s >= 0 ? animFind(&gSets[s].data, "Right") : -1;
	if (a < 0)
		return -1;
	*frame = gSets[s].data.anims[a].firstFrame;
	animLoadAnimSheets(&gSets[s].view, a);
	return s;
}

// SelectionMenuControl.Render (DifficultySelection: items Offset (0, 24) apart, the cursor CursorOffset (192, -6) from
// the selected one and drawn first, the stripes OffCursorOffset (192, -7) from each other one, under its text), its
// items TextSelectionItems (upper case, outlined black: BigAppleEmboss in TextSelected when selected, else
// BigAppleOutline in TextDeselected)
static void drawDifficultyList(FeMenu* m, int i, float x, float y)
{
	(void)m;
	(void)i;
	if (gDifficultyList.cursorSet >= 0) // (its CursorColor: GetMenuSelectionColor)
		animDrawFrameColored(&gSets[gDifficultyList.cursorSet].view, 0, gDifficultyList.cursorFrame, floorf(x + 192),
		                     floorf(y - 6 + 24.0f * (float)gDifficultyList.selection), DEPTH, false, -1, MENU_TEXT_SELECTED);
	for (int k = 0; k < 3; k++) {
		float iy = y + 24.0f * (float)k;
		bool selected = k == gDifficultyList.selection;
		if (!selected && gDifficultyList.stripesSet >= 0)
			animDrawFrame(&gSets[gDifficultyList.stripesSet].view, 0, gDifficultyList.stripesFrame, floorf(x + 192),
			              floorf(iy - 7), DEPTH, false);
		const GameFont* f = font(selected ? "BigAppleEmboss" : "BigAppleOutline");
		if (!f)
			continue;
		char buf[64];
		snprintf(buf, sizeof(buf), "%s", str(kDifficultyIds[k]));
		upper(buf);
		menuDrawTextAligned(f, buf, x, iy, 0, 1, selected ? MENU_TEXT_SELECTED : MENU_TEXT_DESELECTED,
		                    C2D_Color32(0, 0, 0, 255));
	}
}

// Easing.Back.EaseOut
static float easeOutBack(double p)
{
	float num = (float)(1.0 - p);
	return (float)(1.0 - ((double)(num * num * num) - (double)num * sin((double)num * M_PI / 4.0)));
}

// 1: picked (*difficulty), 0: back to the title, -1: the app is closing. From the title (StateFadeToSection: the
// portraits sliding in under a 0.5 s fade in, the music once it's done) or back from the character select (the
// main menu's context again: a second's fade in, the music at once).
static int runDifficulty(C3D_RenderTarget* top, int* difficulty, bool fromTitle)
{
	FeMenu* m = menuOpen("MainMenu", "Background,Header,DifficultyGroup,Portrait");
	gMenus[0] = m;
	if (!m)
		return aptMainLoop() ? 0 : -1;
	FeCtl* c = m->ctl;
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	m->drawSelection = drawDifficultyList;
	gDifficultyList.selection = *difficulty;
	gDifficultyList.cursorSet = loadListAnim("anim/Menu/Common/Cursor/Cursor.anm", &gDifficultyList.cursorFrame);
	gDifficultyList.stripesSet = loadListAnim("anim/Menu/Common/Stripes/Stripes.anm", &gDifficultyList.stripesFrame);
	// (the corner pieces at the 3DS screen's corners, as the button prompts are)
	int header = find(m, "Header", -1), footer = find(m, "Footer", -1);
	if (header >= 0) {
		c[header].dx = -ox;
		c[header].dy = -oy;
	}
	if (footer >= 0) {
		c[footer].dx = ox; // (from the game screen's corner, 480 - 40, to the 3DS's, 400)
		c[footer].dy = oy;
	}
	// (PortraitAnim: the portrait and the characters in it, each from -300 after its own 0.1 to 0.2 s)
	struct { int ctl; float delay, timer; } slides[8];
	int slideCount = 0;
	int portrait = find(m, "Portrait", -1);
	for (int i = 0; fromTitle && portrait >= 0 && i < m->count && slideCount < 8; i++) {
		if (i != portrait && m->menu.controls[i].parent != portrait)
			continue;
		slides[slideCount].ctl = i;
		slides[slideCount].delay = 0.1f + 0.1f * (float)rand() / (float)RAND_MAX;
		slides[slideCount].timer = 0.2f;
		c[i].dx = -300.0f - m->menu.controls[i].x;
		slideCount++;
	}
	Fade fade = { 1, 0, fromTitle ? 2.0f : 1.0f };
	bool music = false, leaving = false;
	int result = -1, leaveResult = 0;
	if (!fromTitle) {
		audioPlayMusic("MISC_Menu_Loop", "MISC_Menu_Intro", true, true, 1);
		music = true;
	}
	while (aptMainLoop()) {
		hidScanInput();
		u32 down = leaving ? 0 : hidKeysDown();
		if (!music && fade.level <= 0) { // (StateMainMenu: the menu's music)
			audioPlayMusic("MISC_Menu_Loop", "MISC_Menu_Intro", true, true, 1);
			music = true;
		}
		if (!leaving && fade.level <= 0) {
			if (down & KEY_UP) { // (SelectionMenuControl.MoveUp / MoveDown: wrapping)
				gDifficultyList.selection = (gDifficultyList.selection + 2) % 3;
				playSound("Menus\\MainMenu_Move");
			} else if (down & KEY_DOWN) {
				gDifficultyList.selection = (gDifficultyList.selection + 1) % 3;
				playSound("Menus\\MainMenu_Move");
			} else if (down & KEY_A) { // (DifficultySetting, then SwitchToContext(CharacterSelect, 1 s))
				playSound("Menus\\MainMenu_Confirm");
				*difficulty = gDifficultyList.selection;
				leaving = true;
				leaveResult = 1;
				fadeTo(&fade, 1, 1);
				audioStopMusic(1);
			} else if (down & KEY_B) { // (Cancel: on to the title, as the main menu's does, StateFadeToSection)
				playSound("Menus\\MainMenu_Back");
				leaving = true;
				leaveResult = 0;
				fadeTo(&fade, 1, 0.5f);
				audioStopMusic(0.5f);
			}
		}
		// (MainMenu.Tick: the portraits sliding in, Easing.EaseOut(-300, 0, Back))
		for (int k = 0; k < slideCount; k++) {
			if (slides[k].delay > 0) {
				slides[k].delay -= FRAME_TIME;
				continue;
			}
			slides[k].timer = fmaxf(slides[k].timer - FRAME_TIME, 0);
			float num = 1.0f - slides[k].timer / 0.2f;
			float px = (float)(-300.0 + 300.0 * (double)easeOutBack(num));
			c[slides[k].ctl].dx = px - m->menu.controls[slides[k].ctl].x;
		}
		fadeTick(&fade, FRAME_TIME);
		menuTick(m, FRAME_TIME);
		audioTick(FRAME_TIME);
		frameBegin(top);
		menuDraw(m, ox, oy);
		drawButtonPrompts(true); // (ToggleMenuActions: Accept and Cancel)
		frameEnd(&fade);
		if (leaving && fade.level >= 1) {
			result = leaveResult;
			break;
		}
	}
	gMenus[0] = NULL;
	menuClose(m);
	freeUnusedSets();
	return result;
}

// ---- The character select (CharacterSelect, its panel 0: the player's CharacterSelectionPanel) ----

enum { PANEL_PRESS_TO_JOIN, PANEL_SELECT_CHARACTER, PANEL_SELECT_PALETTE, PANEL_WAIT_SPAWN, PANEL_READY };
enum { INTRO_NOT_STARTED, INTRO_FLASH_WHITE, INTRO_SELECT_HERO, INTRO_FADE_OUT_SELECT_HERO, INTRO_ANIMATE_PANELS, INTRO_DONE };

typedef struct {
	int  state;
	int  pressToJoin, group, ok, arrow, portrait, palette, paletteArrows, statsBg, lock, powerLevel, powerValue;
	int  name, onlineName, statText[3], stars[3][3];
	int  current;        // CurrentSelection
	int  currentPalette; // CurrentPalette
	int  selected;       // GamePlayerInfo.SelectedCharacter (-1: none)
} Panel;

static const u32 kSelectHeroText[3] = { 0xFFFFFFFF, 0xFF9EFDFF, 0xFF40FBFF }; // (ABGR: C2D_Color32's)
static const u32 kSelectHeroInner[3] = { 0xFFFFFFFF, 0xFF828282, 0xFF000000 };

// CharacterSelect.ApplySelectHeroColor
static void applySelectHeroColor(FeCtl* c, int step)
{
	c->alpha = 1;
	c->textColor = kSelectHeroText[step];
	c->textColor2 = C2D_Color32(255, 255, 255, 255);
	c->innerColor = kSelectHeroInner[step];
	c->outerColor = C2D_Color32(255, 255, 255, 255);
}

static const FeChar* charAt(int i) { return &gChars[(i % gCharCount + gCharCount) % gCharCount]; }

// CharacterInfo.IsValidPalette (a fresh save: the survival palettes locked)
static bool validPalette(const FeChar* ch, int id)
{
	if (id == 0)
		return true;
	for (int k = 0; k < 5; k++)
		if (ch->survivalPalettes[k] == id)
			return false;
	return true;
}

// CharacterSelectionPanel.UpdateCharacterSelection (the menu's mode)
static void panelUpdateSelection(FeMenu* m, Panel* p)
{
	const FeChar* ch = charAt(p->current);
	FeCtl* c = m->ctl;
	snprintf(c[p->name].text, sizeof(c[0].text), "%s", ch->fullName);
	c[p->name].textColor = ch->menuColor;
	if (p->powerLevel >= 0)
		c[p->powerLevel].visible = false; // (arcade: no power level)
	if (p->powerValue >= 0)
		c[p->powerValue].visible = false;
	if (p->lock >= 0)
		c[p->lock].visible = false; // (UpdateLock: every character unlocked)
	char path[96];
	snprintf(path, sizeof(path), "anim/Menu/CharacterSelect/%s/%s.anm", ch->internalName, ch->internalName);
	int row = p->selected >= 0 ? p->currentPalette : 1; // (_playerInfo.SelectedPalette)
	if (c[p->portrait].set < 0 || strcmp(gSets[c[p->portrait].set].path, path) != 0) {
		ctlSetSet(&c[p->portrait], path, row);
		ctlSetSet(&c[p->palette], path, row);
	}
	c[p->statsBg].color = ch->menuColor;
	for (int s = 0; s < 3; s++) {
		c[p->stars[s][0]].color = ch->starA;
		c[p->stars[s][1]].color = ch->starB;
		for (int k = 0; k < 3; k++)
			c[p->stars[s][k]].visible = ch->stats[s] > k;
	}
}

// CharacterSelectionPanel.UpdatePaletteSelection
static void panelUpdatePalette(FeMenu* m, Panel* p)
{
	FeCtl* c = m->ctl;
	if (c[p->portrait].set >= 0) {
		ctlSetSet(&c[p->portrait], gSets[c[p->portrait].set].path, p->currentPalette);
		ctlSetSet(&c[p->palette], gSets[c[p->portrait].set].path, p->currentPalette);
	}
}

static void panelSetCurrent(FeMenu* m, Panel* p, int i)
{
	p->current = (i % gCharCount + gCharCount) % gCharCount;
	panelUpdateSelection(m, p);
}

static void panelChangeState(FeMenu* m, Panel* p, int state)
{
	int previous = p->state;
	p->state = state;
	FeCtl* c = m->ctl;
	const FeChar* ch = charAt(p->current);
	char name[48];
	switch (state) {
	case PANEL_SELECT_CHARACTER:
		c[p->pressToJoin].visible = false;
		c[p->group].visible = true;
		ctlPlay(&c[p->portrait], ch->internalName);
		c[p->ok].visible = false;
		c[p->arrow].visible = true;
		c[p->palette].visible = false;
		c[p->paletteArrows].visible = false;
		if (previous != PANEL_READY && previous != PANEL_SELECT_PALETTE) // (the first character free after its index)
			panelSetCurrent(m, p, p->current);
		break;
	case PANEL_SELECT_PALETTE:
		c[p->ok].visible = false;
		c[p->arrow].visible = false;
		c[p->palette].visible = true;
		c[p->paletteArrows].visible = true;
		if (previous == PANEL_SELECT_CHARACTER) {
			playSound(ch->selectSound);
			snprintf(name, sizeof(name), "%sflash", ch->internalName);
			ctlPlay(&c[p->portrait], name);
			animatorReplay(&c[p->portrait].anim); // (Animator.Reset: its animation from the start)
		}
		break;
	case PANEL_READY:
		c[p->pressToJoin].visible = false;
		c[p->group].visible = true;
		if (previous == PANEL_SELECT_PALETTE) {
			playSound("Menus\\CharacterSelection_Confirm");
			snprintf(name, sizeof(name), "%sflash", ch->internalName);
			ctlPlay(&c[p->portrait], name);
			animatorReplay(&c[p->portrait].anim);
		}
		c[p->ok].visible = true;
		c[p->arrow].visible = false;
		c[p->palette].visible = false;
		c[p->paletteArrows].visible = false;
		break;
	}
}

// CharacterInfo.ApplyNextValidPalette / ApplyPrevValidPalette on the portrait's texture row
static int nextPalette(const FeChar* ch, int id, int rows, int dir)
{
	int min = rows > 0 ? 1 : 0, max = rows > 0 ? rows - 1 : 0;
	for (int guard = 0; guard < 64; guard++) {
		if (dir > 0) {
			id = id + 1 > max ? 0 : id + 1; // (out of range: 0)
			if (id == 0)
				return min;
		} else {
			id = id > min ? id - 1 : max;
			if (id == min)
				return id;
		}
		if (validPalette(ch, id))
			return id;
	}
	return id;
}

// CharacterSelectionPanel's tick for the player's panel (the menu's mode)
static void panelTick(FeMenu* m, Panel* p, u32 down, bool inputEnabled)
{
	const FeChar* ch = charAt(p->current);
	switch (p->state) {
	case PANEL_SELECT_CHARACTER:
		if (p->selected >= 0) {
			panelChangeState(m, p, PANEL_SELECT_PALETTE);
			break;
		}
		if (!inputEnabled)
			break;
		if (down & KEY_UP) {
			panelSetCurrent(m, p, p->current - 1); // (GetPreviousAvailableCharacterIndex)
			playSound("Menus\\CharacterSelection_Move");
		} else if (down & KEY_DOWN) {
			panelSetCurrent(m, p, p->current + 1);
			playSound("Menus\\CharacterSelection_Move");
		} else if (down & KEY_A) {
			panelChangeState(m, p, PANEL_SELECT_PALETTE);
			p->selected = p->current; // (ConfirmCharacter(index, 1))
			p->currentPalette = 1;
			panelUpdatePalette(m, p);
		}
		break;
	case PANEL_SELECT_PALETTE:
		if (p->selected < 0) {
			panelChangeState(m, p, PANEL_SELECT_CHARACTER);
			break;
		}
		if (!inputEnabled)
			break;
		if (down & (KEY_RIGHT | KEY_LEFT)) {
			p->currentPalette = nextPalette(ch, p->currentPalette, paletteRows(&m->ctl[p->portrait]), (down & KEY_RIGHT) ? 1 : -1);
			panelUpdatePalette(m, p);
			playSound("Menus\\CharacterSelection_Move");
		}
		if (down & KEY_A) { // (ConfirmPalette; StartGame)
			panelChangeState(m, p, PANEL_READY);
		}
		if (down & KEY_B) // (CancelCharacter)
			p->selected = -1;
		break;
	case PANEL_READY:
		if (p->selected < 0) {
			panelChangeState(m, p, PANEL_SELECT_CHARACTER);
			break;
		}
		if (inputEnabled && (down & KEY_B))
			panelChangeState(m, p, PANEL_SELECT_PALETTE); // (CancelPalette)
		break;
	}
}

static void panelFind(FeMenu* m, Panel* p, int index)
{
	char name[16];
	snprintf(name, sizeof(name), "Panel%d", index);
	int panel = find(m, name, -1);
	p->pressToJoin = find(m, "PressToJoin", panel);
	p->group = find(m, "CharacterSelectGroup", panel);
	snprintf(name, sizeof(name), "Ok%d", index);
	p->ok = find(m, name, -1);
	p->arrow = find(m, "ArrowUp", p->group);
	p->portrait = find(m, "Portrait", p->group);
	p->palette = find(m, "Palette", p->group);
	p->paletteArrows = find(m, "PaletteArrows", p->group);
	p->statsBg = find(m, "StatsBG", p->group);
	p->lock = find(m, "Lock", p->group);
	p->powerLevel = find(m, "PowerLevel", p->group);
	p->powerValue = find(m, "PowerValue", p->group);
	p->name = find(m, "CharacterName", p->group);
	p->onlineName = find(m, "OnlineName", p->group);
	static const char* const kStats[3] = { "Range", "Speed", "Throw" };
	for (int s = 0; s < 3; s++) {
		p->statText[s] = find(m, kStats[s], p->group);
		for (int k = 0; k < 3; k++) {
			snprintf(name, sizeof(name), "Star%d", k);
			p->stars[s][k] = find(m, name, p->statText[s]);
		}
	}
}

static bool panelValid(const Panel* p)
{
	return p->pressToJoin >= 0 && p->group >= 0 && p->ok >= 0 && p->arrow >= 0 && p->portrait >= 0 && p->palette >= 0 &&
	       p->paletteArrows >= 0 && p->statsBg >= 0 && p->name >= 0 && p->stars[2][2] >= 0;
}

// 1: started (out filled), 0: cancelled (back to the title), -1: the app is closing
static int runCharacterSelect(C3D_RenderTarget* top, FrontendChoice* out)
{
	FeMenu* m = menuOpen("CharacterSelect", NULL);
	gMenus[0] = m;
	if (!m)
		return aptMainLoop() ? 0 : -1;
	Panel panels[MAX_PANELS];
	for (int i = 0; i < MAX_PANELS; i++)
		panelFind(m, &panels[i], i);
	Panel* p = &panels[0];
	if (!panelValid(p)) {
		gMenus[0] = NULL;
		menuClose(m);
		return 0;
	}
	int introGroup = find(m, "Intro", -1), panelAnim = find(m, "PanelAnim", -1), selectHero = find(m, "SelectHero", -1);
	int bg = find(m, "CharacterSelectBackground", -1), findPlayers = find(m, "ButtonFindPlayers", -1);
	int newHero = find(m, "NewHeroPopup", -1), waiting = find(m, "WaitingForPlayers", -1);
	(void)introGroup;
	FeCtl* c = m->ctl;
	// CharacterSelect.Init and Reset
	audioPlayMusic("MISC_Character_Select_Loop", "MISC_Character_Select_Intro", true, false, 1);
	if (newHero >= 0)
		c[newHero].visible = false;
	if (waiting >= 0)
		c[waiting].visible = false;
	if (findPlayers >= 0)
		c[findPlayers].visible = false; // (Find Players: online only)
	c[panelAnim].visible = false;
	c[selectHero].visible = false;
	c[bg].visible = false;
	ctlPlay(&c[bg], "Playerpanelsempty"); // (SetMaxPlayerAllowed(6))
	for (int i = 0; i < MAX_PANELS; i++) {
		Panel* q = &panels[i];
		if (!panelValid(q))
			continue;
		c[q->ok].visible = false;
		c[q->group].visible = false;
		c[q->lock].visible = false;
		c[q->pressToJoin].visible = false; // (no one else can join on the 3DS: no "press start to join")
		if (q->onlineName >= 0)
			c[q->onlineName].visible = false;
		q->state = PANEL_PRESS_TO_JOIN;
		q->selected = -1;
		q->current = 0;
		q->currentPalette = 1;
		if (q->pressToJoin >= 0)
			setDialogText(m, q->pressToJoin, str("mnuPressToJoin"));
	}
	// (the 3DS has one player: only panel 0, moved to the middle of the screen, the other panels gone)
	m->shiftRoot = find(m, "Panel0", -1);
	m->shiftOk = p->ok;
	m->clipA = bg;
	m->clipB = panelAnim;
	m->shiftX = 240.0f - 62.0f; // (the game's screen middle less the first panel's)
	m->shiftY = 135.0f - (12.0f + 204.0f) / 2.0f; // (and its height's: its name at 12 down to its frame's bottom at 204)
	for (int i = 1; i < MAX_PANELS; i++) {
		char name[16];
		snprintf(name, sizeof(name), "Panel%d", i);
		int k = find(m, name, -1);
		if (k >= 0)
			c[k].visible = false;
		if (panels[i].ok >= 0)
			c[panels[i].ok].visible = false;
	}
	// (the player who pressed at the title: panel 0's, picking a character from its first one)
	p->current = 0;
	panelChangeState(m, p, PANEL_SELECT_CHARACTER);
	if (selectHero >= 0)
		snprintf(c[selectHero].text, sizeof(c[0].text), "%s", str("mnuSelectCharacter"));

	int intro = INTRO_NOT_STARTED, heroStep = 0, result = -1;
	float timer = 0;
	Fade fade = { 1, 0, 1 }; // (SwitchToContext: a second's fade in)
	bool leaving = false;
	int leaveResult = 0;
	while (aptMainLoop()) {
		hidScanInput();
		u32 down = leaving ? 0 : hidKeysDown();
		// CharacterSelect.UpdateIntro (StateIntro)
		switch (intro) {
		case INTRO_NOT_STARTED:
			intro++;
			timer = 0.06f;
			break;
		case INTRO_FLASH_WHITE:
			timer -= FRAME_TIME;
			if (timer < 0) {
				intro++;
				heroStep = 0;
				applySelectHeroColor(&c[selectHero], 0);
				c[selectHero].visible = true;
				timer = 0.06f;
				playSound("VO\\Leo\\CharacterSelect");
			}
			break;
		case INTRO_SELECT_HERO:
			timer -= FRAME_TIME;
			if (timer < 0) {
				heroStep++;
				if (heroStep >= 3) {
					intro++;
					heroStep = 0;
					timer = 1.5f;
				} else {
					applySelectHeroColor(&c[selectHero], heroStep);
					timer = 0.06f;
				}
			}
			break;
		case INTRO_FADE_OUT_SELECT_HERO:
			timer -= FRAME_TIME;
			if (timer < 0) {
				heroStep++;
				if (heroStep >= 5) {
					c[selectHero].visible = false;
					c[panelAnim].visible = true;
					ctlPlay(&c[panelAnim], "Panelsappear");
					animatorReplay(&c[panelAnim].anim);
					intro++;
					heroStep = 0;
				} else {
					c[selectHero].alpha = 1.0f - (float)(heroStep + 1) / 5.0f;
				}
				timer = 0.06f;
			}
			break;
		case INTRO_ANIMATE_PANELS:
			if (c[panelAnim].anim.finished) {
				c[panelAnim].visible = false;
				intro++;
				c[bg].visible = true;
			}
			break;
		}
		bool inputEnabled = intro == INTRO_DONE && !leaving && fade.level <= 0;
		// MenuBase: the menu's accept and cancel first (CharacterSelect.Accept / Cancel), then the panels
		if (inputEnabled && (down & KEY_A) && p->state == PANEL_READY) { // (everyone ready: LaunchGame)
			leaving = true;
			leaveResult = 1;
			fadeTo(&fade, 1, 1);
			audioStopMusic(1);
		} else if (inputEnabled && (down & KEY_B) && p->state == PANEL_SELECT_CHARACTER) { // (back to the main menu)
			leaving = true;
			leaveResult = 0;
			fadeTo(&fade, 1, 1);
			audioStopMusic(1);
		} else {
			panelTick(m, p, down, inputEnabled);
		}
		fadeTick(&fade, FRAME_TIME);
		menuTick(m, FRAME_TIME);
		audioTick(FRAME_TIME);
		float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
		frameBegin(top);
		menuDraw(m, ox, oy);
		if (intro == INTRO_DONE) // (ButtonDisplay.ActiveButtons: Accept and Cancel from the panels' arrival on)
			drawButtonPrompts(true);
		if (intro == INTRO_FLASH_WHITE) // (CharacterSelect.Render: the white flash)
			C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, C2D_Color32(255, 255, 255, 255));
		frameEnd(&fade);
		if (leaving && fade.level >= 1) {
			result = leaveResult;
			break;
		}
	}
	if (result == 1) {
		const FeChar* ch = charAt(p->selected);
		snprintf(out->animProject, sizeof(out->animProject), "%s", ch->animProject);
		out->palette = p->currentPalette;
	}
	gMenus[0] = NULL;
	menuClose(m);
	freeUnusedSets();
	return result;
}

// ---- Preloading ----

// The story intro, loaded with the menus when there's room for it (frontendTakeIntro hands it over)
static Ending* gIntro;
#define INTRO_NAME        "StoryIntro"
#define INTRO_SONG        "CS_Intro" // (its music action's)
#define INTRO_BANK        "Story"    // (its sounds' bank: game.c's STORY_BANK)
#define INTRO_MIN_FREE_MB 64 // (its pictures take about 46 MB of graphics memory: that and room to spare)

// A set and all its sheets now, kept until the menus are done
static void preloadSet(const char* path, int row)
{
	int s = loadSet(path, row);
	if (s < 0)
		return;
	animLoadAllSheets(&gSets[s].view);
	gSets[s].pinned = true;
}

// Everything the menus show, loaded behind the black before the title (so nothing loads while they're on screen):
// the title's, the main menu's and the character select's sets with all their sheets, each character's portrait in
// each palette row it can be picked in, the lists' cursor and stripes, the prompts' icons, the fonts; then the story
// intro's pictures, with room enough for them.
static void preloadAll(C3D_RenderTarget* top)
{
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	C3D_FrameEnd(0);
	static const char* const kMenus[][2] = {
		{ "MainMenu", "TitleScreen,Background,Header,DifficultyGroup,Portrait" }, // (runTitle's and runDifficulty's)
		{ "CharacterSelect", NULL },
	};
	for (unsigned k = 0; k < sizeof(kMenus) / sizeof(kMenus[0]); k++) {
		FeMenu* m = menuOpen(kMenus[k][0], kMenus[k][1]);
		if (!m)
			continue;
		for (int i = 0; i < m->count; i++)
			if (m->ctl[i].set >= 0) {
				animLoadAllSheets(&gSets[m->ctl[i].set].view);
				gSets[m->ctl[i].set].pinned = true;
			}
		menuClose(m);
	}
	for (int i = 0; i < gCharCount; i++) {
		char path[96];
		snprintf(path, sizeof(path), "anim/Menu/CharacterSelect/%s/%s.anm", gChars[i].internalName, gChars[i].internalName);
		int s = loadSet(path, 1);
		int rows = s >= 0 ? gSets[s].data.hdr->paletteRows : 0;
		preloadSet(path, 1);
		for (int row = 2; row < rows; row++)
			if (validPalette(&gChars[i], row))
				preloadSet(path, row);
	}
	preloadSet("anim/Menu/Common/Cursor/Cursor.anm", 1);
	preloadSet("anim/Menu/Common/Stripes/Stripes.anm", 1);
	preloadSet("anim/Menu/Common/Icons/Icons.anm", 1);
	static const char* const kFonts[] = { "BigAppleEmboss", "BigAppleOutline", "HamatoYoshiOutline", "NutshellNewsEmboss",
	                                      "NutshellNewsOutline", "AverageJoe" };
	for (unsigned k = 0; k < sizeof(kFonts) / sizeof(kFonts[0]); k++)
		font(kFonts[k]);
	// The menus' music (the main menu's, with its intro, and the character select's) and the story intro's sounds and
	// music (cutscene/StoryIntro.txt's song): all in memory, played from there
	audioPreloadMusic("MISC_Menu_Loop");
	audioPreloadMusic("MISC_Character_Select_Loop");
	audioPreloadMusic(INTRO_SONG);
	audioLoadBank(INTRO_BANK);
	if (!gIntro && linearSpaceFree() >= (u32)INTRO_MIN_FREE_MB * 1024 * 1024) {
		gIntro = endingCreate(INTRO_NAME);
		endingPreload(gIntro);
	}
}

Ending* frontendTakeIntro(void)
{
	Ending* e = gIntro;
	gIntro = NULL;
	return e;
}

bool frontendRun(C3D_RenderTarget* top, FrontendChoice* out)
{
	// (the bottom screen's "Loading..." line, under the memory line, while the menus load)
	printf("\x1b[%d;1HLoading...\x1b[K", MEMORY_LINE_ROW + 2);
	fflush(stdout);
	if (!loadFrontendData()) {
		freeFrontendData();
		printf("\x1b[%d;1H\x1b[K", MEMORY_LINE_ROW + 2);
		return aptMainLoop();
	}
	srand((unsigned)svcGetSystemTick()); // (the portraits' delays)
	audioInit();
	audioLoadBank("Menu");
	loadGlyph(&gButtonA, "ButtonA");
	loadGlyph(&gButtonB, "ButtonB");
	preloadAll(top);
	printf("\x1b[%d;1H\x1b[K", MEMORY_LINE_ROW + 2);
	dataPrintMemoryFree();
	bool ok = false;
	out->difficulty = 1;
	for (bool title = true;;) {
		if (title) {
			if (!runTitle(top))
				break;
			out->difficulty = 1; // (Arcade, Start Game: Normal selected)
		}
		int r = runDifficulty(top, &out->difficulty, title);
		if (r < 0)
			break;
		title = r == 0;
		if (title)
			continue;
		// (the character select's cancel: back to the main menu, here its difficulty list)
		r = runCharacterSelect(top, out);
		if (r < 0)
			break;
		if (r == 1) {
			ok = true;
			break;
		}
	}
	audioStopMusic(0);
	if (!ok) { // (no game to play it in: its intro, banks and songs with it)
		audioExit();
		endingDestroy(gIntro);
		gIntro = NULL;
	} // (else the audio goes on into the game, the story intro's bank and song in it: audioInit keeps them)
	freeGlyph(&gButtonA);
	freeGlyph(&gButtonB);
	freeAllSets();
	freeFrontendData();
	return ok;
}

// ---- The game over (GameOverMenu, arcade: Continue, else Game Over) ----

enum { GAME_OVER_CONTINUE, GAME_OVER_GAME_OVER };

static struct {
	int      selection;
	int      cursorSet, stripesSet;
	uint32_t cursorFrame, stripesFrame;
} gContinueList;

// The list's cursor or stripes, `name` in its set
static int loadListAnimNamed(const char* path, const char* name, uint32_t* frame)
{
	int s = loadSet(path, 1);
	int a = s >= 0 ? animFind(&gSets[s].data, name) : -1;
	if (a < 0)
		return -1;
	*frame = gSets[s].data.anims[a].firstFrame;
	animLoadAnimSheets(&gSets[s].view, a);
	return s;
}

// SelectionMenuControl.Render (ContinueMenuSelection: centered, items Offset (0, 24) apart, the "Center" cursor and
// stripes (0, -6) from them, the cursor drawn first in its CursorColor, white), its items TextSelectionItems (upper
// case, outlined black: BigAppleEmboss in TextSelected when selected, else BigAppleOutline in TextDeselected)
static const char* const kContinueIds[2] = { "mnuContinueContinue", "mnuContinueAbandon" }; // (ContinueMenuItems)

static void drawContinueList(FeMenu* m, int i, float x, float y)
{
	(void)m;
	(void)i;
	if (gContinueList.cursorSet >= 0)
		animDrawFrame(&gSets[gContinueList.cursorSet].view, 0, gContinueList.cursorFrame, floorf(x),
		              floorf(y - 6 + 24.0f * (float)gContinueList.selection), DEPTH, false);
	for (int k = 0; k < 2; k++) {
		float iy = y + 24.0f * (float)k;
		bool selected = k == gContinueList.selection;
		if (!selected && gContinueList.stripesSet >= 0)
			animDrawFrame(&gSets[gContinueList.stripesSet].view, 0, gContinueList.stripesFrame, floorf(x), floorf(iy - 6),
			              DEPTH, false);
		const GameFont* f = font(selected ? "BigAppleEmboss" : "BigAppleOutline");
		if (!f)
			continue;
		char buf[64];
		snprintf(buf, sizeof(buf), "%s", str(kContinueIds[k]));
		upper(buf);
		menuDrawTextAligned(f, buf, x, iy, 1, 1, selected ? MENU_TEXT_SELECTED : MENU_TEXT_DESELECTED,
		                    C2D_Color32(0, 0, 0, 255));
	}
}

int frontendGameOver(C3D_RenderTarget* top, int* continuesLeft)
{
	if (!loadFrontendData()) {
		freeFrontendData();
		return aptMainLoop() ? 0 : -1;
	}
	srand((unsigned)svcGetSystemTick()); // (the game over line's pick)
	audioLoadBank("Menu");
	loadGlyph(&gButtonA, "ButtonA");
	loadGlyph(&gButtonB, "ButtonB");
	int result = -1;
	FeMenu* m = menuOpen("GameOver", NULL);
	gMenus[0] = m;
	if (m) {
		FeCtl* c = m->ctl;
		float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
		m->drawSelection = drawContinueList;
		gContinueList.selection = 0;
		gContinueList.cursorSet = loadListAnimNamed("anim/Menu/Common/Cursor/Cursor.anm", "Center",
		                                            &gContinueList.cursorFrame);
		gContinueList.stripesSet = loadListAnimNamed("anim/Menu/Common/Stripes/Stripes.anm", "Center",
		                                             &gContinueList.stripesFrame);
		// (the corner pieces at the 3DS screen's corners, as the button prompts are)
		int header = find(m, "Header", -1), footer = find(m, "Footer", -1);
		if (header >= 0) {
			c[header].dx = -ox;
			c[header].dy = -oy;
		}
		if (footer >= 0) {
			c[footer].dx = ox;
			c[footer].dy = oy;
		}
		int continueGroup = find(m, "ContinueGroup", -1), gameOverGroup = find(m, "GameOverGroup", -1);
		int remaining = find(m, "RemainingContinues", -1), gameOverList = find(m, "GameOverMenuSelection", -1);
		int title = find(m, "MenuTitle", -1), continueTitle = find(m, "ContinueTitle", -1);
		if (title >= 0)
			snprintf(c[title].text, sizeof(c[0].text), "%s", str("mnuGameOver"));
		if (continueTitle >= 0)
			snprintf(c[continueTitle].text, sizeof(c[0].text), "%s", str("mnuContinueTitle"));
		// (on the 3DS the text is centered on its screen's height: the titles' tops to the continues line's bottom,
		// game y 7 to 223, are 15 + 8 px above the screen's top once centered on the game screen, so all of it 20 px
		// lower: 12 px clear above and below)
		const float textShiftY = 20;
		int continueList = find(m, "ContinueMenuSelection", -1);
		int shifted[4] = { title, continueTitle, remaining, continueList };
		for (int k = 0; k < 4; k++)
			if (shifted[k] >= 0)
				c[shifted[k]].dy = textShiftY;
		// Init: both groups hidden (and the score windows: no leaderboards here); Reset: arcade, the menu's list
		// hidden, Continue with continues left, else Submitting (here straight to Game Over: no leaderboards)
		for (int i = 0; i < m->count; i++)
			if (!strcmp(m->menu.controls[i].type, "NinePatchControl"))
				c[i].visible = false;
		if (gameOverList >= 0)
			c[gameOverList].visible = false;
		int state = *continuesLeft > 0 ? GAME_OVER_CONTINUE : GAME_OVER_GAME_OVER;
		if (continueGroup >= 0)
			c[continueGroup].visible = state == GAME_OVER_CONTINUE;
		if (gameOverGroup >= 0)
			c[gameOverGroup].visible = state == GAME_OVER_GAME_OVER;
		bool playedContinueTrack = false, playedGameOver = false;
		float delayGameOverSound = state == GAME_OVER_GAME_OVER ? 0.5f : 0;
		Fade fade = { 1, 0, 1 }; // (SwitchToContext: a second's fade in)
		bool leaving = false;
		int leaveResult = 0;
		while (aptMainLoop()) {
			hidScanInput();
			u32 down = leaving || fade.level > 0 ? 0 : hidKeysDown();
			if (state == GAME_OVER_CONTINUE) {
				// StateContinue.Tick: its music once
				if (!playedContinueTrack) {
					audioPlayMusic("MISC_Continue", "", false, false, 1);
					playedContinueTrack = true;
				}
				if (down & KEY_UP) // (MoveUp / MoveDown: wrapping, no sound)
					gContinueList.selection = (gContinueList.selection + 1) % 2;
				else if (down & KEY_DOWN)
					gContinueList.selection = (gContinueList.selection + 1) % 2;
				else if (down & KEY_A) {
					if (gContinueList.selection == 0) { // (a continue less, the stage again: SwitchToStage)
						(*continuesLeft)--;
						leaving = true;
						leaveResult = 1;
						fadeTo(&fade, 1, 1);
						audioStopMusic(1);
					} else { // (Submitting, here at once Game Over)
						state = GAME_OVER_GAME_OVER;
						delayGameOverSound = 0.5f;
						if (continueGroup >= 0)
							c[continueGroup].visible = false;
						if (gameOverGroup >= 0)
							c[gameOverGroup].visible = true;
					}
				}
			} else if (down & KEY_A) { // (ExitToArcadeResults: the leaderboard, here the title)
				leaving = true;
				leaveResult = 0;
				fadeTo(&fade, 1, 1);
				audioStopMusic(1);
			}
			// GameOverMenu.Tick: half a second into Game Over, its music and a random hero's line
			if (delayGameOverSound > 0 && !playedGameOver) {
				delayGameOverSound -= FRAME_TIME;
				if (delayGameOverSound <= 0) {
					playedGameOver = true;
					audioPlayMusic("MISC_Game_Over", "", false, false, 1);
					static const char* const kLines[] = { "VO\\Leo\\GameOver", "VO\\Michelangelo\\GameOver",
					                                       "VO\\Raphael\\GameOver", "VO\\Donatello\\GameOver" };
					playSound(kLines[rand() % 4]);
				}
			}
			fadeTick(&fade, FRAME_TIME);
			menuTick(m, FRAME_TIME);
			audioTick(FRAME_TIME);
			frameBegin(top);
			menuDraw(m, ox, oy);
			if (remaining >= 0 && shown(m, remaining)) { // (FloatTextControl: its format with the value, upper case)
				const MenuControlData* d = &m->menu.controls[remaining];
				const GameFont* f = font(d->font);
				char buf[96], count[16];
				snprintf(count, sizeof(count), "%d", *continuesLeft);
				const char* fmt = str("mnuContinueRemainingContinues");
				const char* at = strstr(fmt, "{0}");
				if (at)
					snprintf(buf, sizeof(buf), "%.*s%s%s", (int)(at - fmt), fmt, count, at + 3);
				else
					snprintf(buf, sizeof(buf), "%s", fmt);
				upper(buf);
				if (f)
					menuDrawTextAligned(f, buf, ox + d->x, oy + d->y + c[remaining].dy, 1, 1, c[remaining].textColor,
					                    c[remaining].outlineColor);
			}
			drawButtonPrompts(false); // (ActiveButtons: Accept)
			frameEnd(&fade);
			if (leaving && fade.level >= 1) {
				result = leaveResult;
				break;
			}
		}
	}
	gMenus[0] = NULL;
	menuClose(m);
	freeGlyph(&gButtonA);
	freeGlyph(&gButtonB);
	freeAllSets();
	freeFrontendData();
	audioFreeBanks();
	return result;
}
