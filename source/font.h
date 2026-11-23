// The game's bitmap fonts (Paris GameFont), packed by tools/pack_fonts.py: white glyph masks drawn in the text color,
// each over its outline glyph drawn in the outline color.
#pragma once
#include <citro2d.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
	uint32_t code;
	uint16_t x, y, w, h;     // the glyph on the sheet
	uint16_t ox, oy, ow, oh; // its outline (ow 0: none)
	int16_t  offsetY, kerning;
} FontGlyph;

typedef struct {
	void*            blob;
	const FontGlyph* glyphs; // sorted by code
	int              count;
	int              spacing, spaceSize, fontSize;
	C3D_Tex          tex;
	bool             ok;
} GameFont;

// Loads font/<name>.fnt and its sheet; false (and ok false) if it can't.
bool fontLoad(GameFont* f, const char* name);
void fontFree(GameFont* f);
// GameFont.MeasureString's width (UTF-8 text).
float fontMeasureWidth(const GameFont* f, const char* text);
// A glyph's height (its zone's; 0 if the font hasn't it): GameFont.MeasureString("A").Y is the 'A's.
int fontGlyphHeight(const GameFont* f, uint32_t code);
// GameFont.Render: each glyph at pos + its offsetY (pos is on the baseline), its outline under it.
void fontDraw(const GameFont* f, const char* text, float x, float y, float scale, u32 color, u32 outline, float depth);
// GameFont.Render under the GradientFontShader (smooth): each glyph from the text color at its top to color2 at its
// bottom, over the rows 17 to 8 above the baseline (the title font's shader glyphs), no outline.
void fontDrawGradient(const GameFont* f, const char* text, float x, float y, float scale, u32 color, u32 color2, float depth);
// MenuTitleHeader's outline at scale 1, the text at (x, y) on its baseline: the same pixels and depth as the text
// stamped in the outer color at every offset 3 px out, then in the inner color at every offset within 2 px, drawn as
// rectangles, or in a fade (the colors translucent) from a texture of the stamps' counts (font.c says how). False,
// nothing drawn, when it can't be: (x, y) not whole pixels, the font's glyphs not white wherever they aren't clear, or
// (in a fade) no memory for the counts.
bool fontDrawTitleOutline(const GameFont* f, const char* text, float x, float y, u32 inner, u32 outer, float depth);
// The text's outline made ready to draw in a fade (its rectangles and stamp counts), so its first fade frame doesn't
// make them: for a fading title known at a load (kept with the last few texts drawn, until their font is freed)
void fontPrepareTitleOutline(const GameFont* f, const char* text);
// After each frame's end (saveicon.c's C3D_FrameEnd wrap): count textures let go of during the frame freed now
void fontFrameEnd(void);
