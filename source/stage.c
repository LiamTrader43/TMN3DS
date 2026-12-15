#include "stage.h"
#include "snapshot.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data.h"

#define SCREEN_W 400
#define SCREEN_H 240
// Decorative anims don't know their size until their set is loaded; treat anything this close to the
// view as possibly visible (and worth loading).
#define ANIM_MARGIN 320

#define MAX_STAGES 64

static char* stagePaths[MAX_STAGES];
static int stageCount;
static bool stagesScanned;

static int comparePaths(const void* a, const void* b)
{
	return strcmp(*(char* const*)a, *(char* const*)b);
}

// Collects .stg files under TMN_DATA_ROOT/stage (paths relative to the data root).
static void findStages(const char* rel)
{
	char path[256];
	snprintf(path, sizeof(path), TMN_DATA_ROOT "%s", rel);
	DIR* dir = opendir(path);
	if (!dir)
		return;
	struct dirent* e;
	while ((e = readdir(dir)) && stageCount < MAX_STAGES) {
		if (e->d_name[0] == '.')
			continue;
		char child[256];
		int n = snprintf(child, sizeof(child), "%s/%s", rel, e->d_name);
		if (n < 0 || n >= (int)sizeof(child))
			continue;
		size_t len = strlen(e->d_name);
		if (e->d_type == DT_DIR)
			findStages(child);
		else if (len > 4 && !strcmp(e->d_name + len - 4, ".stg"))
			stagePaths[stageCount++] = strdup(child);
	}
	closedir(dir);
}

int stageFindAll(char* const** paths)
{
	if (!stagesScanned) {
		stagesScanned = true;
		findStages("stage");
		qsort(stagePaths, stageCount, sizeof(char*), comparePaths);
	}
	*paths = stagePaths;
	return stageCount;
}

const char* stageString(const Stage* st, uint32_t offset)
{
	return st->strings + offset;
}

static int findPriority(const Stage* st, const char* name);

bool stageLoadData(Stage* st, const char* path)
{
	memset(st, 0, sizeof(*st));
	size_t size;
	uint8_t* p = dataReadFile(path, &size);
	if (!p)
		return false;
	st->blob = p;
	const TstgHeader* h = st->hdr = (const TstgHeader*)p;
	if (size < sizeof(*h) || h->magic != TSTG_MAGIC || h->version != TSTG_VERSION)
		goto fail;

	p += sizeof(*h);
	st->sheetNames = (const uint32_t*)p;
	if (h->paletteGroups) {
		st->palettes = p + h->sheetCount * 4;
		st->sheetGroups = st->palettes + h->paletteGroups * 1024;
	}
	p += tstgSheetTables(h);
	st->priorities = (const TstgPriority*)p;   p += h->priorityCount * sizeof(TstgPriority);
	st->animSetNames = (const uint32_t*)p;     p += h->animSetCount * sizeof(uint32_t);
	st->images = (const TstgImage*)p;          p += h->imageCount * sizeof(TstgImage);
	st->pieces = (const TanmPiece*)p;          p += h->pieceCount * sizeof(TanmPiece);
	st->sprites = (const TstgSprite*)p;        p += h->spriteCount * sizeof(TstgSprite);
	st->anims = (const TstgAnim*)p;            p += h->animCount * sizeof(TstgAnim);
	st->objects = (const TstgObject*)p;        p += h->objectCount * sizeof(TstgObject);
	p = (uint8_t*)physicsReadMap(&st->map, h->hmWidth, h->hmHeight, h->hmTileSize, p);
	st->path = (const float*)p;                p += h->pathCount * 2 * sizeof(float);
	st->strings = (const char*)p;              p += h->stringBytes;
	if ((size_t)(p - (uint8_t*)st->blob) != size)
		goto fail;
	{
		char key[112]; // (the snapshot's: the playfield's map and the camera's path point into it)
		snprintf(key, sizeof(key), "stage %s", path);
		snapAsset(key, st->blob, size);
	}

	st->sheets = calloc(h->sheetCount, sizeof(C3D_Tex));
	st->animSets = calloc(h->animSetCount, sizeof(AnimSet));
	st->animSetTried = calloc(h->animSetCount, sizeof(bool));
	st->animLive = calloc(h->animCount ? h->animCount : 1, sizeof(bool));
	st->animators = calloc(h->animCount, sizeof(Animator));
	st->spriteOff = calloc(h->spriteCount ? h->spriteCount : 1, sizeof(bool));
	st->spriteAlpha = calloc(h->spriteCount ? h->spriteCount : 1, sizeof(*st->spriteAlpha));
	st->animAlpha = calloc(h->animCount ? h->animCount : 1, sizeof(*st->animAlpha));
	if (!st->sheets || !st->animSets || !st->animSetTried || !st->animators || !st->spriteOff || !st->spriteAlpha ||
	    !st->animAlpha)
		goto fail;
	st->dimLayer = findPriority(st, "BackgroundFlash");
	st->foregroundLayer = findPriority(st, "AboveForegroundVFX");
	st->actorLayer = findPriority(st, "Default");
	st->shadowLayer = findPriority(st, "BG/Overlay02");
	st->pitLayer = findPriority(st, "PitObjects");
	return true;

fail:
	stageFree(st);
	return false;
}

bool stageLoadGraphics(Stage* st)
{
	for (int i = 0; i < st->hdr->sheetCount; i++)
		if (!st->sheets[i].data && !dataLoadTexture(stageString(st, st->sheetNames[i]), &st->sheets[i])) {
			stageFreeGraphics(st);
			return false;
		}
	return true;
}

bool stageLoad(Stage* st, const char* path)
{
	if (!stageLoadData(st, path))
		return false;
	if (!stageLoadGraphics(st)) {
		stageFree(st);
		return false;
	}
	return true;
}

void stageFreeGraphics(Stage* st)
{
	if (!st->hdr)
		return;
	if (st->sheets)
		for (int i = 0; i < st->hdr->sheetCount; i++)
			if (st->sheets[i].data) {
				C3D_TexDelete(&st->sheets[i]);
				memset(&st->sheets[i], 0, sizeof(st->sheets[i]));
			}
	if (st->animSets)
		for (int i = 0; i < st->hdr->animSetCount; i++)
			if (st->animSets[i].blob && !st->animSets[i].sharesSheets) // (a borrowed set is its owner's to free)
				animFree(&st->animSets[i]);
	// (its animated pieces start over when it's drawn again)
	if (st->animSets)
		memset(st->animSets, 0, st->hdr->animSetCount * sizeof(AnimSet));
	if (st->animSetTried)
		memset(st->animSetTried, 0, st->hdr->animSetCount * sizeof(bool));
	if (st->animators)
		memset(st->animators, 0, st->hdr->animCount * sizeof(Animator));
}

void stageFree(Stage* st)
{
	snapAssetForget(st->blob);
	stageFreeGraphics(st);
	free(st->sheets);
	free(st->animSets);
	free(st->animSetTried);
	free(st->animLive);
	free(st->animators);
	free(st->spriteOff);
	free(st->spriteAlpha);
	free(st->animAlpha);
	free(st->blob);
	memset(st, 0, sizeof(*st));
}

int stageLoadedAnimSets(const Stage* st)
{
	int n = 0;
	for (int i = 0; i < st->hdr->animSetCount; i++)
		n += st->animSets[i].blob != NULL;
	return n;
}

static bool (*gBorrow)(const char* path, int palette, AnimSet* out);

void stageSetAnimSetLender(bool (*borrow)(const char* path, int palette, AnimSet* out)) { gBorrow = borrow; }

// A set's loading: borrowed if the lender has it (then the sheets of every animation the stage's pieces play from it
// load now, as the stage's own copy loads whole), else the stage's own copy
static void loadAnimSet(Stage* st, int i, int palette)
{
	AnimSet* set = &st->animSets[i];
	if (gBorrow && gBorrow(stageString(st, st->animSetNames[i]), palette, set)) {
		set->sharesSheets = true;
		for (uint32_t k = 0; k < st->hdr->animCount; k++)
			if (st->anims[k].set == i) {
				const char* name = stageString(st, st->anims[k].anim);
				int a = *name ? animFind(set, name) : -1;
				animLoadAnimSheets(set, a >= 0 ? a : 0);
			}
		return;
	}
	animLoad(set, stageString(st, st->animSetNames[i]), palette);
}

// Returns the anim's set, loading it on first use, and starts its animator once loaded.
static AnimSet* animSetFor(Stage* st, int animIndex)
{
	const TstgAnim* a = &st->anims[animIndex];
	AnimSet* set = &st->animSets[a->set];
	if (!set->blob && !st->animSetTried[a->set]) {
		st->animSetTried[a->set] = true;
		loadAnimSet(st, a->set, a->palette);
	}
	if (!set->blob)
		return NULL;
	Animator* an = &st->animators[animIndex];
	if (an->set != set) {
		// As BasicAnimatedGameObject.Reset: set the animation (an unknown name falls back to the first one,
		// like the game's animator), then the starting frame, keeping the first frame's delay.
		animatorInit(an, set);
		const char* name = stageString(st, a->anim);
		if (*name)
			animatorSetAnim(an, animFind(set, name));
		animatorSetFrame(an, a->initialFrame);
		if (a->flags & TSTG_RANDOM_FRAME)
			animatorSetFrame(an, rand() % set->anims[an->anim].frameCount);
	}
	return set;
}

// Loads every drawn animated piece's set up front (otherwise each loads when it first comes into view).
void stageLoadAnimSets(Stage* st)
{
	for (int i = 0; i < st->hdr->animSetCount; i++) {
		if (st->animSets[i].blob || st->animSetTried[i])
			continue;
		// (with the palette of the first piece using it; pieces that start off, the cutscenes' cast, aren't drawn)
		for (uint32_t k = 0; k < st->hdr->animCount; k++)
			if (st->anims[k].set == i && !(st->anims[k].flags & TSTG_START_OFF) && !st->animLive[k]) {
				st->animSetTried[i] = true;
				loadAnimSet(st, i, st->anims[k].palette);
				break;
			}
	}
}

void stageUpdate(Stage* st, float dt)
{
	for (uint32_t i = 0; i < st->hdr->animCount; i++)
		if (st->animators[i].set)
			animatorTick(&st->animators[i], dt);
}

typedef struct {
	double   key; // (sortKey's)
	uint16_t kind; // 0 sprite, 1 anim, 2 actor, 3 its shadow, 4 color overlay, 5 its board, 6 its overlay animator
	uint16_t priority; // (its layer: its depth in 3D)
	uint32_t index;
} DrawItem;

// The items by key, ties in the order they were added (the stage's own order): a stable merge sort, `scratch` as big
// as the items
static void sortDrawItems(DrawItem* items, DrawItem* scratch, uint32_t n)
{
	DrawItem *from = items, *to = scratch;
	for (uint32_t width = 1; width < n; width *= 2) {
		for (uint32_t lo = 0; lo < n; lo += 2 * width) {
			uint32_t mid = lo + width < n ? lo + width : n, hi = lo + 2 * width < n ? lo + 2 * width : n;
			uint32_t a = lo, b = mid, o = lo;
			while (a < mid && b < hi)
				to[o++] = from[b].key < from[a].key ? from[b++] : from[a++];
			while (a < mid)
				to[o++] = from[a++];
			while (b < hi)
				to[o++] = from[b++];
		}
		DrawItem* t = from;
		from = to;
		to = t;
	}
	if (from != items)
		memcpy(items, from, n * sizeof(DrawItem));
}

// Back-to-front order: by priority layer, then (outside background layers) by Y like the game.
static double sortKey(const Stage* st, int priority, float y)
{
	return priority * 100000.0 + (st->priorities[priority].background ? 0.0 : (double)y);
}

// A game object's place (GameObject2d.GetRenderPriority) as the game's depth buffer has it: its layer's value
// (RenderPriorityManager: 1 - index / count) + (0.5 - GetRenderPositionRatio3D(Y) / 2) * PriorityStep (1 / count), the
// ratio Y over the playfield's height clamped to [0, 1], in floats as the game computes it, then on the 24-bit depth
// buffer (LessEqual: on a tie the one drawn later, the list's later object, shows). Given back as the layer's place
// times 100000 plus a Y on that grid (about 0.002 px a step), so objects closer than a step tie, as in the game, and
// farther ones keep their order (a float priority * 100000 + Y lost up to a quarter pixel on the higher layers). A
// negative Y (a shadow's place before the layer's objects) as sortKey has it.
static double objectSortKey(const Stage* st, int priority, float y)
{
	if (st->priorities[priority].background || y < 0)
		return sortKey(st, priority, y);
	int count = st->hdr->priorityCount;
	float step = 1.0f / (float)count;
	float value = 1.0f - (float)priority * step;
	value = value < 0 ? 0 : value > 1 ? 1 : value;
	float h = (float)st->hdr->playfieldH;
	float ratio = y / h;
	ratio = ratio > 1 ? 1 : ratio;
	float pr = value + (0.5f - ratio / 2.0f) * step, p0 = value + 0.5f * step;
	double d = floor((double)pr * 16777215.0 + 0.5), d0 = floor((double)p0 * 16777215.0 + 0.5);
	return priority * 100000.0 + (d0 - d) * (2.0 * (double)h * (double)count / 16777215.0);
}

// A listOrder stage's (Stage.listOrder): by priority layer, then its group (0 the actors before the stage's own, 1 the
// stage's sprites and anims, 2 the other actors), then its place in its group
static float listKey(int priority, int group, uint32_t seq)
{
	return priority * 100000.0f + (float)group * 30000.0f + (float)(seq < 29999 ? seq : 29999);
}

// An image's pieces a sheet at a time (citro2d starts a draw call whenever the texture changes; an image's pieces
// never overlap, so the order doesn't change what's drawn), skipping those off the screen.
// The palette stage sheet `sheet` is drawn through (NULL: a direct color sheet)
static const uint8_t* stageSheetPalette(const Stage* st, int sheet)
{
	if (!st->palettes || st->sheetGroups[sheet] == TANM_DIRECT)
		return NULL;
	return st->palettes + st->sheetGroups[sheet] * 1024;
}

// Renderer.DrawTexture with a color of alpha a below 1 (an object's: a triggered fade's, an AnimColor's): the whole
// color times a, its alpha too (FNA's Color * float, each channel truncated), through premultiplied blending. So the
// image adds its colors times t a (t: a texel's alpha) and leaves what's behind times 1 - t a²: more of it than an
// alpha of a would. Drawn here in one pass: a tint of alpha a (citro2d's stages leave the color c and t a), then
// texture stage 4 (citro2d's spare, a pass-through it sets once) makes that c t a and t a a (the vertex color's alpha,
// the tint's, again), blended ONE, ONE_MINUS_SRC_ALPHA. Faded draws one after another share the stage and blending.
static bool gFading;

// alpha: the color's (a byte over 255). False when it's drawn as it is (opaque); *hidden: not at all (0)
static bool fadeTint(float alpha, C2D_ImageTint* tint, bool* hidden)
{
	int a8 = (int)(alpha * 255.0f + 0.5f);
	*hidden = a8 <= 0;
	if (a8 <= 0 || a8 >= 255)
		return false;
	C2D_PlainImageTint(tint, C2D_Color32(255, 255, 255, (u8)a8), 0);
	return true;
}

static void fadeBegin(void)
{
	if (gFading)
		return;
	C2D_Flush();
	C3D_TexEnv* e = C3D_GetTexEnv(4);
	C3D_TexEnvSrc(e, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS, 0);
	C3D_TexEnvOpRgb(e, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA, 0);
	C3D_TexEnvSrc(e, C3D_Alpha, GPU_PREVIOUS, GPU_PRIMARY_COLOR, 0);
	C3D_TexEnvOpAlpha(e, GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_SRC_ALPHA, 0);
	C3D_TexEnvFunc(e, C3D_Both, GPU_MODULATE);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	gFading = true;
}

// (back to the pass-through and the usual alpha blending)
static void fadeEnd(void)
{
	if (!gFading)
		return;
	C2D_Flush();
	C3D_TexEnvInit(C3D_GetTexEnv(4));
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
	               GPU_ONE_MINUS_SRC_ALPHA);
	gFading = false;
}

// Renderer.Render with a color (c', a) over a sprite, in its shader (the Enforcer's shield's red pass, in its flash;
// the color as Renderer.DrawTexture leaves it, already times its own alpha: game.c):
// the shaded texel times the color's RGB, its alpha times a, through premultiplied blending, so the color's added in
// full where the sprite is and what's behind kept times 1 - t a (the game's textures premultiplied: t c c'). Here
// citro2d's stages give the shaded c and t (its tint the flash's, or none), texture stage 4 makes that c t and t a (a
// from its constant), stage 5 c t c' (c' from its constant), blended ONE, ONE_MINUS_SRC_ALPHA.
static void premulColorBegin(u32 color)
{
	fadeEnd();
	C2D_Flush();
	C3D_TexEnv* e = C3D_GetTexEnv(4);
	C3D_TexEnvSrc(e, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS, 0);
	C3D_TexEnvOpRgb(e, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA, 0);
	C3D_TexEnvSrc(e, C3D_Alpha, GPU_PREVIOUS, GPU_CONSTANT, 0);
	C3D_TexEnvOpAlpha(e, GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_SRC_ALPHA, 0);
	C3D_TexEnvFunc(e, C3D_Both, GPU_MODULATE);
	C3D_TexEnvColor(e, C2D_Color32(255, 255, 255, (u8)(color >> 24)));
	C3D_TexEnv* e5 = C3D_GetTexEnv(5);
	C3D_TexEnvSrc(e5, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
	C3D_TexEnvOpRgb(e5, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, 0);
	C3D_TexEnvFunc(e5, C3D_RGB, GPU_MODULATE);
	C3D_TexEnvSrc(e5, C3D_Alpha, GPU_PREVIOUS, 0, 0);
	C3D_TexEnvOpAlpha(e5, GPU_TEVOP_A_SRC_ALPHA, 0, 0);
	C3D_TexEnvFunc(e5, C3D_Alpha, GPU_REPLACE);
	C3D_TexEnvColor(e5, color | 0xFF000000u);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
}

static void premulColorEnd(void)
{
	C2D_Flush();
	C3D_TexEnvInit(C3D_GetTexEnv(4));
	C3D_TexEnvInit(C3D_GetTexEnv(5));
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
	               GPU_ONE_MINUS_SRC_ALPHA);
}

// The same with an index sheet, exactly: its color, then its flash over that if it has one (the shader's order: the
// texel times the color first), anim.c's palette of them, blended ONE, ONE_MINUS_SRC_ALPHA
static void drawColorFlash(const StageActor* ac, float x, float y)
{
	fadeEnd();
	bool flash = ac->tinted && ac->flashMode;
	uint8_t color[4] = { (uint8_t)ac->multiply, (uint8_t)(ac->multiply >> 8), (uint8_t)(ac->multiply >> 16),
	                     (uint8_t)(ac->multiply >> 24) };
	uint8_t over[4] = { 0, 0, 0, 0 };
	if (flash) {
		over[0] = (uint8_t)ac->tint;
		over[1] = (uint8_t)(ac->tint >> 8);
		over[2] = (uint8_t)(ac->tint >> 16);
		over[3] = (uint8_t)(ac->tintBlend * 255.0f + 0.5f);
		animEndFlash();
	}
	C2D_Flush();
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	animBeginColorFlash(color, over);
	animDrawFrameTinted(ac->set, ac->variant, ac->frame, x, y, 0.5f, ac->flipX, NULL);
	animEndColorFlash();
	C2D_Flush();
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
	               GPU_ONE_MINUS_SRC_ALPHA);
	if (flash)
		animBeginFlash(ac->tint, ac->tintBlend);
}

static void drawImage(const Stage* st, const TstgImage* img, float left, float top, uint8_t flags,
                      const C2D_ImageTint* tint)
{
	const TanmPiece* pieces = &st->pieces[img->pieceFirst];
	bool fh = flags & TSTG_FLIP_H, fv = flags & TSTG_FLIP_V;
	uint16_t sheets[32];
	int sheetCount = 0;
	for (int i = 0; i < img->pieceCount; i++) {
		int k = 0;
		while (k < sheetCount && sheets[k] != pieces[i].sheet)
			k++;
		if (k == sheetCount && sheetCount < 32)
			sheets[sheetCount++] = pieces[i].sheet;
	}
	for (int k = 0; k < sheetCount; k++)
		for (int i = 0; i < img->pieceCount; i++) {
			const TanmPiece* pc = &pieces[i];
			if (pc->sheet != sheets[k])
				continue;
			// Flipping mirrors the whole image, so each piece moves to the mirrored spot within it.
			float x = floorf(fh ? left + img->w - pc->offX - pc->w : left + pc->offX);
			float y = floorf(fv ? top + img->h - pc->offY - pc->h : top + pc->offY);
			if (x >= SCREEN_W || y >= SCREEN_H || x + pc->w <= 0 || y + pc->h <= 0)
				continue;
			animDrawPieceTinted(&st->sheets[pc->sheet], pc, x, y, 0.5f, fh, fv, stageSheetPalette(st, pc->sheet), tint);
		}
}

CollisionMap stageCollisionMap(const Stage* st) { return st->map; }

bool stageCell(const Stage* st, int tx, int ty, int16_t* height, uint16_t* flags)
{
	const TstgHeader* h = st->hdr;
	if (tx < 0 || ty < 0 || tx >= h->hmWidth || ty >= h->hmHeight)
		return false;
	*height = mapHeight(&st->map, ty * h->hmWidth + tx);
	if (flags)
		*flags = mapFlags(&st->map, ty * h->hmWidth + tx);
	return true;
}

const TstgObject* stageFindObject(const Stage* st, const char* type)
{
	for (uint32_t i = 0; i < st->hdr->objectCount; i++)
		if (!strcmp(stageString(st, st->objects[i].type), type))
			return &st->objects[i];
	return NULL;
}

static int findPriority(const Stage* st, const char* name)
{
	for (int i = 0; i < st->hdr->priorityCount; i++)
		if (!strcmp(stageString(st, st->priorities[i].name), name))
			return i;
	return -1;
}

// Characters' shadows (ShadowRenderer, silhouette type): the current frame, black, squashed to a quarter
// of its height (and to three quarters overall in mid-air) on the ground below. The game draws all
// shadows into one layer (GameObjectLayer's shadow render target) that it lays over the stage with
// Color.White.WithAlpha(EngineSettings.ShadowOpacity, 0.75): alpha 191, which Renderer.DrawTexture multiplies by
// 191/255 again (FNA's Color * float, its alpha too, truncated), so 143: the shadows (black, the blob too) leave what's
// behind times 1 - 143/255. Where shadows overlap (a character's and its weapon's, two characters') it's no darker.
// Here each is drawn straight on at that alpha, each pixel darkened once (shadowLayerState).
#define SHADOW_OPACITY (143.0f / 255.0f)
// (the shadows' pass: the first shadow over a pixel lifts its depth to this, its test GREATER, so the others over it
// are cut there; then the same shadows again, depth only, put it back)
#define SHADOW_LAYER_DEPTH 0.6f
static float gShadowDepth = 0.5f;
static bool  gShadowRestore;

// 1: drawing the shadows; 2: putting the depth back where they were drawn; 0: done (citro2d's own state)
static void shadowLayerState(int pass)
{
	C2D_Flush();
	if (pass == 1) {
		C3D_AlphaTest(true, GPU_GREATER, 0);
		C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
	} else if (pass == 2) {
		C3D_AlphaTest(true, GPU_GREATER, 0);
		C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_DEPTH);
	} else {
		C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
		C3D_AlphaTest(false, GPU_ALWAYS, 0);
	}
	gShadowDepth = pass == 1 ? SHADOW_LAYER_DEPTH : 0.5f;
	gShadowRestore = pass == 2;
}
// (ShadowRenderer.Render's silhouette: one source's frame)
static void drawSilhouetteShadow(const AnimSet* set, uint32_t frame, bool flipX, bool flipY, float shadowX, float shadowY,
                                 float air, float viewX, float viewY)
{
	const TanmFrame* f = &set->frames[frame];
	if (f->rectW <= 0)
		return;
	// The frame's offset from its origin, mirrored when flipped (AnimatedObject2dData.GetDrawArguments).
	float offX = (float)-f->rectX, offY = (float)-f->rectY;
	if (flipX)
		offX = (float)f->rectW - offX;
	if (flipY)
		offY = (float)f->rectH - offY;
	float w = (float)f->rectW, h = (float)f->rectH * 0.25f;
	if (air >= 20) {
		w *= 0.75f;
		h *= 0.75f;
	}
	h = fmaxf((float)(int)h, 3);
	offY = offY * 0.25f + (float)(int)(4.0f + air * 0.0f);
	animDrawSilhouette(set, 0, frame, flipX, flipY, shadowX - offX - viewX, shadowY - offY - viewY, w, h, gShadowDepth,
	                   C2D_Color32f(0, 0, 0, SHADOW_OPACITY));
}

static void drawShadow(const StageActor* ac, float viewX, float viewY)
{
	float floorZ = ac->floorHeight, z = ac->hasShadowZ ? ac->shadowZ : ac->z;
	// (a reticle's drawn over a pit too)
	if (((int)z < 0 && !ac->shadowFromPit) || ((int)floorZ < 0 && !(ac->shadowBlobSet && ac->shadowReticle)))
		return;
	if (ac->shadowMask && !gShadowRestore) { // (the Statue's: through its shadow mask; its depth put back unmasked)
		const StageMask* m = ac->shadowMask;
		StageActor plain = *ac;
		plain.shadowMask = NULL;
		stageMaskBegin(m, viewX, viewY);
		shadowLayerState(1); // (the mask in: the shadows' own test again, against it too)
		drawShadow(&plain, viewX, viewY);
		stageMaskEnd(m, viewX, viewY);
		shadowLayerState(1);
		return;
	}
	float air = fmaxf(z - fmaxf(floorZ, 0), 0);
	float shadowX = ac->x + ac->shadowDX, shadowY = ac->y + ac->shadowDY - fmaxf(floorZ, 0);
	if (ac->shadowBlobSet && ac->shadowReticle) // (not in the layer: drawn flat after it, drawReticle)
		return;
	if (ac->shadowBlobSet) { // (its blob animator, at the shadow's place: Blob scaled 0.75 from 20 up)
		C2D_ImageTint t;
		C2D_PlainImageTint(&t, C2D_Color32f(1, 1, 1, SHADOW_OPACITY), 0);
		animDrawFrameScaled(ac->shadowBlobSet, 0, ac->shadowBlobFrame, shadowX - viewX, shadowY - viewY, gShadowDepth,
		                    false, ac->shadowBlobScale > 0 ? ac->shadowBlobScale : 1, &t);
		return;
	}
	drawSilhouetteShadow(ac->set, ac->hasShadowFrame ? ac->shadowFrame : ac->frame, ac->flipX, ac->shadowFlipY, shadowX,
	                     shadowY, air, viewX, viewY);
	// (_shadowEquipment, at the same floor; its object position the Position setter's: the object's own height even when
	// _shadow's is pinned to its floor, so Knucklehead's walker's is three quarters of its size as it drops)
	if (ac->shadowEquipSet && (!ac->hasShadowZ || (int)ac->z >= 0))
		drawSilhouetteShadow(ac->shadowEquipSet, ac->shadowEquipFrame, ac->flipX, false, shadowX, shadowY,
		                     ac->hasShadowZ ? fmaxf(ac->z - fmaxf(floorZ, 0), 0) : air, viewX, viewY);
	if (ac->shadowVehicleSet) // (its board: the shadow's source switched to the vehicle animator)
		drawSilhouetteShadow(ac->shadowVehicleSet, ac->shadowVehicleFrame, ac->shadowVehicleFlipX, false, shadowX, shadowY,
		                     air, viewX, viewY);
}

// A reticle (the hover board stage's shadows: Character.RenderFlat's RenderShadowLayers(reticle: true)): not in the
// shadows' layer but drawn as it is, flat, after it (before its board), over a pit too; its equipment's _shadowEquipment
// (a reticle too, its own animator at the same time) once more at the same place
static void drawReticle(const StageActor* ac, float viewX, float viewY)
{
	if (!ac->shadowBlobSet || !ac->shadowReticle || ((int)ac->z < 0 && !ac->shadowFromPit))
		return;
	float shadowX = ac->x + ac->shadowDX - viewX, shadowY = ac->y + ac->shadowDY - fmaxf(ac->floorHeight, 0) - viewY;
	for (int k = ac->shadowEquipSet ? 2 : 1; k > 0; k--)
		animDrawFrameScaled(ac->shadowBlobSet, 0, ac->shadowBlobFrame, shadowX, shadowY, 0.5f, false, 1, NULL);
}

// Its board (riding: Character.RenderFlat), its back spark before it
static void drawBoard(const StageActor* ac, float viewX, float viewY)
{
	if (ac->boardSparkSet)
		animDrawFrame(ac->boardSparkSet, 0, ac->boardSparkFrame, ac->boardSparkX - viewX, ac->boardSparkY - viewY, 0.5f,
		              false);
	animDrawFrame(ac->boardSet, 0, ac->boardFrame, ac->boardX - viewX, ac->boardY - viewY, 0.5f, ac->boardFlipX);
}

bool stageMaskLoad(StageMask* m, const char* base, float playfieldW)
{
	memset(m, 0, sizeof(*m));
	char path[96];
	snprintf(path, sizeof(path), "%s.txt", base);
	size_t size;
	char* txt = dataReadFile(path, &size);
	if (!txt)
		return false;
	char buf[64];
	snprintf(buf, sizeof(buf), "%.*s", (int)(size < sizeof(buf) - 1 ? size : sizeof(buf) - 1), txt);
	free(txt);
	int fx = 1;
	if (sscanf(buf, "%d %d %d", &m->w, &m->h, &fx) < 2 || m->w <= 0 || m->h <= 0)
		return false;
	snprintf(path, sizeof(path), "%s.t3x", base);
	if (!dataLoadTexture(path, &m->tex))
		return false;
	// (_scale: the playfield's width over the game's map width, both ways; a halved map's pixels twice as wide)
	float scale = playfieldW / (float)(m->w * (fx > 0 ? fx : 1));
	m->sx = scale * (float)(fx > 0 ? fx : 1);
	m->sy = scale;
	m->ok = true;
	return true;
}

void stageMaskFree(StageMask* m)
{
	if (m->ok)
		C3D_TexDelete(&m->tex);
	m->ok = false;
}

// (the map over the playfield, at that depth, alpha tested: only its blocked pixels)
static void maskDraw(const StageMask* m, float viewX, float viewY, float depth)
{
	Tex3DS_SubTexture sub = { .width = (u16)m->w, .height = (u16)m->h, .left = 0, .top = 1,
	                          .right = (float)m->w / m->tex.width, .bottom = 1.0f - (float)m->h / m->tex.height };
	C2D_Image img = { (C3D_Tex*)&m->tex, &sub };
	C2D_DrawImageAt(img, -viewX, -viewY, depth, NULL, m->sx, m->sy);
}

void stageMaskBegin(const StageMask* m, float viewX, float viewY)
{
	if (!m || !m->ok)
		return;
	C2D_Flush();
	C3D_AlphaTest(true, GPU_GREATER, 0);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_DEPTH);
	maskDraw(m, viewX, viewY, 0.9f);
	C2D_Flush();
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
}

void stageMaskEnd(const StageMask* m, float viewX, float viewY)
{
	if (!m || !m->ok)
		return;
	C2D_Flush();
	C3D_AlphaTest(true, GPU_GREATER, 0);
	C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_DEPTH);
	maskDraw(m, viewX, viewY, 0.5f);
	C2D_Flush();
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL); // (citro2d's)
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
}

static void (*gFlatHook)(void* ctx, float viewX, float viewY);
static void* gFlatHookCtx;

void stageSetFlatHook(void (*hook)(void* ctx, float viewX, float viewY), void* ctx)
{
	gFlatHook = hook;
	gFlatHookCtx = ctx;
}

// OutlineShader (Is8Way false): every pixel outside a frame's opaque pixels with one of them left, right, above or below
// it, in one color. Drawn as the frame's silhouette a pixel each way; ringOnly keeps those off the frame's own pixels
// (the outline trail's afterimages, nothing drawn over them): its silhouette first marks the depth buffer (alpha
// tested, nothing drawn), the four copies are depth-tested against it, and the mark is put back to the 2D depth after.
// Without ringOnly the frame itself is drawn over them right after, which comes to the same.
static void drawOutline(const AnimSet* set, uint32_t frame, float x, float y, bool flipX, u32 color, bool ringOnly)
{
	const TanmFrame* f = &set->frames[frame];
	if (f->rectW <= 0 || f->rectH <= 0)
		return;
	float left = flipX ? x - (float)f->rectX - (float)f->rectW : x + (float)f->rectX, top = y + (float)f->rectY;
	float w = (float)f->rectW, h = (float)f->rectH;
	if (ringOnly) {
		C2D_Flush();
		C3D_AlphaTest(true, GPU_GREATER, 0);
		C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_DEPTH);
		animDrawSilhouette(set, 0, frame, flipX, false, left, top, w, h, 0.9f, color);
		C2D_Flush();
		C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
	}
	static const float d[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
	for (int i = 0; i < 4; i++)
		animDrawSilhouette(set, 0, frame, flipX, false, left + d[i][0], top + d[i][1], w, h, 0.5f, color);
	if (ringOnly) {
		C2D_Flush();
		C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_DEPTH);
		animDrawSilhouette(set, 0, frame, flipX, false, left, top, w, h, 0.5f, color);
		C2D_Flush();
		C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL); // (citro2d's)
		C3D_AlphaTest(false, GPU_ALWAYS, 0);
	}
}

// ---- The port's stereoscopic 3D: each layer at a depth (the eyes' views moved apart by it) ----

#define STEREO_FAR_PX  6.0f // (each eye's shift for the furthest background, the slider all the way up)
#define STEREO_NEAR_PX 2.0f // (the foreground's, in front of the screen)
#define MAX_PRIORITIES 64

static float gStereoEye; // the eye's side times the 3D slider: -1 to 1 (0: not in 3D)

void stageSetStereo(float eye) { gStereoEye = eye; }

// Each priority's shift for the eye (added to what's drawn on it): the backgrounds from the furthest (STEREO_FAR_PX)
// to the main ground (none); the ground, the playfield's layers and the actors' at the screen; the foreground just in
// front of it; the HUD's at the screen.
static void stereoShifts(const Stage* st, float* out, int count)
{
	int ground = findPriority(st, "BG/Main Ground");
	for (int p = 0; p < count; p++) {
		float depth = 0;
		const char* name = stageString(st, st->priorities[p].name);
		if (ground > 0 && p < ground)
			depth = (float)(ground - p) / (float)ground;
		else if (!strncmp(name, "Foreground", 10) || !strncmp(name, "AboveForeground", 15))
			depth = -STEREO_NEAR_PX / STEREO_FAR_PX;
		out[p] = gStereoEye * STEREO_FAR_PX * depth;
	}
}

float stageFrameReach(const AnimSet* set, uint32_t frame, bool turned)
{
	const TanmFrame* f = &set->frames[frame];
	float rx = fmaxf(fabsf((float)f->rectX), fabsf((float)(f->rectX + f->rectW)));
	if (!turned)
		return rx;
	float ry = fmaxf(fabsf((float)f->rectY), fabsf((float)(f->rectY + f->rectH)));
	return sqrtf(rx * rx + ry * ry);
}

bool stageReachesScreen(float x, float reach, float viewX)
{
	return x + reach >= viewX - STEREO_FAR_PX - 2 && x - reach <= viewX + SCREEN_W + STEREO_FAR_PX + 2;
}

// A row actor's copy k (StageActor.repeat): where its own actor was placed (game.c sceneActors' copies)
static float rowCopyX(const StageActor* ac, int k)
{
	return k ? ac->repeatX + (float)(k * ac->repeatSpacing) : ac->repeatX;
}

// A row actor's reach (a plain actor's: actorOffScreen's, its frame's alone)
static float rowReach(const StageActor* ac)
{
	float scale = ac->scale > 1 ? ac->scale : 1;
	return stageFrameReach(ac->set, ac->frame, ac->rotation != 0) * scale;
}

// A row actor none of whose copies reaches the screen (each copy's actor would have been left out)
static bool rowOffScreen(const StageActor* ac, float viewX)
{
	float r = rowReach(ac);
	for (int j = 0; j < ac->repeat; j++)
		if (stageReachesScreen(rowCopyX(ac, ac->repeatFrom + j), r, viewX))
			return false;
	return true;
}

// A row actor's copies, as their own (plain) actors' items one after another would draw them: each one's fadeEnd (the
// first's does all there is to do) and its frame, at its place; one its own actor's cull (viewX0) would have left out,
// not drawn
static void drawRow(const StageActor* ac, float viewX0, float viewX, float viewY)
{
	float r = rowReach(ac), xs[32];
	int n = 0;
	fadeEnd();
	for (int j = 0; j < ac->repeat; j++) {
		float x = rowCopyX(ac, ac->repeatFrom + j);
		if (!stageReachesScreen(x, r, viewX0))
			continue;
		xs[n++] = x - viewX;
		if (n == (int)(sizeof xs / sizeof xs[0])) {
			animDrawFrameRowTinted(ac->set, ac->variant, ac->frame, xs, n, ac->y - ac->z - viewY, 0.5f, ac->flipX, NULL);
			n = 0;
		}
	}
	if (n)
		animDrawFrameRowTinted(ac->set, ac->variant, ac->frame, xs, n, ac->y - ac->z - viewY, 0.5f, ac->flipX, NULL);
}

// An actor nothing of which reaches the screen's columns (its frames, the shadow under them, its afterimages and its
// board): left out of the list, which draws the same without it (its sorting, and its pieces' checks one by one,
// spared)
static bool actorOffScreen(const StageActor* ac, float viewX)
{
	float scale = ac->scale > 1 ? ac->scale : 1;
	float r = stageFrameReach(ac->set, ac->frame, ac->rotation != 0) * scale;
	if (ac->overlaySet)
		r = fmaxf(r, stageFrameReach(ac->overlaySet, ac->overlayFrame, false) * scale);
	if (ac->charOverlaySet)
		r = fmaxf(r, stageFrameReach(ac->charOverlaySet, ac->charOverlayFrame, false) * scale);
	if (ac->underlaySet)
		r = fmaxf(r, stageFrameReach(ac->underlaySet, ac->underlayFrame, false));
	if (ac->vfxSet)
		r = fmaxf(r, stageFrameReach(ac->vfxSet, ac->vfxFrame, false));
	if (stageReachesScreen(ac->x, r, viewX))
		return false;
	for (int g = 0; g < ac->ghostCount; g++)
		if (stageReachesScreen(ac->ghosts[g].x, stageFrameReach(ac->set, ac->ghosts[g].frame, false), viewX))
			return false;
	return !ac->boardSet || !stageReachesScreen(ac->boardX, stageFrameReach(ac->boardSet, ac->boardFrame, false), viewX);
}

// An actor's color over its sprite and its overlays: its tinted flash's (faded too for a faded boss), or its opacity;
// false when there's none
static bool actorTint(const StageActor* ac, C2D_ImageTint* tint)
{
	if (ac->tinted) {
		u32 color = ac->tint;
		if (ac->colorFade && ac->alpha > 0 && ac->alpha < 1) // (a faded boss in its hurt or death flash: faded too)
			color = (color & 0x00FFFFFFu) | ((u32)(ac->alpha * 255.0f + 0.5f) << 24);
		C2D_PlainImageTint(tint, color, ac->tintBlend);
	} else if (ac->alpha > 0 && ac->alpha < 1)
		C2D_PlainImageTint(tint, C2D_Color32f(1, 1, 1, ac->alpha), 0);
	return ac->tinted || (ac->alpha > 0 && ac->alpha < 1);
}

void stageDraw(Stage* st, float viewX0, float viewY, float centerX, float centerY, const StageActor* actors,
               int actorCount)
{
	const TstgHeader* h = st->hdr;
	float viewX = viewX0; // (the eye's, per layer, when drawn)
	float shift[MAX_PRIORITIES] = { 0 };
	int shiftCount = h->priorityCount < MAX_PRIORITIES ? h->priorityCount : MAX_PRIORITIES;
	if (gStereoEye != 0)
		stereoShifts(st, shift, shiftCount);
	float cx = centerX, cy = centerY;
	static DrawItem* items; // (and after them, as many again: the sort's scratch)
	static uint32_t capacity;
	uint32_t need = h->spriteCount + h->animCount + actorCount * 4 + 4;
	if (need > capacity) {
		free(items);
		items = malloc(need * 2 * sizeof(DrawItem));
		capacity = items ? need : 0;
		if (!items)
			return;
	}

	uint32_t n = 0;
	for (uint32_t i = 0; i < h->spriteCount; i++) {
		const TstgSprite* s = &st->sprites[i];
		if ((s->flags & TSTG_START_OFF) || st->spriteOff[i])
			continue;
		const TstgImage* img = &st->images[s->image];
		float left = s->x - s->originX + (s->x + s->originX - cx) * s->parallaxX;
		float top = s->y - s->originY + (s->y + s->originY - cy) * s->parallaxY;
		if (left > viewX + SCREEN_W || top > viewY + SCREEN_H || left + img->w < viewX || top + img->h < viewY)
			continue;
		items[n++] = (DrawItem){ st->listOrder ? listKey(s->priority, 1, i) : sortKey(st, s->priority, s->y), 0, s->priority,
		                         i };
	}
	for (uint32_t i = 0; i < h->animCount; i++) {
		const TstgAnim* a = &st->anims[i];
		if ((a->flags & TSTG_START_OFF) || st->animLive[i])
			continue;
		float x = a->x + (a->x - cx) * a->parallaxX, y = a->y + (a->y - cy) * a->parallaxY;
		// Its frame's rectangle once its set is loaded (Stage 5's train behind the platform reaches a screen and more
		// from its origin), until then anything near the view
		const Animator* an = &st->animators[i];
		if (!an->set && st->animSets[a->set].blob) // (its set in already, for another piece: its frame known)
			animSetFor(st, i);
		const TanmFrame* fr = an->set ? &an->set->frames[animatorFrame(an)] : NULL;
		if (fr && fr->rectW > 0 && fr->rectH > 0) {
			float left = (a->flags & TSTG_FLIP_H) ? x - fr->rectX - fr->rectW : x + fr->rectX, top = y + fr->rectY;
			if (left > viewX + SCREEN_W || left + fr->rectW < viewX || top > viewY + SCREEN_H || top + fr->rectH < viewY)
				continue;
		} else if (x < viewX - ANIM_MARGIN || x > viewX + SCREEN_W + ANIM_MARGIN ||
		           y < viewY - ANIM_MARGIN || y > viewY + SCREEN_H + ANIM_MARGIN) {
			continue;
		}
		if (!animSetFor(st, i))
			continue;
		items[n++] = (DrawItem){ st->listOrder ? listKey(a->priority, 1, h->spriteCount + i) : sortKey(st, a->priority, a->y),
		                         1, a->priority, i };
	}
	// The color overlays (ColorOverlayGameObject.Render): the background's over everything behind its layer, the
	// foreground's over everything up to its own.
	int dimPriority = st->dimLayer;
	if (st->backgroundColor[3] > 0 && dimPriority >= 0 && n < capacity)
		items[n++] = (DrawItem){ dimPriority * 100000.0f + 99999.0f, 4, (uint16_t)dimPriority, 0 };
	int fgPriority = st->foregroundLayer;
	if (fgPriority < 0)
		fgPriority = st->hdr->priorityCount - 1;
	if (st->foregroundColor[3] > 0 && n < capacity)
		items[n++] = (DrawItem){ fgPriority * 100000.0f + 99999.0f, 4, (uint16_t)fgPriority, 1 };
	int actorPriority = st->actorLayer;
	if (actorPriority < 0)
		actorPriority = 0;
	// Shadows go on the game's shadow layer, over everything else on it.
	int shadowPriority = st->shadowLayer;
	int pitPriority = st->pitLayer;
	// (the actors' named layers, each name found once a frame: actors of a kind share theirs)
	const char* layerNames[16];
	int layerPriorities[16], layerCount = 0;
	// A character's overlay animator is drawn at its render priority - 1e-5 (Character.Render). Within a layer the
	// game's priority is its value + (0.5 - Y / PlayfieldSize.Y / 2) * PriorityStep (GameObject2d.GetRenderPriority,
	// PriorityStep = 1 / the layer count): 1e-5 is a Y this much further down (in front), enough for the grab's arms
	// to be over the victim held 0.1 in front of the grabber.
	float overlayDY = 1e-5f * 2.0f * (float)h->playfieldH * (float)h->priorityCount;
	for (int i = 0; i < actorCount; i++) {
		if (!actors[i].set ||
		    (actors[i].repeat > 1 ? rowOffScreen(&actors[i], viewX0) : actorOffScreen(&actors[i], viewX0)))
			continue;
		int priority = actorPriority;
		bool top = false; // (priority 0, an animator's Render(): in front of every layer)
		if (actors[i].layer && actors[i].layer[0]) {
			// A named layer (one the stage lacks, such as HUD, goes over everything).
			int found = 0;
			while (found < layerCount && layerNames[found] != actors[i].layer)
				found++;
			if (found < layerCount)
				priority = layerPriorities[found];
			else {
				priority = findPriority(st, actors[i].layer);
				if (layerCount < 16) {
					layerNames[layerCount] = actors[i].layer;
					layerPriorities[layerCount++] = priority;
				}
			}
			if (priority < 0) {
				priority = st->hdr->priorityCount - 1;
				top = true;
			}
		}
		// Inside a pit: behind the ground over it (its PitObjects layer), from a layer in front of that
		if (actors[i].inPit && pitPriority >= 0 && pitPriority < priority && !st->priorities[priority].background)
			priority = pitPriority;
		double key = st->listOrder ? listKey(priority, actors[i].beforeStageAnims ? 0 : 2, (uint32_t)i)
		          : top           ? (double)h->priorityCount * 100000.0 + actors[i].y // (after the last layer, its overlay too)
		                          : objectSortKey(st, priority, actors[i].y);
		items[n++] = (DrawItem){ key, 2, (uint16_t)priority, i };
		if (actors[i].charOverlaySet)
			items[n++] = (DrawItem){ st->listOrder ? key + 0.5f : objectSortKey(st, priority, actors[i].y + overlayDY), 6,
			                         (uint16_t)priority, i };
		double flatKey = shadowPriority >= 0 ? shadowPriority * 100000.0f + 99999.0f : sortKey(st, actorPriority, -1);
		uint16_t flatPriority = (uint16_t)(shadowPriority >= 0 ? shadowPriority : actorPriority);
		if (actors[i].shadow)
			items[n++] = (DrawItem){ flatKey, 3, flatPriority, i };
		// (Its board: drawn flat right after its shadow.)
		if (actors[i].boardSet)
			items[n++] = (DrawItem){ flatKey, 5, flatPriority, i };
	}
	// (the flat pass's hook, just under the shadows: the puddles' ripples)
	if (gFlatHook && n < capacity) {
		double hookKey = shadowPriority >= 0 ? shadowPriority * 100000.0f + 99998.0f : sortKey(st, actorPriority, -2);
		items[n++] = (DrawItem){ hookKey, 7, (uint16_t)(shadowPriority >= 0 ? shadowPriority : actorPriority), 0 };
	}
	sortDrawItems(items, items + capacity, n);

	for (uint32_t k = 0; k < n; k++) {
		viewX = viewX0 - (items[k].priority < shiftCount ? shift[items[k].priority] : 0);
		if (items[k].kind == 0) {
			const TstgSprite* s = &st->sprites[items[k].index];
			float left = s->x - s->originX + (s->x + s->originX - cx) * s->parallaxX;
			float top = s->y - s->originY + (s->y + s->originY - cy) * s->parallaxY;
			// (its object's color: a triggered fade's alpha, as Renderer.DrawTexture has it)
			const float* alpha = st->spriteAlpha[items[k].index];
			C2D_ImageTint fade;
			bool hidden = false;
			bool faded = alpha && fadeTint(*alpha, &fade, &hidden);
			if (hidden)
				continue;
			if (faded)
				fadeBegin();
			else
				fadeEnd();
			drawImage(st, &st->images[s->image], left - viewX, top - viewY, s->flags, faded ? &fade : NULL);
		} else if (items[k].kind == 1) {
			const TstgAnim* a = &st->anims[items[k].index];
			const Animator* an = &st->animators[items[k].index];
			float x = a->x + (a->x - cx) * a->parallaxX, y = a->y + (a->y - cy) * a->parallaxY;
			const float* alpha = st->animAlpha[items[k].index];
			C2D_ImageTint fade;
			bool hidden = false;
			bool faded = alpha && fadeTint(*alpha, &fade, &hidden);
			if (hidden)
				continue;
			if (faded)
				fadeBegin();
			else
				fadeEnd();
			animDrawFrameTinted(an->set, a->variant, animatorFrame(an), x - viewX, y - viewY, 0.5f, a->flags & TSTG_FLIP_H,
			                    faded ? &fade : NULL);
		} else if (items[k].kind == 2 && actors[items[k].index].repeat > 1) {
			drawRow(&actors[items[k].index], viewX0, viewX, viewY); // (an ExpandableHazard's row: StageActor.repeat)
		} else if (items[k].kind == 2) {
			const StageActor* ac = &actors[items[k].index];
			// (a BasicAnim's faded color: its frame as Renderer.DrawTexture draws it; its other parts as usual)
			C2D_ImageTint fade;
			bool fadeHidden = false;
			bool faded = ac->colorFade && !ac->tinted && ac->alpha > 0 && ac->alpha < 1 &&
			             fadeTint(ac->alpha, &fade, &fadeHidden);
			if (!faded || ac->hidden || ac->clipped || ac->ghostCount || ac->underlaySet || ac->overlaySet ||
			    (ac->vfxSet && ac->vfxBehind) || ac->outline || ac->outlineGhostCount)
				fadeEnd();
			// (a mutation's outline trail: outlines only, under everything of it)
			for (int g = 0; g < ac->outlineGhostCount; g++)
				drawOutline(ac->set, ac->outlineGhosts[g].frame, ac->outlineGhosts[g].x - viewX,
				            ac->outlineGhosts[g].y - viewY, ac->outlineGhosts[g].flipX, ac->outlineGhosts[g].color, true);
			// (its outline, before any flash's drawing mode: under it, which covers their part on its own pixels)
			if (ac->outline && !ac->hidden && !ac->clipped)
				drawOutline(ac->set, ac->frame, ac->x - viewX, ac->y - ac->z - viewY, ac->flipX, ac->outlineColor, false);
			// Trail.Render: the afterimages, before (under) the character. MotionTrail draws each at the sprite's own
			// alpha (its filter's GetColor: white) through the TintedFlash shader in Trail mode with its color (the
			// motion trail filters, indexed or not): anim.c animBeginTrail, its color's alpha dimming it.
			for (int g = 0; g < ac->ghostCount; g++) {
				u32 gc = ac->ghosts[g].color;
				const uint8_t col[4] = { (uint8_t)gc, (uint8_t)(gc >> 8), (uint8_t)(gc >> 16), (uint8_t)(gc >> 24) };
				animBeginTrail(col);
				animDrawFrameTinted(ac->set, 0, ac->ghosts[g].frame, ac->ghosts[g].x - viewX, ac->ghosts[g].y - viewY, 0.5f,
				                    ac->ghosts[g].flipX, NULL);
				animEndTrail();
			}
			if (ac->underlaySet && !ac->underlayOver)
				animDrawFrame(ac->underlaySet, 0, ac->underlayFrame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f,
				              ac->flipX);
			// (a burnt player's flames: the player's priority + 0.0001 as the underlay's, drawn after it, so over it at
			// the same depth; beneath him)
			if (ac->vfxSet && ac->vfxBehind)
				animDrawFrame(ac->vfxSet, 0, ac->vfxFrame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f, ac->flipX);
			C2D_ImageTint tint;
			bool useTint = actorTint(ac, &tint);
			float scale = ac->scale > 0 ? ac->scale : 1;
			if (ac->tinted && ac->flashMode)
				animBeginFlash(ac->tint, ac->tintBlend);
			if (ac->trailMode)
				animBeginTrail(ac->trailColor);
			if (ac->overlaySet && ac->overlayBehind) {
				if (faded) // (a faded boss's weapon: the same color as the boss)
					fadeBegin();
				animDrawFrameScaled(ac->overlaySet, 0, ac->overlayFrame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f,
				                    ac->flipX, scale, faded ? &fade : ac->tinted ? &tint : NULL);
			}
			if (ac->clipped) // (a part of the frame: the Laser's beam over a character)
				animDrawFrameRect(ac->set, ac->frame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f, ac->clipL - viewX,
				                  ac->clipT - viewY, ac->clipR - viewX, ac->clipB - viewY);
			else if (!ac->hidden) {
				const C2D_ImageTint* t = faded ? &fade : useTint ? &tint : NULL;
				if (faded)
					fadeBegin();
				if (ac->multiply && animFrameIndexed(ac->set, ac->variant, ac->frame)) {
					drawColorFlash(ac, ac->x - viewX, ac->y - ac->z - viewY);
				} else if (ac->multiply) { // (a direct color sheet: in its flash, if it has one, its tint, the color after)
					premulColorBegin(ac->multiply);
					animDrawFrameTinted(ac->set, ac->variant, ac->frame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f, ac->flipX,
					                    t);
					premulColorEnd();
				} else if (scale != 1)
					animDrawFrameScaled(ac->set, ac->variant, ac->frame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f,
					                    ac->flipX, scale, t);
				else if (ac->flipY || ac->rotation != 0)
					animDrawFrameEx(ac->set, ac->frame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f, ac->flipX,
					                ac->flipY, ac->rotation, t);
				else
					animDrawFrameTinted(ac->set, ac->variant, ac->frame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f, ac->flipX,
					                    t);
				if (ac->rankSet) // (Enemy.RenderCustomOverlay: its armor, its priority, after it and its flash)
					animDrawFrameScaled(ac->rankSet, 0, ac->rankFrame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f, ac->flipX,
					                    scale, t);
				if (ac->vfxSet || ac->underlaySet || (ac->overlaySet && !faded))
					fadeEnd();
			}
			if (ac->overlaySet && !ac->overlayBehind) {
				if (faded)
					fadeBegin();
				animDrawFrameScaled(ac->overlaySet, 0, ac->overlayFrame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f,
				                    ac->flipX, scale, faded ? &fade : ac->tinted ? &tint : NULL);
				if (faded)
					fadeEnd();
			}
			if (ac->tinted && ac->flashMode)
				animEndFlash();
			if (ac->trailMode)
				animEndTrail();
			if (ac->vfxSet && !ac->vfxBehind && ac->vfxTinted) { // (TintedFlashEffect.Render(_vfxLayerAnimator))
				if (ac->tinted && ac->flashMode)
					animBeginFlash(ac->tint, ac->tintBlend);
				if (ac->trailMode)
					animBeginTrail(ac->trailColor);
				animDrawFrameTinted(ac->vfxSet, 0, ac->vfxFrame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f, ac->flipX,
				                    useTint ? &tint : NULL);
				if (ac->tinted && ac->flashMode)
					animEndFlash();
				if (ac->trailMode)
					animEndTrail();
			} else if (ac->vfxSet && !ac->vfxBehind) {
				animDrawFrame(ac->vfxSet, 0, ac->vfxFrame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f, ac->flipX);
			}
			if (ac->underlaySet && ac->underlayOver) // (its priority just before the actor's: over its VFX layer too)
				animDrawFrame(ac->underlaySet, 0, ac->underlayFrame, ac->x - viewX, ac->y - ac->z - viewY, 0.5f,
				              ac->flipX);
		} else if (items[k].kind == 4) {
			fadeEnd();
			const uint8_t* c = items[k].index ? st->foregroundColor : st->backgroundColor;
			C2D_DrawRectSolid(0, 0, 0.5f, SCREEN_W, SCREEN_H, C2D_Color32(c[0], c[1], c[2], c[3]));
		} else if (items[k].kind == 5) {
			fadeEnd();
			drawBoard(&actors[items[k].index], viewX, viewY);
		} else if (items[k].kind == 7) {
			fadeEnd();
			gFlatHook(gFlatHookCtx, viewX, viewY);
		} else if (items[k].kind == 6) {
			// Character._overlayAnimator (drawn when the character's animator is: its tinted flash too), at its offset
			fadeEnd();
			const StageActor* ac = &actors[items[k].index];
			if (ac->hidden || ac->clipped)
				continue;
			C2D_ImageTint tint;
			bool useTint = actorTint(ac, &tint);
			if (ac->tinted && ac->flashMode)
				animBeginFlash(ac->tint, ac->tintBlend);
			if (ac->trailMode)
				animBeginTrail(ac->trailColor);
			animDrawFrameScaled(ac->charOverlaySet, 0, ac->charOverlayFrame, ac->x + ac->charOverlayDX - viewX,
			                    ac->y - ac->z + ac->charOverlayDY - viewY, 0.5f, ac->flipX, ac->scale > 0 ? ac->scale : 1,
			                    useTint ? &tint : NULL);
			if (ac->tinted && ac->flashMode)
				animEndFlash();
			if (ac->trailMode)
				animEndTrail();
		} else {
			// The shadows' layer (GameObjectLayer.Render: every shadow into its render target, laid over at the shadow
			// priority, then each object's RenderFlat): the run of shadows at this place, each pixel darkened once,
			// then the boards drawn flat with them
			fadeEnd();
			uint32_t end = k;
			while (end < n && (items[end].kind == 3 || items[end].kind == 5) && items[end].key == items[k].key)
				end++;
			for (int pass = 1; pass <= 2; pass++) {
				shadowLayerState(pass);
				for (uint32_t j = k; j < end; j++)
					if (items[j].kind == 3)
						drawShadow(&actors[items[j].index], viewX0 - (items[j].priority < shiftCount ? shift[items[j].priority] : 0),
						           viewY);
			}
			shadowLayerState(0);
			for (uint32_t j = k; j < end; j++) {
				float vx = viewX0 - (items[j].priority < shiftCount ? shift[items[j].priority] : 0);
				if (items[j].kind == 3)
					drawReticle(&actors[items[j].index], vx, viewY);
				else if (items[j].kind == 5)
					drawBoard(&actors[items[j].index], vx, viewY);
			}
			k = end - 1;
		}
	}
	fadeEnd();
}
