#include "titlecard.h"

#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "data.h"
#include "menu.h"

#define HUD_W    480
#define HUD_H    270
#define SCREEN_W 400
#define SCREEN_H 240
#define DEPTH    0.9f

// One of the card's animated controls: its set (its own copy), its animator.
typedef struct {
	int      ctl;
	AnimSet  data, view; // (the card's sets are loaded for it and freed with it)
	bool     hasData, hasView, eager;
	Animator anim;
} CardAnim;

struct TitleCard {
	Menu     menu;
	CardAnim background, boss, header, footer;
	int      episodeNumber, episodeTitle, location, locationName;
	char     numberText[32], titleText[64], locationTitle[32], locationText[64], vo[64];
	const GameFont* (*font)(const char* name);
};

static void upper(char* s)
{
	for (; *s; s++)
		*s = (char)(*s >= 'a' && *s <= 'z' ? *s - 'a' + 'A' : *s);
}

// The control's animation set, loaded: the title cards' (one big set of every stage's) only for its own
// animations, the header's and footer's whole.
static bool loadAnim(TitleCard* tc, CardAnim* a, int ctl, bool lazy)
{
	a->ctl = ctl;
	if (ctl < 0 || !tc->menu.ext)
		return false;
	const MenuControlExt* e = &tc->menu.ext[ctl];
	if (!e->animPath[0])
		return false;
	if (lazy) {
		size_t size;
		void* blob = dataReadFile(e->animPath, &size);
		if (!blob || !animDataParse(&a->data, blob, size))
			return false;
		a->hasData = true;
		if (!animLoadSheets(&a->view, &a->data, e->palette))
			return false;
		a->hasView = true;
		animatorInit(&a->anim, &a->data);
		int i = e->startAnim[0] ? animFind(&a->data, e->startAnim) : 0;
		if (i >= 0) {
			animatorSetAnim(&a->anim, i);
			animLoadAnimSheets(&a->view, i);
		}
	} else {
		if (!animLoad(&a->view, e->animPath, e->palette))
			return false;
		a->hasView = a->eager = true;
		animatorInit(&a->anim, &a->view);
		int i = e->startAnim[0] ? animFind(&a->view, e->startAnim) : 0;
		if (i >= 0)
			animatorSetAnim(&a->anim, i);
	}
	return true;
}

static void freeAnim(CardAnim* a)
{
	if (a->eager) {
		animFree(&a->view);
	} else {
		if (a->hasView)
			animFreeSheets(&a->view);
		if (a->hasData)
			animDataFree(&a->data);
	}
	memset(a, 0, sizeof(*a));
}

// menu/TitleCards.txt: the "format" line (the episode number's format, the location's title) and the stage's.
static bool readStage(TitleCard* tc, int stage)
{
	size_t size;
	char* text = dataReadFile("menu/TitleCards.txt", &size);
	if (!text)
		return false;
	char* t = realloc(text, size + 1);
	if (!t) {
		free(text);
		return false;
	}
	t[size] = 0;
	bool found = false;
	char format[32] = "{0}";
	for (char* line = strtok(t, "\n"); line; line = strtok(NULL, "\n")) {
		char* f[4] = { line, NULL, NULL, NULL };
		for (int k = 1; k < 4; k++) {
			char* tab = f[k - 1] ? strchr(f[k - 1], '\t') : NULL;
			if (tab) {
				*tab = 0;
				f[k] = tab + 1;
			}
		}
		if (!strcmp(f[0], "format")) {
			snprintf(format, sizeof(format), "%s", f[1] ? f[1] : "{0}");
			snprintf(tc->locationTitle, sizeof(tc->locationTitle), "%s", f[2] ? f[2] : "");
		} else if (atoi(f[0]) == stage && f[1] && f[2]) {
			snprintf(tc->titleText, sizeof(tc->titleText), "%s", f[1]);
			snprintf(tc->locationText, sizeof(tc->locationText), "%s", f[2]);
			snprintf(tc->vo, sizeof(tc->vo), "%s", f[3] ? f[3] : "");
			found = tc->titleText[0] != 0;
		}
	}
	free(t);
	// (EpisodeNumber: FormatLocID "lvlEpisodeNumber" with the stage's number)
	const char* at = strstr(format, "{0}");
	if (at)
		snprintf(tc->numberText, sizeof(tc->numberText), "%.*s%d%s", (int)(at - format), format, stage, at + 3);
	else
		snprintf(tc->numberText, sizeof(tc->numberText), "%s", format);
	return found;
}

// The card's pictures and texts' controls: its picture (a stage's or a dimension's control) with what's over it (the
// boss, the dimension's crystal), the header with its footer and texts
static void setUp(TitleCard* tc, int card, const char* over)
{
	loadAnim(tc, &tc->background, card, true);
	loadAnim(tc, &tc->boss, menuFind(&tc->menu, over, card), true);
	int header = menuFind(&tc->menu, "Header", -1);
	loadAnim(tc, &tc->header, header, false);
	loadAnim(tc, &tc->footer, menuFind(&tc->menu, "Footer", header), false);
	tc->episodeNumber = menuFind(&tc->menu, "EpisodeNumber", header);
	tc->episodeTitle = menuFind(&tc->menu, "EpisodeTitle", header);
	tc->location = menuFind(&tc->menu, "Location", header);
	tc->locationName = menuFind(&tc->menu, "LocationName", header);
	upper(tc->numberText); // (their Case: uppercase)
	upper(tc->locationText);
}

TitleCard* titleCardCreate(int stage, const GameFont* (*font)(const char* name))
{
	TitleCard* tc = calloc(1, sizeof(TitleCard));
	if (!tc)
		return NULL;
	tc->font = font;
	char name[16];
	snprintf(name, sizeof(name), "Stage_%02d", stage);
	if (!menuLoad(&tc->menu, "TitleCard") || !readStage(tc, stage) || menuFind(&tc->menu, name, -1) < 0) {
		titleCardDestroy(tc);
		return NULL;
	}
	char bossName[16];
	snprintf(bossName, sizeof(bossName), "Boss_%02d", stage);
	setUp(tc, menuFind(&tc->menu, name, -1), bossName);
	return tc;
}

// menu/SurvivalStrings.txt's text for an id ("" if it hasn't it)
static void survivalString(const char* text, const char* id, char* out, size_t size)
{
	out[0] = 0;
	size_t n = strlen(id);
	for (const char* line = text; line && *line;) {
		const char* end = strchr(line, '\n');
		if (!strncmp(line, id, n) && line[n] == '\t') {
			size_t len = (end ? (size_t)(end - line) : strlen(line)) - n - 1;
			if (len > 0 && line[n + 1 + len - 1] == '\r')
				len--;
			snprintf(out, size, "%.*s", (int)len, line + n + 1);
			return;
		}
		line = end ? end + 1 : NULL;
	}
}

TitleCard* titleCardCreateSurvival(const char* dimension, const GameFont* (*font)(const char* name))
{
	TitleCard* tc = calloc(1, sizeof(TitleCard));
	if (!tc)
		return NULL;
	tc->font = font;
	char name[48], crystal[48], dimensionId[48];
	snprintf(name, sizeof(name), "SurvivalDimension%s", dimension);
	snprintf(crystal, sizeof(crystal), "Crystal%s", dimension);
	snprintf(dimensionId, sizeof(dimensionId), "mnuDimension%s", dimension);
	size_t size;
	char* raw = dataReadFile("menu/SurvivalStrings.txt", &size);
	char* text = raw ? realloc(raw, size + 1) : NULL;
	if (!text) {
		free(raw);
	} else {
		text[size] = 0;
		survivalString(text, "mnuSurvivalLoadingTravel", tc->titleText, sizeof(tc->titleText));
		survivalString(text, "mnuSurvivalDimension", tc->locationTitle, sizeof(tc->locationTitle));
		survivalString(text, dimensionId, tc->locationText, sizeof(tc->locationText));
		free(text);
	}
	if (!menuLoad(&tc->menu, "TitleCard") || menuFind(&tc->menu, name, -1) < 0) {
		titleCardDestroy(tc);
		return NULL;
	}
	setUp(tc, menuFind(&tc->menu, name, -1), crystal); // (no episode number: hidden)
	return tc;
}

void titleCardDestroy(TitleCard* tc)
{
	titleCardBottomFade(1); // (its bottom screen picture, if still held back: shown)
	if (!tc)
		return;
	freeAnim(&tc->background);
	freeAnim(&tc->boss);
	freeAnim(&tc->header);
	freeAnim(&tc->footer);
	menuFree(&tc->menu);
	free(tc);
}

const char* titleCardVO(const TitleCard* tc) { return tc ? tc->vo : ""; }

void titleCardTick(TitleCard* tc, float dt)
{
	if (!tc)
		return;
	CardAnim* anims[4] = { &tc->background, &tc->boss, &tc->header, &tc->footer };
	for (int i = 0; i < 4; i++)
		if (anims[i]->hasView)
			animatorTick(&anims[i]->anim, dt);
}

static void drawAnim(const TitleCard* tc, const CardAnim* a, float ox, float oy)
{
	if (!a->hasView || a->ctl < 0)
		return;
	const MenuControlData* d = &tc->menu.controls[a->ctl];
	animDrawFrame(&a->view, 0, animatorFrame(&a->anim), floorf(ox + d->x), floorf(oy + d->y), DEPTH, false);
}

static void drawText(const TitleCard* tc, int ctl, const char* text, float ox, float oy)
{
	if (ctl < 0)
		return;
	const MenuControlData* d = &tc->menu.controls[ctl];
	const GameFont* f = tc->font(d->font);
	menuDrawTextAligned(f, text, ox + d->x, oy + d->y, d->alignment, d->scale > 0 ? d->scale : 1,
	                    menuColor(d->textColor), menuColor(d->outlineColor));
}

void titleCardDraw(const TitleCard* tc, float fade)
{
	if (!tc)
		return;
	// The game's screen centered across the 3DS's, its top at the top (the card's text is in its upper part: only
	// the art below it is cut)
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = 0;
	drawAnim(tc, &tc->background, ox, oy);
	drawAnim(tc, &tc->boss, ox, oy);
	// The header in the screen's top left corner, the footer in its bottom right
	drawAnim(tc, &tc->header, 0, 0);
	drawAnim(tc, &tc->footer, (float)(SCREEN_W - HUD_W), (float)(SCREEN_H - HUD_H));
	drawText(tc, tc->episodeNumber, tc->numberText, ox, oy);
	if (tc->episodeTitle >= 0) {
		const MenuControlData* d = &tc->menu.controls[tc->episodeTitle];
		char title[sizeof(tc->titleText)]; // (a MenuTitleHeader: DisplayedTitle, upper case)
		snprintf(title, sizeof(title), "%s", tc->titleText);
		upper(title);
		menuDrawTitle(tc->font(d->font), title, ox + d->x, oy + d->y, d->alignment, d->scale > 0 ? d->scale : 1,
		              menuColor(d->textColor), menuColor(d->textColor2), menuColor(d->innerOutlineColor),
		              menuColor(d->outerOutlineColor));
	}
	drawText(tc, tc->location, tc->locationTitle, ox, oy);
	drawText(tc, tc->locationName, tc->locationText, ox, oy);
	// ColorFadeFX: black over it
	if (fade > 0)
		C2D_DrawRectSolid(0, 0, 1, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, (u8)(255 * (fade > 1 ? 1 : fade))));
}

// ---- The bottom screen's picture ----

#define BOTTOM_W 320
#define BOTTOM_H 240

static bool     gBottomShown;
static uint8_t* gBottomGrey;  // the picture held back for the card's fade in (titleCardBottomFade), or NULL
static float    gBottomShade = -1; // (the shade last written: -1 none)
// The fade out at the stage's end (titleCardBottomFadeOut): the picture read back off the screen, the shade last
// written, and where it's at (0 not begun, 1 fading, 2 done: black)
static uint8_t* gBottomOutGrey;
static float    gBottomOutShade;
static int      gBottomOut;
// A screen's own picture (bottomPictureShow: a menu's, the How To Play's, the world map's), its grey, and the shade
// last written (bottomShade's; -1 none yet: the screen as it was kept)
static uint8_t* gPictureGrey;
static int      gPictureShade = -1;

bool titleCardBottomShown(void) { return gBottomShown; }

// (whatever picture's held, a card's or a screen's: done with, the next one in its place)
static void bottomForget(void)
{
	free(gBottomGrey);
	gBottomGrey = NULL;
	gBottomShade = -1;
	free(gBottomOutGrey);
	gBottomOutGrey = NULL;
	gBottomOut = 0;
	gBottomShown = false;
	free(gPictureGrey);
	gPictureGrey = NULL;
	gPictureShade = -1;
}

// The 64 greys at `k` (255: themselves) as the 3DS's own RGB565 of a grey has them: the green all 6 bits, red and blue
// its top 5
static void bottomShades(u16 out[64], u32 k)
{
	for (u32 g = 0; g < 64; g++) {
		u32 v = (g * k + 127) / 255;
		out[g] = (u16)(((v >> 1) << 11) | (v << 5) | (v >> 1));
	}
}

// The shade of a picture at `shown` (0 black, 1 itself: what's left of the card's ColorFadeFX black over it, or of
// the context's fade to black, the top screen's u8 alpha): 0 .. 255
static u32 bottomShade(float shown)
{
	return 255u - (u8)(255.0f * (1.0f - (shown < 0 ? 0 : shown > 1 ? 1 : shown)));
}

// A picture on the screen at `shown` (bottomShade's), from its grey (the green's 6 bits)
static void bottomWrite(const uint8_t* grey, float shown)
{
	u16 fbW, fbH;
	u16* fb = (u16*)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &fbW, &fbH);
	if (!fb || !grey)
		return;
	u32 count = (u32)fbW * fbH, k = bottomShade(shown);
	// (each pixel from the 64 shades, four greys a read: a sum for each pixel took 5.8 ms a frame of the fade on Azahar's
	// Old 3DS, this 2.4; the console dropped a frame or two as the stage's end began)
	u16 shade[64];
	bottomShades(shade, k);
	u32 i = 0;
	for (; i + 4 <= count; i += 4) {
		u32 w;
		memcpy(&w, grey + i, 4);
		u32 lo = shade[w & 63] | (u32)shade[(w >> 8) & 63] << 16;
		u32 hi = shade[(w >> 16) & 63] | (u32)shade[(w >> 24) & 63] << 16;
		memcpy(fb + i, &lo, 4);
		memcpy(fb + i + 2, &hi, 4);
	}
	for (; i < count; i++)
		fb[i] = shade[grey[i] & 63];
	GSPGPU_FlushDataCache(fb, count * 2);
}

// The bottom screen's grey, a byte a pixel (NULL: another format, no room, or a pixel that isn't grey: not the grey
// its green says, as bottomShades has it)
static uint8_t* bottomGrey(const u16* px, u32 count)
{
	uint8_t* grey = malloc(count);
	if (!grey)
		return NULL;
	u16 itself[64];
	bottomShades(itself, 255);
	u32 i = 0;
	for (; i + 4 <= count; i += 4) { // (four pixels at once, as two words)
		u32 a, b;
		memcpy(&a, px + i, 4);
		memcpy(&b, px + i + 2, 4);
		u32 g0 = (a >> 5) & 63, g1 = (a >> 21) & 63, g2 = (b >> 5) & 63, g3 = (b >> 21) & 63;
		if (a != (itself[g0] | (u32)itself[g1] << 16) || b != (itself[g2] | (u32)itself[g3] << 16))
			break;
		u32 w = g0 | g1 << 8 | g2 << 16 | g3 << 24;
		memcpy(grey + i, &w, 4);
	}
	for (; i < count; i++) {
		u32 g = (px[i] >> 5) & 63;
		if (px[i] != itself[g]) {
			free(grey);
			return NULL;
		}
		grey[i] = (uint8_t)g;
	}
	return grey;
}

// The title cards' greys: all 22 cards' pictures, as the bottom screen shows them, have only these (of the 64), dark;
// each's share of all their pixels, summed up to it, out of 65536 (measured off the screen in Azahar)
static const uint8_t  kCardGreys[9] = { 4, 6, 8, 10, 12, 14, 16, 18, 20 };
static const uint32_t kCardShares[9] = { 8102, 16547, 25509, 35133, 46355, 56182, 62731, 65097, 65536 };

// A picture in colour off the screen made grey as the title cards' are, a byte a pixel: its pixels ranked by their
// luma (Rec. 601's), then given the cards' greys in the cards' shares, the darkest first (so every picture as dark as
// they are, whatever its own colours); NULL: no room
static uint8_t* bottomLuma(const u16* px, u32 count)
{
	uint8_t* grey = malloc(count);
	if (!grey || !count)
		return grey;
	u32 hist[256] = { 0 };
	for (u32 i = 0; i < count; i++) {
		u32 p = px[i], r = p >> 11, g = (p >> 5) & 63, b = p & 31;
		r = r << 3 | r >> 2;
		g = g << 2 | g >> 4;
		b = b << 3 | b >> 2;
		u32 y = (77 * r + 150 * g + 29 * b + 128) >> 8;
		grey[i] = (uint8_t)y;
		hist[y]++;
	}
	uint8_t card[256]; // (each luma's grey: the first of the cards' whose share reaches the pixels up to it)
	u32 below = 0, k = 0;
	for (u32 y = 0; y < 256; y++) {
		below += hist[y];
		u32 share = (u32)(((u64)below * 65536 + count / 2) / count);
		while (k < 8 && kCardShares[k] < share)
			k++;
		card[y] = kCardGreys[k];
	}
	for (u32 i = 0; i < count; i++)
		grey[i] = card[grey[i]];
	return grey;
}

// A picture drawn onto the bottom screen in a frame of its own: `draw` in a 320x240 target cleared to `clear`, for
// this alone and gone once it's drawn (none kept in the graphics memory meanwhile). `kept`: the screen as it was
// before, its pixels (RGB565 only; NULL: another format, or no room for it, cleared then). False: not drawn (no screen,
// no room for the target), the screen cleared.
static bool bottomDraw(u32 clear, void (*draw)(const void* ctx), const void* ctx, uint8_t** kept)
{
	*kept = NULL;
	u16 fbW, fbH;
	u8* fb = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &fbW, &fbH);
	GSPGPU_FramebufferFormat format = gfxGetScreenFormat(GFX_BOTTOM);
	u32 fbBytes = (u32)fbW * fbH * gspGetBytesPerPixel(format);
	C3D_RenderTarget* t = C3D_RenderTargetCreate(GSP_SCREEN_WIDTH, GSP_SCREEN_HEIGHT_BOTTOM, GPU_RB_RGBA8, -1);
	if (!fb || !t) {
		if (t)
			C3D_RenderTargetDelete(t);
		consoleClear();
		return false;
	}
	uint8_t* copy = format == GSP_RGB565_OES ? malloc(fbBytes) : NULL;
	if (copy)
		memcpy(copy, fb, fbBytes);
	else
		consoleClear();
	C3D_RenderTargetSetOutput(t, GFX_BOTTOM, GFX_LEFT,
	                          GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
	                          GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(format) |
	                          GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
	// (the clear's writes out of the CPU's cache first, so none of them lands over the picture later)
	GSPGPU_FlushDataCache(fb, fbBytes);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	animNextFrame();
	C2D_TargetClear(t, clear);
	C2D_SceneBegin(t);
	draw(ctx);
	C3D_FrameEnd(0);
	C3D_FrameSync(); // (the frame and its transfer to the screen done: the target can go)
	C3D_RenderTargetDelete(t);
	GSPGPU_InvalidateDataCache(fb, fbBytes); // (and none of the screen's old pixels left in the CPU's cache)
	*kept = copy;
	return true;
}

void titleCardBottomFade(float shown)
{
	if (!gBottomGrey)
		return;
	if (shown < 0)
		shown = 0;
	// (the fade's first write: the loading line kept on the screen till now gone, the console's cursor home, so its
	// own every-so-often clear, for when something's been printed, leaves the picture be)
	if (gBottomShade < 0)
		consoleClear();
	if (shown >= 1) { // (in: the picture as drawn, its copy gone)
		bottomWrite(gBottomGrey, 1);
		free(gBottomGrey);
		gBottomGrey = NULL;
		gBottomShade = -1;
		return;
	}
	if (shown != gBottomShade) {
		bottomWrite(gBottomGrey, shown);
		gBottomShade = shown;
	}
}

void titleCardBottomFadeOut(float shown)
{
	if (!gBottomShown || gBottomOut == 2)
		return;
	if (gBottomOut == 0) {
		titleCardBottomFade(1); // (its fade in, if not done: in full first)
		u16 fbW, fbH;
		const u16* px = (const u16*)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &fbW, &fbH);
		gBottomOutGrey = px && gfxGetScreenFormat(GFX_BOTTOM) == GSP_RGB565_OES ? bottomGrey(px, (u32)fbW * fbH) : NULL;
		if (!gBottomOutGrey) { // (not the picture alone, say text printed over it: black at once)
			consoleClear();
			gBottomOut = 2;
			return;
		}
		gBottomOut = 1;
		gBottomOutShade = 1;
	}
	if (shown < 0)
		shown = 0;
	if (shown != gBottomOutShade) {
		bottomWrite(gBottomOutGrey, shown);
		gBottomOutShade = shown;
	}
	if (shown <= 0) { // (out: black, its copy kept as the screen's picture, the stage's cutscenes' (bottomPictureFade))
		free(gPictureGrey);
		gPictureGrey = gBottomOutGrey;
		gPictureShade = 0;
		gBottomOutGrey = NULL;
		gBottomOut = 2;
	}
}

static void cardBackgroundDraw(const void* ctx)
{
	const TitleCard* tc = ctx;
	drawAnim(tc, &tc->background, -(float)((HUD_W - BOTTOM_W) / 2), -(float)((HUD_H - BOTTOM_H) / 2));
}

bool titleCardShowOnBottom(const TitleCard* tc)
{
	bottomForget(); // (a picture still held: done with, this one's in its place; one fading out the same)
	if (!tc || !tc->background.hasView || tc->background.ctl < 0) {
		consoleClear();
		return false;
	}
	// (the screen as it is, the loading line on it: back on it once the picture's read, kept there while the stage
	// loads; without the room for it, the line's gone now)
	uint8_t* kept;
	if (!bottomDraw(C2D_Color32(0, 0, 0, 255), cardBackgroundDraw, tc, &kept))
		return false;
	u16 fbW, fbH;
	u8* fb = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &fbW, &fbH);
	u32 fbBytes = (u32)fbW * fbH * gspGetBytesPerPixel(gfxGetScreenFormat(GFX_BOTTOM));
	gBottomShown = true;
	// Held back until the card fades in (titleCardBottomFade), the screen as it was meanwhile (the loading line): its
	// pixels kept a byte each (the cards' pictures are all grey; one that isn't, or another screen format, is just
	// shown now)
	if (kept) {
		uint8_t* grey = bottomGrey((const u16*)fb, (u32)fbW * fbH);
		if (grey) {
			gBottomGrey = grey;
			gBottomShade = -1;
			memcpy(fb, kept, fbBytes);
			GSPGPU_FlushDataCache(fb, fbBytes);
		} else { // (shown now: the console's cursor home, the picture back over the clear)
			memcpy(kept, fb, fbBytes);
			consoleClear();
			memcpy(fb, kept, fbBytes);
			GSPGPU_FlushDataCache(fb, fbBytes);
		}
		free(kept);
	}
	return true;
}

// ---- A screen's own picture on the bottom screen (the main menu's, the character select's, the How To Play's, the
// world map's) ----

// (a card's picture, `card`: its own greys as they are, if it's all grey)
static bool pictureShow(u32 clear, void (*draw)(const void* ctx), const void* ctx, bool card)
{
	bottomForget();
	uint8_t* kept;
	if (!bottomDraw(clear, draw, ctx, &kept))
		return false;
	u16 fbW, fbH;
	u16* fb = (u16*)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &fbW, &fbH);
	u32 count = (u32)fbW * fbH;
	if (gfxGetScreenFormat(GFX_BOTTOM) == GSP_RGB565_OES) {
		gPictureGrey = card ? bottomGrey(fb, count) : NULL;
		if (!gPictureGrey)
			gPictureGrey = bottomLuma(fb, count);
	}
	if (!gPictureGrey) { // (no room for it, or another screen format: none)
		free(kept);
		consoleClear();
		return false;
	}
	// Held back until the screen's fade brings it in (bottomPictureFade), the screen as it was meanwhile (a loading
	// line); without the room to have kept it, black
	if (kept) {
		memcpy(fb, kept, count * 2);
		GSPGPU_FlushDataCache(fb, count * 2);
		free(kept);
	} else {
		bottomWrite(gPictureGrey, 0);
	}
	gPictureShade = -1;
	return true;
}

bool bottomPictureShow(u32 clear, void (*draw)(const void* ctx), const void* ctx)
{
	return pictureShow(clear, draw, ctx, false);
}

bool bottomPictureCard(int stage, const char* dimension)
{
	TitleCard* tc = dimension ? titleCardCreateSurvival(dimension, NULL) : titleCardCreate(stage, NULL); // (no text drawn)
	bool shown = tc && tc->background.hasView && tc->background.ctl >= 0 &&
	             pictureShow(C2D_Color32(0, 0, 0, 255), cardBackgroundDraw, tc, true);
	titleCardDestroy(tc); // (its picture's not its own: nothing of it held)
	return shown;
}

void bottomPictureFade(float shown)
{
	if (!gPictureGrey)
		return;
	int k = (int)bottomShade(shown);
	// (the first write: what was kept on the screen till now gone, the console's cursor home, so its own every-so-often
	// clear, for when something's been printed, leaves the picture be)
	if (gPictureShade < 0)
		consoleClear();
	if (k != gPictureShade) {
		bottomWrite(gPictureGrey, shown);
		gPictureShade = k;
	}
}

void bottomPictureDone(void)
{
	if (!gPictureGrey)
		return;
	free(gPictureGrey);
	gPictureGrey = NULL;
	gPictureShade = -1;
	consoleClear();
}
