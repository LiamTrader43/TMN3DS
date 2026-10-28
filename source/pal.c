#include "pal.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "pal2d_shbin.h"

static DVLB_s*         gShader;
static shaderProgram_s gProgram;
static C3D_LightEnv    gEnv;
static C3D_Light       gLight;
// What the GPU's LUTs hold: the red, green and blue reflection LUTs and the Fresnel LUT (alpha). citro3d uploads them
// whole when the app comes back from the HOME menu, so they're kept as the GPU has them. gEntry: the palette color
// (RGBA8, as in the palettes) each entry holds.
static C3D_LightLut gLut[4];
static u32          gEntry[256];
static const GPU_LIGHTLUTID kLutId[4] = { GPU_LUT_RR, GPU_LUT_RG, GPU_LUT_RB, GPU_LUT_FR };

// The measure (palInit): the LUT entry each texel value reads, and the LUT value giving each 8-bit color and alpha
static uint8_t  gMap8[256], gMap4[16];
static uint16_t gColor[256], gAlpha[256];
static char     gSummary[160] = "palette: not measured";

static bool           gActive;  // index sheet draws going: the lighting on, citro2d's stages reading its color
static bool           gArmed;   // (between palBegin and palDone: the draws are index sheet draws)
static const uint8_t* gPalette; // the palette in the LUTs (for sheets of gFormat)
static GPU_TEXCOLOR   gFormat;
// palBegin's palette, put in the LUTs at its first draw (never, for a sheet whose pieces are all off the screen)
static const uint8_t* gWant;
static int            gWantColors;
static GPU_TEXCOLOR   gWantFormat;
static C3D_TexEnv*    gStage[4];

// citro2d's stages 0-3 (its tint modes) read a sheet's color as the texture's: an index sheet's is the lighting's
// secondary color. Turns one source into the other wherever a stage reads it.
static void swapStageSource(GPU_TEVSRC from, GPU_TEVSRC to)
{
	for (int i = 0; i < 4; i++) {
		u16 src[2] = { gStage[i]->srcRgb, gStage[i]->srcAlpha };
		bool changed = false;
		for (int j = 0; j < 2; j++)
			for (int n = 0; n < 3; n++)
				if (((src[j] >> (4 * n)) & 0xF) == from) {
					src[j] = (u16)((src[j] & ~(0xF << (4 * n))) | to << (4 * n));
					changed = true;
				}
		if (changed) {
			C3D_TexEnv* e = C3D_GetTexEnv(i); // (marks it for the next draw)
			e->srcRgb = src[0];
			e->srcAlpha = src[1];
		}
	}
}

static void enter(void)
{
	if (gActive)
		return;
	C2D_Flush();
	C3D_LightEnvBind(&gEnv);
	gActive = true;
}

void palEnd(void)
{
	if (!gActive)
		return;
	C2D_Flush();
	swapStageSource(GPU_FRAGMENT_SECONDARY_COLOR, GPU_TEXTURE0);
	C3D_LightEnvBind(NULL);
	gActive = false;
	gArmed = false;
}

// A run of changed LUT entries, sent in one command per LUT (entries within it that didn't change go again as they
// are, cheaper than another command for a few)
typedef struct {
	int first, last; // (first < 0: none)
} Run;

static void runSend(Run* r, int lut0, int lut1)
{
	if (r->first < 0)
		return;
	for (int l = lut0; l < lut1; l++) {
		GPUCMD_AddWrite(GPUREG_LIGHTING_LUT_INDEX, GPU_LIGHTLUTIDX(GPU_LUTSELECT_COMMON, kLutId[l], r->first));
		GPUCMD_AddWrites(GPUREG_LIGHTING_LUT_DATA0, &gLut[l].data[r->first], r->last - r->first + 1);
	}
	r->first = -1;
}

// (an entry past the run's last, within 4 of it, joins it)
static inline void runAdd(Run* r, int e, int lut0, int lut1)
{
	if (r->first >= 0 && e > r->last && e - r->last <= 4) {
		r->last = e;
		return;
	}
	runSend(r, lut0, lut1);
	r->first = r->last = e;
}

// (the most one palette's upload writes to the command buffer, every entry a run of its own: 4 words of commands, one
// of alignment and its own; and room kept for the frame's other commands)
#define UPLOAD_ROOM (4 * 256 * 6 + 4096)

// The palette into the LUTs: the entries the sheet's texels can use (an L4 sheet's 16; else the palette's own colors,
// up to its last visible one: no texel uses another; or all of a game palette row), each compared with the color its
// entry holds. A changed one's words are written and sent, the color LUTs' together, the alpha LUT's apart (one opaque
// palette after another: none of it). False if the frame's command buffer hasn't the room (citro3d's buffer is the
// frame's: commands past it would be lost); the colors stay the last palette's.
static bool upload(const uint8_t* palette, int colors, GPU_TEXCOLOR fmt)
{
	if (gpuCmdBufSize - gpuCmdBufOffset < UPLOAD_ROOM)
		return false;
	const uint8_t* map = fmt == GPU_L4 ? gMap4 : gMap8;
	int count = fmt == GPU_L4 ? 16 : colors;
	if (!count) {
		count = 256;
		while (count > 1 && !palette[(count - 1) * 4 + 3])
			count--;
	}
	Run rgb = { -1, -1 }, alpha = { -1, -1 };
	for (int k = 0; k < count; k++) {
		int e = map[k];
		u32 c;
		memcpy(&c, palette + k * 4, 4); // (r, g, b, a: a in the top byte)
		u32 changed = c ^ gEntry[e];
		if (!changed)
			continue;
		gEntry[e] = c;
		if (changed & 0x00FFFFFF) {
			gLut[0].data[e] = gColor[c & 0xFF];
			gLut[1].data[e] = gColor[(c >> 8) & 0xFF];
			gLut[2].data[e] = gColor[(c >> 16) & 0xFF];
			runAdd(&rgb, e, 0, 3);
		}
		if (changed & 0xFF000000) {
			gLut[3].data[e] = gAlpha[c >> 24];
			runAdd(&alpha, e, 3, 4);
		}
	}
	runSend(&rgb, 0, 3);
	runSend(&alpha, 3, 4);
	return true;
}

// Before an index sheet draw: the lighting on, palBegin's palette in the LUTs
static void use(void)
{
	enter();
	if (!gWant || (gWant == gPalette && gWantFormat == gFormat))
		return;
	C2D_Flush(); // (the last palette's draws)
	if (upload(gWant, gWantColors, gWantFormat)) {
		gPalette = gWant;
		gFormat = gWantFormat;
	}
}

void palBegin(const uint8_t* palette, int colors, const C3D_Tex* tex)
{
	gArmed = true;
	gWant = palette;
	gWantColors = colors;
	gWantFormat = tex->fmt;
}

void palDone(void) { gArmed = false; }

// ---- The measure ----

#define CAL_W 256
#define CAL_H 8

static C3D_RenderTarget* gCalTarget;
static u32*              gCalRead;
static int               gColumnK[CAL_W]; // (the texel value each column of the band shows)

static int morton(int x, int y)
{
	int m = 0;
	for (int i = 0; i < 3; i++)
		m |= ((x >> i) & 1) << (2 * i) | ((y >> i) & 1) << (2 * i + 1);
	return m;
}

// (a texel's or a target pixel's place in a CAL_W-wide tiled buffer)
static int tiled(int x, int y) { return ((y / 8) * (CAL_W / 8) + x / 8) * 64 + morton(x % 8, y % 8); }

static void calLuts(u32 (*word)(int entry, int lut));

// One band over the whole target, of `tex` (an index sheet through LUTs set by `word` if given), read back into
// gCalRead (RGBA)
static void calDraw(C3D_Tex* tex, u32 (*word)(int entry, int lut))
{
	bool index = word != NULL;
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_Flush();
	C3D_RenderTargetClear(gCalTarget, C3D_CLEAR_COLOR, 0, 0);
	C2D_SceneBegin(gCalTarget);
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO); // (the alpha as drawn)
	Tex3DS_SubTexture sub = { .width = CAL_W, .height = CAL_H, .left = 0, .top = 1, .right = 1, .bottom = 0 };
	C2D_Image img = { tex, &sub };
	if (index) {
		enter();
		calLuts(word);
		gArmed = true;
	}
	C2D_DrawImageAt(img, 0, 0, 0.5f, NULL, 1, 1);
	gArmed = false;
	palEnd();
	C3D_FrameEnd(0);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW); // (waits for that frame)
	C3D_FrameEnd(0);
	C3D_SyncTextureCopy((u32*)gCalTarget->frameBuf.colorBuf, GX_BUFFER_DIM(CAL_W * CAL_H * 4 / 16, 0), gCalRead,
	                    GX_BUFFER_DIM(CAL_W * CAL_H * 4 / 16, 0), CAL_W * CAL_H * 4, 8);
	GSPGPU_InvalidateDataCache(gCalRead, CAL_W * CAL_H * 4);
}

static void calPixel(int x, int* r, int* g, int* b, int* a)
{
	u32 v = gCalRead[tiled(x, CAL_H / 2)];
	*r = v >> 24;
	*g = (v >> 16) & 0xFF;
	*b = (v >> 8) & 0xFF;
	*a = v & 0xFF;
}

// Every LUT entry set straight (words: what each entry gets), for the measure
static void calLuts(u32 (*word)(int entry, int lut))
{
	for (int l = 0; l < 4; l++) {
		for (int e = 0; e < 256; e++)
			gLut[l].data[e] = word(e, l);
		GPUCMD_AddWrite(GPUREG_LIGHTING_LUT_INDEX, GPU_LIGHTLUTIDX(GPU_LUTSELECT_COMMON, kLutId[l], 0));
		GPUCMD_AddWrites(GPUREG_LIGHTING_LUT_DATA0, gLut[l].data, 256);
	}
}

// (after the measure: every entry palette color 0, clear black, as gEntry has it)
static u32 clearWord(int e, int l)
{
	(void)e;
	return l < 3 ? gColor[0] : gAlpha[0];
}

// (the probe: an entry's number in two colors 17 levels apart, whatever the GPU's rounding: a value of 8v + 4 at
// input scale 2x gives v or a little under on every one measured)
static u32 probeWord(int e, int l) { return l == 0 ? (u32)((e & 15) * 17 * 8 + 4) : l == 1 ? (u32)((e >> 4) * 17 * 8 + 4) : 0; }

static int calBand;
static u32 bandWord(int e, int l)
{
	(void)l;
	for (int k = 0; k < 256; k++)
		if (gMap8[k] == e)
			return (u32)(calBand * 256 + k);
	return 0;
}

static u32 checkWord(int e, int l)
{
	int k = 0;
	while (k < 255 && gMap8[k] != e)
		k++;
	return l == 0 ? gColor[k] : l == 1 ? gColor[255 - k] : l == 2 ? gColor[k ^ 0x5A] : gAlpha[(k * 7) & 0xFF];
}

// The LUT entry each value of an index texture reads: false if two read the same one
static bool probe(C3D_Tex* tex, uint8_t* map, int values)
{
	calDraw(tex, probeWord);
	int seen[256] = { 0 };
	for (int k = 0; k < values; k++)
		map[k] = 0;
	for (int x = 0; x < CAL_W; x++) {
		int r, g, b, a;
		calPixel(x, &r, &g, &b, &a);
		int k = values == 16 ? gColumnK[x] >> 4 : gColumnK[x];
		map[k] = (uint8_t)(((r + 8) / 17) | ((g + 8) / 17) << 4);
	}
	int distinct = 0;
	for (int k = 0; k < values; k++)
		distinct += !seen[map[k]]++;
	return distinct == values;
}

// The longest run of values giving `out` (out[v] for v 0..4095): its middle, or -1
static int middleOfRun(const uint8_t* out, int want)
{
	int best = -1, bestLen = 0;
	for (int v = 0; v < 4096;) {
		int e = v;
		while (e < 4096 && out[e] == want)
			e++;
		if (e - v > bestLen) {
			bestLen = e - v;
			best = (v + e - 1) / 2;
		}
		v = e > v ? e : v + 1;
	}
	return best;
}

bool palInit(void)
{
	gShader = DVLB_ParseFile((u32*)pal2d_shbin, pal2d_shbin_size);
	shaderProgramInit(&gProgram);
	shaderProgramSetVsh(&gProgram, &gShader->DVLE[0]);
	C3D_BindProgram(&gProgram); // (in citro2d's place for good: its uniforms are where citro2d's shader has them)
	for (int i = 0; i < 4; i++)
		gStage[i] = C3D_GetTexEnv(i);

	// The lighting: the sheet as the bump map, taken as it is (no renormalizing), an unturned normal and a +z view:
	// N.V is the texel's (2k / 255 - 1), signed, picking a LUT entry; one directional light, its specular 1 color white
	// (the reflection LUTs' colors), everything else off. The LUTs read at twice their values (at 1x the console
	// never reaches 255).
	C3D_LightEnvInit(&gEnv);
	C3D_Material mat = { .ambient = { 0, 0, 0 }, .diffuse = { 0, 0, 0 }, .specular0 = { 0, 0, 0 },
	                     .specular1 = { 1, 1, 1 }, .emission = { 0, 0, 0 } };
	C3D_LightEnvMaterial(&gEnv, &mat);
	C3D_LightEnvAmbient(&gEnv, 0, 0, 0);
	for (int l = 0; l < 4; l++)
		C3D_LightEnvLut(&gEnv, kLutId[l], GPU_LUTINPUT_NV, true, &gLut[l]);
	gEnv.conf.lutInput.scale = 0;
	for (int l = 0; l < 4; l++)
		gEnv.conf.lutInput.scale |= 1u << (kLutId[l] * 4); // (2x)
	C3D_LightEnvFresnel(&gEnv, GPU_SEC_ALPHA_FRESNEL);
	C3D_LightEnvBumpMode(&gEnv, GPU_BUMP_AS_BUMP);
	C3D_LightEnvBumpSel(&gEnv, 0);
	C3D_LightEnvBumpNormalZ(&gEnv, true);
	C3D_LightEnvClampHighlights(&gEnv, false);
	C3D_LightInit(&gLight, &gEnv);
	C3D_LightColor(&gLight, 1, 1, 1);
	C3D_FVec pos = FVec4_New(0, 0, 1, 0);
	C3D_LightPosition(&gLight, &pos);

	// The measure: a reference band (direct color: which texel value each column shows), the entries the L8 and L4
	// values read, then every LUT value through all four LUTs (16 bands of 256)
	gCalTarget = C3D_RenderTargetCreate(CAL_W, CAL_H, GPU_RB_RGBA8, -1);
	gCalRead = linearAlloc(CAL_W * CAL_H * 4);
	C3D_Tex ref, l8, l4;
	bool ok = gCalTarget && gCalRead && C3D_TexInit(&ref, CAL_W, CAL_H, GPU_RGBA8) &&
	          C3D_TexInit(&l8, CAL_W, CAL_H, GPU_L8) && C3D_TexInit(&l4, CAL_W, CAL_H, GPU_L4);
	if (!ok) {
		snprintf(gSummary, sizeof(gSummary), "palette: no memory to measure");
		return false;
	}
	memset(l4.data, 0, CAL_W * CAL_H / 2);
	for (int y = 0; y < CAL_H; y++)
		for (int x = 0; x < CAL_W; x++) {
			int t = tiled(x, y);
			((u32*)ref.data)[t] = (u32)x << 24 | (u32)(255 - x) << 16 | (u32)(x ^ 0x5A) << 8 | 0xFF;
			((uint8_t*)l8.data)[t] = (uint8_t)x;
			((uint8_t*)l4.data)[t / 2] |= (uint8_t)((x >> 4) << ((t & 1) * 4));
		}
	C3D_Tex* texs[3] = { &ref, &l8, &l4 };
	for (int i = 0; i < 3; i++) {
		C3D_TexFlush(texs[i]);
		C3D_TexSetFilter(texs[i], GPU_NEAREST, GPU_NEAREST);
	}
	calDraw(&ref, NULL);
	int refOk = 0;
	for (int x = 0; x < CAL_W; x++) {
		int r, g, b, a;
		calPixel(x, &r, &g, &b, &a);
		gColumnK[x] = (g == 255 - r && b == (r ^ 0x5A)) ? r : x;
		refOk += g == 255 - r && b == (r ^ 0x5A);
	}
	bool map8 = probe(&l8, gMap8, 256), map4 = probe(&l4, gMap4, 16);
	static uint8_t outC[4096], outA[4096];
	int unequal = 0;
	for (calBand = 0; calBand < 16; calBand++) {
		calDraw(&l8, bandWord);
		for (int x = 0; x < CAL_W; x++) {
			int r, g, b, a;
			calPixel(x, &r, &g, &b, &a);
			int v = calBand * 256 + gColumnK[x];
			outC[v] = (uint8_t)r;
			outA[v] = (uint8_t)a;
			unequal += r != g || r != b;
		}
	}
	int colors = 0, alphas = 0;
	for (int o = 0; o < 256; o++) {
		int c = middleOfRun(outC, o), a = middleOfRun(outA, o);
		colors += c >= 0;
		alphas += a >= 0;
		// (none: the value giving the nearest)
		for (int d = 1; c < 0 && d < 256; d++)
			c = o - d >= 0 && middleOfRun(outC, o - d) >= 0 ? middleOfRun(outC, o - d) :
			    o + d < 256 ? middleOfRun(outC, o + d) : -1;
		for (int d = 1; a < 0 && d < 256; d++)
			a = o - d >= 0 && middleOfRun(outA, o - d) >= 0 ? middleOfRun(outA, o - d) :
			    o + d < 256 ? middleOfRun(outA, o + d) : -1;
		gColor[o] = (uint16_t)(c < 0 ? 0 : c);
		gAlpha[o] = (uint16_t)(a < 0 ? 0 : a);
	}
	// (and every color and alpha through what was measured)
	calDraw(&l8, checkWord);
	int wrong = 0;
	for (int x = 0; x < CAL_W; x++) {
		int r, g, b, a, k = gColumnK[x];
		calPixel(x, &r, &g, &b, &a);
		wrong += r != k || g != 255 - k || b != (k ^ 0x5A) || a != ((k * 7) & 0xFF);
	}
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	calLuts(clearWord);
	C3D_FrameEnd(0);
	memset(gEntry, 0, sizeof(gEntry));
	for (int i = 0; i < 3; i++)
		C3D_TexDelete(texs[i]);
	C3D_RenderTargetDelete(gCalTarget);
	linearFree(gCalRead);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL); // (citro2d's)
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
	               GPU_ONE_MINUS_SRC_ALPHA);
	gPalette = NULL;
	snprintf(gSummary, sizeof(gSummary),
	         "palette: reference %d/256, L8 entries %s, L4 %s, colors %d/256, alphas %d/256, channels unequal %d, "
	         "check %d wrong", refOk, map8 ? "ok" : "SHARED", map4 ? "ok" : "SHARED", colors, alphas, unequal, wrong);
	return refOk == 256 && map8 && map4 && colors == 256 && alphas == 256 && !wrong;
}

const char* palSummary(void) { return gSummary; }

// ---- citro2d's draw functions (the Makefile's --wrap): any draw not of an index sheet ends the index sheet draws;
// one of an index sheet has citro2d's stages read the lighting's color (citro2d sets them for its tint mode as the
// draw goes in) ----

bool __real_C2D_DrawImage(C2D_Image img, const C2D_DrawParams* params, const C2D_ImageTint* tint);
bool __real_C2D_DrawTriangle(float x0, float y0, u32 clr0, float x1, float y1, u32 clr1, float x2, float y2, u32 clr2,
                             float depth);
bool __real_C2D_DrawLine(float x0, float y0, u32 clr0, float x1, float y1, u32 clr1, float thickness, float depth);
bool __real_C2D_DrawRectangle(float x, float y, float z, float w, float h, u32 clr0, u32 clr1, u32 clr2, u32 clr3);
bool __real_C2D_DrawEllipse(float x, float y, float z, float w, float h, u32 clr0, u32 clr1, u32 clr2, u32 clr3);
bool __real_C2D_DrawText(const C2D_Text* text, u32 flags, float x, float y, float z, float scaleX, float scaleY, ...);

bool __wrap_C2D_DrawImage(C2D_Image img, const C2D_DrawParams* params, const C2D_ImageTint* tint)
{
	if (gArmed)
		use();
	else
		palEnd();
	bool ok = __real_C2D_DrawImage(img, params, tint);
	if (gArmed)
		swapStageSource(GPU_TEXTURE0, GPU_FRAGMENT_SECONDARY_COLOR);
	return ok;
}

bool __wrap_C2D_DrawTriangle(float x0, float y0, u32 clr0, float x1, float y1, u32 clr1, float x2, float y2, u32 clr2,
                             float depth)
{
	palEnd();
	return __real_C2D_DrawTriangle(x0, y0, clr0, x1, y1, clr1, x2, y2, clr2, depth);
}

bool __wrap_C2D_DrawLine(float x0, float y0, u32 clr0, float x1, float y1, u32 clr1, float thickness, float depth)
{
	palEnd();
	return __real_C2D_DrawLine(x0, y0, clr0, x1, y1, clr1, thickness, depth);
}

bool __wrap_C2D_DrawRectangle(float x, float y, float z, float w, float h, u32 clr0, u32 clr1, u32 clr2, u32 clr3)
{
	palEnd();
	return __real_C2D_DrawRectangle(x, y, z, w, h, clr0, clr1, clr2, clr3);
}

bool __wrap_C2D_DrawEllipse(float x, float y, float z, float w, float h, u32 clr0, u32 clr1, u32 clr2, u32 clr3)
{
	palEnd();
	return __real_C2D_DrawEllipse(x, y, z, w, h, clr0, clr1, clr2, clr3);
}

// (its optional arguments, in the order it reads them: C2D_WithColor's color, C2D_WordWrap's width)
bool __wrap_C2D_DrawText(const C2D_Text* text, u32 flags, float x, float y, float z, float scaleX, float scaleY, ...)
{
	palEnd();
	va_list va;
	va_start(va, scaleY);
	u32 color = flags & C2D_WithColor ? va_arg(va, u32) : 0;
	double width = flags & C2D_WordWrap ? va_arg(va, double) : 0;
	va_end(va);
	if ((flags & C2D_WithColor) && (flags & C2D_WordWrap))
		return __real_C2D_DrawText(text, flags, x, y, z, scaleX, scaleY, color, width);
	if (flags & C2D_WithColor)
		return __real_C2D_DrawText(text, flags, x, y, z, scaleX, scaleY, color);
	if (flags & C2D_WordWrap)
		return __real_C2D_DrawText(text, flags, x, y, z, scaleX, scaleY, width);
	return __real_C2D_DrawText(text, flags, x, y, z, scaleX, scaleY);
}
