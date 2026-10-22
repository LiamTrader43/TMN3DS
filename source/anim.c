#include "anim.h"

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "data.h"
#include "playlog.h"

// Converts an L8 index texture into an RGBA5551 texture of the same size using one palette row.
// Both formats use the same tiled pixel order, so this is a straight per-texel lookup.
static bool applyPalette(C3D_Tex* out, const C3D_Tex* indices, const uint8_t* row)
{
	uint16_t lut[256];
	for (int i = 0; i < 256; i++) {
		const uint8_t* c = row + i * 4;
		lut[i] = (c[0] >> 3) << 11 | (c[1] >> 3) << 6 | (c[2] >> 3) << 1 | (c[3] ? 1 : 0);
	}
	if (!out->data && !C3D_TexInit(out, indices->width, indices->height, GPU_RGBA5551))
		return false;
	const uint8_t* src = indices->data;
	uint16_t* dst = out->data;
	size_t count = (size_t)indices->width * indices->height;
	for (size_t i = 0; i < count; i++)
		dst[i] = lut[src[i]];
	C3D_TexFlush(out);
	C3D_TexSetFilter(out, GPU_NEAREST, GPU_NEAREST);
	return true;
}

bool animSetPalette(AnimSet* set, int paletteRow)
{
	if (!set->palettes)
		return true;
	if (paletteRow < 0 || paletteRow >= set->hdr->paletteRows)
		return false;
	C3D_Tex* sheets = set->sheets;
	for (int i = 0; i < set->hdr->sheetCount; i++) {
		C3D_Tex indices;
		if (!dataLoadTexture(animString(set, set->sheetNames[i]), &indices))
			return false;
		bool ok = applyPalette(&sheets[i], &indices, set->palettes + paletteRow * 256 * 4);
		C3D_TexDelete(&indices);
		if (!ok)
			return false;
	}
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
	if (!sheets)
		goto fail;
	if (set->palettes) {
		if (!animSetPalette(set, paletteRow))
			goto fail;
	} else {
		for (int i = 0; i < set->hdr->sheetCount; i++)
			if (!dataLoadTexture(animString(set, set->sheetNames[i]), &sheets[i]))
				goto fail;
	}
	return true;

fail:
	animFree(set);
	return false;
}

bool animLoadSheetsShared(AnimSet* view, const AnimSet* data, int paletteRow, const int* rows, int rowCount,
                          const AnimSet* owner)
{
	if (owner) {
		*view = *owner;
		view->sharesSheets = true;
		view->paletteRow = paletteRow < 0 ? 0 : paletteRow >= data->hdr->paletteRows ? data->hdr->paletteRows - 1 : paletteRow;
		return true;
	}
	if (!data->palettes || rowCount < 2)
		return animLoadSheets(view, data, paletteRow);
	// The palette indices whose color isn't the same in all of these rows.
	uint8_t idx[8];
	int n = 0;
	for (int i = 1; i < 256; i++) {
		bool same = true;
		for (int r = 1; r < rowCount && same; r++) {
			int a = rows[0] < data->hdr->paletteRows ? rows[0] : data->hdr->paletteRows - 1;
			int b = rows[r] < data->hdr->paletteRows ? rows[r] : data->hdr->paletteRows - 1;
			same = !memcmp(data->palettes + (a * 256 + i) * 4, data->palettes + (b * 256 + i) * 4, 4);
		}
		if (!same) {
			if (n == (int)sizeof(idx))
				return animLoadSheets(view, data, paletteRow); // (too many: one copy per row after all)
			idx[n++] = (uint8_t)i;
		}
	}
	if (!animLoadSheets(view, data, paletteRow))
		return false;
	if (n) {
		view->masks = calloc((size_t)n * data->hdr->sheetCount, sizeof(C3D_Tex));
		if (!view->masks) {
			animFreeSheets(view);
			return false;
		}
		memcpy(view->maskIndex, idx, (size_t)n);
		view->maskCount = (uint8_t)n;
	}
	return true;
}

bool animLoadSheets(AnimSet* view, const AnimSet* data, int paletteRow)
{
	*view = *data;
	view->masks = NULL;
	view->maskCount = 0;
	view->sharesSheets = false;
	int n = data->hdr->sheetCount ? data->hdr->sheetCount : 1;
	view->sheets = calloc(n, sizeof(C3D_Tex));
	view->sheetState = calloc(n, 1);
	view->sheetUsed = calloc(n, sizeof(uint32_t));
	if (!view->sheets || !view->sheetState || !view->sheetUsed) {
		animFreeSheets(view);
		return false;
	}
	if (view->palettes) {
		if (paletteRow >= view->hdr->paletteRows)
			paletteRow = view->hdr->paletteRows - 1;
		if (paletteRow < 0)
			paletteRow = 0;
	}
	view->paletteRow = paletteRow;
	return true;
}

static bool (*gEvict)(void);
static uint32_t gFrameStamp = 1;

void animSetSheetEvictor(bool (*evict)(void)) { gEvict = evict; }
void animNextFrame(void) { gFrameStamp++; }
uint32_t animFrameStamp(void) { return gFrameStamp; }

// A4 masks: one texel per index texel (same tiled order), two to a byte, the first in the low nibble.
static bool buildMask(C3D_Tex* out, const C3D_Tex* indices, uint8_t index)
{
	if (!C3D_TexInit(out, indices->width, indices->height, GPU_A4))
		return false;
	const uint8_t* src = indices->data;
	uint8_t* dst = out->data;
	size_t count = (size_t)indices->width * indices->height;
	for (size_t i = 0; i < count; i += 2)
		dst[i / 2] = (uint8_t)((src[i] == index ? 0x0F : 0) | (src[i + 1] == index ? 0xF0 : 0));
	C3D_TexFlush(out);
	C3D_TexSetFilter(out, GPU_NEAREST, GPU_NEAREST);
	return true;
}

static C3D_Tex* maskTex(const AnimSet* set, int k, int sheet) { return &((C3D_Tex*)set->masks)[k * set->hdr->sheetCount + sheet]; }

static bool loadSheet(const AnimSet* set, int i, C3D_Tex* t)
{
	if (set->palettes && set->maskCount) {
		// The shared sheet (the masked colors left out) and its masks.
		C3D_Tex indices;
		if (!dataLoadTexture(animString(set, set->sheetNames[i]), &indices))
			return false;
		uint8_t row[256 * 4];
		memcpy(row, set->palettes + set->paletteRow * 256 * 4, sizeof(row));
		for (int k = 0; k < set->maskCount; k++)
			memset(row + set->maskIndex[k] * 4, 0, 4);
		bool ok = applyPalette(t, &indices, row);
		for (int k = 0; ok && k < set->maskCount; k++)
			ok = buildMask(maskTex(set, k, i), &indices, set->maskIndex[k]);
		C3D_TexDelete(&indices);
		if (!ok) {
			if (t->data)
				C3D_TexDelete(t);
			memset(t, 0, sizeof(*t));
			for (int k = 0; k < set->maskCount; k++) {
				C3D_Tex* m = maskTex(set, k, i);
				if (m->data)
					C3D_TexDelete(m);
				memset(m, 0, sizeof(*m));
			}
		}
		return ok;
	}
	if (set->palettes) {
		C3D_Tex indices;
		if (!dataLoadTexture(animString(set, set->sheetNames[i]), &indices))
			return false;
		bool ok = applyPalette(t, &indices, set->palettes + set->paletteRow * 256 * 4);
		C3D_TexDelete(&indices);
		if (!ok && t->data)
			C3D_TexDelete(t);
		if (!ok)
			memset(t, 0, sizeof(*t));
		return ok;
	}
	return dataLoadTexture(animString(set, set->sheetNames[i]), t);
}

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
		view->masks = NULL;
		return;
	}
	if (view->masks) {
		for (int i = 0; i < view->maskCount * view->hdr->sheetCount; i++)
			if (((C3D_Tex*)view->masks)[i].data)
				C3D_TexDelete(&((C3D_Tex*)view->masks)[i]);
		free(view->masks);
		view->masks = NULL;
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
	view->sheetState = NULL;
	view->sheetUsed = NULL;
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
	animDataFree(set);
}

// The layers of a piece of `sheet`: the sheet itself with `tint`, then each mask, in this view's color for it
// (as the sheet's 5-bit colors are) put through the same tint. Returns how many (0 if the sheet isn't loaded).
// The game's Flash tint mode (TintedFlashMode.Flash): each pixel goes toward min(its lightness + the flash color, 1) by
// the flash's alpha. citro2d's Luma tint computes a pixel's luminance on the GPU (as the stand-in for lightness) and
// multiplies it by the tint; while a flash is on, its third combiner stage adds the tint instead. Mask layers (shared
// palette rows) are one flat color each, so theirs is worked out here.
static bool  gFlash;
static bool  gFlashLuma;   // citro2d is in its Luma tint mode
static u32   gFlashColor;
static float gFlashBlend;

void animBeginFlash(u32 color, float blend)
{
	gFlash = true;
	gFlashColor = color;
	gFlashBlend = blend;
}

void animEndFlash(void)
{
	if (gFlashLuma)
		C2D_SetTintMode(C2D_TintSolid); // (the next draw flushes the flashed pieces, then sets citro2d's stages again)
	gFlashLuma = false;
	gFlash = false;
}

// Around each draw of a piece's layer (0: the sheet itself, then its mask layers).
static void flashPre(int layer)
{
	if (!gFlash)
		return;
	bool luma = layer == 0;
	if (luma != gFlashLuma) {
		C2D_SetTintMode(luma ? C2D_TintLuma : C2D_TintSolid);
		gFlashLuma = luma;
	}
}

static void flashPost(int layer)
{
	if (gFlash && layer == 0)
		C3D_TexEnvFunc(C3D_GetTexEnv(2), C3D_RGB, GPU_ADD); // (luminance + flash color, saturating at 1)
}

// A frame's layers: 0 the sheet itself, then a mask layer per masked palette color (drawn in that color). The
// colors are the same for every sheet, so they're worked out once per frame. maskOf[l]: layer l's mask.
static bool gMultiply; // (animDrawFrameColored: the tint multiplies, as Animator.AnimColor does)

static int frameLayers(const AnimSet* set, const C2D_ImageTint* tint, C2D_ImageTint tints[9],
                       const C2D_ImageTint* layerTint[9], int maskOf[9])
{
	layerTint[0] = tint;
	maskOf[0] = -1;
	int n = 1;
	for (int k = 0; k < set->maskCount; k++) {
		const uint8_t* c = set->palettes + (set->paletteRow * 256 + set->maskIndex[k]) * 4;
		if (c[3] == 0)
			continue;
		float rgb[3];
		for (int j = 0; j < 3; j++) {
			int v5 = c[j] >> 3;
			rgb[j] = (float)((v5 << 3) | (v5 >> 2)) / 255.0f;
		}
		float a = 1.0f;
		if (gFlash) {
			// lerp(color, min(lightness + flash, 1), alpha), with the GPU's luminance weights
			float lum = rgb[0] * 0.299f + rgb[1] * 0.587f + rgb[2] * 0.114f;
			for (int j = 0; j < 3; j++) {
				float t = lum + (float)((gFlashColor >> (8 * j)) & 0xFF) / 255.0f;
				t = t > 1 ? 1 : t;
				rgb[j] = rgb[j] + (t - rgb[j]) * gFlashBlend;
			}
		} else if (tint && gMultiply) {
			u32 tc = tint->corners[0].color;
			for (int j = 0; j < 3; j++)
				rgb[j] *= (float)((tc >> (8 * j)) & 0xFF) / 255.0f;
			a = (float)(tc >> 24) / 255.0f;
		} else if (tint) {
			// lerp(color, tint, blend), and the tint's alpha
			u32 tc = tint->corners[0].color;
			float b = tint->corners[0].blend;
			for (int j = 0; j < 3; j++)
				rgb[j] = rgb[j] + ((float)((tc >> (8 * j)) & 0xFF) / 255.0f - rgb[j]) * b;
			a = (float)(tc >> 24) / 255.0f;
		}
		C2D_PlainImageTint(&tints[n], C2D_Color32f(rgb[0], rgb[1], rgb[2], a), 1.0f);
		layerTint[n] = &tints[n];
		maskOf[n] = k;
		n++;
	}
	return n;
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
		// The piece's place within the frame's rectangle, mirrored with it.
		const TanmFrame* f = p->frame;
		int localX = pc->offX - f->rectX, localY = pc->offY - f->rectY;
		if (p->flipX)
			localX = f->rectW - localX - pc->w;
		float left = p->x + localX * p->kx, top = p->y + localY * p->ky;
		if (offScreen(left, top, pc->w * p->kx, pc->h * p->ky))
			return false;
		Tex3DS_SubTexture sub = pieceSub(tex, pc, p->flipX);
		C2D_Image img = { tex, &sub };
		C2D_DrawImageAt(img, left, top, p->depth, tint, p->kx, p->ky);
		return true;
	}
	}
	return false;
}

// A frame's pieces, a layer at a time and within it a sheet at a time: citro2d starts a new draw call whenever
// the texture changes, and piece by piece (each piece's sheet then its masks) that was every piece. A frame's
// pieces never overlap, so the order doesn't change what's drawn.
static void drawFrame(const AnimSet* set, const TanmFrameImage* fi, const C2D_ImageTint* tint, const Placement* p)
{
	if (fi->pieceFirst == TANM_NONE)
		return;
	const TanmPiece* pieces = &set->pieces[fi->pieceFirst];
	int count = fi->pieceCount;
	gDrawing = fi;
	// The sheets it uses, in first use order.
	uint16_t sheets[32];
	int sheetCount = 0;
	for (int i = 0; i < count; i++) {
		int k = 0;
		while (k < sheetCount && sheets[k] != pieces[i].sheet)
			k++;
		if (k == sheetCount && sheetCount < 32)
			sheets[sheetCount++] = pieces[i].sheet;
	}
	C2D_ImageTint tints[9];
	const C2D_ImageTint* layerTint[9];
	int maskOf[9];
	int layers = frameLayers(set, tint, tints, layerTint, maskOf);
	for (int l = 0; l < layers; l++) {
		flashPre(l);
		for (int k = 0; k < sheetCount; k++) {
			C3D_Tex* sheet = sheetTex(set, sheets[k]);
			if (!sheet)
				continue;
			C3D_Tex* tex = l == 0 ? sheet : maskTex(set, maskOf[l], sheets[k]);
			for (int i = 0; i < count; i++)
				if (pieces[i].sheet == sheets[k] && drawPlaced(p, tex, &pieces[i], layerTint[l]))
					flashPost(l);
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
	if (!white) {
		C2D_SetTintMode(C2D_TintMult);
		gMultiply = true;
	}
	Placement p = { .kind = PLACE_PIXEL, .depth = depth, .x = x, .y = y, .flipX = flipX, .clip = clipWidth >= 0,
	                .clipRight = floorf(x + set->frames[frame].rectX) + clipWidth };
	drawFrame(set, frameImage(set, variant, frame), white ? NULL : &tint, &p);
	if (!white) {
		gMultiply = false;
		C2D_SetTintMode(C2D_TintSolid);
	}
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

void animDrawSilhouette(const AnimSet* set, int variant, uint32_t frame, bool flipX, float left, float top, float w,
                        float h, float depth, u32 color)
{
	const TanmFrame* f = &set->frames[frame];
	if (f->rectW <= 0 || f->rectH <= 0)
		return;
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, color, 1.0f);
	Placement p = { .kind = PLACE_SILHOUETTE, .depth = depth, .x = floorf(left), .y = floorf(top), .flipX = flipX,
	                .kx = w / f->rectW, .ky = h / f->rectH, .frame = f };
	drawFrame(set, frameImage(set, variant, frame), &tint, &p);
}

void animDrawPiece(C3D_Tex* tex, const TanmPiece* pc, float left, float top, float depth, bool flipX, bool flipY)
{
	animDrawPieceTinted(tex, pc, left, top, depth, flipX, flipY, NULL);
}

void animDrawPieceTinted(C3D_Tex* tex, const TanmPiece* pc, float left, float top, float depth, bool flipX, bool flipY,
                         const C2D_ImageTint* tint)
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
	// Pixel-perfect: snap to whole pixels.
	C2D_DrawImageAt(img, floorf(left), floorf(top) + (flipY ? pc->h : 0), depth, tint, 1.0f, flipY ? -1.0f : 1.0f);
}
