// The SURVIVAL_TEST build's scripted input and survival bot (testinput.h)
#ifdef SURVIVAL_TEST
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <3ds.h>

#include "character.h"
#include "data.h"
#include "player.h"
#include "scene.h"
#include "survival.h"

struct Scene;
struct Player;
void testScreen(const char* name);
u32  testKeysDown(void);
u32  testKeysHeld(void);
void testBotInput(const struct Scene* s, const struct Player* p, u32* held, u32* down, float* sx, float* sy);

// Each screen's presses: on `screen`, `frame` frames after it started, `keys` pressed
typedef struct {
	const char* screen;
	int         frame;
	u32         keys;
} Step;

static const Step kScript[] = {
	{ "title", 120, KEY_A },
	// the main menu: Survival, its list; the crystal collection, a few heroes down and back; then Start Game
	{ "mainmenu", 90, KEY_DOWN }, { "mainmenu", 105, KEY_DOWN }, { "mainmenu", 120, KEY_A },
	{ "mainmenu", 140, KEY_A }, // (its tutorial popup, the first time this session: accepted)
	{ "mainmenu", 160, KEY_DOWN }, { "mainmenu", 175, KEY_A },
	{ "mainmenu", 360, KEY_DOWN }, { "mainmenu", 450, KEY_DOWN }, { "mainmenu", 540, KEY_UP },
	{ "mainmenu", 660, KEY_B },
	{ "mainmenu", 720, KEY_A },
	// the character select: the first hero, its palette, ready, go (presses past the panel's intro)
	{ "charselect", 150, KEY_A }, { "charselect", 210, KEY_A }, { "charselect", 270, KEY_A }, { "charselect", 330, KEY_A },
	{ "charselect", 390, KEY_A },
	// the dimension skip (once the hero has the crystals): one level up, start
	{ "dimskip", 150, KEY_UP }, { "dimskip", 240, KEY_A },
	// the results: Try Again, after the count's done
	{ "results", 1200, KEY_A },
};

// The crystal collection's test (testCrystals): to it as above; on Leo (given crystals) through his palettes, then
// through all the heroes (a second each, back to Leo), up twice, closed
static const Step kCrystalScript[] = {
	{ "title", 120, KEY_A },
	{ "mainmenu", 90, KEY_DOWN }, { "mainmenu", 105, KEY_DOWN }, { "mainmenu", 120, KEY_A },
	{ "mainmenu", 140, KEY_A },
	{ "mainmenu", 160, KEY_DOWN }, { "mainmenu", 175, KEY_A },
	{ "mainmenu", 1300, KEY_DOWN }, { "mainmenu", 1360, KEY_DOWN }, { "mainmenu", 1420, KEY_DOWN },
	{ "mainmenu", 1480, KEY_DOWN }, { "mainmenu", 1540, KEY_DOWN }, { "mainmenu", 1600, KEY_DOWN },
	{ "mainmenu", 1660, KEY_DOWN }, { "mainmenu", 1720, KEY_DOWN }, { "mainmenu", 1780, KEY_DOWN },
	{ "mainmenu", 1840, KEY_DOWN }, { "mainmenu", 1900, KEY_DOWN },
	{ "mainmenu", 2000, KEY_UP }, { "mainmenu", 2060, KEY_UP },
	{ "mainmenu", 2200, KEY_B },
};

bool testCrystals(void)
{
	static int known = -1;
	if (known < 0) {
		FILE* f = fopen("sdmc:/3ds/TMN3DS/test_crystals", "rb");
		known = f != NULL;
		if (f)
			fclose(f);
	}
	return known != 0;
}

static const char* gScreen = "";
static int         gFrame;
static int         gShots;

// The top screen as it was last shown, into sdmc:/3ds/TMN3DS/shots/NNN_<screen>_<frame>.bmp (the framebuffer: 240-pixel
// columns from the screen's left, each from its bottom; 3 bytes a pixel, B G R as a BMP has them)
static void testShot(void)
{
	u16 w, h;
	u8* fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
	if (!fb || gShots >= 1200 || gfxGetScreenFormat(GFX_TOP) != GSP_BGR8_OES)
		return;
	GSPGPU_InvalidateDataCache(fb, (u32)w * h * 3);
	mkdir("sdmc:/3ds/TMN3DS/shots", 0777);
	char path[96];
	snprintf(path, sizeof(path), "sdmc:/3ds/TMN3DS/shots/%03d_%s_%d.bmp", gShots++, gScreen, gFrame);
	FILE* f = fopen(path, "wb");
	if (!f)
		return;
	const int W = h, H = w, row = W * 3; // (400 x 240; rows a multiple of 4 bytes already)
	uint8_t head[54] = { 'B', 'M' };
	uint32_t size = 54 + (uint32_t)(row * H);
	memcpy(head + 2, &size, 4);
	head[10] = 54;
	head[14] = 40;
	memcpy(head + 18, &W, 4);
	memcpy(head + 22, &H, 4);
	head[26] = 1;
	head[28] = 24;
	fwrite(head, 1, 54, f);
	static uint8_t line[400 * 3];
	for (int y = 0; y < H; y++) { // (BMP rows bottom up: screen row H-1-y; its pixel x at column x, w-1-row in it)
		int sy = H - 1 - y;
		for (int x = 0; x < W; x++)
			memcpy(&line[x * 3], &fb[(x * w + (w - 1 - sy)) * 3], 3);
		fwrite(line, 1, (size_t)row, f);
	}
	fclose(f);
}

void testScreen(const char* name)
{
	if (strcmp(name, gScreen)) {
		gScreen = name;
		gFrame = 0;
	} else {
		gFrame++;
	}
	// (captures: each screen a second and five in, then every 10 s; a survival run every 30 s; the main menu also just
	// before its first press)
	bool run = !strcmp(gScreen, "survival");
	if (testCrystals()) { // (the crystal collection's test: on Leo every 90 frames, each hero after a move)
		if (!strcmp(gScreen, "mainmenu") && gFrame > 175 && gFrame <= 2260 &&
		    ((gFrame < 1300 && (gFrame - 175) % 90 == 5) || (gFrame >= 1300 && gFrame % 60 == 50)))
			testShot();
		return;
	}
	if (gFrame == 60 || gFrame == 300 || (gFrame > 0 && gFrame % (run ? 1800 : 600) == 0) ||
	    ((gFrame == 89 || gFrame == 135 || gFrame == 170) && !strcmp(gScreen, "mainmenu")) || // (135: the survival
	                                                                                             // tutorial; 170:
	                                                                                             // survival's list)
	    (gFrame == 30 && !strcmp(gScreen, "titlecard")) || // (a dimension's title card: in, as it loads)
	    (gFrame % 10 == 0 && !strcmp(gScreen, "collapse"))) // (the game over's collapse and fade: every 10 frames)
		testShot();
}

#undef hidKeysDown
#undef hidKeysHeld

u32 testKeysDown(void)
{
	u32 k = hidKeysDown();
	const Step* script = testCrystals() ? kCrystalScript : kScript;
	unsigned n = testCrystals() ? sizeof(kCrystalScript) / sizeof(kCrystalScript[0]) : sizeof(kScript) / sizeof(kScript[0]);
	for (unsigned i = 0; i < n; i++)
		if (script[i].frame == gFrame && !strcmp(script[i].screen, gScreen))
			k |= script[i].keys;
	return k;
}

u32 testKeysHeld(void) { return hidKeysHeld() | testKeysDown(); }

// A simple player: the nearest enemy on screen (lined up on its row, then attacked when close), else the nearest open
// portal (walked into), else the camera frame's middle; a jump now and then (stuck on scenery)
void testBotInput(const struct Scene* s, const struct Player* p, u32* held, u32* down, float* sx, float* sy)
{
	static int frame;
	frame++;
	*held = *down = 0;
	*sx = *sy = 0;
	if (!s || !p)
		return;
	Vec3 me = p->c.obj.pos;
	float best = 1e9f, tx = 0, ty = 0;
	bool have = false, enemy = false;
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		if (!o->active || o->kind != OBJ_ENEMY || !o->visibleOnScreen || ((const Character*)o)->hp <= 0)
			continue;
		float dx = o->pos.x - me.x, dy = o->pos.y - me.y, d = dx * dx + dy * dy * 4;
		if (d < best) {
			best = d;
			tx = o->pos.x;
			ty = o->pos.y;
			have = enemy = true;
		}
	}
	// (the dimension control panel's two: Travel Deeper until the final boss is beaten; then Return Home on a New 3DS
	// (the story ending), Travel Deeper on an Old 3DS (on to a game over: its ending); the other one if it's alone)
	bool final = gSurvival && gSurvival->info && gSurvival->info->hasDefeatedFinalBoss;
	int avoid = final && dataIsNew3DS() ? PORTAL_TRAVEL_DEEPER : PORTAL_RETURN_HOME;
	for (int pass = 0; pass < 2 && !have; pass++)
	for (int i = 0; !have && i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		if (!o->active || o->kind != OBJ_SURVIVAL_PORTAL)
			continue;
		const SurvivalPortal* sp = (const SurvivalPortal*)o;
		if (!sp->visible || !sp->iconVisible || (pass == 0 && sp->portalType == avoid))
			continue;
		float dx = o->pos.x - me.x, dy = o->pos.y - me.y, d = dx * dx + dy * dy;
		if (d < best) {
			best = d;
			tx = o->pos.x;
			ty = o->pos.y;
			have = true;
		}
	}
	if (!have && s->camera) {
		tx = s->camera->x + 240;
		ty = s->camera->y + 200;
		have = true;
	}
	float dx = tx - me.x, dy = ty - me.y;
	u32 keys = 0;
	if (enemy) {
		if (fabsf(dy) > 6)
			keys |= dy > 0 ? KEY_DDOWN : KEY_DUP;
		if (fabsf(dx) > 40)
			keys |= dx > 0 ? KEY_DRIGHT : KEY_DLEFT;
		else if (fabsf(dx) < 14)
			keys |= dx > 0 ? KEY_DLEFT : KEY_DRIGHT; // (room to swing)
		else if ((dx > 0) == p->c.obj.flipped)
			keys |= dx > 0 ? KEY_DRIGHT : KEY_DLEFT; // (face it)
		if (fabsf(dx) < 48 && fabsf(dy) < 10 && frame % 7 == 0)
			*down |= KEY_Y;
		if (frame % 600 == 300)
			*down |= KEY_X; // (a special now and then)
	} else {
		if (fabsf(dx) > 3)
			keys |= dx > 0 ? KEY_DRIGHT : KEY_DLEFT;
		if (fabsf(dy) > 3)
			keys |= dy > 0 ? KEY_DDOWN : KEY_DUP;
	}
	if (frame % 300 == 0)
		*down |= KEY_B;
	*held = keys | *down; // (directions held, not tapped: no sprint)
}
#endif
