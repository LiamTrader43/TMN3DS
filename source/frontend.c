#include "frontend.h"
#include "testinput.h"
#include "save.h"

#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <sys/stat.h>
#ifdef SURVIVAL_TEST
#include <malloc.h>
#endif

#include "achievements.h"
#include "anim.h"
#include "audio.h"
#include "challenge.h"
#include "data.h"
#include "dialog.h"
#include "font.h"
#include "howtoplay.h"
#include "level_format.h"
#include "logos.h"
#include "lz11.h"
#include "menu.h"
#include "netlink.h"
#include "party.h"
#include "playlog.h"
#include "saveicon.h"
#include "scene.h" // (gContextFade: the contexts' fade)
#include "settings.h"
#include "titlecard.h"
#include "video.h"

// The options' gameplay settings (SettingsSaveGame's statics), kept by the game's code (player.c, hud.c)
extern bool gGrabEscapeMash, gAutoBackAttack, gForceClassicPalette;
extern int  gSprintOnAnalogFlickOverride;

#define FRAME_TIME (1.0f / 60.0f)
#define HUD_W      480
#define HUD_H      270
#define BOTTOM_W   320 // (the bottom screen's)
#define BOTTOM_H   240
#define SCREEN_W   400
#define SCREEN_H   240
#define DEPTH      0.9f // (everything here at one depth: drawn in order, as the menus are)
#define MAX_SETS   256 // (preloaded: the menus' sets, each character's portrait in each palette row, the crystal
                       // collection's faces, palette squares and hero sprites)
#define MAX_FONTS  10
#define MAX_CHARS  16
#define MAX_STRINGS 512 // (the menus', the pause menu's and story mode's)
#define MAX_DIALOGS 24
#define MAX_PANELS 6

// ---- Loaded data: animation sets (each in a palette row), fonts, Frontend.txt ----

typedef struct {
	char    path[96];
	int     row;
	AnimSet data, view;
	bool    ok;
	bool    pinned; // (preloaded: kept until the menus are done)
} FeSet;

typedef struct {
	char internalName[24], animProject[24], fullName[32], selectSound[32];
	u32  menuColor, starA, starB;
	int  stats[3]; // range, speed, throw
	int  survivalPalettes[5];
	char unlockCondition[16]; // (CharacterInfo.UnlockCondition: a stage to complete; "" none)
	bool dlc;                 // (CharacterInfo.DLCRequirement: one's needed)
} FeChar;

typedef struct {
	char  menu[24], name[32];
	float boxW, boxH, textOffsetX, textOffsetY, lineOffsetX, lineOffsetY;
	bool  center;
} FeDialogDef;

static FeSet       gSets[MAX_SETS];
static struct { char name[24]; GameFont font; bool tried; } gFonts[MAX_FONTS];
static FeChar      gChars[MAX_CHARS];
static int         gCharCount;
static struct { char id[48]; char* text; } gStrings[MAX_STRINGS];
static int         gStringCount;
static FeDialogDef gDialogDefs[MAX_DIALOGS];
static int         gDialogDefCount;
// Survival's power levels (SurvivalPowerLevelList: their unlock, its amount, the crystals they need, their text) and
// its dimensions (SurvivalDimensionList: name, DimensionNumber)
enum { SURV_UNLOCK_NONE, SURV_UNLOCK_EXTRA_NP, SURV_UNLOCK_EXTRA_HP, SURV_UNLOCK_EXTRA_LIFE, SURV_UNLOCK_DIMENSION_SKIP,
       SURV_UNLOCK_PALETTE };
#define MAX_SURV_POWER 16
#define MAX_SURV_DIMS  8
static struct { int type, amount, crystals; char unlocks[48]; } gSurvPower[MAX_SURV_POWER];
static int gSurvPowerCount;
static struct { char name[16]; int number; } gSurvDims[MAX_SURV_DIMS];
static int gSurvDimCount;
static bool gSurvivalThere; // (the data has survival: see survivalThere)
// GameSettings.SurvivalDimensionSkipLevelMax, SurvivalUnlockBannerShowDuration, SurvivalResultsMenuCrystalCountSpeed
static int   gSurvSkipLevelMax;
static float gSurvBannerShowDuration, gSurvCrystalCountSpeed;

static const char* str(const char* id)
{
	for (int i = 0; i < gStringCount; i++)
		if (!strcmp(gStrings[i].id, id))
			return gStrings[i].text;
	return "";
}

// (in a stage: the game's fonts, already loaded, rather than copies; see pauseOpen)
static const GameFont* (*gFontSource)(const char* name);

static const GameFont* font(const char* name)
{
	if (!name || !name[0])
		return NULL;
	if (gFontSource)
		return gFontSource(name);
	for (int i = 0; i < MAX_FONTS; i++) {
		if (gFonts[i].tried && !strcmp(gFonts[i].name, name))
			return gFonts[i].font.ok ? &gFonts[i].font : NULL;
		if (!gFonts[i].tried) {
			gFonts[i].tried = true;
			snprintf(gFonts[i].name, sizeof(gFonts[i].name), "%s", name);
			fontLoad(&gFonts[i].font, name);
			return gFonts[i].font.ok ? &gFonts[i].font : NULL;
		}
	}
	return NULL;
}

static u32 hexColor(const char* s)
{
	unsigned long v = strtoul(s, NULL, 16); // RRGGBBAA
	return C2D_Color32((v >> 24) & 0xFF, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

static u32 withAlpha(u32 c, float a)
{
	a = a < 0 ? 0 : a > 1 ? 1 : a;
	return (c & 0x00FFFFFF) | ((u32)((float)(c >> 24) * a + 0.5f) << 24);
}

static void unescape(char* s)
{
	char* o = s;
	for (; *s; s++) {
		if (s[0] == '\\' && s[1] == 'n') {
			*o++ = '\n';
			s++;
		} else {
			*o++ = *s;
		}
	}
	*o = 0;
}

static int split(char* line, char** f, int max)
{
	int n = 0;
	f[n++] = line;
	for (char* p = line; *p && n < max; p++)
		if (*p == '\t') {
			*p = 0;
			f[n++] = p + 1;
		}
	return n;
}

// Whether the data has the character's player animations (a DLC's the data builder left out, the game's install not
// having its files, hasn't: the character's skipped)
static bool characterThere(const char* animProject)
{
	char rel[96], path[256];
	snprintf(rel, sizeof(rel), "anim/Players/%s/%s.anm", animProject, animProject);
	dataPath(rel, path, sizeof(path));
	struct stat st;
	return stat(path, &st) == 0;
}

// Whether the data has survival: every dimension's level and stage (survival is the Dimension Shellshock DLC's; the
// data builder leaves it out when the game's install hasn't the DLC's files, and the main menu then has no Survival:
// the game's own shows the DLC's store popup, DLCManager.ShowMissingRequirement)
static bool survivalThere(void)
{
	if (gSurvDimCount == 0)
		return false;
	for (int i = 0; i < gSurvDimCount; i++) {
		char lower[16], rel[2][96], path[256];
		int k = 0;
		for (; gSurvDims[i].name[k] && k < (int)sizeof(lower) - 1; k++)
			lower[k] = (char)tolower((unsigned char)gSurvDims[i].name[k]);
		lower[k] = 0;
		snprintf(rel[0], sizeof(rel[0]), "level/Survival_%.40s.lvl", gSurvDims[i].name);
		snprintf(rel[1], sizeof(rel[1]), "stage/Survival/Dimension_%s_BasePacked.stg", lower);
		for (int r = 0; r < 2; r++) {
			struct stat st;
			dataPath(rel[r], path, sizeof(path));
			if (stat(path, &st) != 0)
				return false;
		}
	}
	return true;
}

// What two 3DSes' game data have to share to play together: the menus' texts and the characters (Frontend.txt, the ones
// there), the characters' and the attacks' data
static uint32_t gTextHash;

static uint32_t hashMore(uint32_t h, const void* data, size_t n)
{
	const uint8_t* p = data;
	for (size_t i = 0; i < n; i++)
		h = (h ^ p[i]) * 16777619u;
	return h;
}

static void setPartyData(void)
{
	static uint32_t files; // (read once: they don't change while the app runs)
	if (!files) {
		files = 2166136261u;
		static const char* const kFiles[] = { "characters.bin", "attacks.bin" };
		for (int i = 0; i < 2; i++) {
			size_t size;
			void* raw = dataReadFile(kFiles[i], &size);
			if (raw)
				files = hashMore(files, raw, size);
			free(raw);
		}
	}
	uint32_t h = hashMore(files, &gTextHash, sizeof(gTextHash));
	for (int i = 0; i < gCharCount; i++)
		h = hashMore(h, gChars[i].animProject, strlen(gChars[i].animProject));
	partySetData(h);
}

// The data's version, as Stage 1's level file has it (every release's data builder writes its levels in the version the
// app reads: data from another release's builder has another one, and its stages wouldn't load). 0: no level to say
// (missing or unreadable: the other checks tell), else the version in it. Only the file's first bytes are read.
static uint32_t dataLevelVersion(void)
{
	char path[256];
	dataPath("level/Stage_01.lvl", path, sizeof(path));
	FILE* f = fopen(path, "rb");
	if (!f)
		return 0;
	uint8_t in[64];
	size_t n = fread(in, 1, sizeof(in), f);
	fclose(f);
	uint32_t h[2]; // (LvlHeader's magic and version)
	size_t head, full = lz11Size(in, n, &head);
	if (full) { // (packed: its first bytes unpacked)
		if (full < sizeof(h) || !lz11Decode(in + head, n - head, (uint8_t*)h, sizeof(h)))
			return 0;
	} else if (n >= sizeof(h))
		memcpy(h, in, sizeof(h));
	else
		return 0;
	return h[0] == LVL_MAGIC ? h[1] : 0;
}

// The app's start with data from another release's data builder: says so on the bottom screen, the top black, until
// START (or the HOME Menu's close). False then (the app's to close).
static bool dataVersionCheck(C3D_RenderTarget* top)
{
	uint32_t version = dataLevelVersion();
	if (!version || version == LVL_VERSION)
		return true;
	playlogNote("data: level/Stage_01.lvl is version %u, this app reads %u", (unsigned)version, (unsigned)LVL_VERSION);
	playlogFlush();
	consoleClear();
	printf("\x1b[31mThe game data on the SD card is from\nanother version of TMN3DS.\x1b[0m\n\n"
	       "Build it again with the Data Builder\nfrom TMN3DS-%s-windows.zip,\nthen start TMN3DS again.\n\n"
	       "START: close\n", TMN_VERSION);
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C2D_SceneBegin(top);
		C3D_FrameEnd(0);
	}
	return false;
}

static bool loadFrontendData(void)
{
	size_t size;
	char* raw = dataReadFile("menu/Frontend.txt", &size);
	if (!raw)
		return false;
	gTextHash = hashMore(2166136261u, raw, size);
	char* t = realloc(raw, size + 1);
	if (!t) {
		free(raw);
		return false;
	}
	t[size] = 0;
	for (char* line = strtok(t, "\n"); line; line = strtok(NULL, "\n")) {
		char* f[20];
		int n = split(line, f, 20);
		if (!strcmp(f[0], "string") && n >= 3 && gStringCount < MAX_STRINGS) {
			unescape(f[2]);
			snprintf(gStrings[gStringCount].id, sizeof(gStrings[0].id), "%s", f[1]);
			gStrings[gStringCount++].text = strdup(f[2]);
		} else if (!strcmp(f[0], "character") && n >= 16 && gCharCount < MAX_CHARS && characterThere(f[2])) {
			FeChar* c = &gChars[gCharCount++];
			snprintf(c->internalName, sizeof(c->internalName), "%s", f[1]);
			snprintf(c->animProject, sizeof(c->animProject), "%s", f[2]);
			unescape(f[3]);
			snprintf(c->fullName, sizeof(c->fullName), "%s", f[3]);
			c->menuColor = hexColor(f[4]);
			c->starA = hexColor(f[5]);
			c->starB = hexColor(f[6]);
			for (int k = 0; k < 3; k++)
				c->stats[k] = atoi(f[7 + k]);
			snprintf(c->selectSound, sizeof(c->selectSound), "%s", f[10]);
			for (int k = 0; k < 5; k++)
				c->survivalPalettes[k] = atoi(f[11 + k]);
			snprintf(c->unlockCondition, sizeof(c->unlockCondition), "%s", n >= 17 && strcmp(f[16], "-") ? f[16] : "");
			c->dlc = n >= 18 && strcmp(f[17], "-");
		} else if (!strcmp(f[0], "survivalpower") && n >= 5 && gSurvPowerCount < MAX_SURV_POWER) {
			gSurvPower[gSurvPowerCount].type = atoi(f[1]);
			gSurvPower[gSurvPowerCount].amount = atoi(f[2]);
			gSurvPower[gSurvPowerCount].crystals = atoi(f[3]);
			snprintf(gSurvPower[gSurvPowerCount++].unlocks, sizeof(gSurvPower[0].unlocks), "%s", f[4]);
		} else if (!strcmp(f[0], "survivalsettings") && n >= 4) {
			gSurvSkipLevelMax = atoi(f[1]);
			gSurvBannerShowDuration = (float)atof(f[2]);
			gSurvCrystalCountSpeed = (float)atof(f[3]);
		} else if (!strcmp(f[0], "survivaldim") && n >= 3 && gSurvDimCount < MAX_SURV_DIMS) {
			snprintf(gSurvDims[gSurvDimCount].name, sizeof(gSurvDims[0].name), "%s", f[1]);
			gSurvDims[gSurvDimCount++].number = atoi(f[2]);
		} else if (!strcmp(f[0], "dialog") && n >= 10 && gDialogDefCount < MAX_DIALOGS) {
			FeDialogDef* d = &gDialogDefs[gDialogDefCount++];
			snprintf(d->menu, sizeof(d->menu), "%s", f[1]);
			snprintf(d->name, sizeof(d->name), "%s", f[2]);
			d->boxW = (float)atof(f[3]);
			d->boxH = (float)atof(f[4]);
			d->textOffsetX = (float)atof(f[5]);
			d->textOffsetY = (float)atof(f[6]);
			d->lineOffsetX = (float)atof(f[7]);
			d->lineOffsetY = (float)atof(f[8]);
			d->center = atoi(f[9]) != 0;
		}
	}
	free(t);
	achievementsSetCastSize(gCharCount); // (CompleteCastAchievementInfo.Init: the characters there are)
	gSurvivalThere = survivalThere();
	return gCharCount > 0;
}

bool frontendIsCharacter(const char* internalName)
{
	for (int i = 0; i < gCharCount; i++)
		if (!strcmp(gChars[i].internalName, internalName))
			return true;
	return false;
}

bool frontendCharMenuColor(const char* name, uint8_t rgba[4])
{
	for (int i = 0; i < gCharCount; i++)
		if (!strcmp(gChars[i].internalName, name) || !strcmp(gChars[i].animProject, name)) {
			u32 c = gChars[i].menuColor; // (C2D_Color32: R in the low byte)
			for (int k = 0; k < 4; k++)
				rgba[k] = (uint8_t)(c >> (8 * k));
			return true;
		}
	return false;
}

int frontendHeroesMaxedOut(int count)
{
	const SaveGame* s = saveGet();
	int n = 0;
	for (int i = 0; i < s->heroCount; i++) {
		if (s->heroes[i].powerLevel < count)
			continue;
		for (int k = 0; k < gCharCount; k++)
			if (!gChars[k].dlc && !strncmp(gChars[k].internalName, s->heroes[i].name, SAVE_NAME_LEN - 1)) {
				n++;
				break;
			}
	}
	return n;
}

static void freeFrontendData(void)
{
	for (int i = 0; i < gStringCount; i++)
		free(gStrings[i].text);
	gStringCount = gCharCount = gDialogDefCount = gSurvPowerCount = gSurvDimCount = 0;
	for (int i = 0; i < MAX_FONTS; i++) {
		if (gFonts[i].font.ok)
			fontFree(&gFonts[i].font);
		gFonts[i].tried = false;
	}
}

// ---- A menu's controls as the port runs them ----

typedef struct {
	int      set;        // its FeSet (-1: none)
	Animator anim;
	bool     visible;
	u32      color;      // Animator.AnimColor
	u32      textColor, outlineColor;
	u32      textColor2, innerColor, outerColor; // (a MenuTitleHeader's)
	float    alpha;      // (MenuTitleHeader.RenderTargetColor's alpha)
	char     text[96];   // what it shows (OverrideString or its text)
	Dialog*  dialog;     // a DialogControl's laid out text
	bool     center;     // (its dialog's)
	float    textOffsetX, textOffsetY;
	float    dx, dy;     // drawn this far from its place (a portrait sliding in, a corner piece at the 3DS's corner)
} FeCtl;

typedef struct FeMenu {
	Menu   menu;
	FeCtl* ctl;
	int    count;
	char   name[24];
	// (the character select on the 3DS: only the player's panel, or a party's two, moved to the screen's middle)
	int    shiftRoot[2], shiftOk[2]; // the panels and their OK bubbles: each drawn its shiftX further right, shiftY lower
	int    clipA, clipB;       // the empty panels' strip and their intro: only those slanted panels of them, moved the same
	float  shiftX[2], shiftY[2];
	// (a SelectionMenuControl: drawn by the screen that runs it, at its place)
	void (*drawSelection)(struct FeMenu* m, int i, float x, float y);
	// (a NinePatchControl: the same, with the window's texture it has)
	void (*drawNinePatch)(struct FeMenu* m, int i, float x, float y);
	// (a MenuTextureControl: the same, with its texture)
	void (*drawTexture)(struct FeMenu* m, int i, float x, float y);
	// (any control the screen draws its own way: true if it drew it)
	bool (*drawControl)(struct FeMenu* m, int i, float x, float y);
	bool   floatText; // (its FloatTextControls drawn as their text: the screen sets it; else they're drawn by hand)
} FeMenu;

#define MAX_MENUS 5
static FeMenu* gMenus[MAX_MENUS]; // (the screen's, a popup's, the side mission menu's over the world map, the multiplayer
                                  // dash, its popup's)

static void freeUnusedSets(void)
{
	for (int s = 0; s < MAX_SETS; s++) {
		// (the prompts' icons and the lists' cursor and stripes stay)
		if (!gSets[s].path[0] || gSets[s].pinned || !strcmp(gSets[s].path, "anim/Menu/Common/Icons/Icons.anm") ||
		    !strcmp(gSets[s].path, "anim/Menu/Common/Cursor/Cursor.anm") ||
		    !strcmp(gSets[s].path, "anim/Menu/Common/Stripes/Stripes.anm"))
			continue;
		bool used = false;
		for (int m = 0; m < MAX_MENUS && !used; m++)
			for (int i = 0; gMenus[m] && i < gMenus[m]->count && !used; i++)
				used = gMenus[m]->ctl[i].set == s;
		if (used)
			continue;
		if (gSets[s].ok) {
			animFreeSheets(&gSets[s].view);
			animDataFree(&gSets[s].data);
		}
		memset(&gSets[s], 0, sizeof(gSets[s]));
	}
}

static int loadSet(const char* path, int row)
{
	for (int s = 0; s < MAX_SETS; s++)
		if (gSets[s].path[0] && gSets[s].row == row && !strcmp(gSets[s].path, path))
			return gSets[s].ok ? s : -1;
	int slot = -1;
	for (int s = 0; s < MAX_SETS && slot < 0; s++)
		if (!gSets[s].path[0])
			slot = s;
	if (slot < 0) {
		freeUnusedSets();
		for (int s = 0; s < MAX_SETS && slot < 0; s++)
			if (!gSets[s].path[0])
				slot = s;
	}
	if (slot < 0)
		return -1;
	FeSet* e = &gSets[slot];
	snprintf(e->path, sizeof(e->path), "%s", path);
	e->row = row;
	size_t size;
	void* blob = dataReadFile(path, &size);
	e->ok = blob && animDataParse(&e->data, blob, size) && animLoadSheets(&e->view, &e->data, row);
	return e->ok ? slot : -1;
}

static void freeAllSets(void)
{
	for (int s = 0; s < MAX_SETS; s++) {
		if (gSets[s].ok) {
			animFreeSheets(&gSets[s].view);
			animDataFree(&gSets[s].data);
		}
		memset(&gSets[s], 0, sizeof(gSets[s]));
	}
}

// AnimatedObjectControl.AnimationPath's setter (Animator.Init: the animation index kept, clamped, in the new set) in
// a palette row; the same set in another row: just its colors (CurrentAnimationTextureID)
static void ctlSetSet(FeCtl* c, const char* path, int row)
{
	int s = loadSet(path, row);
	if (s < 0) {
		c->set = -1;
		return;
	}
	bool samePath = c->set >= 0 && !strcmp(gSets[c->set].path, path);
	if (samePath) { // (only the texture row: same animation, same frame)
		c->anim.set = &gSets[s].data;
		c->set = s;
		return;
	}
	int prev = c->set >= 0 ? c->anim.anim : 0;
	c->set = s;
	animatorInit(&c->anim, &gSets[s].data);
	int count = (int)gSets[s].data.hdr->animCount;
	animatorSetAnim(&c->anim, prev < 0 ? 0 : prev >= count ? count - 1 : prev);
}


// AnimatedObjectControl.PlayAnimation (Animator.CurrentAnimationName)
static void ctlPlay(FeCtl* c, const char* name)
{
	if (c->set < 0)
		return;
	int a = animFind(&gSets[c->set].data, name);
	if (a >= 0) {
		animatorSetAnim(&c->anim, a);
		animLoadAnimSheets(&gSets[c->set].view, a);
	}
}

static int paletteRows(const FeCtl* c) { return c->set >= 0 ? gSets[c->set].data.hdr->paletteRows : 0; }

// Renderer.MeasureString's width (DialogMeasure)
static int measure(void* ctx, const uint32_t* s, int n)
{
	if (!ctx || n <= 0)
		return 0;
	char buf[DIALOG_MAX_TEXT * 4 + 1];
	dialogUtf8Encode(s, n, buf, sizeof(buf));
	return (int)fontMeasureWidth(ctx, buf);
}

// TextCase.Uppercase (String.ToUpper: the Latin letters, the accented ones too)
static void upper(char* s)
{
	unsigned char* p = (unsigned char*)s;
	for (; *p; p++) {
		if (*p >= 'a' && *p <= 'z') {
			*p = (unsigned char)(*p - 'a' + 'A');
		} else if (p[0] == 0xC3 && p[1] >= 0xA0 && p[1] <= 0xBE && p[1] != 0xB7) {
			p[1] = (unsigned char)(p[1] - 0x20);
			p++;
		}
	}
}

// The text's button codes as the 3DS's button names ("[action=MenuStart]": START)
static void buttonNames(const char* in, char* out, size_t max)
{
	size_t k = 0;
	for (const char* p = in; *p && k + 1 < max;) {
		if (!strncmp(p, "[action=", 8)) {
			const char* end = strchr(p, ']');
			if (end) {
				const char* name = !strncmp(p + 8, "MenuStart", 9) || !strncmp(p + 8, "MenuPause", 9) ? "START"
				                 : !strncmp(p + 8, "MenuAccept", 10) ? "A" : !strncmp(p + 8, "MenuCancel", 10) ? "B" : "";
				for (const char* q = name; *q && k + 1 < max; q++)
					out[k++] = *q;
				p = end + 1;
				continue;
			}
		}
		out[k++] = *p++;
	}
	out[k] = 0;
}

static void setDialogText(FeMenu* m, int i, const char* text)
{
	FeCtl* c = &m->ctl[i];
	const MenuControlData* d = &m->menu.controls[i];
	if (!c->dialog)
		return;
	char buf[512];
	buttonNames(text, buf, sizeof(buf));
	int textCase = m->menu.ext ? m->menu.ext[i].textCase : 0;
	if (textCase == 2)
		upper(buf);
	dialogPlay(c->dialog, buf, 0, measure, (void*)font(d->font));
	dialogGoToEndOfBlock(c->dialog);
}

// Whether `name` is one of a comma separated list's
static bool inList(const char* list, const char* name)
{
	size_t len = strlen(name);
	for (const char* p = list; p && *p;) {
		const char* e = strchr(p, ',');
		size_t n = e ? (size_t)(e - p) : strlen(p);
		if (n == len && !strncmp(p, name, n))
			return true;
		p += n + (e ? 1 : 0);
	}
	return false;
}

// menuOpen, also leaving out the controls named in `skip` (comma separated) and what's in them: hidden, their
// animations not loaded (a menu's parts this screen never shows)
static FeMenu* menuOpenEx(const char* name, const char* keep, const char* skip);

// The menu, only its top-level controls named in `keep` (comma separated; NULL: all) and what's in them: the others
// hidden, their animations not loaded
static FeMenu* menuOpen(const char* name, const char* keep) { return menuOpenEx(name, keep, NULL); }

// The controls as the menu opens (its ctl all zero before)
static void menuSetup(FeMenu* m, const char* keep, const char* skip)
{
	const char* name = m->name;
	m->shiftRoot[0] = m->shiftRoot[1] = m->shiftOk[0] = m->shiftOk[1] = m->clipA = m->clipB = -1;
	for (int i = 0; i < m->count; i++) {
		const MenuControlData* d = &m->menu.controls[i];
		const MenuControlExt* x = m->menu.ext ? &m->menu.ext[i] : NULL;
		FeCtl* c = &m->ctl[i];
		c->set = -1;
		c->visible = d->visible != 0;
		if (keep) {
			int root = i;
			for (int guard = 0; m->menu.controls[root].parent >= 0 && guard < 16; guard++)
				root = m->menu.controls[root].parent;
			const char* rn = m->menu.controls[root].name;
			size_t len = strlen(rn);
			bool kept = false;
			for (const char* p = keep; *p && !kept;) {
				const char* e = strchr(p, ',');
				size_t n = e ? (size_t)(e - p) : strlen(p);
				kept = n == len && !strncmp(p, rn, n);
				p += n + (e ? 1 : 0);
			}
			if (!kept) {
				c->visible = false;
				continue;
			}
		}
		if (skip) {
			bool skipped = false;
			for (int k = i, guard = 0; k >= 0 && guard < 16 && !skipped; k = m->menu.controls[k].parent, guard++)
				skipped = inList(skip, m->menu.controls[k].name);
			if (skipped) {
				c->visible = false;
				continue;
			}
		}
		c->alpha = 1;
		c->textColor = menuColor(d->textColor);
		c->outlineColor = menuColor(d->outlineColor);
		c->textColor2 = menuColor(d->textColor2);
		c->innerColor = menuColor(d->innerOutlineColor);
		c->outerColor = menuColor(d->outerOutlineColor);
		snprintf(c->text, sizeof(c->text), "%s", d->overrideString[0] ? d->overrideString : d->text);
		c->color = x && (x->startAnimColor[0] | x->startAnimColor[1] | x->startAnimColor[2] | x->startAnimColor[3])
		               ? menuColor(x->startAnimColor) : C2D_Color32(255, 255, 255, 255);
		if (x && x->animPath[0]) {
			ctlSetSet(c, x->animPath, x->palette > 0 ? x->palette : 1);
			if (x->startAnim[0])
				ctlPlay(c, x->startAnim);
		}
		if (!strcmp(d->type, "DialogControl"))
			for (int k = 0; k < gDialogDefCount; k++)
				if (!strcmp(gDialogDefs[k].menu, name) && !strcmp(gDialogDefs[k].name, d->name)) {
					const FeDialogDef* dd = &gDialogDefs[k];
					c->dialog = calloc(1, sizeof(Dialog));
					if (!c->dialog)
						break;
					c->dialog->boxW = dd->boxW;
					c->dialog->boxH = dd->boxH;
					c->dialog->textOffsetX = c->textOffsetX = dd->textOffsetX;
					c->dialog->textOffsetY = c->textOffsetY = dd->textOffsetY;
					c->dialog->lineOffsetX = dd->lineOffsetX;
					c->dialog->lineOffsetY = dd->lineOffsetY;
					c->dialog->textSpeed = 0.015f;
					c->center = dd->center;
					// (DialogControl.ResetText: its text, the whole first box shown)
					setDialogText(m, i, d->text[0] ? d->text : str(!strcmp(d->name, "LegalLines") ? "mnuTitleLegal" : ""));
					break;
				}
	}
}

// Menu files kept in memory (menuKeep, with the menus' preload: the crystal collection's), opened from there with no
// SD card read; freed with the menus (menuKeptFree)
static struct {
	char   name[24];
	void*  file;
	size_t size;
} gMenuKept[2];

static void menuKeep(const char* name)
{
	for (unsigned k = 0; k < sizeof(gMenuKept) / sizeof(gMenuKept[0]); k++) {
		if (gMenuKept[k].file && !strcmp(gMenuKept[k].name, name))
			return;
		if (gMenuKept[k].file)
			continue;
		char path[96];
		snprintf(path, sizeof(path), "menu/%s.mnu", name);
		gMenuKept[k].file = dataReadFile(path, &gMenuKept[k].size);
		snprintf(gMenuKept[k].name, sizeof(gMenuKept[k].name), "%s", name);
		return;
	}
}

static void menuKeptFree(void)
{
	for (unsigned k = 0; k < sizeof(gMenuKept) / sizeof(gMenuKept[0]); k++) {
		free(gMenuKept[k].file);
		memset(&gMenuKept[k], 0, sizeof(gMenuKept[k]));
	}
}

static bool menuLoadKept(Menu* menu, const char* name)
{
	for (unsigned k = 0; k < sizeof(gMenuKept) / sizeof(gMenuKept[0]); k++)
		if (gMenuKept[k].file && !strcmp(gMenuKept[k].name, name))
			return menuLoadCopy(menu, gMenuKept[k].file, gMenuKept[k].size);
	return menuLoad(menu, name);
}

static FeMenu* menuOpenEx(const char* name, const char* keep, const char* skip)
{
	FeMenu* m = calloc(1, sizeof(FeMenu));
	if (!m)
		return NULL;
	if (!menuLoadKept(&m->menu, name)) {
		free(m);
		return NULL;
	}
	snprintf(m->name, sizeof(m->name), "%s", name);
	m->count = m->menu.count;
	m->ctl = calloc((size_t)(m->count ? m->count : 1), sizeof(FeCtl));
	if (!m->ctl) {
		menuFree(&m->menu);
		free(m);
		return NULL;
	}
	menuSetup(m, keep, skip);
	return m;
}

// A kept menu as it was when it opened (its sets, already loaded, found again): the controls' state, their
// animations from the start
static void menuReset(FeMenu* m, const char* keep, const char* skip)
{
	for (int i = 0; i < m->count; i++)
		free(m->ctl[i].dialog);
	memset(m->ctl, 0, (size_t)(m->count ? m->count : 1) * sizeof(FeCtl));
	memset(m->shiftX, 0, sizeof(m->shiftX));
	memset(m->shiftY, 0, sizeof(m->shiftY));
	m->drawSelection = NULL;
	m->drawNinePatch = NULL;
	m->drawTexture = NULL;
	m->drawControl = NULL;
	m->floatText = false;
	menuSetup(m, keep, skip);
}

static void menuClose(FeMenu* m)
{
	if (!m)
		return;
	for (int i = 0; i < m->count; i++)
		free(m->ctl[i].dialog);
	free(m->ctl);
	menuFree(&m->menu);
	free(m);
}

static int find(FeMenu* m, const char* name, int parent) { return menuFind(&m->menu, name, parent); }

// Shown: the control and the controls it's in
static bool shown(const FeMenu* m, int i)
{
	for (int k = i, guard = 0; k >= 0 && guard < 16; k = m->menu.controls[k].parent, guard++)
		if (!m->ctl[k].visible)
			return false;
	return true;
}

static void menuTick(FeMenu* m, float dt)
{
	for (int i = 0; i < m->count; i++)
		if (m->ctl[i].set >= 0 && shown(m, i))
			animatorTick(&m->ctl[i].anim, dt);
}

// GameMenu.Render: the controls in their order, each kind as it draws itself
static void menuDraw(FeMenu* m, float ox, float oy)
{
	for (int i = 0; i < m->count; i++) {
		if (!shown(m, i))
			continue;
		const MenuControlData* d = &m->menu.controls[i];
		FeCtl* c = &m->ctl[i];
		float x = ox + d->x + c->dx, y = oy + d->y + c->dy;
		for (int k = 0; k < 2; k++)
			if (m->shiftRoot[k] >= 0 &&
			    (i == m->shiftRoot[k] || i == m->shiftOk[k] || menuIsInside(&m->menu, i, m->shiftRoot[k]))) {
				x += m->shiftX[k];
				y += m->shiftY[k];
				break;
			}
		if (m->drawControl && m->drawControl(m, i, x, y))
			continue;
		if (m->drawSelection && !strcmp(d->type, "SelectionMenuControl")) {
			m->drawSelection(m, i, x, y);
			continue;
		}
		if (m->drawNinePatch && !strcmp(d->type, "NinePatchControl")) {
			m->drawNinePatch(m, i, x, y);
			continue;
		}
		if (m->drawTexture && !strcmp(d->type, "MenuTextureControl")) {
			m->drawTexture(m, i, x, y);
			continue;
		}
		if (c->set >= 0 && (i == m->clipA || i == m->clipB)) {
			// The panels shown only, each moved over by its shift (the empty panels' strip at (9, 28) in the game's
			// coordinates: the first one's rows 28 to 204, its right edge at 116.5 - (row - 28) / 4, mid-gap to the next
			// one; the second one 67 to the right and 20 lower), in bands of 4 rows
			const AnimSet* v = &gSets[c->set].view;
			for (int k = 0; k < 2; k++) {
				if (m->shiftRoot[k] < 0)
					continue;
				float sx = m->shiftX[k], sy = m->shiftY[k];
				for (int row = 28 + 20 * k; row < 204 + 20 * k; row += 4) {
					float left = k ? ox + sx + 116.5f - (float)(row - 28) / 4.0f : -1000;
					float right = k ? 183.5f - (float)(row + 3 - 48) / 4.0f : 116.5f - (float)(row + 3 - 28) / 4.0f;
					animDrawFrameRect(v, animatorFrame(&c->anim), floorf(x + sx), floorf(y + sy), DEPTH, left, oy + sy + (float)row,
					                  ox + sx + right, oy + sy + (float)(row + 4));
				}
			}
			continue;
		}
		if (c->set >= 0) {
			// (StartHorizontalFlipped: mirrored about its point, as the survival results' lair wall, at 480 and drawn
			// leftwards over the whole screen)
			const AnimSet* v = &gSets[c->set].view;
			bool flipped = m->menu.ext && (m->menu.ext[i].flags & MENU_FLIPPED);
			if (c->color == C2D_Color32(255, 255, 255, 255))
				animDrawFrame(v, 0, animatorFrame(&c->anim), floorf(x), floorf(y), DEPTH, flipped);
			else if (c->color >> 24)
				animDrawFrameColored(v, 0, animatorFrame(&c->anim), floorf(x), floorf(y), DEPTH, flipped, -1, c->color);
			continue;
		}
		if (!strcmp(d->type, "ColoredBoxControl")) { // (DrawBox, its color not premultiplied)
			C2D_DrawRectSolid(x + (float)d->box[0], y + (float)d->box[1], DEPTH, (float)d->box[2], (float)d->box[3],
			                  menuColor(d->boxColor));
			continue;
		}
		const GameFont* f = font(d->font);
		if (!f)
			continue;
		if (!strcmp(d->type, "MenuTitleHeader")) { // (DisplayedTitle: upper case)
			char buf[128];
			snprintf(buf, sizeof(buf), "%s", c->text);
			upper(buf);
			menuDrawTitle(f, buf, x, y, d->alignment, d->scale > 0 ? d->scale : 1, withAlpha(c->textColor, c->alpha),
			              withAlpha(c->textColor2, c->alpha), withAlpha(c->innerColor, c->alpha), withAlpha(c->outerColor, c->alpha));
		} else if (!strcmp(d->type, "MenuTextControl") || (m->floatText && !strcmp(d->type, "FloatTextControl"))) {
			char buf[128];
			snprintf(buf, sizeof(buf), "%s", c->text);
			int textCase = m->menu.ext ? m->menu.ext[i].textCase : 0;
			if (textCase == 2)
				upper(buf);
			menuDrawTextAligned(f, buf, x, y, d->alignment, d->scale > 0 ? d->scale : 1, c->textColor,
			                    (c->outlineColor >> 24) ? c->outlineColor : 0);
		} else if (c->dialog && !c->dialog->done) { // (Dialog.Render: its box's lines, each centered; the line being
			                                        // typed up to its letter)
			const Dialog* g = c->dialog;
			float vx = x + c->textOffsetX, vy = y + c->textOffsetY;
			if (c->center)
				vx += ceilf(g->textWidth / 2.0f);
			for (int k = 0; k < g->linesPerBox && k <= g->currentLine; k++) {
				int n3 = g->linesPerBox * g->currentBlock + k;
				if (n3 >= g->lineCount)
					break;
				int n = g->lineLength[n3];
				if (k == g->currentLine && !g->waitForNext)
					n = g->currentLetter > 0 ? (g->currentLetter + 1 < n ? g->currentLetter + 1 : n) : 0;
				char buf[DIALOG_MAX_TEXT * 4 + 1];
				dialogUtf8Encode(&g->lines[g->lineStart[n3]], n, buf, sizeof(buf));
				float zx = c->center ? -floorf((float)measure((void*)f, &g->lines[g->lineStart[n3]], g->lineLength[n3]) / 2.0f) : 0;
				fontDraw(f, buf, roundf(vx + zx), roundf(vy), 1, c->textColor, (c->outlineColor >> 24) ? c->outlineColor : 0, DEPTH);
				vx += g->lineOffsetX;
				vy += g->lineOffsetY;
			}
		}
	}
}

static void playSound(const char* name)
{
	int id = audioFind(name);
	if (id >= 0)
		audioPlay(id, -1);
}

static void frameBegin(C3D_RenderTarget* top)
{
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	gfxSet3D(false); // (the menus are flat: the game over's, in a game, after its 3D stage frames)
	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	C2D_SceneBegin(top);
	C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, 255));
}


// ---- ContextManager, for the front end's contexts (the main menu, the character select, the game over...: each is
// one, here its own loop) ----
//
// After a context's load, DoneLoading: StartContextFadeIn (LoadingState.FadeIn: ContextManager.Loading, the
// animations' sounds off) and RequestFadeIn(0.3); that update and the next (_justDoneLoading's) return before the
// context's tick, and so does the one after the fade in's in (LoadingState.None from then on). SwitchToContext(next,
// d, black): faded out over d with the music (fadeOutMusic), the context no longer ticked (LoadingState.FadeOut); the
// update after it's out loads the next context. The fade (FadeFX, gContextFade) ticks before the context and is drawn
// over its frame. A context's own RequestFadeOut / RequestFadeIn (the main menu's sections) go on ticking it.

static const uint8_t kCtxBlack[4] = { 0, 0, 0, 255 };
static struct {
	int  skips;     // (DoneLoading's update and _justDoneLoading's)
	bool fadingIn;  // (LoadingState.FadeIn)
	bool switching; // (LoadingState.FadeOut: a SwitchToContext's fade)
	bool switched;  // (faded out: this update the next context's load, the loop's last)
} gCtx;

static bool gCtxAudioPending; // (the switch's update's AudioManager.Tick: after the next context's load)

// A loop's AudioManager.Tick: on a switch's last update, left for after the next context's load (its music asked for
// first, as the game's load does in that update)
static void ctxAudioTick(void)
{
	if (gCtx.switched) {
		gCtxAudioPending = true;
		return;
	}
	audioTick(FRAME_TIME);
}

// The switch's update finished: its audio tick, once the next context has loaded
void frontendFinishSwitch(void)
{
	if (gCtxAudioPending) {
		gCtxAudioPending = false;
		audioTick(FRAME_TIME);
	}
}

// A context's start, after its load (the music it asks for at its Init / Reset asked for first)
static void ctxStart(void)
{
	frontendFinishSwitch();
	contextFadeReset();
	contextFadeOut(0, kCtxBlack); // (black: the switch's fade, or the app's start)
	contextFadeIn(0.3f);
	gCtx.skips = 2;
	gCtx.fadingIn = true;
	gCtx.switching = gCtx.switched = false;
	gContextLoading = true;
}

// A switch from the game's loop (a stage's, after its game over or its end): its last update (faded out, the next
// context's load) left to the next context, which asks for its music first: then its audio tick and its frame, black
static bool gGameSwitchPending;
// (the last frame shown all black: a switch's fade out ended there. The menus' reload after the game then shows no
// frame of its own: the switch's update loads the next context, the frame after it is that one's)
static bool gScreenBlack;
void frontendGameSwitched(void)
{
	gGameSwitchPending = true;
	gScreenBlack = true;
}

void frontendSwitchDrawn(void) { gCtxAudioPending = true; } // (its audio tick left for after the next one's load)

// How the last switch's last update (the next context's load) stands, for that context: 2 owed (a game loop handed it
// over undrawn: the next context's first frame is it), 1 drawn by the context that switched (a front end's audio tick
// still to do: frontendFinishSwitch), 0 none (the app's start)
int frontendTakeSwitch(void)
{
	if (gGameSwitchPending) {
		gGameSwitchPending = false;
		return 2;
	}
	return gCtxAudioPending ? 1 : 0;
}

static void frameEndCtx(void);
void frontendFinishGameSwitch(C3D_RenderTarget* top)
{
	if (!gGameSwitchPending)
		return;
	gGameSwitchPending = false;
	audioTick(FRAME_TIME);
	frameBegin(top);
	C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, 255));
	frameEndCtx();
}

// A context's start after a switch from the game's loop: that switch's last update still to finish
static void ctxStartFromGame(C3D_RenderTarget* top)
{
	ctxStart();
	frontendFinishGameSwitch(top);
}

// ContextManager.Tick up to the context's: whether the context ticks this update
static bool ctxTick(void)
{
	if (gCtx.switched)
		return false;
	if (gCtx.skips > 0) {
		gCtx.skips--;
		return false;
	}
	if (gContextFade.changed) {
		if (gContextFade.state == FADER_FADED_OUT && gCtx.switching && !gContextFade.requestFadeOut) {
			gCtx.switched = true;
			return false;
		}
		if (gContextFade.state == FADER_FADED_IN) {
			gContextFade.requestFadeOut = false;
			if (gCtx.fadingIn) {
				gCtx.fadingIn = false;
				gContextLoading = false;
				return false;
			}
		}
	}
	contextFadeTick(FRAME_TIME);
	return !gCtx.switching;
}

// SwitchToContext(next, duration, black[, fadeOutMusic])
static void ctxSwitch(float duration, bool fadeOutMusic)
{
	contextFadeOut(duration, kCtxBlack);
	gContextFade.requestFadeOut = false;
	if (fadeOutMusic)
		audioStopMusic(duration);
	gCtx.switching = true;
	gCtx.fadingIn = false;
}

// The front end's contexts left (to the game's own)
static void ctxEnd(void) { gContextLoading = false; }

static void frameEndCtx(void)
{
	float a = contextFadeIntensity();
	if (a > 0)
		C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, C2D_Color32(gContextFade.color[0], gContextFade.color[1],
		                                                               gContextFade.color[2], (u8)(255.0f * fminf(a, 1))));
	C3D_FrameEnd(0);
	animNextFrame();
	gScreenBlack = a >= 1 && !gContextFade.color[0] && !gContextFade.color[1] && !gContextFade.color[2];
	bottomPictureFade(frontendBottomShown()); // (the bottom screen's picture, if the context has one, with the fade)
}

float frontendBottomShown(void)
{
	const uint8_t* c = gContextFade.color; // (a fade to black: the picture with it; to another colour, left be)
	return c[0] || c[1] || c[2] ? 1 : 1 - contextFadeIntensity();
}

// The context's picture on the bottom screen (the port's own: the game has none): a control of its menu alone (and
// the controls in it, with `inside`; the groups it's in kept shown, so drawn as they draw: a control in a group whose
// own picture shows would bring it too), the game's screen's middle on the bottom screen's middle, made grey; drawn
// now, the screen black (bottomPictureShow), brought in by the context's fade (frameEndCtx)
typedef struct {
	FeMenu* m;
	int     root;
	bool    inside;
} MenuPart;

static void menuPartDraw(const void* ctx)
{
	const MenuPart* p = ctx;
	FeMenu* m = p->m;
	bool* was = malloc((size_t)m->count);
	if (!was)
		return;
	for (int i = 0; i < m->count; i++) { // (the others hidden while it's drawn; the groups it's in left be)
		was[i] = m->ctl[i].visible;
		if (i != p->root && !(p->inside && menuIsInside(&m->menu, i, p->root)) && !menuIsInside(&m->menu, p->root, i))
			m->ctl[i].visible = false;
	}
	// (its own placement on the 3DS's top screen, if it has one (the lair's: its 400x240's middle), undone: the game
	// screen's middle on the bottom screen's)
	const FeCtl* r = &m->ctl[p->root];
	menuDraw(m, -(float)(HUD_W - BOTTOM_W) / 2 - r->dx, -(float)(HUD_H - BOTTOM_H) / 2 - r->dy);
	for (int i = 0; i < m->count; i++)
		m->ctl[i].visible = was[i];
	free(was);
}

static void menuBottomPicture(FeMenu* m, const char* name, bool inside)
{
	MenuPart p = { m, m ? find(m, name, -1) : -1, inside };
	if (p.root < 0 || !bottomPictureShow(C2D_Color32(0, 0, 0, 255), menuPartDraw, &p))
		playlogNote("bottom screen: no picture for %s", name);
}

// ---- ButtonDisplay (MenuBase's button prompts: the button, then its icon) ----

typedef struct {
	C3D_Tex tex;
	int     w, h;
	bool    ok;
} ButtonGlyph;

static ButtonGlyph gButtonA, gButtonB;

static void loadGlyph(ButtonGlyph* g, const char* name)
{
	char path[64];
	snprintf(path, sizeof(path), "menu/%s.btn", name);
	size_t size;
	uint16_t* wh = dataReadFile(path, &size);
	snprintf(path, sizeof(path), "menu/%s.t3x", name);
	if (wh && size >= 4 && dataLoadTexture(path, &g->tex)) {
		g->w = wh[0];
		g->h = wh[1];
		g->ok = true;
	}
	free(wh);
}

static void freeGlyph(ButtonGlyph* g)
{
	if (g->ok)
		C3D_TexDelete(&g->tex);
	g->ok = false;
}

// EngineSettings.ButtonDisplay*: the button's offset (and centering), the text's, the icon's
static const float kButtonOffset[2] = { 0, 2 }, kTextOffset[2] = { -1, -3 }, kIconOffset[2] = { 2, 0 };

// A ButtonDisplay button: its glyph, then its icon (Icons' animation) or, with none, its text
typedef struct {
	const ButtonGlyph* glyph;
	const char*        icon;
	const char*        text;
} Prompt;

#define MAX_PROMPTS 4

// ButtonDisplay.RefreshLayout and Render, horizontal, its origin 9 pixels in from the screen's bottom right (the 3DS
// screen's, as the HUD's prompts are; `left`: its bottom left, the first button 9 pixels in): the buttons in their order,
// a text upper case in `textFont`, white over a black copy a pixel lower, both outlined `outline`
static void drawPromptRowAt(const Prompt* p, int n, const char* textFont, u32 outline, bool left)
{
	int iconSet = loadSet("anim/Menu/Common/Icons/Icons.anm", 1);
	if (iconSet < 0)
		return;
	const AnimSet* icons = &gSets[iconSet].view;
	const GameFont* f = textFont ? font(textFont) : NULL;
	uint32_t frames[MAX_PROMPTS];
	char texts[MAX_PROMPTS][64];
	n = n < MAX_PROMPTS ? n : MAX_PROMPTS;
	float x = (float)SCREEN_W - 9, y = (float)SCREEN_H - 9;
	for (int k = 0; k < n; k++) {
		if (!p[k].glyph || !p[k].glyph->ok)
			return;
		int w = 0;
		if (p[k].icon) { // (no text with an icon)
			int a = animFind(&gSets[iconSet].data, p[k].icon);
			if (a < 0)
				return;
			frames[k] = gSets[iconSet].data.anims[a].firstFrame;
			w = icons->frames[frames[k]].rectW;
		} else {
			snprintf(texts[k], sizeof(texts[k]), "%s", p[k].text ? p[k].text : "");
			upper(texts[k]);
			w = f ? (int)fontMeasureWidth(f, texts[k]) : 0;
		}
		x -= (float)(w + (int)kButtonOffset[0] + (int)kTextOffset[0] + p[k].glyph->w);
	}
	x = left ? 9 : x + kButtonOffset[0] + kTextOffset[0];
	for (int k = 0; k < n; k++) {
		const ButtonGlyph* g = p[k].glyph;
		// (ButtonRender: its bottom a pixel above the baseline, centered a quarter of its height down)
		float by = (float)(int)((float)g->h / 4.0f) + kButtonOffset[1];
		Tex3DS_SubTexture sub = {
			.width = (u16)g->w, .height = (u16)g->h,
			.left = 0, .right = (float)g->w / g->tex.width,
			.top = 1.0f, .bottom = 1.0f - (float)g->h / g->tex.height,
		};
		C2D_Image img = { (C3D_Tex*)&g->tex, &sub };
		C2D_DrawImageAt(img, floorf(x), floorf(y + by) - (float)g->h - 1, DEPTH, NULL, 1.0f, 1.0f);
		if (p[k].icon) {
			x += (float)g->w + kIconOffset[0];
			animDrawFrame(icons, 0, frames[k], x, y + kIconOffset[1], DEPTH, false);
			x += (float)icons->frames[frames[k]].rectW;
		} else {
			x += (float)g->w + kTextOffset[0];
			if (f) {
				fontDraw(f, texts[k], x, y + 1 + kTextOffset[1], 1, C2D_Color32(0, 0, 0, 255), outline, DEPTH);
				fontDraw(f, texts[k], x, y + kTextOffset[1], 1, C2D_Color32(255, 255, 255, 255), outline, DEPTH);
				x += fontMeasureWidth(f, texts[k]);
			}
		}
		x += kButtonOffset[0];
	}
}

static void drawPromptRow(const Prompt* p, int n, const char* textFont, u32 outline)
{
	drawPromptRowAt(p, n, textFont, outline, false);
}

// With `accept` Accept (A, the OK icon), then with `cancel` Cancel (B, the Back icon)
static void drawPrompts(bool accept, bool cancel)
{
	Prompt p[2];
	int n = 0;
	if (accept)
		p[n++] = (Prompt){ &gButtonA, "OkWhite", NULL };
	if (cancel)
		p[n++] = (Prompt){ &gButtonB, "BackWhite", NULL };
	drawPromptRow(p, n, NULL, 0);
}

// Accept, and with `cancel` Cancel
static void drawButtonPrompts(bool cancel) { drawPrompts(true, cancel); }

// ---- The title screen (MainMenu.StateTitleScreen) ----

#define PRESS_START_OUTLINE C2D_Color32(91, 53, 140, 255)
#define ANY_BUTTON (KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_ZL | KEY_ZR | KEY_START | KEY_SELECT)

// ParisMath.SnapToFraction(v, 32)
static float snap32(double v) { return (float)(floor(v * 32.0 + 0.5) / 32.0); }

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

// (the 3DS's title, everything on its screen and unscaled: the logo, its banner and the prompt 32 px left (the logo ran
// 28 px off the right edge); the legal lines in a box the screen's width less 4 px a side, the copyright's second and
// third lines one paragraph wrapped evenly, the last line's lowest pixels 4 px above the bottom: tools/mock_screens.py
// title_fit)
#define TITLE_LOGO_SHIFT   (-32.0f)
#define TITLE_LEGAL_MARGIN 4.0f
#define WRAP_MAX_WORDS     64

// The words of one paragraph (UTF-8) in as few lines no wider than `width` as fit, the longest line as short as can
// be: appended to out, a '\n' before each but the first one out gets. False if a word alone is too wide.
static bool balancedWrap(const GameFont* f, const char* text, float width, char* out, size_t max)
{
	char buf[512];
	snprintf(buf, sizeof(buf), "%s", text);
	const char* words[WRAP_MAX_WORDS];
	int n = 0;
	for (char* p = strtok(buf, " "); p && n < WRAP_MAX_WORDS; p = strtok(NULL, " "))
		words[n++] = p;
	if (n == 0)
		return true;
	// w[i][j]: words i to j - 1 as one line
	static float w[WRAP_MAX_WORDS + 1][WRAP_MAX_WORDS + 1];
	static float best[WRAP_MAX_WORDS + 1][WRAP_MAX_WORDS + 1]; // best[i][k]: the shortest longest line, words i on in k
	static int brk[WRAP_MAX_WORDS + 1][WRAP_MAX_WORDS + 1];    // (and the first line's end)
	char line[512];
	for (int i = 0; i < n; i++) {
		line[0] = 0;
		for (int j = i + 1; j <= n; j++) {
			size_t len = strlen(line);
			snprintf(line + len, sizeof(line) - len, "%s%s", j > i + 1 ? " " : "", words[j - 1]);
			w[i][j] = fontMeasureWidth(f, line);
		}
	}
	for (int k = 1; k <= n; k++)
		for (int i = 0; i < n; i++) {
			best[i][k] = INFINITY;
			brk[i][k] = n;
			if (k == 1) {
				if (w[i][n] <= width)
					best[i][k] = w[i][n];
				continue;
			}
			for (int j = i + 1; j <= n - k + 1 && w[i][j] <= width; j++) {
				float m = fmaxf(w[i][j], best[j][k - 1]);
				if (m < best[i][k]) {
					best[i][k] = m;
					brk[i][k] = j;
				}
			}
		}
	int lines = 1;
	while (lines <= n && best[0][lines] == INFINITY)
		lines++;
	if (lines > n)
		return false;
	for (int i = 0, k = lines; k > 0; k--) {
		int j = brk[i][k];
		for (int q = i; q < j; q++) {
			size_t len = strlen(out);
			const char* sep = q > i ? " " : len ? "\n" : ""; // (a space within a line, a line break before one)
			snprintf(out + len, max - len, "%s%s", sep, words[q]);
		}
		i = j;
	}
	return true;
}

// The port's version (the Makefile's VERSION: build_cia.sh's too)
#ifndef TMN_VERSION
#define TMN_VERSION "1.0.0"
#endif

// MainMenu's VersionNumber (its StringValue VERSION_TEXT: the game's assembly version; here the port's), grey in the
// top right corner of the title and the main menu: pinned to the 3DS screen's corner as the other corner pieces are
static void showVersionNumber(FeMenu* m)
{
	int v = find(m, "VersionNumber", -1);
	if (v < 0)
		return;
	snprintf(m->ctl[v].text, sizeof(m->ctl[v].text), "%s", TMN_VERSION);
	m->ctl[v].dx = (float)(SCREEN_W - HUD_W) / 2;
	m->ctl[v].dy = -(float)(SCREEN_H - HUD_H) / 2;
	m->floatText = true;
}

// true: a button was pressed (the press start), false: the app is closing
enum { TITLE_CLOSING, TITLE_PRESSED, TITLE_IDLE };

// The title screen: TITLE_PRESSED (to the main menu), TITLE_IDLE (left alone 30 s: to the logo screen) or
// TITLE_CLOSING (the app is closing)
static int runTitle(C3D_RenderTarget* top, bool fromMenu)
{
	bottomPictureDone(); // (the screen before's picture gone: the title's own drawn once its menu's in)
	achievementsSetEnabled(true);
	achievementsUpdateCompleteCast();
	FeMenu* m = menuOpen("MainMenu", "TitleScreen,VersionNumber"); // (the title covers the main menu's other parts)
	gMenus[0] = m;
	if (!m)
		return aptMainLoop() ? TITLE_PRESSED : TITLE_CLOSING;
	showVersionNumber(m);
	int title = find(m, "TitleScreen", -1), banner = find(m, "StartBanner", -1), label = find(m, "PressAnyButton", -1);
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	// (the 3DS's title layout: see TITLE_LOGO_SHIFT)
	int logo = find(m, "TitleLogo", -1), legal = find(m, "LegalLines", -1);
	if (logo >= 0)
		m->ctl[logo].dx = TITLE_LOGO_SHIFT;
	if (banner >= 0)
		m->ctl[banner].dx = TITLE_LOGO_SHIFT;
	if (label >= 0)
		m->ctl[label].dx = TITLE_LOGO_SHIFT;
	const GameFont* legalFont = legal >= 0 ? font(m->menu.controls[legal].font) : NULL;
	if (legalFont && m->ctl[legal].dialog) {
		Dialog* g = m->ctl[legal].dialog;
		const MenuControlData* d = &m->menu.controls[legal];
		float width = (float)SCREEN_W - 2 * TITLE_LEGAL_MARGIN;
		char text[512], paragraph[512], wrapped[600] = "";
		snprintf(text, sizeof(text), "%s", str("mnuTitleLegal"));
		char* second = strchr(text, '\n');
		char* third = second ? strchr(second + 1, '\n') : NULL;
		if (third)
			*third = ' '; // (the copyright's second and third lines: one paragraph)
		bool ok = true;
		for (char* p = text; p && ok;) {
			char* nl = strchr(p, '\n');
			snprintf(paragraph, sizeof(paragraph), "%.*s", nl ? (int)(nl - p) : (int)strlen(p), p);
			ok = balancedWrap(legalFont, paragraph, width, wrapped, sizeof(wrapped));
			p = nl ? nl + 1 : NULL;
		}
		if (ok) {
			int lines = 1;
			for (const char* q = wrapped; *q; q++)
				lines += *q == '\n';
			g->boxW = width;
			g->boxH = g->textOffsetY * 2 + g->lineOffsetY * (float)lines;
			setDialogText(m, legal, wrapped);
			m->ctl[legal].dx = TITLE_LEGAL_MARGIN - (ox + d->x);
			float last = oy + d->y + g->textOffsetY + g->lineOffsetY * (float)(lines - 1); // (its last baseline)
			m->ctl[legal].dy = ((float)SCREEN_H - TITLE_LEGAL_MARGIN - 3) - last;
		}
	}
	int result = TITLE_CLOSING;
	bool playedVO = false;
	float timer = 0, leaveTimer = 0;
	int titleVO = audioFind("VO\\TitleScreen");
	// MainMenu's states here: StateFadeToSection coming in from the main menu (its fade in, the title shown, its prompt
	// as the blink left it: hidden) or going to it (the prompt blinking out as it fades out); StateTitleScreen
	enum { TS_FADE_IN, TS_TITLE, TS_FADE_OUT } state = TS_TITLE;
	if (fromMenu) {
		state = TS_FADE_IN;
		if (label >= 0)
			m->ctl[label].visible = false;
		if (banner >= 0)
			m->ctl[banner].visible = false;
	} else { // (the context's start: MainMenu.Reset's SetState(TitleScreen), its constructor's StopMusic())
		audioStopMusic(0.2f);
		ctxStartFromGame(top); // (from the game's loop (its pause menu's quit): that switch's last update to finish)
	}
	{ // (the bottom screen: the title's picture, grey, the screen black now: not its logo, its prompt or the legal
	  // lines)
		int hide[4] = { logo, banner, label, legal };
		bool was[4] = { false, false, false, false };
		for (int i = 0; i < 4; i++)
			if (hide[i] >= 0) {
				was[i] = m->ctl[hide[i]].visible;
				m->ctl[hide[i]].visible = false;
			}
		menuBottomPicture(m, "TitleScreen", true);
		for (int i = 0; i < 4; i++)
			if (hide[i] >= 0)
				m->ctl[hide[i]].visible = was[i];
	}
	bool continuing = fromMenu; // (the main menu's update going on here: the title's parts' tick, the frame)
	while (aptMainLoop()) {
		bool ticked = true;
		u32 down = 0;
		if (!continuing) {
			hidScanInput();
			testScreen("title");
			ticked = ctxTick();
			down = ticked ? hidKeysDown() : 0;
		}
		continuing = false;
		bool toMenu = false;
		if (ticked && state == TS_FADE_IN && gContextFade.state == FADER_FADED_IN) {
			// (StateFadeToSection, faded in: ChangeState(TitleScreen), its constructor: the prompt shown, the music
			// stopped (StopMusic(): 0.2 s), its line to come)
			state = TS_TITLE;
			if (label >= 0)
				m->ctl[label].visible = true;
			if (banner >= 0)
				m->ctl[banner].visible = true;
			timer = 0;
			audioStopMusic(0.2f);
			playedVO = false;
		} else if (ticked && state == TS_TITLE) {
			// (StateTitleScreen.Tick)
			if (!playedVO) {
				if (titleVO >= 0)
					audioPlay(titleVO, -1);
				playedVO = true;
			}
			float a = snap32(clampd(cos((double)(timer * 4.0f)) * 0.5 + 0.6000000238418579, 0.0, 1.0));
			float a2 = snap32(clampd(cos((double)(timer * 2.0f)) * 0.30000001192092896 + 0.6000000238418579, 0.6000000238418579, 1.0));
			if (label >= 0) {
				m->ctl[label].textColor = withAlpha(m->ctl[label].textColor | 0xFF000000, a);
				m->ctl[label].outlineColor = withAlpha(PRESS_START_OUTLINE, a);
			}
			if (banner >= 0)
				m->ctl[banner].color = withAlpha(C2D_Color32(255, 255, 255, 255), a2);
			timer += FRAME_TIME;
			if (down & ANY_BUTTON) { // (any time it ticks: the context's fade in too)
				if (label >= 0) {
					m->ctl[label].textColor |= 0xFF000000;
					m->ctl[label].outlineColor |= 0xFF000000;
				}
				if (banner >= 0)
					m->ctl[banner].color = C2D_Color32(255, 255, 255, 255);
				playSound("Menus\\MainMenu_Confirm");
				if (titleVO >= 0)
					audioStop(titleVO, true); // (cut off at once, not left to finish its line)
				playSound("VO\\TitlePressStart");
				state = TS_FADE_OUT;
				contextFadeOut(0.5f, kCtxBlack); // (StateFadeToSection: RequestFadeOut(0.5), the music left on)
				leaveTimer = 0;
			} else if (timer >= 30) { // (SwitchToContext(the logo screen, 1 s, black))
				ctxSwitch(1, true);
			}
		} else if (ticked && state == TS_FADE_OUT) {
			// (StateFadeToSection: the prompt blinking out while the screen fades; faded out, the main menu's parts shown
			// instead, RequestFadeIn(0.5): runMainMenu's from here)
			leaveTimer += FRAME_TIME;
			bool vis = fmod((double)leaveTimer, 0.048) < 0.024000000208616257 && leaveTimer < 0.24f;
			if (label >= 0)
				m->ctl[label].visible = vis;
			if (banner >= 0)
				m->ctl[banner].visible = vis;
			if (gContextFade.state == FADER_FADED_OUT) {
				contextFadeIn(0.5f);
				toMenu = true;
			}
		}
		if (toMenu) { // (this update goes on in runMainMenu: its parts' tick, the frame)
			result = TITLE_PRESSED;
			break;
		}
		if (ticked)
			menuTick(m, FRAME_TIME);
		ctxAudioTick();
		frameBegin(top);
		if (title >= 0)
			menuDraw(m, ox, oy);
		frameEndCtx();
		if (gCtx.switched) {
			result = TITLE_IDLE;
			break;
		}
	}
	ctxEnd();
	bottomPictureDone(); // (black again: the main menu's own next, or the logos and the video)
	gMenus[0] = NULL;
	menuClose(m);
	freeUnusedSets();
	return result;
}

// ---- The main menu's colors and the difficulty names (the main menu itself: after the pause menu, with the
// options it shares with it) ----

#define MENU_TEXT_SELECTED   C2D_Color32(255, 251, 63, 255)  // GameColors.TextSelected (and GetMenuSelectionColor's)
#define MENU_TEXT_DESELECTED C2D_Color32(255, 255, 255, 255) // GameColors.TextDeselected

static const char* const kDifficultyIds[3] = { "mnuEasy", "mnuNormal", "mnuHard" }; // (DifficultyItems)

// MainMenuStates the port has: the main menu, the difficulty select (Arcade's Start Game's) and the options; survival's
// list (SurvivalGame) and its crystal collection (CrystalCollection)
enum { MAIN_MENU_MAIN, MAIN_MENU_DIFFICULTY, MAIN_MENU_OPTIONS, MAIN_MENU_START_GAME, MAIN_MENU_RESET_GAME,
       MAIN_MENU_ACHIEVEMENTS, MAIN_MENU_SURVIVAL, MAIN_MENU_CRYSTALS,
       MAIN_MENU_TITLE }; // (StateFadeToSection's to the title: runTitle's)

static int runMainMenu(C3D_RenderTarget* top, int* difficulty, int state, bool fromTitle);
static void mainMenuReset(void);
// (frontend_survival.inl's: the crystal collection over the main menu, the dimension skip)
static bool crystalsOpen(void);
static bool crystalsTick(float dt, u32 down);
static void crystalsDraw(void);
static void crystalsClose(void);
static void crystalsBottomPicture(void);
static void crystalsPreload(void);
static void crystalsFreePreload(void);
static int  runDimensionSkip(C3D_RenderTarget* top, int maxLevel, int* level);
static bool survDimensionSkipOpen(const FeChar* ch);
static bool gMainMenuStoryNew; // (story mode picked: a new story, else Continue)
static void drawMenuItem(const char* text, float x, float y, int alignment, bool selected);

// ---- The multiplayer dash (frontend_party.inl) ----

static void dashLoad(bool preload);
static void dashFree(void);
static bool dashThere(void);
static void dashShow(bool visible, bool canCreate, int difficulty);
static bool dashHasFocus(void);
static void dashLeaving(void);
static bool dashTick(u32 down, bool active);
static void dashDraw(void);
static void partyName(const char* in, char* out, size_t size);
static void drawButtonText(const ButtonGlyph* g, const char* text, float x, float y, int alignment, u32 outline);

// ---- The character select (CharacterSelect: the player's CharacterSelectionPanel, panel 0; in a party, the host's panel
// 0 and the guest's panel 1) ----

enum { PANEL_PRESS_TO_JOIN, PANEL_SELECT_CHARACTER, PANEL_SELECT_PALETTE, PANEL_WAIT_SPAWN, PANEL_READY };
enum { INTRO_NOT_STARTED, INTRO_FLASH_WHITE, INTRO_SELECT_HERO, INTRO_FADE_OUT_SELECT_HERO, INTRO_ANIMATE_PANELS, INTRO_DONE };

typedef struct {
	int  state;
	int  pressToJoin, group, ok, arrow, portrait, palette, paletteArrows, statsBg, lock, powerLevel, powerValue;
	int  name, onlineName, statText[3], stars[3][3];
	int  current;        // CurrentSelection
	int  currentPalette; // CurrentPalette
	int  selected;       // GamePlayerInfo.SelectedCharacter (-1: none)
	int  index;
	bool remote;         // the other 3DS's player's
} Panel;

static const u32 kSelectHeroText[3] = { 0xFFFFFFFF, 0xFF9EFDFF, 0xFF40FBFF }; // (ABGR: C2D_Color32's)
static const u32 kSelectHeroInner[3] = { 0xFFFFFFFF, 0xFF828282, 0xFF000000 };

// CharacterSelect.ApplySelectHeroColor
static void applySelectHeroColor(FeCtl* c, int step)
{
	c->alpha = 1;
	c->textColor = kSelectHeroText[step];
	c->textColor2 = C2D_Color32(255, 255, 255, 255);
	c->innerColor = kSelectHeroInner[step];
	c->outerColor = C2D_Color32(255, 255, 255, 255);
}

static const FeChar* charAt(int i) { return &gChars[(i % gCharCount + gCharCount) % gCharCount]; }

const char* frontendHeroAnimProject(int hero) { return gCharCount ? charAt(hero)->animProject : ""; }

// The front end hero whose animation folder an animation set's in (anim/Players/<folder>/...; -1: none)
static int heroOfAnimSet(const char* animSet)
{
	const char* p = animSet ? strstr(animSet, "Players/") : NULL;
	if (!p)
		return -1;
	p += 8;
	size_t n = strcspn(p, "/");
	for (int i = 0; i < gCharCount; i++)
		if (strlen(gChars[i].animProject) == n && !strncmp(gChars[i].animProject, p, n))
			return i;
	return -1;
}

int frontendHeroOfAnimSet(const char* animSet) { return heroOfAnimSet(animSet); }
int frontendHeroCount(void) { return gCharCount; }
const char* frontendHeroInternalName(int hero) { return hero >= 0 && hero < gCharCount ? gChars[hero].internalName : ""; }

// HeroInfo.GetSurvivalPowerLevel: the power levels its crystals reach
static int survPowerLevel(int crystalTotal)
{
	int level = 0;
	for (int i = 0; i < gSurvPowerCount && crystalTotal >= gSurvPower[i].crystals; i++)
		level = i + 1;
	return level;
}

// SurvivalPowerLevelList.GetCrystalRequirement
static int survRequirement(int level)
{
	if (gSurvPowerCount <= 0)
		return 0;
	return gSurvPower[level < gSurvPowerCount - 1 ? (level < 0 ? 0 : level) : gSurvPowerCount - 1].crystals;
}

// SaveGame.GetSurvivalPowerLevelStrictRequirements: the crystals within the level and the level's own requirement;
// false at the last level
static bool survStrict(int level, int total, int* need, int* have)
{
	int base = level > 0 ? survRequirement(level - 1) : 0;
	*need = survRequirement(level) - base;
	*have = total - base;
	return level < gSurvPowerCount;
}

// CharacterInfo.IsValidPalette: a survival palette's crystals (a dimension pair's both, or the power level unlocking it)
static bool validPaletteIn(const SaveGame* s, const FeChar* ch, int id)
{
	if (id == 0)
		return true;
	const uint8_t* c = NULL; // (its crystals: none, a hero the save hasn't (not added to it: another 3DS's copy too))
	for (int h = 0; h < s->heroCount && !c; h++)
		if (!strncmp(s->heroes[h].name, ch->internalName, SAVE_NAME_LEN - 1))
			c = s->survivalCrystals[h];
	static const uint8_t none[SAVE_SURVIVAL_DIMENSIONS] = { 0 };
	if (!c)
		c = none;
	for (int k = 0; k < 3; k++)
		if (id == ch->survivalPalettes[k])
			return c[k * 2] > 0 && c[k * 2 + 1] > 0;
	for (int k = 3; k < 5; k++)
		if (id == ch->survivalPalettes[k]) {
			int total = 0;
			for (int d = 0; d < SAVE_SURVIVAL_DIMENSIONS; d++)
				total += c[d];
			for (int i = 0; i < gSurvPowerCount; i++)
				if (gSurvPower[i].type == SURV_UNLOCK_PALETTE && gSurvPower[i].amount == k + 1)
					return total >= gSurvPower[i].crystals;
			return false;
		}
	return true;
}

static bool validPalette(const FeChar* ch, int id) { return validPaletteIn(saveGet(), ch, id); }

// HeroInfo.Lockstate: the save's, else (a hero it hasn't set) SaveGame.ResetHeroProgression's: locked with an unlock
// condition
static int heroLock(const FeChar* ch)
{
	const SaveGame* s = saveGet();
	for (int h = 0; h < s->heroCount; h++)
		if (!strcmp(s->heroes[h].name, ch->internalName) && s->heroes[h].lockState != HERO_LOCK_DEFAULT)
			return s->heroes[h].lockState;
	return ch->unlockCondition[0] ? HERO_LOCKED : HERO_UNLOCKED;
}

static void setHeroLock(const FeChar* ch, int lock)
{
	SaveHero* h = saveHero(saveGet(), ch->internalName);
	if (h)
		h->lockState = (uint8_t)lock;
}

// CharacterManager.CheckNewUnlocks: a locked hero without a condition unlocked, one whose stage is completed just
// unlocked; whether one is just unlocked (in memory: saved with the save's next write)
static bool checkNewUnlocks(void)
{
	bool result = false;
	SaveGame* s = saveGet();
	for (int i = 0; i < gCharCount; i++) {
		const FeChar* ch = &gChars[i];
		int lock = heroLock(ch);
		if (lock == HERO_JUST_UNLOCKED) {
			result = true;
		} else if (lock == HERO_LOCKED && !ch->unlockCondition[0]) {
			setHeroLock(ch, HERO_UNLOCKED);
		} else if (lock == HERO_LOCKED && !strncmp(ch->unlockCondition, "Stage", 5)) {
			const SaveLevelInfo* l = saveLevelInfo(s, ch->unlockCondition); // (IsLevelCompleted)
			if (l && l->completionCount > 0) {
				setHeroLock(ch, HERO_JUST_UNLOCKED);
				result = true;
			}
		}
	}
	return result;
}

// The hero the other member of the party's picked (-1: none, or no party)
static int heroTaken(void)
{
	return partyCount() == 2 ? partyMember(1 - partyLocal())->selected : -1;
}

// CharacterManager.GetNextAvailableCharacterIndex (dir 1) / GetPreviousAvailableCharacterIndex (-1): from the one after
// (before) start, the first not locked or picked by another player (the DLCs' characters are there); 0 for none
static int availableCharacter(int start, int dir)
{
	int n = gCharCount;
	if (n <= 0)
		return 0;
	int num = dir > 0 ? (start + 1) % n : start - 1 < 0 ? n - 1 : start - 1, first = num;
	do {
		if (heroLock(&gChars[num]) != HERO_LOCKED && num != heroTaken())
			return num;
		num = dir > 0 ? (num + 1) % n : num - 1 < 0 ? n - 1 : num - 1;
	} while (num != first);
	return 0;
}

uint32_t frontendHeroesOpenIn(const SaveGame* s)
{
	uint32_t open = 0;
	for (int i = 0; i < gCharCount && i < 32; i++) {
		const FeChar* ch = &gChars[i];
		int lock = ch->unlockCondition[0] ? HERO_LOCKED : HERO_UNLOCKED;
		for (int h = 0; h < s->heroCount; h++)
			if (!strcmp(s->heroes[h].name, ch->internalName) && s->heroes[h].lockState != HERO_LOCK_DEFAULT)
				lock = s->heroes[h].lockState;
		// (CheckNewUnlocks as it'd leave it: locked without a condition, or with its stage completed, unlocked)
		if (lock == HERO_LOCKED && !ch->unlockCondition[0])
			lock = HERO_UNLOCKED;
		else if (lock == HERO_LOCKED && !strncmp(ch->unlockCondition, "Stage", 5)) {
			const SaveLevelInfo* l = saveLevelInfo((SaveGame*)s, ch->unlockCondition);
			if (l && l->completionCount > 0)
				lock = HERO_JUST_UNLOCKED;
		}
		if (lock != HERO_LOCKED)
			open |= 1u << i;
	}
	return open;
}

uint32_t frontendHeroPalettesOpenIn(const SaveGame* s, int hero)
{
	if (hero < 0 || hero >= gCharCount)
		return 1;
	uint32_t open = 0;
	for (int id = 0; id < 32; id++)
		if (validPaletteIn(s, &gChars[hero], id))
			open |= 1u << id;
	return open;
}

uint32_t frontendHeroesOpen(void)
{
	checkNewUnlocks(); // (StateSelectCharacter's constructor: CharacterManager.CheckNewUnlocks(Save))
	return frontendHeroesOpenIn(saveGet());
}

uint32_t frontendHeroPalettesOpen(int hero) { return frontendHeroPalettesOpenIn(saveGet(), hero); }

void frontendOwnControls(PlayerControls* out)
{
	PlayerControls c = { gGrabEscapeMash, gAutoBackAttack, gSprintOnAnalogFlickOverride > 0, gForceClassicPalette };
	const SaveGame* s = saveGet();
	c.heroesOpen = frontendHeroesOpenIn(s);
	for (int i = 0; i < PLAYER_PICK_HEROES && i < gCharCount; i++)
		c.heroPalettes[i] = frontendHeroPalettesOpenIn(s, i);
	*out = c;
}

// The character select's game mode: story's (the heroes' power levels shown), else arcade's
static bool gSelectStory;
static bool gSelectSurvival; // (GameMode Survival: the panels' crystal power level)
static bool gSelectParty;    // (a party can be made and joined: arcade's and story mode's)

// CharacterSelectionPanel.UpdateCharacterSelection (the menu's mode)
static void panelUpdateSelection(FeMenu* m, Panel* p)
{
	const FeChar* ch = charAt(p->current);
	FeCtl* c = m->ctl;
	snprintf(c[p->name].text, sizeof(c[0].text), "%s", ch->fullName);
	c[p->name].textColor = ch->menuColor;
	if (p->powerLevel >= 0)
		c[p->powerLevel].visible = false;
	if (p->powerValue >= 0)
		c[p->powerValue].visible = false;
	int shield = p->powerLevel >= 0 ? m->menu.controls[p->powerLevel].parent : -1; // (_powerLevel.Parent.Visible)
	if ((gSelectStory || gSelectSurvival) && p->powerLevel >= 0 && p->powerValue >= 0 && shield >= 0 && c[shield].visible) {
		// UpdatePowerLevel (story): the shield in the character's color, the hero's power level its number's frame;
		// (survival) the crystal, the hero's survival power level
		c[p->powerLevel].visible = true;
		ctlPlay(&c[p->powerLevel], gSelectSurvival ? "Crystalshadow" : "Shieldshadow");
		c[p->powerLevel].color = ch->menuColor;
		c[p->powerValue].visible = true;
		// (the other 3DS's player's panel: its own save's hero, once the party's brought it)
		size_t otherSize = 0;
		void* other = p->remote && (gSelectStory || gSelectSurvival) ? (void*)partyOtherSave(&otherSize) : NULL;
		SaveGame* whose = other && otherSize == sizeof(SaveGame) ? (SaveGame*)other : saveGet();
		const SaveHero* hero = saveHero(whose, ch->internalName);
		int level = gSelectSurvival ? survPowerLevel(saveHeroCrystalTotal(whose, ch->internalName))
		                            : hero ? hero->powerLevel : 0;
		if (c[p->powerValue].set >= 0) {
			animatorSetFrame(&c[p->powerValue].anim, level);
			c[p->powerValue].anim.paused = true;
		}
	}
	if (p->lock >= 0)
		c[p->lock].visible = false; // (UpdateLock: every character unlocked)
	char path[96];
	snprintf(path, sizeof(path), "anim/Menu/CharacterSelect/%s/%s.anm", ch->internalName, ch->internalName);
	int row = p->selected >= 0 ? p->currentPalette : 1; // (_playerInfo.SelectedPalette)
	if (c[p->portrait].set < 0 || strcmp(gSets[c[p->portrait].set].path, path) != 0) {
		ctlSetSet(&c[p->portrait], path, row);
		ctlSetSet(&c[p->palette], path, row);
	}
	c[p->statsBg].color = ch->menuColor;
	for (int s = 0; s < 3; s++) {
		c[p->stars[s][0]].color = ch->starA;
		c[p->stars[s][1]].color = ch->starB;
		for (int k = 0; k < 3; k++)
			c[p->stars[s][k]].visible = ch->stats[s] > k;
	}
}

// CharacterSelectionPanel.UpdatePaletteSelection
static void panelUpdatePalette(FeMenu* m, Panel* p)
{
	FeCtl* c = m->ctl;
	if (c[p->portrait].set >= 0) {
		ctlSetSet(&c[p->portrait], gSets[c[p->portrait].set].path, p->currentPalette);
		ctlSetSet(&c[p->palette], gSets[c[p->portrait].set].path, p->currentPalette);
	}
}

static void panelSetCurrent(FeMenu* m, Panel* p, int i)
{
	p->current = (i % gCharCount + gCharCount) % gCharCount;
	panelUpdateSelection(m, p);
}

static void panelChangeState(FeMenu* m, Panel* p, int state)
{
	int previous = p->state;
	p->state = state;
	FeCtl* c = m->ctl;
	const FeChar* ch = charAt(p->current);
	char name[48];
	switch (state) {
	case PANEL_PRESS_TO_JOIN:
		c[p->pressToJoin].visible = p->remote; // (the party's free place: "Waiting for players")
		c[p->group].visible = false;
		c[p->ok].visible = false;
		p->selected = -1;
		p->currentPalette = 1;
		break;
	case PANEL_SELECT_CHARACTER:
		checkNewUnlocks();
		c[p->pressToJoin].visible = false;
		c[p->group].visible = true;
		ctlPlay(&c[p->portrait], ch->internalName);
		c[p->ok].visible = false;
		c[p->arrow].visible = true;
		c[p->palette].visible = false;
		c[p->paletteArrows].visible = false;
		if (previous != PANEL_READY && previous != PANEL_SELECT_PALETTE && !p->remote) // (the first one free after its index)
			panelSetCurrent(m, p, availableCharacter(p->index - 1, 1));
		break;
	case PANEL_SELECT_PALETTE:
		c[p->ok].visible = false;
		c[p->arrow].visible = false;
		c[p->palette].visible = !gForceClassicPalette; // (not shown with the Force classic palette option)
		c[p->paletteArrows].visible = !gForceClassicPalette;
		if (previous == PANEL_SELECT_CHARACTER) {
			playSound(ch->selectSound);
			snprintf(name, sizeof(name), "%sflash", ch->internalName);
			ctlPlay(&c[p->portrait], name);
			animatorReplay(&c[p->portrait].anim); // (Animator.Reset: its animation from the start)
		}
		break;
	case PANEL_READY:
		c[p->pressToJoin].visible = false;
		c[p->group].visible = true;
		if (previous == PANEL_SELECT_PALETTE) {
			playSound("Menus\\CharacterSelection_Confirm");
			snprintf(name, sizeof(name), "%sflash", ch->internalName);
			ctlPlay(&c[p->portrait], name);
			animatorReplay(&c[p->portrait].anim);
		}
		c[p->ok].visible = true;
		c[p->arrow].visible = false;
		c[p->palette].visible = false;
		c[p->paletteArrows].visible = false;
		break;
	}
}

// CharacterInfo.ApplyNextValidPalette / ApplyPrevValidPalette on the portrait's texture row
static int nextPalette(const FeChar* ch, int id, int rows, int dir)
{
	int min = rows > 0 ? 1 : 0, max = rows > 0 ? rows - 1 : 0;
	for (int guard = 0; guard < 64; guard++) {
		if (dir > 0) {
			id = id + 1 > max ? 0 : id + 1; // (out of range: 0)
			if (id == 0)
				return min;
		} else {
			id = id > min ? id - 1 : max;
			if (id == min)
				return id;
		}
		if (validPalette(ch, id))
			return id;
	}
	return id;
}

// CharacterSelectionPanel's tick for the player's panel (the menu's mode)
static void panelTick(FeMenu* m, Panel* p, u32 down, bool inputEnabled)
{
	const FeChar* ch = charAt(p->current);
	switch (p->state) {
	case PANEL_SELECT_CHARACTER:
		if (p->selected >= 0) {
			panelChangeState(m, p, PANEL_SELECT_PALETTE);
			break;
		}
		if (!inputEnabled)
			break;
		if (down & KEY_UP) {
			panelSetCurrent(m, p, availableCharacter(p->current, -1));
			playSound("Menus\\CharacterSelection_Move");
		} else if (down & KEY_DOWN) {
			panelSetCurrent(m, p, availableCharacter(p->current, 1));
			playSound("Menus\\CharacterSelection_Move");
		} else if ((down & KEY_A) && p->current != heroTaken()) {
			panelChangeState(m, p, PANEL_SELECT_PALETTE);
			p->selected = p->current; // (ConfirmCharacter(index, 1))
			p->currentPalette = 1;
			panelUpdatePalette(m, p);
		}
		break;
	case PANEL_SELECT_PALETTE:
		if (p->selected < 0) {
			panelChangeState(m, p, PANEL_SELECT_CHARACTER);
			break;
		}
		if (!inputEnabled)
			break;
		if (down & (KEY_RIGHT | KEY_LEFT)) {
			p->currentPalette = nextPalette(ch, p->currentPalette, paletteRows(&m->ctl[p->portrait]), (down & KEY_RIGHT) ? 1 : -1);
			panelUpdatePalette(m, p);
			playSound("Menus\\CharacterSelection_Move");
		}
		if ((down & KEY_A) || gForceClassicPalette) { // (ConfirmPalette; StartGame: at once with the classic one forced)
			panelChangeState(m, p, PANEL_READY);
		}
		if (down & KEY_B) // (CancelCharacter)
			p->selected = -1;
		break;
	case PANEL_READY:
		if (p->selected < 0) {
			panelChangeState(m, p, PANEL_SELECT_CHARACTER);
			break;
		}
		if (inputEnabled && (down & KEY_B)) {
			if (gForceClassicPalette) { // (back to the characters: CancelCharacter)
				panelChangeState(m, p, PANEL_SELECT_CHARACTER);
				p->selected = -1;
			} else {
				panelChangeState(m, p, PANEL_SELECT_PALETTE); // (CancelPalette)
			}
		}
		break;
	}
}

// The other 3DS's player's panel, from its party's news (CharacterSelectionContainer.ReadContextMessage, then the
// states' ticks). `denied`: a hero its pick of which doesn't count (the host's own, picked first).
static void panelTickRemote(FeMenu* m, Panel* p, const PartyMember* o, int denied)
{
	if (!o->here) {
		if (p->state != PANEL_PRESS_TO_JOIN)
			panelChangeState(m, p, PANEL_PRESS_TO_JOIN);
		return;
	}
	int hero = o->hero >= 0 && o->hero < gCharCount ? o->hero : 0;
	int selected = o->selected == denied || o->selected >= gCharCount ? -1 : o->selected;
	if (p->state == PANEL_PRESS_TO_JOIN) {
		panelSetCurrent(m, p, hero);
		panelChangeState(m, p, PANEL_SELECT_CHARACTER);
		panelSetCurrent(m, p, hero); // (the group's shown now)
	} else if (p->current != hero) {
		panelSetCurrent(m, p, hero);
	}
	p->selected = selected;
	int palette = gForceClassicPalette || o->palette < 1 || selected < 0 ? 1 : o->palette;
	if (p->currentPalette != palette) {
		p->currentPalette = palette;
		panelUpdatePalette(m, p);
	}
	if (p->state == PANEL_SELECT_CHARACTER) {
		if (selected >= 0)
			panelChangeState(m, p, PANEL_SELECT_PALETTE);
	} else if (selected < 0) {
		panelChangeState(m, p, PANEL_SELECT_CHARACTER);
	} else if (p->state == PANEL_SELECT_PALETTE && o->ready) {
		panelChangeState(m, p, PANEL_READY);
	} else if (p->state == PANEL_READY && !o->ready) {
		panelChangeState(m, p, PANEL_SELECT_PALETTE);
	}
}

static void panelFind(FeMenu* m, Panel* p, int index)
{
	char name[16];
	p->index = index;
	p->remote = false;
	snprintf(name, sizeof(name), "Panel%d", index);
	int panel = find(m, name, -1);
	p->pressToJoin = find(m, "PressToJoin", panel);
	p->group = find(m, "CharacterSelectGroup", panel);
	snprintf(name, sizeof(name), "Ok%d", index);
	p->ok = find(m, name, -1);
	p->arrow = find(m, "ArrowUp", p->group);
	p->portrait = find(m, "Portrait", p->group);
	p->palette = find(m, "Palette", p->group);
	p->paletteArrows = find(m, "PaletteArrows", p->group);
	p->statsBg = find(m, "StatsBG", p->group);
	p->lock = find(m, "Lock", p->group);
	p->powerLevel = find(m, "PowerLevel", p->group);
	p->powerValue = find(m, "PowerValue", p->group);
	p->name = find(m, "CharacterName", p->group);
	p->onlineName = find(m, "OnlineName", p->group);
	static const char* const kStats[3] = { "Range", "Speed", "Throw" };
	for (int s = 0; s < 3; s++) {
		p->statText[s] = find(m, kStats[s], p->group);
		for (int k = 0; k < 3; k++) {
			snprintf(name, sizeof(name), "Star%d", k);
			p->stars[s][k] = find(m, name, p->statText[s]);
		}
	}
}

static bool panelValid(const Panel* p)
{
	return p->pressToJoin >= 0 && p->group >= 0 && p->ok >= 0 && p->arrow >= 0 && p->portrait >= 0 && p->palette >= 0 &&
	       p->paletteArrows >= 0 && p->statsBg >= 0 && p->name >= 0 && p->stars[2][2] >= 0;
}

// The panels on the 3DS's screen: the player's alone in its middle, or a party's two side by side
#define PANEL_APART    120.0f
#define PANEL_NAMES_UP 7.0f
static void panelLayout(FeMenu* m, const Panel* panels, int count)
{
	for (int k = 0; k < MAX_PANELS; k++) {
		char name[16];
		snprintf(name, sizeof(name), "Panel%d", k);
		int root = find(m, name, -1);
		if (root >= 0)
			m->ctl[root].visible = k < count;
		if (k < 2) {
			m->shiftRoot[k] = k < count ? root : -1;
			m->shiftOk[k] = k < count ? panels[k].ok : -1;
		}
	}
	// (the game's screen middle less the first panel's, 62, and its height's: its name at 12 down to its frame's bottom at
	// 204. Two: both as high as that, PANEL_APART from each other; the game has the second one 67 to the right and 20 lower,
	// its names under it: too high for the 3DS's screen, so it's brought up beside the first, its names over it alike)
	m->shiftX[0] = 240.0f - 62.0f - (count == 2 ? PANEL_APART / 2 : 0);
	m->shiftY[0] = m->shiftY[1] = 135.0f - (12.0f + 204.0f) / 2.0f;
	m->shiftX[1] = m->shiftX[0] + PANEL_APART - 67.0f;
	m->shiftY[1] -= 20.0f;
	// (two: all their names PANEL_NAMES_UP, clear of the arrow bouncing over the hero)
	const float up = count == 2 ? PANEL_NAMES_UP : 0;
	const int pairs[2][2] = { { panels[0].name, panels[1].name }, { panels[0].onlineName, panels[1].onlineName } };
	for (int k = 0; k < 2; k++)
		if (pairs[k][0] >= 0 && pairs[k][1] >= 0) {
			const MenuControlData *a = &m->menu.controls[pairs[k][0]], *b = &m->menu.controls[pairs[k][1]];
			m->ctl[pairs[k][1]].dx = a->x + 67 - b->x;
			m->ctl[pairs[k][1]].dy = a->y + 20 - b->y - up;
			m->ctl[pairs[k][0]].dy = -up;
		}
}

// A panel's player moved to another (a guest whose party's gone: the first panel's again), nothing played again
static void panelMove(FeMenu* m, Panel* from, Panel* to)
{
	FeCtl* c = m->ctl;
	int state = from->state, selected = from->selected, palette = from->currentPalette;
	to->remote = false;
	to->state = state;
	to->selected = selected;
	to->currentPalette = palette;
	c[to->pressToJoin].visible = false;
	c[to->group].visible = true;
	c[to->ok].visible = state == PANEL_READY;
	c[to->arrow].visible = state == PANEL_SELECT_CHARACTER;
	c[to->palette].visible = c[to->paletteArrows].visible = state == PANEL_SELECT_PALETTE && !gForceClassicPalette;
	panelSetCurrent(m, to, from->current);
	panelUpdatePalette(m, to);
	ctlPlay(&c[to->portrait], charAt(to->current)->internalName);
}

// The game a party starts: every player's hero and palette, as both 3DSes have them (the arcade's from its first stage)
// (story mode: the other 3DS's save, as the party brought it: its player's PlayerInfo.Save here)
static SaveGame gPartyOtherSave;

static void partyToGame(GameCoop* g)
{
	const PartyGame* p = partyGame();
	memset(g, 0, sizeof(*g));
	size_t n = 0;
	const void* other = partyMode() != PARTY_ARCADE ? partyOtherSave(&n) : NULL;
	if (other && n == sizeof(gPartyOtherSave)) {
		memcpy(&gPartyOtherSave, other, n);
		g->saves[p->local ? 0 : 1] = &gPartyOtherSave;
	}
	g->players = PARTY_MAX;
	g->local = p->local;
	g->stage = p->joining ? p->stage : 1; // (joining the host's game as it goes: its stage)
	g->joining = p->joining;
	g->joinSession = p->session;
	g->mapVisits = p->mapVisits;
	g->difficulty = p->difficulty;
	g->disableShake = p->disableShake;
	g->seed = p->seed;
	g->storyNew = p->storyNew;
	g->skipToLevel = p->skipToLevel;
	g->survivalIntro = p->survivalIntro;
	g->link = netlinkLinkFor(NET_MAGIC);
	for (int k = 0; k < PARTY_MAX; k++) {
		snprintf(g->animProject[k], sizeof(g->animProject[k]), "%s", charAt(p->hero[k])->animProject);
		g->palette[k] = gForceClassicPalette ? 1 : p->palette[k]; // (how this 3DS draws them: its own option)
		g->selectedPalette[k] = (uint8_t)p->palette[k];
		g->controls[k] = p->controls[k];
	}
}

// (survival, the party's host back from the dimension skip (its level picked): the party's run started from that level,
// the other 3DS's answer waited for, the screens black meanwhile. 1 started, 0 the other 3DS gone, -1 the app closing)
static int partyStartAfterSkip(C3D_RenderTarget* top, int level)
{
	partySetSurvivalStart(level, !gameSurvivalSeenIntro());
	consoleClear();
	printf("Starting...\n");
	while (aptMainLoop()) {
		hidScanInput();
		partyUpdate();
		if (partyStarted())
			return 1;
		if (partyState() != PARTY_ONLINE || partyCount() < 2)
			return 0;
		if (!partyStarting()) // (again till it's answered: the saves may still be on their way)
			partyStart(!frontendShakingEnabled());
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C2D_SceneBegin(top);
		C3D_FrameEnd(0);
	}
	return -1;
}

// A party joined whose game's going (partyJoinedGame): no character select, the player's hero picked in the game
// (CharacterSelectionPanel's game mode), as the game's own joining has it. This 3DS's ready said and the host's start
// waited for, the screens black meanwhile; B leaves. 4 the start's come (out's coop), 3 the host's game over meanwhile
// (its character select next, as a party's), 0 the party gone or left (the main menu, the dash saying why), -1 the app
// closing.
static int runJoinWait(C3D_RenderTarget* top, FrontendChoice* out)
{
	consoleClear();
	printf("Joining...\n");
	audioStopMusic(0.5f);
	playlogNote("party: joining the game as it goes (its hero picked in it)");
	PlayerControls own;
	frontendOwnControls(&own);
	int result = -1;
	while (aptMainLoop()) {
		hidScanInput();
		testScreen("joinwait");
		partySetOwn(0, -1, 1, true, &own); // (ready, no hero)
		partyUpdate();
		if (partyStarted()) {
			result = partyGame()->joining ? 4 : 0;
			if (!result) // (a start of a new game: one with this 3DS's hero picked, not this one's)
				partyLeave();
			break;
		}
		if (partyState() == PARTY_OFFLINE) {
			result = 0;
			break;
		}
		// (the host's game over, or not joinable any more for now (a story stage's end, the host on its way to the map):
		// the party's character select, where the host's party comes to, or its game's joined again)
		if (partyState() == PARTY_ONLINE && !partyJoinedGame()) {
			result = 3;
			break;
		}
		if (hidKeysDown() & KEY_B) {
			partyLeave();
			result = 0;
			break;
		}
		audioTick(FRAME_TIME);
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C2D_SceneBegin(top);
		C3D_FrameEnd(0);
	}
	consoleClear();
	if (result == 4) {
		out->coop = true;
		partyToGame(&gPartyCoop);
	}
	return result;
}

// 1: started (out filled), 0: cancelled (back to the title), 3: joined a party (its host's character select next), 4: the
// party's game started (out's coop), -1: the app is closing
static int runCharacterSelect(C3D_RenderTarget* top, FrontendChoice* out)
{
	const bool party = gSelectParty && dashThere();
	bool online = party && partyState() == PARTY_ONLINE;
	int me = online ? partyLocal() : 0; // (this 3DS's player's panel)
	if (party && (!online || partyIsHost())) { // (the party's mode: the host's, this character select's)
		partySetMode(gSelectSurvival ? PARTY_SURVIVAL : gSelectStory ? PARTY_STORY : PARTY_ARCADE);
		partySetStoryNew(gSelectStory && out->storyNew);
	}
	// (story mode, survival: this 3DS's save, for the other 3DS's player's PlayerInfo.Save there: survival's crystals are
	// its heroes')
	if (party && (gSelectStory || gSelectSurvival))
		partySetSave(saveGet(), sizeof(SaveGame));
	if (party && partyJoinedGame()) // (a game going: joined as it goes, its hero picked in it)
		return runJoinWait(top, out);
	if (online)
		out->difficulty = partyDifficulty();
	dashShow(party, true, out->difficulty);
	FeMenu* m = menuOpen("CharacterSelect", NULL);
	gMenus[0] = m;
	if (!m)
		return aptMainLoop() ? 0 : -1;
	Panel panels[MAX_PANELS];
	for (int i = 0; i < MAX_PANELS; i++)
		panelFind(m, &panels[i], i);
	Panel* p = &panels[me];
	if (!panelValid(&panels[0]) || !panelValid(&panels[1])) {
		gMenus[0] = NULL;
		menuClose(m);
		return 0;
	}
	int introGroup = find(m, "Intro", -1), panelAnim = find(m, "PanelAnim", -1), selectHero = find(m, "SelectHero", -1);
	int bg = find(m, "CharacterSelectBackground", -1), findPlayers = find(m, "ButtonFindPlayers", -1);
	int newHero = find(m, "NewHeroPopup", -1), waiting = find(m, "WaitingForPlayers", -1);
	(void)introGroup;
	FeCtl* c = m->ctl;
	// CharacterSelect.Init and Reset
	audioPlayMusic("MISC_Character_Select_Loop", "MISC_Character_Select_Intro", true, false, 1);
	if (newHero >= 0)
		c[newHero].visible = false;
	if (waiting >= 0)
		c[waiting].visible = false;
	if (findPlayers >= 0)
		c[findPlayers].visible = false; // (Find Players: not on the 3DS, where the dash's Join Friends (Y) finds parties)
	c[panelAnim].visible = false;
	c[selectHero].visible = false;
	c[bg].visible = false;
	ctlPlay(&c[bg], "Playerpanelsempty"); // (SetMaxPlayerAllowed(6))
	for (int i = 0; i < MAX_PANELS; i++) {
		Panel* q = &panels[i];
		if (!panelValid(q))
			continue;
		c[q->ok].visible = false;
		c[q->group].visible = false;
		c[q->lock].visible = false;
		c[q->pressToJoin].visible = false; // (no one else can join on this 3DS: no "press start to join")
		if (q->onlineName >= 0)
			c[q->onlineName].visible = false;
		q->state = PANEL_PRESS_TO_JOIN;
		q->selected = -1;
		q->current = 0;
		q->currentPalette = 1;
		if (q->pressToJoin >= 0) // (a party's free place's)
			setDialogText(m, q->pressToJoin, str("mnuWaitingForPlayers"));
	}
	// (a 3DS has one player: only its panel, moved to the middle of the screen, or a party's two; the other panels gone)
	m->clipA = bg;
	m->clipB = panelAnim;
	panelLayout(m, panels, online ? 2 : 1);
	// (the player who pressed at the title, or joined: its panel's, picking a character from its first one)
	p->current = 0;
	panelChangeState(m, p, PANEL_SELECT_CHARACTER);
	Panel* o = &panels[1 - me]; // (the other 3DS's player's)
	o->remote = true;
	panelChangeState(m, o, PANEL_PRESS_TO_JOIN);
	if (selectHero >= 0)
		snprintf(c[selectHero].text, sizeof(c[0].text), "%s", str("mnuSelectCharacter"));

	int intro = INTRO_NOT_STARTED, heroStep = 0, result = -1;
	float timer = 0;
	int leaveResult = 0;
	bool toDimensionSkip = false;
	ctxStartFromGame(top); // (from the world map: its switch's last update still to finish)
	menuBottomPicture(m, "Background", false); // (its backdrop alone: not the intro's panels or title in it)
	while (aptMainLoop()) {
		hidScanInput();
		testScreen("charselect");
		bool ticked = ctxTick();
		u32 down = ticked && !gCtx.switching ? hidKeysDown() : 0;
		// (StateFadeToSection, faded out: the dimension skip's parts shown, RequestFadeIn(0.5): runDimensionSkip's from
		// here, this update's rest too)
		if (ticked && toDimensionSkip && gContextFade.state == FADER_FADED_OUT) {
			contextFadeIn(0.5f);
			result = 2;
			break;
		}
		// CharacterSelect.UpdateIntro (StateIntro)
		switch (ticked ? intro : -1) {
		case INTRO_NOT_STARTED:
			intro++;
			timer = 0.06f;
			break;
		case INTRO_FLASH_WHITE:
			timer -= FRAME_TIME;
			if (timer < 0) {
				intro++;
				heroStep = 0;
				applySelectHeroColor(&c[selectHero], 0);
				c[selectHero].visible = true;
				timer = 0.06f;
				playSound("VO\\Leo\\CharacterSelect");
			}
			break;
		case INTRO_SELECT_HERO:
			timer -= FRAME_TIME;
			if (timer < 0) {
				heroStep++;
				if (heroStep >= 3) {
					intro++;
					heroStep = 0;
					timer = 1.5f;
				} else {
					applySelectHeroColor(&c[selectHero], heroStep);
					timer = 0.06f;
				}
			}
			break;
		case INTRO_FADE_OUT_SELECT_HERO:
			timer -= FRAME_TIME;
			if (timer < 0) {
				heroStep++;
				if (heroStep >= 5) {
					c[selectHero].visible = false;
					c[panelAnim].visible = true;
					ctlPlay(&c[panelAnim], "Panelsappear");
					animatorReplay(&c[panelAnim].anim);
					intro++;
					heroStep = 0;
				} else {
					c[selectHero].alpha = 1.0f - (float)(heroStep + 1) / 5.0f;
				}
				timer = 0.06f;
			}
			break;
		case INTRO_ANIMATE_PANELS:
			if (c[panelAnim].anim.finished) {
				c[panelAnim].visible = false;
				intro++;
				c[bg].visible = true;
			}
			break;
		}
		// (MenuBase.Tick: the state's tick (the intro, above), the menu's, then its accept and cancel (CharacterSelect.Accept /
		// Cancel); then CharacterSelect's panels)
		if (ticked)
			menuTick(m, FRAME_TIME);
		bool dashFocus = party && dashHasFocus();
		bool inputEnabled = ticked && intro == INTRO_DONE && !gCtx.switching && !toDimensionSkip && !dashFocus &&
		                    !(party && partyStarting());
		// (CharacterSelect.Accept: the host's, everyone in the party ready (GameInfo.EveryoneReady). The host alone in it:
		// its game starts as a solo one's, the party left open, a player joining it later as it goes (the pause's Party
		// Up's))
		bool hostAlone = online && partyIsHost() && partyCount() == 1;
		// (CharacterSelect.Tick's Find Players button (LB) isn't on the 3DS: the dash's Join Friends (Y) finds parties)
		if (inputEnabled && online && !hostAlone && (down & KEY_A) && p->state == PANEL_READY) {
			if (partyIsHost() && partyCount() == 2 && o->state == PANEL_READY && partyMember(1)->ready) {
				if (gSelectSurvival && survDimensionSkipOpen(charAt(p->selected))) {
					// (survival: the host's hero's crystals open the dimension skip (NetworkedHostPlayer's save): the
					// host picks the level there, the party's game starts after it (frontendRun); the guest waits)
					audioPlayMusic("MISC_Turtle_Lair_Loop", "MISC_Turtle_Lair_Intro", true, true, 1);
					playSound("Menus\\MainMenu_Move");
					leaveResult = 2;
					toDimensionSkip = true;
					partyGrace(); // (the other 3DS hears from this one again once the dimension skip's up)
					contextFadeOut(0.5f, kCtxBlack);
				} else {
					if (gSelectSurvival) // (LaunchGame: the host's session's story intro, if not seen yet)
						partySetSurvivalStart(0, !gameSurvivalSeenIntro());
					partyStart(!frontendShakingEnabled());
				}
			}
		} else if (inputEnabled && (down & KEY_A) && p->state == PANEL_READY) { // (everyone ready: Accept)
			if (hostAlone)
				playlogNote("party: the host's game starts alone, the party open to joining");
			if (gSelectSurvival && survDimensionSkipOpen(charAt(p->selected))) {
				// (the hero's crystals open the dimension skip: Show (the Turtle Lair's music, at once), then
				// StateFadeToSection: RequestFadeOut(0.5), the music left on, the panels' input off)
				audioPlayMusic("MISC_Turtle_Lair_Loop", "MISC_Turtle_Lair_Intro", true, true, 1);
				// (StateVisible's constructor: SkipToLevel 1, UpdateLevel: from none, MenuSounds.Select)
				playSound("Menus\\MainMenu_Move");
				leaveResult = 2;
				toDimensionSkip = true;
				contextFadeOut(0.5f, kCtxBlack);
			} else { // (LaunchGame)
				leaveResult = 1;
				ctxSwitch(1, true);
			}
		} else if (inputEnabled && (down & KEY_B) && p->state == PANEL_SELECT_CHARACTER) { // (back to the main menu)
			partyLeave(); // (NetworkManager.Disconnect)
			leaveResult = 0;
			ctxSwitch(1, true);
		} else if (ticked) {
			panelTick(m, p, down, inputEnabled);
		}
		if (party) {
			// (GameContextManager.Tick: the dash after the context; a party joined: to its host's character select)
			bool switching = gCtx.switching || gCtx.switched;
			if (dashTick(down, ticked && !switching) && !switching) {
				leaveResult = 3;
				ctxSwitch(1, true);
				switching = true;
			}
			if (!switching && partyStarted()) { // (LaunchGame, on both 3DSes)
				leaveResult = 4;
				ctxSwitch(1, true);
				dashLeaving();
				switching = true;
			}
			// (a guest here as its host started its game alone (in just as it did): that game's joined as it goes, its hero
			// picked in it, as PacketPrepareJoinGame has it; through this character select's again (runJoinWait))
			if (!switching && online && !partyIsHost() && partyHostJoinable()) {
				partyJoinGoingGame();
				if (partyJoinedGame()) {
					leaveResult = 3;
					ctxSwitch(1, true);
					switching = true;
				}
			}
			if (!switching) {
				// The party made or gone: its two panels, or the player's alone (a guest's player the first panel's again)
				bool in = partyState() == PARTY_ONLINE;
				if (in != online) {
					online = in;
					int seat = online ? partyLocal() : 0;
					if (seat != me) {
						panelMove(m, p, &panels[seat]);
						me = seat;
						p = &panels[me];
						o = &panels[1 - me];
						o->remote = true;
					}
					panelChangeState(m, o, PANEL_PRESS_TO_JOIN);
					panelLayout(m, panels, online ? 2 : 1);
				}
				if (online) {
					const PartyMember* other = partyMember(1 - me);
					// (both picked the same hero at once: the host's counts (ConfirmCharacterSelection), the guest's is undone)
					if (!partyIsHost() && p->selected >= 0 && other->selected == p->selected) {
						p->selected = -1;
						panelChangeState(m, p, PANEL_SELECT_CHARACTER);
					}
					panelTickRemote(m, o, other, partyIsHost() ? p->selected : -1);
					// (story: the other's save just in, its power level the shield's now)
					static bool hadSave;
					bool hasSave = (gSelectStory || gSelectSurvival) && partyOtherSave(NULL) != NULL;
					if (hasSave && !hadSave)
						panelUpdateSelection(m, o);
					hadSave = hasSave;
					// (ValidateCharacterChanges: a hero the other's just picked, left for the next one)
					if (p->state == PANEL_SELECT_CHARACTER && p->current == heroTaken())
						panelSetCurrent(m, p, availableCharacter(p->current, 1));
				}
			}
			if (online)
				for (int k = 0; k < 2; k++) { // (OnlineName: the members' names over their panels)
					if (panels[k].onlineName < 0)
						continue;
					c[panels[k].onlineName].visible = partyMember(k)->here;
					partyName(partyMember(k)->name, c[panels[k].onlineName].text, sizeof(c[0].text));
				}
			else if (p->onlineName >= 0)
				c[p->onlineName].visible = false;
			if (partyState() != PARTY_JOINING && leaveResult != 3) { // (joined: the host's character select picks, not this one)
				PlayerControls own;
				frontendOwnControls(&own);
				partySetOwn(p->current, p->selected, p->selected >= 0 ? p->currentPalette : 1, p->state == PANEL_READY, &own);
			}
		}
		ctxAudioTick();
		float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
		frameBegin(top);
		menuDraw(m, ox, oy);
		if (intro == INTRO_DONE && !dashFocus) // (ButtonDisplay.ActiveButtons: Accept and Cancel from the panels' arrival on)
			drawButtonPrompts(true);
		if (party)
			dashDraw();
		if (intro == INTRO_FLASH_WHITE) // (CharacterSelect.Render: the white flash)
			C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, C2D_Color32(255, 255, 255, 255));
		frameEndCtx();
		if (gCtx.switched) {
			result = leaveResult;
			break;
		}
	}
	ctxEnd();
	bottomPictureDone();
	if (result == 4) {
		out->coop = true;
		partyToGame(&gPartyCoop);
	}
	if (result == 1 || result == 2) // (the host alone, a guest in just as it started: told to wait out its load)
		partyHold();
	dashShow(false, false, 1);
	if (result == 1 || result == 2) {
		const FeChar* ch = charAt(p->selected);
		snprintf(out->animProject, sizeof(out->animProject), "%s", ch->animProject);
		out->palette = p->currentPalette;
	}
	gMenus[0] = NULL;
	menuClose(m);
	freeUnusedSets();
	return result;
}

// ---- Preloading ----

// The story intro, loaded with the menus when there's room for it (frontendTakeIntro hands it over)
static Ending* gIntro;
#define INTRO_NAME        "StoryIntro"
#define INTRO_SONG        "CS_Intro" // (its music action's)
#define INTRO_BANK        "Story"    // (its sounds' bank: game.c's STORY_BANK)
#define INTRO_MIN_FREE_MB 64 // (its pictures take about 46 MB of graphics memory: that and room to spare)

// The app to close during the menus' load (preloadAll): the rest of it given up
static bool gPreloadClosing;

// The system's events answered between the menus' loads, as each frame's aptMainLoop does: the HOME button, the power
// button, the lid closed (the load at the app's start takes seconds on an Old 3DS, the console waiting on an answer
// all that time); false once the app's to close
static bool preloadAnswer(void)
{
	if (!gPreloadClosing && !aptMainLoop())
		gPreloadClosing = true;
	return !gPreloadClosing;
}

// A set and all its sheets now, kept until the menus are done
static void preloadSet(const char* path, int row)
{
	if (!preloadAnswer())
		return;
	int s = loadSet(path, row);
	if (s < 0)
		return;
	animLoadAllSheets(&gSets[s].view);
	gSets[s].pinned = true;
}

// Everything the menus show, loaded behind the black before the title (so nothing loads while they're on screen):
// the title's, the main menu's and the character select's sets with all their sheets, each character's portrait in
// each palette row it can be picked in, the lists' cursor and stripes, the prompts' icons, the fonts; then the story
// intro's pictures, with room enough for them; then the crystal collection's (crystalsPreload). Given up once the app's
// to close (gPreloadClosing).
static void preloadMenus(void)
{
	static const char* const kMenus[][2] = {
		{ "MainMenu", "TitleScreen,Background,Header,MainMenuGroup,DifficultyGroup,OptionsGroup,StartGameGroup,ResetGameGroup,Portrait,VersionNumber" }, // (runTitle's and runMainMenu's)
		{ "CharacterSelect", NULL },
	};
	for (unsigned k = 0; k < sizeof(kMenus) / sizeof(kMenus[0]); k++) {
		if (!preloadAnswer())
			return;
		FeMenu* m = menuOpen(kMenus[k][0], kMenus[k][1]);
		if (!m)
			continue;
		for (int i = 0; i < m->count; i++)
			if (m->ctl[i].set >= 0) {
				animLoadAllSheets(&gSets[m->ctl[i].set].view);
				gSets[m->ctl[i].set].pinned = true;
			}
		menuClose(m);
	}
	for (int i = 0; i < gCharCount; i++) {
		if (!preloadAnswer())
			return;
		char path[96];
		snprintf(path, sizeof(path), "anim/Menu/CharacterSelect/%s/%s.anm", gChars[i].internalName, gChars[i].internalName);
		int s = loadSet(path, 1);
		int rows = s >= 0 ? gSets[s].data.hdr->paletteRows : 0;
		preloadSet(path, 1);
		for (int row = 2; row < rows; row++)
			if (validPalette(&gChars[i], row))
				preloadSet(path, row);
	}
	preloadSet("anim/Menu/Common/Cursor/Cursor.anm", 1);
	preloadSet("anim/Menu/Common/Stripes/Stripes.anm", 1);
	preloadSet("anim/Menu/Common/Icons/Icons.anm", 1);
	static const char* const kFonts[] = { "BigAppleEmboss", "BigAppleOutline", "HamatoYoshiOutline", "NutshellNewsEmboss",
	                                      "NutshellNewsOutline", "AverageJoe" };
	for (unsigned k = 0; k < sizeof(kFonts) / sizeof(kFonts[0]); k++) {
		if (!preloadAnswer())
			return;
		font(kFonts[k]);
	}
	// The menus' music (the main menu's, with its intro, and the character select's) and the story intro's sounds and
	// music (cutscene/StoryIntro.txt's song): all in memory, played from there
	static const char* const kSongs[] = { "MISC_Menu_Loop", "MISC_Character_Select_Loop", INTRO_SONG };
	for (unsigned k = 0; k < sizeof(kSongs) / sizeof(kSongs[0]); k++) {
		if (!preloadAnswer())
			return;
		audioPreloadMusic(kSongs[k]);
	}
	if (!preloadAnswer())
		return;
	audioLoadBank(INTRO_BANK);
	if (!preloadAnswer())
		return;
#ifdef SURVIVAL_TEST
	u32 freeAtIntro = linearSpaceFree();
#endif
	if (!gIntro && linearSpaceFree() >= (u32)INTRO_MIN_FREE_MB * 1024 * 1024) {
		gIntro = endingCreate(INTRO_NAME);
		endingPreload(gIntro);
	}
#ifdef SURVIVAL_TEST
	playlogNote("story intro %s: %.1f MB graphics memory free at its check (%d needed)",
	            gIntro ? "preloaded" : "not preloaded", freeAtIntro / 1048576.0f, INTRO_MIN_FREE_MB);
	u32 freeBefore = linearSpaceFree();
	size_t heapBefore = mallinfo().uordblks;
#endif
	// The multiplayer dash, and the crystal collection's (with survival in the data), after the intro's check: what's left
	// after it
	if (!preloadAnswer())
		return;
	dashLoad(true);
	if (!preloadAnswer())
		return;
	crystalsPreload();
#ifdef SURVIVAL_TEST
	int used = 0;
	for (int s = 0; s < MAX_SETS; s++)
		used += gSets[s].path[0] != 0;
	struct mallinfo mi = mallinfo();
	playlogNote("menus preloaded: %d/%d sets, %.1f MB graphics memory free, heap %.2f MB in use (%s); the crystal "
	            "collection's %.2f MB graphics memory, %.2f MB heap",
	            used, MAX_SETS, linearSpaceFree() / 1048576.0f, mi.uordblks / 1048576.0f,
	            dataIsNew3DS() ? "New 3DS" : "Old 3DS", (freeBefore - linearSpaceFree()) / 1048576.0f,
	            ((double)mi.uordblks - (double)heapBefore) / 1048576.0);
	playlogFlush();
#endif
}

// The menus' load (preloadMenus) behind the black, its textures decoded as the next ones are read; false: the app's to
// close (the load given up)
static bool preloadAll(C3D_RenderTarget* top)
{
	if (!gScreenBlack) { // (the app's start; back from a viewer)
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C3D_FrameEnd(0);
	}
	dataDecodeBegin();
	preloadMenus();
	dataDecodeEnd();
	return !gPreloadClosing;
}

int frontendSelectHero(C3D_RenderTarget* top, FrontendChoice* out)
{
	consoleClear();
	if (!loadFrontendData()) {
		freeFrontendData();
		return aptMainLoop() ? 0 : -1;
	}
	audioInit();
	audioLoadBank("Menu");
	gPlaySoundHook = audioPlayName; // (AnimatedObject2d.ProcessAnimationMessages: the menus' animations' sounds too)
	loadGlyph(&gButtonA, "ButtonA");
	loadGlyph(&gButtonB, "ButtonB");
	gSelectStory = true;
	int r = runCharacterSelect(top, out);
	audioStopMusic(0);
	freeGlyph(&gButtonA);
	freeGlyph(&gButtonB);
	freeAllSets();
	freeFrontendData();
	audioExit();
	return r < 0 ? -1 : r == 1 ? 1 : 0;
}

Ending* frontendTakeIntro(void)
{
	Ending* e = gIntro;
	gIntro = NULL;
	return e;
}

bool frontendRun(C3D_RenderTarget* top, FrontendChoice* out)
{
	consoleClear(); // (the bottom screen: a loading line while the menus load, as a stage's, then empty)
	printf("Loading...\n");
	out->exitGame = false;
	playlogSetContext("menu");
	playlogNewStage();
	static bool versionChecked; // (the app's start: data from another release's data builder can't be played)
	if (!versionChecked) {
		versionChecked = true;
		if (!dataVersionCheck(top)) {
			out->exitGame = true;
			return false;
		}
	}
	if (!loadFrontendData()) {
		freeFrontendData();
		return aptMainLoop();
	}
	setPartyData();
	srand((unsigned)svcGetSystemTick()); // (the portraits' delays)
	audioInit();
	audioLoadBank("Menu");
	gPlaySoundHook = audioPlayName; // (AnimatedObject2d.ProcessAnimationMessages: the menus' animations' sounds too)
	loadGlyph(&gButtonA, "ButtonA");
	loadGlyph(&gButtonB, "ButtonB");
	bool alive = preloadAll(top); // (false: the app's to close, nothing more done but the cleanup)
	// (the app's start: the logos and the opening video before the title, their graphics in with the menus', the video
	// read in behind the logos as far as there's room)
	static bool booted;
	bool boot = !booted;
	booted = true;
	if (alive) {
		logosLoad();
		if (boot)
			videoPreload();
	}
	consoleClear();
	bool ok = false;
	bool resume = out->characterSelect; // (back from the How To Play: its character select, the mode as picked)
	bool toMenu = out->mainMenu;        // (back from the main menu's How To Play: MainMenuSaveState's main menu)
	out->characterSelect = out->mainMenu = out->howToPlay = out->howToPlayToMenu = out->coop = false;
	if (!resume) {
		if (!toMenu)
			out->difficulty = 1;
		out->story = out->storyNew = out->survival = false;
	}
	mainMenuReset();
	bool titleFromMenu = false; // (the main menu's back to it: StateFadeToSection's fade in, the same context)
	for (bool title = !resume && !toMenu; alive;) {
		if (boot) {
			boot = false;
			if (!logosRun(top) || !videoPlayIntro(top))
				break;
		}
		if (title) {
			int t = runTitle(top, titleFromMenu);
			titleFromMenu = false;
			if (t == TITLE_IDLE) { // (the logo screen, then the opening video, then the title again)
				videoPreload();
				if (!logosRun(top) || !videoPlayIntro(top))
					break;
				continue;
			}
			if (t != TITLE_PRESSED)
				break;
			out->difficulty = 1; // (Arcade, Start Game: Normal selected)
		}
		int r = resume ? (out->survival ? 5 : out->story ? 3 : 1)
		               : runMainMenu(top, &out->difficulty, title || toMenu ? MAIN_MENU_MAIN : out->story ? MAIN_MENU_START_GAME : MAIN_MENU_DIFFICULTY, title);
		toMenu = false;
		if (r < 0)
			break;
		if (r == 2) { // (Exit: the app closes)
			out->exitGame = true;
			break;
		}
		if (r == 4) { // (the main menu's How To Play: story mode's, then the main menu again)
			out->story = true;
			out->howToPlay = out->howToPlayToMenu = ok = true;
			break;
		}
		title = r == 0;
		if (title) {
			titleFromMenu = true;
			continue;
		}
		bool joined = r == 6; // (a party joined from the main menu's dash: straight to its host's character select, its
		                      // mode)
		if (joined)
			r = partyIsSurvival() ? 5 : partyIsStory() ? 3 : 1;
		gSelectParty = false;
		if (r == 5 || (resume && out->survival)) { // (survival's Start Game: its character select, then maybe the
			                                       // dimension skip)
			out->survival = true;
			out->story = out->storyNew = false;
			out->skipToLevel = 0;
			resume = false;
			gSelectStory = false;
			gSelectSurvival = true;
			gSelectParty = true; // (survival's too: a party can be made and joined)
			do
				r = runCharacterSelect(top, out);
			while (r == 3 && partyIsSurvival()); // (a survival party joined there: its host's character select)
			gSelectParty = false;
			gSelectSurvival = false;
			if (r < 0)
				break;
			if (r == 3) { // (a party of another mode joined: its character select, its mode)
				out->survival = false;
				out->story = partyIsStory();
				resume = true;
				continue;
			}
			if (r == 4) { // (the party's run, in step)
				ok = true;
				break;
			}
			if (r == 1 || r == 2) {
				// (CharacterSelect.Accept: the dimension skip, the hero's crystals at its power level's: shown in the
				// character select's context, fading to it already)
				if (r == 2) {
					int highest = saveGet()->highestSurvivalLevel;
					int level = 1;
					if (runDimensionSkip(top, highest > 1 ? highest : 1, &level) < 0)
						break;
					out->skipToLevel = level;
					// (the party's host with another in it: its run started now, from that level. Alone in it (or the
					// other 3DS gone meanwhile): the run starts as a solo one's, the party left open to joining it, as
					// CharacterSelect.Accept's host alone)
					if (partyState() == PARTY_ONLINE && partyCount() > 1) {
						int s = partyStartAfterSkip(top, level);
						if (s < 0)
							break;
						if (s > 0) {
							out->coop = true;
							partyToGame(&gPartyCoop);
						} else
							playlogNote("party: the other 3DS gone at the start: the run starts alone, the party open");
					}
				}
				ok = true;
				break;
			}
			toMenu = true; // (cancelled: the main menu)
			out->survival = false;
			continue;
		}
		out->survival = false;
		out->story = r == 3; // (story mode's: a new story, or Continue)
		out->storyNew = out->story && gMainMenuStoryNew && !joined;
		// (MainMenu's difficulty accepted for a new game: the How To Play's context instead of the character select's if
		// the save hasn't had this mode's shown, its flag set then)
		if (!resume && !joined && (!out->story || out->storyNew)) {
			SaveGame* save = saveGet();
			bool seen = out->story ? save->hasSeenHowToPlayStory != 0 : save->hasSeenHowToPlayArcade != 0;
			if (!seen) {
				if (out->story)
					save->hasSeenHowToPlayStory = 1;
				else
					save->hasSeenHowToPlayArcade = 1;
				saveWrite();
				out->howToPlay = ok = true;
				break;
			}
		}
		resume = false;
		// (the character select's cancel: back to the main menu's context, its difficulty list)
		gSelectStory = out->story;
		gSelectParty = true; // (arcade's and story mode's: a party can be made and joined)
		do
			r = runCharacterSelect(top, out);
		while (r == 3 && !partyIsSurvival()); // (a party joined there: its host's character select, the context again)
		gSelectParty = false;
		if (r < 0)
			break;
		if (r == 3) { // (a survival party joined: survival's character select)
			out->survival = true;
			out->story = out->storyNew = false;
			resume = true;
			continue;
		}
		if (r == 1 || r == 4) {
			ok = true;
			break;
		}
	}
	audioStopMusic(0);
	// (no game to play it in, or not yet, or a party's, which has no story intro: its intro, banks and songs with it)
	if (!ok || out->howToPlay || out->coop) {
		audioExit();
		endingDestroy(gIntro);
		gIntro = NULL;
	} // (else the audio goes on into the game, the story intro's bank and song in it: audioInit keeps them)
	videoCancel(); // (a preload left unplayed: the app closing)
	logosFree();
	freeGlyph(&gButtonA);
	freeGlyph(&gButtonB);
	crystalsFreePreload();
	dashFree();
	menuKeptFree();
	freeAllSets();
	freeFrontendData();
	gScreenBlack = false; // (the game's frames from here: black again only at a switch's end)
	return ok;
}

// ---- The game over (GameOverMenu, arcade: Continue, else Game Over) ----

enum { GAME_OVER_CONTINUE, GAME_OVER_GAME_OVER };

static struct {
	int      selection;
	int      cursorSet, stripesSet;
	uint32_t cursorFrame, stripesFrame;
} gContinueList;

// The list's cursor or stripes, `name` in its set
static int loadListAnimNamed(const char* path, const char* name, uint32_t* frame)
{
	int s = loadSet(path, 1);
	int a = s >= 0 ? animFind(&gSets[s].data, name) : -1;
	if (a < 0)
		return -1;
	*frame = gSets[s].data.anims[a].firstFrame;
	animLoadAnimSheets(&gSets[s].view, a);
	return s;
}

// SelectionMenuControl.Render (ContinueMenuSelection: centered, items Offset (0, 24) apart, the "Center" cursor and
// stripes (0, -6) from them, the cursor drawn first in its CursorColor, white), its items TextSelectionItems (upper
// case, outlined black: BigAppleEmboss in TextSelected when selected, else BigAppleOutline in TextDeselected)
static const char* const kContinueIds[2] = { "mnuContinueContinue", "mnuContinueAbandon" }; // (ContinueMenuItems)

static int (*gCoopInput)(u32* down); // (a co-op game's game over menu: frontendSetCoopInput)

static void drawContinueList(FeMenu* m, int i, float x, float y)
{
	(void)m;
	(void)i;
	if (gContinueList.cursorSet >= 0)
		animDrawFrame(&gSets[gContinueList.cursorSet].view, 0, gContinueList.cursorFrame, floorf(x),
		              floorf(y - 6 + 24.0f * (float)gContinueList.selection), DEPTH, false);
	for (int k = 0; k < 2; k++) {
		float iy = y + 24.0f * (float)k;
		bool selected = k == gContinueList.selection;
		if (!selected && gContinueList.stripesSet >= 0)
			animDrawFrame(&gSets[gContinueList.stripesSet].view, 0, gContinueList.stripesFrame, floorf(x), floorf(iy - 6),
			              DEPTH, false);
		const GameFont* f = font(selected ? "BigAppleEmboss" : "BigAppleOutline");
		if (!f)
			continue;
		char buf[64];
		snprintf(buf, sizeof(buf), "%s", str(kContinueIds[k]));
		upper(buf);
		menuDrawTextAligned(f, buf, x, iy, 1, 1, selected ? MENU_TEXT_SELECTED : MENU_TEXT_DESELECTED,
		                    C2D_Color32(0, 0, 0, 255));
	}
}

int frontendGameOver(C3D_RenderTarget* top, int* continuesLeft)
{
	if (!loadFrontendData()) {
		freeFrontendData();
		return aptMainLoop() ? 0 : -1;
	}
	srand((unsigned)svcGetSystemTick()); // (the game over line's pick)
	audioLoadBank("Menu");
	gPlaySoundHook = audioPlayName; // (AnimatedObject2d.ProcessAnimationMessages: the menus' animations' sounds too)
	loadGlyph(&gButtonA, "ButtonA");
	loadGlyph(&gButtonB, "ButtonB");
	int result = -1;
	FeMenu* m = menuOpen("GameOver", NULL);
	gMenus[0] = m;
	if (m) {
		FeCtl* c = m->ctl;
		float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
		m->drawSelection = drawContinueList;
		gContinueList.selection = 0;
		gContinueList.cursorSet = loadListAnimNamed("anim/Menu/Common/Cursor/Cursor.anm", "Center",
		                                            &gContinueList.cursorFrame);
		gContinueList.stripesSet = loadListAnimNamed("anim/Menu/Common/Stripes/Stripes.anm", "Center",
		                                             &gContinueList.stripesFrame);
		// (the corner pieces at the 3DS screen's corners, as the button prompts are)
		int header = find(m, "Header", -1), footer = find(m, "Footer", -1);
		if (header >= 0) {
			c[header].dx = -ox;
			c[header].dy = -oy;
		}
		if (footer >= 0) {
			c[footer].dx = ox;
			c[footer].dy = oy;
		}
		int continueGroup = find(m, "ContinueGroup", -1), gameOverGroup = find(m, "GameOverGroup", -1);
		int remaining = find(m, "RemainingContinues", -1), gameOverList = find(m, "GameOverMenuSelection", -1);
		int title = find(m, "MenuTitle", -1), continueTitle = find(m, "ContinueTitle", -1);
		if (title >= 0)
			snprintf(c[title].text, sizeof(c[0].text), "%s", str("mnuGameOver"));
		if (continueTitle >= 0)
			snprintf(c[continueTitle].text, sizeof(c[0].text), "%s", str("mnuContinueTitle"));
		// (on the 3DS the text is centered on its screen's height: the titles' tops to the continues line's bottom,
		// game y 7 to 223, are 15 + 8 px above the screen's top once centered on the game screen, so all of it 20 px
		// lower: 12 px clear above and below)
		const float textShiftY = 20;
		int continueList = find(m, "ContinueMenuSelection", -1);
		int shifted[4] = { title, continueTitle, remaining, continueList };
		for (int k = 0; k < 4; k++)
			if (shifted[k] >= 0)
				c[shifted[k]].dy = textShiftY;
		// Init: both groups hidden (and the score windows: no leaderboards here); Reset: arcade, the menu's list
		// hidden, Continue with continues left, else Submitting (here straight to Game Over: no leaderboards)
		for (int i = 0; i < m->count; i++)
			if (!strcmp(m->menu.controls[i].type, "NinePatchControl"))
				c[i].visible = false;
		if (gameOverList >= 0)
			c[gameOverList].visible = false;
		int state = *continuesLeft > 0 ? GAME_OVER_CONTINUE : GAME_OVER_GAME_OVER;
		if (continueGroup >= 0)
			c[continueGroup].visible = state == GAME_OVER_CONTINUE;
		if (gameOverGroup >= 0)
			c[gameOverGroup].visible = state == GAME_OVER_GAME_OVER;
		bool playedContinueTrack = false, playedGameOver = false;
		float delayGameOverSound = state == GAME_OVER_GAME_OVER ? 0.5f : 0;
		int leaveResult = 0;
		ctxStartFromGame(top);
		menuBottomPicture(m, "MainMenuBackground", false); // (the bottom screen: its background, grey)
		while (aptMainLoop()) {
			hidScanInput();
			testScreen("gameover");
			u32 coopDown = 0;
			int coopIn = gCoopInput ? gCoopInput(&coopDown) : 1; // (co-op: the host's buttons, once they're in)
			if (coopIn < 0) {
				result = -2;
				break;
			}
			bool ticked = coopIn > 0 && ctxTick();
			u32 down = ticked && !gCtx.switching ? (gCoopInput ? coopDown : hidKeysDown()) : 0;
			if (ticked) {
				// MenuBase.Tick: the state's tick (StateContinue's: its music once), the menu's (its selection moved:
				// MoveUp / MoveDown, wrapping, no sound), then Accept (input from the context's fade in on)
				if (state == GAME_OVER_CONTINUE && !playedContinueTrack) {
					audioPlayMusic("MISC_Continue", "", false, false, 1);
					playedContinueTrack = true;
				}
				menuTick(m, FRAME_TIME);
				if (state == GAME_OVER_CONTINUE) {
					if (down & (KEY_UP | KEY_DOWN))
						gContinueList.selection = (gContinueList.selection + 1) % 2;
					else if (down & KEY_A) {
						if (gContinueList.selection == 0) { // (a continue less, the stage again: SwitchToStage)
							(*continuesLeft)--;
							leaveResult = 1;
							ctxSwitch(1, true);
						} else { // (Submitting, here at once Game Over)
							state = GAME_OVER_GAME_OVER;
							delayGameOverSound = 0.5f;
							if (continueGroup >= 0)
								c[continueGroup].visible = false;
							if (gameOverGroup >= 0)
								c[gameOverGroup].visible = true;
						}
					}
				} else if (down & KEY_A) { // (ExitToArcadeResults: SwitchToContext(the leaderboard, 1 s), here the title)
					leaveResult = 0;
					ctxSwitch(1, true);
				}
				// GameOverMenu.Tick, after its base's: half a second into Game Over, its music and a random hero's line
				if (delayGameOverSound > 0 && !playedGameOver) {
					delayGameOverSound -= FRAME_TIME;
					if (delayGameOverSound <= 0) {
						playedGameOver = true;
						audioPlayMusic("MISC_Game_Over", "", false, false, 1);
						static const char* const kLines[] = { "VO\\Leo\\GameOver", "VO\\Michelangelo\\GameOver",
						                                       "VO\\Raphael\\GameOver", "VO\\Donatello\\GameOver" };
						playSound(kLines[rand() % 4]);
					}
				}
			}
			ctxAudioTick();
			frameBegin(top);
			menuDraw(m, ox, oy);
			if (remaining >= 0 && shown(m, remaining)) { // (FloatTextControl: its format with the value, upper case)
				const MenuControlData* d = &m->menu.controls[remaining];
				const GameFont* f = font(d->font);
				char buf[96], count[16];
				snprintf(count, sizeof(count), "%d", *continuesLeft);
				const char* fmt = str("mnuContinueRemainingContinues");
				const char* at = strstr(fmt, "{0}");
				if (at)
					snprintf(buf, sizeof(buf), "%.*s%s%s", (int)(at - fmt), fmt, count, at + 3);
				else
					snprintf(buf, sizeof(buf), "%s", fmt);
				upper(buf);
				if (f)
					menuDrawTextAligned(f, buf, ox + d->x, oy + d->y + c[remaining].dy, 1, 1, c[remaining].textColor,
					                    c[remaining].outlineColor);
			}
			if (!gCoopInput || partyIsHost()) // (co-op: the host's menu, its prompt; GameOverMenu.Tick: none for the others)
				drawButtonPrompts(false); // (ActiveButtons: Accept)
			frameEndCtx();
			if (gCtx.switched) {
				result = leaveResult;
				break;
			}
		}
		ctxEnd();
		bottomPictureDone();
	}
	gMenus[0] = NULL;
	menuClose(m);
	freeGlyph(&gButtonA);
	freeGlyph(&gButtonB);
	freeAllSets();
	freeFrontendData();
	audioFreeBanks();
	return result;
}

// ---- The game over in story mode (GameOverMenu.Reset outside arcade: GameOver with its list) ----

static const char* const kStoryGameOverIds[4] = { "mnuGameOverRetry", "mnuGameOverGoToMap", "mnuGameOverSelectHero",
                                                  "mnuGameOverQuitToMenu" }; // (GameOverMenuItems)
static struct {
	int      list, selection;
	int      cursorSet, stripesSet;
	uint32_t cursorFrame, stripesFrame;
} gStoryGameOver;

// GameOverMenuSelection: its items Offset (0, 28) apart, the "Right" cursor CursorOffset (200, -6) from the selected
// one (GetMenuSelectionColor) and the "Right" stripes (200, -7) from the others; TextSelectionItems (upper case,
// BigAppleEmboss in TextSelected when selected, else BigAppleOutline in TextDeselected, outlined black)
static void drawStoryGameOverList(FeMenu* m, int i, float x, float y)
{
	(void)m;
	if (i != gStoryGameOver.list)
		return;
	if (gStoryGameOver.cursorSet >= 0)
		animDrawFrameColored(&gSets[gStoryGameOver.cursorSet].view, 0, gStoryGameOver.cursorFrame, floorf(x + 200),
		                     floorf(y - 6 + 28.0f * (float)gStoryGameOver.selection), DEPTH, false, -1, MENU_TEXT_SELECTED);
	for (int k = 0; k < 4; k++) {
		float iy = y + 28.0f * (float)k;
		bool selected = k == gStoryGameOver.selection;
		if (!selected && gStoryGameOver.stripesSet >= 0)
			animDrawFrame(&gSets[gStoryGameOver.stripesSet].view, 0, gStoryGameOver.stripesFrame, floorf(x + 200),
			              floorf(iy - 7), DEPTH, false);
		drawMenuItem(str(kStoryGameOverIds[k]), x, iy, 0, selected);
	}
}

void frontendSetCoopInput(int (*step)(u32* down)) { gCoopInput = step; }

int frontendStoryGameOver(C3D_RenderTarget* top)
{
	if (!loadFrontendData()) {
		freeFrontendData();
		return aptMainLoop() ? 1 : -1;
	}
	srand((unsigned)svcGetSystemTick()); // (the game over line's pick)
	audioLoadBank("Menu");
	gPlaySoundHook = audioPlayName; // (AnimatedObject2d.ProcessAnimationMessages: the menus' animations' sounds too)
	loadGlyph(&gButtonA, "ButtonA");
	loadGlyph(&gButtonB, "ButtonB");
	int result = -1;
	FeMenu* m = menuOpen("GameOver", NULL);
	gMenus[0] = m;
	if (m) {
		FeCtl* c = m->ctl;
		float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
		m->drawSelection = drawStoryGameOverList;
		gStoryGameOver.selection = 0;
		gStoryGameOver.cursorSet = loadListAnimNamed("anim/Menu/Common/Cursor/Cursor.anm", "Right",
		                                             &gStoryGameOver.cursorFrame);
		gStoryGameOver.stripesSet = loadListAnimNamed("anim/Menu/Common/Stripes/Stripes.anm", "Right",
		                                              &gStoryGameOver.stripesFrame);
		int header = find(m, "Header", -1), footer = find(m, "Footer", -1);
		if (header >= 0) {
			c[header].dx = -ox;
			c[header].dy = -oy;
		}
		if (footer >= 0) {
			c[footer].dx = ox;
			c[footer].dy = oy;
		}
		int continueGroup = find(m, "ContinueGroup", -1), gameOverGroup = find(m, "GameOverGroup", -1);
		gStoryGameOver.list = find(m, "GameOverMenuSelection", -1);
		int title = find(m, "MenuTitle", -1);
		if (title >= 0)
			snprintf(c[title].text, sizeof(c[0].text), "%s", str("mnuGameOver"));
		// (the list's right end, its cursor's, at the 3DS screen's right edge: 40 px left of the game screen's place)
		if (gStoryGameOver.list >= 0)
			c[gStoryGameOver.list].dx = ox;
		for (int i = 0; i < m->count; i++)
			if (!strcmp(m->menu.controls[i].type, "NinePatchControl"))
				c[i].visible = false;
		if (continueGroup >= 0)
			c[continueGroup].visible = false;
		if (gameOverGroup >= 0)
			c[gameOverGroup].visible = true;
		bool playedGameOver = false;
		float delayGameOverSound = 0.5f;
		ctxStartFromGame(top);
		menuBottomPicture(m, "MainMenuBackground", false); // (the bottom screen: its background, grey)
		while (aptMainLoop()) {
			hidScanInput();
			testScreen("gameover");
			u32 coopDown = 0;
			int coopIn = gCoopInput ? gCoopInput(&coopDown) : 1; // (co-op: the host's buttons, once they're in)
			if (coopIn < 0) {
				result = -2;
				break;
			}
			bool ticked = coopIn > 0 && ctxTick();
			u32 down = ticked && !gCtx.switching ? (gCoopInput ? coopDown : hidKeysDown()) : 0;
			if (ticked) {
				// MenuBase.Tick: the menu's (its selection moved: MoveUp / MoveDown, wrapping), then Accept
				// (AcceptGameOverSelection: its context, 1 s black); input from the context's fade in on
				menuTick(m, FRAME_TIME);
				if (down & KEY_UP) {
					gStoryGameOver.selection = (gStoryGameOver.selection + 3) % 4;
				} else if (down & KEY_DOWN) {
					gStoryGameOver.selection = (gStoryGameOver.selection + 1) % 4;
				} else if (down & KEY_A) {
					ctxSwitch(1, true);
				}
				// GameOverMenu.Tick, after its base's: half a second into Game Over, its music and a random hero's line
				if (delayGameOverSound > 0 && !playedGameOver) {
					delayGameOverSound -= FRAME_TIME;
					if (delayGameOverSound <= 0) {
						playedGameOver = true;
						audioPlayMusic("MISC_Game_Over", "", false, false, 1);
						static const char* const kLines[] = { "VO\\Leo\\GameOver", "VO\\Michelangelo\\GameOver",
						                                       "VO\\Raphael\\GameOver", "VO\\Donatello\\GameOver" };
						playSound(kLines[rand() % 4]);
					}
				}
			}
			ctxAudioTick();
			frameBegin(top);
			menuDraw(m, ox, oy);
			if (!gCoopInput || partyIsHost()) // (co-op: the host's menu, its prompt; GameOverMenu.Tick: none for the others)
				drawButtonPrompts(false); // (ActiveButtons: Accept)
			frameEndCtx();
			if (gCtx.switched) {
				result = gStoryGameOver.selection;
				break;
			}
		}
		ctxEnd();
		bottomPictureDone();
	}
	gMenus[0] = NULL;
	menuClose(m);
	freeGlyph(&gButtonA);
	freeGlyph(&gButtonB);
	freeAllSets();
	freeFrontendData();
	audioFreeBanks();
	return result;
}

// ---- A hero unlocked (CharacterUnlockMenu: Menu/Project/CharacterUnlocked, Casey's) ----

int frontendCharacterUnlock(C3D_RenderTarget* top)
{
	if (!loadFrontendData()) {
		freeFrontendData();
		return aptMainLoop() ? 0 : -1;
	}
	int result = 0;
	if (!checkNewUnlocks()) {
		freeFrontendData();
		return result;
	}
	audioLoadBank("Menu");
	gPlaySoundHook = audioPlayName; // (AnimatedObject2d.ProcessAnimationMessages: the menus' animations' sounds too)
	loadGlyph(&gButtonA, "ButtonA");
	FeMenu* m = menuOpen("CharacterUnlocked", NULL);
	gMenus[0] = m;
	if (m) {
		float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
		// Reset: the heroes just unlocked unlocked (saved as it's left), its line
		for (int i = 0; i < gCharCount; i++)
			if (heroLock(&gChars[i]) == HERO_JUST_UNLOCKED)
				setHeroLock(&gChars[i], HERO_UNLOCKED);
		for (int i = 0; i < m->count; i++) // (its pictures' sheets in now, behind the black)
			if (m->ctl[i].set >= 0)
				animLoadAnimSheets(&gSets[m->ctl[i].set].view, m->ctl[i].anim.anim);
		playSound("VO\\LevelComplete");
		result = -1;
		// (CharacterUnlockMenu, its own context: DoneLoading's fade in, input from its first tick; Accept (no sound of
		// its own): saved, SwitchToContext(main menu, 1 s, black, the music faded))
		ctxStartFromGame(top);
		menuBottomPicture(m, "Background", false); // (the bottom screen: its background, grey)
		while (aptMainLoop()) {
			hidScanInput();
			testScreen("unlock");
			bool ticked = ctxTick();
			u32 down = ticked && !gCtx.switching ? hidKeysDown() : 0;
			if (down & KEY_A) {
				saveWrite();
				ctxSwitch(1, true);
			}
			if (ticked)
				menuTick(m, FRAME_TIME);
			ctxAudioTick();
			frameBegin(top);
			menuDraw(m, ox, oy);
			drawButtonPrompts(false); // (ActiveButtons: Accept)
			frameEndCtx();
			if (gCtx.switched) {
				result = 0;
				break;
			}
		}
		ctxEnd();
		bottomPictureDone();
	}
	gMenus[0] = NULL;
	menuClose(m);
	freeGlyph(&gButtonA);
	freeAllSets();
	freeFrontendData();
	audioFreeBanks();
	return result;
}

// ---- The pause menu (MainHUD's PauseMenu: one player in arcade) ----

// MainHUD.States: Paused, Options, MovesList, and the return to main menu's Popup
enum { PAUSE_STATE_PAUSED, PAUSE_STATE_OPTIONS, PAUSE_STATE_MOVE_LIST, PAUSE_STATE_POPUP };
// PauseMenuSelection (Leave hidden: one player; ReturnToMap only in story mode), then the port's own: the debug menu
// (only in a make DEBUG_MENU=1 or RECORDER=1 build)
enum { PAUSE_ITEM_RESUME, PAUSE_ITEM_OPTIONS, PAUSE_ITEM_MOVE_LIST, PAUSE_ITEM_MAP, PAUSE_ITEM_RETURN, PAUSE_ITEM_DEBUG,
       PAUSE_ITEM_COUNT };
static const char* const kPauseIds[5] = { "mnuResume", "mnuOptions", "mnuMoveList", "mnuReturnToMap",
                                          "mnuReturnToMainMenu" };
// The items shown, in order (their PAUSE_ITEM_*): how many
static int pauseItems(bool story, int* items)
{
	int n = 0;
	for (int k = 0; k < PAUSE_ITEM_COUNT; k++) {
		if (k == PAUSE_ITEM_MAP && !story)
			continue;
#ifndef DEBUG_MENU
		if (k == PAUSE_ITEM_DEBUG)
			continue;
#endif
		items[n++] = k;
	}
	return n;
}
// Options.SetupOptions, the 3DS's (none of the PC's language, voice-over language, vibration, display filter, window
// mode, resolution, vsync or controls): in order, the track selection (the main menu's only), the volumes, the grab
// escape type, the shaking, the classic palette (the main menu's only), the sprint on analog flick, the automatic back
// attacks and Reset to defaults (a TextSelectionItem, the main menu's only)
enum {
	OPTION_TRACK, OPTION_MASTER, OPTION_MUSIC, OPTION_SOUND, OPTION_VOICE, OPTION_GRAB_ESCAPE, OPTION_SHAKING,
	OPTION_FORCE_PALETTE, OPTION_SPRINT_FLICK, OPTION_AUTO_BACK, OPTION_RESET, OPTION_COUNT
};
static const char* const kOptionIds[OPTION_COUNT] = {
	"optnTrackSelection", "optnMasterVolume", "mnuMusicVolume", "mnuSoundVolume", "mnuVoiceOverVolume",
	"optnGrabEscapeType", "optnShakingEffects", "optnForcePalette", "mnuSprintOnAnalogFlick", "mnuAutoBackAttack",
	"mnuResetToDefaults",
};
#define OPTIONS_SHOWN       6 // (OptionsSelection: MaxShownItems)
#define OPTIONS_OFFSET_LIST 1 // (OffsetList)

// The scheme's items (MenuSchemes.MainMenu's or PauseMenu's), in order
static int optionItems(bool mainMenu, int* out)
{
	int n = 0;
	for (int k = 0; k < OPTION_COUNT; k++)
		if (mainMenu || (k != OPTION_TRACK && k != OPTION_FORCE_PALETTE && k != OPTION_RESET))
			out[n++] = k;
	return n;
}

static bool optionIsVolume(int k) { return k >= OPTION_MASTER && k <= OPTION_VOICE; }

// SelectionMenuControl.UpdateBasePosition (ShowSelection, nothing hidden): the first item shown, the selection kept a
// line from the list's top and bottom
static void optionsUpdateBase(int selection, int* base, int count)
{
	int num = selection > *base ? selection - *base : 0;
	int num3 = count < OPTIONS_OFFSET_LIST ? count : OPTIONS_OFFSET_LIST;
	bool flag = num >= OPTIONS_SHOWN - OPTIONS_OFFSET_LIST;
	if (num < num3 || flag) {
		int num5 = selection + (flag ? OPTIONS_OFFSET_LIST : OPTIONS_SHOWN - OPTIONS_OFFSET_LIST - 1);
		if (num5 > count - 1)
			num5 = count - 1;
		if (num5 < selection)
			num5 = selection;
		int b = num5 - (OPTIONS_SHOWN - 1);
		*base = b < 0 ? 0 : b;
	} else if (selection < *base + OPTIONS_OFFSET_LIST) {
		int b = selection - OPTIONS_OFFSET_LIST;
		*base = b < 0 ? 0 : b;
	}
}
// MovesTypes, in order
static const char* const kMoves[] = {
	"Walk", "Run", "Jump", "SuperJump", "Backflip", "Roundoff", "Attack", "ComboAttack", "BackKick", "Grab",
	"ShoulderThrow", "FlingToss", "FlingSlam", "HeavySwing", "RisingKick", "DiveKick", "ShoulderBash",
	"SomersaultSlice", "FlyingKick", "SlidingKick", "EscapeRoll", "WakeupRoll", "SpecialAttack", "SuperDiveKick",
	"SuperFlyingKick", "Taunt", "RadicalMode", "CheerUp", "Reanimate", "SandwichAttack", "TubularSpin", "HomerunSwing",
};
#define MOVE_COUNT      ((int)(sizeof(kMoves) / sizeof(kMoves[0])))
#define MOVE_LIST_SHOWN 4 // (MoveListSelection.MaxShownItems)
#define PAUSE_LIST_MARGIN 20.0f // (the options' and the move list's left edge on the 3DS screen)
// Story mode's pause on the 3DS's narrower screen (3DS coordinates). The game's: the list centered at x 116, its bars
// from the screen's left edge to 228; the challenges' window at (232, 30), 240x208; the power level under the list.
// Here: the window at the top right below the timer, 20 px narrower (its texts' boxes and its values' column with it)
// and 16 px shorter at the bottom (clear of the button prompts); the list centered on what's left of the screen, its
// bars ending 4 px before the window as the game's do, 3 px above the screen's middle (its first bar just under the
// header's stripe still); the power level centered under it, its icon and band as far from the screen's bottom as the
// game's (above the HUD's challenge popup, which is at the bottom as the game's is, not on it), its title 3 px nearer
// the icon than the game's (2 px clear of the list's last item and of the icon).
#define STORY_WINDOW_X        176.0f
#define STORY_WINDOW_Y        24.0f
#define STORY_WINDOW_NARROWER 20.0f
#define STORY_WINDOW_SHORTER  16.0f
#define STORY_LIST_X          88.0f
#define STORY_LIST_UP         3.0f
#define STORY_POWER_TITLE_DY  3.0f
#define MAX_INLINE      20
#define SETTINGS_PATH   "sdmc:/3ds/TMN3DS/settings.cfg"

// The options' values, as the settings file keeps them: the volumes 0 to 20 in 5% steps; the track 0 original, 1
// remix; the grab escape type 0 mash, 1 hold; the others 0 on, 1 off
static int  gOptions[OPTION_COUNT];
static bool gOptionsLoaded;
static bool gShakingEnabled = true; // (SettingsSaveGame.StaticShakingEnabled)
static bool gOptionsChanged;        // (Options.HaveChanged: saved on leaving the options)

static struct {
	FeMenu*     m;
	FeMenu*     popup;
	int         state;
	int         selection, optionSelection, optionBase, moveSelection;
	int         pauseList, optionsList, moveList;
	int         cursorCenterSet, stripesCenterSet, cursorLeftSet, stripesLeftSet, stripeSet;
	uint32_t    cursorCenter, stripesCenter, cursorLeft, stripesLeft, stripe;
	int         timer, timerText, timerTime, difficulty, difficultyValue, pauseTitle, optionsTitle, moveListTitle;
	int         popupDialog, popupWindow, popupBox;
	// (story mode's: ChallengesOverview, its challenges' texts and values, the secrets' value; PowerLevelBar, its title,
	// its first icon (one player) and that icon's value)
	int         challengesOverview, challengeText[3], challengeValue[3], secretsValue;
	int         powerLevelBar, powerLevelTitle, powerLevel, powerLevelValue;
	float       timerTextX;
	ButtonGlyph window, arrowLeft, arrowRight;
	ButtonGlyph partyY, partyIcon; // (the dash's button over the pause, before the dash is loaded)
	struct { char name[24]; ButtonGlyph g; } inl[MAX_INLINE]; // (the move list's buttons and icons)
	PauseInfo   info;
	bool        open;
	bool        popupAccepted; // (the popup's Accept: it's gone, MainHUD still in StateWaitForPopup under the switch's fade)
	bool        kept;      // (pausePreload's: the menus, their graphics and the frontend data stay loaded until pauseFree)
	bool        keptStory; // (story mode's layout loaded)
} gPause;

// The options' callbacks (MasterVolumeChanged ... AutoBackAttackChanged): the audio's volumes, the track's search
// path, SettingsSaveGame's statics
static void applyGameplayOptions(void);

static void applyOptions(void)
{
	float v[4];
	for (int k = 0; k < 4; k++)
		v[k] = (float)gOptions[OPTION_MASTER + k] * 5.0f / 100.0f;
	audioSetVolumes(v[0], v[1], v[2], v[3]);
	applyGameplayOptions();
}

static void applyGameplayOptions(void)
{
	audioSetRemix(gOptions[OPTION_TRACK] == 1);
	gGrabEscapeMash = gOptions[OPTION_GRAB_ESCAPE] == 0;
	gShakingEnabled = gOptions[OPTION_SHAKING] == 0;
	gForceClassicPalette = gOptions[OPTION_FORCE_PALETTE] == 0;
	gSprintOnAnalogFlickOverride = gOptions[OPTION_SPRINT_FLICK] == 0 ? 1 : 0;
	gAutoBackAttack = gOptions[OPTION_AUTO_BACK] == 0;
}

// The options from the audio's volumes ((int)ceil(volume * 100) / 5) and the settings (the others' defaults: the
// original tracks, mash to escape, shaking on, no classic palette, no sprint on analog flick
// (DefaultSprintOnAnalogFlick), no automatic back attacks (DefaultAutoBackAttack))
static void optionsFromSettings(void)
{
	float v[4];
	audioGetVolumes(&v[0], &v[1], &v[2], &v[3]);
	for (int k = 0; k < 4; k++)
		gOptions[OPTION_MASTER + k] = (int)ceilf(v[k] * 100.0f) / 5;
	gOptions[OPTION_TRACK] = 0;
	gOptions[OPTION_GRAB_ESCAPE] = gGrabEscapeMash ? 0 : 1;
	gOptions[OPTION_SHAKING] = gShakingEnabled ? 0 : 1;
	gOptions[OPTION_FORCE_PALETTE] = gForceClassicPalette ? 0 : 1;
	gOptions[OPTION_SPRINT_FLICK] = gSprintOnAnalogFlickOverride > 0 ? 0 : 1;
	gOptions[OPTION_AUTO_BACK] = gAutoBackAttack ? 0 : 1;
	gOptionsLoaded = true;
}

// The settings file: "master music sound voice shaking", then (newer) "track grab palette sprint autoback"; a file
// with only the first five has the others' defaults
static const int kFileOrder[] = { OPTION_MASTER, OPTION_MUSIC, OPTION_SOUND, OPTION_VOICE, OPTION_SHAKING,
                                  OPTION_TRACK, OPTION_GRAB_ESCAPE, OPTION_FORCE_PALETTE, OPTION_SPRINT_FLICK,
                                  OPTION_AUTO_BACK };
#define FILE_VALUES     ((int)(sizeof(kFileOrder) / sizeof(kFileOrder[0])))
#define FILE_VALUES_OLD 5

void frontendLoadSettings(void)
{
	optionsFromSettings(); // (the defaults, for what the file doesn't have)
	FILE* f = fopen(SETTINGS_PATH, "r");
	int v[FILE_VALUES], n = 0;
	while (f && n < FILE_VALUES && fscanf(f, "%d", &v[n]) == 1)
		n++;
	if (f)
		fclose(f);
	if (n < FILE_VALUES_OLD) { // (no settings saved: the defaults, the volumes as the audio has them)
		applyGameplayOptions();
		return;
	}
	for (int i = 0; i < n; i++) {
		int k = kFileOrder[i], max = optionIsVolume(k) ? 20 : 1;
		gOptions[k] = v[i] < 0 ? 0 : v[i] > max ? max : v[i];
	}
	applyOptions();
}

static void saveSettings(void)
{
	saveIconNotify(); // (RequestSave(SettingsSaveGame): the saving icon)
	FILE* f = fopen(SETTINGS_PATH, "w");
	if (!f)
		return;
	for (int i = 0; i < FILE_VALUES; i++)
		fprintf(f, i + 1 < FILE_VALUES ? "%d " : "%d\n", gOptions[kFileOrder[i]]);
	fclose(f);
}

bool frontendShakingEnabled(void) { return gShakingEnabled; }

// An action's button on the 3DS, its glyph's name (the port's buttons: B jumps, Y attacks, A backflips, X the super
// attack, R taunts, L cheers up and revives (the game pad's bumpers), the d-pad moves; the menus' pages, L and R); NULL
// for another. The game looks actions
// up ignoring case (a text in upper case has them so).
static const char* actionGlyphName(const char* action, size_t n)
{
	static const struct { const char* action; const char* glyph; } kActions[] = {
		{ "PlayerJump", "ButtonB" }, { "PlayerAttack", "ButtonY" }, { "PlayerBackflip", "ButtonA" },
		{ "PlayerSpecialAttack", "ButtonX" }, { "PlayerTaunt", "ButtonRB" }, { "PlayerCheerUpRevive", "ButtonLB" },
		{ "PlayerMoveDigitalLeft", "ButtonArrowLeft" }, { "PlayerMoveDigitalRight", "ButtonArrowRight" },
		{ "PlayerMoveDigitalUp", "ButtonArrowUp" }, { "PlayerMoveDigitalDown", "ButtonArrowDown" },
		{ "PageLeft", "ButtonLB" }, { "PageRight", "ButtonRB" },
	};
	for (unsigned k = 0; k < sizeof(kActions) / sizeof(kActions[0]); k++)
		if (strlen(kActions[k].action) == n && !strncasecmp(action, kActions[k].action, n))
			return kActions[k].glyph;
	return NULL;
}

// An icon code's glyph's name (Menu/Icons/<name>: menu/<name>)
static void iconGlyphName(const char* code, size_t n, char* name, size_t max)
{
	size_t skip = 0;
	for (size_t k = 0; k < n; k++)
		if (code[k] == '/')
			skip = k + 1;
	snprintf(name, max, "%.*s", (int)(n - skip), code + skip);
}

// A glyph of the text's: a button for its action (actionGlyphName's) or an icon
static const ButtonGlyph* inlineGlyph(const char* code, size_t n, bool icon)
{
	char name[24];
	if (icon) {
		iconGlyphName(code, n, name, sizeof(name));
	} else {
		const char* glyph = actionGlyphName(code, n);
		if (!glyph)
			return NULL;
		snprintf(name, sizeof(name), "%s", glyph);
	}
	for (int k = 0; k < MAX_INLINE; k++) {
		if (gPause.inl[k].name[0] && !strcmp(gPause.inl[k].name, name))
			return gPause.inl[k].g.ok ? &gPause.inl[k].g : NULL;
		if (!gPause.inl[k].name[0]) {
			snprintf(gPause.inl[k].name, sizeof(gPause.inl[k].name), "%s", name);
			loadGlyph(&gPause.inl[k].g, name);
			return gPause.inl[k].g.ok ? &gPause.inl[k].g : NULL;
		}
	}
	return NULL;
}

// A part of a glyph's texture (sx, sy, sw, sh) drawn over (dx, dy, dw, dh)
static void drawGlyphRect(const ButtonGlyph* g, float sx, float sy, float sw, float sh, float dx, float dy, float dw,
                          float dh)
{
	if (!g->ok || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
		return;
	Tex3DS_SubTexture sub = {
		.width = (u16)sw, .height = (u16)sh,
		.left = sx / g->tex.width, .right = (sx + sw) / g->tex.width,
		.top = 1.0f - sy / g->tex.height, .bottom = 1.0f - (sy + sh) / g->tex.height,
	};
	C2D_Image img = { (C3D_Tex*)&g->tex, &sub };
	C2D_DrawImageAt(img, dx, dy, DEPTH, NULL, dw / sw, dh / sh);
}

static void drawGlyph(const ButtonGlyph* g, float x, float y)
{
	drawGlyphRect(g, 0, 0, (float)g->w, (float)g->h, floorf(x), floorf(y), (float)g->w, (float)g->h);
}

// A NinePatch (StretchMiddle) of a glyph, its corners left, right, top and bottom px, over (x, y, w, h)
static void drawNinePatchMargins(const ButtonGlyph* g, float l, float r, float t, float b, float x, float y, float w,
                                 float h)
{
	if (!g->ok)
		return;
	float tw = (float)g->w - l - r, th = (float)g->h - t - b, cw = w - l - r, ch = h - t - b;
	float sx[3] = { 0, l, l + tw }, sw[3] = { l, tw, r }, dx[3] = { x, x + l, x + l + cw }, dw[3] = { l, cw, r };
	float sy[3] = { 0, t, t + th }, sh[3] = { t, th, b }, dy[3] = { y, y + t, y + t + ch }, dh[3] = { t, ch, b };
	for (int row = 0; row < 3; row++)
		for (int c = 0; c < 3; c++)
			drawGlyphRect(g, sx[c], sy[row], sw[c], sh[row], dx[c], dy[row], dw[c], dh[row]);
}

// The same, `margin` px corners
static void drawNinePatch(const ButtonGlyph* g, float margin, float x, float y, float w, float h)
{
	drawNinePatchMargins(g, margin, margin, margin, margin, x, y, w, h);
}

// Whether the text at p starts one of GameFont's codes (FindActionCode, FindColorCode, FindIconCode: their lengths'
// checks as theirs)
static bool isCode(const char* p)
{
	size_t len = strlen(p);
	if (p[0] != '[' || !strchr(p, ']'))
		return false;
	if (len > 8 && !strncasecmp(p + 1, "action=", 7))
		return true;
	if (len > 8 && !strncasecmp(p + 1, "color=#", 7))
		return (len > 16 && p[16] == ']') || (len > 14 && p[14] == ']');
	if (len > 8 && !strncasecmp(p + 1, "/color]", 7))
		return true;
	return len > 6 && !strncasecmp(p + 1, "icon=", 5);
}

// GameFont.Render with its codes: [action=X] (the action's button, centered on the 'A's height), [icon=X] (the
// icon, the same a pixel higher), [color=#RRGGBB] (the text's color from there; [/color]: back to `color`)
static void drawRichText(const GameFont* f, const char* text, float x, float y, u32 color, u32 outline)
{
	int ah = fontGlyphHeight(f, 'A');
	u32 current = color;
	char run[256];
	size_t rn = 0;
	for (const char* p = text;; p++) {
		bool code = *p && isCode(p);
		if (*p && !code) {
			if (rn + 2 < sizeof(run))
				run[rn++] = *p;
			continue;
		}
		if (rn) { // (the text so far, and the spacing after its last letter as the text goes on)
			run[rn] = 0;
			fontDraw(f, run, x, y, 1, current, outline, DEPTH);
			run[rn] = 'X';
			run[rn + 1] = 0;
			x += fontMeasureWidth(f, run) - fontMeasureWidth(f, "X");
			rn = 0;
		}
		if (!*p)
			break;
		const char* end = strchr(p, ']');
		if (!strncasecmp(p + 1, "action=", 7) || !strncasecmp(p + 1, "icon=", 5)) {
			bool icon = !strncasecmp(p + 1, "icon=", 5);
			const char* name = p + (icon ? 6 : 8);
			const ButtonGlyph* g = inlineGlyph(name, (size_t)(end - name), icon);
			if (g) {
				drawGlyph(g, x, y - (float)g->h - (float)(int)((float)(ah - g->h) / 2.0f) - (icon ? 1 : 0));
				x += (float)g->w;
			}
		} else if (!strncasecmp(p + 1, "/color]", 7)) {
			current = color;
		} else { // (#AARRGGBB or #RRGGBB)
			bool argb = end - p == 16;
			char hex[9];
			snprintf(hex, sizeof(hex), "%.*s", argb ? 8 : 6, p + 8);
			unsigned long v = strtoul(hex, NULL, 16);
			current = C2D_Color32((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF, argb ? (u8)(v >> 24) : (u8)(current >> 24));
		}
		p = end;
	}
}

// TextSelectionItem.Render (upper case, outlined black: BigAppleEmboss in TextSelected when selected, else
// BigAppleOutline in TextDeselected)
static void drawMenuItemFonts(const char* text, float x, float y, int alignment, bool selected, const char* selectedFont,
                              const char* unselectedFont)
{
	const GameFont* f = font(selected ? selectedFont : unselectedFont);
	if (!f)
		return;
	char buf[96];
	snprintf(buf, sizeof(buf), "%s", text);
	upper(buf);
	menuDrawTextAligned(f, buf, x, y, alignment, 1, selected ? MENU_TEXT_SELECTED : MENU_TEXT_DESELECTED,
	                    C2D_Color32(0, 0, 0, 255));
}

static void drawMenuItem(const char* text, float x, float y, int alignment, bool selected)
{
	const GameFont* f = font(selected ? "BigAppleEmboss" : "BigAppleOutline");
	if (!f)
		return;
	char buf[96];
	snprintf(buf, sizeof(buf), "%s", text);
	upper(buf);
	menuDrawTextAligned(f, buf, x, y, alignment, 1, selected ? MENU_TEXT_SELECTED : MENU_TEXT_DESELECTED,
	                    C2D_Color32(0, 0, 0, 255));
}

// TimeSpan.FromSeconds (to the millisecond) formatted mm:ss.ff, or hh:mm:ss.ff from an hour
static bool timeText(float seconds, char* out, size_t max)
{
	long long ms = (long long)((double)seconds * 1000.0 + 0.5);
	int h = (int)(ms / 3600000), mi = (int)(ms / 60000 % 60), s = (int)(ms / 1000 % 60), ff = (int)(ms / 10 % 100);
	if (h > 0)
		snprintf(out, max, "%02d:%02d:%02d.%02d", h % 24, mi, s, ff);
	else
		snprintf(out, max, "%02d:%02d.%02d", mi, s, ff);
	return h > 0;
}

// OptionsSelection (the pause menu's and the main menu's): the "Left" cursor (-42, -6) and stripes (-42, -7), the
// six items from the base shown, each option's value centered 340 px right of its name, the selected one's between
// its arrows (4 px clear of it, a pixel above the baseline); Reset to defaults a name alone
// OptionSelectionItem.GetOptionValue: option k's value v as shown (its case as the strings have it)
static void optionValueText(int k, int v, char* out, size_t size)
{
	if (optionIsVolume(k))
		snprintf(out, size, "%d", v * 5);
	else if (k == OPTION_TRACK)
		snprintf(out, size, "%s", str(v == 0 ? "optnTrackOriginal" : "optnTrackRemix"));
	else if (k == OPTION_GRAB_ESCAPE)
		snprintf(out, size, "%s", str(v == 0 ? "optnMashButton" : "optnHoldButton"));
	else
		snprintf(out, size, "%s", str(v == 0 ? "mnuOn" : "mnuOff"));
}

// The values' column: the game's, 340 px right of the names, would put the wider values (Mash Button) and their
// arrows past the 3DS screen's right edge; here moved left just enough for the widest value the list can show, between
// its arrows, to end the list's margin clear of the edge (the same column for every item and both menus)
static float optionsValueColumn(float x, const int* items, int count, const ButtonGlyph* arrowRight)
{
	const GameFont* f = font("BigAppleEmboss");
	float column = x + 340, widest = 0;
	if (!f)
		return column;
	for (int i = 0; i < count; i++) {
		int k = items[i];
		if (k == OPTION_RESET)
			continue;
		for (int v = 0; v <= (optionIsVolume(k) ? 20 : 1); v++) {
			char text[48];
			optionValueText(k, v, text, sizeof(text));
			float w = fontMeasureWidth(f, text);
			if (w > widest)
				widest = w;
		}
	}
	float right = column + widest / 2.0f + 4 + (float)(arrowRight->ok ? arrowRight->w : 0);
	float limit = (float)SCREEN_W - PAUSE_LIST_MARGIN;
	return right > limit ? floorf(column - (right - limit)) : column;
}

static void drawOptionsRows(float x, float y, bool mainMenu, int selection, int base, int cursorSet, uint32_t cursor,
                            int stripesSet, uint32_t stripes, const ButtonGlyph* arrowLeft, const ButtonGlyph* arrowRight)
{
	int items[OPTION_COUNT], count = optionItems(mainMenu, items);
	float column = optionsValueColumn(x, items, count, arrowRight);
	if (cursorSet >= 0)
		animDrawFrameColored(&gSets[cursorSet].view, 0, cursor, floorf(x - 42),
		                     floorf(y - 6 + 24.0f * (float)(selection - base)), DEPTH, false, -1, MENU_TEXT_SELECTED);
	for (int i = base; i < count && i < base + OPTIONS_SHOWN; i++) {
		int k = items[i];
		float iy = y + 24.0f * (float)(i - base);
		bool selected = i == selection;
		if (!selected && stripesSet >= 0)
			animDrawFrame(&gSets[stripesSet].view, 0, stripes, floorf(x - 42), floorf(iy - 7), DEPTH, false);
		drawMenuItem(str(kOptionIds[k]), x, iy, 0, selected);
		if (k == OPTION_RESET)
			continue;
		char value[48];
		optionValueText(k, gOptions[k], value, sizeof(value));
		const GameFont* f = font(selected ? "BigAppleEmboss" : "BigAppleOutline");
		if (!f)
			continue;
		float w = fontMeasureWidth(f, value);
		menuDrawTextAligned(f, value, column, iy, 1, 1, selected ? MENU_TEXT_SELECTED : MENU_TEXT_DESELECTED,
		                    C2D_Color32(0, 0, 0, 255));
		if (selected && arrowLeft->ok && arrowRight->ok) {
			float left = column - w / 2.0f;
			drawGlyph(arrowLeft, left - 4 - (float)arrowLeft->w, iy - (float)arrowLeft->h - 1);
			drawGlyph(arrowRight, left + w + 4, iy - (float)arrowRight->h - 1);
		}
	}
}

// The menu's SelectionMenuControls, each as it renders
static void drawPauseSelection(FeMenu* m, int i, float x, float y)
{
	if (i == gPause.pauseList) {
		// PauseSelection: arcade, centered on the screen's width, the "Center" cursor (0, -6) from the selected item
		// and the "Center" stripes (0, -7) from the others; story mode, at its place, the "Left" ones (-116, -6) and
		// (-116, -7) (here: from where they end 4 px before the challenges' window). The cursor in
		// GetMenuSelectionColor, items Offset (0, 24) apart. Out of focus (under the popup): no cursor, nothing
		// selected.
		bool focus = gPause.state == PAUSE_STATE_PAUSED, story = gPause.info.story;
		float cx = story ? x : x - m->menu.controls[i].x + (float)HUD_W / 2, bx = cx;
		int cursorSet = story ? gPause.cursorLeftSet : gPause.cursorCenterSet;
		int stripesSet = story ? gPause.stripesLeftSet : gPause.stripesCenterSet;
		uint32_t cursor = story ? gPause.cursorLeft : gPause.cursorCenter;
		uint32_t stripes = story ? gPause.stripesLeft : gPause.stripesCenter;
		if (story && cursorSet >= 0)
			bx = STORY_WINDOW_X - 4 - (float)gSets[cursorSet].view.frames[cursor].rectW;
		if (focus && cursorSet >= 0)
			animDrawFrameColored(&gSets[cursorSet].view, 0, cursor, floorf(bx), floorf(y - 6 + 24.0f * (float)gPause.selection),
			                     DEPTH, false, -1, MENU_TEXT_SELECTED);
		int items[PAUSE_ITEM_COUNT], count = pauseItems(gPause.info.story, items);
		for (int k = 0; k < count; k++) {
			float iy = y + 24.0f * (float)k;
			bool selected = k == gPause.selection;
			if (!selected && stripesSet >= 0)
				animDrawFrame(&gSets[stripesSet].view, 0, stripes, floorf(bx), floorf(iy - 7), DEPTH, false);
			// (survival's Return to Main Menu: Quit Run)
			const char* id = items[k] == PAUSE_ITEM_RETURN && gPause.info.survival ? "mnuSurvivalQuitRun" : kPauseIds[items[k]];
			drawMenuItem(items[k] == PAUSE_ITEM_DEBUG ? "Debug menu" : str(id), cx, iy, 1, selected && focus);
		}
	} else if (i == gPause.optionsList) {
		drawOptionsRows(x, y, false, gPause.optionSelection, gPause.optionBase, gPause.cursorLeftSet, gPause.cursorLeft,
		                gPause.stripesLeftSet, gPause.stripesLeft, &gPause.arrowLeft, &gPause.arrowRight);
	} else if (i == gPause.moveList) {
		// MoveListSelection: no selection shown (the list scrolls a move at a time), the HowToPlay stripe (-40, -12)
		// under each move shown, items Offset (0, 41) apart; MoveListSelectionItem: its name (NutshellNewsOutline,
		// upper case), its extra info 4 px after it and its details 19 px under it (AverageJoe), all deselected
		const GameFont* nameFont = font("NutshellNewsOutline");
		const GameFont* infoFont = font("AverageJoe");
		u32 white = MENU_TEXT_DESELECTED, black = C2D_Color32(0, 0, 0, 255);
		for (int k = 0; k < MOVE_LIST_SHOWN && gPause.moveSelection + k < MOVE_COUNT; k++) {
			float iy = y + 41.0f * (float)k;
			if (gPause.stripeSet >= 0)
				animDrawFrame(&gSets[gPause.stripeSet].view, 0, gPause.stripe, floorf(x - 40), floorf(iy - 12), DEPTH, false);
			if (!nameFont || !infoFont)
				continue;
			const char* move = kMoves[gPause.moveSelection + k];
			char id[48], name[64];
			snprintf(id, sizeof(id), "mnuMove%sName", move);
			snprintf(name, sizeof(name), "%s", str(id));
			upper(name);
			menuDrawTextAligned(nameFont, name, x, iy, 0, 1, white, black);
			bool team = !strcmp(move, "HomerunSwing") || !strcmp(move, "TubularSpin") || !strcmp(move, "SandwichAttack");
			snprintf(id, sizeof(id), "mnuMove%sExtraInfo", move);
			const char* extra = team ? str("mnuMoveTeamAttackDetail") : str(id);
			if (extra[0])
				drawRichText(infoFont, extra, x + 4 + fontMeasureWidth(nameFont, name), iy, white, black);
			snprintf(id, sizeof(id), "mnuMove%sDetails", move);
			drawRichText(infoFont, str(id), x, iy + 19, white, black);
		}
	}
}

// The popup's NinePatch window (StretchMiddle, 6 px margins) at (x, y), w by h
static void drawWindow(float x, float y, float w, float h)
{
	const ButtonGlyph* g = &gPause.window;
	if (!g->ok)
		return;
	const float mg = 6;
	float tw = (float)g->w - 2 * mg, th = (float)g->h - 2 * mg, cw = w - 2 * mg, ch = h - 2 * mg;
	float sx[3] = { 0, mg, mg + tw }, sw[3] = { mg, tw, mg }, dx[3] = { x, x + mg, x + mg + cw }, dw[3] = { mg, cw, mg };
	float sy[3] = { 0, mg, mg + th }, sh[3] = { mg, th, mg }, dy[3] = { y, y + mg, y + mg + ch }, dh[3] = { mg, ch, mg };
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			drawGlyphRect(g, sx[c], sy[r], sw[c], sh[r], dx[c], dy[r], dw[c], dh[r]);
}

static void showControl(int i, bool visible)
{
	if (i >= 0)
		gPause.m->ctl[i].visible = visible;
}

// MainHUD's states' Constructors (and Options' Destructor: the settings saved if they changed)
static void pauseChangeState(int state)
{
	if (gPause.state == PAUSE_STATE_OPTIONS && gOptionsChanged)
		saveSettings();
	gOptionsChanged = false;
	gPause.state = state;
	gPause.popupAccepted = false;
	bool paused = state == PAUSE_STATE_PAUSED, popup = state == PAUSE_STATE_POPUP;
	showControl(gPause.pauseTitle, paused || popup);
	showControl(gPause.pauseList, paused || popup);
	showControl(gPause.timer, paused || popup);
	showControl(gPause.difficulty, paused && !gPause.info.survival); // (survival's MainHUD: none)
	showControl(gPause.difficultyValue, paused && !gPause.info.survival);
	showControl(gPause.challengesOverview, gPause.info.story && (paused || popup));
	showControl(gPause.powerLevelBar, gPause.info.story && (paused || popup));
	showControl(gPause.optionsTitle, state == PAUSE_STATE_OPTIONS);
	showControl(gPause.optionsList, state == PAUSE_STATE_OPTIONS);
	showControl(gPause.moveListTitle, state == PAUSE_STATE_MOVE_LIST);
	showControl(gPause.moveList, state == PAUSE_STATE_MOVE_LIST);
	if (state == PAUSE_STATE_OPTIONS)
		gPause.optionSelection = gPause.optionBase = 0; // (OptionsSelection.Reset)
	else if (state == PAUSE_STATE_MOVE_LIST)
		gPause.moveSelection = 0; // (ResetSelection)
	else if (popup && gPause.popup && gPause.popupDialog >= 0)
		setDialogText(gPause.popup, gPause.popupDialog,
		              str(gPause.info.survival ? "mnuSurvivalQuitRunWarning" : "mnuReturnToMainMenuWarning"));
}

// (not the parts the arcade's pause never shows: the story's, the custom game's, the power level; story mode's: the
// arcade's difficulty, the custom game's)
#define PAUSE_SKIP       "DifficultyStory,ChallengesOverview,PowerLevelBar,CustomGameOverview"
#define PAUSE_SKIP_STORY "DifficultyArcade,CustomGameOverview"
#define POPUP_SKIP       "TitleSection"

// The frontend data and the menus (the Pause menu and its Popup), their sets loaded
static bool pauseLoad(const GameFont* (*fontSource)(const char* name), bool story)
{
	gFontSource = fontSource;
	if (!loadFrontendData())
		return false;
	gPause.m = gMenus[0] = menuOpenEx("Pause", NULL, story ? PAUSE_SKIP_STORY : PAUSE_SKIP);
	if (!gPause.m)
		return false;
	gPause.popup = gMenus[1] = menuOpenEx("Popup", NULL, POPUP_SKIP);
	return true;
}

static void pauseLoadGlyphs(void)
{
	loadGlyph(&gButtonA, "ButtonA");
	loadGlyph(&gButtonB, "ButtonB");
	loadGlyph(&gPause.window, "WindowNinePatch");
	loadGlyph(&gPause.arrowLeft, "ArrowLeft");
	loadGlyph(&gPause.arrowRight, "ArrowRight");
	loadGlyph(&gPause.partyY, "ButtonY");
	loadGlyph(&gPause.partyIcon, "Party");
}

// (the pause menu's dash: after the dash's code, below)
static bool pauseDashUpdate(u32 down, const PauseInfo* info, bool pausedState);
static void pauseDashDraw(const PauseInfo* info, bool pausedState);
static bool pauseDashHasFocus(void);
static void pauseDashClose(void);

// A text's buttons and icons (drawRichText's), loaded
static void preloadRichText(const char* text)
{
	for (const char* p = text; *p; p++) {
		if (!isCode(p))
			continue;
		const char* end = strchr(p, ']');
		bool icon = !strncasecmp(p + 1, "icon=", 5);
		if (icon || !strncasecmp(p + 1, "action=", 7)) {
			const char* name = p + (icon ? 6 : 8);
			inlineGlyph(name, (size_t)(end - name), icon);
		}
		p = end;
	}
}

// PowerLevelBar's icon set for the character (Menu/Pause/PowerLevel/<InternalName>)
static void powerLevelPath(const char* character, char* path, size_t max)
{
	snprintf(path, max, "anim/Menu/Pause/PowerLevel/%s/%s.anm", character, character);
}

bool pausePreload(const GameFont* (*fontSource)(const char* name), const PauseInfo* info)
{
	if (gPause.kept && gPause.keptStory == info->story)
		return true;
	pauseFree();
	if (!pauseLoad(fontSource, info->story)) {
		pauseFree();
		return false;
	}
	gPause.keptStory = info->story;
	pauseLoadGlyphs();
	if (info->story && info->character && info->character[0]) { // (the player's power level icon, its palette)
		char path[96];
		powerLevelPath(info->character, path, sizeof(path));
		int s = loadSet(path, info->palette);
		int a = s >= 0 ? animFind(&gSets[s].data, info->character) : -1;
		if (a >= 0)
			animLoadAnimSheets(&gSets[s].view, a);
	}
	// (each control's sheets for the animation it opens on, and the lists' cursors and stripes, as its screens
	// would draw them)
	FeMenu* menus[2] = { gPause.m, gPause.popup };
	for (int k = 0; k < 2; k++)
		for (int i = 0; menus[k] && i < menus[k]->count; i++)
			if (menus[k]->ctl[i].set >= 0)
				animLoadAnimSheets(&gSets[menus[k]->ctl[i].set].view, menus[k]->ctl[i].anim.anim);
	uint32_t frame;
	loadListAnimNamed("anim/Menu/Common/Cursor/Cursor.anm", "Center", &frame);
	loadListAnimNamed("anim/Menu/Common/Stripes/Stripes.anm", "Center", &frame);
	loadListAnimNamed("anim/Menu/Common/Cursor/Cursor.anm", "Left", &frame);
	loadListAnimNamed("anim/Menu/Common/Stripes/Stripes.anm", "Left", &frame);
	loadListAnimNamed("anim/Menu/HowToPlay/HowToPlay.anm", "Stripe", &frame);
	// (the button prompts' icons, drawPrompts')
	int icons = loadSet("anim/Menu/Common/Icons/Icons.anm", 1);
	if (icons >= 0) {
		animLoadAnimSheets(&gSets[icons].view, animFind(&gSets[icons].data, "OkWhite"));
		animLoadAnimSheets(&gSets[icons].view, animFind(&gSets[icons].data, "BackWhite"));
	}
	// (the move list's buttons and icons)
	for (int k = 0; k < MOVE_COUNT; k++) {
		char id[48];
		snprintf(id, sizeof(id), "mnuMove%sExtraInfo", kMoves[k]);
		preloadRichText(str(id));
		snprintf(id, sizeof(id), "mnuMove%sDetails", kMoves[k]);
		preloadRichText(str(id));
	}
	preloadRichText(str("mnuMoveTeamAttackDetail"));
	gPause.kept = true;
	return true;
}

int pauseRetrySheets(void)
{
	int n = 0;
	for (int s = 0; gPause.kept && s < MAX_SETS; s++)
		if (gSets[s].ok)
			n += animRetryFailedSheets(&gSets[s].view);
	return n;
}

// ChallengesBackground (a NinePatchControl: WindowNinePatch, 8 px margins, its Size; on the 3DS smaller, STORY_*)
static void drawPauseNinePatch(FeMenu* m, int i, float x, float y)
{
	const MenuControlData* d = &m->menu.controls[i];
	drawNinePatch(&gPause.window, 8, x + (float)d->box[0], y + (float)d->box[1], (float)d->box[2] - STORY_WINDOW_NARROWER,
	              (float)d->box[3] - STORY_WINDOW_SHORTER);
}

// A control and what's in it drawn dx, dy further
static void pauseMove(FeMenu* m, int part, float dx, float dy)
{
	for (int i = 0; part >= 0 && i < m->count; i++)
		if (i == part || menuIsInside(&m->menu, i, part)) {
			m->ctl[i].dx += dx;
			m->ctl[i].dy += dy;
		}
}

// Story mode's pause (MainHUD's Paused constructor in GameMode.Story): the challenges' window, each challenge's title
// and status (GetChallengeStatusString: Completed, else its progress out of its count if it has one, else In Progress
// or Failed), the secrets found of the stage's; UpdatePowerLevelBar for the one player: its first icon in the
// character's set and palette at the bar's title, the icon's value on the power level's frame, paused. Laid out for
// the 3DS screen (STORY_*), the difficulty 4 px into the window's width above it as the game's is.
static void storyPauseSetup(FeMenu* m, const PauseInfo* info)
{
	FeCtl* c = m->ctl;
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	if (gPause.pauseList >= 0)
		c[gPause.pauseList].dx = STORY_LIST_X - (ox + m->menu.controls[gPause.pauseList].x);
	int window = find(m, "ChallengesBackground", gPause.challengesOverview);
	if (window >= 0) {
		const MenuControlData* w = &m->menu.controls[window];
		pauseMove(m, gPause.challengesOverview, STORY_WINDOW_X - (ox + w->x), STORY_WINDOW_Y - (oy + w->y));
		m->drawNinePatch = drawPauseNinePatch;
		if (gPause.difficulty >= 0) {
			c[gPause.difficulty].dx = STORY_WINDOW_X + 4 - (ox + m->menu.controls[gPause.difficulty].x);
			c[gPause.difficulty].dy = -oy;
		}
		if (gPause.difficultyValue >= 0) {
			c[gPause.difficultyValue].dx = gPause.difficulty >= 0 ? c[gPause.difficulty].dx : 0;
			c[gPause.difficultyValue].dy = -oy;
		}
	}
	const Challenges* ch = info->challenges;
	for (int k = 0; k < 3; k++) {
		char name[24];
		snprintf(name, sizeof(name), "Challenge%d", k + 1);
		int text = gPause.challengeText[k] = find(m, name, -1);
		snprintf(name, sizeof(name), "Challenge%dValue", k + 1);
		int value = gPause.challengeValue[k] = find(m, name, -1);
		snprintf(name, sizeof(name), "Challenge%dBackground", k + 1);
		pauseMove(m, find(m, name, -1), -STORY_WINDOW_NARROWER, 0); // (the values' column)
		pauseMove(m, value, -STORY_WINDOW_NARROWER, 0);
		if (text >= 0 && c[text].dialog)
			c[text].dialog->boxW -= STORY_WINDOW_NARROWER;
		if (!ch || k >= ch->count) // (none: the menu's own texts)
			continue;
		const Challenge* h = &ch->items[k];
		char buf[128];
		snprintf(buf, sizeof(buf), "%s:", h->data->title);
		if (text >= 0)
			setDialogText(m, text, buf);
		if (value < 0)
			continue;
		if (h->completed)
			snprintf(c[value].text, sizeof(c[0].text), "%s", str("mnuChallengeCompleted"));
		else if (h->data->count > 0)
			snprintf(c[value].text, sizeof(c[0].text), "%d/%d", (int)h->data->count - h->remaining, (int)h->data->count);
		else
			snprintf(c[value].text, sizeof(c[0].text), "%s", str(h->failed ? "mnuChallengeFailed" : "mnuChallengeInProgress"));
	}
	pauseMove(m, find(m, "SecretsBackground", -1), -STORY_WINDOW_NARROWER, 0);
	gPause.secretsValue = find(m, "SecretsValue", -1);
	pauseMove(m, gPause.secretsValue, -STORY_WINDOW_NARROWER, 0);
	if (gPause.secretsValue >= 0)
		snprintf(c[gPause.secretsValue].text, sizeof(c[0].text), "%d/%d", info->secretsFound, info->secretsTotal);
	gPause.powerLevelTitle = find(m, "PowerLevelTitle", gPause.powerLevelBar);
	gPause.powerLevel = find(m, "PowerLevel0", gPause.powerLevelBar);
	gPause.powerLevelValue = gPause.powerLevel >= 0 ? find(m, "PowerLevelValue", gPause.powerLevel) : -1;
	if (gPause.powerLevelTitle >= 0) {
		float tx = m->menu.controls[gPause.powerLevelTitle].x;
		pauseMove(m, gPause.powerLevelBar, STORY_LIST_X - (ox + tx), (float)(SCREEN_H - HUD_H) - oy);
		c[gPause.powerLevelTitle].dy += STORY_POWER_TITLE_DY;
		for (int k = 1; k < 6; k++) {
			char name[16];
			snprintf(name, sizeof(name), "PowerLevel%d", k);
			showControl(find(m, name, gPause.powerLevelBar), false);
		}
		if (gPause.powerLevel >= 0 && info->character && info->character[0]) {
			char path[96];
			powerLevelPath(info->character, path, sizeof(path));
			ctlSetSet(&c[gPause.powerLevel], path, info->palette);
			ctlPlay(&c[gPause.powerLevel], info->character);
			pauseMove(m, gPause.powerLevel, tx - m->menu.controls[gPause.powerLevel].x, 0);
		}
		if (gPause.powerLevelValue >= 0 && c[gPause.powerLevelValue].set >= 0) {
			animatorSetFrame(&c[gPause.powerLevelValue].anim, info->powerLevel);
			c[gPause.powerLevelValue].anim.paused = true;
		}
	}
}

bool pauseOpen(const GameFont* (*fontSource)(const char* name), const PauseInfo* info)
{
	if (gPause.kept && gPause.keptStory != info->story) // (preloaded for the other mode: loaded as it opens)
		pauseFree();
	if (gPause.kept) {
		// (preloaded: as it would open, the menus' controls from the start, its own state as cleared)
		menuReset(gPause.m, NULL, info->story ? PAUSE_SKIP_STORY : PAUSE_SKIP);
		if (gPause.popup)
			menuReset(gPause.popup, NULL, POPUP_SKIP);
		gPause.state = PAUSE_STATE_PAUSED;
		gPause.optionSelection = gPause.moveSelection = 0;
		gPause.timerTextX = 0;
	} else {
		pauseFree();
		if (!pauseLoad(fontSource, info->story)) {
			pauseFree();
			return false;
		}
	}
	if (!gOptionsLoaded)
		optionsFromSettings();
	gPause.info = *info;
	gPause.open = true;
	FeMenu* m = gPause.m;
	FeMenu* p = gPause.popup;
	FeCtl* c = m->ctl;
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	m->drawSelection = drawPauseSelection;
	gPause.pauseList = find(m, "PauseSelection", -1);
	gPause.optionsList = find(m, "OptionsSelection", -1);
	gPause.moveList = find(m, "MoveListSelection", -1);
	gPause.pauseTitle = find(m, "PauseTitle", -1);
	gPause.optionsTitle = find(m, "OptionsTitle", -1);
	gPause.moveListTitle = find(m, "MoveListTitle", -1);
	gPause.timer = find(m, "Timer", -1);
	gPause.timerText = find(m, "TimerText", -1);
	gPause.timerTime = find(m, "TimerTime", -1);
	gPause.difficulty = find(m, info->story ? "DifficultyStory" : "DifficultyArcade", -1);
	gPause.difficultyValue = find(m, info->story ? "DifficultyValueStory" : "DifficultyValueArcade", -1);
	gPause.challengesOverview = find(m, "ChallengesOverview", -1);
	gPause.powerLevelBar = find(m, "PowerLevelBar", -1);
	gPause.popupDialog = p ? find(p, "DialogControl", -1) : -1;
	gPause.popupWindow = p ? find(p, "Popup", -1) : -1;
	gPause.popupBox = p ? find(p, "ColoredBoxControl", -1) : -1;
	if (gPause.popupBox >= 0) // (the overlay: over the whole 3DS screen)
		p->ctl[gPause.popupBox].visible = false;
	gPause.cursorCenterSet = loadListAnimNamed("anim/Menu/Common/Cursor/Cursor.anm", "Center", &gPause.cursorCenter);
	gPause.stripesCenterSet = loadListAnimNamed("anim/Menu/Common/Stripes/Stripes.anm", "Center", &gPause.stripesCenter);
	gPause.cursorLeftSet = loadListAnimNamed("anim/Menu/Common/Cursor/Cursor.anm", "Left", &gPause.cursorLeft);
	gPause.stripesLeftSet = loadListAnimNamed("anim/Menu/Common/Stripes/Stripes.anm", "Left", &gPause.stripesLeft);
	gPause.stripeSet = loadListAnimNamed("anim/Menu/HowToPlay/HowToPlay.anm", "Stripe", &gPause.stripe);
	if (!gPause.kept)
		pauseLoadGlyphs();
	// (the corner pieces at the 3DS screen's corners, as the button prompts are: the header and what's on it at the
	// top left, the timer at the top right, the move list's footer at the bottom right)
	static const char* const kTopLeft[] = { "Header", "PauseTitle", "DifficultyArcade", "DifficultyValueArcade" };
	for (unsigned k = 0; k < sizeof(kTopLeft) / sizeof(kTopLeft[0]); k++) {
		int i = find(m, kTopLeft[k], -1);
		if (i >= 0) {
			c[i].dx = -ox;
			c[i].dy = -oy;
		}
	}
	int topRight[3] = { gPause.timer, gPause.timerText, gPause.timerTime };
	for (int k = 0; k < 3; k++)
		if (topRight[k] >= 0) {
			c[topRight[k]].dx = ox;
			c[topRight[k]].dy = -oy;
		}
	// (the options and the move list from the 3DS screen's top, as from the game screen's: their title on screen and
	// their lists clear of the header's corner, the move list's last line still above the bottom)
	for (int i = 0; i < m->count; i++) {
		bool inOptions = gPause.optionsList >= 0 && (i == gPause.optionsList || menuIsInside(&m->menu, i, gPause.optionsList));
		bool inMoveList = gPause.moveListTitle >= 0 && (i == gPause.moveListTitle || menuIsInside(&m->menu, i, gPause.moveListTitle));
		if (inOptions || inMoveList || i == gPause.optionsTitle || i == gPause.moveList)
			c[i].dy = -oy;
	}
	// (the options' and the move list's lines a margin in from the 3DS screen's left: the game screen's place for
	// them is cut by the 3DS's narrower one)
	int lists[2] = { gPause.optionsList, gPause.moveList };
	for (int k = 0; k < 2; k++)
		if (lists[k] >= 0)
			c[lists[k]].dx = PAUSE_LIST_MARGIN - (ox + m->menu.controls[lists[k]].x);
	int footer = gPause.moveListTitle >= 0 ? find(m, "AnimatedObjectControl2", gPause.moveListTitle) : -1;
	if (footer >= 0) {
		c[footer].dx = ox;
		c[footer].dy = oy;
	}
	// (the titles' strings; UpdateDifficulty: the difficulty's name 2 px after its label)
	const struct { int i; const char* id; } kTexts[] = {
		{ gPause.pauseTitle, "mnuPaused" }, { gPause.optionsTitle, "mnuOptions" }, { gPause.moveListTitle, "mnuMoveList" },
		{ gPause.timerText, "pauseTime" }, { gPause.difficulty, "mnuFilterDifficulty" },
	};
	for (unsigned k = 0; k < sizeof(kTexts) / sizeof(kTexts[0]); k++)
		if (kTexts[k].i >= 0)
			snprintf(c[kTexts[k].i].text, sizeof(c[0].text), "%s", str(kTexts[k].id));
	if (info->story)
		storyPauseSetup(m, info);
	// (the pause's items centered on the 3DS screen's height, however many are shown: the game's place for the first,
	// from its taller screen's top, left arcade's four high. An item's middle is 6 px above its place, as the cursor's
	// band is drawn.)
	if (gPause.pauseList >= 0) {
		int items[PAUSE_ITEM_COUNT], count = pauseItems(info->story, items);
		float first = oy + (float)m->menu.controls[gPause.pauseList].y - 6;
		c[gPause.pauseList].dy = (float)SCREEN_H / 2 - (first + 12.0f * (float)(count - 1)) -
		                         (info->story ? STORY_LIST_UP : 0);
	}
	if (gPause.difficulty >= 0 && gPause.difficultyValue >= 0) {
		int dv = info->difficulty < 0 ? 0 : info->difficulty > 2 ? 2 : info->difficulty;
		snprintf(c[gPause.difficultyValue].text, sizeof(c[0].text), "%s", str(kDifficultyIds[dv]));
		const GameFont* f = font(m->menu.controls[gPause.difficulty].font);
		if (f)
			c[gPause.difficultyValue].dx += m->menu.controls[gPause.difficulty].x +
			                                fontMeasureWidth(f, c[gPause.difficulty].text) + 2 -
			                                m->menu.controls[gPause.difficultyValue].x;
	}
	if (gPause.timerText >= 0)
		gPause.timerTextX = c[gPause.timerText].dx;
	gPause.selection = 0; // (PauseSelection.Reset)
	pauseChangeState(PAUSE_STATE_PAUSED);
	return true;
}

void pauseClose(void)
{
	pauseDashClose(); // (the party, if one was made, goes on: only its panel's gone)
	if (!gPause.kept) {
		pauseFree();
		return;
	}
	// (preloaded: put away for the next pause, the options saved as they would be)
	if (gPause.m && gPause.state == PAUSE_STATE_OPTIONS && gOptionsChanged)
		saveSettings();
	gPause.state = PAUSE_STATE_PAUSED;
	gPause.open = false;
}

void pauseFree(void)
{
	pauseDashClose();
	if (gPause.m && gPause.state == PAUSE_STATE_OPTIONS && gOptionsChanged)
		saveSettings();
	gMenus[0] = gMenus[1] = NULL;
	menuClose(gPause.m);
	menuClose(gPause.popup);
	for (int k = 0; k < MAX_INLINE; k++)
		freeGlyph(&gPause.inl[k].g);
	freeGlyph(&gPause.window);
	freeGlyph(&gPause.arrowLeft);
	freeGlyph(&gPause.arrowRight);
	freeGlyph(&gPause.partyY);
	freeGlyph(&gPause.partyIcon);
	freeGlyph(&gButtonA);
	freeGlyph(&gButtonB);
	freeAllSets();
	freeFrontendData();
	gFontSource = NULL;
	memset(&gPause, 0, sizeof(gPause));
}

// OptionSelectionItem.PressedLeft / PressedRight: the volumes held at their ends, the others wrapping (Reset to
// defaults, a TextSelectionItem: nothing)
static int gPauseWhose; // (PAUSE_ALONE, PAUSE_OURS, PAUSE_THEIRS)
void pauseSetWhose(int whose) { gPauseWhose = whose; }

static void changeOption(int k, int dir)
{
	if (k == OPTION_RESET)
		return;
	bool sounds = k != OPTION_TRACK && k != OPTION_MASTER && k != OPTION_MUSIC && k != OPTION_VOICE;
	if (gPauseWhose != PAUSE_ALONE) { // (its sound, a random draw, whatever this 3DS's own value is)
		if (sounds)
			playSound("Menus\\MainMenu_Move");
		if (gPauseWhose == PAUSE_THEIRS)
			return;
	}
	int max = optionIsVolume(k) ? 20 : 1, v = gOptions[k] + dir;
	if (v < 0 || v > max) {
		if (optionIsVolume(k))
			return;
		v = v < 0 ? max : 0;
	}
	gOptions[k] = v;
	gOptionsChanged = true;
	applyOptions();
	if (k == OPTION_TRACK) // (TrackSelectionChanged: the menu's music again, from the track's start)
		audioPlayMusic("MISC_Menu_Loop", "MISC_Menu_Intro", true, false, 1);
	else if (sounds && gPauseWhose == PAUSE_ALONE) // (the others' MenuSounds.Select)
		playSound("Menus\\MainMenu_Move");
}

// Options.ResetToDefaults: the port's first volumes, mash to escape, shaking on, no classic palette, the sprint on
// analog flick's and the automatic back attacks' defaults (off); the track kept
static void resetOptionsToDefaults(void)
{
	audioResetVolumes();
	float v[4];
	audioGetVolumes(&v[0], &v[1], &v[2], &v[3]);
	for (int k = 0; k < 4; k++)
		gOptions[OPTION_MASTER + k] = (int)ceilf(v[k] * 100.0f) / 5;
	gOptions[OPTION_GRAB_ESCAPE] = 0;
	gOptions[OPTION_SHAKING] = 0;
	gOptions[OPTION_FORCE_PALETTE] = 1;
	gOptions[OPTION_SPRINT_FLICK] = 1;
	gOptions[OPTION_AUTO_BACK] = 1;
	applyGameplayOptions(); // (the volumes as just set, not from the items' rounded values)
	gOptionsChanged = true;
}

int pauseUpdate(u32 down, const PauseInfo* info)
{
	if (!gPause.m || !gPause.open)
		return PAUSE_RESUME;
	gPause.info = *info;
	if (pauseDashUpdate(down, info, gPause.state == PAUSE_STATE_PAUSED)) { // (the dash's: MainHUD.DisableInput)
		menuTick(gPause.m, FRAME_TIME);
		return PAUSE_OPEN;
	}
	if (gPause.state == PAUSE_STATE_POPUP && gPause.popupAccepted) { // (left: the switch's fade on)
		return PAUSE_OPEN;
	} else if (gPause.state == PAUSE_STATE_POPUP) { // (Popup, OkBack)
		if (down & KEY_A) { // (Popup.Accept: hidden; ConfirmedReturnToMainMenu)
			gPause.popupAccepted = true;
			return PAUSE_QUIT;
		}
		if (down & KEY_B)
			pauseChangeState(PAUSE_STATE_PAUSED);
	} else if (down & KEY_START) { // (MenuPause: unpaused, from any of them)
		return PAUSE_RESUME;
	} else if (gPause.state == PAUSE_STATE_PAUSED) {
		int items[PAUSE_ITEM_COUNT], count = pauseItems(info->story, items);
		if (down & KEY_UP) {
			gPause.selection = (gPause.selection + count - 1) % count;
		} else if (down & KEY_DOWN) {
			gPause.selection = (gPause.selection + 1) % count;
		} else if (down & KEY_B) {
			return PAUSE_RESUME;
		} else if (down & KEY_A) {
			switch (items[gPause.selection % count]) {
			case PAUSE_ITEM_RESUME:    return PAUSE_RESUME;
			case PAUSE_ITEM_OPTIONS:   pauseChangeState(PAUSE_STATE_OPTIONS); break;
			case PAUSE_ITEM_MOVE_LIST: pauseChangeState(PAUSE_STATE_MOVE_LIST); break;
			case PAUSE_ITEM_MAP:       return PAUSE_MAP; // (OnReturnToMap: the world map at once)
			case PAUSE_ITEM_RETURN:    pauseChangeState(PAUSE_STATE_POPUP); break;
			case PAUSE_ITEM_DEBUG:     return PAUSE_DEBUG;
			}
		}
	} else if (gPause.state == PAUSE_STATE_OPTIONS) {
		int items[OPTION_COUNT], count = optionItems(false, items);
		if (down & KEY_UP) {
			gPause.optionSelection = (gPause.optionSelection + count - 1) % count;
			optionsUpdateBase(gPause.optionSelection, &gPause.optionBase, count);
			playSound("Menus\\MainMenu_Move");
		} else if (down & KEY_DOWN) {
			gPause.optionSelection = (gPause.optionSelection + 1) % count;
			optionsUpdateBase(gPause.optionSelection, &gPause.optionBase, count);
			playSound("Menus\\MainMenu_Move");
		} else if (down & KEY_LEFT) {
			changeOption(items[gPause.optionSelection], -1);
		} else if (down & KEY_RIGHT) {
			changeOption(items[gPause.optionSelection], 1);
		} else if (down & KEY_A) { // (Accept: its ConfirmSound)
			playSound("Menus\\MainMenu_Confirm");
		} else if (down & KEY_B) {
			pauseChangeState(PAUSE_STATE_PAUSED);
		}
	} else if (gPause.state == PAUSE_STATE_MOVE_LIST) {
		// (no selection shown: the first move shown, wrapping from the last screenful to the first and back)
		int last = MOVE_COUNT - MOVE_LIST_SHOWN;
		if (down & KEY_UP)
			gPause.moveSelection = gPause.moveSelection > 0 ? gPause.moveSelection - 1 : last;
		else if (down & KEY_DOWN)
			gPause.moveSelection = gPause.moveSelection < last ? gPause.moveSelection + 1 : 0;
		else if (down & KEY_B)
			pauseChangeState(PAUSE_STATE_PAUSED);
	}
	menuTick(gPause.m, FRAME_TIME);
	return PAUSE_OPEN;
}

bool pauseInPausedState(void) { return gPause.m && gPause.open && gPause.state == PAUSE_STATE_PAUSED; }

void pauseDraw(void)
{
	FeMenu* m = gPause.m;
	if (!m || !gPause.open)
		return;
	FeCtl* c = m->ctl;
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	// (UpdateTimerTime: the stage's time and the session's before it; from an hour, the label 20 px further left)
	if (gPause.timerTime >= 0) {
		float shift = timeText(gPause.info.time, c[gPause.timerTime].text, sizeof(c[0].text)) ? -20.0f : 0;
		if (gPause.timerText >= 0)
			c[gPause.timerText].dx = gPause.timerTextX + shift;
		c[gPause.timerTime].dx = gPause.timerTextX + shift;
	}
	menuDraw(m, ox, oy);
	FeMenu* p = gPause.popup;
	if (gPause.state == PAUSE_STATE_POPUP && p) {
		// Popup.Show: the overlay, then the window the text box's width (264) and its lines' height (12 each, 32
		// more) centered on the screen, the text 8 px down in it
		int d = gPause.popupDialog;
		int lines = d >= 0 && p->ctl[d].dialog ? p->ctl[d].dialog->lineCount : 1;
		float w = 264, h = (float)(lines * 12 + 32);
		float wx = roundf(((float)HUD_W - w) / 2), wy = roundf(((float)HUD_H - h) / 2);
		if (d >= 0) {
			p->ctl[d].dx = wx - p->menu.controls[d].x;
			p->ctl[d].dy = wy + 8 - p->menu.controls[d].y;
		}
		// (MainHUD.StateWaitForPopup's Render: (0, 0, 0, 128) over the whole screen, the pause menu too, under the
		// popup's own overlay; the popup accepted, it's gone, the state's overlay still there)
		C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, C2D_Color32(0, 0, 0, 128));
		if (!gPause.popupAccepted) {
			if (gPause.popupBox >= 0)
				C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, menuColor(p->menu.controls[gPause.popupBox].boxColor));
			drawWindow(ox + wx, oy + wy, w, h);
			menuDraw(p, ox, oy);
		}
	}
	// The multiplayer dash over it (its prompts in place of the pause's while it has the input)
	pauseDashDraw(&gPause.info, gPause.state == PAUSE_STATE_PAUSED);
	// ButtonDisplay: Accept and Cancel (the move list: Cancel)
	if (!pauseDashHasFocus())
		drawPrompts(gPause.state != PAUSE_STATE_MOVE_LIST, true);
}

// ---- The main menu (MainMenu after the title: StateMainMenu with the port's items of it, StateDifficulty as Arcade's
// Start Game opens it, StateOptions; the main menu's sky, corners and portraits under them. Its MenuTitle is hidden
// from Init on, only its text changes) ----

// MainMenuItems: Story, Arcade, Survival, How To Play, Achievements, Options and Exit
enum {
	MAIN_ITEM_STORY, MAIN_ITEM_ARCADE, MAIN_ITEM_SURVIVAL, MAIN_ITEM_HOW_TO_PLAY, MAIN_ITEM_ACHIEVEMENTS, MAIN_ITEM_OPTIONS,
	MAIN_ITEM_EXIT, MAIN_ITEM_COUNT
};
static const char* const kMainItemIds[MAIN_ITEM_COUNT] = { "mnuStoryMode", "mnuArcadeMode", "mnuSurvivalMode",
                                                           "mnuHowToPlay", "mnuAchievements", "mnuOptions", "mnuExit" };
// SurvivalItems the port has: Start Game and Crystal Collection (no leaderboards)
static const char* const kSurvivalItemIds[2] = { "mnuStartGame", "mnuCrystalCollection" };
// StartGameItems and ResetGameItems (story mode's)
static const char* const kStartGameIds[2] = { "mnuContinue", "mnuNewGame" };
static const char* const kResetGameIds[2] = { "mnuResetStory", "mnuResetStoryAndCharacters" };

static struct {
	int         state;
	int         mainSelection, difficultySelection, optionSelection, startSelection, resetSelection, survivalSelection;
	int         optionBase; // (OptionsSelection.BasePosition)
	int         mainList, difficultyList, optionsList, startList, resetList, survivalList;
	int         items[MAIN_ITEM_COUNT], itemCount; // (the main list's items: Survival only when the data has it)
	const char* itemIds[MAIN_ITEM_COUNT];
	bool        story;          // GameInfo.GameMode: Story (the start game, reset and difficulty lists are its)
	bool        continueEnabled; // (StartGameSelection's Continue: a save with stages in it)
	int         cursorSet, stripesSet, cursorLeftSet, stripesLeftSet;
	uint32_t    cursorFrame, stripesFrame, cursorLeft, stripesLeft;
	ButtonGlyph arrowLeft, arrowRight;
	bool        listLeft; // (StateFadeToSection from the main or the survival list: that state's destructor hid it)
} gMainMenu;

// MainMenu.Init: a new context, its main menu's selection on the first item
static void mainMenuReset(void) { gMainMenu.mainSelection = 0; }

// The list's cursor or stripes ("Right" in its set)
static int loadListAnim(const char* path, uint32_t* frame) { return loadListAnimNamed(path, "Right", frame); }

// SelectionMenuControl.Render (MainMenuSelection, DifficultySelection: items Offset (0, 24) apart, the cursor
// CursorOffset (192, -6) from the selected one and drawn first, the stripes OffCursorOffset (192, -7) from each other
// one, under its text), its items TextSelectionItems (upper case, outlined black: BigAppleEmboss in TextSelected when
// selected, else BigAppleOutline in TextDeselected)
static void drawRightList(float x, float y, const char* const* ids, int count, int selection, bool resetFonts)
{
	// (the 3DS's screen is the game's less 40 px each side: a list whose longest item would run off its right edge is
	// moved left as a whole (cursor, stripes and items), that item a margin in from the edge: survival's "Crystal
	// Collection". resetFonts: the reset list's items, NutshellNewsEmboss / NutshellNewsOutline (MainMenu's RESET_*
	// fonts) instead of the menus' BigApple ones)
	const GameFont* f = font(resetFonts ? "NutshellNewsOutline" : "BigAppleOutline");
	float widest = 0;
	for (int k = 0; f && k < count; k++) {
		char buf[96];
		snprintf(buf, sizeof(buf), "%s", str(ids[k]));
		upper(buf);
		float w = fontMeasureWidth(f, buf);
		if (w > widest)
			widest = w;
	}
	if (x + widest > SCREEN_W - PAUSE_LIST_MARGIN)
		x = floorf(SCREEN_W - PAUSE_LIST_MARGIN - widest);
	if (gMainMenu.cursorSet >= 0) // (its CursorColor: GetMenuSelectionColor)
		animDrawFrameColored(&gSets[gMainMenu.cursorSet].view, 0, gMainMenu.cursorFrame, floorf(x + 192),
		                     floorf(y - 6 + 24.0f * (float)selection), DEPTH, false, -1, MENU_TEXT_SELECTED);
	for (int k = 0; k < count; k++) {
		float iy = y + 24.0f * (float)k;
		bool selected = k == selection;
		if (!selected && gMainMenu.stripesSet >= 0)
			animDrawFrame(&gSets[gMainMenu.stripesSet].view, 0, gMainMenu.stripesFrame, floorf(x + 192), floorf(iy - 7),
			              DEPTH, false);
		if (resetFonts)
			drawMenuItemFonts(str(ids[k]), x, iy, 0, selected, "NutshellNewsEmboss", "NutshellNewsOutline");
		else
			drawMenuItem(str(ids[k]), x, iy, 0, selected);
	}
}

static void drawMainMenuSelection(FeMenu* m, int i, float x, float y)
{
	(void)m;
	if (gMainMenu.listLeft && (i == gMainMenu.mainList || i == gMainMenu.survivalList))
		return;
	if (i == gMainMenu.mainList)
		drawRightList(x, y, gMainMenu.itemIds, gMainMenu.itemCount, gMainMenu.mainSelection, false);
	else if (i == gMainMenu.startList) // (Continue disabled without a story saved: TextDisabled, here skipped over)
		drawRightList(x, y, kStartGameIds + (gMainMenu.continueEnabled ? 0 : 1), gMainMenu.continueEnabled ? 2 : 1,
		              gMainMenu.startSelection, false);
	else if (i == gMainMenu.resetList)
		drawRightList(x, y, kResetGameIds, 2, gMainMenu.resetSelection, true);
	else if (i == gMainMenu.difficultyList)
		drawRightList(x, y, kDifficultyIds, 3, gMainMenu.difficultySelection, false);
	else if (i == gMainMenu.survivalList)
		drawRightList(x, y, kSurvivalItemIds, 2, gMainMenu.survivalSelection, false);
	else if (i == gMainMenu.optionsList)
		drawOptionsRows(x, y, true, gMainMenu.optionSelection, gMainMenu.optionBase, gMainMenu.cursorLeftSet,
		                gMainMenu.cursorLeft, gMainMenu.stripesLeftSet, gMainMenu.stripesLeft, &gMainMenu.arrowLeft,
		                &gMainMenu.arrowRight);
}

static bool mainOptionIsReset(void)
{
	int items[OPTION_COUNT], count = optionItems(true, items);
	return gMainMenu.optionSelection < count && items[gMainMenu.optionSelection] == OPTION_RESET;
}

// FSM.ChangeState: the states' constructors and destructors (their lists shown; the options: the portraits hidden,
// the selection reset, saved on leaving them if they changed)
static void mainMenuChangeState(FeMenu* m, int state)
{
	if (gMainMenu.state == MAIN_MENU_OPTIONS && state != MAIN_MENU_OPTIONS && gOptionsChanged) { // (SaveOptionChanges)
		saveSettings();
		gOptionsChanged = false;
	}
	gMainMenu.state = state;
	const char* const groups[7] = { "MainMenuGroup", "DifficultyGroup", "OptionsGroup", "StartGameGroup", "ResetGameGroup",
	                                NULL, "SurvivalGroup" };
	for (int k = 0; k < 7; k++) {
		int g = groups[k] ? find(m, groups[k], -1) : -1;
		if (g >= 0)
			m->ctl[g].visible = k == state;
	}
	int portrait = find(m, "Portrait", -1);
	if (portrait >= 0) // (the crystal collection over it all)
		m->ctl[portrait].visible = state != MAIN_MENU_OPTIONS && state != MAIN_MENU_CRYSTALS;
	if (state == MAIN_MENU_SURVIVAL)
		gMainMenu.survivalSelection = 0; // (StateSurvivalGame: ResetSelection)
	if (state == MAIN_MENU_OPTIONS) {
		gMainMenu.optionSelection = gMainMenu.optionBase = 0;
		gOptionsChanged = false;
	}
	if (state == MAIN_MENU_START_GAME) { // (Continue disabled without stages in the save; ResetSelection)
		gMainMenu.continueEnabled = saveGet()->levelCount > 0;
		gMainMenu.startSelection = 0;
	}
	if (state == MAIN_MENU_RESET_GAME)
		gMainMenu.resetSelection = 0;
}

// Easing.Back.EaseOut
static float easeOutBack(double p)
{
	float num = (float)(1.0 - p);
	return (float)(1.0 - ((double)(num * num * num) - (double)num * sin((double)num * M_PI / 4.0)));
}

// PortraitAnim: the portrait and the characters in it, each from -300 after its own 0.1 to 0.2 s
typedef struct {
	int   ctl;
	float delay, timer;
} PortraitSlide;

static int portraitSlides(FeMenu* m, PortraitSlide* slides, int max)
{
	int count = 0, portrait = find(m, "Portrait", -1);
	for (int i = 0; portrait >= 0 && i < m->count && count < max; i++) {
		if (i != portrait && m->menu.controls[i].parent != portrait)
			continue;
		slides[count].ctl = i;
		slides[count].delay = 0.1f + 0.1f * (float)rand() / (float)RAND_MAX;
		slides[count].timer = 0.2f;
		m->ctl[i].dx = -300.0f - m->menu.controls[i].x;
		count++;
	}
	return count;
}

// MainMenu's popups (ContextManager.Popup, OkBack): the story reset's prompts (no title) and the modes' tutorials, once a
// session each (_showedArcadePopupThisSession, _showedSurvivalPopupThisSession: a title over the text)
enum { POPUP_FOR_RESET_STORY, POPUP_FOR_RESET_HEROES, POPUP_FOR_ARCADE, POPUP_FOR_SURVIVAL, POPUP_FOR_RESET_DEFAULTS };
typedef struct {
	FeMenu*     m;
	ButtonGlyph window;
	int         dialog, box, titleSection, titleText;
	int         forWhat; // (POPUP_FOR_*; -1: none shown)
	int         slot;    // (its menu's in gMenus; 0: 1, the screen's popup's)
} MainPopup;
static bool gShowedArcadePopup, gShowedSurvivalPopup;

// Popup.Show / PreparePopup: the text (and the title, its TitleSection shown only with one)
static void mainPopupShow(MainPopup* p, const char* title, const char* text, int forWhat)
{
	if (!p->m) {
		p->m = gMenus[p->slot ? p->slot : 1] = menuOpenEx("Popup", NULL, NULL);
		loadGlyph(&p->window, "WindowNinePatch");
		p->dialog = p->m ? find(p->m, "DialogControl", -1) : -1;
		p->box = p->m ? find(p->m, "ColoredBoxControl", -1) : -1;
		p->titleSection = p->m ? find(p->m, "TitleSection", -1) : -1;
		p->titleText = p->m ? find(p->m, "TitleText", p->titleSection) : -1;
		if (p->box >= 0)
			p->m->ctl[p->box].visible = false;
	}
	if (!p->m)
		return;
	if (p->titleSection >= 0)
		p->m->ctl[p->titleSection].visible = title && title[0];
	if (p->titleText >= 0)
		snprintf(p->m->ctl[p->titleText].text, sizeof(p->m->ctl[0].text), "%s", title ? title : "");
	if (p->dialog >= 0)
		setDialogText(p->m, p->dialog, text);
	p->forWhat = forWhat;
}

// Popup.Render: the overlay, then the window the text box's width (264) and its lines' height (12 each, 32 more), and
// the title section's with a title (from the window's top to its bar's bottom: 22 down to the Cursor "Center" bar, 9
// over its point, 19 high: 32), centered on the screen; the title section 22 down in it, the text 8 down from the
// window's top or the title section's bottom
static void mainPopupDraw(MainPopup* p, float ox, float oy)
{
	FeMenu* m = p->m;
	if (!m || p->forWhat < 0)
		return;
	int lines = p->dialog >= 0 && m->ctl[p->dialog].dialog ? m->ctl[p->dialog].dialog->lineCount : 1;
	bool titled = p->titleSection >= 0 && m->ctl[p->titleSection].visible;
	float title = titled ? 32.0f : 0.0f;
	float w = 264, h = (float)(lines * 12 + 32) + title;
	float wx = roundf(((float)HUD_W - w) / 2), wy = roundf(((float)HUD_H - h) / 2);
	if (p->dialog >= 0) {
		m->ctl[p->dialog].dx = wx - m->menu.controls[p->dialog].x;
		m->ctl[p->dialog].dy = wy + 8 + title - m->menu.controls[p->dialog].y;
	}
	if (titled) { // (TitleSection.Position.WithY(22 + the window's); its text where it is in it)
		float dy = wy + 22 - m->menu.controls[p->titleSection].y;
		m->ctl[p->titleSection].dy = dy;
		if (p->titleText >= 0)
			m->ctl[p->titleText].dy = dy;
	}
	if (p->box >= 0)
		C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, menuColor(m->menu.controls[p->box].boxColor));
	drawNinePatch(&p->window, 6, ox + wx, oy + wy, w, h);
	menuDraw(m, ox, oy);
}

// 1: picked (*difficulty), 0: back to the title, 2: Exit (ContextManager.Exit), 4: How To Play (the main menu's: story
// mode's, then back to the main menu), 6: joined a party (the dash's), -1: the app is closing. Achievements: its Turtle Lair, the Dojo only, there and
// back through StateFadeToSection (0.5 s out, the section switched, 0.5 s in). From the title
// (StateFadeToSection: the portraits sliding in under a 0.5 s fade in, the music once it's done) or back from the
// character select (the main menu's context again: a second's fade in, the music at once).
static int runMainMenu(C3D_RenderTarget* top, int* difficulty, int state, bool fromTitle)
{
	FeMenu* m = menuOpen("MainMenu",
	                     "Background,Header,MainMenuGroup,DifficultyGroup,OptionsGroup,StartGameGroup,ResetGameGroup,SurvivalGroup,Portrait,"
	                     "VersionNumber");
	gMenus[0] = m;
	if (!m)
		return aptMainLoop() ? 0 : -1;
	showVersionNumber(m);
	FeCtl* c = m->ctl;
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	m->drawSelection = drawMainMenuSelection;
	gMainMenu.mainList = find(m, "MainMenuSelection", -1);
	gMainMenu.startList = find(m, "StartGameSelection", -1);
	gMainMenu.resetList = find(m, "ResetGameSelection", -1);
	gMainMenu.difficultyList = find(m, "DifficultySelection", -1);
	gMainMenu.optionsList = find(m, "OptionsSelection", -1);
	gMainMenu.survivalList = find(m, "SurvivalMenuSelection", -1);
	gMainMenu.itemCount = 0;
	for (int k = 0; k < MAIN_ITEM_COUNT; k++)
		if (k != MAIN_ITEM_SURVIVAL || gSurvivalThere) {
			gMainMenu.items[gMainMenu.itemCount] = k;
			gMainMenu.itemIds[gMainMenu.itemCount++] = kMainItemIds[k];
		}
	if (gMainMenu.mainSelection >= gMainMenu.itemCount)
		gMainMenu.mainSelection = 0;
	gMainMenu.difficultySelection = *difficulty;
	gMainMenu.cursorSet = loadListAnim("anim/Menu/Common/Cursor/Cursor.anm", &gMainMenu.cursorFrame);
	gMainMenu.stripesSet = loadListAnim("anim/Menu/Common/Stripes/Stripes.anm", &gMainMenu.stripesFrame);
	gMainMenu.cursorLeftSet = loadListAnimNamed("anim/Menu/Common/Cursor/Cursor.anm", "Left", &gMainMenu.cursorLeft);
	gMainMenu.stripesLeftSet = loadListAnimNamed("anim/Menu/Common/Stripes/Stripes.anm", "Left", &gMainMenu.stripesLeft);
	loadGlyph(&gMainMenu.arrowLeft, "ArrowLeft");
	loadGlyph(&gMainMenu.arrowRight, "ArrowRight");
	if (!gOptionsLoaded)
		optionsFromSettings();
	// (the corner pieces at the 3DS screen's corners, as the button prompts are)
	int header = find(m, "Header", -1), footer = find(m, "Footer", -1);
	if (header >= 0) {
		c[header].dx = -ox;
		c[header].dy = -oy;
	}
	if (footer >= 0) {
		c[footer].dx = ox; // (from the game screen's corner, 480 - 40, to the 3DS's, 400)
		c[footer].dy = oy;
	}
	// (the options' lines a margin in from the 3DS screen's left, as the pause menu's; their title's text)
	if (gMainMenu.optionsList >= 0)
		c[gMainMenu.optionsList].dx = PAUSE_LIST_MARGIN - (ox + m->menu.controls[gMainMenu.optionsList].x);
	int optionsTitle = find(m, "MenuTitleHeader", -1);
	if (optionsTitle >= 0)
		snprintf(c[optionsTitle].text, sizeof(c[0].text), "%s", str("mnuOptions"));
	PortraitSlide slides[8];
	int slideCount = fromTitle ? portraitSlides(m, slides, 8) : 0;
	lairReset(); // (MainMenu.Init / Reset: its TurtleLair's)
	gMainMenu.state = -1;
	mainMenuChangeState(m, state);
	// (the menu's Popup, OkBack: opened as it's asked for)
	MainPopup popup = { .dialog = -1, .box = -1, .titleSection = -1, .titleText = -1, .forWhat = -1 };
	// StateFadeToSection: its next section, fading out to it (its parts switched in, RequestFadeIn(0.5), once faded
	// out) then in (ChangeState(it) once faded in); from the title, coming in already (the title's update going on
	// here: its parts' tick, its frame)
	enum { SECTION_NONE, SECTION_OUT, SECTION_IN } sectionPhase = fromTitle ? SECTION_IN : SECTION_NONE;
	int section = fromTitle ? state : -1;
	bool continuing = fromTitle, exiting = false;
	int result = -1, leaveResult = 0;
	gMainMenu.listLeft = false;
	if (!fromTitle) { // (the context's start: MainMenu.Reset, MainMenuSaveState's state, the menu's music)
		audioPlayMusic("MISC_Menu_Loop", "MISC_Menu_Intro", true, true, 1);
		ctxStartFromGame(top); // (from the game's loop: that switch's last update to finish)
	}
	menuBottomPicture(m, "Background", true); // (the city: its sky, buildings, statue, birds and clouds)
	while (aptMainLoop()) {
		bool ticked = true;
		u32 down = 0;
		if (!continuing) {
			hidScanInput();
			testScreen("mainmenu");
			ticked = ctxTick();
			down = ticked && !exiting ? hidKeysDown() : 0;
		}
		continuing = false;
		// (the multiplayer dash over the menu: its buttons while it's in)
		u32 dashDown = down;
		bool dashFocus = dashHasFocus(), popupUp = popup.forWhat >= 0;
		if (dashFocus)
			down = 0;
		bool toTitle = false;
		if (ticked && sectionPhase == SECTION_OUT && gContextFade.state == FADER_FADED_OUT) {
			// (StateFadeToSection, faded out: the next section's parts shown, the others hidden; the main menu's
			// portraits sliding in again; RequestFadeIn(0.5))
			gMainMenu.listLeft = false;
			if (section == MAIN_MENU_TITLE) {
				toTitle = true;
			} else if (section == MAIN_MENU_ACHIEVEMENTS && lairOpen(NULL, true)) {
				lairShow();
				mainMenuChangeState(m, section);
				lairBottomPicture(); // (the bottom screen: the lair's, while it's black)
			} else if (section == MAIN_MENU_CRYSTALS) {
				mainMenuChangeState(m, section);
				crystalsBottomPicture();
			} else {
				bool own = gMainMenu.state == MAIN_MENU_ACHIEVEMENTS || gMainMenu.state == MAIN_MENU_CRYSTALS;
				lairClose();
				crystalsClose();
				section = MAIN_MENU_MAIN;
				slideCount = portraitSlides(m, slides, 8);
				mainMenuChangeState(m, section);
				if (own) // (from the lair or the crystal collection: the city's picture again)
					menuBottomPicture(m, "Background", true);
			}
			contextFadeIn(0.5f);
			sectionPhase = SECTION_IN;
		} else if (ticked && sectionPhase == SECTION_IN && gContextFade.state == FADER_FADED_IN) {
			// (faded in: ChangeState(the section); StateMainMenu's constructor: the menu's music unless it's on)
			sectionPhase = SECTION_NONE;
			if (section == MAIN_MENU_MAIN && strcmp(audioCurrentMusic(), "MISC_Menu_Loop") != 0)
				audioPlayMusic("MISC_Menu_Loop", "MISC_Menu_Intro", true, true, 1);
			section = -1;
		}
		if (toTitle) { // (this update goes on in runTitle: the title's parts' tick, its frame)
			result = 0;
			break;
		}
		bool input = ticked && sectionPhase == SECTION_NONE && !gCtx.switching && !exiting;
		if (input && gMainMenu.state == MAIN_MENU_CRYSTALS && crystalsTick(FRAME_TIME, down)) {
			// (Cancel: the music stopped, hidden; StateCrystalCollection: StateFadeToSection to the main menu, its
			// constructor's music once it's faded in)
			section = MAIN_MENU_MAIN;
			sectionPhase = SECTION_OUT;
			contextFadeOut(0.5f, kCtxBlack);
			input = false;
			down = 0;
		}
		if (input && gMainMenu.state == MAIN_MENU_ACHIEVEMENTS && lairTick(FRAME_TIME, down)) {
			section = MAIN_MENU_MAIN; // (StateAchievements: hidden, the main menu next)
			sectionPhase = SECTION_OUT;
			contextFadeOut(0.5f, kCtxBlack);
			input = false;
		}
		if (input && popup.forWhat >= 0) {
			int what = popup.forWhat;
			if (down & KEY_A) {
				// (Popup.Accept: its ConfirmSound, none set; the button used up: the menu behind doesn't see it)
				if (what == POPUP_FOR_ARCADE) { // (ConfirmArcadeTutorial: GameMode Arcade, its menu: Normal selected)
					gMainMenu.story = false;
					gMainMenu.difficultySelection = 1;
					mainMenuChangeState(m, MAIN_MENU_DIFFICULTY);
				} else if (what == POPUP_FOR_SURVIVAL) { // (ConfirmSurvivalTutorial: GameMode Survival, SurvivalGame)
					gMainMenu.story = false;
					mainMenuChangeState(m, MAIN_MENU_SURVIVAL);
				} else if (what == POPUP_FOR_RESET_DEFAULTS) { // (ConfirmResetToDefaults: Accept)
					resetOptionsToDefaults();
					// (the port's: saved at once. The game's isn't saved unless something changes after it: going back to
					// its options state clears Options.HaveChanged)
					saveSettings();
					gOptionsChanged = false;
				} else {
					// ConfirmedResetGamePopup / ConfirmedResetHeroProgressionPopup: the save reset (the heroes' power
					// levels too for the second), then the difficulty (Normal selected)
					SaveGame* s = saveGet();
					saveResetStory(s);
					if (what == POPUP_FOR_RESET_HEROES)
						saveResetHeroes(s);
					saveWrite();
					gMainMenu.difficultySelection = 1;
					mainMenuChangeState(m, MAIN_MENU_DIFFICULTY);
				}
				popup.forWhat = -1;
			} else if (down & KEY_B) { // (Back: the popup gone; the reset's, back to its list's first item)
				// (Popup.Cancel: its CancelSound, none set)
				if (what == POPUP_FOR_RESET_STORY || what == POPUP_FOR_RESET_HEROES)
					gMainMenu.resetSelection = 0;
				popup.forWhat = -1;
			}
			// (ConfirmResetToDefaults backed out of: the options' state again, its selection kept. The game's StateOptions
			// constructor clears Options.HaveChanged there, so what changed before isn't saved on leaving; the port keeps
			// it, saved on leaving the options as usual)
			down = 0;
		}
		if (input && gMainMenu.state != MAIN_MENU_ACHIEVEMENTS && gMainMenu.state != MAIN_MENU_CRYSTALS) {
			// (SelectionMenuControl.MoveUp / MoveDown: wrapping, its MoveSound; Accept: its ConfirmSound; Cancel: the
			// menu's CancelSound)
			int optionList[OPTION_COUNT];
			int* sel = gMainMenu.state == MAIN_MENU_MAIN ? &gMainMenu.mainSelection
			         : gMainMenu.state == MAIN_MENU_SURVIVAL ? &gMainMenu.survivalSelection
			         : gMainMenu.state == MAIN_MENU_DIFFICULTY ? &gMainMenu.difficultySelection
			         : gMainMenu.state == MAIN_MENU_START_GAME ? &gMainMenu.startSelection
			         : gMainMenu.state == MAIN_MENU_RESET_GAME ? &gMainMenu.resetSelection : &gMainMenu.optionSelection;
			int count = gMainMenu.state == MAIN_MENU_MAIN ? gMainMenu.itemCount : gMainMenu.state == MAIN_MENU_SURVIVAL ? 2
			          : gMainMenu.state == MAIN_MENU_DIFFICULTY ? 3
			          : gMainMenu.state == MAIN_MENU_START_GAME ? (gMainMenu.continueEnabled ? 2 : 1)
			          : gMainMenu.state == MAIN_MENU_RESET_GAME ? 2 : optionItems(true, optionList);
			if (down & KEY_UP) {
				*sel = (*sel + count - 1) % count;
				if (gMainMenu.state == MAIN_MENU_OPTIONS)
					optionsUpdateBase(*sel, &gMainMenu.optionBase, count);
				playSound("Menus\\MainMenu_Move");
			} else if (down & KEY_DOWN) {
				*sel = (*sel + 1) % count;
				if (gMainMenu.state == MAIN_MENU_OPTIONS)
					optionsUpdateBase(*sel, &gMainMenu.optionBase, count);
				playSound("Menus\\MainMenu_Move");
			} else if (gMainMenu.state == MAIN_MENU_OPTIONS && (down & (KEY_LEFT | KEY_RIGHT))) {
				changeOption(optionList[gMainMenu.optionSelection], (down & KEY_RIGHT) ? 1 : -1);
			} else if (down & KEY_A) {
				playSound("Menus\\MainMenu_Confirm");
				if (gMainMenu.state == MAIN_MENU_MAIN) {
					int item = gMainMenu.items[gMainMenu.mainSelection];
					if (item == MAIN_ITEM_STORY) { // (GameMode Story: StartGame)
						gMainMenu.story = true;
						mainMenuChangeState(m, MAIN_MENU_START_GAME);
					} else if (item == MAIN_ITEM_ARCADE && !gShowedArcadePopup) { // (its tutorial, the first time)
						mainPopupShow(&popup, str("mnuArcadeTutorialTitle"), str("mnuArcadeTutorial"), POPUP_FOR_ARCADE);
						gShowedArcadePopup = true;
					} else if (item == MAIN_ITEM_ARCADE) { // (Arcade, then its Start Game: Normal selected)
						gMainMenu.story = false;
						gMainMenu.difficultySelection = 1;
						mainMenuChangeState(m, MAIN_MENU_DIFFICULTY);
					} else if (item == MAIN_ITEM_SURVIVAL && !gShowedSurvivalPopup) { // (its tutorial, the first time)
						mainPopupShow(&popup, str("mnuSurvivalTitle"), str("mnuSurvivalTutorial"), POPUP_FOR_SURVIVAL);
						gShowedSurvivalPopup = true;
					} else if (item == MAIN_ITEM_SURVIVAL) { // (GameMode Survival: SurvivalGame)
						gMainMenu.story = false;
						mainMenuChangeState(m, MAIN_MENU_SURVIVAL);
					} else if (item == MAIN_ITEM_HOW_TO_PLAY) {
						// (HowToPlay.ReturnToMainMenu, GameMode Story: SwitchToContext(HowToPlay, 1 s, black))
						leaveResult = 4;
						ctxSwitch(1, true);
					} else if (item == MAIN_ITEM_ACHIEVEMENTS) {
						// (TurtleLair.Show: its music at once; StateFadeToSection, the music not faded)
						audioPlayMusic("MISC_Turtle_Lair_Loop", "MISC_Turtle_Lair_Intro", true, true, 1);
						section = MAIN_MENU_ACHIEVEMENTS;
						sectionPhase = SECTION_OUT;
						gMainMenu.listLeft = true; // (StateMainMenu's destructor)
						contextFadeOut(0.5f, kCtxBlack);
					} else if (item == MAIN_ITEM_OPTIONS) {
						mainMenuChangeState(m, MAIN_MENU_OPTIONS);
					} else { // (ContextManager.Exit(1 s, black): RequestFadeOut, the music with it)
						exiting = true;
						leaveResult = 2;
						contextFadeOut(1, kCtxBlack);
						audioStopMusic(1);
					}
				} else if (gMainMenu.state == MAIN_MENU_SURVIVAL) {
					if (gMainMenu.survivalSelection == 0) {
						// (Start Game: ResetSurvival, not kids mode, DifficultySetting Normal, SwitchToContext(CharacterSelect,
						// 1 s, black))
						*difficulty = 1;
						leaveResult = 5;
						ctxSwitch(1, true);
					} else if (crystalsOpen()) { // (Crystal Collection: Reset, Show, StateFadeToSection to it)
						section = MAIN_MENU_CRYSTALS;
						sectionPhase = SECTION_OUT;
						gMainMenu.listLeft = true; // (StateSurvivalGame's destructor)
						contextFadeOut(0.5f, kCtxBlack);
					}
				} else if (gMainMenu.state == MAIN_MENU_DIFFICULTY) { // (DifficultySetting, SwitchToContext(CharacterSelect, 1 s))
					*difficulty = gMainMenu.difficultySelection;
					if (gMainMenu.story) { // (the save's StoryDifficulty; a new story)
						saveGet()->storyDifficulty = gMainMenu.difficultySelection;
						gMainMenuStoryNew = true;
					}
					leaveResult = gMainMenu.story ? 3 : 1;
					ctxSwitch(1, true);
				} else if (gMainMenu.state == MAIN_MENU_START_GAME) {
					bool cont = gMainMenu.continueEnabled && gMainMenu.startSelection == 0;
					if (cont) { // (Continue: the save's difficulty, the character select)
						*difficulty = saveGet()->storyDifficulty;
						gMainMenuStoryNew = false;
						leaveResult = 3;
						ctxSwitch(1, true);
					} else if (saveGet()->levelCount == 0) { // (New Game, nothing saved: the difficulty)
						gMainMenu.difficultySelection = 1;
						mainMenuChangeState(m, MAIN_MENU_DIFFICULTY);
					} else { // (New Game over a saved story: ResetGame)
						mainMenuChangeState(m, MAIN_MENU_RESET_GAME);
					}
				} else if (gMainMenu.state == MAIN_MENU_RESET_GAME) {
					// (the reset's popup: mnuResetStoryPrompt, or mnuResetPowerLevelsPrompt for the power levels too)
					mainPopupShow(&popup, NULL,
					              str(gMainMenu.resetSelection == 0 ? "mnuResetStoryPrompt" : "mnuResetPowerLevelsPrompt"),
					              gMainMenu.resetSelection == 0 ? POPUP_FOR_RESET_STORY : POPUP_FOR_RESET_HEROES);
				} else if (gMainMenu.state == MAIN_MENU_OPTIONS && optionList[gMainMenu.optionSelection] == OPTION_RESET) {
					// (ResetToDefaultsSelected: its popup, OkBack, no title)
					mainPopupShow(&popup, NULL, str("mnuConfirmResetToDefaults"), POPUP_FOR_RESET_DEFAULTS);
				}
			} else if (down & KEY_B) {
				playSound("Menus\\MainMenu_Back");
				if (gMainMenu.state == MAIN_MENU_MAIN) {
					// (to the title: ToggleMenuActions(false), StateFadeToSection: RequestFadeOut(0.5), the music left on:
					// the title's StopMusic stops it)
					section = MAIN_MENU_TITLE;
					sectionPhase = SECTION_OUT;
					gMainMenu.listLeft = true; // (StateMainMenu's destructor)
					contextFadeOut(0.5f, kCtxBlack);
				} else if (gMainMenu.state == MAIN_MENU_DIFFICULTY && gMainMenu.story) { // (story's: StartGame)
					mainMenuChangeState(m, MAIN_MENU_START_GAME);
				} else if (gMainMenu.state == MAIN_MENU_RESET_GAME) {
					mainMenuChangeState(m, MAIN_MENU_START_GAME);
				} else { // (the options, the difficulty select (Arcade's menu, here the main menu): the main menu)
					mainMenuChangeState(m, MAIN_MENU_MAIN);
				}
			}
		}
		if (ticked) {
			// (MainMenu.Tick: the portraits sliding in, Easing.EaseOut(-300, 0, Back))
			for (int k = 0; k < slideCount; k++) {
				if (slides[k].delay > 0) {
					slides[k].delay -= FRAME_TIME;
					continue;
				}
				slides[k].timer = fmaxf(slides[k].timer - FRAME_TIME, 0);
				float num = 1.0f - slides[k].timer / 0.2f;
				float px = (float)(-300.0 + 300.0 * (double)easeOutBack(num));
				c[slides[k].ctl].dx = px - m->menu.controls[slides[k].ctl].x;
			}
			menuTick(m, FRAME_TIME);
		}
		// (ToggleMenuActions: the dash with the menu's buttons, not over the lair's or the crystal collection's; no party made
		// from here (DisableGameCreation: there's no mode yet), one joined)
		bool dashOver = sectionPhase == SECTION_NONE && gMainMenu.state != MAIN_MENU_ACHIEVEMENTS && gMainMenu.state != MAIN_MENU_CRYSTALS;
		dashShow(dashOver, false, 1);
		bool leaving = gCtx.switching || gCtx.switched || exiting;
		if (leaving)
			dashLeaving();
		if (dashTick(dashDown, input && dashOver && !popupUp && popup.forWhat < 0 && !leaving) && !leaving) {
			leaveResult = 6; // (its host's character select)
			ctxSwitch(1, true);
		}
		ctxAudioTick();
		frameBegin(top);
		menuDraw(m, ox, oy);
		if (gMainMenu.state == MAIN_MENU_ACHIEVEMENTS) // (its section's Render: the lair, under the menu's prompts)
			lairDraw();
		if (gMainMenu.state == MAIN_MENU_CRYSTALS) // (the crystal collection over the main menu, its own prompts)
			crystalsDraw();
		mainPopupDraw(&popup, ox, oy);
		// (ToggleMenuActions; ButtonDisplay drawn unless DisableInput: StateFadeToSection's; the options: Cancel only,
		// Accept too on an item with a SelectCallback: Reset to defaults)
		// (TurtleLair.Show: Cancel only, in the main menu locked in its dojo: no LB / RB)
		if (gMainMenu.state != MAIN_MENU_CRYSTALS && sectionPhase == SECTION_NONE && !dashHasFocus())
			drawPrompts(gMainMenu.state != MAIN_MENU_ACHIEVEMENTS &&
			            (gMainMenu.state != MAIN_MENU_OPTIONS || mainOptionIsReset()), true);
		dashDraw();
		frameEndCtx();
		if (gCtx.switched) {
			result = leaveResult;
			break;
		}
		if (exiting && gContextFade.state == FADER_FADED_OUT) { // (Exit: the app closes once it's faded out)
			result = leaveResult;
			break;
		}
	}
	ctxEnd();
	bottomPictureDone();
	dashShow(false, false, 1);
	mainMenuChangeState(m, MAIN_MENU_MAIN); // (the options saved, if left by closing)
	lairClose();
	crystalsClose();
	freeGlyph(&gMainMenu.arrowLeft);
	freeGlyph(&gMainMenu.arrowRight);
	freeGlyph(&popup.window);
	gMenus[0] = gMenus[1] = NULL;
	menuClose(popup.m);
	menuClose(m);
	freeUnusedSets();
	return result;
}

// ---- The world map's HUD (WorldMap's menu, Menu/Project/WorldMap: the episode header, the level overview, the
// player's panel, the buttons and the accept button over the vehicle; the leave popup) ----

static struct {
	FeMenu*     m;
	FeMenu*     popup;
	ButtonGlyph buttonR, buttonX, window;
	int         header, episodeNumber, episodeTitle, overview, challengesValue, collectiblesValue, bestTime, bestTimeValue;
	int         buttons, buttonPan, buttonLair, footer, sideOverview, sideReveal, accept, acceptButton, panel, characterSelect;
	int         sideDescription, revealTitle, revealDescription, revealImage, revealShadow;
	int         popupDialog, popupBox;
	bool        popupOpen;
	char        hero[24]; // the map's character (CharacterInfo.InternalName: its HeroInfo in the save)
	bool        pickLoaded; // (the heroes' panels loaded: this 3DS's player picking its hero on the map)
} gMap;

// (its NinePatchControls, the window's: WindowNinePatch, 8 px margins, Size as the box)
static void mapNinePatch(FeMenu* m, int i, float x, float y)
{
	const MenuControlData* d = &m->menu.controls[i];
	drawNinePatch(&gMap.window, 8, x + (float)d->box[0], y + (float)d->box[1], (float)d->box[2], (float)d->box[3]);
}

// Shows or hides a control (-1: none)
static void mapShow(int i, bool visible)
{
	if (i >= 0)
		gMap.m->ctl[i].visible = visible;
}

static void mapText(int i, const char* text)
{
	if (i >= 0)
		snprintf(gMap.m->ctl[i].text, sizeof(gMap.m->ctl[i].text), "%s", text);
}

// CharacterSelectionPanel (WorldMap mode) of this 3DS's player, Panel0 (the port's one panel: a 3DS has one player):
// UpdateCharacterSelection, the hero's panel in its palette row (this 3DS's Force classic palette option: the first),
// its full name and its power level (the value's frame, paused); picking (StateSelectCharacter): the arrows, the
// palette's and its square too unless the classic one's forced, no hero yet (its side missions' rewards none); else
// ready (StateReady: none of them)
static void mapPanelShow(const FeChar* ch, int palette, bool picking)
{
	FeMenu* m = gMap.m;
	if (!m || gMap.panel < 0)
		return;
	int row = gForceClassicPalette || palette < 1 ? 1 : palette;
	mapShow(find(m, "PressToJoin", gMap.panel), false);
	int group = find(m, "CharacterSelectGroup", gMap.panel);
	mapShow(group, true);
	mapShow(find(m, "OnlineName", group), false);
	mapShow(find(m, "ArrowLeft", group), picking);
	mapShow(find(m, "ArrowRight", group), picking);
	mapShow(find(m, "ArrowsPalette", group), picking && !gForceClassicPalette);
	mapShow(find(m, "PaletteSquare", group), picking && !gForceClassicPalette);
	snprintf(gMap.hero, sizeof(gMap.hero), "%s", ch && !picking ? ch->internalName : "");
	int panel = find(m, "CharacterPanel", group), square = find(m, "PaletteSquare", group);
	if (ch && panel >= 0) {
		char path[128], anim[40];
		snprintf(path, sizeof(path), "anim/Menu/WorldMap/PlayerPanels/%s/%s.anm", ch->internalName, ch->internalName);
		ctlSetSet(&m->ctl[panel], path, row);
		snprintf(anim, sizeof(anim), "Panel%s", ch->internalName);
		for (char* p = anim + 5; *p; p++)
			*p = (char)tolower((unsigned char)*p);
		ctlPlay(&m->ctl[panel], anim);
	}
	if (ch && square >= 0 && picking) { // (its AnimationPath the hero's HUD panel's, in the same row)
		char path[128];
		snprintf(path, sizeof(path), "anim/HUD/PlayerHUD/%s/%s.anm", ch->internalName, ch->internalName);
		ctlSetSet(&m->ctl[square], path, row);
		ctlPlay(&m->ctl[square], "Palettesquare");
	}
	mapText(find(m, "CharacterName", group), ch ? ch->fullName : "");
	int value = find(m, "PowerValue", group);
	const SaveHero* hero = ch ? saveHero(saveGet(), ch->internalName) : NULL; // (Save.Heroes[...].PowerLevel)
	if (value >= 0 && m->ctl[value].set >= 0) {
		animatorSetFrame(&m->ctl[value].anim, hero ? hero->powerLevel : 0);
		m->ctl[value].anim.paused = true;
	}
}

void mapHudPanel(int hero, int palette, bool picking)
{
	if (!gMap.m || hero < 0 || hero >= gCharCount)
		return;
	if (picking && !gMap.pickLoaded) { // (every hero's panels now: no SD card read as the player goes through them)
		gMap.pickLoaded = true;
		for (int i = 0; i < gCharCount; i++) {
			char path[128];
			snprintf(path, sizeof(path), "anim/Menu/WorldMap/PlayerPanels/%s/%s.anm", gChars[i].internalName, gChars[i].internalName);
			preloadSet(path, 1);
			snprintf(path, sizeof(path), "anim/HUD/PlayerHUD/%s/%s.anm", gChars[i].internalName, gChars[i].internalName);
			preloadSet(path, 1);
		}
	}
	mapPanelShow(&gChars[hero], palette, picking);
}

bool mapHudOpen(const char* animProject, int palette)
{
	memset(&gMap, 0, sizeof(gMap));
	if (!loadFrontendData()) {
		freeFrontendData();
		return false;
	}
	loadGlyph(&gButtonA, "ButtonA");
	loadGlyph(&gButtonB, "ButtonB");
	loadGlyph(&gMap.buttonR, "ButtonRB");
	loadGlyph(&gMap.buttonX, "ButtonX");
	loadGlyph(&gMap.window, "WindowNinePatch");
	FeMenu* m = gMap.m = gMenus[0] = menuOpen("WorldMap", NULL);
	gMap.popup = gMenus[1] = menuOpenEx("Popup", NULL, POPUP_SKIP);
	if (!m) {
		mapHudClose();
		return false;
	}
	gMap.header = find(m, "Header", -1);
	gMap.episodeNumber = find(m, "EpisodeNumber", -1);
	gMap.episodeTitle = find(m, "EpisodeTitle", -1);
	gMap.overview = find(m, "StoryLevelOverview", -1);
	gMap.challengesValue = find(m, "StoryChallengesValue", -1);
	gMap.collectiblesValue = find(m, "StoryCollectiblesSecretsValue", -1);
	gMap.bestTime = find(m, "StoryBestTime", -1);
	gMap.bestTimeValue = find(m, "StoryBestTimeValue", -1);
	gMap.buttons = find(m, "ButtonsGroup", -1);
	gMap.buttonPan = find(m, "ButtonPan", -1);
	gMap.buttonLair = find(m, "ButtonEnterLair", -1);
	gMap.footer = find(m, "Footer", -1);
	gMap.sideOverview = find(m, "SideMissionOverview", -1);
	gMap.sideReveal = find(m, "SideMissionReveal", -1);
	gMap.sideDescription = find(m, "SideMissionDescription", gMap.sideOverview);
	gMap.revealTitle = find(m, "SideMissionRevealTitle", gMap.sideReveal);
	gMap.revealDescription = find(m, "SideMissionRevealDescription", gMap.sideReveal);
	gMap.revealImage = find(m, "SideMissionRevealImage", gMap.sideReveal);
	gMap.revealShadow = find(m, "SideMissionNPCShadow", gMap.sideReveal);
	m->drawNinePatch = mapNinePatch;
	gMap.accept = find(m, "AcceptGroup", -1);
	gMap.acceptButton = find(m, "AcceptButtonControl", -1);
	gMap.characterSelect = find(m, "CharacterSelect", -1);
	gMap.panel = find(m, "Panel0", -1);
	// Init / PostReset: the header, the overviews and the reveal hidden; the online search isn't the port's (its
	// button hidden). One player: Panel0 only, as it's ready (its character
	// group shown, no join prompt, no arrows).
	mapShow(gMap.header, false);
	mapShow(gMap.episodeNumber, false);
	mapShow(gMap.overview, false);
	mapShow(gMap.sideOverview, false);
	mapShow(gMap.sideReveal, false);
	mapShow(find(m, "ButtonFindPlayers", -1), false);
	mapShow(gMap.accept, false);
	for (int k = 1; k < MAX_PANELS; k++) {
		char name[8];
		snprintf(name, sizeof(name), "Panel%d", k);
		mapShow(find(m, name, -1), false);
	}
	const FeChar* ch = NULL;
	for (int i = 0; i < gCharCount && !ch; i++)
		if (!strcmp(gChars[i].animProject, animProject))
			ch = &gChars[i];
	mapPanelShow(ch, palette, false);
	if (gMap.popup) {
		gMap.popupDialog = find(gMap.popup, "DialogControl", -1);
		gMap.popupBox = find(gMap.popup, "ColoredBoxControl", -1);
		if (gMap.popupBox >= 0)
			gMap.popup->ctl[gMap.popupBox].visible = false;
		if (gMap.popupDialog >= 0)
			setDialogText(gMap.popup, gMap.popupDialog, str("mnuConfirmExitWorldMap"));
	}
	return true;
}

void mapHudLevel(int stage, const char* challenges, const char* collectibles, const char* bestTime)
{
	if (!gMap.m)
		return;
	// WorldMap.UpdateLevelOverview: the episode's number (lvlEpisodeNumber with it) and its name, the challenges done
	// at this difficulty, the cameos and collectibles found, the best time if there's one
	char text[64], id[24];
	const char* format = str("lvlEpisodeNumber");
	const char* at = strstr(format, "{0}");
	if (at)
		snprintf(text, sizeof(text), "%.*s%02d%s", (int)(at - format), format, stage, at + 3);
	else
		snprintf(text, sizeof(text), "%s", format);
	mapText(gMap.episodeNumber, text);
	snprintf(id, sizeof(id), "lvlEpisodeName%02d", stage);
	mapText(gMap.episodeTitle, str(id));
	mapText(gMap.challengesValue, challenges);
	mapText(gMap.collectiblesValue, collectibles);
	mapShow(gMap.bestTime, bestTime != NULL);
	mapShow(gMap.bestTimeValue, bestTime != NULL);
	mapText(gMap.bestTimeValue, bestTime ? bestTime : "");
}

void mapHudSideMission(const char* npc)
{
	if (!gMap.m)
		return;
	char id[64];
	mapText(gMap.episodeNumber, str("mnuSideMission"));
	snprintf(id, sizeof(id), "mnuNPC%sSideMissionTitle", npc);
	mapText(gMap.episodeTitle, str(id));
	snprintf(id, sizeof(id), "mnuNPC%sSideMissionOverview", npc);
	if (gMap.sideDescription >= 0)
		setDialogText(gMap.m, gMap.sideDescription, str(id));
}

void mapHudReveal(const char* npc, bool ready, const char* imageSet)
{
	if (!gMap.m)
		return;
	char id[64];
	snprintf(id, sizeof(id), "mnuNPC%sSideMissionTitle", npc);
	if (gMap.revealTitle >= 0) // (mnuNPCSideMissionRevealTitle: its own text)
		mapText(gMap.revealTitle, ready ? str(id) : gMap.m->menu.controls[gMap.revealTitle].text);
	snprintf(id, sizeof(id), ready ? "mnuNPC%sSideMissionReadyDesc" : "mnuNPC%sSideMissionRevealDesc", npc);
	if (gMap.revealDescription >= 0)
		setDialogText(gMap.m, gMap.revealDescription, str(id));
	if (gMap.revealImage >= 0 && imageSet && imageSet[0]) { // (AnimationPath, then its Idle replayed)
		FeCtl* c = &gMap.m->ctl[gMap.revealImage];
		ctlSetSet(c, imageSet, 1);
		ctlPlay(c, "Idle");
		animatorReplay(&c->anim);
	}
	if (gMap.revealShadow >= 0 && gMap.m->ctl[gMap.revealShadow].set >= 0) {
		FeCtl* c = &gMap.m->ctl[gMap.revealShadow];
		animLoadAnimSheets(&gSets[c->set].view, c->anim.anim);
	}
}

void mapHudTick(float dt)
{
	if (gMap.m)
		menuTick(gMap.m, dt);
}

// (the 3DS's: the Turtle Lair prompt's right edge this far left of Pan Camera's, about 17 px between its text and the R
// button. The game centers it on its place, 40 px from Pan Camera, which looked too far apart on the smaller screen)
#define MAP_LAIR_GAP 12.0f

// ButtonControl.Render: the action's button, then its text (upper case) with a drop shadow under it, the two placed at
// x, y by `alignment` (0 left, 1 centered, 2 right: the control's Alignement; GetWidth: the text's width, the button's
// and 2)
static void mapDrawButton(const ButtonGlyph* g, int i, float x, float y, int alignment)
{
	const MenuControlData* d = &gMap.m->menu.controls[i];
	const GameFont* f = font(d->font);
	if (!g->ok || !f)
		return;
	char text[64];
	snprintf(text, sizeof(text), "%s", d->text);
	upper(text);
	float width = fontMeasureWidth(f, text) + (float)g->w + 2;
	if (alignment == 1)
		x -= (float)((int)width / 2);
	else if (alignment == 2)
		x -= width;
	float tx = x + (float)g->w + kTextOffset[0], ty = y + kTextOffset[1];
	if (d->dropShadowOffset[0] != 0 || d->dropShadowOffset[1] != 0)
		menuDrawTextAligned(f, text, tx + d->dropShadowOffset[0], ty + d->dropShadowOffset[1], 0, 1,
		                    menuColor(d->dropShadowColor), menuColor(d->outlineColor));
	menuDrawTextAligned(f, text, tx, ty, 0, 1, menuColor(d->textColor), menuColor(d->outlineColor));
	// (RenderButtonCombo at the control's place less half the text and button heights' difference, rounded up; the
	// button's bottom a pixel above that: ButtonRender.Render, HeightFromBaseLine - BaseLine 0 for a GameFont. No
	// quarter-height drop: that's ButtonDisplay's)
	float th = (float)fontGlyphHeight(f, 'A');
	float by = -ceilf((th - (float)g->h) / 2.0f);
	drawGlyph(g, x, floorf(y + by) - (float)g->h - 1);
}

// Draws a control and what's in it (the shown ones) dx, dy from their places
static void mapDrawPart(int part, float dx, float dy)
{
	FeMenu* m = gMap.m;
	if (part < 0 || !shown(m, part))
		return;
	bool* keep = malloc((size_t)m->count);
	if (!keep)
		return;
	// (the menu's draw, with everything but the part and the controls it's in hidden for it)
	for (int i = 0; i < m->count; i++) {
		keep[i] = m->ctl[i].visible;
		bool mine = i == part || menuIsInside(&m->menu, i, part);
		bool above = false;
		for (int k = part, guard = 0; k >= 0 && guard < 16 && !above; k = m->menu.controls[k].parent, guard++)
			above = k == i;
		if (mine) {
			m->ctl[i].dx += dx;
			m->ctl[i].dy += dy;
		} else if (!above) {
			m->ctl[i].visible = false;
		}
	}
	menuDraw(m, 0, 0);
	for (int i = 0; i < m->count; i++) {
		m->ctl[i].visible = keep[i];
		if (i == part || menuIsInside(&m->menu, i, part)) {
			m->ctl[i].dx -= dx;
			m->ctl[i].dy -= dy;
		}
	}
	free(keep);
}

void mapHudDraw(const MapHudView* v)
{
	FeMenu* m = gMap.m;
	if (!m)
		return;
	// The game's 480x270 screen on the 3DS's 400x240: the parts at its left and top edges stay there, the ones at its
	// right and bottom move in to the 3DS screen's
	const float right = (float)(SCREEN_W - HUD_W), bottom = (float)(SCREEN_H - HUD_H);
	mapShow(gMap.header, v->header);
	mapShow(gMap.episodeNumber, v->header);
	mapShow(gMap.overview, v->overview);
	mapShow(gMap.sideOverview, v->sideOverview);
	mapShow(gMap.sideReveal, v->reveal);
	mapShow(gMap.buttons, v->buttons);
	mapDrawPart(gMap.footer, right, bottom);
	mapDrawPart(gMap.header, 0, 0);
	mapDrawPart(gMap.overview, 0, 0);
	mapDrawPart(gMap.sideOverview, 0, 0);
	mapDrawPart(gMap.characterSelect, right, 0);
	if (v->buttons && gMap.buttonPan >= 0 && gMap.buttonLair >= 0) {
		const MenuControlData* pan = &m->menu.controls[gMap.buttonPan];
		const MenuControlData* lair = &m->menu.controls[gMap.buttonLair];
		float panX = right + pan->x;
		mapDrawButton(&gMap.buttonR, gMap.buttonPan, panX, bottom + pan->y, pan->alignment);
		// (ButtonEnterLair: X, the Turtle Lair, shown with the group; its right edge MAP_LAIR_GAP left of Pan Camera)
		mapDrawButton(&gMap.buttonX, gMap.buttonLair, panX - MAP_LAIR_GAP, bottom + lair->y, 2);
	}
	mapDrawPart(gMap.sideReveal, right / 2, bottom / 2); // (over everything: in the middle of the screen)
	if (v->revealPrompt)
		drawPrompts(true, false);
	if (v->accept && gMap.accept >= 0 && gMap.acceptButton >= 0 && gButtonA.ok) {
		// (AcceptGroup at the vehicle's screen position, its button in it centered: no text)
		const MenuControlData* g = &m->menu.controls[gMap.accept];
		const MenuControlData* b = &m->menu.controls[gMap.acceptButton];
		float x = v->acceptX + (b->x - g->x) - (float)((int)((float)gButtonA.w + 2) / 2);
		float y = v->acceptY + (b->y - g->y);
		float by = (float)(int)((float)gButtonA.h / 4.0f) + kButtonOffset[1];
		drawGlyph(&gButtonA, x, floorf(y + by) - (float)gButtonA.h - 1);
	}
	if (gMap.popupOpen && gMap.popup) {
		// Popup.Show (OkBack): the overlay, then the window the text box's width (264) and its lines' height (12 each,
		// 32 more) centered on the screen, the text 8 px down in it; the prompts
		FeMenu* p = gMap.popup;
		int d = gMap.popupDialog;
		int lines = d >= 0 && p->ctl[d].dialog ? p->ctl[d].dialog->lineCount : 1;
		float w = 264, h = (float)(lines * 12 + 32);
		float wx = roundf(((float)HUD_W - w) / 2), wy = roundf(((float)HUD_H - h) / 2);
		float ox = right / 2, oy = bottom / 2;
		if (d >= 0) {
			p->ctl[d].dx = wx - p->menu.controls[d].x;
			p->ctl[d].dy = wy + 8 - p->menu.controls[d].y;
		}
		if (gMap.popupBox >= 0)
			C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H, menuColor(p->menu.controls[gMap.popupBox].boxColor));
		drawNinePatch(&gMap.window, 6, ox + wx, oy + wy, w, h); // (the popup's: 6 px margins)
		menuDraw(p, ox, oy);
		drawPrompts(true, true);
	}
}

void mapHudPopup(bool open) { gMap.popupOpen = open; }

void mapHudClose(void)
{
	gMenus[0] = gMenus[1] = NULL;
	menuClose(gMap.m);
	menuClose(gMap.popup);
	freeGlyph(&gButtonA);
	freeGlyph(&gButtonB);
	freeGlyph(&gMap.buttonR);
	freeGlyph(&gMap.buttonX);
	freeGlyph(&gMap.window);
	freeAllSets();
	freeFrontendData();
	memset(&gMap, 0, sizeof(gMap));
}

// ---- The side mission menu (SideMissionMenu: Menu/Project/SideMission, over the world map) ----

enum { SM_HIDDEN, SM_IDLE, SM_COUNTDOWN, SM_DELAY_CELEBRATE, SM_CELEBRATE, SM_COMPLETE };

#define SIDE_DELAY_COUNT_ANIM 0.12f
#define SIDE_CELEBRATION_TIME 3.0f
// The game's 480x270 on the 3DS's 400x240, everything in frame and nothing scaled: the background and the completed
// message centered, the corner pieces at the screen's corners; the speech bubble and the info window side by side 4 px
// from the screen's edges and from each other: the window SIDE_NARROW px narrower, the stripes and values at its right
// moved in with its edge, the completed stripe and its text kept at its middle; the NPCs under the bubble's tip, the
// Punk Frogs' leftmost (Napoleon, 28 px left of his place at 31) at the screen's edge
#define SIDE_LEFT   (-12.0f) // (the bubble's left edge, 16, at 4)
#define SIDE_NPCS   (-3.0f)
#define SIDE_NARROW 24

static struct {
	FeMenu*         m;
	ButtonGlyph     bubble, tip;
	int             state;
	bool            changed; // (the state changed this tick: FSM.HasChanged, no input then)
	int             background, title, description, itemsDesc, itemsValue, itemsStripe, reward, rewardValue;
	int             infoGroup, completedMessage, completedReward, completeStripe, npcs;
	SideMissionInfo info;
	char            npc[16], collectibleName[64];
	int             countAnim;
	float           localTimer, celebrationTimer;
} gSide;

// string.Format with one argument
static void format1(char* out, size_t max, const char* fmt, const char* arg)
{
	const char* at = strstr(fmt, "{0}");
	if (at)
		snprintf(out, max, "%.*s%s%s", (int)(at - fmt), fmt, arg, at + 3);
	else
		snprintf(out, max, "%s", fmt);
}

#include "frontend_party.inl"

// ---- The pause menu's dash (MainHUD's paused MultiDash: the game open to another 3DS joining it as it goes) ----
//
// Its button's drawn over the pause (Y: Party Up, or the party's state) without the dash: the dash is loaded once Y's
// pressed (its sheets as they're drawn: the stage's memory) and freed as the pause closes, the party going on.

static bool gPauseDash; // (loaded in this pause)

static bool pauseDashUpdate(u32 down, const PauseInfo* info, bool pausedState)
{
	if (!gPauseDash) {
		if (!info->partyUp || !pausedState || !(down & KEY_Y))
			return false;
		dashLoad(false);
		if (!dashThere())
			return true;
		gPauseDash = true;
		if (partyState() == PARTY_OFFLINE) { // (a party made here: the game's mode's; story mode's, this 3DS's save in it)
			partySetMode(info->survival ? PARTY_SURVIVAL : info->story ? PARTY_STORY : PARTY_ARCADE);
			partySetStoryNew(false);
			if (info->story || info->survival)
				partySetSave(saveGet(), sizeof(SaveGame));
		}
		// (this 3DS's player as the party shows it: its hero picked, ready, its options)
		int hero = heroOfAnimSet(info->animSet);
		PlayerControls own;
		frontendOwnControls(&own);
		partySetOwn(hero >= 0 ? hero : 0, hero >= 0 ? hero : 0, info->heroPalette, true, &own);
		dashShow(true, partyState() == PARTY_OFFLINE, info->difficulty);
		gDash.canJoin = false; // (another's game: not from inside this one)
	}
	bool focus = dashHasFocus();
	dashTick(down, pausedState);
	return focus || dashHasFocus();
}

static bool pauseDashHasFocus(void) { return gPauseDash && dashHasFocus(); }

static void pauseDashDraw(const PauseInfo* info, bool pausedState)
{
	if (gPauseDash)
		dashDraw();
	else if (info->partyUp && pausedState)
		dashDrawStateWith(&gPause.partyY, &gPause.partyIcon);
}

static void pauseDashClose(void)
{
	if (!gPauseDash)
		return;
	dashFree();
	gPauseDash = false;
	freeUnusedSets(); // (its sets: the stage's memory back)
}

// ---- The world map's dash (story mode, the map's one player's: GameContextManager.MultiDash over WorldMap) ----

static bool gMapDashTwo; // (the party's two: said once, the map fading out from there)

bool mapDashOpen(int difficulty)
{
	gMapDashTwo = false;
	dashLoad(true);
	if (!dashThere())
		return false;
	if (partyState() == PARTY_OFFLINE) { // (a party made here: story mode's, the story going on)
		partySetStory(true);
		partySetStoryNew(false);
	}
	dashShow(true, true, difficulty);
	return true;
}

bool mapDashTick(u32 down, bool active)
{
	bool joined = dashTick(down, active);
	if (!joined && !(partyState() == PARTY_ONLINE && partyCount() > 1))
		return false;
	if (gMapDashTwo)
		return true;
	gMapDashTwo = true;
	playlogNote("world map: a party of two (%s), to its character select", joined ? "joined" : "joined by one");
	partyGrace(); // (both on their way to it, through loads)
	partyHold();  // (the host's: a guest already in its character select (from a stage of the host's it waited to join)
	              // told to wait out the map's end and the menus' load)
	return true;
}

bool mapDashHasFocus(void) { return dashHasFocus(); }
void mapDashDraw(void) { dashDraw(); }

void mapDashClose(bool stage)
{
	dashFree();
	// (a stage alone with another's party being joined: given up. This 3DS's own party goes on into the stage, open to
	// joining it as it goes: WorldMap's lobby, never left for a stage)
	if (stage && partyState() != PARTY_OFFLINE && !partyIsHost())
		partyLeave();
}

bool mapDashAlone(int difficulty, bool open)
{
	partyGuestGone(); // (the party a solo one's again, open to another)
	partyAlone();
	if (!open)
		return false;
	// (the dash over the map from here, its sheets loaded as they're drawn, as a pause's)
	gMapDashTwo = false;
	dashLoad(false);
	if (!dashThere())
		return false;
	dashShow(true, true, difficulty);
	return true;
}

void frontendStoryStarted(void) { gMainMenuStoryNew = false; }

static void sideText(int i, const char* text)
{
	if (i >= 0)
		snprintf(gSide.m->ctl[i].text, sizeof(gSide.m->ctl[i].text), "%s", text);
}

static void sideShow(int i, bool visible)
{
	if (i >= 0)
		gSide.m->ctl[i].visible = visible;
}

static void sideNinePatch(FeMenu* m, int i, float x, float y)
{
	const MenuControlData* d = &m->menu.controls[i];
	float bx = x + (float)d->box[0], by = y + (float)d->box[1];
	if (!strcmp(d->name, "SpeechBubble")) // (BubbleNinePatch: 40 px corners left and right, 16 top and bottom)
		drawNinePatchMargins(&gSide.bubble, 40, 40, 16, 16, bx, by, (float)d->box[2], (float)d->box[3]);
	else // (InfoWindow: WindowNinePatch, 8 px corners)
		drawNinePatch(&gMap.window, 8, bx, by, (float)(d->box[2] - SIDE_NARROW), (float)d->box[3]);
}

static void sideTexture(FeMenu* m, int i, float x, float y) // (BubbleTip: its texture at its place)
{
	(void)m;
	(void)i;
	drawGlyph(&gSide.tip, x, y);
}

// "{collectibles}:" (CollectibleDescription's text with the collectibles' name)
static void sideItemsDesc(void)
{
	char text[96];
	format1(text, sizeof(text), gSide.m->menu.controls[gSide.itemsDesc].text, gSide.collectibleName);
	setDialogText(gSide.m, gSide.itemsDesc, text);
}

static void sideItemsValue(int count)
{
	char text[24];
	snprintf(text, sizeof(text), "%d/%d", count, gSide.info.needed);
	sideText(gSide.itemsValue, text);
}

// The items' line colored (GameColors.Yellow, the value white; or GameColors.Blue, completed)
static void sideItemsColor(bool completed)
{
	u32 yellow = C2D_Color32(255, 251, 63, 255), blue = C2D_Color32(60, 188, 252, 255);
	if (gSide.itemsStripe >= 0)
		gSide.m->ctl[gSide.itemsStripe].color = completed ? blue : yellow;
	if (gSide.itemsDesc >= 0)
		gSide.m->ctl[gSide.itemsDesc].textColor = completed ? blue : yellow;
	if (gSide.itemsValue >= 0)
		gSide.m->ctl[gSide.itemsValue].textColor = completed ? blue : C2D_Color32(255, 255, 255, 255);
}

// ChangeSideMissionTextVisibility
static void sideTextVisibility(bool visible)
{
	sideShow(gSide.title, visible);
	sideShow(gSide.description, visible);
	sideShow(gSide.itemsDesc, visible);
	sideShow(gSide.reward, visible);
}

// FindAndPlayVO: the first shown NPC's VO\<name>\<vo>, else its shown controls' (in each, the first that has one)
static void sideFindVO(int parent, const char* vo)
{
	FeMenu* m = gSide.m;
	for (int i = 0; i < m->count; i++) {
		if (m->menu.controls[i].parent != parent || !m->ctl[i].visible)
			continue;
		char name[96];
		snprintf(name, sizeof(name), "VO\\%s\\%s", m->menu.controls[i].name, vo);
		int id = audioFind(name);
		if (id >= 0) {
			audioPlay(id, -1);
			break;
		}
		sideFindVO(i, vo);
	}
}

// The menu's FSM.ChangeState: the state left's destructor, the new one's constructor
static void sideChange(int state)
{
	FeMenu* m = gSide.m;
	switch (gSide.state) {
	case SM_IDLE:
		sideTextVisibility(false);
		break;
	case SM_DELAY_CELEBRATE:
		sideFindVO(gSide.npcs, "SidequestComplete");
		break;
	case SM_CELEBRATE:
		sideShow(gSide.completedMessage, false);
		sideShow(gSide.infoGroup, true);
		break;
	}
	gSide.state = state;
	gSide.changed = true;
	char id[64];
	switch (state) {
	case SM_IDLE:
		sideTextVisibility(true);
		sideItemsDesc();
		sideItemsValue(gSide.info.found);
		sideItemsColor(false);
		gSide.localTimer = 0.5f;
		break;
	case SM_COUNTDOWN:
		sideTextVisibility(true);
		sideItemsDesc();
		gSide.localTimer = SIDE_DELAY_COUNT_ANIM;
		break;
	case SM_DELAY_CELEBRATE: { // (the reward: the map's character's score, the side mission completed: saved)
		gSide.localTimer = 2;
		SaveGame* s = saveGet();
		SaveHero* h = gMap.hero[0] ? saveHero(s, gMap.hero) : NULL;
		if (h)
			h->score += gSide.info.reward;
		saveAddGuid(s->completedSide, &s->completedSideCount, (const SaveGuid*)gSide.info.id);
		statCatchUp(STAT_SIDE_MISSIONS_COMPLETED, s->completedSideCount); // (UpdateMultitaskerAchievement)
		saveWrite();
		break;
	}
	case SM_CELEBRATE:
		sideShow(gSide.completedMessage, true);
		sideShow(gSide.infoGroup, false);
		gSide.celebrationTimer = SIDE_CELEBRATION_TIME;
		playSound("Menus\\SideMissionComplete");
		break;
	case SM_COMPLETE:
		sideItemsValue(gSide.info.needed);
		sideTextVisibility(true);
		sideItemsDesc();
		snprintf(id, sizeof(id), "mnuNPC%sSideMissionCompletedDesc", gSide.npc);
		if (gSide.description >= 0)
			setDialogText(m, gSide.description, str(id));
		sideItemsColor(true);
		sideShow(gSide.completeStripe, true);
		sideShow(gSide.reward, false);
		break;
	}
}

bool sideMenuOpen(const SideMissionInfo* info)
{
	sideMenuClose();
	memset(&gSide, 0, sizeof(gSide));
	gSide.info = *info;
	snprintf(gSide.npc, sizeof(gSide.npc), "%s", info->npc);
	// (the other NPCs left out: SetSideMissionInfo hides them)
	static const char* const kNpcs[] = { "Vernon", "Burne", "Irma", "PunkFrog", "NeutrinoKid" };
	char skip[64] = "";
	for (size_t k = 0; k < sizeof(kNpcs) / sizeof(kNpcs[0]); k++)
		if (strcmp(kNpcs[k], info->npc))
			snprintf(skip + strlen(skip), sizeof(skip) - strlen(skip), "%s%s", skip[0] ? "," : "", kNpcs[k]);
	FeMenu* m = gSide.m = gMenus[2] = menuOpenEx("SideMission", NULL, skip);
	if (!m)
		return false;
	loadGlyph(&gSide.bubble, "BubbleNinePatch");
	loadGlyph(&gSide.tip, "BubbleTip_Bottom");
	m->drawNinePatch = sideNinePatch;
	m->drawTexture = sideTexture;
	m->floatText = true;
	gSide.background = find(m, "SideMissionBackground", -1);
	gSide.title = find(m, "SideMissionTitle", -1);
	gSide.infoGroup = find(m, "SideMissionInfoGroup", -1);
	gSide.description = find(m, "SideMissionDescription", -1);
	gSide.itemsDesc = find(m, "CollectibleDescription", -1);
	gSide.itemsValue = find(m, "CollectibleValue", -1);
	gSide.itemsStripe = find(m, "CollectibleStripe", -1);
	gSide.reward = find(m, "SideMissionReward", -1);
	gSide.rewardValue = find(m, "RewardValue", -1);
	gSide.completedMessage = find(m, "SideMissionCompleted", -1);
	gSide.completedReward = find(m, "SideMissionCompleteReward", -1);
	gSide.completeStripe = find(m, "CompletedStripe", -1);
	gSide.npcs = find(m, "NPCs", -1);
	for (int i = 0; i < m->count; i++) { // (the layout above)
		const char* n = m->menu.controls[i].name;
		FeCtl* c = &m->ctl[i];
		c->dx = (float)(SCREEN_W - HUD_W) / 2;
		c->dy = (float)(SCREEN_H - HUD_H) / 2;
		if (!strcmp(n, "Header")) {
			c->dx = c->dy = 0;
		} else if (!strcmp(n, "Footer")) {
			c->dx = (float)(SCREEN_W - HUD_W);
			c->dy = (float)(SCREEN_H - HUD_H);
		} else if (gSide.npcs >= 0 && menuIsInside(&m->menu, i, gSide.npcs)) {
			c->dx = SIDE_NPCS;
		} else if (gSide.infoGroup >= 0 && menuIsInside(&m->menu, i, gSide.infoGroup)) {
			c->dx = SIDE_LEFT;
			if (!strcmp(n, "CollectibleStripe") || !strcmp(n, "CollectibleValue") || !strcmp(n, "AnimatedObjectControl1") ||
			    !strcmp(n, "RewardValue"))
				c->dx -= SIDE_NARROW;
			else if (!strcmp(n, "CompletedStripe") || !strcmp(n, "CelebrationText"))
				c->dx -= SIDE_NARROW / 2;
		}
	}
	// Init: the completed message, the texts and the completed stripe hidden; Hidden
	sideShow(gSide.completedMessage, false);
	sideTextVisibility(false);
	sideShow(gSide.completeStripe, false);
	gSide.state = SM_HIDDEN;
	gSide.localTimer = SIDE_DELAY_COUNT_ANIM;
	// SetSideMissionInfo
	char id[64], text[96];
	if (gSide.background >= 0)
		ctlPlay(&m->ctl[gSide.background], gSide.npc);
	snprintf(id, sizeof(id), "mnuNPC%sNamePlural", info->collectible);
	snprintf(gSide.collectibleName, sizeof(gSide.collectibleName), "%s", str(id));
	snprintf(id, sizeof(id), "mnuNPC%sSideMissionTitle", gSide.npc);
	sideText(gSide.title, str(id));
	snprintf(id, sizeof(id), "mnuNPC%sSideMissionDesc", gSide.npc);
	if (gSide.description >= 0)
		setDialogText(m, gSide.description, str(id));
	if (gSide.itemsDesc >= 0)
		sideItemsDesc();
	sideItemsValue(0);
	snprintf(id, sizeof(id), "%d", info->reward); // (FloatTextControl: its Value through its FormatLocID)
	format1(text, sizeof(text), str("mnuFormatScore"), id);
	sideText(gSide.rewardValue, text);
	format1(text, sizeof(text), str("mnuRewardGainPoints"), id);
	sideText(gSide.completedReward, text);
	sideItemsColor(false);
	sideChange(info->found > 0 ? (info->completed ? SM_COMPLETE : SM_COUNTDOWN) : SM_IDLE);
	// (its pictures' sheets and its fonts in now, behind the black)
	for (int i = 0; i < m->count; i++) {
		if (m->ctl[i].set >= 0) // (the hidden ones too: the completed message's later)
			animLoadAnimSheets(&gSets[m->ctl[i].set].view, m->ctl[i].anim.anim);
		font(m->menu.controls[i].font);
	}
	return true;
}

// MenuBase.Accept / Cancel
static void sideAccept(void)
{
	if (gSide.state == SM_IDLE || gSide.state == SM_COMPLETE) {
		sideChange(SM_HIDDEN);
	} else if (gSide.state == SM_COUNTDOWN) {
		if (gSide.info.found >= gSide.info.needed && gSide.info.needed > 0) {
			sideChange(SM_DELAY_CELEBRATE);
			gSide.localTimer = 0.5f;
		} else {
			sideChange(SM_IDLE);
		}
	} else if (gSide.state == SM_CELEBRATE) {
		sideChange(SM_COMPLETE);
	}
}

static void sideCancel(void)
{
	if (gSide.state == SM_IDLE || gSide.state == SM_COMPLETE)
		sideChange(SM_HIDDEN);
}

bool sideMenuTick(float dt, u32 down)
{
	if (!gSide.m)
		return true;
	gSide.changed = false;
	switch (gSide.state) {
	case SM_IDLE:
		if (gSide.localTimer > 0) {
			gSide.localTimer -= dt;
			if (gSide.localTimer <= 0)
				sideFindVO(gSide.npcs, "SidequestIntro");
		}
		break;
	case SM_COUNTDOWN:
		gSide.localTimer -= dt;
		if (gSide.localTimer < 0) {
			sideItemsValue(++gSide.countAnim);
			if (gSide.countAnim >= gSide.info.needed)
				sideChange(SM_DELAY_CELEBRATE);
			else if (gSide.countAnim < gSide.info.found)
				gSide.localTimer = SIDE_DELAY_COUNT_ANIM;
			else
				sideChange(SM_IDLE);
		}
		break;
	case SM_DELAY_CELEBRATE:
		gSide.localTimer -= dt;
		if (gSide.localTimer <= 0)
			sideChange(SM_CELEBRATE);
		break;
	case SM_CELEBRATE:
		gSide.celebrationTimer -= dt;
		if (gSide.celebrationTimer < 0)
			sideChange(SM_COMPLETE);
		break;
	}
	menuTick(gSide.m, dt);
	if (!gSide.changed) {
		if (down & KEY_A)
			sideAccept();
		if (down & KEY_B)
			sideCancel();
	}
	return gSide.state == SM_HIDDEN;
}

void sideMenuDraw(void)
{
	if (!gSide.m)
		return;
	menuDraw(gSide.m, 0, 0);
	drawPrompts(true, false); // (its ButtonDisplay: Accept)
}

void sideMenuClose(void)
{
	if (!gSide.m)
		return;
	gMenus[2] = NULL;
	menuClose(gSide.m);
	freeGlyph(&gSide.bubble);
	freeGlyph(&gSide.tip);
	memset(&gSide, 0, sizeof(gSide));
	freeUnusedSets(); // (its pictures out)
}

// ---- The Turtle Lair (TurtleLair: Menu/Project/TurtleLair, over the world map) ----

enum { LAIR_DOJO, LAIR_POWER_LEVEL, LAIR_LIVING_ROOM, LAIR_LIBRARY, LAIR_HIDDEN }; // (its States)
enum { LAIR_FOCUS_NONE, LAIR_FOCUS_DOJO, LAIR_FOCUS_LIBRARY };                     // (its menu's Focus)

// The game's 480x270 on the 3DS's 400x240, everything in frame and nothing scaled: the background and the titles
// centered, the headers at the screen's corner; each room's content moved in as a block, its character at the
// screen's left (the Living Room's bubble, arrows and Raphael together; the Dojo's list and arrows, Splinter apart;
// the Library's description box clear of Donatello, its arrows at the screen's edges over its outer boxes); the
// Fitness Journal's window 61 px narrower (a strip of its middle left out) and its columns closer, the longest unlock
// still in it
#define LAIR_LIVING_DX     (-20.0f)
#define LAIR_DOJO_DX       (-26.0f)
#define LAIR_SPLINTER_DX   (-12.0f)
#define LAIR_DONATELLO_DX  0.0f
#define LAIR_DESC_DX       (-36.0f)
#define LAIR_WINDOW_DX     (-10.0f)
#define LAIR_WINDOW_CUT    385 // (the window's strip left out: from here, LAIR_WINDOW_NARROW px)
#define LAIR_WINDOW_NARROW 61
static const float kLairColumnDx[3] = { -10, -38, -48 }; // (the levels, the points needed, the unlocks)

#define LAIR_ACHIEVEMENTS   ACH_COUNT
#define LAIR_LIST_SHOWN     3   // (DojoSelection: MaxShownItems, OffsetList, Offset's y)
#define LAIR_LIST_OFFSET    1
#define LAIR_LIST_STEP      46.0f
#define LAIR_POWER_PER_PAGE 5   // (POWERLEVEL_ITEM_PER_PAGE)
#define LAIR_PARTS          5   // (LibraryCarousel: CarouselPartsShownMinimum 5 past its CarouselItemThreshold 3)
#define LAIR_CAROUSEL_MIN   3
#define LAIR_CAROUSEL_SPEED 1200.0f
#define LAIR_CAROUSEL_LEFT  44.0f  // (CarouselBounds' left and right)
#define LAIR_CAROUSEL_RIGHT 444.0f

// What the lair keeps between its showings (the map's: its menu and its rooms' state as the game's object keeps them)
static struct {
	bool  initialized;   // (TurtleLair.Init's: its library's carousel laid out)
	int   state, focus;
	bool  dojo, power, living, library; // the rooms' groups shown
	bool  shown;         // (ActiveButtons: Show's Cancel, LB and RB; none once hidden)
	int   selection, basePosition; // DojoSelection's
	int   livingRoom;    // _livingRoomLvlNumber
	int   powerPage;
	bool  arrowUp, arrowDown;
	// LibraryCarousel's: its selection, the one it's scrolling to, which way (1 right, -1 left, 0 not), its parts'
	// places (from its position) and where they rest, the item each shows and whether as the selection
	int   selectedIndex, desiredIndex, scrollingDir;
	bool  hasShiftedParts, selectionChanged;
	float partX[LAIR_PARTS], desiredX[LAIR_PARTS];
	int   partItem[LAIR_PARTS];
	bool  partSelected[LAIR_PARTS];
} gLairState;

// ...and what's loaded while it's open
static struct {
	FeMenu*     m;
	LairInfo    info;
	bool        lockDojo; // (LockDojo: the main menu's, the Dojo only)
	ButtonGlyph buttonL, buttonR, windowPatch; // (WindowNinePatch)
	int         dojo, power, living, library, titles[4]; // (the rooms' groups and titles, by their States)
	int         dojoSelection, episodeNumber, episodeTitle, challengeText[3], ticks[4], collectibles, collectibleValue;
	int         descBox, description, foundIn, carousel, arrowUp, arrowDown, window;
	int         achievementSet, numbersSet, powerSets[MAX_CHARS], boxSet, itemsSet;
	uint32_t    lockedFrame, numbersFirst;
	uint32_t    iconFrames[LAIR_ACHIEVEMENTS]; // (each one's icon: Locked's, or once unlocked the one named for it)
	int         numbersCount, boxSelected, boxUnselected;
	bool        pinned[MAX_SETS]; // (the sets it pinned: no menu control holds them)
	Dialog*     descriptions;     // (the achievements' descriptions, laid out)
	char        status[LAIR_ACHIEVEMENTS][16];
	Animator    partBox[LAIR_PARTS], partItem[LAIR_PARTS];
	bool        inputReset; // (the menu's focus changed: the menu's input reset for the rest of the tick)
} gLair;

static void lairVisible(int i, bool visible)
{
	if (i >= 0)
		gLair.m->ctl[i].visible = visible;
}

static void lairText(int i, const char* text)
{
	if (i >= 0)
		snprintf(gLair.m->ctl[i].text, sizeof(gLair.m->ctl[i].text), "%s", text);
}

// A set no menu control holds, kept until the lair closes
static int lairSet(const char* path, int row)
{
	int s = loadSet(path, row);
	if (s >= 0 && !gSets[s].pinned) {
		gSets[s].pinned = true;
		gLair.pinned[s] = true;
	}
	return s;
}

static const LairStage* lairStage(int index) // (StageList.GetStageDataByIndex)
{
	for (int i = 0; i < gLair.info.stageCount; i++)
		if (gLair.info.stages[i].index == index)
			return &gLair.info.stages[i];
	return NULL;
}

// GameMenu.Focus's setter: a new focus resets the menu's input for the rest of the tick
static void lairSetFocus(int focus)
{
	if (gLairState.focus != focus) {
		gLairState.focus = focus;
		gLair.inputReset = true;
	}
}

// ---- The Dojo's list (DojoSelection: an AchievementSelectionItem each) ----

static bool lairHidden(int i) // (Hidden: a hidden one while locked)
{
	return achievementHidden(i) && achievementState(i) == ACH_LOCKED;
}

// SelectionMenuControl.UpdateBasePosition (ShowSelection)
static void lairUpdateBasePosition(void)
{
	int num = 0;
	for (int i = 0; i < LAIR_ACHIEVEMENTS; i++)
		if (!lairHidden(i) && i >= gLairState.basePosition && i < gLairState.selection)
			num++;
	int num3 = LAIR_ACHIEVEMENTS < LAIR_LIST_OFFSET ? LAIR_ACHIEVEMENTS : LAIR_LIST_OFFSET;
	bool flag = num >= LAIR_LIST_SHOWN - LAIR_LIST_OFFSET;
	if (num < num3 || flag) {
		int basePosition = gLairState.selection, num4 = flag ? LAIR_LIST_OFFSET : LAIR_LIST_SHOWN - LAIR_LIST_OFFSET - 1;
		int num5 = gLairState.selection;
		for (int j = num5 + 1; j < LAIR_ACHIEVEMENTS && num4 > 0; j++)
			if (!lairHidden(j)) {
				num4--;
				num5 = j;
			}
		num = 0;
		for (int k = num5; k >= 0 && num < LAIR_LIST_SHOWN; k--)
			if (!lairHidden(k)) {
				basePosition = k;
				num++;
			}
		gLairState.basePosition = basePosition;
	} else if (gLairState.selection < gLairState.basePosition + LAIR_LIST_OFFSET) {
		int num7 = gLairState.selection, num8 = LAIR_LIST_OFFSET;
		for (int k = num7 - 1; k >= 0 && num8 > 0; k--)
			if (!lairHidden(k)) {
				num8--;
				num7 = k;
			}
		gLairState.basePosition = num7;
	}
}

// SelectionMenuControl.Selection's setter: wrapping, past the hidden ones the way it moved
static void lairSetSelection(int value)
{
	int num = value - gLairState.selection;
	if (abs(num) > 1 || num == 0)
		num = 1;
	gLairState.selection = value < 0 ? LAIR_ACHIEVEMENTS - 1 : value >= LAIR_ACHIEVEMENTS ? 0 : value;
	if (lairHidden(gLairState.selection))
		lairSetSelection(gLairState.selection + num);
	lairUpdateBasePosition();
}

// AchievementSelectionItem.Render: its window, its title (yellow selected, else blue), its description (white
// selected, else blue), its status right of it, its icon in a window of its own
static void lairDrawAchievement(int i, float x, float y, bool selected)
{
	u32 blue = C2D_Color32(60, 188, 252, 255), black = C2D_Color32(0, 0, 0, 255);
	u32 color = selected ? C2D_Color32(255, 255, 255, 255) : blue, color2 = selected ? C2D_Color32(255, 251, 63, 255) : blue;
	drawNinePatch(&gLair.windowPatch, 8, x, y, 262, 40);
	const GameFont* title = font("NutshellNewsEmboss");
	const GameFont* joe = font("AverageJoe");
	char id[48];
	if (title) {
		snprintf(id, sizeof(id), "achvTitle%s", achievementId(i));
		fontDraw(title, str(id), roundf(x + 10), roundf(y + 4), 1, color2, black, DEPTH);
	}
	const Dialog* g = gLair.descriptions ? &gLair.descriptions[i] : NULL;
	for (int k = 0; joe && g && k < g->linesPerBox && k <= g->currentLine && k < g->lineCount; k++) { // (Dialog.Render)
		char buf[DIALOG_MAX_TEXT * 4 + 1];
		dialogUtf8Encode(&g->lines[g->lineStart[k]], g->lineLength[k], buf, sizeof(buf));
		fontDraw(joe, buf, roundf(x + 10 + g->lineOffsetX * (float)k), roundf(y + 18 + g->lineOffsetY * (float)k), 1, color,
		         black, DEPTH);
	}
	if (title)
		menuDrawTextAligned(title, gLair.status[i], x + 250, y + 40, 2, 1, color, black);
	drawNinePatch(&gLair.windowPatch, 8, x + 266, y + 1, 37, 37);
	if (gLair.achievementSet >= 0)
		animDrawFrame(&gSets[gLair.achievementSet].view, 0, gLair.iconFrames[i], floorf(x + 268), floorf(y + 3), DEPTH, false);
}

// SelectionMenuControl.Render: from its base position, the shown items one under the other (no cursor: none set),
// the selection highlighted while it has the focus
static void lairDrawList(float x, float y)
{
	int shown = 0;
	for (int i = gLairState.basePosition; i < LAIR_ACHIEVEMENTS && shown < LAIR_LIST_SHOWN; i++) {
		if (lairHidden(i))
			continue;
		lairDrawAchievement(i, x, y + LAIR_LIST_STEP * (float)shown, i == gLairState.selection &&
		                    gLairState.focus == LAIR_FOCUS_DOJO);
		shown++;
	}
}

// ---- The Library's carousel (LibraryCarousel: CarouselControl, an item each found type, else "Notfound") ----

// UpdatePartAnim: the part's box (Selected as the selection, the carousel at rest), its item's picture (unselected
// as another part), and with the selection its texts
static void lairApplyPart(int part)
{
	const LairItem* it = &gLair.info.items[gLairState.partItem[part]];
	bool flag = gLairState.partSelected[part];
	int box = flag ? gLair.boxSelected : gLair.boxUnselected;
	if (box >= 0 && gLair.boxSet >= 0)
		animatorSetAnim(&gLair.partBox[part], box);
	char name[48];
	snprintf(name, sizeof(name), "%s%s", it->found ? it->name : "Notfound", it->found && !flag ? "unselected" : "");
	int a = gLair.itemsSet >= 0 ? animFind(&gSets[gLair.itemsSet].data, name) : -1;
	if (a >= 0)
		animatorSetAnim(&gLair.partItem[part], a);
}

static void lairUpdatePartAnim(int item, int part, int partForSelection)
{
	gLairState.partItem[part] = item;
	gLairState.partSelected[part] = part == partForSelection && gLairState.scrollingDir == 0;
	if (gLair.m)
		lairApplyPart(part);
}

// UpdateParts: each part the item `offset` past the one its place shows (the middle one the selection's)
static void lairUpdateParts(int offset)
{
	int n = gLair.info.itemCount, mid = (LAIR_PARTS - 1) / 2;
	if (n < LAIR_CAROUSEL_MIN) // (the game's data has 15: a carousel)
		return;
	for (int j = 0; j < LAIR_PARTS; j++) {
		int k = gLairState.selectedIndex + (j - mid) + offset;
		while (k < 0)
			k += n;
		while (k >= n)
			k -= n;
		lairUpdatePartAnim(k, j, mid);
	}
}

static void lairSetSelectedIndex(int value) // (SelectedIndex's setter)
{
	int previous = gLairState.selectedIndex;
	gLairState.selectedIndex = value;
	lairUpdateParts(0);
	if (previous != value)
		gLairState.selectionChanged = true;
}

static void lairFinishCarouselScroll(void)
{
	lairSetSelectedIndex(gLairState.desiredIndex);
	gLairState.scrollingDir = 0;
	lairUpdateParts(0);
	memcpy(gLairState.partX, gLairState.desiredX, sizeof(gLairState.partX));
}

// PressedLeft / PressedRight (horizontal): the next item scrolled in (a scroll still going finished at once)
static void lairCarouselMove(int dir)
{
	int n = gLair.info.itemCount;
	if (n <= 0)
		return;
	if (gLairState.scrollingDir != 0)
		lairSetSelectedIndex(gLairState.desiredIndex);
	gLairState.desiredIndex = (gLairState.selectedIndex - dir + n) % n;
	if (gLairState.scrollingDir != 0) {
		lairFinishCarouselScroll();
		gLairState.hasShiftedParts = true;
	} else {
		gLairState.scrollingDir = dir;
		gLairState.hasShiftedParts = false;
	}
	lairUpdateParts(0);
}

static float lairPartWidth(int part) // (its box's current frame's rectangle)
{
	if (gLair.boxSet < 0)
		return 0;
	return (float)gSets[gLair.boxSet].data.frames[animatorFrame(&gLair.partBox[part])].rectW;
}

// CarouselControl.Tick: its parts' animations (not the last one's), and a scroll's step: past the bounds, the parts
// moved over one and their items shifted, then once they're back at rest the scroll's done
static void lairCarouselTick(float dt)
{
	gLairState.selectionChanged = false;
	for (int i = 0; i < LAIR_PARTS - 1; i++) {
		animatorTick(&gLair.partBox[i], dt);
		animatorTick(&gLair.partItem[i], dt);
	}
	int dir = gLairState.scrollingDir, last = LAIR_PARTS - 1;
	if (dir == 0)
		return;
	if (gLair.info.itemCount < LAIR_CAROUSEL_MIN) {
		lairSetSelectedIndex(gLairState.desiredIndex);
		gLairState.scrollingDir = 0;
		lairUpdateParts(gLairState.scrollingDir);
		return;
	}
	float* x = gLairState.partX, cx = gLair.m->menu.controls[gLair.carousel].x;
	const float* desired = gLairState.desiredX;
	for (int i = 0; i < LAIR_PARTS; i++)
		x[i] += (float)dir * LAIR_CAROUSEL_SPEED * dt;
	if (dir > 0) {
		if (cx + x[last] > LAIR_CAROUSEL_RIGHT) {
			for (int k = last; k >= 1; k--)
				x[k] = x[k - 1];
			x[0] = desired[0] + (x[0] - desired[1]);
			lairUpdateParts(-1);
			gLairState.hasShiftedParts = true;
		}
	} else if (cx + x[0] + lairPartWidth(0) < LAIR_CAROUSEL_LEFT) {
		for (int k = 0; k < last; k++)
			x[k] = x[k + 1];
		x[last] = desired[last] + (x[last] - desired[last - 1]);
		lairUpdateParts(1);
		gLairState.hasShiftedParts = true;
	}
	if (gLairState.hasShiftedParts && ((dir > 0 && x[0] > desired[0]) || (dir < 0 && x[last] < desired[last])))
		lairFinishCarouselScroll();
}

// CarouselPart.Render, each: its box, its item's picture over it (OverlayOffset), the selection's name under it and
// a collectible's count at its top right
static void lairDrawCarousel(float x, float y)
{
	const GameFont* f = font("NutshellNewsOutline");
	u32 black = C2D_Color32(0, 0, 0, 255);
	for (int j = 0; j < LAIR_PARTS; j++) {
		float bx = x + gLairState.partX[j], by = y;
		if (gLair.boxSet >= 0)
			animDrawFrame(&gSets[gLair.boxSet].view, 0, animatorFrame(&gLair.partBox[j]), floorf(bx), floorf(by), DEPTH, false);
		float ox = bx + 42, oy = by + 32;
		if (gLair.itemsSet >= 0)
			animDrawFrame(&gSets[gLair.itemsSet].view, 0, animatorFrame(&gLair.partItem[j]), floorf(ox), floorf(oy), DEPTH, false);
		if (!gLairState.partSelected[j] || !f) // (DrawOverlayTextWhenUnselected off)
			continue;
		const LairItem* it = &gLair.info.items[gLairState.partItem[j]];
		if (!it->found)
			continue;
		char id[48], count[16] = "";
		snprintf(id, sizeof(id), it->cameo ? "mnuNPC%sName" : it->count > 1 ? "mnuNPC%sNamePlural" : "mnuNPC%sNameSingular",
		         it->name);
		menuDrawTextAligned(f, str(id), ox - 5, oy + 28, 1, 1, C2D_Color32(255, 255, 255, 255), black);
		if (!it->cameo)
			snprintf(count, sizeof(count), "%d/%d", it->foundCount, it->count);
		menuDrawTextAligned(f, count, ox + 32, oy - 14, 2, 1, C2D_Color32(255, 251, 63, 255), black);
	}
}

// UpdateLibraySelection: a found one's description (typed in) and the episodes it's found in; none for a locked one
static void lairUpdateLibrarySelection(void)
{
	FeMenu* m = gLair.m;
	const LairItem* it = &gLair.info.items[gLairState.selectedIndex];
	lairVisible(gLair.descBox, it->found);
	if (!it->found)
		return;
	char text[160], id[48];
	snprintf(id, sizeof(id), "mnuNPC%sDesc", it->name);
	if (gLair.description >= 0 && m->ctl[gLair.description].dialog) { // (Dlg.Play)
		char buf[512];
		buttonNames(str(id), buf, sizeof(buf));
		dialogPlay(m->ctl[gLair.description].dialog, buf, 0, measure, (void*)font(m->menu.controls[gLair.description].font));
	}
	snprintf(text, sizeof(text), "%s ", str(it->foundInCount > 1 ? "mnuFoundInPlural" : "mnuFoundIn"));
	for (int i = 0; i < it->foundInCount; i++)
		snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s%d", i ? ", " : "", it->foundIn[i]);
	lairText(gLair.foundIn, text);
}

// ---- The Living Room ----

// UpdateLivingRoomNumber: the next (or previous) stage played, wrapping; past the last one, the first whatever it is
static void lairLivingRoomNumber(bool increment)
{
	int start = gLairState.livingRoom, count = gLair.info.stageCount;
	const LairStage* st = NULL;
	do {
		if (increment) {
			if (++gLairState.livingRoom > count) {
				gLairState.livingRoom = 1;
				break;
			}
		} else if (--gLairState.livingRoom < 1) {
			gLairState.livingRoom = count;
		}
		if (gLairState.livingRoom == start) {
			gLairState.livingRoom = 1;
			break;
		}
		st = lairStage(gLairState.livingRoom);
	} while (st && !saveLevelInfo(saveGet(), st->stage));
}

// UpdateLivingRoom: the episode, its challenges (ticked when done), its secrets found of all of them
static void lairUpdateLivingRoom(void)
{
	FeMenu* m = gLair.m;
	const LairStage* st = lairStage(gLairState.livingRoom);
	if (!st)
		return;
	const SaveLevelInfo* l = saveLevelInfo(saveGet(), st->stage);
	char text[64], value[16];
	if (gLair.episodeNumber >= 0) {
		snprintf(value, sizeof(value), "%d", gLairState.livingRoom);
		format1(text, sizeof(text), m->menu.controls[gLair.episodeNumber].text, value);
		lairText(gLair.episodeNumber, text);
	}
	snprintf(text, sizeof(text), "lvlEpisodeName%02d", gLairState.livingRoom);
	lairText(gLair.episodeTitle, str(text));
	for (int k = 0; k < 3; k++) {
		if (gLair.challengeText[k] >= 0)
			setDialogText(m, gLair.challengeText[k], k < st->challengeCount ? st->titles[k] : "MISSING CHALLENGE");
		lairVisible(gLair.ticks[k], l && k < st->challengeCount &&
		         saveHasGuid(l->challenges, l->challengeCount, (const SaveGuid*)st->challenges[k]));
	}
	int total = st->items, found = l ? l->cameoCount + l->collectibleCount : 0;
	found = found < total ? found : total;
	lairVisible(gLair.collectibles, total != 0);
	snprintf(value, sizeof(value), "%d/%d", found, total);
	lairText(gLair.collectibleValue, value);
	lairVisible(gLair.ticks[3], found == total);
}

// ---- Its states ----

static void lairRooms(int shown) // (the rooms' groups: the one shown)
{
	gLairState.dojo = shown == LAIR_DOJO;
	gLairState.power = shown == LAIR_POWER_LEVEL;
	gLairState.living = shown == LAIR_LIVING_ROOM;
	gLairState.library = shown == LAIR_LIBRARY;
	if (!gLair.m)
		return;
	lairVisible(gLair.dojo, gLairState.dojo);
	lairVisible(gLair.power, gLairState.power);
	lairVisible(gLair.living, gLairState.living);
	lairVisible(gLair.library, gLairState.library);
}

// FSM.ChangeState: the state left's destructor, the new one's constructor
static void lairChange(int state)
{
	switch (gLairState.state) {
	case LAIR_DOJO:
		lairSetFocus(LAIR_FOCUS_NONE);
		break;
	case LAIR_POWER_LEVEL:
		gLairState.power = false;
		lairVisible(gLair.power, false);
		break;
	}
	gLairState.state = state;
	switch (state) {
	case LAIR_DOJO:
		lairRooms(LAIR_DOJO);
		lairSetFocus(LAIR_FOCUS_DOJO);
		gLairState.basePosition = 0; // (ResetSelection)
		gLairState.selection = 0;
		lairSetSelection(0);
		break;
	case LAIR_POWER_LEVEL:
		lairRooms(LAIR_POWER_LEVEL);
		lairSetFocus(LAIR_FOCUS_NONE);
		gLairState.powerPage = 0;
		gLairState.arrowUp = false;
		gLairState.arrowDown = true;
		lairVisible(gLair.arrowUp, false);
		lairVisible(gLair.arrowDown, true);
		break;
	case LAIR_LIVING_ROOM:
		lairRooms(LAIR_LIVING_ROOM);
		gLairState.livingRoom = 1;
		lairUpdateLivingRoom();
		break;
	case LAIR_LIBRARY:
		lairRooms(LAIR_LIBRARY);
		lairSetFocus(LAIR_FOCUS_LIBRARY);
		lairSetSelectedIndex(0);
		lairUpdateLibrarySelection();
		break;
	case LAIR_HIDDEN:
		gLairState.shown = false;
		break;
	}
}

// StatePowerLevel's Render: the page's power levels (each's number, its points needed, what it unlocks) and the
// unlocked characters' power levels in a row
static void lairDrawPowerLevels(void)
{
	const GameFont* f = font("NutshellNewsOutline");
	u32 white = C2D_Color32(255, 255, 255, 255), black = C2D_Color32(0, 0, 0, 255);
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2, y = 133;
	for (int i = 0; f && i < LAIR_POWER_PER_PAGE; i++, y += 14) {
		int num = i + gLairState.powerPage * LAIR_POWER_PER_PAGE;
		if (num >= gLair.info.powerLevelCount)
			continue;
		char text[16];
		snprintf(text, sizeof(text), "%d", num + 1);
		fontDraw(f, text, 26 + kLairColumnDx[0], y + oy, 1, white, black, DEPTH);
		snprintf(text, sizeof(text), "%d", gLair.info.powerLevels[num].scoreCost);
		fontDraw(f, text, 26 + 112 + kLairColumnDx[1], y + oy, 1, white, black, DEPTH);
		fontDraw(f, gLair.info.powerLevels[num].unlocks, 26 + 226 + kLairColumnDx[2], y + oy, 1, white, black, DEPTH);
	}
	const SaveGame* s = saveGet();
	int count = 0;
	for (int k = 0; k < gCharCount; k++)
		count += heroLock(&gChars[k]) != HERO_LOCKED;
	float w = (float)count * 24 + (float)(count - 1) * 2, x = (float)HUD_W * 0.5f - w * 0.5f;
	for (int k = 0; k < gCharCount; k++) {
		if (heroLock(&gChars[k]) == HERO_LOCKED)
			continue;
		int level = 0;
		for (int h = 0; h < s->heroCount; h++)
			if (!strcmp(s->heroes[h].name, gChars[k].internalName))
				level = s->heroes[h].powerLevel;
		if (gLair.powerSets[k] >= 0)
			animDrawFrame(&gSets[gLair.powerSets[k]].view, 0, gSets[gLair.powerSets[k]].data.anims[0].firstFrame,
			              floorf(x + ox), floorf(79 + oy), DEPTH, false);
		if (gLair.numbersSet >= 0 && gLair.numbersCount > 0) {
			level = level < 0 ? 0 : level >= gLair.numbersCount ? gLair.numbersCount - 1 : level;
			animDrawFrame(&gSets[gLair.numbersSet].view, 0, gLair.numbersFirst + (uint32_t)level, floorf(x + ox),
			              floorf(79 + oy), DEPTH, false);
		}
		x += 26;
	}
}

// The controls it draws its own way: the Dojo's list, the Library's carousel, the window nine-patches, the Fitness
// Journal's window narrowed (its two sides, the strip between left out)
static bool lairDrawControl(FeMenu* m, int i, float x, float y)
{
	const MenuControlData* d = &m->menu.controls[i];
	if (i == gLair.dojoSelection) {
		lairDrawList(x, y);
		return true;
	}
	if (i == gLair.carousel) {
		lairDrawCarousel(x, y);
		return true;
	}
	if (!strcmp(d->type, "NinePatchControl")) {
		drawNinePatch(&gLair.windowPatch, 8, x + (float)d->box[0], y + (float)d->box[1], (float)d->box[2], (float)d->box[3]);
		return true;
	}
	if (i == gLair.window && m->ctl[i].set >= 0) {
		const AnimSet* v = &gSets[m->ctl[i].set].view;
		uint32_t f = animatorFrame(&m->ctl[i].anim);
		float left = floorf(x), top = floorf(y);
		animDrawFrameRect(v, f, left, top, DEPTH, -1000, -1000, left + LAIR_WINDOW_CUT, 1000);
		animDrawFrameRect(v, f, left - LAIR_WINDOW_NARROW, top, DEPTH, left + LAIR_WINDOW_CUT, -1000, 1000, 1000);
		return true;
	}
	return false;
}

void lairReset(void)
{
	memset(&gLairState, 0, sizeof(gLairState));
	gLairState.state = LAIR_HIDDEN; // (Init's SetState(Dojo), then Reset's SetState(Hidden): the Dojo's focus kept)
	gLairState.focus = LAIR_FOCUS_DOJO;
	gLairState.livingRoom = 1;
}

bool lairOpen(const LairInfo* info, bool lockDojo)
{
	lairClose();
	memset(&gLair, 0, sizeof(gLair));
	if (info)
		gLair.info = *info;
	gLair.lockDojo = lockDojo;
	FeMenu* m = gLair.m = gMenus[2] = menuOpen("TurtleLair", NULL);
	if (!m)
		return false;
	loadGlyph(&gLair.buttonL, "ButtonLB");
	loadGlyph(&gLair.buttonR, "ButtonRB");
	loadGlyph(&gLair.windowPatch, "WindowNinePatch");
	m->drawControl = lairDrawControl;
	gLair.dojo = find(m, "Dojo", -1);
	gLair.power = find(m, "PowerLevelRoom", -1);
	gLair.living = find(m, "LivingRoom", -1);
	gLair.library = find(m, "Library", -1);
	gLair.titles[LAIR_DOJO] = find(m, "DojoTitle", -1);
	gLair.titles[LAIR_POWER_LEVEL] = find(m, "PowerLevelTitle", -1);
	gLair.titles[LAIR_LIVING_ROOM] = find(m, "LivingRoomTitle", -1);
	gLair.titles[LAIR_LIBRARY] = find(m, "LibraryTitle", -1);
	gLair.dojoSelection = find(m, "DojoSelection", -1);
	gLair.episodeNumber = find(m, "EpisodeNumberText", -1);
	gLair.episodeTitle = find(m, "EpisodeTitleText", -1);
	char name[24];
	for (int k = 0; k < 3; k++) {
		snprintf(name, sizeof(name), "ChallengeText%d", k + 1);
		gLair.challengeText[k] = find(m, name, -1);
	}
	for (int k = 0; k < 4; k++) {
		snprintf(name, sizeof(name), "Tick%d", k + 1);
		gLair.ticks[k] = find(m, name, -1);
	}
	gLair.collectibles = find(m, "Collectibles", -1);
	gLair.collectibleValue = find(m, "CollectibleValueText", -1);
	gLair.descBox = find(m, "LibraryDescBox", -1);
	gLair.description = find(m, "LibraryDescription", -1);
	gLair.foundIn = find(m, "LibraryFoundIn", -1);
	gLair.carousel = find(m, "LibraryCarousel", -1);
	gLair.arrowUp = find(m, "PowerArrowUp", -1);
	gLair.arrowDown = find(m, "PowerArrowDown", -1);
	gLair.window = gLair.power >= 0 ? find(m, "AnimatedObjectControl3", gLair.power) : -1;
	// (the layout above)
	int don = gLair.library >= 0 ? find(m, "DonShadow", gLair.library) : -1;
	int splinter = gLair.dojo >= 0 ? find(m, "SplinterShadow", gLair.dojo) : -1;
	int libraryLeft = gLair.library >= 0 ? find(m, "AnimatedObjectControl", gLair.library) : -1;
	int libraryRight = gLair.library >= 0 ? find(m, "AnimatedObjectControl1", gLair.library) : -1;
	for (int i = 0; i < m->count; i++) {
		const char* n = m->menu.controls[i].name;
		FeCtl* c = &m->ctl[i];
		c->dx = (float)(SCREEN_W - HUD_W) / 2;
		c->dy = (float)(SCREEN_H - HUD_H) / 2;
		bool title = i == gLair.titles[0] || i == gLair.titles[1] || i == gLair.titles[2] || i == gLair.titles[3];
		if (!strcmp(n, "Header") || (gLair.power >= 0 && !strcmp(n, "AnimatedObjectControl5"))) { // (the headers)
			c->dx = c->dy = 0;
		} else if (gLair.power >= 0 && !strcmp(n, "AnimatedObjectControl4")) { // (the stripe: off the right edge, faded)
			c->dx = 0;
		} else if (title) {
		} else if (gLair.living >= 0 && menuIsInside(&m->menu, i, gLair.living)) {
			c->dx = LAIR_LIVING_DX;
		} else if (don >= 0 && (i == don || menuIsInside(&m->menu, i, don))) {
			c->dx = LAIR_DONATELLO_DX;
		} else if (gLair.descBox >= 0 && (i == gLair.descBox || menuIsInside(&m->menu, i, gLair.descBox))) {
			c->dx = LAIR_DESC_DX;
		} else if (i == libraryLeft) { // (its arrows' outer pixels 2 px in from the screen's edges)
			c->dx = 2 - 18;
		} else if (i == libraryRight) {
			c->dx = (float)SCREEN_W - 2 - 464;
		} else if (splinter >= 0 && (i == splinter || menuIsInside(&m->menu, i, splinter))) {
			c->dx = LAIR_SPLINTER_DX;
		} else if (gLair.dojo >= 0 && menuIsInside(&m->menu, i, gLair.dojo)) {
			c->dx = LAIR_DOJO_DX;
		} else if (gLair.window >= 0 && (i == gLair.window || menuIsInside(&m->menu, i, gLair.window))) {
			c->dx = LAIR_WINDOW_DX;
			if (!strcmp(n, "MenuTextControl")) // (Points Needed)
				c->dx = kLairColumnDx[1];
			else if (!strcmp(n, "MenuTextControl2")) // (Unlocks)
				c->dx = kLairColumnDx[2];
		}
	}
	// The sets the rooms draw themselves (the achievements' icon, the characters' power levels, the library's boxes and
	// pictures), the prompts' icons
	gLair.achievementSet = lairSet("anim/Menu/Achievement/Achievement.anm", 1);
	if (gLair.achievementSet >= 0) {
		int a = animFind(&gSets[gLair.achievementSet].data, "Locked");
		gLair.lockedFrame = a >= 0 ? gSets[gLair.achievementSet].data.anims[a].firstFrame : 0;
		animLoadAnimSheets(&gSets[gLair.achievementSet].view, a >= 0 ? a : 0);
	}
	gLair.numbersSet = lairSet("anim/Menu/Pause/PowerLevel/PowerLevel.anm", 1);
	if (gLair.numbersSet >= 0) {
		int a = animFind(&gSets[gLair.numbersSet].data, "Numbers");
		if (a >= 0) {
			gLair.numbersFirst = gSets[gLair.numbersSet].data.anims[a].firstFrame;
			gLair.numbersCount = gSets[gLair.numbersSet].data.anims[a].frameCount;
			animLoadAnimSheets(&gSets[gLair.numbersSet].view, a);
		}
	}
	for (int k = 0; k < gCharCount; k++) {
		char path[96];
		powerLevelPath(gChars[k].internalName, path, sizeof(path));
		gLair.powerSets[k] = lairSet(path, 1);
		if (gLair.powerSets[k] >= 0)
			animLoadAnimSheets(&gSets[gLair.powerSets[k]].view, 0);
	}
	gLair.boxSet = lairSet("anim/Menu/TurtleLair/LibraryBox/LibraryBox.anm", 1);
	gLair.boxSelected = gLair.boxUnselected = -1;
	if (gLair.boxSet >= 0) {
		gLair.boxSelected = animFind(&gSets[gLair.boxSet].data, "Selected");
		gLair.boxUnselected = animFind(&gSets[gLair.boxSet].data, "Unselected");
		for (int a = 0; a < (int)gSets[gLair.boxSet].data.hdr->animCount; a++)
			animLoadAnimSheets(&gSets[gLair.boxSet].view, a);
	}
	gLair.itemsSet = lairSet("anim/Menu/TurtleLair/LibraryItems/LibraryItems.anm", 1);
	if (gLair.itemsSet >= 0)
		for (int a = 0; a < (int)gSets[gLair.itemsSet].data.hdr->animCount; a++)
			animLoadAnimSheets(&gSets[gLair.itemsSet].view, a);
	int icons = loadSet("anim/Menu/Common/Icons/Icons.anm", 1);
	if (icons >= 0) {
		int a = animFind(&gSets[icons].data, "BackWhite");
		if (a >= 0)
			animLoadAnimSheets(&gSets[icons].view, a);
	}
	for (int j = 0; j < LAIR_PARTS; j++) {
		if (gLair.boxSet >= 0)
			animatorInit(&gLair.partBox[j], &gSets[gLair.boxSet].data);
		if (gLair.itemsSet >= 0)
			animatorInit(&gLair.partItem[j], &gSets[gLair.itemsSet].data);
	}
	// Init (the first showing on this map): the library's carousel laid out (its parts as wide as their unselected box,
	// centered on its position), the Dojo's list at its top
	if (!gLairState.initialized && gLair.boxUnselected >= 0) {
		gLairState.initialized = true;
		lairUpdateParts(0);
		float w = (float)gSets[gLair.boxSet].data.frames[gSets[gLair.boxSet].data.anims[gLair.boxUnselected].firstFrame].rectW;
		float x0 = (float)(int)(-(w * LAIR_PARTS) * 0.5f);
		for (int j = 0; j < LAIR_PARTS; j++)
			gLairState.partX[j] = gLairState.desiredX[j] = x0 + w * (float)j;
	}
	for (int j = 0; j < LAIR_PARTS; j++)
		lairApplyPart(j);
	// The achievements: their descriptions laid out, their status and icon (UpdateStatus: GetStateString in capitals,
	// the icon named for an unlocked one: ToCamelCase's title case, found ignoring case)
	gLair.descriptions = calloc(LAIR_ACHIEVEMENTS, sizeof(Dialog));
	const GameFont* joe = font("AverageJoe");
	for (int i = 0; i < LAIR_ACHIEVEMENTS; i++) {
		bool unlocked = achievementState(i) != ACH_LOCKED;
		if (!achievementProgress(i, gLair.status[i], sizeof(gLair.status[i])))
			snprintf(gLair.status[i], sizeof(gLair.status[i]), "%s", unlocked ? str("mnuChallengeCompleted") : "");
		for (char* c = gLair.status[i]; *c; c++)
			*c = (char)toupper((unsigned char)*c);
		gLair.iconFrames[i] = gLair.lockedFrame;
		int icon = unlocked && gLair.achievementSet >= 0 ? animFind(&gSets[gLair.achievementSet].data, achievementId(i)) : -1;
		if (icon >= 0) {
			gLair.iconFrames[i] = gSets[gLair.achievementSet].data.anims[icon].firstFrame;
			animLoadAnimSheets(&gSets[gLair.achievementSet].view, icon);
		}
		Dialog* d = gLair.descriptions ? &gLair.descriptions[i] : NULL;
		if (!d || lairHidden(i))
			continue;
		d->boxW = 244;
		d->boxH = 26;
		d->lineOffsetY = 12;
		d->textSpeed = 0.015f;
		char id[48];
		snprintf(id, sizeof(id), "achvDesc%s", achievementId(i));
		dialogPlay(d, str(id), 0, measure, (void*)joe);
		dialogGoToEndOfBlock(d);
	}
	// PreShow: the Dojo shown, the rest hidden
	lairRooms(LAIR_DOJO);
	lairVisible(gLair.arrowUp, gLairState.arrowUp);
	lairVisible(gLair.arrowDown, gLairState.arrowDown);
	for (int k = 0; k < 4; k++)
		lairVisible(gLair.ticks[k], false);
	// (its pictures' sheets and its fonts in now, behind the black)
	for (int i = 0; i < m->count; i++) {
		if (m->ctl[i].set >= 0)
			animLoadAnimSheets(&gSets[m->ctl[i].set].view, m->ctl[i].anim.anim);
		font(m->menu.controls[i].font);
	}
	font("NutshellNewsEmboss");
	font("NutshellNewsOutline");
	font("AverageJoe");
	return true;
}

void lairBottomPicture(void) { menuBottomPicture(gLair.m, "Background", false); } // (its room: every room's own)

void lairShow(void)
{
	if (!gLair.m)
		return;
	gLairState.shown = true; // (ActiveButtons: Cancel, and LB and RB unless it's locked in the Dojo)
	audioPlayMusic("MISC_Turtle_Lair_Loop", "MISC_Turtle_Lair_Intro", true, true, 1);
	lairChange(LAIR_DOJO);
}

// TurtleLair.PressedUp / PressedDown: the Fitness Journal's pages
static void lairPressedUp(void)
{
	if (gLairState.state == LAIR_POWER_LEVEL && gLairState.powerPage > 0) {
		gLairState.powerPage--;
		gLairState.arrowUp = gLairState.powerPage != 0;
		gLairState.arrowDown = true;
		lairVisible(gLair.arrowUp, gLairState.arrowUp);
		lairVisible(gLair.arrowDown, true);
	}
}

static void lairPressedDown(void)
{
	int pages = (gLair.info.powerLevelCount + LAIR_POWER_PER_PAGE - 1) / LAIR_POWER_PER_PAGE;
	if (gLairState.state == LAIR_POWER_LEVEL && gLairState.powerPage < pages - 1) {
		gLairState.powerPage++;
		gLairState.arrowUp = true;
		gLairState.arrowDown = gLairState.powerPage < pages - 1;
		lairVisible(gLair.arrowUp, true);
		lairVisible(gLair.arrowDown, gLairState.arrowDown);
	}
}

bool lairTick(float dt, u32 down)
{
	if (!gLair.m)
		return true;
	FeMenu* m = gLair.m;
	gLair.inputReset = false;
	// (MenuMove's direction just pressed: x right, y up)
	int dx = (down & KEY_RIGHT ? 1 : 0) - (down & KEY_LEFT ? 1 : 0), dy = (down & KEY_UP ? 1 : 0) - (down & KEY_DOWN ? 1 : 0);
	// FSM.Tick: the Living Room's left and right (its controller's move), the Library's new selection
	if (gLairState.state == LAIR_LIVING_ROOM && dx != 0) {
		lairLivingRoomNumber(dx > 0);
		lairUpdateLivingRoom();
	} else if (gLairState.state == LAIR_LIBRARY && gLairState.selectionChanged) {
		lairUpdateLibrarySelection();
	}
	// GameMenu.Tick: its shown controls (their animations, the description typing in, the carousel), then the
	// focus's moves (not with L or R)
	menuTick(m, dt);
	if (gLair.description >= 0 && m->ctl[gLair.description].dialog && shown(m, gLair.description))
		dialogTick(m->ctl[gLair.description].dialog, dt);
	if (gLair.carousel >= 0 && shown(m, gLair.carousel))
		lairCarouselTick(dt);
	if (!(down & (KEY_L | KEY_R))) {
		if (gLairState.focus == LAIR_FOCUS_DOJO && dy != 0) // (SelectionMenuControl: up and down, wrapping)
			lairSetSelection(gLairState.selection - dy);
		else if (gLairState.focus == LAIR_FOCUS_LIBRARY && dx != 0) // (CarouselControl: left and right)
			lairCarouselMove(-dx);
	}
	// MenuBase.Tick's input: the pages, the rooms (LB the one before, RB the next, while it's shown), Cancel
	if (dy > 0)
		lairPressedUp();
	else if (dy < 0)
		lairPressedDown();
	if ((down & KEY_L) && gLairState.shown && !gLair.lockDojo && !gLair.inputReset)
		lairChange(gLairState.state != LAIR_DOJO ? gLairState.state - 1 : LAIR_LIBRARY);
	if ((down & KEY_R) && gLairState.shown && !gLair.lockDojo && !gLair.inputReset)
		lairChange(gLairState.state != LAIR_LIBRARY ? gLairState.state + 1 : LAIR_DOJO);
	if ((down & KEY_B) && !gLair.inputReset) { // (Cancel: the music stopped, hidden)
		audioStopMusic(0.2f);
		lairChange(LAIR_HIDDEN);
	}
	return gLairState.state == LAIR_HIDDEN;
}

void lairDraw(void)
{
	if (!gLair.m)
		return;
	menuDraw(gLair.m, 0, 0);
	if (gLairState.state == LAIR_POWER_LEVEL)
		lairDrawPowerLevels();
	if (!gLairState.shown)
		return;
	// (its ButtonDisplay: LB and RB, the rooms before and after this one; Cancel)
	int state = gLairState.state, before = state != LAIR_DOJO ? state - 1 : LAIR_LIBRARY;
	int after = state != LAIR_LIBRARY ? state + 1 : LAIR_DOJO;
	Prompt p[3] = {
		{ &gLair.buttonL, NULL, gLair.titles[before] >= 0 ? gLair.m->ctl[gLair.titles[before]].text : "" },
		{ &gLair.buttonR, NULL, gLair.titles[after] >= 0 ? gLair.m->ctl[gLair.titles[after]].text : "" },
		{ &gButtonB, "BackWhite", NULL },
	};
	if (gLair.lockDojo)
		drawPromptRow(p + 2, 1, "NutshellNewsOutline", C2D_Color32(0, 80, 208, 255));
	else
		drawPromptRow(p, 3, "NutshellNewsOutline", C2D_Color32(0, 80, 208, 255));
}

void lairClose(void)
{
	if (!gLair.m)
		return;
	gMenus[2] = NULL;
	menuClose(gLair.m);
	freeGlyph(&gLair.buttonL);
	freeGlyph(&gLair.buttonR);
	freeGlyph(&gLair.windowPatch);
	free(gLair.descriptions);
	for (int s = 0; s < MAX_SETS; s++)
		if (gLair.pinned[s])
			gSets[s].pinned = false;
	memset(&gLair, 0, sizeof(gLair));
	freeUnusedSets(); // (its pictures out)
}

// ---- The How To Play's HUD (HowToPlay: its menus under and over the game, the controls text and its action
// flashes, the notes by the panels, hold to skip) ----

#define HTP_MAX_ACTIONS 8
#define HTP_MAX_GLYPHS  24
#define HTP_SET         "anim/Menu/HowToPlay/HowToPlay.anm"
// (HowToControls, its DialogControl: BoxSize 472 x 34, LineOffset 16, its text centered both ways: its one line's
// middle half the box in, its baseline half the box less half a line down)
#define HTP_CONTROLS_BOX_W 472
#define HTP_CONTROLS_BOX_H 34
#define HTP_CONTROLS_LINE  16
#define HTP_TOP_DY         ((float)(HUD_H - SCREEN_H) / 2) // (the title and the progress: game y on the 3DS's screen)
// (the bottom stripe with the controls text on it, and the note under it, a little lower on the 3DS's shorter screen
// (the user's call))
#define HTP_STRIPE_DY      8.0f
#define HTP_CONTROLS_DY    HTP_STRIPE_DY
#define HTP_NOTE_DY        HTP_STRIPE_DY
// (the hold to skip prompt, not at the screen's bottom right as in the game, where it would cover the controls text:
// above the stripe at the screen's right edge (the user's call). Its right end and baseline: it reaches 17 px above
// the baseline (the button) and 12 below (its gauge), the stripe's top at the 3DS's 187 (179 + HTP_STRIPE_DY))
#define HTP_SKIP_X         ((float)SCREEN_W - 4)
#define HTP_SKIP_Y         172.0f

// A How To Play text laid out (RefreshDisplayedActions: each [action=...] code's place from the line's start)
typedef struct {
	float x[HTP_MAX_ACTIONS];
	char  action[HTP_MAX_ACTIONS][32];
	int   count;
	float width; // (MeasureString's: no spacing after its last letter)
} HtpLine;

static struct {
	FeMenu*    bg; // HowToPlayBG (RenderUnderGame)
	FeMenu*    fg; // HowToPlayFG
	int        header, progress, flipLeft, flipRight, controls, extraNote, unlocked;
	int        set; // (the How To Play's animations: the action flashes' arrow, the notes' arrows)
	Animator   flashArrow, arrowLeft, arrowUp;
	bool       arrowLeftVisible, arrowUpVisible;
	float      headerTimer;
	HoldToSkip skip;
	int        sequenceSerial, flashSerial;
	bool       noteShown;     // (_noteTextDelayFinished, as the HUD last saw it)
	const LvlHowToPlaySequence* seq; // the current sequence's (its texts and notes)
	char       controlsText[192]; // its controls text (upper case: the DialogControl's Case)
	HtpLine    line;
	char       unlockedText[96]; // the "unlocked at" label with the power level's icon
	struct { char name[32]; ButtonGlyph g; } glyphs[HTP_MAX_GLYPHS]; // (the buttons, also pressed; the icons)
	bool       story;
} gHowTo;

static const ButtonGlyph* htpGlyph(const char* name)
{
	for (int k = 0; k < HTP_MAX_GLYPHS; k++) {
		if (gHowTo.glyphs[k].name[0] && !strcmp(gHowTo.glyphs[k].name, name))
			return gHowTo.glyphs[k].g.ok ? &gHowTo.glyphs[k].g : NULL;
		if (!gHowTo.glyphs[k].name[0]) {
			snprintf(gHowTo.glyphs[k].name, sizeof(gHowTo.glyphs[k].name), "%s", name);
			loadGlyph(&gHowTo.glyphs[k].g, name);
			return gHowTo.glyphs[k].g.ok ? &gHowTo.glyphs[k].g : NULL;
		}
	}
	return NULL;
}

// A code's glyph: an action's button (pressed: its "_Selected" look, ButtonRender's flash) or an icon
static const ButtonGlyph* htpCodeGlyph(const char* code, size_t n, bool icon, bool pressed)
{
	char name[32];
	if (icon) {
		iconGlyphName(code, n, name, sizeof(name));
	} else {
		const char* button = actionGlyphName(code, n);
		if (!button)
			return NULL;
		snprintf(name, sizeof(name), pressed ? "%s_Selected" : "%s", button);
	}
	return htpGlyph(name);
}

// GameFont.Render of a How To Play text on its baseline at (x, y) (drawn only with `draw`): its letters; an
// [action=X] code, X's button (its top centered on the 'A's height, as GameFont places it); an [icon=X] code, the icon
// a pixel higher. Its actions' places and its width (MeasureString's) into line, if given.
static void htpText(const GameFont* f, const char* text, float x, float y, u32 color, u32 outline, bool draw,
                    HtpLine* line)
{
	int ah = fontGlyphHeight(f, 'A');
	float x0 = x, width = 0;
	char run[192];
	size_t rn = 0;
	if (line)
		line->count = 0;
	for (const char* p = text;; p++) {
		const char* end = *p == '[' ? strchr(p, ']') : NULL;
		bool action = end && !strncasecmp(p + 1, "action=", 7), icon = end && !strncasecmp(p + 1, "icon=", 5);
		if (*p && !action && !icon) {
			if (rn + 2 < sizeof(run))
				run[rn++] = *p;
			continue;
		}
		if (rn) { // (the letters so far, then the spacing after the last as the text goes on)
			run[rn] = 0;
			if (draw)
				fontDraw(f, run, x, y, 1, color, outline, DEPTH);
			width = x - x0 + fontMeasureWidth(f, run);
			run[rn] = 'X';
			run[rn + 1] = 0;
			x += fontMeasureWidth(f, run) - fontMeasureWidth(f, "X");
			rn = 0;
		}
		if (!*p)
			break;
		const char* name = p + (icon ? 6 : 8);
		size_t n = (size_t)(end - name);
		if (action && line && line->count < HTP_MAX_ACTIONS) {
			line->x[line->count] = x - x0;
			snprintf(line->action[line->count], sizeof(line->action[0]), "%.*s", (int)n, name);
			line->count++;
		}
		const ButtonGlyph* g = htpCodeGlyph(name, n, icon, false);
		if (g) {
			if (draw)
				drawGlyph(g, x, y - (float)g->h - (float)(int)((float)(ah - g->h) / 2.0f) - (icon ? 1 : 0));
			x += (float)g->w;
		}
		width = x - x0;
		p = end;
	}
	if (line)
		line->width = width;
}

// string.Format with two numbers ({0}, {1})
static void format2(char* out, size_t max, const char* fmt, int a, int b)
{
	char n[16], first[96];
	snprintf(n, sizeof(n), "%d", a);
	format1(first, sizeof(first), fmt, n);
	const char* at = strstr(first, "{1}");
	if (at)
		snprintf(out, max, "%.*s%d%s", (int)(at - first), first, b, at + 3);
	else
		snprintf(out, max, "%s", first);
}

void htpHudFree(void)
{
	gMenus[0] = gMenus[1] = NULL;
	menuClose(gHowTo.bg);
	menuClose(gHowTo.fg);
	for (int k = 0; k < HTP_MAX_GLYPHS; k++)
		freeGlyph(&gHowTo.glyphs[k].g);
	freeAllSets();
	freeFrontendData();
	gFontSource = NULL;
	memset(&gHowTo, 0, sizeof(gHowTo));
}

bool htpHudLoad(const GameFont* (*fontSource)(const char* name), bool story)
{
	htpHudFree();
	gFontSource = fontSource;
	if (!loadFrontendData()) {
		htpHudFree();
		return false;
	}
	gHowTo.bg = gMenus[0] = menuOpen("HowToPlayBG", NULL);
	gHowTo.fg = gMenus[1] = menuOpen("HowToPlayFG", NULL);
	if (!gHowTo.bg || !gHowTo.fg) {
		htpHudFree();
		return false;
	}
	gHowTo.story = story;
	FeMenu* fg = gHowTo.fg;
	gHowTo.header = find(fg, "HowToHeader", -1);
	gHowTo.progress = find(fg, "HowToProgress", -1);
	gHowTo.flipLeft = find(fg, "ControlsFlipLeft", gHowTo.progress);
	gHowTo.flipRight = find(fg, "ControlsFlipRight", gHowTo.progress);
	gHowTo.controls = find(fg, "HowToControls", -1);
	gHowTo.extraNote = find(fg, "HowToExtraNote", gHowTo.controls);
	gHowTo.unlocked = find(fg, "UnlockedAtLabel", gHowTo.controls);
	// (the corner piece at the 3DS screen's top left, as the other menus' are)
	int bracket = find(gHowTo.bg, "Header", -1);
	if (bracket >= 0) {
		gHowTo.bg->ctl[bracket].dx = (float)(HUD_W - SCREEN_W) / 2;
		gHowTo.bg->ctl[bracket].dy = (float)(HUD_H - SCREEN_H) / 2;
	}
	// (the title and the page's progress from the 3DS screen's top, as from the game screen's, as the pause menu's
	// titles are: the title's bob not cut off by the 3DS's shorter screen; the title's set with its bob as it ticks)
	for (int i = 0; i < fg->count; i++) {
		bool inProgress = gHowTo.progress >= 0 && (i == gHowTo.progress || menuIsInside(&fg->menu, i, gHowTo.progress));
		if (i == gHowTo.header || inProgress)
			fg->ctl[i].dy = HTP_TOP_DY;
	}
	int stripe = find(fg, "AnimatedObjectControl", -1); // (the bottom stripe: its "Stripe" animation)
	if (stripe >= 0)
		fg->ctl[stripe].dy = HTP_STRIPE_DY;
	// (all their pictures loaded now, the arrows' too, and the buttons and icons the texts show)
	FeMenu* menus[2] = { gHowTo.bg, fg };
	for (int m = 0; m < 2; m++)
		for (int i = 0; i < menus[m]->count; i++)
			if (menus[m]->ctl[i].set >= 0)
				animLoadAllSheets(&gSets[menus[m]->ctl[i].set].view);
	gHowTo.set = loadSet(HTP_SET, 1);
	if (gHowTo.set >= 0) {
		const AnimSet* d = &gSets[gHowTo.set].data;
		animLoadAllSheets(&gSets[gHowTo.set].view);
		animatorInit(&gHowTo.flashArrow, d);
		animatorSetAnim(&gHowTo.flashArrow, animFind(d, "Buttonarrow"));
		animatorInit(&gHowTo.arrowLeft, d);
		animatorSetAnim(&gHowTo.arrowLeft, animFind(d, "Arrowleft"));
		animatorInit(&gHowTo.arrowUp, d);
		animatorSetAnim(&gHowTo.arrowUp, animFind(d, "Arrowup"));
	}
	static const char* const kGlyphs[] = { "ButtonA", "ButtonB", "ButtonX", "ButtonY", "ButtonLB", "ButtonRB",
	                                       "ButtonArrowLeft", "ButtonArrowRight", "ButtonArrowUp", "ButtonArrowDown",
	                                       "PwrLvl3", "PwrLvl6", "PwrLvl8" };
	for (unsigned k = 0; k < sizeof(kGlyphs) / sizeof(kGlyphs[0]); k++) {
		htpGlyph(kGlyphs[k]);
		if (strncmp(kGlyphs[k], "PwrLvl", 6)) {
			char pressed[32];
			snprintf(pressed, sizeof(pressed), "%s_Selected", kGlyphs[k]);
			htpGlyph(pressed);
		}
	}
	return true;
}

void htpHudBottomPicture(void) { menuBottomPicture(gHowTo.bg, "Background", false); }

static void htpShow(int i, bool visible)
{
	if (i >= 0)
		gHowTo.fg->ctl[i].visible = visible;
}

void htpHudReset(const HowToPlay* h)
{
	if (!gHowTo.fg)
		return;
	gHowTo.headerTimer = 0;
	holdToSkipReset(&gHowTo.skip);
	if (gHowTo.set >= 0) {
		animatorReset(&gHowTo.flashArrow);
		animatorReset(&gHowTo.arrowLeft);
		animatorReset(&gHowTo.arrowUp);
	}
	gHowTo.arrowLeftVisible = gHowTo.arrowUpVisible = false;
	htpShow(gHowTo.progress, false);
	htpShow(gHowTo.controls, false);
	htpShow(gHowTo.extraNote, false);
	htpShow(gHowTo.unlocked, false);
	gHowTo.sequenceSerial = h->sequenceSerial;
	gHowTo.flashSerial = h->flashSerial;
	gHowTo.noteShown = h->noteTextDelayFinished;
	gHowTo.seq = NULL;
	gHowTo.controlsText[0] = gHowTo.unlockedText[0] = 0;
	gHowTo.line.count = 0;
}

// StateHowToPlay's setup of a sequence just started: its progress, its controls text (RefreshDisplayedActions), its
// extra note (shown once the notes' delay is over), the power level it's unlocked at (story mode)
static void htpSequenceStarted(const HowToPlay* h)
{
	const LvlHowToPlaySequence* d = howToPlayCurrent(h);
	gHowTo.seq = d;
	if (!d)
		return;
	FeCtl* c = gHowTo.fg->ctl;
	htpShow(gHowTo.progress, true);
	if (gHowTo.progress >= 0) // (_sequenceIndex + 1 before it goes on)
		format2(c[gHowTo.progress].text, sizeof(c[0].text), str("mnuHowToProgress"), h->sequenceIndex, h->count);
	htpShow(gHowTo.controls, true);
	snprintf(gHowTo.controlsText, sizeof(gHowTo.controlsText), "%s", str(d->controlsText));
	upper(gHowTo.controlsText);
	htpShow(gHowTo.extraNote, false);
	if (gHowTo.extraNote >= 0)
		snprintf(c[gHowTo.extraNote].text, sizeof(c[0].text), "%s", d->extraNoteText[0] ? str(d->extraNoteText) : "");
	gHowTo.arrowLeftVisible = gHowTo.arrowUpVisible = false;
	bool unlocked = d->powerLevelRequirement > 0 && gHowTo.story;
	htpShow(gHowTo.unlocked, unlocked);
	if (unlocked)
		snprintf(gHowTo.unlockedText, sizeof(gHowTo.unlockedText), "%s [icon=Menu/Icons/PwrLvl%d]",
		         str("mnuHowToUnlockedAtPowerLevel"), (int)d->powerLevelRequirement);
	const GameFont* f = gHowTo.controls >= 0 ? font(gHowTo.fg->menu.controls[gHowTo.controls].font) : NULL;
	if (f)
		htpText(f, gHowTo.controlsText, 0, 0, 0, 0, false, &gHowTo.line);
	else
		gHowTo.line.count = 0;
}

void htpHudTick(HowToPlay* h, u32 held, float dt)
{
	if (!gHowTo.fg)
		return;
	if (h->sequenceSerial != gHowTo.sequenceSerial) {
		gHowTo.sequenceSerial = h->sequenceSerial;
		htpSequenceStarted(h);
	}
	// (_menuBG and _menuFG's Tick: their animations, the hold to skip; held long enough, the next HUD tick's Exit)
	menuTick(gHowTo.bg, dt);
	menuTick(gHowTo.fg, dt);
	holdToSkipTick(&gHowTo.skip, held, dt);
	h->skipTriggered = holdToSkipTriggered(&gHowTo.skip);
	if (gHowTo.set < 0)
		return;
	if (gHowTo.arrowLeftVisible)
		animatorTick(&gHowTo.arrowLeft, dt);
	if (gHowTo.arrowUpVisible)
		animatorTick(&gHowTo.arrowUp, dt);
	// (the header's bob: 3 px up and down)
	gHowTo.headerTimer += dt;
	if (gHowTo.header >= 0)
		gHowTo.fg->ctl[gHowTo.header].dy = HTP_TOP_DY + (float)sin((double)(gHowTo.headerTimer * 3.0f)) * 3.0f;
	// (UpdateActionFlashes: the arrow from its start at each flash added, ticked while flashes show)
	if (h->flashSerial != gHowTo.flashSerial) {
		gHowTo.flashSerial = h->flashSerial;
		animatorReplay(&gHowTo.flashArrow);
	}
	if (h->flashArrowVisible)
		animatorTick(&gHowTo.flashArrow, dt);
	// (the notes' delay over: the extra note shown if there's one, each arrow from its start if it has something to
	// point at)
	if (h->noteTextDelayFinished && !gHowTo.noteShown && gHowTo.seq) {
		const LvlHowToPlaySequence* q = gHowTo.seq;
		htpShow(gHowTo.extraNote, q->extraNoteText[0] != 0);
		gHowTo.arrowLeftVisible = q->consumesNinjaPower || q->replenishesNinjaPower || q->requiresFullNinjaPower;
		if (gHowTo.arrowLeftVisible)
			animatorReplay(&gHowTo.arrowLeft);
		gHowTo.arrowUpVisible = q->consumedHP > 0 || q->restoredHPToOtherPlayer > 0;
		if (gHowTo.arrowUpVisible)
			animatorReplay(&gHowTo.arrowUp);
	}
	gHowTo.noteShown = h->noteTextDelayFinished;
}

void htpHudDrawUnder(float ox, float oy)
{
	if (!gHowTo.bg)
		return;
	// (under the game: its depth not written, the game's drawn over it at its own)
	C2D_Flush();
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
	menuDraw(gHowTo.bg, ox, oy);
	C2D_Flush();
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL); // (citro2d's)
}

// The controls text's line: its left and its baseline
static void htpControlsLine(float ox, float oy, float* left, float* baseline)
{
	const MenuControlData* d = &gHowTo.fg->menu.controls[gHowTo.controls];
	*left = ox + d->x + ceilf(HTP_CONTROLS_BOX_W / 2.0f) - floorf(gHowTo.line.width / 2.0f);
	*baseline = oy + d->y + HTP_CONTROLS_BOX_H / 2.0f - HTP_CONTROLS_LINE / 2.0f + HTP_CONTROLS_DY;
}

void htpHudDraw(const HowToPlay* h, float ox, float oy)
{
	(void)h;
	if (!gHowTo.fg)
		return;
	FeMenu* m = gHowTo.fg;
	FeCtl* c = m->ctl;
	// (the menu's controls as it has them, but for those drawn here: the progress's buttons, the controls text and the
	// notes under it, the hold to skip)
	bool extraNote = gHowTo.extraNote >= 0 && c[gHowTo.extraNote].visible;
	bool unlocked = gHowTo.unlocked >= 0 && c[gHowTo.unlocked].visible;
	htpShow(gHowTo.extraNote, false);
	htpShow(gHowTo.unlocked, false);
	menuDraw(m, ox, oy);
	htpShow(gHowTo.extraNote, extraNote);
	htpShow(gHowTo.unlocked, unlocked);
	// ButtonControl: the page's button (its action's: L, R), centered on its place, its top 16 px above it
	int flips[2] = { gHowTo.flipLeft, gHowTo.flipRight };
	for (int k = 0; k < 2; k++) {
		if (flips[k] < 0 || !shown(m, flips[k]))
			continue;
		const ButtonGlyph* g = htpGlyph(k ? "ButtonRB" : "ButtonLB");
		const MenuControlData* d = &m->menu.controls[flips[k]];
		if (g)
			drawGlyph(g, ox + d->x - (float)(g->w / 2), oy + d->y + c[flips[k]].dy - (float)(g->h + 1 - g->h / 2));
	}
	if (gHowTo.controls >= 0 && shown(m, gHowTo.controls)) {
		const MenuControlData* d = &m->menu.controls[gHowTo.controls];
		const GameFont* f = font(d->font);
		float left, baseline;
		htpControlsLine(ox, oy, &left, &baseline);
		if (f)
			htpText(f, gHowTo.controlsText, left, baseline, c[gHowTo.controls].textColor, c[gHowTo.controls].outlineColor,
			        true, NULL);
		const GameFont* small = font("AverageJoe"); // (the notes': a MenuTextControl without a font, the first)
		if (extraNote && small) {
			const MenuControlData* n = &m->menu.controls[gHowTo.extraNote];
			menuDrawTextAligned(small, c[gHowTo.extraNote].text, ox + n->x, oy + n->y + HTP_NOTE_DY, n->alignment, 1,
			                    c[gHowTo.extraNote].textColor, c[gHowTo.extraNote].outlineColor);
		}
		if (unlocked) {
			const MenuControlData* n = &m->menu.controls[gHowTo.unlocked];
			const GameFont* uf = font(n->font);
			if (uf) {
				HtpLine l;
				htpText(uf, gHowTo.unlockedText, 0, 0, 0, 0, false, &l);
				htpText(uf, gHowTo.unlockedText, ox + n->x - ceilf(l.width / 2.0f), oy + n->y + HTP_NOTE_DY,
				        c[gHowTo.unlocked].textColor, c[gHowTo.unlocked].outlineColor, true, NULL);
			}
		}
	}
	holdToSkipDrawAt(&gHowTo.skip, str("mnuHoldToSkip"), HTP_SKIP_X, HTP_SKIP_Y);
}

// HowToPlay.DrawTextCenterClamped: centered on x, kept 8 px in from the screen's sides (the 3DS screen's here)
static void htpNoteText(const GameFont* f, float x, float y, const char* text)
{
	float w = fontMeasureWidth(f, text);
	x -= ceilf(w * 0.5f);
	if (x < 8)
		x = 8;
	if (x + w > SCREEN_W - 8)
		x -= x + w - (SCREEN_W - 8);
	fontDraw(f, text, roundf(x), roundf(y), 1, C2D_Color32(255, 255, 255, 255), C2D_Color32(0, 0, 0, 255), DEPTH);
}

void htpHudDrawNotes(int playerIndex, float zx, float zy, float zw, float zh, float ox, float oy)
{
	const LvlHowToPlaySequence* q = gHowTo.seq;
	const GameFont* f = font("AverageJoe");
	if (!gHowTo.fg || !q || !f || !gHowTo.noteShown)
		return;
	// (Rectangle's: whole pixels, its middle and bottom too)
	int x = (int)zx, y = (int)zy, w = (int)zw, hh = (int)zh;
	float cx = ox + (float)(x + w / 2), bottom = oy + (float)(y + hh);
	const AnimSet* v = gHowTo.set >= 0 ? &gSets[gHowTo.set].view : NULL;
	char text[96];
	if (playerIndex == 0) {
		if (q->consumesNinjaPower || q->replenishesNinjaPower || q->requiresFullNinjaPower) {
			if (q->consumesNinjaPower)
				htpNoteText(f, cx, bottom + 16, str("mnuHowToConsumesNinjaPower"));
			if (q->replenishesNinjaPower)
				htpNoteText(f, cx, bottom + 16, str("mnuHowToReplenishesNinjaPower"));
			if (q->requiresFullNinjaPower) {
				char n[12];
				snprintf(n, sizeof(n), "%d", (int)gSettings.maxNinjaPowerStacks);
				format1(text, sizeof(text), str("mnuHowToRequiresNinjaPower"), n);
				htpNoteText(f, cx, bottom + 16, text);
			}
			if (v && gHowTo.arrowLeftVisible)
				animDrawFrame(v, 0, animatorFrame(&gHowTo.arrowLeft), ox + (float)(x + w + 2), oy + (float)(y + hh / 2 + 2),
				              DEPTH, false);
		}
		if (q->consumedHP > 0) {
			char n[12];
			snprintf(n, sizeof(n), "%d", (int)q->consumedHP);
			format1(text, sizeof(text), str("mnuHowToCostsHealthPoints"), n);
			htpNoteText(f, cx, bottom + 30, text);
			if (v && gHowTo.arrowUpVisible)
				animDrawFrame(v, 0, animatorFrame(&gHowTo.arrowUp), cx, bottom + 4, DEPTH, false);
		}
	} else if (playerIndex == 1 && q->restoredHPToOtherPlayer > 0) {
		char n[12];
		snprintf(n, sizeof(n), "%d", (int)q->restoredHPToOtherPlayer);
		format1(text, sizeof(text), str("mnuHowToReceivesHealthPoints"), n);
		htpNoteText(f, cx, bottom + 30, text);
		if (v && gHowTo.arrowUpVisible)
			animDrawFrame(v, 0, animatorFrame(&gHowTo.arrowUp), cx, bottom + 4, DEPTH, false);
	}
}

void htpHudDrawFlashes(const HowToPlay* h, float ox, float oy)
{
	if (!gHowTo.fg || gHowTo.controls < 0)
		return;
	const GameFont* f = font(gHowTo.fg->menu.controls[gHowTo.controls].font);
	if (!f)
		return;
	int ah = fontGlyphHeight(f, 'A');
	float left, baseline;
	htpControlsLine(ox, oy, &left, &baseline);
	for (int i = 0; i < h->flashCount; i++) {
		int a = h->flashes[i].action;
		if (a < 0 || a >= gHowTo.line.count)
			continue;
		size_t n = strlen(gHowTo.line.action[a]);
		const ButtonGlyph* g = htpCodeGlyph(gHowTo.line.action[a], n, false, false);
		const ButtonGlyph* pressed = htpCodeGlyph(gHowTo.line.action[a], n, false, true);
		if (!g)
			continue;
		// (RenderActionFlashes: the button pressed a pixel above where the text has it, then the arrow over its middle)
		float x = left + gHowTo.line.x[a];
		float top = baseline - (float)g->h - (float)(int)((float)(ah - g->h) / 2.0f) - 1;
		if (pressed)
			drawGlyph(pressed, x, top);
		if (gHowTo.set >= 0 && h->flashArrowVisible)
			animDrawFrame(&gSets[gHowTo.set].view, 0, animatorFrame(&gHowTo.flashArrow), floorf(x + (float)(g->w / 2) - 1),
			              floorf(top + (float)g->h + 1 - 24), DEPTH, false);
	}
}

#include "frontend_survival.inl"
