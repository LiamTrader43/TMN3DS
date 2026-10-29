#include "font.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data.h"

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

typedef struct {
	int16_t x, y, w, h;
} OutlineRect;

typedef struct {
	const GameFont* font;
	char            text[96];
	unsigned        lastUse;
	int             outerCount, innerCount, depthCount; // (outerCount -1: can't be drawn so)
	OutlineRect     rects[];                            // (the outer shape's, the inner's, then the depth's)
} OutlinePlan;

#define OUTLINE_PLANS 4
static OutlinePlan* gOutlinePlans[OUTLINE_PLANS];
static unsigned     gOutlineUses;

static void freeOutlinePlans(const GameFont* f)
{
	for (int i = 0; i < OUTLINE_PLANS; i++)
		if (gOutlinePlans[i] && gOutlinePlans[i]->font == f) {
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
static const OutlinePlan* outlinePlan(const GameFont* f, const char* text)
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
		free(gOutlinePlans[slot]);
		gOutlinePlans[slot] = p;
		p->font = f;
		snprintf(p->text, sizeof(p->text), "%s", text);
		p->lastUse = ++gOutlineUses;
		p->outerCount = runs ? outer : -1;
		p->innerCount = inner;
		p->depthCount = runs ? glyphs : 0;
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

bool fontDrawTitleOutline(const GameFont* f, const char* text, float x, float y, u32 inner, u32 outer, float depth)
{
	if (inner >> 24 != 0xFF || outer >> 24 != 0xFF || x != floorf(x) || y != floorf(y))
		return false;
	const OutlinePlan* p = outlinePlan(f, text);
	if (!p)
		return false;
	const OutlineRect* r = p->rects;
	for (int i = 0; i < p->outerCount; i++, r++)
		C2D_DrawRectSolid(x + (float)r->x, y + (float)r->y, depth, (float)r->w, (float)r->h, outer);
	for (int i = 0; i < p->innerCount; i++, r++)
		C2D_DrawRectSolid(x + (float)r->x, y + (float)r->y, depth, (float)r->w, (float)r->h, inner);
	for (int i = 0; i < p->depthCount; i++, r++)
		C2D_DrawRectSolid(x + (float)r->x, y + (float)r->y, depth, (float)r->w, (float)r->h, 0);
	return true;
}
