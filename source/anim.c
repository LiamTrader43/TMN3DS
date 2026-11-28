#include "anim.h"

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "data.h"
#include "pal.h"
#include "playlog.h"

// (a set with palette rows draws a sheet through its row's colors up to the sheet's highest index)
static bool allocSheetTops(AnimSet* set, int n)
{
	if (!set->hdr->paletteRows)
		return true;
	set->sheetTop = malloc(n);
	if (set->sheetTop)
		memset(set->sheetTop, 255, n);
	return set->sheetTop != NULL;
}

// (its highest index straight into its place: during a load's decoding beside the reading, it's only worked out as
// the sheet's decoded, maybe after this returns. A sheet that fails isn't drawn, so its place's 255 then is harmless)
static bool loadSheet(const AnimSet* set, int i, C3D_Tex* t)
{
	return dataLoadTextureTop(animString(set, set->sheetNames[i]), t, set->sheetTop ? &set->sheetTop[i] : NULL);
}

bool animSetPalette(AnimSet* set, int paletteRow)
{
	if (!set->hdr->paletteRows)
		return true;
	if (paletteRow < 0 || paletteRow >= set->hdr->paletteRows)
		return false;
	set->paletteRow = paletteRow;
	return true;
}

bool animLoad(AnimSet* set, const char* path, int paletteRow)
{
	size_t size;
	void* blob = dataReadFile(path, &size);
	if (!blob || !animDataParse(set, blob, size))
		return false;
	C3D_Tex* sheets = calloc(set->hdr->sheetCount, sizeof(C3D_Tex));
	set->sheets = sheets;
	if (!sheets || !animSetPalette(set, paletteRow) || !allocSheetTops(set, set->hdr->sheetCount))
		goto fail;
	for (int i = 0; i < set->hdr->sheetCount; i++)
		if (!loadSheet(set, i, &sheets[i]))
			goto fail;
	return true;

fail:
	animFree(set);
	return false;
}

bool animLoadSheetsShared(AnimSet* view, const AnimSet* data, int paletteRow, const AnimSet* owner)
{
	if (!owner)
		return animLoadSheets(view, data, paletteRow);
	*view = *owner;
	view->sharesSheets = true;
	int rows = data->hdr->paletteRows;
	view->paletteRow = !rows ? paletteRow : paletteRow < 0 ? 0 : paletteRow >= rows ? rows - 1 : paletteRow;
	return true;
}

bool animLoadSheets(AnimSet* view, const AnimSet* data, int paletteRow)
{
	*view = *data;
	view->sharesSheets = false;
	int n = data->hdr->sheetCount ? data->hdr->sheetCount : 1;
	view->sheets = calloc(n, sizeof(C3D_Tex));
	view->sheetState = calloc(n, 1);
	view->sheetUsed = calloc(n, sizeof(uint32_t));
	view->sheetTop = NULL;
	if (!view->sheets || !view->sheetState || !view->sheetUsed || !allocSheetTops(view, n)) {
		animFreeSheets(view);
		return false;
	}
	if (view->hdr->paletteRows) {
		if (paletteRow >= view->hdr->paletteRows)
			paletteRow = view->hdr->paletteRows - 1;
		if (paletteRow < 0)
			paletteRow = 0;
	}
	view->paletteRow = paletteRow;
	return true;
}

// The palette sheet `sheet` of `set` is drawn through, in the set's row (NULL: a direct color sheet)
static const uint8_t* sheetPalette(const AnimSet* set, int sheet)
{
	if (!set->palettes || set->sheetGroups[sheet] == TANM_DIRECT)
		return NULL;
	int rows = set->hdr->paletteRows, row = 0;
	if (rows)
		row = set->paletteRow < 0 ? 0 : set->paletteRow >= rows ? rows - 1 : set->paletteRow;
	return set->palettes + ((size_t)row * set->hdr->paletteGroups + set->sheetGroups[sheet]) * 1024;
}

static bool (*gEvict)(void);
static uint32_t gFrameStamp = 1;

void animSetSheetEvictor(bool (*evict)(void)) { gEvict = evict; }
void animNextFrame(void) { gFrameStamp++; }
uint32_t animFrameStamp(void) { return gFrameStamp; }

// Sheets loaded since animResetLateLoads (what the level's preload missed): how many, and the last one's name.
static int gLateLoads;
static char gLastLateLoad[96];
void animResetLateLoads(void)
{
	gLateLoads = 0;
	gLastLateLoad[0] = 0;
}

void animSetLateLoads(int count, const char* last)
{
	gLateLoads = count;
	snprintf(gLastLateLoad, sizeof(gLastLateLoad), "%s", last ? last : "");
}

static bool gLateLogging;
bool animSetLateLogging(bool on)
{
	bool was = gLateLogging;
	gLateLogging = on;
	return was;
}

int animLateLoads(const char** last)
{
	if (last)
		*last = gLastLateLoad;
	return gLateLoads;
}

// The frame being drawn (the playtest log names a late sheet's animation)
static const TanmFrameImage* gDrawing;

// The animation of the frame being drawn from `set` ("" if none is)
static const char* drawingAnim(const AnimSet* set)
{
	uint32_t n = set->hdr->frameCount;
	if (!gDrawing || !n || gDrawing < set->frameImages || gDrawing >= set->frameImages + (size_t)n * set->hdr->variantCount)
		return "";
	uint32_t f = (uint32_t)(gDrawing - set->frameImages) % n;
	for (int a = 0; a < set->hdr->animCount; a++)
		if (f >= set->anims[a].firstFrame && f < set->anims[a].firstFrame + set->anims[a].frameCount)
			return animString(set, set->anims[a].name);
	return "";
}

// A sheet ready to draw: a view's are loaded the first time they're asked for, making room if needed (NULL if
// that failed; it's tried again a couple of seconds later).
static C3D_Tex* sheetTex(const AnimSet* set, int i)
{
	C3D_Tex* t = &((C3D_Tex*)set->sheets)[i];
	if (!set->sheetState)
		return t;
	if (set->sheetState[i] == 2 && gFrameStamp - set->sheetUsed[i] > 120)
		set->sheetState[i] = 0;
	if (set->sheetState[i] == 0) {
		bool ok = loadSheet(set, i, t);
		while (!ok && gEvict && gEvict())
			ok = loadSheet(set, i, t);
		set->sheetState[i] = ok ? 1 : 2;
		if (ok) {
			gLateLoads++;
			snprintf(gLastLateLoad, sizeof(gLastLateLoad), "%s row %d", animString(set, set->sheetNames[i]), set->paletteRow);
			if (gLateLogging) {
				char line[160];
				const char* anim = drawingAnim(set);
				snprintf(line, sizeof(line), "%s%s%s", gLastLateLoad, anim[0] ? " drawing " : "", anim);
				playlogLateLoad(line);
			}
		}
	}
	set->sheetUsed[i] = gFrameStamp;
	return set->sheetState[i] == 1 ? t : NULL;
}

int animRetryFailedSheets(AnimSet* view)
{
	int n = 0;
	for (int i = 0; view->sheetState && i < view->hdr->sheetCount; i++)
		if (view->sheetState[i] == 2) {
			view->sheetState[i] = 0;
			n += sheetTex(view, i) != NULL;
		}
	return n;
}

bool animLoadAllSheets(AnimSet* view)
{
	bool ok = true;
	for (int i = 0; i < view->hdr->sheetCount; i++)
		ok &= sheetTex(view, i) != NULL;
	return ok;
}

void animLoadAnimSheets(AnimSet* view, int anim)
{
	if (anim < 0 || anim >= (int)view->hdr->animCount)
		return;
	const TanmAnim* a = &view->anims[anim];
	for (uint32_t f = a->firstFrame; f < a->firstFrame + a->frameCount; f++) {
		const TanmFrameImage* fi = &view->frameImages[f];
		if (fi->pieceFirst == TANM_NONE)
			continue;
		for (int i = 0; i < fi->pieceCount; i++)
			sheetTex(view, view->pieces[fi->pieceFirst + i].sheet);
	}
}

void animFreeSheets(AnimSet* view)
{
	if (view->sharesSheets) {
		view->sheets = NULL;
		view->sheetState = NULL;
		view->sheetUsed = NULL;
		view->sheetTop = NULL;
		return;
	}
	C3D_Tex* sheets = view->sheets;
	if (sheets) {
		for (int i = 0; i < view->hdr->sheetCount; i++)
			if (sheets[i].data)
				C3D_TexDelete(&sheets[i]);
		free(sheets);
	}
	free(view->sheetState);
	free(view->sheetUsed);
	free(view->sheetTop);
	view->sheetState = NULL;
	view->sheetUsed = NULL;
	view->sheetTop = NULL;
	view->sheets = NULL;
}

void animFree(AnimSet* set)
{
	C3D_Tex* sheets = set->sheets;
	if (sheets) {
		for (int i = 0; i < set->hdr->sheetCount; i++)
			if (sheets[i].data)
				C3D_TexDelete(&sheets[i]);
		free(sheets);
	}
	free(set->sheetTop);
	animDataFree(set);
}

// The game's Flash tint mode (TintedFlashMode.Flash): each pixel goes toward min(its lightness + the flash color, 1) by
// the flash's alpha. citro2d's Luma tint computes a pixel's luminance on the GPU (as the stand-in for lightness) and
// multiplies it by the tint; while a flash is on, its third combiner stage adds the tint instead.
static bool  gFlash;
static bool  gFlashLuma;   // citro2d is in its Luma tint mode

void animBeginFlash(u32 color, float blend)
{
	(void)color;
	(void)blend;
	gFlash = true;
}

void animEndFlash(void)
{
	if (gFlashLuma)
		C2D_SetTintMode(C2D_TintSolid); // (the next draw flushes the flashed pieces, then sets citro2d's stages again)
	gFlashLuma = false;
	gFlash = false;
}

// The game's Trail tint mode (TintedFlashMode.Trail, IndexedTintedFlashEffect's pixel shader): each pixel's brightest
// channel M overlaid with the flash color F, each channel 2·M·F up to F = 0.5, else 1 - 2(1 - M)(1 - F), at most 1;
// then from that dimmed (red and blue x0.2, green x0.02) toward it by the flash's alpha. An index sheet's pixels are its
// palette's colors: it's drawn in its palette so changed (the last few palettes and colors kept: pal.c knows a
// palette by its address). A direct color sheet is drawn as the color over its shape.
static bool    gTrail;
static uint8_t gTrailColor[4];
#define TRAIL_PALETTES 8
static struct {
	const uint8_t* source;
	uint8_t        color[4];
	unsigned       use;
	uint8_t        palette[256 * 4];
} gTrailPalettes[TRAIL_PALETTES];
static unsigned gTrailUse;

void animBeginTrail(const uint8_t color[4])
{
	gTrail = true;
	memcpy(gTrailColor, color, 4);
}

void animEndTrail(void) { gTrail = false; }

static const uint8_t* trailPalette(const uint8_t* source)
{
	int slot = 0;
	for (int i = 0; i < TRAIL_PALETTES; i++) {
		if (gTrailPalettes[i].source == source && !memcmp(gTrailPalettes[i].color, gTrailColor, 4)) {
			gTrailPalettes[i].use = ++gTrailUse;
			return gTrailPalettes[i].palette;
		}
		if (gTrailPalettes[i].use < gTrailPalettes[slot].use)
			slot = i;
	}
	static const float kDim[3] = { 0.2f, 0.02f, 0.2f };
	float a = (float)gTrailColor[3] / 255.0f;
	uint8_t* out = gTrailPalettes[slot].palette;
	palForget(out); // (its colors change where they are)
	for (int e = 0; e < 256; e++) {
		const uint8_t* c = source + e * 4;
		uint8_t* o = out + e * 4;
		int top = c[0] > c[1] ? c[0] : c[1];
		float m = (float)(top > c[2] ? top : c[2]) / 255.0f;
		for (int k = 0; k < 3; k++) {
			float f = (float)gTrailColor[k] / 255.0f;
			float v = f <= 0.5f ? 2.0f * m * f : 1.0f - 2.0f * (1.0f - m) * (1.0f - f);
			v = (v < 1 ? v : 1) * (a + (1 - a) * kDim[k]);
			o[k] = (uint8_t)(v * 255.0f + 0.5f);
		}
		o[3] = c[3];
	}
	gTrailPalettes[slot].source = source;
	memcpy(gTrailPalettes[slot].color, gTrailColor, 4);
	gTrailPalettes[slot].use = ++gTrailUse;
	return out;
}

// A sprite drawn with a color C (RGB c', alpha a: what Renderer.DrawTexture leaves of it) in the TintedFlash shader's
// Flash mode (flash color F, amount f): the shader takes the texel (the game's textures premultiplied: t c) times c',
// s = t c c', then lays the flash over that, s + (min(lightness(s) + F, 1) - s) f, lightness (min + max) / 2 of s's
// channels; its alpha t a; blended ONE, ONE_MINUS_SRC_ALPHA (the Enforcer's shield's red pass, in its damage's flash:
// matches the game's colors exactly). An index sheet is drawn in a palette of its colors so made (the last few kept).
static bool    gColorFlash;
static uint8_t gColorFlashColor[4], gColorFlashFlash[4];
#define COLOR_FLASH_PALETTES 4
static struct {
	const uint8_t* source;
	uint8_t        color[4], flash[4];
	unsigned       use;
	uint8_t        palette[256 * 4];
} gColorFlashPalettes[COLOR_FLASH_PALETTES];
static unsigned gColorFlashUse;

void animBeginColorFlash(const uint8_t color[4], const uint8_t flash[4])
{
	gColorFlash = true;
	memcpy(gColorFlashColor, color, 4);
	memcpy(gColorFlashFlash, flash, 4);
}

void animEndColorFlash(void) { gColorFlash = false; }

static const uint8_t* colorFlashPalette(const uint8_t* source)
{
	int slot = 0;
	for (int i = 0; i < COLOR_FLASH_PALETTES; i++) {
		if (gColorFlashPalettes[i].source == source && !memcmp(gColorFlashPalettes[i].color, gColorFlashColor, 4) &&
		    !memcmp(gColorFlashPalettes[i].flash, gColorFlashFlash, 4)) {
			gColorFlashPalettes[i].use = ++gColorFlashUse;
			return gColorFlashPalettes[i].palette;
		}
		if (gColorFlashPalettes[i].use < gColorFlashPalettes[slot].use)
			slot = i;
	}
	uint8_t* out = gColorFlashPalettes[slot].palette;
	palForget(out); // (its colors change where they are)
	float f = (float)gColorFlashFlash[3] / 255.0f, a = (float)gColorFlashColor[3] / 255.0f;
	for (int e = 0; e < 256; e++) {
		const uint8_t* c = source + e * 4;
		uint8_t* o = out + e * 4;
		float t = (float)c[3] / 255.0f, s[3];
		for (int k = 0; k < 3; k++)
			s[k] = (float)c[k] / 255.0f * t * ((float)gColorFlashColor[k] / 255.0f);
		float light = (fminf(s[0], fminf(s[1], s[2])) + fmaxf(s[0], fmaxf(s[1], s[2]))) / 2;
		for (int k = 0; k < 3; k++) {
			float over = fminf(light + (float)gColorFlashFlash[k] / 255.0f, 1);
			float v = s[k] * (1 - f) + over * f * t; // (nothing where the texel's clear)
			o[k] = (uint8_t)(fminf(v, 1) * 255.0f + 0.5f);
		}
		o[3] = (uint8_t)(t * a * 255.0f + 0.5f);
	}
	gColorFlashPalettes[slot].source = source;
	memcpy(gColorFlashPalettes[slot].color, gColorFlashColor, 4);
	memcpy(gColorFlashPalettes[slot].flash, gColorFlashFlash, 4);
	gColorFlashPalettes[slot].use = ++gColorFlashUse;
	return out;
}

// Before a frame's pieces are drawn, and after each piece
static void flashPre(void)
{
	if (gFlash && !gFlashLuma) {
		C2D_SetTintMode(C2D_TintLuma);
		gFlashLuma = true;
	}
}

static void flashPost(void)
{
	if (gFlash)
		C3D_TexEnvFunc(C3D_GetTexEnv(2), C3D_RGB, GPU_ADD); // (luminance + flash color, saturating at 1)
}

// How a frame's pieces are placed (one of the draw functions below).
typedef enum { PLACE_PIXEL, PLACE_SCALED, PLACE_ROTATED, PLACE_SILHOUETTE } PlaceKind;

typedef struct {
	PlaceKind kind;
	float     depth;
	float     x, y;            // the frame's origin (silhouette: its rectangle's top left, floored)
	bool      flipX, flipY;
	float     scale;           // PLACE_SCALED
	float     rotation, c, s;  // PLACE_ROTATED
	float     kx, ky;          // PLACE_SILHOUETTE: the rectangle's stretch
	const TanmFrame* frame;    // PLACE_SILHOUETTE
	bool      clip;            // PLACE_PIXEL: nothing right of clipRight (unflipped frames)
	float     clipRight;
	bool      clipRect;        // PLACE_PIXEL: only what's within [clipL, clipR) x [clipT, clipB) (unflipped frames)
	float     clipL, clipT, clipR, clipB;
	int       stretchX;        // PLACE_PIXEL, pieces one pixel wide (animDrawFrameStrip): that many columns of it
} Placement;

// The screen the frames are drawn to (the top screen): pieces wholly outside it are skipped.
#define CULL_W 400.0f
#define CULL_H 240.0f

static bool offScreen(float left, float top, float w, float h)
{
	return left >= CULL_W || top >= CULL_H || left + w <= 0 || top + h <= 0;
}

// 1 / v for a power of two (the textures' sizes): built from its exponent, the same value as the division gives,
// without one (the pieces' four were most of their placing's arithmetic).
static float invPow2(unsigned v)
{
	union {
		uint32_t i;
		float    f;
	} u = { (uint32_t)(127 - __builtin_ctz(v)) << 23 };
	return u.f;
}

// (Mirrored vertically with a negative scale, not by swapping top and bottom: citro2d takes a subtexture whose top is
// below its bottom for one turned a quarter, Tex3DS_SubTextureRotated.)
static Tex3DS_SubTexture pieceSub(const C3D_Tex* tex, const TanmPiece* pc, bool flipX)
{
	float iw = invPow2(tex->width), ih = invPow2(tex->height);
	float u0 = (float)pc->x * iw, u1 = (float)(pc->x + pc->w) * iw;
	float v0 = 1.0f - (float)pc->y * ih, v1 = 1.0f - (float)(pc->y + pc->h) * ih;
	return (Tex3DS_SubTexture){
		.width = pc->w, .height = pc->h,
		.left = flipX ? u1 : u0, .right = flipX ? u0 : u1, .top = v0, .bottom = v1,
	};
}

// One piece, placed (false if it's off the screen and wasn't drawn).
static bool drawPlaced(const Placement* p, C3D_Tex* tex, const TanmPiece* pc, const C2D_ImageTint* tint)
{
	switch (p->kind) {
	case PLACE_PIXEL: {
		// Flipped frames mirror around the origin: the piece's right edge lands at x - offX.
		float left = floorf(p->flipX ? p->x - pc->offX - pc->w : p->x + pc->offX);
		float top = floorf(p->flipY ? p->y - pc->offY - pc->h : p->y + pc->offY);
		if (p->stretchX > 1) { // (its one column n times over: one quad, sampling the middle of its texel column)
			if (offScreen(left, top, (float)p->stretchX, pc->h))
				return false;
			Tex3DS_SubTexture sub = pieceSub(tex, pc, false);
			float mid = (sub.left + sub.right) * 0.5f, quarter = (sub.right - sub.left) * 0.25f;
			sub.left = mid - quarter;
			sub.right = mid + quarter;
			C2D_Image img = { tex, &sub };
			C2D_DrawImageAt(img, left, top, p->depth, tint, (float)p->stretchX, 1.0f);
			return true;
		}
		if (offScreen(left, top, pc->w, pc->h))
			return false;
		// Mirror horizontally by swapping texture coordinates, vertically with a negative scale from the
		// piece's bottom: either way it covers exactly [left, left + w) x [top, top + h).
		Tex3DS_SubTexture sub = pieceSub(tex, pc, p->flipX);
		if (p->clipRect) { // (the piece's part within the rectangle)
			float l = fmaxf(left, p->clipL), t = fmaxf(top, p->clipT);
			float r = fminf(left + pc->w, p->clipR), b = fminf(top + pc->h, p->clipB);
			if (r <= l || b <= t)
				return false;
			TanmPiece part = *pc;
			part.x = (uint16_t)(pc->x + (int)(l - left));
			part.y = (uint16_t)(pc->y + (int)(t - top));
			part.w = (uint16_t)(r - l);
			part.h = (uint16_t)(b - t);
			sub = pieceSub(tex, &part, false);
			C2D_Image img = { tex, &sub };
			C2D_DrawImageAt(img, l, t, p->depth, tint, 1.0f, 1.0f);
			return true;
		}
		if (p->clip && left + pc->w > p->clipRight) { // (clipped: the piece's left part)
			int w = (int)(p->clipRight - left);
			if (w <= 0)
				return false;
			TanmPiece part = *pc;
			part.w = (uint16_t)w;
			sub = pieceSub(tex, &part, false);
		}
		C2D_Image img = { tex, &sub };
		if (p->flipY)
			C2D_DrawImageAt(img, left, top + pc->h, p->depth, tint, 1.0f, -1.0f);
		else
			C2D_DrawImageAt(img, left, top, p->depth, tint, 1.0f, 1.0f);
		return true;
	}
	case PLACE_SCALED: {
		float left = p->x + (p->flipX ? -pc->offX - pc->w : pc->offX) * p->scale;
		float top = p->y + pc->offY * p->scale;
		if (offScreen(left, top, pc->w * p->scale, pc->h * p->scale))
			return false;
		Tex3DS_SubTexture sub = pieceSub(tex, pc, p->flipX);
		C2D_Image img = { tex, &sub };
		C2D_DrawImageAt(img, left, top, p->depth, tint, p->scale, p->scale);
		return true;
	}
	case PLACE_ROTATED: {
		// The piece's center relative to the origin (after mirroring), turned around the origin.
		float left = p->flipX ? -pc->offX - pc->w : pc->offX;
		float top = p->flipY ? -pc->offY - pc->h : pc->offY;
		float cx = left + pc->w / 2.0f, cy = top + pc->h / 2.0f;
		float rx = cx * p->c - cy * p->s, ry = cx * p->s + cy * p->c;
		float px = floorf(p->x + rx), py = floorf(p->y + ry);
		// (whatever its angle, the piece stays within its half diagonal of its center)
		float r = 0.5f * sqrtf((float)(pc->w * pc->w + pc->h * pc->h));
		if (offScreen(px - r, py - r, 2 * r, 2 * r))
			return false;
		Tex3DS_SubTexture sub = pieceSub(tex, pc, p->flipX);
		C2D_Image img = { tex, &sub };
		C2D_DrawImageAtRotated(img, px, py, p->depth, p->rotation, tint, 1.0f, p->flipY ? -1.0f : 1.0f);
		return true;
	}
	case PLACE_SILHOUETTE: {
		// The piece's place within the frame's rectangle, mirrored with it (either way).
		const TanmFrame* f = p->frame;
		int localX = pc->offX - f->rectX, localY = pc->offY - f->rectY;
		if (p->flipX)
			localX = f->rectW - localX - pc->w;
		if (p->flipY)
			localY = f->rectH - localY - pc->h;
		float left = p->x + localX * p->kx, top = p->y + localY * p->ky;
		if (offScreen(left, top, pc->w * p->kx, pc->h * p->ky))
			return false;
		Tex3DS_SubTexture sub = pieceSub(tex, pc, p->flipX);
		if (p->flipY) { // (its rows the other way up)
			float t = sub.top;
			sub.top = sub.bottom;
			sub.bottom = t;
		}
		C2D_Image img = { tex, &sub };
		C2D_DrawImageAt(img, left, top, p->depth, tint, p->kx, p->ky);
		return true;
	}
	}
	return false;
}

// A frame's pieces a sheet at a time: citro2d starts a new draw call whenever the texture changes, and piece by piece
// that was every piece. A frame's pieces never overlap, so the order doesn't change what's drawn. An index sheet's
// pieces are drawn through its palette in the set's row (pal.c).
// The sheets a frame's pieces use, in first use order (at most 32)
static int frameSheets(const TanmPiece* pieces, int count, uint16_t* sheets)
{
	int sheetCount = 0;
	for (int i = 0; i < count; i++) {
		int k = 0;
		while (k < sheetCount && sheets[k] != pieces[i].sheet)
			k++;
		if (k == sheetCount && sheetCount < 32)
			sheets[sheetCount++] = pieces[i].sheet;
	}
	return sheetCount;
}

// One sheet's pieces of a frame
static void drawSheetPieces(const AnimSet* set, int sheet, C3D_Tex* tex, const TanmPiece* pieces, int count,
                            const C2D_ImageTint* tint, const Placement* p)
{
	const uint8_t* palette = sheetPalette(set, sheet);
	C2D_ImageTint trailTint;
	if (gTrail && palette) {
		palette = trailPalette(palette);
	} else if (gColorFlash && palette) {
		palette = colorFlashPalette(palette);
	} else if (gTrail) {
		C2D_PlainImageTint(&trailTint, C2D_Color32(gTrailColor[0], gTrailColor[1], gTrailColor[2], 255), 1.0f);
		tint = &trailTint;
	}
	if (palette) // (a row: up to the sheet's highest index; else the palette's own colors)
		palBegin(palette, set->hdr->paletteRows ? (set->sheetTop ? set->sheetTop[sheet] + 1 : 256) : 0, tex);
	for (int i = 0; i < count; i++)
		if (pieces[i].sheet == sheet && drawPlaced(p, tex, &pieces[i], tint))
			flashPost();
	if (palette)
		palDone();
}

static void drawFrame(const AnimSet* set, const TanmFrameImage* fi, const C2D_ImageTint* tint, const Placement* p)
{
	if (fi->pieceFirst == TANM_NONE)
		return;
	const TanmPiece* pieces = &set->pieces[fi->pieceFirst];
	int count = fi->pieceCount;
	gDrawing = fi;
	uint16_t sheets[32];
	int sheetCount = frameSheets(pieces, count, sheets);
	flashPre();
	for (int k = 0; k < sheetCount; k++) {
		C3D_Tex* tex = sheetTex(set, sheets[k]);
		if (tex)
			drawSheetPieces(set, sheets[k], tex, pieces, count, tint, p);
	}
	gDrawing = NULL;
}

// drawFrame at each of the n x's in turn (p's x set to each): the same draws in the same order, the frame's sheets
// listed and looked up once (a lookup again in the same frame finds what the first did: a sheet used this frame isn't
// evicted)
static void drawFrameRow(const AnimSet* set, const TanmFrameImage* fi, const C2D_ImageTint* tint, Placement* p,
                         const float* xs, int n)
{
	if (fi->pieceFirst == TANM_NONE || n <= 0)
		return;
	const TanmPiece* pieces = &set->pieces[fi->pieceFirst];
	int count = fi->pieceCount;
	gDrawing = fi;
	uint16_t sheets[32];
	C3D_Tex* texs[32];
	int sheetCount = frameSheets(pieces, count, sheets);
	for (int c = 0; c < n; c++) {
		p->x = xs[c];
		flashPre();
		for (int k = 0; k < sheetCount; k++) {
			if (c == 0)
				texs[k] = sheetTex(set, sheets[k]);
			if (texs[k])
				drawSheetPieces(set, sheets[k], texs[k], pieces, count, tint, p);
		}
	}
	gDrawing = NULL;
}

static const TanmFrameImage* frameImage(const AnimSet* set, int variant, uint32_t frame)
{
	if (variant < 0 || variant >= set->hdr->variantCount)
		variant = 0;
	return &set->frameImages[variant * set->hdr->frameCount + frame];
}

bool animFrameIndexed(const AnimSet* set, int variant, uint32_t frame)
{
	const TanmFrameImage* fi = frameImage(set, variant, frame);
	if (fi->pieceFirst == TANM_NONE)
		return true;
	for (int i = 0; i < fi->pieceCount; i++)
		if (!sheetPalette(set, set->pieces[fi->pieceFirst + i].sheet))
			return false;
	return true;
}

void animDrawFrame(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth, bool flipX)
{
	animDrawFrameTinted(set, variant, frame, x, y, depth, flipX, NULL);
}

void animDrawFrameTinted(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth, bool flipX,
                         const C2D_ImageTint* tint)
{
	Placement p = { .kind = PLACE_PIXEL, .depth = depth, .x = x, .y = y, .flipX = flipX };
	drawFrame(set, frameImage(set, variant, frame), tint, &p);
}

void animDrawFrameColored(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth, bool flipX,
                          float clipWidth, u32 color)
{
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, color, 1.0f);
	bool white = color == 0xFFFFFFFF;
	if (!white)
		C2D_SetTintMode(C2D_TintMult);
	Placement p = { .kind = PLACE_PIXEL, .depth = depth, .x = x, .y = y, .flipX = flipX, .clip = clipWidth >= 0,
	                .clipRight = floorf(x + set->frames[frame].rectX) + clipWidth };
	drawFrame(set, frameImage(set, variant, frame), white ? NULL : &tint, &p);
	if (!white)
		C2D_SetTintMode(C2D_TintSolid);
}

void animDrawFrameStrip(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth, int n, u32 color)
{
	if (n <= 0)
		return;
	const TanmFrameImage* fi = frameImage(set, variant, frame);
	bool narrow = fi->pieceFirst != TANM_NONE && fi->pieceCount > 0;
	for (int i = 0; narrow && i < fi->pieceCount; i++)
		if (set->pieces[fi->pieceFirst + i].w != 1)
			narrow = false;
	if (!narrow || n == 1) { // (copy by copy)
		for (int t = 0; t < n; t++)
			animDrawFrameColored(set, variant, frame, x + (float)t, y, depth, false, -1, color);
		return;
	}
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, color, 1.0f);
	bool white = color == 0xFFFFFFFF;
	if (!white)
		C2D_SetTintMode(C2D_TintMult);
	Placement p = { .kind = PLACE_PIXEL, .depth = depth, .x = x, .y = y, .stretchX = n };
	drawFrame(set, fi, white ? NULL : &tint, &p);
	if (!white)
		C2D_SetTintMode(C2D_TintSolid);
}

void animDrawFrameRowTinted(const AnimSet* set, int variant, uint32_t frame, const float* xs, int n, float y, float depth,
                            bool flipX, const C2D_ImageTint* tint)
{
	Placement p = { .kind = PLACE_PIXEL, .depth = depth, .y = y, .flipX = flipX };
	drawFrameRow(set, frameImage(set, variant, frame), tint, &p, xs, n);
}

void animDrawFrameRow(const AnimSet* set, int variant, uint32_t frame, const float* xs, int n, float y, float depth,
                      u32 color)
{
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, color, 1.0f);
	bool white = color == 0xFFFFFFFF;
	if (!white)
		C2D_SetTintMode(C2D_TintMult);
	Placement p = { .kind = PLACE_PIXEL, .depth = depth, .y = y };
	drawFrameRow(set, frameImage(set, variant, frame), white ? NULL : &tint, &p, xs, n);
	if (!white)
		C2D_SetTintMode(C2D_TintSolid);
}

void animDrawFrameClipped(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth,
                          float clipWidth, const C2D_ImageTint* tint)
{
	Placement p = { .kind = PLACE_PIXEL, .depth = depth, .x = x, .y = y, .clip = true,
	                .clipRight = floorf(x + set->frames[frame].rectX) + clipWidth };
	drawFrame(set, frameImage(set, variant, frame), tint, &p);
}

void animDrawFrameRect(const AnimSet* set, uint32_t frame, float x, float y, float depth, float clipL, float clipT,
                       float clipR, float clipB)
{
	Placement p = { .kind = PLACE_PIXEL, .depth = depth, .x = x, .y = y, .clipRect = true, .clipL = floorf(clipL),
	                .clipT = floorf(clipT), .clipR = floorf(clipR), .clipB = floorf(clipB) };
	drawFrame(set, frameImage(set, 0, frame), NULL, &p);
}

void animDrawFrameScaled(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth, bool flipX,
                         float scale, const C2D_ImageTint* tint)
{
	if (scale == 1) {
		animDrawFrameTinted(set, variant, frame, x, y, depth, flipX, tint);
		return;
	}
	Placement p = { .kind = PLACE_SCALED, .depth = depth, .x = x, .y = y, .flipX = flipX, .scale = scale };
	drawFrame(set, frameImage(set, variant, frame), tint, &p);
}

void animDrawFrameEx(const AnimSet* set, uint32_t frame, float x, float y, float depth, bool flipX, bool flipY,
                     float rotation, const C2D_ImageTint* tint)
{
	Placement p = { .kind = rotation == 0 ? PLACE_PIXEL : PLACE_ROTATED, .depth = depth, .x = x, .y = y, .flipX = flipX,
	                .flipY = flipY, .rotation = rotation };
	if (rotation != 0) {
		p.c = cosf(rotation);
		p.s = sinf(rotation);
	}
	drawFrame(set, &set->frameImages[frame], tint, &p);
}

void animDrawSilhouette(const AnimSet* set, int variant, uint32_t frame, bool flipX, bool flipY, float left, float top,
                        float w, float h, float depth, u32 color)
{
	const TanmFrame* f = &set->frames[frame];
	if (f->rectW <= 0 || f->rectH <= 0)
		return;
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, color, 1.0f);
	Placement p = { .kind = PLACE_SILHOUETTE, .depth = depth, .x = floorf(left), .y = floorf(top), .flipX = flipX,
	                .flipY = flipY, .kx = w / f->rectW, .ky = h / f->rectH, .frame = f };
	drawFrame(set, frameImage(set, variant, frame), &tint, &p);
}

void animDrawPiece(C3D_Tex* tex, const TanmPiece* pc, float left, float top, float depth, bool flipX, bool flipY,
                   const uint8_t* palette)
{
	animDrawPieceTinted(tex, pc, left, top, depth, flipX, flipY, palette, NULL);
}

void animDrawPieceTinted(C3D_Tex* tex, const TanmPiece* pc, float left, float top, float depth, bool flipX, bool flipY,
                         const uint8_t* palette, const C2D_ImageTint* tint)
{
	float u0 = (float)pc->x / tex->width, u1 = (float)(pc->x + pc->w) / tex->width;
	float v0 = 1.0f - (float)pc->y / tex->height, v1 = 1.0f - (float)(pc->y + pc->h) / tex->height;
	// Mirror horizontally by swapping texture coordinates, vertically with a negative scale from the piece's bottom
	// (pieceSub): either way it covers exactly [left, left + w) x [top, top + h).
	Tex3DS_SubTexture sub = {
		.width = pc->w,
		.height = pc->h,
		.left = flipX ? u1 : u0,
		.right = flipX ? u0 : u1,
		.top = v0,
		.bottom = v1,
	};
	C2D_Image img = { tex, &sub };
	if (palette)
		palBegin(palette, 0, tex);
	// Pixel-perfect: snap to whole pixels.
	C2D_DrawImageAt(img, floorf(left), floorf(top) + (flipY ? pc->h : 0), depth, tint, 1.0f, flipY ? -1.0f : 1.0f);
	if (palette)
		palDone();
}
