#include "font.h"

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

void fontFree(GameFont* f)
{
	if (f->ok)
		C3D_TexDelete(&f->tex);
	free(f->blob);
	memset(f, 0, sizeof(*f));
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
