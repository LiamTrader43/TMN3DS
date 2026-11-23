#include "font.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data.h"
#include "pal.h"

bool fontLoad(GameFont* f, const char* name)
{
	memset(f, 0, sizeof(*f));
	char path[96];
	snprintf(path, sizeof(path), "font/%s.fnt", name);
	size_t size;
	uint8_t* b = dataReadFile(path, &size);
	if (!b || size < 12 || memcmp(b, "TFNT", 4) != 0) {
		free(b);
		return false;
	}
	uint16_t count;
	int16_t hdr[3];
	memcpy(&count, b + 4, 2);
	memcpy(hdr, b + 6, 6);
	if (size < 12 + (size_t)count * sizeof(FontGlyph)) {
		free(b);
		return false;
	}
	snprintf(path, sizeof(path), "font/%s_0.t3x", name);
	if (!dataLoadTexture(path, &f->tex)) {
		free(b);
		return false;
	}
	f->blob = b;
	f->glyphs = (const FontGlyph*)(b + 12);
	f->count = count;
	f->spacing = hdr[0];
	f->spaceSize = hdr[1];
	f->fontSize = hdr[2];
	f->ok = true;
	return true;
}

static const FontGlyph* findGlyph(const GameFont* f, uint32_t code)
{
	int lo = 0, hi = f->count - 1;
	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		if (f->glyphs[mid].code == code)
			return &f->glyphs[mid];
		if (f->glyphs[mid].code < code)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return NULL;
}

// The next UTF-8 code point (advancing *s).
static uint32_t nextCode(const char** s)
{
	const uint8_t* p = (const uint8_t*)*s;
	uint32_t c = *p++;
	int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
	if (extra)
		c &= 0x3F >> extra;
	while (extra-- > 0 && (*p & 0xC0) == 0x80)
		c = (c << 6) | (*p++ & 0x3F);
	*s = (const char*)p;
	return c;
}

// The glyph for a code point after the game's substitutions (en dash and long vowel mark: hyphen).
static const FontGlyph* glyphFor(const GameFont* f, uint32_t code)
{
	const FontGlyph* g = findGlyph(f, code);
	if (!g && (code == 8211 || code == 12540))
		g = findGlyph(f, '-');
	return g;
}

int fontGlyphHeight(const GameFont* f, uint32_t code)
{
	const FontGlyph* g = f->ok ? glyphFor(f, code) : NULL;
	return g ? g->h : 0;
}

float fontMeasureWidth(const GameFont* f, const char* text)
{
	if (!f->ok)
		return 0;
	float w = 0;
	const char* s = text;
	while (*s) {
		uint32_t code = nextCode(&s);
		if (code == ' ' || code == 160) {
			w += (float)f->spaceSize;
			continue;
		}
		const FontGlyph* g = glyphFor(f, code);
		if (!g)
			continue;
		w += (float)g->w;
		if (*s)
			w += (float)(f->spacing + g->kerning);
	}
	return w;
}

static void drawRect(const GameFont* f, int x, int y, int w, int h, float left, float top, float scale, u32 color, float depth)
{
	C3D_Tex* tex = (C3D_Tex*)&f->tex;
	Tex3DS_SubTexture sub = {
		.width = (u16)w, .height = (u16)h,
		.left = (float)x / tex->width, .right = (float)(x + w) / tex->width,
		.top = 1.0f - (float)y / tex->height, .bottom = 1.0f - (float)(y + h) / tex->height,
	};
	C2D_Image img = { tex, &sub };
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, color, 1.0f);
	C2D_DrawImageAt(img, left, top, depth, &tint, scale, scale);
}

void fontDraw(const GameFont* f, const char* text, float x, float y, float scale, u32 color, u32 outline, float depth)
{
	if (!f->ok)
		return;
	// SpriteBatch multiplies a glyph by its color (an embossed font's black stays black).
	C2D_SetTintMode(C2D_TintMult);
	float px = x;
	const char* s = text;
	uint32_t prev = 0;
	u8 outlineA = (u8)(outline >> 24);
	while (*s) {
		uint32_t code = nextCode(&s);
		if (code == ' ' || code == 160) {
			px += (float)f->spaceSize * scale;
			prev = code;
			continue;
		}
		const FontGlyph* g = glyphFor(f, code);
		if (!g) {
			prev = code;
			continue;
		}
		float top = y + (float)g->offsetY * scale;
		if (g->ow > 0 && outlineA > 0) {
			// A translucent outline skips its first column after a letter (where it would overlap the last one's).
			int ox = g->ox, ow = g->ow;
			float dx = 0;
			if (outlineA < 255 && prev != 0 && prev != ' ') {
				ox++;
				ow--;
				dx = 1;
			}
			drawRect(f, ox, g->oy, ow, g->oh, px + dx, top, scale, outline, depth);
		}
		drawRect(f, g->x, g->y, g->w, g->h, px, top, scale, color, depth);
		px += (float)g->w * scale;
		if (*s)
			px += (float)(f->spacing + g->kerning) * scale;
		prev = code;
	}
	C2D_SetTintMode(C2D_TintSolid);
}

// A color part of the way from a to b.
static u32 lerpColor(u32 a, u32 b, float t)
{
	u32 out = 0;
	for (int k = 0; k < 32; k += 8) {
		float ca = (float)((a >> k) & 0xFF), cb = (float)((b >> k) & 0xFF);
		out |= (u32)(int)(ca + (cb - ca) * t + 0.5f) << k;
	}
	return out;
}

void fontDrawGradient(const GameFont* f, const char* text, float x, float y, float scale, u32 color, u32 color2, float depth)
{
	if (!f->ok)
		return;
	C2D_SetTintMode(C2D_TintMult);
	float px = x;
	const char* s = text;
	while (*s) {
		uint32_t code = nextCode(&s);
		if (code == ' ' || code == 160) {
			px += (float)f->spaceSize * scale;
			continue;
		}
		const FontGlyph* g = glyphFor(f, code);
		if (!g)
			continue;
		float top = y + (float)g->offsetY * scale;
		// The shader glyph's green is 128 + the row's height from the baseline; the shader goes from the text color
		// (green up to 110) to the second color (from 120). Rows of one color are drawn together.
		int r = 0;
		while (r < g->h) {
			float t = (float)(r + g->offsetY + 18) / 10.0f;
			t = t < 0 ? 0 : t > 1 ? 1 : t;
			int n = 1;
			if (t == 0 || t == 1)
				while (r + n < g->h) {
					float tn = (float)(r + n + g->offsetY + 18) / 10.0f;
					if ((t == 0 && tn > 0) || (t == 1 && tn < 1))
						break;
					n++;
				}
			drawRect(f, g->x, g->y + r, g->w, n, px, top + (float)r * scale, scale, lerpColor(color, color2, t), depth);
			r += n;
		}
		px += (float)g->w * scale;
		if (*s)
			px += (float)(f->spacing + g->kerning) * scale;
	}
	C2D_SetTintMode(C2D_TintSolid);
}

// ---- MenuTitleHeader's outline as rectangles ----
// The outline stamps the whole text 24 times around it (3 px out) in the outer color, then 25 times (2 px out) in the
// inner color. With both colors opaque and the glyphs white wherever they aren't clear (the title font's), each stamp
// paints exactly its color wherever the text covers, so the stamps leave the text widened by 3 px (a 7x7 square) in
// the outer color, with the text widened by 2 px in the inner color over it. Those two shapes as rectangles paint the
// same pixels: ~190 rectangles for an "Episode N Clear!" instead of ~750 glyphs, and a tenth of the fill. The stamps'
// quads, clear corners and all, also set the depth over each glyph widened by 3 px: clear rectangles set it the same.
// A text's rectangles (from its position on the baseline) are made once and kept for the last few texts drawn so,
// until their font is freed.
//
// In a fade (the colors translucent, MenuTitleHeader's alpha on both) a stamp doesn't paint flat: each one blends its
// color over what's there, so a pixel under n of a pass's stamps is blended n times. A texture of the text's counts
// (how many of the outer stamps cover each pixel, and how many of the inner) draws that pass as one quad per count n:
// the alpha test passes where at least n stamps cover, and the blend takes the pass's alpha as its constant (the
// texture's alpha only feeds the test), so each pixel gets its color blended at that alpha exactly as many times as
// the stamps blend it, in the same order of passes: the stamps' pixels, ~50 quads in place of ~1000 glyphs.

typedef struct {
	int16_t x, y, w, h;
} OutlineRect;

#define OUTLINE_MAX_COUNT 63 // (the most stamps of a pass over a pixel a count texture holds: 4 alpha steps each)

typedef struct {
	C3D_Tex     tex;             // A8: the outer stamps over each pixel (times step) in its top h rows, the inner's below
	int         x0, y0, w, h;    // the counted area from the text's position (its glyphs widened by 3 px all round)
	int         step;            // (a count's alpha)
	int         most[2];         // the most stamps over a pixel: the outer's, the inner's
	OutlineRect box[2][OUTLINE_MAX_COUNT]; // where n or more of a pass's stamps cover: box[pass][n - 1], from (x0, y0)
} OutlineCounts;

typedef struct {
	const GameFont* font;
	char            text[96];
	unsigned        lastUse;
	int             outerCount, innerCount, depthCount; // (outerCount -1: can't be drawn so)
	OutlineCounts*  counts;     // (made at the text's first draw in a fade; NULL till then)
	bool            noCounts;   // (they can't be made: a fade drawn by stamps)
	unsigned        drawnFrame; // (gFontFrames at its last fade draw: its texture freed only once that frame's done)
	OutlineRect     rects[];    // (the outer shape's, the inner's, then the depth's)
} OutlinePlan;

#define OUTLINE_PLANS 8
static OutlinePlan* gOutlinePlans[OUTLINE_PLANS];
static unsigned     gOutlineUses;
// Frames ended (fontFrameEnd), and the count textures let go of in the frame their text was drawn in a fade: the GPU
// reads a frame's textures after the frame's end, so those are freed at the next frame's end
static unsigned       gFontFrames;
static OutlineCounts* gDeadCounts[OUTLINE_PLANS];

static void freeCounts(OutlineCounts* c)
{
	if (c) {
		C3D_TexDelete(&c->tex);
		free(c);
	}
}

// (a plan let go of while its font stays: its count texture kept till its frame's done if it was drawn in this one)
static void dropPlan(OutlinePlan* p)
{
	if (p && p->counts && p->drawnFrame == gFontFrames) {
		int i = 0;
		while (i < OUTLINE_PLANS - 1 && gDeadCounts[i])
			i++;
		freeCounts(gDeadCounts[i]); // (all of them taken in one frame: never, with as many places as plans)
		gDeadCounts[i] = p->counts;
		p->counts = NULL;
	}
	if (p)
		freeCounts(p->counts);
	free(p);
}

void fontFrameEnd(void)
{
	gFontFrames++;
	for (int i = 0; i < OUTLINE_PLANS; i++) {
		freeCounts(gDeadCounts[i]);
		gDeadCounts[i] = NULL;
	}
}

static void freeOutlinePlans(const GameFont* f)
{
	for (int i = 0; i < OUTLINE_PLANS; i++)
		if (gOutlinePlans[i] && gOutlinePlans[i]->font == f) {
			freeCounts(gOutlinePlans[i]->counts); // (with its font, as the font's own sheet is)
			free(gOutlinePlans[i]);
			gOutlinePlans[i] = NULL;
		}
}

void fontFree(GameFont* f)
{
	freeOutlinePlans(f);
	if (f->ok)
		C3D_TexDelete(&f->tex);
	free(f->blob);
	memset(f, 0, sizeof(*f));
}

// The next glyph fontDraw puts down at scale 1: *x its left from the text's start (*px advanced past it); NULL at the end.
static const FontGlyph* nextGlyph(const GameFont* f, const char** s, int* px, int* x)
{
	while (**s) {
		uint32_t code = nextCode(s);
		if (code == ' ' || code == 160) {
			*px += f->spaceSize;
			continue;
		}
		const FontGlyph* g = glyphFor(f, code);
		if (!g)
			continue;
		*x = *px;
		*px += g->w;
		if (**s)
			*px += f->spacing + g->kerning;
		return g;
	}
	return NULL;
}

// A texel of an RGBA4 sheet (8x8 tiles, the texels within one in Z order), x and y from its top left.
static unsigned texelRGBA4(const C3D_Tex* tex, int x, int y)
{
	static const uint8_t kX[8] = { 0, 1, 4, 5, 16, 17, 20, 21 }, kY[8] = { 0, 2, 8, 10, 32, 34, 40, 42 };
	const uint16_t* d = tex->data;
	return d[((unsigned)(y >> 3) * (tex->width >> 3) + (unsigned)(x >> 3)) * 64 + kX[x & 7] + kY[y & 7]];
}

// The pixels the text's glyphs cover at scale 1: h rows of (w + 31) / 32 words (bit x & 31 of word x >> 5), (0, 0) at
// (*x0, *y0) from the text's position, margin clear columns and rows all round; malloc'd. NULL when a glyph isn't all
// white or clear, or the sheet isn't RGBA4 (the only one read here).
static uint32_t* whiteMask(const GameFont* f, const char* text, int margin, int* x0, int* y0, int* w, int* h)
{
	if (!f->ok || f->tex.fmt != GPU_RGBA4)
		return NULL;
	dataDecodeFinish(); // (its texels read here: a font loaded during a load's decoding, decoded by now)
	int left = 0, right = 0, top = 0, bottom = 0, px = 0, gx;
	bool any = false;
	const FontGlyph* g;
	for (const char* s = text; (g = nextGlyph(f, &s, &px, &gx));) {
		if (!any || gx < left)
			left = gx;
		if (!any || gx + g->w > right)
			right = gx + g->w;
		if (!any || g->offsetY < top)
			top = g->offsetY;
		if (!any || g->offsetY + g->h > bottom)
			bottom = g->offsetY + g->h;
		any = true;
	}
	if (!any)
		return NULL;
	*x0 = left - margin;
	*y0 = top - margin;
	*w = right - left + 2 * margin;
	*h = bottom - top + 2 * margin;
	int stride = (*w + 31) / 32;
	uint32_t* m = calloc((size_t)stride * *h, 4);
	if (!m)
		return NULL;
	px = 0;
	for (const char* s = text; (g = nextGlyph(f, &s, &px, &gx));)
		for (int r = 0; r < g->h; r++)
			for (int c = 0; c < g->w; c++) {
				unsigned v = texelRGBA4(&f->tex, g->x + c, g->y + r), a = v & 15;
				if (a == 0)
					continue;
				if (a != 15 || v >> 4 != 0xFFF) {
					free(m);
					return NULL;
				}
				int mx = gx + c - *x0;
				m[(size_t)(g->offsetY - *y0 + r) * stride + (mx >> 5)] |= 1u << (mx & 31);
			}
	return m;
}

// The mask (rows of n words) widened by r every way (a (2r + 1) square) into dst, through tmp. (The mask's clear
// margin is at least r, so nothing goes past its sides.)
static void widen(const uint32_t* src, uint32_t* tmp, uint32_t* dst, int n, int h, int r)
{
	for (int y = 0; y < h; y++) {
		uint32_t* t = tmp + y * n;
		memcpy(t, src + y * n, 4 * (size_t)n);
		for (int k = 0; k < r; k++) {
			uint32_t below = 0; // (the word before's last bit, before it was widened)
			for (int i = 0; i < n; i++) {
				uint32_t v = t[i], after = i + 1 < n ? t[i + 1] : 0;
				t[i] = v | v << 1 | below | v >> 1 | after << 31;
				below = v >> 31;
			}
		}
	}
	for (int y = 0; y < h; y++)
		for (int i = 0; i < n; i++) {
			uint32_t v = 0;
			for (int d = y - r; d <= y + r; d++)
				if (d >= 0 && d < h)
					v |= tmp[d * n + i];
			dst[y * n + i] = v;
		}
}

// The first pixel from x on that's set (or clear) in a row of n words; n * 32 if none.
static int nextBit(const uint32_t* row, int n, int x, bool set)
{
	while (x < n * 32) {
		uint32_t word = (set ? row[x >> 5] : ~row[x >> 5]) & ~0u << (x & 31);
		if (word)
			return (x & ~31) + __builtin_ctz(word);
		x = (x & ~31) + 32;
	}
	return n * 32;
}

// The mask's rows' runs as rectangles, each run going on down while the rows below have the same one; out NULL: only
// counted. runs: room for two rows' runs (6 * (w / 2 + 1)).
static int maskRects(const uint32_t* m, int w, int h, int x0, int y0, OutlineRect* out, int16_t* runs)
{
	int16_t* prev = runs; // (start, end, first row) per run
	int16_t* cur = runs + 3 * (w / 2 + 1);
	int words = (w + 31) / 32, n = 0, np = 0;
	for (int y = 0; y <= h; y++) {
		int nc = 0;
		const uint32_t* row = m + y * words;
		for (int x = y < h ? nextBit(row, words, 0, true) : w; x < w; x = nextBit(row, words, x, true)) {
			int start = x;
			x = nextBit(row, words, x, false);
			cur[3 * nc] = (int16_t)start;
			cur[3 * nc + 1] = (int16_t)x;
			cur[3 * nc + 2] = (int16_t)y;
			nc++;
		}
		for (int i = 0, j = 0; i < np; i++) {
			while (j < nc && cur[3 * j] < prev[3 * i])
				j++;
			if (j < nc && cur[3 * j] == prev[3 * i] && cur[3 * j + 1] == prev[3 * i + 1]) {
				cur[3 * j + 2] = prev[3 * i + 2];
				continue;
			}
			if (out)
				out[n] = (OutlineRect){ (int16_t)(x0 + prev[3 * i]), (int16_t)(y0 + prev[3 * i + 2]),
				                        (int16_t)(prev[3 * i + 1] - prev[3 * i]), (int16_t)(y - prev[3 * i + 2]) };
			n++;
		}
		int16_t* t = prev;
		prev = cur;
		cur = t;
		np = nc;
	}
	return n;
}

// The text's rectangles, made if they aren't kept (in the place of the one used longest ago); NULL when it can't be
// drawn so.
static OutlinePlan* outlinePlan(const GameFont* f, const char* text)
{
	for (int i = 0; i < OUTLINE_PLANS; i++) {
		OutlinePlan* p = gOutlinePlans[i];
		if (p && p->font == f && !strcmp(p->text, text)) {
			p->lastUse = ++gOutlineUses;
			return p->outerCount >= 0 ? p : NULL;
		}
	}
	int slot = 0; // (an empty place, else the one used longest ago)
	for (int i = 0; i < OUTLINE_PLANS; i++) {
		if (!gOutlinePlans[i]) {
			slot = i;
			break;
		}
		if (gOutlinePlans[i]->lastUse < gOutlinePlans[slot]->lastUse)
			slot = i;
	}
	int mx, my, w, h, glyphs = 0, px = 0, gx;
	for (const char* s = text; nextGlyph(f, &s, &px, &gx);)
		glyphs++;
	uint32_t* m = strlen(text) < sizeof(gOutlinePlans[0]->text) ? whiteMask(f, text, 3, &mx, &my, &w, &h) : NULL;
	int size = m ? (w + 31) / 32 * h : 0; // (a mask's words)
	uint32_t* shapes = m ? malloc(4 * (size_t)size * 3) : NULL; // (a pass's, the outer shape, the inner)
	int16_t* runs = shapes ? malloc(sizeof(int16_t) * 6 * (size_t)(w / 2 + 1)) : NULL;
	int outer = 0, inner = 0;
	if (runs) {
		widen(m, shapes, shapes + size, (w + 31) / 32, h, 3);
		widen(m, shapes, shapes + 2 * size, (w + 31) / 32, h, 2);
		outer = maskRects(shapes + size, w, h, mx, my, NULL, runs);
		inner = maskRects(shapes + 2 * size, w, h, mx, my, NULL, runs);
	}
	OutlinePlan* p = malloc(sizeof(OutlinePlan) + sizeof(OutlineRect) * (size_t)(runs ? outer + inner + glyphs : 0));
	if (p) {
		dropPlan(gOutlinePlans[slot]);
		gOutlinePlans[slot] = p;
		p->font = f;
		snprintf(p->text, sizeof(p->text), "%s", text);
		p->lastUse = ++gOutlineUses;
		p->outerCount = runs ? outer : -1;
		p->innerCount = inner;
		p->depthCount = runs ? glyphs : 0;
		p->counts = NULL;
		p->noCounts = false;
		p->drawnFrame = 0;
		if (runs) {
			maskRects(shapes + size, w, h, mx, my, p->rects, runs);
			maskRects(shapes + 2 * size, w, h, mx, my, p->rects + outer, runs);
			OutlineRect* d = p->rects + outer + inner;
			const FontGlyph* g;
			px = 0;
			for (const char* s = text; (g = nextGlyph(f, &s, &px, &gx));)
				*d++ = (OutlineRect){ (int16_t)(gx - 3), (int16_t)(g->offsetY - 3), (int16_t)(g->w + 6), (int16_t)(g->h + 6) };
		}
	}
	free(runs);
	free(shapes);
	free(m);
	return p && p->outerCount >= 0 ? p : NULL;
}

// The text's stamp counts (the outline's in a fade), made the first time; NULL when they can't be: a glyph's texel
// neither white nor clear, too many stamps over a pixel, the area too big for a texture, or no memory.
static OutlineCounts* makeCounts(const GameFont* f, const char* text)
{
	static const uint8_t kX[8] = { 0, 1, 4, 5, 16, 17, 20, 21 }, kY[8] = { 0, 2, 8, 10, 32, 34, 40, 42 };
	if (!f->ok || f->tex.fmt != GPU_RGBA4)
		return NULL;
	dataDecodeFinish(); // (its texels read here)
	int left = 0, right = 0, top = 0, bottom = 0, px = 0, gx;
	bool any = false;
	const FontGlyph* g;
	for (const char* s = text; (g = nextGlyph(f, &s, &px, &gx));) {
		left = !any || gx < left ? gx : left;
		right = !any || gx + g->w > right ? gx + g->w : right;
		top = !any || g->offsetY < top ? g->offsetY : top;
		bottom = !any || g->offsetY + g->h > bottom ? g->offsetY + g->h : bottom;
		any = true;
	}
	int w = right - left + 6, h = bottom - top + 6;
	if (!any || w > 1024 || 2 * h > 1024)
		return NULL;
	int wp = (w + 7) & ~7; // (whole tiles: the columns past w are clear, 3 px from any glyph, so their counts are 0)
	// The glyphs' white texels over each pixel at the text's own place (more than one where glyphs overlap: a stamp
	// blends each of its glyphs); then (see below) the rows' sums, the columns' running sums and a row's running sum
	uint8_t* cover = calloc((size_t)wp * h * 3 + 2 * (size_t)wp, 1);
	uint16_t* run = malloc(sizeof(uint16_t) * ((size_t)wp + 9));
	OutlineCounts* c = calloc(1, sizeof(OutlineCounts));
	bool ok = cover && run && c;
	int most = 0; // (the most glyphs over a pixel)
	const uint16_t* sheet = f->tex.data;
	px = 0;
	for (const char* s = text; ok && (g = nextGlyph(f, &s, &px, &gx));)
		for (int r = 0; ok && r < g->h; r++) {
			int sy = g->y + r;
			const uint16_t* srow = sheet + (((sy >> 3) * (f->tex.width >> 3)) << 6) + kY[sy & 7]; // (texelRGBA4's)
			uint8_t* q = &cover[(size_t)(g->offsetY - top + 3 + r) * wp + (gx - left + 3)];
			for (int k = 0; k < g->w; k++, q++) {
				int sx = g->x + k;
				unsigned v = srow[((sx >> 3) << 6) + kX[sx & 7]], a = v & 15;
				if (a == 0)
					continue;
				if (a != 15 || v >> 4 != 0xFFF) {
					ok = false;
					break;
				}
				*q = (uint8_t)(*q + 1);
				most = *q > most ? *q : most;
			}
		}
	// (a count's alpha: room for the most a pixel could have, 25 inner stamps over each of its glyphs)
	int step = most ? 255 / (25 * most) : 0;
	int tw = 8, th = 8;
	while (tw < wp)
		tw *= 2;
	while (th < 2 * h)
		th *= 2;
	if (!ok || !most || 25 * most > OUTLINE_MAX_COUNT || !C3D_TexInit(&c->tex, (u16)tw, (u16)th, GPU_A8)) {
		free(c);
		free(run);
		free(cover);
		return NULL;
	}
	uint8_t* d = c->tex.data;
	memset(d, 0, c->tex.size);
	uint8_t alpha[OUTLINE_MAX_COUNT + 1];
	for (int v = 0; v <= OUTLINE_MAX_COUNT; v++)
		alpha[v] = (uint8_t)(v * step);
	// A pixel's stamps: the text's covers within 2 px of it every way (the inner's 5x5 offsets), and within 3 px but not
	// 2 (the outer's 24). Each row's 5 and 7 wide sums (by its running sum, from 4 clear pixels before the row: the
	// glyphs are 3 px in from the area's sides, so no sum needs its ends cut), then down the rows the sums of 5 and 7 of
	// those (kept going: the row coming in added, the one going out taken off).
	uint8_t *r5 = cover + (size_t)wp * h, *r7 = r5 + (size_t)wp * h, *s5 = r7 + (size_t)wp * h, *s7 = s5 + wp;
	for (int y = 0; y < h; y++) {
		const uint8_t* cv = cover + (size_t)y * wp;
		for (int i = 0; i <= 4; i++)
			run[i] = 0;
		for (int x = 0; x < wp; x++)
			run[x + 5] = (uint16_t)(run[x + 4] + cv[x]);
		for (int i = wp + 5; i < wp + 9; i++)
			run[i] = run[wp + 4];
		uint8_t *o5 = r5 + (size_t)y * wp, *o7 = r7 + (size_t)y * wp;
		for (int x = 0; x < wp; x++) {
			o5[x] = (uint8_t)(run[x + 7] - run[x + 2]);
			o7[x] = (uint8_t)(run[x + 8] - run[x + 1]);
		}
	}
	for (int k = 0; k < 4 && k < h; k++)
		for (int x = 0; x < wp; x++) {
			s5[x] = (uint8_t)(s5[x] + (k < 3 ? r5[(size_t)k * wp + x] : 0));
			s7[x] = (uint8_t)(s7[x] + r7[(size_t)k * wp + x]);
		}
	// (each level's rows: those whose most is the level or more; its columns are the whole area's)
	uint8_t rowMost[2][512];
	for (int y = 0; y < h; y++) {
		if (y > 0) {
			const uint8_t *in5 = y + 2 < h ? r5 + (size_t)(y + 2) * wp : NULL, *out5 = y >= 3 ? r5 + (size_t)(y - 3) * wp : NULL;
			const uint8_t *in7 = y + 3 < h ? r7 + (size_t)(y + 3) * wp : NULL, *out7 = y >= 4 ? r7 + (size_t)(y - 4) * wp : NULL;
			for (int x = 0; in5 && x < wp; x++)
				s5[x] = (uint8_t)(s5[x] + in5[x]);
			for (int x = 0; out5 && x < wp; x++)
				s5[x] = (uint8_t)(s5[x] - out5[x]);
			for (int x = 0; in7 && x < wp; x++)
				s7[x] = (uint8_t)(s7[x] + in7[x]);
			for (int x = 0; out7 && x < wp; x++)
				s7[x] = (uint8_t)(s7[x] - out7[x]);
		}
		// (the texture's rows: the outer's count at y, the inner's at h + y; a tile's 8 texels of a row at kX)
		uint8_t* to = d + ((((y >> 3) * (tw >> 3)) << 6) + kY[y & 7]);
		uint8_t* ti = d + (((((h + y) >> 3) * (tw >> 3)) << 6) + kY[(h + y) & 7]);
		unsigned ro = 0, ri = 0;
		for (int xt = 0; xt < wp; xt += 8, to += 64, ti += 64) {
			const uint8_t *a5 = s5 + xt, *a7 = s7 + xt;
#define COUNTS_TEXEL(k)                                    \
	{                                                      \
		unsigned vi = a5[k], vo = (unsigned)a7[k] - vi;    \
		to[kX[k]] = alpha[vo];                             \
		ti[kX[k]] = alpha[vi];                             \
		ro = vo > ro ? vo : ro;                            \
		ri = vi > ri ? vi : ri;                            \
	}
			COUNTS_TEXEL(0) COUNTS_TEXEL(1) COUNTS_TEXEL(2) COUNTS_TEXEL(3)
			COUNTS_TEXEL(4) COUNTS_TEXEL(5) COUNTS_TEXEL(6) COUNTS_TEXEL(7)
#undef COUNTS_TEXEL
		}
		rowMost[0][y] = (uint8_t)ro;
		rowMost[1][y] = (uint8_t)ri;
	}
	for (int pass = 0; pass < 2; pass++) {
		int levels = 0;
		for (int y = 0; y < h; y++)
			levels = rowMost[pass][y] > levels ? rowMost[pass][y] : levels;
		c->most[pass] = levels;
		for (int v = 1; v <= levels; v++) {
			int ya = 0, yb = h - 1;
			while (rowMost[pass][ya] < v)
				ya++;
			while (rowMost[pass][yb] < v)
				yb--;
			c->box[pass][v - 1] = (OutlineRect){ 0, (int16_t)ya, (int16_t)w, (int16_t)(yb - ya + 1) };
		}
	}
	c->x0 = left - 3;
	c->y0 = top - 3;
	c->w = w;
	c->h = h;
	c->step = step;
	C3D_TexFlush(&c->tex);
	C3D_TexSetFilter(&c->tex, GPU_NEAREST, GPU_NEAREST);
	free(run);
	free(cover);
	return c;
}

// The outline's two passes from the counts: level n of a pass where n or more of its stamps cover, in its color at its
// alpha (the blend's constant), for every n; then citro2d's own state back. A level's quad carries its threshold
// (between n - 1 and n counts) as its vertex alpha: the stage after citro2d's takes it from the texture's count, and
// the alpha test passes what's left over, so a pass's levels go to the GPU as one draw.
static void drawCounts(const OutlineCounts* c, float x, float y, u32 inner, u32 outer, float depth)
{
	palEnd();
	C2D_Flush();
	C3D_TexEnv* e = C3D_GetTexEnv(4); // (after citro2d's stages: the pass's color; the count over the level's threshold)
	C3D_TexEnvInit(e);
	C3D_TexEnvSrc(e, C3D_RGB, GPU_CONSTANT, 0, 0);
	C3D_TexEnvOpRgb(e, GPU_TEVOP_RGB_SRC_COLOR, 0, 0);
	C3D_TexEnvFunc(e, C3D_RGB, GPU_REPLACE);
	C3D_TexEnvSrc(e, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
	C3D_TexEnvOpAlpha(e, GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_SRC_ALPHA, 0);
	C3D_TexEnvFunc(e, C3D_Alpha, GPU_SUBTRACT);
	C3D_AlphaTest(true, GPU_GREATER, 0);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_CONSTANT_ALPHA, GPU_ONE_MINUS_CONSTANT_ALPHA, GPU_CONSTANT_ALPHA,
	               GPU_ONE_MINUS_CONSTANT_ALPHA);
	const u32 colors[2] = { outer, inner };
	for (int pass = 0; pass < 2; pass++) {
		if (!(colors[pass] >> 24)) // (stamps at alpha 0 leave every pixel as it is)
			continue;
		e = C3D_GetTexEnv(4); // (marked changed: citro3d sends a stage again only when it's got)
		C3D_TexEnvColor(e, colors[pass]);
		C3D_BlendingColor(colors[pass] & 0xFF000000u);
		for (int n = 1; n <= c->most[pass]; n++) {
			const OutlineRect* b = &c->box[pass][n - 1];
			int ty = pass * c->h + b->y;
			Tex3DS_SubTexture sub = {
				.width = (u16)b->w, .height = (u16)b->h,
				.left = (float)b->x / c->tex.width, .right = (float)(b->x + b->w) / c->tex.width,
				.top = 1.0f - (float)ty / c->tex.height, .bottom = 1.0f - (float)(ty + b->h) / c->tex.height,
			};
			C2D_Image img = { (C3D_Tex*)&c->tex, &sub };
			C2D_ImageTint tint;
			C2D_PlainImageTint(&tint, (u32)(c->step * (n - 1) + c->step / 2) << 24, 0);
			C2D_DrawImageAt(img, x + (float)(c->x0 + b->x), y + (float)(c->y0 + b->y), depth, &tint, 1, 1);
		}
		C2D_Flush();
	}
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_TexEnvInit(C3D_GetTexEnv(4));
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
	               GPU_ONE_MINUS_SRC_ALPHA);
}

void fontPrepareTitleOutline(const GameFont* f, const char* text)
{
	OutlinePlan* p = f && text && text[0] ? outlinePlan(f, text) : NULL;
	if (p && !p->counts && !p->noCounts) {
		p->counts = makeCounts(f, text);
		p->noCounts = !p->counts;
	}
}

bool fontDrawTitleOutline(const GameFont* f, const char* text, float x, float y, u32 inner, u32 outer, float depth)
{
	if (x != floorf(x) || y != floorf(y))
		return false;
	bool opaque = inner >> 24 == 0xFF && outer >> 24 == 0xFF;
	OutlinePlan* p = outlinePlan(f, text);
	if (!p)
		return false;
	if (!opaque) {
		if (!p->counts && !p->noCounts) {
			p->counts = makeCounts(f, text);
			p->noCounts = !p->counts;
		}
		if (!p->counts)
			return false;
		p->drawnFrame = gFontFrames;
		drawCounts(p->counts, x, y, inner, outer, depth);
	}
	const OutlineRect* r = p->rects;
	for (int i = 0; opaque && i < p->outerCount; i++, r++)
		C2D_DrawRectSolid(x + (float)r->x, y + (float)r->y, depth, (float)r->w, (float)r->h, outer);
	for (int i = 0; opaque && i < p->innerCount; i++, r++)
		C2D_DrawRectSolid(x + (float)r->x, y + (float)r->y, depth, (float)r->w, (float)r->h, inner);
	r = p->rects + p->outerCount + p->innerCount;
	for (int i = 0; i < p->depthCount; i++, r++)
		C2D_DrawRectSolid(x + (float)r->x, y + (float)r->y, depth, (float)r->w, (float)r->h, 0);
	return true;
}
