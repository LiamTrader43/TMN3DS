// Story mode's world map: WorldMap (the HUD), WorldMapWaypoint and its kinds, WorldMapPathPiece, WorldMapPathLink,
// WorldMapVehicle and WorldMapCamera, from worldmap.txt (tools/pack_worldmap.py) over the scene stage/WorldMap.stg.
//
// The side missions with them: their reveals (StateRevealAvailableSideMission / StateRevealRedeemableSideMission),
// overview, "complete but not claimed" icons and SideMissionMenu (frontend.c's sideMenu*), through StateFadeToState.
// The Turtle Lair (X: frontend.c's lair*) the same way.
//
// Not the port's: the blimp zones (the map has none), online play.
#include "worldmap.h"
#include "frontend.h"

#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "achievements.h"
#include "anim.h"
#include "audio.h"
#include "camera.h"
#include "data.h"
#include "playlog.h"
#include "save.h"
#include "scene.h"
#include "stage.h"
#include "netplay.h"
#include "titlecard.h"

// (viewers.h's co-op lockstep, outside a stage)
struct GameCoop;
void gameCoopBegin(struct GameCoop* coop, uint32_t session);
int  gameCoopStep(struct GameCoop* coop, NetInput out[NET_MAX_PLAYERS]);
uint32_t gameCoopLeft(const struct GameCoop* coop);
void gameCoopPrint(uint32_t frame, uint32_t print);
void gameCoopMute(bool mute);
// (game.c's: a co-op player still picking its hero (joined a stage as it went), picking it on the map, in step: who's
// picking (a bit each), the hero and palette row it's on, its input's tick: 1 moved, 2 picked)
int  gameMapPicking(const struct GameCoop* coop);
void gameMapPickNow(int k, int* hero, int* palette);
int  gameMapPickTick(struct GameCoop* coop, int k, u32 down);
// (...and a player with its hero dropping it, picking again: the host's own excepted)
bool gameMapUnpick(struct GameCoop* coop, int k);

#ifndef FRAME_TIME
#define FRAME_TIME  (1.0f / 60.0f)
#endif
#define MAX_WP      32
#define MAX_PIECES  48
#define MAX_REVEALS 32
#define MAX_SETS    24
#define MAX_STAGES  20
#define MAX_CAMEOS  32
#define MAX_COLLECTIBLES 48
#define MAX_LIST    64
#define VIEW_X      ((CAMERA_FRAME_W - 400) / 2) // (the 3DS's 400x240 in the middle of the game's 480x270)
#define VIEW_Y      ((CAMERA_FRAME_H - 240) / 2)
#define PI_F        3.14159265358979323846f

// GameSettings: WorldMapCameraOffset, WorldMapPanSpeed
static const float kCameraOffsetX = 0, kCameraOffsetY = -64, kPanSpeed = 150;
static const char* const kFirstStage = "Stage01"; // (GameSettings.FirstStageName)

enum { DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT, DIR_COUNT };
enum { LOCKED, UNLOCKED_BUT_HIDDEN, JUST_UNLOCKED, UNLOCKED, COMPLETED };
enum {
	UT_NONE, UT_ALWAYS, UT_ON_UNLOCKED, UT_ON_UNLOCKED_NOT_HIDDEN, UT_ON_COMPLETE, UT_ON_COMPLETE_AND_FORCE_UNLOCK,
	UT_ON_UNLOCK_U, UT_ON_UNLOCK_D, UT_ON_UNLOCK_L, UT_ON_UNLOCK_R
};
enum { ENTER_ALWAYS_STOP, ENTER_PASSTHROUGH_IF_HIDDEN, ENTER_PASSTHROUGH };
enum { LT_NONE, LT_A_TO_A, LT_B_TO_B, LT_A_TO_B, LT_B_TO_A, LT_WP_TO_A, LT_WP_TO_B, LT_A_TO_WP, LT_B_TO_WP };
enum { PT_NONE, PT_CORNER_DL, PT_CORNER_DR, PT_CORNER_UL, PT_CORNER_UR, PT_STRAIGHT_UD, PT_STRAIGHT_LR, PT_FREE_FORM };
enum { WP_LEVEL, WP_SECTOR, WP_VEHICLE, WP_SIDE };
// WorldMap.States
enum {
	ST_REVEAL_PATHS, ST_REVEAL_AVAILABLE_SIDE_MISSION, ST_REVEAL_REDEEMABLE_SIDE_MISSION, ST_REVEAL_WAYPOINT, ST_VEHICLE,
	ST_VEHICLE_AUTO_MOVING, ST_TELEPORT, ST_TELEPORT_FADE, ST_WAIT_FOR_POPUP, ST_FADE_TO_STATE, ST_SIDE_MISSION,
	ST_TURTLE_LAIR, ST_WAITING_FOR_PLAYERS
};

// The map's objects by reference: the waypoints 0 to MAX_WP - 1, then the path pieces
#define PIECE_REF(i) (MAX_WP + (i))
#define IS_PIECE(r)  ((r) >= MAX_WP)

// WorldMapPathLink (its Origin the object holding it)
typedef struct {
	int origin, dest; // object references (-1: none)
	int type;
} Link;

typedef struct {
	int      set;
	Animator anim;
	float    ox, oy;
} Marker;

typedef struct {
	int      kind;
	char     name[40];
	uint8_t  id[16];
	float    x, y;
	bool     dimX;
	int      unlock[DIR_COUNT];
	char     stage[16];
	uint8_t  destId[16];
	int      dest;             // a sector transition's DestinationWaypoint (-1: none)
	Marker   markers[4];
	int      markerCount;
	char     npcs[4][16];      // a side mission's NPCTypeNeeded
	int      npcCount;
	char     collectible[16];  // its CollectiblesTypeNeeded
	int      reward;           // its RewardPoints
	char     revealSet[96];    // its RevealAnimationPath (romfs path)
	float    iconX, iconY;     // its IconCompleteButNotClaimedOffset
	int      iconSet;          // its _iconCompleteButNotClaimed (the NPCs set's Notification; -1: none)
	Animator icon;
	bool     iconVisible;
	Link     link[DIR_COUNT];  // PathLink
	bool     linkLocked[DIR_COUNT];
	int      state;
	bool     active, revealing;
	Animator anim;
	bool     animVisible;
} Waypoint;

typedef struct {
	char  name[40];
	float x, y;
	int   type, size;
	float ffx, ffy;
	char  reveal[40];
	int   revealIndex;
	Link  a, b;
} Piece;

// A path reveal (BasicAnimatedGameObject, not active at the start)
typedef struct {
	char     name[40];
	int      set;
	float    x, y;
	char     layer[32];
	bool     active;
	Animator anim;
	float    camX, camY; // CameraFollowPosition
} Reveal;

typedef struct {
	char    path[96];
	AnimSet data, view;
	bool    ok;
} MapSet;

typedef struct {
	char    stage[16];
	int     items;               // cameos and collectibles
	int     index, episode;      // StageData.Index, EpisodeNumber
	uint8_t challenges[3][4][16]; // at each difficulty
	char    titles[3][4][96];    // (their GetChallengeTitle)
	int     challengeCount[3];
} StageInfo;

static struct {
	Waypoint  wp[MAX_WP];
	int       wpCount;
	Piece     pieces[MAX_PIECES];
	int       pieceCount;
	Reveal    reveals[MAX_REVEALS];
	int       revealCount;
	MapSet    sets[MAX_SETS];
	int       setCount;
	StageInfo stages[MAX_STAGES];
	int       stageCount;
	// (the stages' cameos and collectibles: each in its stage, M.stages')
	struct { uint8_t id[16]; char type[16]; int stage; } cameos[MAX_CAMEOS];
	int       cameoCount;
	struct { uint8_t id[16]; char type[16]; int stage; } collectibles[MAX_COLLECTIBLES]; // (StageList.CollectibleList)
	int       collectibleCount;
	struct { int scoreCost; char unlocks[48]; } powerLevels[LAIR_MAX_POWER_LEVELS]; // (PowerLevelList's)
	int       powerLevelCount;
	float     cityZone[4], dimXZone[4];
	float     vehicleSpeed;
	char      vehicleLayer[32];
	int       justCompleted; // (GameInfo.CurrentStageData with HasJustCompletedCurrentLevel: 0 none)
} M;

// ---- Data ----

static int loadSet(const char* path)
{
	for (int i = 0; i < M.setCount; i++)
		if (!strcmp(M.sets[i].path, path))
			return M.sets[i].ok ? i : -1;
	if (M.setCount >= MAX_SETS)
		return -1;
	MapSet* s = &M.sets[M.setCount];
	memset(s, 0, sizeof(*s));
	snprintf(s->path, sizeof(s->path), "%s", path);
	size_t size;
	void* blob = dataReadFile(path, &size);
	s->ok = blob && animDataParse(&s->data, blob, size) && animLoadSheets(&s->view, &s->data, 1);
	if (!s->ok && blob && !s->data.blob)
		free(blob);
	return s->ok ? M.setCount++ : (M.setCount++, -1);
}

static void freeSets(void)
{
	for (int i = 0; i < M.setCount; i++)
		if (M.sets[i].ok) {
			animFreeSheets(&M.sets[i].view);
			animDataFree(&M.sets[i].data);
		}
	M.setCount = 0;
}

static void parseGuid(const char* s, uint8_t out[16])
{
	memset(out, 0, 16);
	for (int i = 0; i < 16 && s[2 * i] && s[2 * i + 1]; i++) {
		char hex[3] = { s[2 * i], s[2 * i + 1], 0 };
		out[i] = (uint8_t)strtoul(hex, NULL, 16);
	}
}

// The line's tab separated fields (in place)
static int fields(char* line, char** out, int max)
{
	int n = 0;
	for (char* p = line; p && n < max;) {
		out[n++] = p;
		char* t = strchr(p, '\t');
		if (t)
			*t++ = 0;
		p = t;
	}
	return n;
}

static StageInfo* stageInfo(const char* stage)
{
	for (int i = 0; i < M.stageCount; i++)
		if (!strcmp(M.stages[i].stage, stage))
			return &M.stages[i];
	if (M.stageCount >= MAX_STAGES)
		return NULL;
	StageInfo* s = &M.stages[M.stageCount++];
	memset(s, 0, sizeof(*s));
	snprintf(s->stage, sizeof(s->stage), "%s", stage);
	return s;
}

static bool loadData(void)
{
	size_t size;
	char* raw = dataReadFile("worldmap.txt", &size);
	if (!raw)
		return false;
	char* t = realloc(raw, size + 1);
	if (!t) {
		free(raw);
		return false;
	}
	t[size] = 0;
	char* save = NULL;
	int stage = -1; // (the last T line's: its cameos' and collectibles' lines follow it)
	for (char* line = strtok_r(t, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		char* f[24];
		int n = fields(line, f, 24);
		if (f[0][0] == 'W' && n >= 16 && M.wpCount < MAX_WP) {
			Waypoint* w = &M.wp[M.wpCount++];
			memset(w, 0, sizeof(*w));
			w->kind = f[1][0] == 'L' ? WP_LEVEL : f[1][0] == 'S' ? WP_SECTOR : f[1][0] == 'V' ? WP_VEHICLE : WP_SIDE;
			snprintf(w->name, sizeof(w->name), "%s", f[2]);
			parseGuid(f[3], w->id);
			w->x = strtof(f[4], NULL);
			w->y = strtof(f[5], NULL);
			w->dimX = f[6][0] == '1';
			for (int d = 0; d < DIR_COUNT; d++)
				w->unlock[d] = atoi(f[7 + d]);
			snprintf(w->stage, sizeof(w->stage), "%s", strcmp(f[11], "-") ? f[11] : "");
			parseGuid(strcmp(f[12], "-") ? f[12] : "", w->destId);
			w->dest = -1;
			if (strcmp(f[13], "-")) { // (markers: "set,x,y|...")
				char* ms = NULL;
				for (char* m = strtok_r(f[13], "|", &ms); m && w->markerCount < 4; m = strtok_r(NULL, "|", &ms)) {
					char* c1 = strchr(m, ',');
					char* c2 = c1 ? strchr(c1 + 1, ',') : NULL;
					if (!c2)
						continue;
					*c1 = 0;
					Marker* mk = &w->markers[w->markerCount++];
					mk->set = loadSet(m);
					mk->ox = strtof(c1 + 1, NULL);
					mk->oy = strtof(c2 + 1, NULL);
					if (mk->set >= 0)
						animatorInit(&mk->anim, &M.sets[mk->set].data);
				}
			}
			if (strcmp(f[14], "-")) {
				char* ns = NULL;
				for (char* c = strtok_r(f[14], ",", &ns); c && w->npcCount < 4; c = strtok_r(NULL, ",", &ns))
					snprintf(w->npcs[w->npcCount++], sizeof(w->npcs[0]), "%s", c);
			}
			snprintf(w->collectible, sizeof(w->collectible), "%s", strcmp(f[15], "-") ? f[15] : "");
			w->iconSet = -1;
			if (n >= 20) {
				w->reward = atoi(f[16]);
				snprintf(w->revealSet, sizeof(w->revealSet), "%s", strcmp(f[17], "-") ? f[17] : "");
				w->iconX = strtof(f[18], NULL);
				w->iconY = strtof(f[19], NULL);
			}
			if (w->kind == WP_SIDE) { // (Init: the NPCs set for its icon)
				w->iconSet = loadSet("anim/Menu/WorldMap/NPCs/NPCs.anm");
				if (w->iconSet >= 0)
					animatorInit(&w->icon, &M.sets[w->iconSet].data);
			}
		} else if (f[0][0] == 'P' && n >= 10 && M.pieceCount < MAX_PIECES) {
			Piece* p = &M.pieces[M.pieceCount++];
			memset(p, 0, sizeof(*p));
			snprintf(p->name, sizeof(p->name), "%s", f[1]);
			p->x = strtof(f[2], NULL);
			p->y = strtof(f[3], NULL);
			p->type = atoi(f[4]);
			p->size = atoi(f[5]);
			p->ffx = strtof(f[6], NULL);
			p->ffy = strtof(f[7], NULL);
			snprintf(p->reveal, sizeof(p->reveal), "%s", strcmp(f[8], "-") ? f[8] : "");
		} else if (f[0][0] == 'R' && n >= 7 && M.revealCount < MAX_REVEALS) {
			Reveal* r = &M.reveals[M.revealCount++];
			memset(r, 0, sizeof(*r));
			snprintf(r->name, sizeof(r->name), "%s", f[1]);
			r->set = loadSet(f[2]);
			r->x = strtof(f[4], NULL);
			r->y = strtof(f[5], NULL);
			snprintf(r->layer, sizeof(r->layer), "%s", f[6]);
			if (r->set >= 0) {
				animatorInit(&r->anim, &M.sets[r->set].data);
				int a = animFind(&M.sets[r->set].data, f[3]);
				if (a >= 0)
					animatorSetAnim(&r->anim, a);
			}
		} else if (f[0][0] == 'Z' && n >= 6) {
			float* z = !strcmp(f[1], "CityMapZone") ? M.cityZone : !strcmp(f[1], "DimensionXMapZone") ? M.dimXZone : NULL;
			for (int k = 0; z && k < 4; k++)
				z[k] = strtof(f[2 + k], NULL);
		} else if (f[0][0] == 'V' && n >= 5) {
			M.vehicleSpeed = strtof(f[1], NULL);
			snprintf(M.vehicleLayer, sizeof(M.vehicleLayer), "%s", f[4]);
		} else if (f[0][0] == 'T' && n >= 5) {
			StageInfo* s = stageInfo(f[1]);
			stage = s ? (int)(s - M.stages) : -1;
			if (s) {
				s->items = atoi(f[2]);
				s->index = atoi(f[3]);
				s->episode = atoi(f[4]);
			}
		} else if (f[0][0] == 'X' && n >= 5) {
			StageInfo* s = stageInfo(f[1]);
			int d = atoi(f[2]);
			if (s && d >= 0 && d < 3 && s->challengeCount[d] < 4) {
				parseGuid(f[3], s->challenges[d][s->challengeCount[d]]);
				snprintf(s->titles[d][s->challengeCount[d]++], sizeof(s->titles[0][0]), "%s", f[4]);
			}
		} else if (f[0][0] == 'C' && n >= 3 && M.cameoCount < MAX_CAMEOS) {
			parseGuid(f[1], M.cameos[M.cameoCount].id);
			M.cameos[M.cameoCount].stage = stage;
			snprintf(M.cameos[M.cameoCount++].type, sizeof(M.cameos[0].type), "%s", f[2]);
		} else if (f[0][0] == 'K' && n >= 3 && M.collectibleCount < MAX_COLLECTIBLES) {
			parseGuid(f[1], M.collectibles[M.collectibleCount].id);
			M.collectibles[M.collectibleCount].stage = stage;
			snprintf(M.collectibles[M.collectibleCount++].type, sizeof(M.collectibles[0].type), "%s", f[2]);
		} else if (f[0][0] == 'U' && n >= 4 && M.powerLevelCount < LAIR_MAX_POWER_LEVELS) {
			M.powerLevels[M.powerLevelCount].scoreCost = atoi(f[2]);
			snprintf(M.powerLevels[M.powerLevelCount++].unlocks, sizeof(M.powerLevels[0].unlocks), "%s", f[3]);
		}
	}
	free(t);
	// (the sector transitions' destinations, by their ids; the pieces' reveals, by name)
	for (int i = 0; i < M.wpCount; i++)
		for (int k = 0; k < M.wpCount; k++)
			if (M.wp[i].kind == WP_SECTOR && !memcmp(M.wp[i].destId, M.wp[k].id, 16))
				M.wp[i].dest = k;
	for (int i = 0; i < M.pieceCount; i++) {
		M.pieces[i].revealIndex = -1;
		for (int k = 0; k < M.revealCount && M.pieces[i].reveal[0]; k++)
			if (!strcmp(M.pieces[i].reveal, M.reveals[k].name))
				M.pieces[i].revealIndex = k;
	}
	return M.wpCount > 0;
}

// ---- The save ----

// The save the map shows and changes (worldMapUseSave): this 3DS's own, or in a story co-op game the host's (the map
// follows the host's progress, as the game's WorldMap reads the networked host player's save); only the own is written
static SaveGame* gMapSave;
static SaveGame* mapSave(void) { return gMapSave ? gMapSave : saveGet(); }
static void mapSaveWrite(void)
{
	if (mapSave() == saveGet())
		saveWrite();
}

void worldMapUseSave(SaveGame* s) { gMapSave = s == saveGet() ? NULL : s; }

// Story mode's co-op: the map in step on every 3DS, on the host's buttons (WorldMap's IsHost: only the host drives)
static struct GameCoop* gMapCoop;
static uint32_t  gMapCoopSession;
static int       gMapLocal;    // (this 3DS's player)
static bool      gGuestPopup;  // (the other player's own leave popup: its buttons; only its 3DS shows it)
static bool      gMapAlone;    // (the host's: the other player left, the map went on alone)
// (the frame's buttons of this 3DS's own player: WorldMap's _menu.Controller, the local host's. What's this 3DS's own
// view (the camera's pan, the Turtle Lair) goes by them; the map itself by the host's. Alone: the same buttons.)
static struct { u32 down, held; float ix, iy; } gView;
// (co-op: this 3DS's own Turtle Lair, X with its own controller: StateTurtleLair on that machine alone, nothing sent.
// The map goes on in step underneath, this 3DS's buttons out of the step meanwhile (the host's vehicle still); its own
// fade to it and back)
enum { OWN_LAIR_NONE, OWN_LAIR_TO, OWN_LAIR_IN, OWN_LAIR_OPEN, OWN_LAIR_OUT, OWN_LAIR_BACK };
static struct { int state; float fade; } gOwnLair;
static void ownLairDrop(void);
static bool gMapDash; // (one player on the map: the multiplayer dash's over it, mapDashOpen's)

// (the co-op map's host's, the other player gone from it: the map alone from here, one player's, its party open to
// another, the dash over the map (WorldMap's lobby, kept as the guest's left)
static void mapGoAlone(void)
{
	gMapCoop = NULL;
	gMapAlone = true;
	bool dash = mapDashAlone(mapSave()->storyDifficulty, !gMapDash);
	gMapDash = gMapDash || dash;
}

void worldMapSetCoop(struct GameCoop* coop, uint32_t session, int local)
{
	gMapCoop = coop;
	gMapCoopSession = session;
	gMapLocal = local;
	gGuestPopup = gMapAlone = false;
}

bool worldMapCoopAlone(void) { return gMapAlone; }

// The map's own exit popup shown on this 3DS: the host's (its 3DS only, as the game's: ContextManager.Popup is each
// one's own)
static void ownPopup(bool open)
{
	if (!gMapCoop || gMapLocal == 0)
		mapHudPopup(open);
}

static SaveLevelInfo* levelInfo(const char* stage) { return saveLevelInfo(mapSave(), stage); }

// SaveGame.IsLevelCompleted
static bool levelCompleted(const char* stage)
{
	const SaveLevelInfo* l = levelInfo(stage);
	return l && l->completionCount > 0;
}

// Whether a stage's record has the cameo (SaveGame.OnSideMissionCameoFreed's) or the collectible
static bool foundInLevels(const uint8_t id[16], bool cameo)
{
	const SaveGame* s = mapSave();
	for (int l = 0; l < s->levelCount; l++)
		if (cameo ? saveHasGuid(s->levels[l].cameos, s->levels[l].cameoCount, (const SaveGuid*)id)
		          : saveHasGuid(s->levels[l].collectibles, s->levels[l].collectibleCount, (const SaveGuid*)id))
			return true;
	return false;
}

// SaveGame.GetNumberOfCameoType (revealed: UnlockedSideMissionNPCs) / GetNumberOfCameoTypeToReveal (not revealed:
// UnlockedSideMissionNPCsToReveal): the type's cameos found, shown on the map or not yet
static int cameosOfType(const char* type, bool revealed)
{
	int n = 0;
	const SaveGame* s = mapSave();
	for (int c = 0; c < M.cameoCount; c++)
		if (!strcmp(M.cameos[c].type, type) && foundInLevels(M.cameos[c].id, true) &&
		    saveHasGuid(s->revealedCameos, s->revealedCameoCount, (const SaveGuid*)M.cameos[c].id) == revealed)
			n++;
	return n;
}

// SaveGame.OnCameoTypeRevealed: the type's cameos to reveal now revealed (if it has none revealed yet), saved
static void cameoTypeRevealed(const char* type)
{
	if (cameosOfType(type, true) > 0)
		return;
	SaveGame* s = mapSave();
	for (int c = 0; c < M.cameoCount; c++)
		if (!strcmp(M.cameos[c].type, type) && foundInLevels(M.cameos[c].id, true))
			saveAddGuid(s->revealedCameos, &s->revealedCameoCount, (const SaveGuid*)M.cameos[c].id);
	worldMapUpdatePickupStat(true);
	mapSaveWrite();
}

// SaveGame.GetNumberOfPickupType: the type's collectibles found; StageList.CollectibleList[type].Count: all of them
static int collectiblesOfType(const char* type, bool found)
{
	int n = 0;
	for (int c = 0; c < M.collectibleCount; c++)
		if (!strcmp(M.collectibles[c].type, type) && (!found || foundInLevels(M.collectibles[c].id, false)))
			n++;
	return n;
}

// SaveGame.IsSideMissionCompleted / RedeemableSideMissionsToReveal.Contains
static bool sideCompleted(const Waypoint* w)
{
	const SaveGame* s = mapSave();
	return saveHasGuid(s->completedSide, s->completedSideCount, (const SaveGuid*)w->id);
}

static bool sideRedeemable(const Waypoint* w)
{
	const SaveGame* s = mapSave();
	return saveHasGuid(s->redeemable, s->redeemableCount, (const SaveGuid*)w->id);
}

// WorldMapSideMissionWaypoint.NPCName: its one cameo type, or the group's name (the Neutrino kids, the Punk Frogs)
static const char* npcName(const Waypoint* w)
{
	if (w->npcCount == 1)
		return w->npcs[0];
	if (w->npcCount > 1) {
		const char* t = w->npcs[0];
		if (!strcmp(t, "Dask") || !strcmp(t, "Kala") || !strcmp(t, "Zak"))
			return "NeutrinoKid";
		if (!strcmp(t, "Attila") || !strcmp(t, "Genghis") || !strcmp(t, "Napoleon") || !strcmp(t, "Rasputin"))
			return "PunkFrog";
	}
	return "";
}

// ---- Lists (of object references) ----

typedef struct {
	int items[MAX_LIST];
	int count;
} List;

static bool listHas(const List* l, int v)
{
	for (int i = 0; i < l->count; i++)
		if (l->items[i] == v)
			return true;
	return false;
}

static void listAdd(List* l, int v)
{
	if (l->count < MAX_LIST)
		l->items[l->count++] = v;
}

static void listAddOnce(List* l, int v)
{
	if (!listHas(l, v))
		listAdd(l, v);
}

// ---- Path pieces and links ----

static Piece* pieceOf(int ref) { return &M.pieces[ref - MAX_WP]; }

static bool linkValid(const Link* l) { return l->dest >= 0 && l->type != LT_NONE; }
static bool linkToA(const Link* l) { return l->type == LT_A_TO_A || l->type == LT_B_TO_A || l->type == LT_WP_TO_A; }
static bool linkToB(const Link* l) { return l->type == LT_A_TO_B || l->type == LT_B_TO_B || l->type == LT_WP_TO_B; }
static bool linkFromA(const Link* l) { return l->type == LT_A_TO_A || l->type == LT_A_TO_B || l->type == LT_A_TO_WP; }
static bool linkFromB(const Link* l) { return l->type == LT_B_TO_A || l->type == LT_B_TO_B || l->type == LT_B_TO_WP; }

static bool isCorner(const Piece* p) { return p->type >= PT_CORNER_DL && p->type <= PT_CORNER_UR; }

static void pieceLinkA(const Piece* p, float* x, float* y)
{
	*x = p->x;
	*y = p->y;
	if (p->type == PT_CORNER_DL || p->type == PT_CORNER_DR)
		*y += (float)p->size;
	else if (p->type == PT_CORNER_UL || p->type == PT_CORNER_UR)
		*y -= (float)p->size;
}

static void pieceLinkB(const Piece* p, float* x, float* y)
{
	*x = p->x;
	*y = p->y;
	switch (p->type) {
	case PT_CORNER_DL:
	case PT_CORNER_UL:    *x -= (float)p->size; break;
	case PT_CORNER_DR:
	case PT_CORNER_UR:
	case PT_STRAIGHT_LR:  *x += (float)p->size; break;
	case PT_STRAIGHT_UD:  *y += (float)p->size; break;
	case PT_FREE_FORM:    *x = p->ffx; *y = p->ffy; break;
	}
}

static void pieceCurve(const Piece* p, float* x, float* y)
{
	float s = (float)p->size;
	*x = p->x + (p->type == PT_CORNER_DL || p->type == PT_CORNER_UL ? -s : s);
	*y = p->y + (p->type == PT_CORNER_UL || p->type == PT_CORNER_UR ? -s : s);
}

// WorldMapWaypoint.GetLinkPos (WP_SPRITE_SIZE_HALF 8)
static void wpLinkPos(const Waypoint* w, int dir, float* x, float* y)
{
	*x = w->x + (dir == DIR_LEFT ? -8.0f : dir == DIR_RIGHT ? 8.0f : 0);
	*y = w->y + (dir == DIR_UP ? -8.0f : dir == DIR_DOWN ? 8.0f : 0);
}

static bool near(float ax, float ay, float bx, float by) { return fabsf(ax - bx) < 0.0001f && fabsf(ay - by) < 0.0001f; }

static void setLink(Link* l, int dest, int type)
{
	l->dest = dest;
	l->type = type;
}

// WorldMap.UpdateLinksEditor: each piece's ends linked to what's at them
static void updateLinks(void)
{
	for (int k = 0; k < M.wpCount; k++)
		for (int d = 0; d < DIR_COUNT; d++)
			M.wp[k].link[d] = (Link){ k, -1, LT_NONE };
	for (int i = 0; i < M.pieceCount; i++) {
		M.pieces[i].a = (Link){ PIECE_REF(i), -1, LT_NONE };
		M.pieces[i].b = (Link){ PIECE_REF(i), -1, LT_NONE };
	}
	for (int i = 0; i < M.pieceCount; i++) {
		Piece* p = &M.pieces[i];
		float ax, ay, bx, by;
		if (!linkValid(&p->a)) {
			pieceLinkA(p, &ax, &ay);
			for (int j = 0; j < M.pieceCount; j++) {
				if (i == j)
					continue;
				Piece* q = &M.pieces[j];
				float qx, qy;
				pieceLinkA(q, &qx, &qy);
				if (near(ax, ay, qx, qy) && !linkValid(&q->a)) {
					setLink(&p->a, PIECE_REF(j), LT_A_TO_A);
					setLink(&q->a, PIECE_REF(i), LT_A_TO_A);
					break;
				}
				pieceLinkB(q, &qx, &qy);
				if (near(ax, ay, qx, qy) && !linkValid(&q->b)) {
					setLink(&p->a, PIECE_REF(j), LT_A_TO_B);
					setLink(&q->b, PIECE_REF(i), LT_B_TO_A);
					break;
				}
			}
			for (int k = 0; k < M.wpCount; k++)
				for (int d = 0; d < DIR_COUNT; d++) {
					float wx, wy;
					wpLinkPos(&M.wp[k], d, &wx, &wy);
					if (near(ax, ay, wx, wy) && !linkValid(&M.wp[k].link[d])) {
						setLink(&p->a, k, LT_A_TO_WP);
						setLink(&M.wp[k].link[d], PIECE_REF(i), LT_WP_TO_A);
						break;
					}
				}
		}
		if (linkValid(&p->b))
			continue;
		pieceLinkB(p, &bx, &by);
		for (int j = 0; j < M.pieceCount; j++) {
			if (i == j)
				continue;
			Piece* q = &M.pieces[j];
			float qx, qy;
			pieceLinkA(q, &qx, &qy);
			if (near(bx, by, qx, qy) && !linkValid(&q->a)) {
				setLink(&p->b, PIECE_REF(j), LT_B_TO_A);
				setLink(&q->a, PIECE_REF(i), LT_A_TO_B);
				break;
			}
			pieceLinkB(q, &qx, &qy);
			if (near(bx, by, qx, qy) && !linkValid(&q->b)) {
				setLink(&p->b, PIECE_REF(j), LT_B_TO_B);
				setLink(&q->b, PIECE_REF(i), LT_B_TO_B);
				break;
			}
		}
		for (int k = 0; k < M.wpCount; k++)
			for (int d = 0; d < DIR_COUNT; d++) {
				float wx, wy;
				wpLinkPos(&M.wp[k], d, &wx, &wy);
				if (near(bx, by, wx, wy) && !linkValid(&M.wp[k].link[d])) {
					setLink(&p->b, k, LT_B_TO_WP);
					setLink(&M.wp[k].link[d], PIECE_REF(i), LT_WP_TO_B);
					break;
				}
			}
	}
}

// WorldMapWaypoint.FindDestinationWaypointRecursive: along the pieces from `from`'s link to the waypoint at the end
static bool findDest(int from, const Link* fromLink, int* dest, Link** destInput, List* paths, int depth)
{
	if (!linkValid(fromLink) || depth > MAX_PIECES + 2)
		return false;
	if (IS_PIECE(fromLink->dest)) {
		Piece* p = pieceOf(fromLink->dest);
		if (paths)
			listAdd(paths, fromLink->dest);
		switch (fromLink->type) {
		case LT_A_TO_A:
		case LT_B_TO_A:
		case LT_WP_TO_A:
			return findDest(fromLink->dest, &p->b, dest, destInput, paths, depth + 1);
		case LT_B_TO_B:
		case LT_A_TO_B:
		case LT_WP_TO_B:
			return findDest(fromLink->dest, &p->a, dest, destInput, paths, depth + 1);
		}
		return false;
	}
	Waypoint* w = &M.wp[fromLink->dest];
	*destInput = NULL;
	for (int i = 0; i < DIR_COUNT; i++)
		if (linkValid(&w->link[i]) && w->link[i].dest == from)
			*destInput = &w->link[i];
	*dest = fromLink->dest;
	return true;
}

static bool linkedWaypoint(int wp, int dir, int* dest, Link** destInput, List* paths)
{
	return findDest(wp, &M.wp[wp].link[dir], dest, destInput, paths, 0);
}

// ---- Waypoints ----

static int opposite(int dir) { return dir == DIR_UP ? DIR_DOWN : dir == DIR_DOWN ? DIR_UP : dir == DIR_LEFT ? DIR_RIGHT : DIR_LEFT; }

static int enterEvent(const Waypoint* w)
{
	return w->kind == WP_LEVEL ? ENTER_ALWAYS_STOP : w->kind == WP_VEHICLE ? ENTER_PASSTHROUGH : ENTER_PASSTHROUGH_IF_HIDDEN;
}

// CanInteract
static bool canInteract(const Waypoint* w) { return w->kind == WP_LEVEL || w->kind == WP_SECTOR || w->kind == WP_SIDE; }

static bool wasCompleted(const Waypoint* w)
{
	return (w->kind == WP_LEVEL && levelCompleted(w->stage)) || (w->kind == WP_SIDE && sideCompleted(w));
}

// CanBeUnlocked: a side mission once its cameos are all found (revealed on the map or not yet)
static bool canBeUnlocked(const Waypoint* w)
{
	if (w->kind != WP_SIDE)
		return true;
	for (int i = 0; i < w->npcCount; i++)
		if (cameosOfType(w->npcs[i], true) == 0 && cameosOfType(w->npcs[i], false) == 0)
			return false;
	return true;
}

// WorldMapSideMissionWaypoint.RefreshIcon: completed, its completed look; else its icon shown once its collectibles
// are all found
static void wpPlay(Waypoint* w, const char* name);

static void refreshIcon(Waypoint* w)
{
	w->iconVisible = false;
	if (sideCompleted(w)) {
		wpPlay(w, "Completedsidemission");
		return;
	}
	int total = collectiblesOfType(w->collectible, false);
	w->iconVisible = w->iconSet >= 0 && total > 0 && collectiblesOfType(w->collectible, true) >= total;
	if (w->iconVisible)
		animLoadAnimSheets(&M.sets[w->iconSet].view, w->icon.anim);
}

static void wpPlay(Waypoint* w, const char* name)
{
	int s = loadSet("anim/Menu/WorldMap/Dots/Dots.anm");
	if (s < 0)
		return;
	if (w->anim.set != &M.sets[s].data)
		animatorInit(&w->anim, &M.sets[s].data);
	animatorPlay(&w->anim, name, false, 1);
	animLoadAnimSheets(&M.sets[s].view, w->anim.anim);
}

// PlayMarkerAnimation: played if the marker has it, else stopped (hidden)
static void playMarker(Waypoint* w, const char* name, int index)
{
	if (index < 0 || index >= w->markerCount || w->markers[index].set < 0)
		return;
	Marker* m = &w->markers[index];
	int a = animFind(&M.sets[m->set].data, name);
	if (a >= 0) {
		animatorSetAnim(&m->anim, a);
		m->anim.visible = true;
		m->anim.paused = false;
		animLoadAnimSheets(&M.sets[m->set].view, a);
	} else {
		animatorStop(&m->anim);
	}
}

static void playMarkers(Waypoint* w, const char* name)
{
	for (int i = 0; i < 4; i++)
		playMarker(w, name, i);
}

static void markersVisible(Waypoint* w, bool visible)
{
	for (int i = 0; i < w->markerCount; i++)
		w->markers[i].anim.visible = visible;
}

static const char* stageNumber(const Waypoint* w) { return strlen(w->stage) > 5 ? w->stage + 5 : ""; }

static void setupLocked(Waypoint* w)
{
	w->active = false;
	w->state = LOCKED;
	for (int i = 0; i < DIR_COUNT; i++)
		w->linkLocked[i] = true;
	markersVisible(w, false);
	if (w->kind == WP_SECTOR)
		w->animVisible = false;
}

static void setupCompleted(Waypoint* w)
{
	w->active = true;
	w->state = COMPLETED;
	if (w->kind == WP_LEVEL) {
		wpPlay(w, "Completed");
		playMarker(w, stageNumber(w), 0);
	} else if (w->kind == WP_SECTOR) {
		w->animVisible = true;
	} else if (w->kind == WP_SIDE) {
		wpPlay(w, "Completedsidemission");
		playMarkers(w, "Idle");
	}
}

static void setupUnlocked(Waypoint* w)
{
	w->active = true;
	w->state = UNLOCKED;
	markersVisible(w, false);
	if (w->kind == WP_LEVEL) {
		wpPlay(w, "Unlocked");
		playMarker(w, stageNumber(w), 0);
	} else if (w->kind == WP_SECTOR) {
		w->animVisible = true;
	} else if (w->kind == WP_SIDE) {
		wpPlay(w, "Sidemission");
		playMarkers(w, "Idle");
		refreshIcon(w);
	}
}

static void setupUnlockedButHidden(Waypoint* w)
{
	w->active = false;
	w->state = UNLOCKED_BUT_HIDDEN;
}

static int unlockType(const Waypoint* w, int dir) { return w->unlock[dir]; }

// WorldMapWaypoint.CanUnlock(dir, target)
static bool canUnlock(const Waypoint* w, int dir, const Waypoint* target)
{
	int t = unlockType(w, dir);
	bool viaLink = (t == UT_ON_UNLOCK_U && !w->linkLocked[DIR_UP]) || (t == UT_ON_UNLOCK_D && !w->linkLocked[DIR_DOWN]) ||
	               (t == UT_ON_UNLOCK_L && !w->linkLocked[DIR_LEFT]) || (t == UT_ON_UNLOCK_R && !w->linkLocked[DIR_RIGHT]);
	if (canBeUnlocked(target)) {
		bool unlocked = w->state == UNLOCKED || w->state == JUST_UNLOCKED || w->state == UNLOCKED_BUT_HIDDEN || w->state == COMPLETED;
		bool shown = w->state == UNLOCKED || w->state == JUST_UNLOCKED || w->state == COMPLETED;
		return (t == UT_ON_UNLOCKED && unlocked) || (t == UT_ON_UNLOCKED_NOT_HIDDEN && shown) ||
		       ((t == UT_ON_COMPLETE || t == UT_ON_COMPLETE_AND_FORCE_UNLOCK) && w->state == COMPLETED) || viaLink;
	}
	return (t == UT_ON_COMPLETE_AND_FORCE_UNLOCK && w->state == COMPLETED && enterEvent(target) == ENTER_PASSTHROUGH_IF_HIDDEN) ||
	       viaLink;
}

static void processCompleted(int wi);

// UnlockLink: the link (one of its own) unlocked; a completed one goes through its completion again
static void unlockLink(int wi, const Link* link)
{
	Waypoint* w = &M.wp[wi];
	bool changed = false;
	for (int j = 0; j < DIR_COUNT; j++)
		if (link == &w->link[j] && w->linkLocked[j]) {
			w->linkLocked[j] = false;
			changed = true;
		}
	if (changed && wasCompleted(w))
		processCompleted(wi);
}

// ProcessCompleted / ProcessUnlocked: the links it can unlock to waypoints not locked, unlocked both ways
static void processLinks(int wi)
{
	for (int i = 0; i < DIR_COUNT; i++) {
		int dest;
		Link* in = NULL;
		if (linkedWaypoint(wi, i, &dest, &in, NULL) && canUnlock(&M.wp[wi], i, &M.wp[dest]) && M.wp[dest].state != LOCKED) {
			M.wp[wi].linkLocked[i] = false;
			unlockLink(dest, in);
		}
	}
}

static void processCompleted(int wi)
{
	processLinks(wi);
	markersVisible(&M.wp[wi], true);
}

static void processUnlocked(int wi) { processLinks(wi); }

// IsExclusivelyUnlockedBy
static bool exclusivelyUnlockedBy(int wi, int by)
{
	for (int i = 0; i < DIR_COUNT; i++) {
		int dest;
		Link* in = NULL;
		if (M.wp[wi].linkLocked[i] || !linkedWaypoint(wi, i, &dest, &in, NULL) || dest == by)
			continue;
		// (dest.CanUnlock(this): one of its links reaches this and it can unlock it)
		for (int k = 0; k < DIR_COUNT; k++) {
			int d2;
			Link* in2 = NULL;
			if (linkedWaypoint(dest, k, &d2, &in2, NULL) && canUnlock(&M.wp[dest], k, &M.wp[d2]) && d2 == wi)
				return false;
		}
	}
	return true;
}

// CanCrossFrom
static bool canCrossFrom(const Waypoint* w, int dir)
{
	int t = unlockType(w, dir);
	return (t == UT_ON_UNLOCK_U && !w->linkLocked[DIR_UP]) || (t == UT_ON_UNLOCK_D && !w->linkLocked[DIR_DOWN]) ||
	       (t == UT_ON_UNLOCK_L && !w->linkLocked[DIR_LEFT]) || (t == UT_ON_UNLOCK_R && !w->linkLocked[DIR_RIGHT]);
}

static void startReveal(Waypoint* w)
{
	w->active = true;
	w->revealing = true;
	if (w->kind == WP_LEVEL) {
		wpPlay(w, "Spawn");
		playMarker(w, "Spawn", 0);
	} else if (w->kind == WP_SECTOR) {
		wpPlay(w, "Transitionspawn");
	} else if (w->kind == WP_SIDE) {
		wpPlay(w, "Sidemissionspawn");
		playMarkers(w, "Spawn");
	}
}

static void endReveal(Waypoint* w)
{
	w->revealing = false;
	if (w->kind == WP_LEVEL) {
		wpPlay(w, "Unlocked");
		playMarker(w, stageNumber(w), 0);
	} else if (w->kind == WP_SECTOR) {
		wpPlay(w, "Transition");
	} else if (w->kind == WP_SIDE) {
		wpPlay(w, "Sidemission");
		playMarkers(w, "Idle");
	}
}

// Init and Reset: locked, its animation as its kind starts it
static void resetWaypoint(Waypoint* w)
{
	for (int i = 0; i < w->markerCount; i++)
		if (w->markers[i].set >= 0) {
			animatorReset(&w->markers[i].anim);
			w->markers[i].anim.visible = false;
		}
	w->animVisible = true;
	if (w->iconSet >= 0) { // (its icon hidden)
		animatorReset(&w->icon);
		w->iconVisible = false;
	}
	setupLocked(w);
	w->revealing = false;
	wpPlay(w, w->kind == WP_LEVEL ? "Unlocked" : w->kind == WP_SECTOR ? "Transition" : w->kind == WP_VEHICLE ? "Blimp" : "Sidemission");
}

static void tickWaypoint(Waypoint* w, float dt)
{
	if (!w->active)
		return;
	animatorTick(&w->anim, dt);
	for (int i = 0; i < w->markerCount; i++)
		if (w->markers[i].set >= 0)
			animatorTick(&w->markers[i].anim, dt);
	if (w->iconSet >= 0)
		animatorTick(&w->icon, dt);
	bool markerFirst = w->markerCount > 0 && w->markers[0].set >= 0;
	if (w->revealing && ((markerFirst && w->markers[0].anim.finished) || (!markerFirst && w->anim.finished)))
		endReveal(w);
}

// ---- The world map's setup (WorldMap.SetupWorldMap, GetUnlockedWaypointsFrom, GetNewlyUnlockedWaypointsFrom,
// SetupReveals) ----

static struct {
	List completed;     // _waypointsCompleted
	List toReveal;      // _waypointsToReveal
	int  paths[MAX_REVEALS]; // _pathsToReveal (a queue of reveal indices)
	int  pathHead, pathTail, totalPaths;
	int  justCompletedWp; // _waypointJustCompleted (-1: none)
	int  stack[4];      // _statesStack
	int  stackCount;
	List available, redeemable; // _availableSideMissionsToReveal, _redeemableSideMissionsToReveal
} S;

static void stackState(int state)
{
	for (int i = 0; i < S.stackCount; i++)
		if (S.stack[i] == state)
			return;
	if (S.stackCount < 4)
		S.stack[S.stackCount++] = state;
}

// Setup's side missions (before SetupWorldMap): the ones whose collectibles are all found, to show on the map, then
// the ones whose cameos are all found and none shown yet (each queuing its reveal state once)
static void setupSideMissionReveals(void)
{
	for (int k = 0; k < M.wpCount; k++)
		if (M.wp[k].kind == WP_SIDE && !listHas(&S.redeemable, k) && sideRedeemable(&M.wp[k])) {
			listAdd(&S.redeemable, k);
			stackState(ST_REVEAL_REDEEMABLE_SIDE_MISSION);
		}
	for (int k = 0; k < M.wpCount; k++) {
		const Waypoint* w = &M.wp[k];
		if (w->kind != WP_SIDE)
			continue;
		bool flag = w->npcCount > 0;
		if (listHas(&S.available, k))
			flag = false;
		else
			for (int i = 0; i < w->npcCount; i++)
				if (cameosOfType(w->npcs[i], false) == 0)
					flag = false;
		if (flag) {
			listAdd(&S.available, k);
			stackState(ST_REVEAL_AVAILABLE_SIDE_MISSION);
		}
	}
}

static void getUnlockedFrom(int wi, List* toUnlock, List* paths, bool exclusively)
{
	for (int i = 0; i < DIR_COUNT; i++) {
		List pathsToDest = { .count = 0 };
		int dest;
		Link* in = NULL;
		if (!linkedWaypoint(wi, i, &dest, &in, &pathsToDest) || !canUnlock(&M.wp[wi], i, &M.wp[dest]))
			continue;
		Waypoint* d = &M.wp[dest];
		unlockLink(dest, in);
		bool cross = canCrossFrom(d, i);
		if (listHas(toUnlock, dest) || !((!exclusively || exclusivelyUnlockedBy(dest, wi)) || cross))
			continue;
		listAdd(toUnlock, dest);
		for (int k = 0; k < pathsToDest.count; k++)
			listAddOnce(paths, pathsToDest.items[k]);
		if (d->state != COMPLETED || cross || d->kind != WP_LEVEL)
			getUnlockedFrom(dest, toUnlock, paths, exclusively);
		if (d->kind == WP_VEHICLE) {
			setupCompleted(d);
			processCompleted(dest);
		}
		int t = unlockType(&M.wp[wi], i);
		bool force = d->state == LOCKED && canBeUnlocked(d) && t == UT_ON_COMPLETE_AND_FORCE_UNLOCK && M.wp[wi].state == COMPLETED;
		if (d->kind == WP_SECTOR && force) {
			setupCompleted(d);
			processCompleted(dest);
			int other = d->dest;
			if (other >= 0 && M.wp[other].dimX != d->dimX) {
				if (M.wp[other].state != COMPLETED) {
					setupCompleted(&M.wp[other]);
					processCompleted(other);
				}
				if (!listHas(toUnlock, other)) {
					listAdd(toUnlock, other);
					getUnlockedFrom(other, toUnlock, paths, exclusively);
				}
			}
		}
		int ev = enterEvent(d);
		if (force || d->state == COMPLETED || (canBeUnlocked(d) && d->kind != WP_SECTOR) ||
		    (ev != ENTER_PASSTHROUGH && (ev != ENTER_PASSTHROUGH_IF_HIDDEN || d->state == UNLOCKED_BUT_HIDDEN)))
			continue;
		for (int j = 0; j < DIR_COUNT; j++) {
			if (in != &d->link[j])
				continue;
			int d2;
			Link* in2 = NULL;
			if (linkedWaypoint(dest, opposite(j), &d2, &in2, NULL)) {
				listAddOnce(toUnlock, d2);
				break;
			}
			for (int k = 0; k < DIR_COUNT; k++)
				if (j != k && j != opposite(k) && linkedWaypoint(dest, k, &d2, &in2, NULL) && canUnlock(d, k, &M.wp[d2]))
					listAddOnce(toUnlock, d2);
			break;
		}
		setupUnlockedButHidden(d);
	}
}

static bool getNewlyUnlockedFrom(int wi, List* newly, List* used, List* paths)
{
	bool result = false;
	for (int i = 0; i < DIR_COUNT; i++) {
		List pathsToDest = { .count = 0 };
		int dest = -1;
		Link* in = NULL;
		if (!linkedWaypoint(wi, i, &dest, &in, &pathsToDest) || !canUnlock(&M.wp[wi], i, &M.wp[dest]) ||
		    listHas(newly, dest) || listHas(used, dest))
			continue;
		Waypoint* d = &M.wp[dest];
		bool flag = false;
		if (d->state == COMPLETED) {
			if (canCrossFrom(d, i))
				flag = getNewlyUnlockedFrom(dest, newly, used, paths);
			if (S.justCompletedWp == wi)
				for (int k = 0; k < pathsToDest.count; k++)
					listAddOnce(paths, pathsToDest.items[k]);
		} else if (d->state == UNLOCKED_BUT_HIDDEN || d->kind == WP_VEHICLE) {
			flag = getNewlyUnlockedFrom(dest, newly, used, paths);
		} else if (d->kind == WP_SECTOR) {
			if (S.justCompletedWp == wi) {
				flag = true;
				listAdd(newly, dest);
			}
		} else if (d->state == JUST_UNLOCKED) {
			flag = true;
			listAdd(newly, dest);
		}
		if (!flag)
			continue;
		listAdd(used, dest);
		for (int k = 0; k < pathsToDest.count; k++)
			listAddOnce(paths, pathsToDest.items[k]);
		result = true;
	}
	return result;
}

static void revealShowFinal(int ri)
{
	Reveal* r = &M.reveals[ri];
	r->active = true;
	r->anim.visible = true;
	if (r->anim.cycleOnLastFrame && r->set >= 0) {
		int count = (int)M.sets[r->set].data.anims[r->anim.anim].frameCount;
		animatorSetFrame(&r->anim, count - 1);
		r->anim.paused = true;
	}
}

static void setupWorldMap(void)
{
	for (int k = 0; k < M.wpCount; k++)
		setupLocked(&M.wp[k]);
	S.completed.count = 0;
	for (int k = 0; k < M.wpCount; k++) {
		Waypoint* w = &M.wp[k];
		if (wasCompleted(w)) {
			setupCompleted(w);
			listAdd(&S.completed, k);
		} else if (w->kind == WP_LEVEL && !strcmp(w->stage, kFirstStage)) {
			setupUnlocked(w);
			listAdd(&S.completed, k);
		}
	}
	for (int i = 0; i < S.completed.count; i++)
		processCompleted(S.completed.items[i]);
	S.justCompletedWp = -1;
	List unlock = { .count = 0 }, paths = { .count = 0 }, firstTime = { .count = 0 };
	for (int k = 0; k < M.wpCount; k++)
		if (M.wp[k].kind == WP_LEVEL && !strcmp(M.wp[k].stage, kFirstStage) && !listHas(&S.completed, k))
			listAdd(&unlock, k);
	for (int i = 0; i < S.completed.count; i++) {
		int wi = S.completed.items[i];
		List toUnlock = { .count = 0 }, pathsTo = { .count = 0 };
		getUnlockedFrom(wi, &toUnlock, &pathsTo, false);
		for (int k = 0; k < toUnlock.count; k++)
			if (!listHas(&unlock, toUnlock.items[k]) && !listHas(&S.completed, toUnlock.items[k]))
				listAdd(&unlock, toUnlock.items[k]);
		for (int k = 0; k < pathsTo.count; k++)
			listAddOnce(&paths, pathsTo.items[k]);
		Waypoint* w = &M.wp[wi];
		char just[16];
		snprintf(just, sizeof(just), "Stage%02d", M.justCompleted);
		if (w->kind != WP_LEVEL || !M.justCompleted || strcmp(w->stage, just))
			continue;
		const SaveLevelInfo* info = levelInfo(just);
		if (!info || info->completionCount > 1)
			continue;
		S.justCompletedWp = wi;
		List first = { .count = 0 }, firstPaths = { .count = 0 };
		getUnlockedFrom(wi, &first, &firstPaths, true);
		for (int k = 0; k < first.count; k++)
			listAdd(&firstTime, first.items[k]);
	}
	for (int i = 0; i < unlock.count; i++) {
		int wi = unlock.items[i];
		Waypoint* w = &M.wp[wi];
		if (w->state != UNLOCKED_BUT_HIDDEN)
			setupUnlocked(w);
		if (listHas(&firstTime, wi))
			w->state = JUST_UNLOCKED;
		processUnlocked(wi);
		if (w->state != UNLOCKED && w->state != JUST_UNLOCKED)
			continue;
		for (int d = 0; d < DIR_COUNT; d++) {
			List pathsTo = { .count = 0 };
			int dest;
			Link* in = NULL;
			if (!linkedWaypoint(wi, d, &dest, &in, &pathsTo) || M.wp[dest].state == LOCKED || !canUnlock(w, d, &M.wp[dest]))
				continue;
			for (int k = 0; k < pathsTo.count; k++)
				listAddOnce(&paths, pathsTo.items[k]);
		}
	}
	for (int i = 0; i < paths.count; i++) {
		int ri = pieceOf(paths.items[i])->revealIndex;
		if (ri >= 0)
			revealShowFinal(ri);
	}
	for (int i = 0; i < S.completed.count; i++)
		processCompleted(S.completed.items[i]);
	for (int i = 0; i < unlock.count; i++) {
		int wi = unlock.items[i];
		Waypoint* w = &M.wp[wi];
		if (w->state != UNLOCKED_BUT_HIDDEN)
			setupUnlocked(w);
		if (listHas(&firstTime, wi))
			w->state = JUST_UNLOCKED;
		processUnlocked(wi);
	}
}

static bool pathQueued(int ri)
{
	for (int i = S.pathHead; i < S.pathTail; i++)
		if (S.paths[i] == ri)
			return true;
	return false;
}

static void setupReveals(void)
{
	for (int k = 0; k < M.wpCount; k++) {
		if (M.wp[k].kind != WP_LEVEL)
			continue;
		List newly = { .count = 0 }, used = { .count = 0 }, paths = { .count = 0 };
		getNewlyUnlockedFrom(k, &newly, &used, &paths);
		for (int i = 0; i < newly.count; i++)
			listAdd(&S.toReveal, newly.items[i]);
		for (int i = 0; i < paths.count; i++) {
			int ri = pieceOf(paths.items[i])->revealIndex;
			if (ri >= 0 && !pathQueued(ri) && S.pathTail < MAX_REVEALS) {
				S.paths[S.pathTail++] = ri;
				S.totalPaths++;
			}
		}
	}
}

// ---- The vehicle (WorldMapVehicle, AutoDrive; no blimp zones on the map) ----

static struct {
	float    x, y;
	int      current;          // CurrentWaypoint (-1: moving)
	Link*    path[MAX_PIECES + 2];
	int      pathCount;        // (0: no path)
	int      index;            // _currentPathPieceIndex
	float    accumulated;
	int      lastPiece;        // _lastReachedPathPiece (a piece's reference, -1: none)
	Link*    lastLink;         // _lastReachedLink
	float    startX, startY, destX, destY, destDistance;
	float    curveLength, curveDir, curveCX, curveCY, curveSX, curveSY;
	bool     reaching, onCurve, forward, blimp;
	int      prev, next;
	Animator anim;
	int      set;
	bool     visible, flipped;
} V;

static void vehiclePlay(const char* name, bool keepFrame)
{
	if (V.set < 0)
		return;
	animatorPlay(&V.anim, name, keepFrame, 1);
	animLoadAnimSheets(&M.sets[V.set].view, V.anim.anim);
}

// CheckChangeVehicle: the van or the blimp (a vehicle transition switches; Dimension X is the blimp's, the city's
// sector transition the van's), each in the direction the other was
static void checkChangeVehicle(int wi)
{
	const Waypoint* w = wi >= 0 ? &M.wp[wi] : NULL;
	bool changed = false;
	if (w && w->kind == WP_VEHICLE) {
		V.blimp = !V.blimp;
		changed = true;
	} else if (!V.blimp && w && w->dimX) {
		V.blimp = true;
		changed = true;
	} else if (V.blimp && w && w->kind == WP_SECTOR && !w->dimX) {
		V.blimp = false;
		changed = true;
	}
	const char* cur = animatorName(&V.anim);
	if (changed) {
		if (V.blimp)
			vehiclePlay(!strcmp(cur, "Vanupmove") || !strcmp(cur, "Vanupidle") ? "Blimpup"
			            : !strcmp(cur, "Vandownmove") || !strcmp(cur, "Vandownidle") ? "Blimpdown" : "Blimp", false);
		else
			vehiclePlay(!strcmp(cur, "Blimpup") ? "Vanupidle" : !strcmp(cur, "Blimpdown") ? "Vandownidle" : "Vansideidle", false);
	} else if (w && !V.blimp) {
		if (!strcmp(cur, "Vanupmove"))
			vehiclePlay("Vanupidle", false);
		else if (!strcmp(cur, "Vandownmove"))
			vehiclePlay("Vandownidle", false);
		else if (!strcmp(cur, "Vansidemove"))
			vehiclePlay("Vansideidle", false);
	}
}

static void setCurrentWaypoint(int wi)
{
	V.current = wi;
	if (wi >= 0) {
		V.x = M.wp[wi].x;
		V.y = M.wp[wi].y;
	}
	checkChangeVehicle(wi);
}

static void vehicleSetup(int wi)
{
	setCurrentWaypoint(wi);
	V.index = -1;
}

static bool vehicleMoving(void) { return V.current < 0; }

// ParisMath.AngleBetween(-UnitY, b): b's angle from up, clockwise on screen
static float angleFromUp(float bx, float by)
{
	if (bx == 0 && by == 0)
		return 0;
	float len = sqrtf(bx * bx + by * by);
	float n = atan2f(by / len, bx / len) - atan2f(-1, 0);
	if (n > PI_F)
		n -= 2 * PI_F;
	else if (n < -PI_F)
		n += 2 * PI_F;
	return n;
}

static bool within(float a, float b, float eps) { return fabsf(a - b) < eps; }

// SetVehiclePositionOnPath: the progress (0 to 1, past it to go on) along the curve or the line at that time, and
// the animation for the way it moved
static float setPositionOnPath(float t)
{
	float progress, px = V.x, py = V.y;
	if (V.onCurve) {
		progress = V.curveLength != 0 ? M.vehicleSpeed * t / V.curveLength : 1;
		float p = progress < 0 ? 0 : progress > 1 ? 1 : progress;
		float a = PI_F / 2 * p * V.curveDir, c = cosf(a), s = sinf(a);
		V.x = V.curveCX + (c * V.curveSX - s * V.curveSY);
		V.y = V.curveCY + (s * V.curveSX + c * V.curveSY);
	} else {
		progress = V.destDistance != 0 ? M.vehicleSpeed * t / V.destDistance : 1;
		float p = progress < 0 ? 0 : progress > 1 ? 1 : progress;
		V.x = V.startX + (V.destX - V.startX) * p;
		V.y = V.startY + (V.destY - V.startY) * p;
	}
	float a = angleFromUp(V.x - px, V.y - py), e = PI_F / 8;
	const char* up = V.blimp ? "Blimpup" : "Vanupmove";
	const char* diagUp = V.blimp ? "Blimpdiagup" : "Vandiagonalupmove";
	const char* side = V.blimp ? "Blimp" : "Vansidemove";
	const char* diagDown = V.blimp ? "Blimpdiagdown" : "Vandiagonaldownmove";
	const char* down = V.blimp ? "Blimpdown" : "Vandownmove";
	V.flipped = false;
	if (within(a, 0, e))
		vehiclePlay(up, true);
	else if (within(a, PI_F / 4, e))
		vehiclePlay(diagUp, true);
	else if (within(a, PI_F / 2, e))
		vehiclePlay(side, true);
	else if (within(a, PI_F * 3 / 4, e))
		vehiclePlay(diagDown, true);
	else if (within(a, PI_F, e) || within(a, -PI_F, e))
		vehiclePlay(down, true);
	else if (within(a, -PI_F * 3 / 4, e)) {
		vehiclePlay(diagDown, true);
		V.flipped = true;
	} else if (within(a, -PI_F / 2, e)) {
		vehiclePlay(side, true);
		V.flipped = true;
	} else {
		vehiclePlay(diagUp, true);
		V.flipped = true;
	}
	return progress;
}

static void objPos(int ref, float* x, float* y)
{
	if (IS_PIECE(ref)) {
		*x = pieceOf(ref)->x;
		*y = pieceOf(ref)->y;
	} else {
		*x = M.wp[ref].x;
		*y = M.wp[ref].y;
	}
}

// GetNewDestination
static void getNewDestination(void)
{
	if (V.lastPiece >= 0 && isCorner(pieceOf(V.lastPiece))) {
		const Piece* p = pieceOf(V.lastPiece);
		V.onCurve = true;
		pieceCurve(p, &V.curveCX, &V.curveCY);
		float lx, ly;
		if (linkToA(V.lastLink))
			pieceLinkA(p, &lx, &ly);
		else
			pieceLinkB(p, &lx, &ly);
		V.curveSX = lx - V.curveCX;
		V.curveSY = ly - V.curveCY;
		V.curveDir = 1;
		if ((p->type == PT_CORNER_DR || p->type == PT_CORNER_UL) && linkToB(V.lastLink))
			V.curveDir = -1;
		if ((p->type == PT_CORNER_DL || p->type == PT_CORNER_UR) && linkToA(V.lastLink))
			V.curveDir = -1;
		V.curveLength = PI_F * (float)p->size * 0.5f;
		if (V.forward) {
			if (!V.lastLink) {
				V.startX = V.x;
				V.startY = V.y;
			} else {
				V.startX = V.destX;
				V.startY = V.destY;
			}
			if (linkToA(V.lastLink))
				pieceLinkB(p, &V.destX, &V.destY);
			else if (linkToB(V.lastLink))
				pieceLinkA(p, &V.destX, &V.destY);
		} else if (linkFromA(V.lastLink)) {
			pieceLinkB(p, &V.startX, &V.startY);
			pieceLinkA(p, &V.destX, &V.destY);
		} else if (linkFromB(V.lastLink)) {
			pieceLinkA(p, &V.startX, &V.startY);
			pieceLinkB(p, &V.destX, &V.destY);
		}
		return;
	}
	V.onCurve = false;
	Link* l = V.path[V.index];
	int obj = V.forward ? l->dest : l->origin;
	if (IS_PIECE(obj)) {
		const Piece* p = pieceOf(obj);
		if (V.forward) {
			if (!V.lastLink) {
				V.startX = V.x;
				V.startY = V.y;
			} else {
				V.startX = V.destX;
				V.startY = V.destY;
			}
			if (linkToA(l))
				pieceLinkA(p, &V.destX, &V.destY);
			else if (linkToB(l))
				pieceLinkB(p, &V.destX, &V.destY);
		} else if (linkFromA(l)) {
			pieceLinkB(p, &V.startX, &V.startY);
			pieceLinkA(p, &V.destX, &V.destY);
		} else if (linkFromB(l)) {
			pieceLinkA(p, &V.startX, &V.startY);
			pieceLinkB(p, &V.destX, &V.destY);
		}
	} else if (V.forward) {
		if (!V.lastLink) {
			V.startX = V.x;
			V.startY = V.y;
		} else {
			V.startX = V.destX;
			V.startY = V.destY;
		}
		if (V.lastPiece >= 0) {
			if (l->type == LT_A_TO_WP)
				pieceLinkA(pieceOf(V.lastPiece), &V.destX, &V.destY);
			else if (l->type == LT_B_TO_WP)
				pieceLinkB(pieceOf(V.lastPiece), &V.destX, &V.destY);
		}
	} else if (l->type == LT_WP_TO_A || l->type == LT_WP_TO_B) {
		objPos(l->origin, &V.destX, &V.destY);
	}
	V.destDistance = hypotf(V.destX - V.startX, V.destY - V.startY);
}

// GetPath: the links from the start along the pieces to the waypoint at the end
static void getPath(Link* start)
{
	V.pathCount = 0;
	for (Link* l = start; l && V.pathCount < MAX_PIECES + 2;) {
		V.path[V.pathCount++] = l;
		if (!IS_PIECE(l->dest) || l->dest < 0)
			break;
		Piece* p = pieceOf(l->dest);
		switch (l->type) {
		case LT_A_TO_A:
		case LT_B_TO_A:
		case LT_WP_TO_A: l = &p->b; break;
		case LT_B_TO_B:
		case LT_A_TO_B:
		case LT_WP_TO_B: l = &p->a; break;
		default:         l = NULL; break;
		}
	}
}

static int directionFromInput(float x, float y)
{
	return y > 0.9f ? DIR_UP : y < -0.9f ? DIR_DOWN : x < -0.9f ? DIR_LEFT : x > 0.9f ? DIR_RIGHT : DIR_COUNT;
}

static void moveInto(int wi, const Link* from);

// StartMove (AutoDrive): from the waypoint it's at, along the link that way if it's unlocked (or forced)
static bool vehicleStartMove(float ix, float iy, bool force)
{
	if (V.pathCount > 0)
		return false;
	if (V.current < 0 || (ix == 0 && iy == 0))
		return false;
	int dir = directionFromInput(ix, iy);
	if (dir == DIR_COUNT)
		return false;
	Waypoint* w = &M.wp[V.current];
	bool found = false;
	Link* start = NULL;
	if (force || (linkValid(&w->link[dir]) && !w->linkLocked[dir])) {
		start = &w->link[dir];
		Link* in = NULL;
		found = linkedWaypoint(V.current, dir, &V.next, &in, NULL);
	}
	if (!found)
		return false;
	getPath(start);
	if (!V.pathCount)
		return false;
	V.forward = true;
	V.prev = V.current;
	V.index = 0; // (StartFollowPath)
	V.lastPiece = -1;
	V.lastLink = NULL;
	V.reaching = false;
	setCurrentWaypoint(-1);
	getNewDestination();
	V.accumulated = 0;
	return true;
}

static void endFollowPath(void)
{
	int wi = V.forward ? V.next : V.prev;
	setCurrentWaypoint(wi);
	V.pathCount = 0;
	V.index = -1;
	moveInto(wi, V.lastLink);
}

// FollowPath
static void followPath(float dt)
{
	V.accumulated += dt;
	float num = setPositionOnPath(V.accumulated);
	for (int guard = 0; ((V.forward && num >= 1) || (!V.forward && num <= 0)) && guard < 64; guard++) {
		if (V.reaching) {
			endFollowPath();
			break;
		}
		int obj;
		if (V.forward) {
			if (V.index < 0 || V.index >= V.pathCount) {
				endFollowPath();
				break;
			}
			V.lastLink = V.path[V.index];
			obj = V.lastLink->dest;
			V.index++;
		} else {
			if (V.index <= 0) {
				endFollowPath();
				break;
			}
			V.index--;
			V.lastLink = V.path[V.index];
			obj = V.lastLink->origin;
		}
		float overflow = V.forward ? num - 1 : -num;
		float overflowTime = overflow / M.vehicleSpeed * (V.onCurve ? V.curveLength : V.destDistance);
		V.lastPiece = IS_PIECE(obj) ? obj : -1;
		if (V.index >= V.pathCount || V.index <= 0) {
			V.reaching = true;
			V.onCurve = false;
			if (IS_PIECE(obj))
				continue;
			if (V.forward) {
				float px = V.destX, py = V.destY;
				if (V.lastLink->type == LT_A_TO_WP || V.lastLink->type == LT_B_TO_WP) {
					V.destX = M.wp[obj].x;
					V.destY = M.wp[obj].y;
				}
				V.startX = px;
				V.startY = py;
			} else {
				float px = V.startX, py = V.startY;
				if (V.lastLink->type == LT_WP_TO_A || V.lastLink->type == LT_WP_TO_B) {
					V.startX = M.wp[obj].x;
					V.startY = M.wp[obj].y;
				}
				V.destX = px;
				V.destY = py;
			}
			V.destDistance = hypotf(V.destX - V.startX, V.destY - V.startY);
		} else {
			getNewDestination();
		}
		if (V.forward)
			V.accumulated = 0;
		else if (V.onCurve)
			V.accumulated = V.curveLength / M.vehicleSpeed;
		else
			V.accumulated = V.destDistance / M.vehicleSpeed;
		num = setPositionOnPath(V.forward ? overflowTime : V.accumulated - overflowTime);
	}
}

// WorldMapWaypoint.MoveInto: a passthrough waypoint sends the vehicle on (straight on if it can, else the one way
// open to the side)
static void moveInto(int wi, const Link* from)
{
	Waypoint* w = &M.wp[wi];
	int ev = enterEvent(w);
	if (ev == ENTER_ALWAYS_STOP || (ev == ENTER_PASSTHROUGH_IF_HIDDEN && w->state != UNLOCKED_BUT_HIDDEN) || !from)
		return;
	for (int i = 0; i < DIR_COUNT; i++) {
		if (from->origin != w->link[i].dest)
			continue;
		int go = DIR_COUNT, op = opposite(i);
		if (!w->linkLocked[op])
			go = op;
		if (go == DIR_COUNT)
			for (int j = 0; j < DIR_COUNT; j++)
				if (i != j && i != opposite(j) && !w->linkLocked[j])
					go = j;
		if (go == DIR_COUNT)
			return;
		static const float dx[4] = { 0, 0, -1, 1 }, dy[4] = { 1, -1, 0, 0 };
		vehicleStartMove(dx[go], dy[go], false);
		break;
	}
}

static void vehicleTick(float dt)
{
	if (V.set >= 0)
		animatorTick(&V.anim, dt);
	if (V.pathCount > 0)
		followPath(dt);
}

// ---- The camera (WorldMapCamera: GameCamera2d following one target, its follow offset, within the zone) ----

static struct {
	float x, y, destX, destY, speedX, speedY;
	float followX, followY, curFollowX, curFollowY, followSpeedX, followSpeedY;
	float followMaxSpeed, followAccel;
	bool  forceReset;
	float limits[4]; // (x, y, w, h; w 0: none)
	int   target;    // -1 none, 0 the vehicle, 1 + i path reveal i
} C;

static bool targetPos(float* x, float* y)
{
	if (C.target == 0) {
		*x = V.x;
		*y = V.y;
		return true;
	}
	if (C.target > 0) {
		const Reveal* r = &M.reveals[C.target - 1];
		if (!r->active) // (GetAverageTargetsPosition: an inactive target isn't followed)
			return false;
		*x = r->camX;
		*y = r->camY;
		return true;
	}
	return false;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// GameCamera2d.Position's setter: within the playfield, then WorldMapCamera.ClampPositionToBoundaries's Limits
static void camSet(float x, float y)
{
	x = clampf(x, 0, 6912 - CAMERA_FRAME_W);
	y = clampf(y, 0, 11264 - CAMERA_FRAME_H);
	if (C.limits[2] > 0 || C.limits[3] > 0) {
		x = x < C.limits[0] ? C.limits[0] : x > C.limits[0] + C.limits[2] ? C.limits[0] + C.limits[2] : x;
		y = y < C.limits[1] ? C.limits[1] : y > C.limits[1] + C.limits[3] ? C.limits[1] + C.limits[3] : y;
	}
	C.x = x;
	C.y = y;
}

static float signf(float v) { return v > 0 ? 1.0f : v < 0 ? -1.0f : 0; }

static void camUpdate(float dt)
{
	float tx, ty;
	if (C.target < 0) { // (!DoFollow)
		C.forceReset = false;
		return;
	}
	// UpdateTargetPosition: the target at the frame's middle (no dead zone: CustomDeadZone zero)
	float bx = C.x - C.curFollowX, by = C.y - C.curFollowY;
	if (!targetPos(&tx, &ty)) { // (no active target: the camera's own centre)
		tx = C.x + CAMERA_FRAME_W / 2.0f;
		ty = C.y + CAMERA_FRAME_H / 2.0f;
	}
	float gx = rintf(tx) - CAMERA_FRAME_W / 2.0f, gy = rintf(ty) - CAMERA_FRAME_H / 2.0f;
	C.destX = gx != bx ? gx : bx;
	C.destY = gy != by ? gy : by;
	if (C.forceReset || dt == 0) {
		camSet(C.destX + C.followX, C.destY + C.followY);
		C.forceReset = false;
		C.curFollowX = C.followX;
		C.curFollowY = C.followY;
		return;
	}
	// ApplyCameraMovement (MinSpeed 100, MaxSpeed 280, Accel 400)
	float v[2] = { bx, by }, dest[2] = { C.destX, C.destY }, *speed[2] = { &C.speedX, &C.speedY };
	for (int i = 0; i < 2; i++) {
		float s = signf(dest[i] - v[i]);
		if (s != 0 && *speed[i] != 0 && s != signf(*speed[i]))
			*speed[i] = 100 * s;
		*speed[i] = clampf(*speed[i] + s * dt * 400, -280, 280);
		v[i] += *speed[i] * dt;
		float left = dest[i] - v[i];
		if (signf(left) != s || fabsf(left) <= 1)
			v[i] = dest[i];
	}
	float* cur[2] = { &C.curFollowX, &C.curFollowY }, follow[2] = { C.followX, C.followY };
	float* fs[2] = { &C.followSpeedX, &C.followSpeedY };
	if (C.curFollowX != C.followX || C.curFollowY != C.followY) {
		for (int j = 0; j < 2; j++) { // (FollowAdjustDelay 0)
			float s = signf(follow[j] - *cur[j]);
			if (s != 0 && *fs[j] != 0 && s != signf(*fs[j]))
				*fs[j] = -*fs[j];
			*fs[j] = C.followAccel != 0 ? *fs[j] + s * dt * C.followAccel : C.followMaxSpeed;
			*fs[j] = clampf(*fs[j], -C.followMaxSpeed, C.followMaxSpeed);
			*cur[j] += *fs[j] * dt;
			if (signf(follow[j] - *cur[j]) != s)
				*cur[j] = follow[j];
		}
	} else {
		for (int k = 0; k < 2; k++)
			*fs[k] -= signf(*fs[k]) * dt * C.followAccel;
	}
	camSet(v[0] + C.curFollowX, v[1] + C.curFollowY);
}

// AddTarget: one more than a screen away snaps to it
static void camTarget(int target)
{
	C.target = target;
	float tx, ty;
	if (target >= 0 && targetPos(&tx, &ty) &&
	    (fabsf(tx - C.x) > CAMERA_FRAME_W || fabsf(ty - C.y) > CAMERA_FRAME_H)) {
		C.forceReset = true;
		camUpdate(0);
	}
}

// UpdateCameraLimits: the zone of the side the vehicle's waypoint is on
static void updateCameraLimits(void)
{
	if (V.current >= 0)
		memcpy(C.limits, M.wp[V.current].dimX ? M.dimXZone : M.cityZone, sizeof(C.limits));
}

// ---- The HUD's state machine (WorldMap's States) ----

static struct {
	int   state, next;   // next: FSM.NextState, the state being changed to (-1: none)
	int   previous;
	bool  changed;       // FSM.HasChanged: a change since its last tick began (PreTick)
	float timer, lerpTimer, lerpX0, lerpY0, lerpX1, lerpY1;
	int   autoDest;      // _vehicleAutoDrivingDestination
	int   transitionDest; // _destinationAfterTransition
	int   lastInfo;      // _lastUpdateWaypointInfo (-2: none yet)
	int   afterFade;     // _nextState (StateFadeToState's)
	int   sideWp;        // _sideMissionMenuInstigator (-1: none)
	bool  header, overview, sideOverview, accept, panning, buttons;
	bool  reveal, revealPrompt; // _sideMissionReveal shown; ButtonDisplay's Accept with it
	u32   down;          // this frame's buttons pressed (the menu controller's IsJustTriggered)
	float panX, panY;
	// ContextManager (its fade: gContextFade): the updates still to come that return before the map's tick (DoneLoading's,
	// _justDoneLoading's); LoadingState.FadeIn (the fade in after the load: one more return once it's in)
	int   contextSkips;
	bool  contextFadingIn;
	int   result, stage;
	bool  leaving; // LoadingState.FadeOut: SwitchToContext's fade out to the next one (the map not ticked any more)
	bool  music;
} H;

static void playMusic(void)
{
	if (gOwnLair.state != OWN_LAIR_NONE) // (this 3DS's own Turtle Lair's on: its music, the map's when it's left)
		return;
	bool dimX = V.current >= 0 && M.wp[V.current].dimX;
	const char* song = dimX ? "MISC_World_Map_Dimm_X" : "MISC_World_Map_Normal";
	if (strcmp(audioCurrentMusic(), song)) // (allowResume: the one playing goes on)
		audioPlayMusic(song, NULL, true, true, 1);
}

static const uint8_t kFadeBlack[4] = { 0, 0, 0, 255 };

// ContextManager.RequestFadeOut (to black) / RequestFadeIn
static void fadeTo(float target, float duration)
{
	if (target > 0)
		contextFadeOut(duration, kFadeBlack);
	else
		contextFadeIn(duration);
}

static bool fadedIn(void) { return gContextFade.state == FADER_FADED_IN; }
static bool fadedOut(void) { return gContextFade.state == FADER_FADED_OUT; }

// ContextManager.SwitchToContext(the stage's or the character select's, 1, black): its fade out (and the music's), the
// map not ticked from then on
static void leaveMap(int result)
{
	H.result = result;
	H.leaving = true;
	contextFadeOut(1, kFadeBlack);
	gContextFade.requestFadeOut = false;
	audioStopMusic(1);
}

// ContextManager.Tick's part before the map's: false when it returns first (the load's last two updates, and the one
// after the fade in's in: LoadingState.None from then on, the animations' sounds back); otherwise its fade ticks
static bool contextTick(void)
{
	if (H.contextSkips > 0) {
		H.contextSkips--;
		return false;
	}
	if (gContextFade.changed && gContextFade.state == FADER_FADED_IN) {
		gContextFade.requestFadeOut = false;
		if (H.contextFadingIn) {
			H.contextFadingIn = false;
			gContextLoading = false;
			return false;
		}
	}
	contextFadeTick(FRAME_TIME);
	return true;
}

static void stateStep(int state, int step, float dt);
static void mapBottomPicture(void);
enum { STEP_CONSTRUCTOR, STEP_TICK, STEP_DESTRUCTOR };

// FSM.ChangeState: at once, the state's destructor then the new one's constructor (NextState the new one meanwhile)
static void change(int state)
{
	H.next = state;
	stateStep(H.state, STEP_DESTRUCTOR, 0);
	H.previous = H.state;
	H.state = state;
	stateStep(H.state, STEP_CONSTRUCTOR, 0);
	H.changed = true;
	H.next = -1;
}

// WorldMap.UpdateLevelOverview
static void updateLevelOverview(void)
{
	if (V.current < 0 || M.wp[V.current].kind != WP_LEVEL)
		return;
	const Waypoint* w = &M.wp[V.current];
	SaveLevelInfo* l = saveLevelInfoOrCreate(mapSave(), w->stage);
	StageInfo* s = stageInfo(w->stage);
	int difficulty = mapSave()->storyDifficulty;
	difficulty = difficulty < 0 ? 0 : difficulty > 2 ? 2 : difficulty;
	int done = 0, total = s ? s->challengeCount[difficulty] : 0;
	for (int i = 0; l && i < total; i++)
		done += saveHasGuid(l->challenges, l->challengeCount, (const SaveGuid*)s->challenges[difficulty][i]);
	char challenges[16], items[16], best[24];
	snprintf(challenges, sizeof(challenges), "%d/%d", done, total);
	snprintf(items, sizeof(items), "%d/%d", l ? l->cameoCount + l->collectibleCount : 0, s ? s->items : 0);
	bool hasBest = l && l->bestTime >= 0;
	if (hasBest) { // (m:ss.fff)
		int ms = (int)(l->bestTime * 1000.0f);
		snprintf(best, sizeof(best), "%d:%02d.%03d", ms / 60000, ms / 1000 % 60, ms % 1000);
	}
	mapHudLevel(atoi(stageNumber(w)), challenges, items, hasBest ? best : NULL);
}

// UpdateWaypointInfo (and UpdateSideMissionOverview: the header's "Special Request", the side mission's title and
// overview)
static void updateWaypointInfo(void)
{
	if (vehicleMoving()) {
		H.header = H.overview = H.sideOverview = false;
	} else {
		H.overview = M.wp[V.current].kind == WP_LEVEL;
		H.sideOverview = M.wp[V.current].kind == WP_SIDE;
		H.header = H.overview || H.sideOverview;
	}
	if (V.current == H.lastInfo)
		return;
	if (V.current >= 0 && M.wp[V.current].kind == WP_LEVEL) {
		updateLevelOverview();
		H.overview = true;
	} else if (V.current >= 0 && M.wp[V.current].kind == WP_SIDE) {
		mapHudSideMission(npcName(&M.wp[V.current]));
		H.header = H.sideOverview = true;
	}
	H.lastInfo = V.current;
}

// FindDirToReachWaypointRecursive: a breadth-first search over the unlocked links (and the sector transitions'
// jumps); the first step's direction, DIR_COUNT if it's out of reach
static int findDirTo(int origin, int destination, bool sectors)
{
	if (origin < 0 || destination < 0 || origin == destination)
		return DIR_COUNT;
	int queue[MAX_WP * 4][2], head = 0, tail = 0;
	List seen = { .count = 0 };
	listAdd(&seen, origin);
	for (int i = 0; i < DIR_COUNT; i++) {
		int dest;
		Link* in = NULL;
		if (linkedWaypoint(origin, i, &dest, &in, NULL) && M.wp[dest].state != LOCKED && !M.wp[origin].linkLocked[i]) {
			queue[tail][0] = dest;
			queue[tail++][1] = i;
			listAdd(&seen, dest);
		}
	}
	while (head < tail) {
		int wp = queue[head][0], dir = queue[head++][1];
		if (wp == destination)
			return dir;
		for (int j = 0; j < DIR_COUNT && tail < MAX_WP * 4; j++) {
			int dest;
			Link* in = NULL;
			if (linkedWaypoint(wp, j, &dest, &in, NULL) && M.wp[dest].state != LOCKED && !M.wp[wp].linkLocked[j] &&
			    !listHas(&seen, dest)) {
				queue[tail][0] = dest;
				queue[tail++][1] = dir;
				listAdd(&seen, dest);
			}
		}
		if (sectors && M.wp[wp].kind == WP_SECTOR && M.wp[wp].dest >= 0 && !listHas(&seen, M.wp[wp].dest) &&
		    tail < MAX_WP * 4) {
			queue[tail][0] = M.wp[wp].dest;
			queue[tail++][1] = dir;
			listAdd(&seen, M.wp[wp].dest);
		}
	}
	return DIR_COUNT;
}

static void directionVector(int dir, float* x, float* y)
{
	*x = dir == DIR_LEFT ? -1.0f : dir == DIR_RIGHT ? 1.0f : 0;
	*y = dir == DIR_UP ? 1.0f : dir == DIR_DOWN ? -1.0f : 0;
}

// SetupVehicle: at Level01, else at the last stage played (or the last completed one before it in the stage list,
// if it's locked), if it can be reached from Level01
static void setupVehicle(void)
{
	int first = -1;
	for (int k = 0; k < M.wpCount; k++)
		if (!strcmp(M.wp[k].name, "Level01"))
			first = k;
	vehicleSetup(first >= 0 ? first : 0);
	const SaveGame* s = mapSave();
	if (!s->lastStagePlayed[0])
		return;
	char target[16] = "";
	bool locked = true;
	for (int k = 0; k < M.wpCount; k++) // (GameObject2d.Locked: an editor flag, never set on the map)
		if (M.wp[k].kind == WP_LEVEL && !strcmp(M.wp[k].stage, s->lastStagePlayed))
			locked = false;
	if (locked) {
		for (int n = 1; n <= 16 && strcmp(target, s->lastStagePlayed); n++) {
			char name[16];
			snprintf(name, sizeof(name), "Stage%02d", n);
			if (!levelCompleted(name))
				break;
			snprintf(target, sizeof(target), "%s", name);
		}
	} else {
		snprintf(target, sizeof(target), "%s", s->lastStagePlayed);
	}
	int origin = -1, destination = -1;
	for (int k = 0; k < M.wpCount; k++) {
		if (M.wp[k].kind != WP_LEVEL)
			continue;
		if (!strcmp(M.wp[k].stage, target))
			destination = k;
		else if (!strcmp(M.wp[k].stage, kFirstStage))
			origin = k;
	}
	if (findDirTo(origin, destination, true) == DIR_COUNT)
		snprintf(target, sizeof(target), "%s", kFirstStage);
	for (int k = 0; k < M.wpCount; k++)
		if (M.wp[k].kind == WP_LEVEL && !strcmp(M.wp[k].stage, target) && M.wp[k].state != LOCKED) {
			vehicleSetup(k);
			break;
		}
}

// Interact: a level's waypoint saved as the last visited and its stage played; a sector transition's teleport; a side
// mission's saved as the last visited and its menu (message 36: SetSideMissionInfo, then StateFadeToState into
// StateSideMission)
static void interact(void)
{
	if (vehicleMoving())
		return;
	Waypoint* w = &M.wp[V.current];
	if (w->kind == WP_LEVEL && w->stage[0]) {
		SaveGame* s = mapSave(); // (SaveWaypoint)
		memcpy(s->lastVisitedWaypoint.b, w->id, 16);
		mapSaveWrite();
		H.stage = atoi(stageNumber(w));
		leaveMap(WORLDMAP_STAGE); // (StageList.SwitchToStage)
	} else if (w->kind == WP_SECTOR && w->dest >= 0 && M.wp[w->dest].dimX != w->dimX) {
		H.transitionDest = w->dest; // (GoToDimensionX / GoToCity)
		change(ST_TELEPORT);
	} else if (w->kind == WP_SIDE) {
		SaveGame* s = mapSave();
		memcpy(s->lastVisitedWaypoint.b, w->id, 16);
		mapSaveWrite();
		H.sideWp = V.current;
		H.afterFade = ST_SIDE_MISSION;
		change(ST_FADE_TO_STATE);
	}
}

// SetSideMissionInfo (the port's: with the menu's data loaded, behind the fade's black; the game's holds it all along)
static bool openSideMission(void)
{
	const Waypoint* w = &M.wp[H.sideWp];
	SideMissionInfo info = {
		.npc = npcName(w), .collectible = w->collectible, .found = collectiblesOfType(w->collectible, true),
		.needed = collectiblesOfType(w->collectible, false), .reward = w->reward, .completed = sideCompleted(w),
	};
	memcpy(info.id, w->id, 16);
	return sideMenuOpen(&info);
}

// TurtleLair.PreShow (the port's: with its data loaded, behind the fade's black): StageList's stages (their challenges
// at the story's difficulty), its CollectibleList and CameoList (each type in the order the stages first have it, the
// episodes it's in, found or not as the save has them), PowerLevelList's
static bool openLair(void)
{
	static LairInfo info; // (its strings M's)
	memset(&info, 0, sizeof(info));
	int difficulty = mapSave()->storyDifficulty;
	difficulty = difficulty < 0 ? 0 : difficulty > 2 ? 2 : difficulty;
	for (int i = 0; i < M.stageCount && info.stageCount < LAIR_MAX_STAGES; i++) {
		const StageInfo* s = &M.stages[i];
		if (s->index <= 0) // (only the stages' data's)
			continue;
		LairStage* l = &info.stages[info.stageCount++];
		l->stage = s->stage;
		l->index = s->index;
		l->episode = s->episode;
		l->items = s->items;
		l->challengeCount = s->challengeCount[difficulty];
		for (int k = 0; k < l->challengeCount; k++) {
			l->challenges[k] = s->challenges[difficulty][k];
			l->titles[k] = s->titles[difficulty][k];
		}
	}
	for (int cameo = 0; cameo < 2; cameo++) {
		int count = cameo ? M.cameoCount : M.collectibleCount;
		for (int c = 0; c < count; c++) {
			const char* type = cameo ? M.cameos[c].type : M.collectibles[c].type;
			int stage = cameo ? M.cameos[c].stage : M.collectibles[c].stage;
			LairItem* it = NULL;
			for (int k = 0; k < info.itemCount && !it; k++)
				if (info.items[k].cameo == (cameo != 0) && !strcmp(info.items[k].name, type))
					it = &info.items[k];
			if (!it) {
				if (info.itemCount >= LAIR_MAX_ITEMS)
					continue;
				it = &info.items[info.itemCount++];
				it->name = type;
				it->cameo = cameo != 0;
				it->foundCount = cameo ? 0 : collectiblesOfType(type, true);
				it->found = cameo ? cameosOfType(type, true) + cameosOfType(type, false) > 0 : it->foundCount > 0;
			}
			it->count++;
			int episode = stage >= 0 ? M.stages[stage].episode : 0;
			bool listed = false;
			for (int k = 0; k < it->foundInCount; k++)
				listed |= it->foundIn[k] == episode;
			if (!listed && it->foundInCount < LAIR_MAX_STAGES)
				it->foundIn[it->foundInCount++] = episode;
		}
	}
	for (int i = 0; i < M.powerLevelCount; i++) {
		info.powerLevels[i].scoreCost = M.powerLevels[i].scoreCost;
		info.powerLevels[i].unlocks = M.powerLevels[i].unlocks;
	}
	info.powerLevelCount = M.powerLevelCount;
	return lairOpen(&info, false);
}

// The reveal's side mission (StateRevealAvailableSideMission's title, else its own; its reveal or ready
// description; its picture)
static void showReveal(int wi, bool ready)
{
	const Waypoint* w = &M.wp[wi];
	mapHudReveal(npcName(w), ready, w->revealSet);
}

static void revealCamera(int ri)
{
	Reveal* r = &M.reveals[ri];
	const TanmFrame* f = r->set >= 0 ? &M.sets[r->set].data.frames[animatorFrame(&r->anim)] : NULL;
	if (f && f->anchorCount > 1) {
		const TanmAnchor* a = &M.sets[r->set].data.anchors[f->anchorFirst];
		H.lerpTimer = 0;
		H.lerpX0 = r->x + a[0].x;
		H.lerpY0 = r->y + a[0].y;
		H.lerpX1 = r->x + a[1].x;
		H.lerpY1 = r->y + a[1].y;
	}
}

static int revealAnchorCount(const Reveal* r)
{
	return r->set >= 0 ? M.sets[r->set].data.frames[animatorFrame(&r->anim)].anchorCount : 0;
}

static void stateStep(int state, int step, float dt)
{
	switch (state) {
	case ST_REVEAL_PATHS:
		if (step == STEP_CONSTRUCTOR) {
			if (S.pathHead < S.pathTail) {
				C.target = -1; // (RemoveTarget(vehicle))
				C.followX = C.followY = 0;
				int ri = S.paths[S.pathHead];
				camTarget(1 + ri);
				camUpdate(0);
				H.timer = 0.5f;
				if (revealAnchorCount(&M.reveals[ri]) > 1)
					revealCamera(ri);
			} else {
				S.totalPaths = 0;
			}
		} else if (step == STEP_TICK) {
			if (!fadedIn())
				break;
			if (S.totalPaths == 0) {
				change(ST_REVEAL_WAYPOINT);
				break;
			}
			if (S.pathHead >= S.pathTail)
				break;
			H.timer -= dt;
			if (H.timer > 0)
				break;
			int ri = S.paths[S.pathHead];
			Reveal* r = &M.reveals[ri];
			r->anim.paused = false;
			if (r->anim.visible) {
				if (!r->anim.cycleOnLastFrame || r->anim.finished) {
					C.target = -1;
					S.pathHead++;
					if (S.pathHead < S.pathTail) {
						int next = S.paths[S.pathHead];
						camTarget(1 + next);
						H.timer = 1;
						if (revealAnchorCount(&M.reveals[next]) > 1)
							revealCamera(next);
					} else {
						change(ST_REVEAL_WAYPOINT);
					}
				} else if (revealAnchorCount(r) > 1) {
					H.lerpTimer += dt;
					float dur = animCurrentDuration(&r->anim), p = dur > 0 ? clampf(H.lerpTimer / dur, 0, 1) : 1;
					r->camX = H.lerpX0 + (H.lerpX1 - H.lerpX0) * p;
					r->camY = H.lerpY0 + (H.lerpY1 - H.lerpY0) * p;
				}
			} else {
				r->active = true;
				if (r->anim.cycleOnLastFrame) {
					animatorReplay(&r->anim);
					r->anim.visible = true;
					if (r->set >= 0)
						animLoadAnimSheets(&M.sets[r->set].view, r->anim.anim);
				}
			}
		}
		break;
	case ST_REVEAL_WAYPOINT:
		if (step == STEP_CONSTRUCTOR) {
			for (int i = 0; i < S.toReveal.count; i++)
				startReveal(&M.wp[S.toReveal.items[i]]);
			H.timer = 1.5f;
		} else if (step == STEP_TICK) {
			H.timer -= dt;
			if (H.timer > 0)
				break;
			int revealed = -1;
			for (int i = 0; i < S.toReveal.count && revealed < 0; i++)
				if (M.wp[S.toReveal.items[i]].kind == WP_LEVEL)
					revealed = S.toReveal.items[i];
			for (int i = 0; i < S.toReveal.count && revealed < 0; i++)
				if (M.wp[S.toReveal.items[i]].kind == WP_SECTOR)
					revealed = S.toReveal.items[i];
			if (revealed >= 0) {
				float x, y;
				directionVector(findDirTo(V.current, revealed, false), &x, &y);
				if (vehicleStartMove(x, y, false)) {
					updateWaypointInfo();
					H.autoDest = revealed;
					change(ST_VEHICLE_AUTO_MOVING);
					break;
				}
			}
			change(ST_VEHICLE);
		} else if (step == STEP_DESTRUCTOR) {
			if (S.totalPaths > 0) {
				camTarget(0);
				C.followX = kCameraOffsetX;
				C.followY = kCameraOffsetY;
			}
			S.justCompletedWp = -1;
			S.toReveal.count = 0;
			M.justCompleted = 0;
		}
		break;
	case ST_VEHICLE:
		if (step == STEP_CONSTRUCTOR) {
			camTarget(0);
			updateCameraLimits();
			updateWaypointInfo();
		} else if (step == STEP_DESTRUCTOR) {
			if (H.next != ST_WAITING_FOR_PLAYERS)
				H.header = H.overview = H.sideOverview = false;
		}
		break;
	case ST_VEHICLE_AUTO_MOVING:
		if (step == STEP_CONSTRUCTOR) {
			if (!audioCurrentMusic()[0]) // (!IsMusicPlaying)
				playMusic();
			camTarget(0);
			updateCameraLimits();
			updateWaypointInfo();
		} else if (step == STEP_TICK) {
			if (C.target != 0)
				camTarget(0);
			updateCameraLimits();
			updateWaypointInfo();
			C.followMaxSpeed = 600;
			C.followX = kCameraOffsetX;
			C.followY = kCameraOffsetY;
			if (vehicleMoving())
				break;
			if (V.current == H.autoDest) {
				playMusic();
				change(ST_VEHICLE);
				break;
			}
			float x, y;
			directionVector(findDirTo(V.current, H.autoDest, false), &x, &y);
			if (vehicleStartMove(x, y, false))
				updateWaypointInfo();
		} else if (step == STEP_DESTRUCTOR) {
			H.header = H.overview = H.sideOverview = false;
			H.autoDest = -1;
		}
		break;
	case ST_TELEPORT:
		if (step == STEP_CONSTRUCTOR) {
			vehiclePlay("Teleport", false);
		} else if (step == STEP_TICK && V.anim.finished) {
			V.visible = false;
			change(ST_TELEPORT_FADE);
		}
		break;
	case ST_TELEPORT_FADE:
		if (step == STEP_CONSTRUCTOR) {
			fadeTo(1, 0.5f);
		} else if (step == STEP_TICK) {
			if (fadedOut()) {
				V.visible = true;
				vehicleSetup(H.transitionDest);
				updateCameraLimits();
				C.forceReset = true;
				fadeTo(0, 0.5f);
			} else if (fadedIn()) {
				if (!V.visible) {
					vehicleSetup(H.transitionDest);
					updateCameraLimits();
					C.forceReset = true;
				}
				playMusic();
				change(ST_VEHICLE);
			}
		}
		break;
	case ST_REVEAL_AVAILABLE_SIDE_MISSION:
	case ST_REVEAL_REDEEMABLE_SIDE_MISSION: {
		// (each side mission for 3 s, A skipping it after the first 0.3; then the cameos shown, or the side mission no
		// longer to show: saved. The game's PopFront returns the one taken out, shown again: with two, the first shows
		// twice and the second is saved unseen.)
		bool ready = state == ST_REVEAL_REDEEMABLE_SIDE_MISSION;
		List* l = ready ? &S.redeemable : &S.available;
		if (step == STEP_CONSTRUCTOR) {
			H.reveal = true;
			H.timer = 0;
			if (l->count > 0) {
				showReveal(l->items[0], ready);
				H.timer = 3;
			}
			H.revealPrompt = false;
		} else if (step == STEP_TICK) {
			H.timer -= dt;
			if (H.timer <= 2.7f) {
				H.revealPrompt = true;
				if (H.down & KEY_A)
					H.timer = 0;
			}
			if (H.timer > 0)
				break;
			int popped = -1;
			if (l->count > 0) {
				Waypoint* w = &M.wp[l->items[0]];
				if (ready) {
					SaveGame* s = mapSave();
					saveRemoveGuid(s->redeemable, &s->redeemableCount, (const SaveGuid*)w->id);
					mapSaveWrite();
				} else {
					for (int i = 0; i < w->npcCount; i++)
						cameoTypeRevealed(w->npcs[i]);
				}
				popped = l->items[0];
				memmove(l->items, l->items + 1, sizeof(l->items[0]) * (size_t)--l->count);
			}
			if (l->count <= 0) {
				change(ST_VEHICLE);
				break;
			}
			H.timer = 0;
			if (popped >= 0) {
				showReveal(popped, ready);
				H.timer = 3;
			}
		} else if (step == STEP_DESTRUCTOR) {
			SaveGame* s = mapSave();
			if (ready && s->redeemableCount > 0) { // (the ones left all cleared)
				s->redeemableCount = 0;
				mapSaveWrite();
			}
			l->count = 0;
			H.reveal = H.revealPrompt = false;
		}
		break;
	}
	case ST_FADE_TO_STATE:
		if (step == STEP_CONSTRUCTOR) {
			fadeTo(1, 0.5f);
			audioStopMusic(0.5f);
		} else if (step == STEP_TICK) {
			if (fadedOut()) {
				// (the side mission menu's or the Turtle Lair's data in while it's black, out once it's gone; co-op: this
				// 3DS's own Turtle Lair closed for it)
				if (H.afterFade == ST_SIDE_MISSION)
					ownLairDrop();
				if (H.afterFade == ST_SIDE_MISSION && !openSideMission())
					H.afterFade = ST_VEHICLE;
				else if (H.afterFade == ST_TURTLE_LAIR && !openLair())
					H.afterFade = ST_VEHICLE;
				else if (H.previous == ST_SIDE_MISSION)
					sideMenuClose();
				else if (H.previous == ST_TURTLE_LAIR)
					lairClose();
				if (H.afterFade == ST_TURTLE_LAIR) // (the bottom screen: the lair's picture, drawn in the black)
					lairBottomPicture();
				else if (H.previous == ST_TURTLE_LAIR) // (back from it: the map's again)
					mapBottomPicture();
				fadeTo(0, 0.5f);
			} else if (fadedIn()) {
				if (H.afterFade == ST_VEHICLE && !audioCurrentMusic()[0])
					playMusic();
				change(H.afterFade);
			}
		}
		break;
	case ST_SIDE_MISSION:
		if (step == STEP_CONSTRUCTOR) {
			audioPlayMusic("MISC_Side_Mission_Loop", "MISC_Side_Mission_Intro", true, true, 1);
		} else if (step == STEP_TICK) {
			if (sideMenuTick(dt, H.down)) { // (hidden: its waypoint's icon refreshed)
				if (H.sideWp >= 0)
					refreshIcon(&M.wp[H.sideWp]);
				H.afterFade = ST_VEHICLE;
				change(ST_FADE_TO_STATE);
			}
		} else if (step == STEP_DESTRUCTOR) {
			H.sideWp = -1;
			audioStopMusic(0.2f); // (StopMusic's default)
		}
		break;
	case ST_TURTLE_LAIR:
		if (step == STEP_CONSTRUCTOR) {
			lairShow();
		} else if (step == STEP_TICK && lairTick(dt, H.down)) { // (hidden: left)
			H.afterFade = ST_VEHICLE;
			change(ST_FADE_TO_STATE);
		}
		break;
	}
}

// WorldMap.StateVehicle's tick (the input's: the pan, the moves, accept)
static void vehicleStateTick(float dt, u32 down, u32 held, float ix, float iy)
{
	if (S.stackCount > 0) {
		change(S.stack[0]);
		memmove(S.stack, S.stack + 1, sizeof(S.stack[0]) * (size_t)--S.stackCount);
		return;
	}
	if (C.target != 0)
		camTarget(0);
	if (!gMapCoop && (down & KEY_X)) { // (MenuActionX: the Turtle Lair, PreShow'd as it loads; co-op: each 3DS's own)
		H.afterFade = ST_TURTLE_LAIR;
		change(ST_FADE_TO_STATE);
		return;
	}
	updateCameraLimits();
	if (gView.held & KEY_R) { // (MenuActionRB: the camera panned, by this 3DS's player: its own camera)
		if (gView.down & KEY_R) {
			H.panX = C.curFollowX;
			H.panY = C.curFollowY;
		}
		H.header = H.overview = H.sideOverview = false;
		H.panning = true;
		C.followMaxSpeed = 9999;
		H.panX += gView.ix * kPanSpeed * dt;
		H.panY += -gView.iy * kPanSpeed * dt;
		// (the limits less half the screen each side, around the vehicle; no further down than the usual offset)
		float lx = C.limits[0] + CAMERA_FRAME_W / 2, ly = C.limits[1] + CAMERA_FRAME_H / 2;
		float lw = C.limits[2] - CAMERA_FRAME_W, lh = C.limits[3] - CAMERA_FRAME_H;
		float rx = lx - V.x, ry = ly - V.y;
		ry = fminf(kCameraOffsetY, ry);
		H.panX = H.panX < rx ? rx : H.panX > rx + lw ? rx + lw : H.panX;
		H.panY = H.panY < ry ? ry : H.panY > ry + lh ? ry + lh : H.panY;
		C.followX = H.panX;
		C.followY = H.panY;
	} else {
		H.panning = false;
		updateWaypointInfo();
		C.followMaxSpeed = 600;
		C.followX = kCameraOffsetX;
		C.followY = kCameraOffsetY;
	}
	if (held & KEY_R) // (the host's player panning: no moves)
		return;
	if (!vehicleMoving()) {
		if (vehicleStartMove(ix, iy, false)) {
			if (!H.panning)
				updateWaypointInfo();
			return;
		}
	}
	if (down & KEY_A)
		interact();
}

// The exit popup (ContextManager's, ticked before the map): A leaves (ConfirmedExitPopup: the level the vehicle's at
// saved as the last played), B goes back to StateVehicle
static void popupTick(u32 down)
{
	if (H.state != ST_WAIT_FOR_POPUP)
		return;
	if (down & KEY_A) {
		if (V.current >= 0 && M.wp[V.current].kind == WP_LEVEL) {
			SaveGame* s = mapSave();
			snprintf(s->lastStagePlayed, sizeof(s->lastStagePlayed), "%s", M.wp[V.current].stage);
			mapSaveWrite();
		}
		ownPopup(false);
		leaveMap(WORLDMAP_LEAVE); // (to the character select)
	} else if (down & KEY_B) {
		ownPopup(false);
		change(ST_VEHICLE);
	}
}

// WorldMap.Tick (after its menu's tick)
static void hudTick(float dt, u32 down, u32 held, float ix, float iy)
{
	H.down = down;
	// The buttons; the accept button over the vehicle (in StateVehicle, R not held, the vehicle at a waypoint it can
	// interact with)
	H.buttons = H.state != ST_WAIT_FOR_POPUP;
	H.accept = H.state == ST_VEHICLE && !(gView.held & KEY_R) && !vehicleMoving() && canInteract(&M.wp[V.current]);
	// Leaving: B where it can be left, the state not changed since the last tick began (the side mission reveals can be
	// left: their states not among CanLeave's exceptions)
	bool canLeave = H.state != ST_TELEPORT && H.state != ST_TELEPORT_FADE && H.state != ST_REVEAL_WAYPOINT &&
	                H.state != ST_REVEAL_PATHS && H.state != ST_VEHICLE_AUTO_MOVING && H.state != ST_WAIT_FOR_POPUP &&
	                H.state != ST_FADE_TO_STATE && H.state != ST_SIDE_MISSION && H.state != ST_TURTLE_LAIR;
	if (!H.changed && canLeave && (down & KEY_B)) {
		ownPopup(true);
		change(ST_WAIT_FOR_POPUP);
	}
	// GameHUD.Tick: FSM.PreTick, then the state's tick
	H.changed = false;
	if (H.state == ST_VEHICLE)
		vehicleStateTick(dt, down, held, ix, iy);
	else if (H.state != ST_WAIT_FOR_POPUP)
		stateStep(H.state, STEP_TICK, dt);
}

// ---- Drawing ----

static StageActor gActors[MAX_WP * 6 + MAX_REVEALS + 2];

// (before: its scene object comes before the map's decorations on its layer. The map isn't a 3D scene: a layer's things
// are drawn in the scene's order, the later over the earlier (Stage.listOrder). The waypoints (objects 1-64) and the
// vehicle (13) come before the decorations (65 on; the city picture, 0, has its layer to itself): the bridges, tunnels,
// trees and roofs of the city's overlay (NycOl, 102, on the vehicle's Foreground layer) go over the van, Dimension X's
// stars and water (96, on the waypoints' layer) over the dots. The path reveals (78 on) come after the decorations on
// their layers.)
static void addActor(int* n, int set, const Animator* a, float x, float y, float z, bool flip, const char* layer,
                     bool before)
{
	if (set < 0 || !a->visible || *n >= (int)(sizeof(gActors) / sizeof(gActors[0])))
		return;
	StageActor* s = &gActors[(*n)++];
	memset(s, 0, sizeof(*s));
	s->set = &M.sets[set].view;
	s->frame = animatorFrame(a);
	s->x = x;
	s->y = y;
	s->z = z;
	s->flipX = flip;
	s->layer = layer;
	s->beforeStageAnims = before;
}

static void draw(C3D_RenderTarget* top, Stage* st)
{
	int n = 0;
	int dots = loadSet("anim/Menu/WorldMap/Dots/Dots.anm");
	for (int k = 0; k < M.wpCount; k++) {
		Waypoint* w = &M.wp[k];
		if (!w->active)
			continue;
		if (w->animVisible)
			addActor(&n, dots, &w->anim, w->x, w->y, 0, false, NULL, true);
		for (int i = 0; i < w->markerCount; i++) // (Render: the markers over it, at its priority)
			addActor(&n, w->markers[i].set, &w->markers[i].anim, w->x + w->markers[i].ox, w->y + 0.01f * (float)(i + 1),
			         -w->markers[i].oy + 0.01f * (float)(i + 1), false, NULL, true);
		if (w->iconVisible) // (a side mission's icon after them)
			addActor(&n, w->iconSet, &w->icon, w->x + w->iconX, w->y + 0.05f, -w->iconY + 0.05f, false, NULL, true);
	}
	for (int i = 0; i < M.revealCount; i++)
		if (M.reveals[i].active)
			addActor(&n, M.reveals[i].set, &M.reveals[i].anim, M.reveals[i].x, M.reveals[i].y, 0, false, M.reveals[i].layer,
			         false);
	if (V.visible)
		addActor(&n, V.set, &V.anim, V.x, V.y, 0, V.flipped, M.vehicleLayer, true);
	float viewX = floorf(C.x + VIEW_X), viewY = floorf(C.y + VIEW_Y);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	gfxSet3D(false);
	const uint8_t* bg = st->hdr->bgColor;
	C2D_TargetClear(top, C2D_Color32(bg[0], bg[1], bg[2], 255));
	C2D_SceneBegin(top);
	stageDraw(st, viewX, viewY, C.x + CAMERA_FRAME_W / 2.0f, C.y + CAMERA_FRAME_H / 2.0f, gActors, n);
	MapHudView v = {
		.header = H.header, .overview = H.overview, .sideOverview = H.sideOverview,
		// (under the other player's own popup none; nor while the dash has the input: _buttonGroup.Visible)
		.buttons = H.buttons && !(gGuestPopup && gMapLocal == 1) && !(gMapDash && mapDashHasFocus()),
		.accept = H.accept, .acceptX = V.x - viewX, .acceptY = V.y - viewY, .reveal = H.reveal,
		.revealPrompt = H.revealPrompt,
	};
	mapHudDraw(&v);
	// (the side mission menu or the Turtle Lair over it: in its state, and in StateFadeToState's fade into it or out of
	// it)
	bool fadingIn = gContextFade.state == FADER_FADED_IN || gContextFade.state == FADER_FADING_IN;
	if (H.state == ST_SIDE_MISSION || (H.state == ST_FADE_TO_STATE &&
	                                   ((fadingIn && H.afterFade == ST_SIDE_MISSION) || (!fadingIn && H.previous == ST_SIDE_MISSION))))
		sideMenuDraw();
	if (H.state == ST_TURTLE_LAIR || (H.state == ST_FADE_TO_STATE &&
	                                  ((fadingIn && H.afterFade == ST_TURTLE_LAIR) || (!fadingIn && H.previous == ST_TURTLE_LAIR))))
		lairDraw();
	// (co-op: this 3DS's own Turtle Lair over the map, the map's own fades not over it (but its leaving's and the side
	// mission menu's); its own fade)
	bool ownShown = gOwnLair.state >= OWN_LAIR_IN && gOwnLair.state <= OWN_LAIR_OUT;
	if (ownShown)
		lairDraw();
	if (gMapDash) // (MultiplayerDash.Render: over the map)
		mapDashDraw();
	float fade = contextFadeIntensity();
	if (fade > 0 && (!ownShown || H.leaving || H.state == ST_FADE_TO_STATE))
		C2D_DrawRectSolid(0, 0, 0.95f, 400, 240, C2D_Color32(0, 0, 0, (u8)(fade * 255.0f)));
	if (gOwnLair.fade > 0)
		C2D_DrawRectSolid(0, 0, 0.95f, 400, 240, C2D_Color32(0, 0, 0, (u8)(fminf(gOwnLair.fade, 1) * 255.0f)));
	C3D_FrameEnd(0);
	animNextFrame();
	bottomPictureFade(frontendBottomShown()); // (the bottom screen's picture with the fade)
}

// The bottom screen's picture (the port's own: the game has none): the map's own art alone (no waypoints, markers,
// paths or vehicle) where the camera is (its start), the game screen's middle 320x240 there, made grey
// (bottomPictureShow)
static void bottomMapDraw(const void* ctx)
{
	Stage* st = (Stage*)ctx;
	stageDraw(st, floorf(C.x + (CAMERA_FRAME_W - 320) / 2), floorf(C.y + (CAMERA_FRAME_H - 240) / 2),
	          C.x + CAMERA_FRAME_W / 2.0f, C.y + CAMERA_FRAME_H / 2.0f, gActors, 0);
}

static Stage* gMapStage; // (the map's stage, while it runs)

// (drawn the screen black, or all but: the map's first tick's, back from the Turtle Lair's)
static void mapBottomPicture(void)
{
	if (!gMapStage)
		return;
	const uint8_t* bg = gMapStage->hdr->bgColor;
	if (!bottomPictureShow(C2D_Color32(bg[0], bg[1], bg[2], 255), bottomMapDraw, gMapStage))
		playlogNote("bottom screen: no picture for the world map");
}

// ---- This 3DS's own Turtle Lair (co-op) ----

static bool openLair(void);

// (X where StateVehicle takes it: its tick's, the map's state machine with no states stacked, nothing fading, this
// 3DS's own popup not up)
static bool ownLairCanOpen(void)
{
	return H.state == ST_VEHICLE && S.stackCount == 0 && !H.leaving && !H.contextFadingIn && H.contextSkips == 0 &&
	       gContextFade.state == FADER_FADED_IN && !(gGuestPopup && gMapLocal == 1);
}

static void ownLairEnd(void)
{
	gOwnLair.state = OWN_LAIR_NONE;
	gOwnLair.fade = 0;
	gameCoopMute(false);
}

// (gone at once: the side mission menu's in the black, the map left)
static void ownLairDrop(void)
{
	if (gOwnLair.state == OWN_LAIR_NONE)
		return;
	if (gOwnLair.state >= OWN_LAIR_IN && gOwnLair.state <= OWN_LAIR_OUT) {
		lairClose();
		mapBottomPicture();
	}
	ownLairEnd();
}

// Its frame, on this 3DS's own buttons (every frame, whether the map's stepped or waits): X opens it (StateFadeToState's
// 0.5 s to black, the lair's data in then, with this 3DS's player's save: TurtleLair's LocalHostPlayer.Save; 0.5 s back
// in), its tick, then back the same way to the map (its music again)
static void ownLairFrame(u32 down)
{
	switch (gOwnLair.state) {
	case OWN_LAIR_NONE:
		if ((down & KEY_X) && ownLairCanOpen()) {
			gameCoopMute(true);
			audioStopMusic(0.5f);
			gOwnLair.state = OWN_LAIR_TO;
		}
		break;
	case OWN_LAIR_TO:
		gOwnLair.fade += FRAME_TIME / 0.5f;
		if (gOwnLair.fade >= 1) {
			gOwnLair.fade = 1;
			SaveGame* was = gMapSave;
			gMapSave = NULL;
			bool ok = openLair();
			gMapSave = was;
			if (ok)
				lairBottomPicture();
			gOwnLair.state = ok ? OWN_LAIR_IN : OWN_LAIR_BACK;
		}
		break;
	case OWN_LAIR_IN:
		gOwnLair.fade -= FRAME_TIME / 0.5f;
		if (gOwnLair.fade <= 0) {
			gOwnLair.fade = 0;
			lairShow();
			gOwnLair.state = OWN_LAIR_OPEN;
		}
		break;
	case OWN_LAIR_OPEN:
		if (lairTick(FRAME_TIME, down)) // (hidden: left)
			gOwnLair.state = OWN_LAIR_OUT;
		break;
	case OWN_LAIR_OUT:
		gOwnLair.fade += FRAME_TIME / 0.5f;
		if (gOwnLair.fade >= 1) {
			gOwnLair.fade = 1;
			lairClose();
			mapBottomPicture();
			gOwnLair.state = OWN_LAIR_BACK;
		}
		break;
	case OWN_LAIR_BACK:
		gOwnLair.fade -= FRAME_TIME / 0.5f;
		if (gOwnLair.fade <= 0) {
			ownLairEnd();
			if (!audioCurrentMusic()[0])
				playMusic();
		}
		break;
	}
}

// (MenuMove's direction: the D-pad, else the circle pad)
static void mapDirection(u32 held, int cx, int cy, float* ix, float* iy)
{
	*ix = (held & KEY_DRIGHT ? 1.0f : 0) - (held & KEY_DLEFT ? 1.0f : 0);
	*iy = (held & KEY_DUP ? 1.0f : 0) - (held & KEY_DDOWN ? 1.0f : 0);
	if (*ix == 0 && *iy == 0) {
		float x = (float)cx / 156.0f, y = (float)cy / 156.0f, len = sqrtf(x * x + y * y);
		if (len > 0.3f) {
			*ix = x / len;
			*iy = y / len;
		}
	} else if (*ix != 0 && *iy != 0) {
		*ix *= 0.70710678f;
		*iy *= 0.70710678f;
	}
}

// ---- The run ----

int worldMapStageSecrets(const char* stage)
{
	size_t size;
	char* raw = dataReadFile("worldmap.txt", &size);
	char* t = raw ? realloc(raw, size + 1) : NULL;
	if (!t) {
		free(raw);
		return 0;
	}
	t[size] = 0;
	int secrets = 0;
	char* save = NULL;
	for (char* line = strtok_r(t, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		char* f[4];
		if (line[0] == 'T' && fields(line, f, 4) >= 3 && !strcmp(f[1], stage)) {
			secrets = atoi(f[2]);
			break;
		}
	}
	free(t);
	return secrets;
}

// The cameos' and collectibles' ids and types (worldmap.txt's C and K lines) and the side missions' types (its WM
// lines), read once as a story stage loads (worldMapReadPickups): what a pickup during play counts by, without an SD
// card read then (an Old 3DS's open and read of the file took the update to ~29 ms)
#define PICKUP_LIST_MAX 96
#define PICKUP_SIDE_MAX 8
static struct {
	uint8_t id[16];
	char    type[16];
	bool    cameo;
} gPickupList[PICKUP_LIST_MAX];
static int  gPickupListCount;
static struct { uint8_t id[16]; char type[16]; } gPickupSide[PICKUP_SIDE_MAX];
static int  gPickupSideCount;
static bool gPickupListRead;

static void readPickupList(void)
{
	gPickupListRead = true;
	size_t size;
	char* raw = dataReadFile("worldmap.txt", &size);
	char* t = raw ? realloc(raw, size + 1) : NULL;
	if (!t) {
		free(raw);
		return;
	}
	t[size] = 0;
	char* save = NULL;
	for (char* line = strtok_r(t, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		char* f[24];
		int n = fields(line, f, 24);
		if (f[0][0] == 'W' && n >= 16 && f[1][0] == 'M') {
			if (gPickupSideCount < PICKUP_SIDE_MAX) {
				parseGuid(f[3], gPickupSide[gPickupSideCount].id);
				snprintf(gPickupSide[gPickupSideCount++].type, sizeof(gPickupSide[0].type), "%s", f[15]);
			}
			continue;
		}
		if ((f[0][0] != 'C' && f[0][0] != 'K') || n < 3 || gPickupListCount >= PICKUP_LIST_MAX)
			continue;
		parseGuid(f[1], gPickupList[gPickupListCount].id);
		snprintf(gPickupList[gPickupListCount].type, sizeof(gPickupList[0].type), "%s", f[2]);
		gPickupList[gPickupListCount++].cameo = f[0][0] == 'C';
	}
	free(t);
}

void worldMapReadPickups(void)
{
	if (!gPickupListRead)
		readPickupList();
}

void worldMapCollectibleFound(SaveGame* save, const uint8_t id[16])
{
	SaveGame* was = gMapSave; // (that save's)
	gMapSave = save == saveGet() ? NULL : save;
	worldMapReadPickups();
	// (the collectibles' types, the side missions asking for each type, the collectibles' into the map's table: the
	// map isn't running)
	char type[16] = "";
	M.collectibleCount = 0;
	for (int i = 0; i < gPickupListCount && M.collectibleCount < MAX_COLLECTIBLES; i++) {
		if (gPickupList[i].cameo)
			continue;
		memcpy(M.collectibles[M.collectibleCount].id, gPickupList[i].id, 16);
		snprintf(M.collectibles[M.collectibleCount].type, sizeof(type), "%s", gPickupList[i].type);
		if (!memcmp(gPickupList[i].id, id, 16))
			snprintf(type, sizeof(type), "%s", gPickupList[i].type);
		M.collectibleCount++;
	}
	int total = collectiblesOfType(type, false);
	if (type[0] && total > 0 && collectiblesOfType(type, true) >= total) {
		SaveGame* s = mapSave(); // (OnSideMissionRedeemable: GameSettings.GetSideMissionID, the type's side mission)
		for (int i = 0; i < gPickupSideCount; i++)
			if (!strcmp(gPickupSide[i].type, type))
				saveAddGuid(s->redeemable, &s->redeemableCount, (const SaveGuid*)gPickupSide[i].id);
	}
	gMapSave = was;
}

void worldMapUpdatePickupStat(bool cameo)
{
	worldMapReadPickups();
	enum { MAX_TYPES = 32 };
	const char* types[MAX_TYPES];
	int typeCount = 0;
	for (int i = 0; i < gPickupListCount; i++) {
		if (gPickupList[i].cameo != cameo || !foundInLevels(gPickupList[i].id, cameo))
			continue;
		bool counted = false;
		for (int k = 0; k < typeCount && !counted; k++)
			counted = !strcmp(types[k], gPickupList[i].type);
		if (!counted && typeCount < MAX_TYPES)
			types[typeCount++] = gPickupList[i].type;
	}
	statCatchUp(cameo ? STAT_CAMEOS_FREED : STAT_COLLECTIBLES_PICKED_UP, typeCount);
}

static void freeAll(Stage* st, bool stageLoaded)
{
	if (stageLoaded)
		stageFree(st);
	freeSets();
	sideMenuClose();
	lairClose();
	mapHudClose();
}

int worldMapRun(C3D_RenderTarget* top, const FrontendChoice* choice, int justCompleted, int* stage)
{
	memset(&M, 0, sizeof(M));
	memset(&S, 0, sizeof(S));
	memset(&V, 0, sizeof(V));
	memset(&C, 0, sizeof(C));
	memset(&H, 0, sizeof(H));
	consoleClear();
	printf("Loading...\n");
	playlogSetContext("world map");
	playlogNewStage();
	M.justCompleted = justCompleted;
	stageSetAnimSetLender(NULL); // (the map's decorations: its own sets)
	dataDecodeBegin(); // (its textures decoded as the next ones are read)
	Stage st;
	bool stageOk = stageLoad(&st, "stage/WorldMap.stg");
	if (stageOk) { // (the decorations' sets in now: the city's map is one frame bigger than the screen)
		st.listOrder = true; // (its scene isn't 3D: drawn in the scene's order, not by Y)
		stageLoadAnimSets(&st);
	}
	bool hudOk = mapHudOpen(choice->animProject, choice->palette);
	if (hudOk && gMapCoop && (gameMapPicking(gMapCoop) >> gMapLocal & 1)) { // (this 3DS's player picking its hero here)
		int hero, palette;
		gameMapPickNow(gMapLocal, &hero, &palette);
		mapHudPanel(hero, palette, true);
	}
	bool dataOk = loadData();
	dataDecodeEnd();
	if (!stageOk || !hudOk || !dataOk) {
		consoleClear();
		printf("\x1b[31mThe world map's data is missing (rebuild\nthe data):%s%s%s\x1b[0m\n\nPress B.\n",
		       stageOk ? "" : "\n stage/WorldMap.stg", hudOk ? "" : "\n menu/WorldMap.mnu (or Frontend.txt)",
		       dataOk ? "" : "\n worldmap.txt");
		playlogNote("world map: missing data (stage %d, menu %d, worldmap.txt %d)", stageOk, hudOk, dataOk);
		freeAll(&st, stageOk);
		while (aptMainLoop()) {
			hidScanInput();
			if (hidKeysDown() & (KEY_B | KEY_START))
				return WORLDMAP_LEAVE;
			gspWaitForVBlank();
		}
		return WORLDMAP_QUIT;
	}
	audioInit();
	audioLoadBank("Menu");
	gPlaySoundHook = audioPlayName; // (AnimatedObject2d.ProcessAnimationMessages: the menus' animations' sounds too)
	audioLoadBank("SideMission"); // (the side mission menu's: only the map's)
	// Init: the waypoints and pieces linked; each waypoint locked, the vehicle's set
	updateLinks();
	for (int k = 0; k < M.wpCount; k++)
		resetWaypoint(&M.wp[k]);
	V.set = loadSet("anim/Menu/WorldMap/TurtleVan/TurtleVan.anm");
	if (V.set >= 0)
		animatorInit(&V.anim, &M.sets[V.set].data);
	V.visible = true;
	V.current = -1;
	V.lastPiece = -1;
	for (int i = 0; i < M.revealCount; i++) // (BasicAnimatedGameObject.Reset, not active: hidden)
		M.reveals[i].anim.visible = false;
	// PostReset: the camera's offset, Setup (SetupWorldMap, SetupReveals, SetupVehicle), the paths to reveal at their
	// start (the camera on their first anchor), the waypoints to reveal hidden; StateVehicle
	C.followMaxSpeed = 60;
	C.followAccel = 400;
	C.target = -1;
	H.panX = kCameraOffsetX;
	H.panY = kCameraOffsetY;
	H.lastInfo = -2;
	H.next = -1;
	H.autoDest = -1;
	H.sideWp = -1;
	setupSideMissionReveals();
	setupWorldMap();
	for (int i = 0; i < S.available.count; i++) // (their waypoints revealed with the others)
		M.wp[S.available.items[i]].state = JUST_UNLOCKED;
	setupReveals();
	setupVehicle();
	for (int i = 0; i < S.available.count; i++) // (their pictures in now, behind the black)
		showReveal(S.available.items[i], false);
	for (int i = 0; i < S.redeemable.count; i++)
		showReveal(S.redeemable.items[i], true);
	for (int i = S.pathHead; i < S.pathTail; i++) {
		Reveal* r = &M.reveals[S.paths[i]];
		if (r->anim.cycleOnLastFrame) {
			animatorSetFrame(&r->anim, 0);
			r->anim.paused = true;
		}
		const TanmFrame* f = r->set >= 0 ? &M.sets[r->set].data.frames[animatorFrame(&r->anim)] : NULL;
		r->camX = r->x + (f && f->anchorCount > 0 ? M.sets[r->set].data.anchors[f->anchorFirst].x : 0);
		r->camY = r->y + (f && f->anchorCount > 0 ? M.sets[r->set].data.anchors[f->anchorFirst].y : 0);
	}
	for (int i = 0; i < S.toReveal.count; i++)
		M.wp[S.toReveal.items[i]].active = false;
	if (S.totalPaths > 0)
		stackState(ST_REVEAL_PATHS);
	lairReset(); // (WorldMap.Init / Reset's)
	H.state = ST_VEHICLE; // (FSM.SetState)
	stateStep(ST_VEHICLE, STEP_CONSTRUCTOR, 0);
	H.changed = true;
	// (the camera's Reset: no follow offset until a state sets one (StateVehicle's tick, a reveal's); PostReset's
	// ForceReset: the first tick's UpdatePosition puts it in place. Placed now too for the frames the black hides.)
	C.followX = C.followY = 0;
	C.forceReset = true;
	camUpdate(0);
	C.forceReset = true;
	// (the stage's switch to it: its last update's audio tick and frame, the map loaded)
	frontendFinishSwitch(); // (a front end's: its audio tick)
	frontendFinishGameSwitch(top);
	// ContextManager.DoneLoading: StartContextFadeIn (WorldMap.ContextFadeIn: its music) and RequestFadeIn(0.3), from the
	// black the last context faded out to; loading (the animations' sounds off) until the fade's in
	contextFadeReset();
	contextFadeIn(0.3f);
	H.contextSkips = 2;
	H.contextFadingIn = true;
	gContextLoading = true;
	playMusic();
	H.result = WORLDMAP_QUIT;
	bool pictured = false; // (the bottom screen's picture: drawn once the map's first tick has put the camera in place)
	uint32_t coopFrame = 0; // (co-op: the frames ticked, alike on every 3DS)
	// (one player: the multiplayer dash over the map, its party story mode's at the story's difficulty)
	gMapDash = !gMapCoop && mapDashOpen(mapSave()->storyDifficulty);
	if (gMapCoop)
		gameCoopBegin(gMapCoop, gMapCoopSession);
	while (aptMainLoop()) {
		hidScanInput();
		u32 down = hidKeysDown(), held = hidKeysHeld();
		circlePosition cp;
		hidCircleRead(&cp);
		u32 rawDown = down;
		if (gMapDash && mapDashHasFocus()) { // (WorldMap.DisableInput: the dash has the input)
			down = held = 0;
			cp.dx = cp.dy = 0;
		}
		bool tick = true;
		if (gMapCoop) // (this 3DS's own Turtle Lair, on its own buttons: before the step, its buttons out of it from X)
			ownLairFrame(down);
		NetInput mine = { 0 }; // (co-op: this 3DS's player's, in step)
		u32 pickDown[NET_MAX_PLAYERS] = { 0 }; // (co-op: each player's buttons for its panel, picking its hero)
		if (gMapCoop) { // (the frame's buttons the host's, as every 3DS has them; none yet: the frame waits)
			NetInput in[NET_MAX_PLAYERS];
			int r = gameCoopStep(gMapCoop, in);
			if (r < 0) {
				H.result = WORLDMAP_COOP_END;
				break;
			}
			if (gameCoopLeft(gMapCoop)) { // (the other player's 3DS gone from the game: no step from here on)
				gGuestPopup = false;
				if (gMapLocal == 0) { // (the host's map goes on alone, as when the other leaves it)
					mapGoAlone();
				} else { // (the host gone: this player's own map, its own save's)
					H.result = WORLDMAP_COOP_END;
					break;
				}
				r = 0; // (this frame: none)
			}
			tick = r > 0;
			// (the other player's own exit popup, on its buttons: B opens it while its panel's picking its hero, B closes it,
			// A leaves the map and the party, the host's map going on alone; WorldMap's guest leaving: Disconnect. Its hero
			// picked, B drops it (its panel's StateReady: CancelCharacter, not in the side mission's state), picking again)
			u32 guest = tick ? in[1].down : 0;
			bool guestLeft = false;
			if (gGuestPopup && (guest & KEY_A))
				guestLeft = true;
			else if (gGuestPopup && (guest & KEY_B)) {
				gGuestPopup = false;
				if (gMapLocal == 1)
					mapHudPopup(false);
			} else if (!gGuestPopup && (guest & KEY_B) && !H.leaving && !(gameMapPicking(gMapCoop) >> 1 & 1)) {
				if (H.state != ST_SIDE_MISSION && gameMapUnpick(gMapCoop, 1) && gMapLocal == 1) {
					int hero, palette;
					gameMapPickNow(1, &hero, &palette);
					mapHudPanel(hero, palette, true);
				}
			} else if (!gGuestPopup && (guest & KEY_B) && !H.leaving) {
				gGuestPopup = true;
				if (gMapLocal == 1)
					mapHudPopup(true);
			}
			if (guestLeft) {
				gGuestPopup = false;
				gMapCoop = NULL; // (no step from here on: each 3DS on its own)
				if (gMapLocal == 1) {
					mapHudPopup(false);
					leaveMap(WORLDMAP_LEFT_PARTY);
					tick = false;
				} else
					mapGoAlone();
			}
			if (tick && !(gGuestPopup && gMapLocal == 1)) // (not under its own popup)
				mine = in[gMapLocal];
			for (int k = 0; tick && gMapCoop && k < NET_MAX_PLAYERS; k++) // (not the guest's under its exit popup)
				pickDown[k] = k == 1 && gGuestPopup ? 0 : in[k].down;
			down = tick ? in[0].down : 0;
			held = tick ? in[0].held : 0;
			cp.dx = tick ? in[0].cx : 0;
			cp.dy = tick ? in[0].cy : 0;
		}
		float ix, iy;
		mapDirection(held, cp.dx, cp.dy, &ix, &iy);
		gView.down = down;
		gView.held = held;
		gView.ix = ix;
		gView.iy = iy;
		if (gMapCoop) { // (this 3DS's own player's view: its camera)
			gView.down = mine.down;
			gView.held = mine.held;
			mapDirection(mine.held, mine.cx, mine.cy, &gView.ix, &gView.iy);
		}
		// ContextManager.Tick: its fade, its popup, then the map (not while it fades out to the next context). Scene2d.Tick:
		// the scene's objects, the HUD (WorldMap.Tick: its menu's tick first), then the camera's UpdatePosition
		if (tick && contextTick()) {
			popupTick(down);
			if (!H.leaving) {
				// (WorldMap.Tick's first: CharacterSelectionContainer.Tick, a player still picking its hero picking it, its
				// input off in the side mission's state, SetInputEnabled(false))
				for (int k = 0; gMapCoop && k < NET_MAX_PLAYERS; k++) {
					if (!(gameMapPicking(gMapCoop) >> k & 1))
						continue;
					int r = gameMapPickTick(gMapCoop, k, H.state == ST_SIDE_MISSION ? 0 : pickDown[k]);
					if (r && k == gMapLocal) {
						int hero, palette;
						gameMapPickNow(k, &hero, &palette);
						mapHudPanel(hero, palette, r == 1);
					}
				}
				for (int k = 0; k < M.wpCount; k++)
					tickWaypoint(&M.wp[k], FRAME_TIME);
				vehicleTick(FRAME_TIME);
				for (int i = 0; i < M.revealCount; i++)
					if (M.reveals[i].active)
						animatorTick(&M.reveals[i].anim, FRAME_TIME);
				stageUpdate(&st, FRAME_TIME);
				mapHudTick(FRAME_TIME);
				hudTick(FRAME_TIME, down, held, ix, iy);
				camUpdate(FRAME_TIME);
				if (!pictured) { // (the screen still all but black: the fade's first tick; the loading line kept till now)
					pictured = true;
					gMapStage = &st;
					mapBottomPicture();
				}
			}
		}
		if (gMapDash) { // (MultiplayerDash.Tick, after the map's: its input as the map's would be in StateVehicle)
			bool active = H.state == ST_VEHICLE && !H.leaving && fadedIn() && !H.contextFadingIn && H.contextSkips == 0;
			// (the party two: this 3DS's joined one, or another's joined its own; both to the party's character select)
			if (mapDashTick(rawDown, active) && !H.leaving)
				leaveMap(WORLDMAP_PARTY);
		}
		if (tick && gMapCoop && ++coopFrame % NET_PRINT_EVERY == 0) { // (the map's state in a number: compared)
			float f[] = { V.x, V.y, (float)V.current, (float)H.state, (float)H.stage, (float)H.leaving,
			               (float)gameMapPicking(gMapCoop) }; // (not the
			// camera: each 3DS's own, its player's pan)
			uint32_t h = 2166136261u;
			for (unsigned i = 0; i < sizeof(f); i++)
				h = (h ^ ((const uint8_t*)f)[i]) * 16777619u;
			gameCoopPrint(coopFrame, h);
		}
		audioTick(FRAME_TIME);
		draw(top, &st);
		if (H.leaving && fadedOut())
			break;
	}
	ownLairDrop();
	if (gMapDash) {
		mapDashClose(H.result == WORLDMAP_STAGE);
		gMapDash = false;
	}
	gContextLoading = false; // (the screens after it: not a context)
	if (H.leaving) // (its last frame the faded out one: the switch's last update, the next's load, left to that context)
		frontendGameSwitched();
	if (H.result == WORLDMAP_STAGE)
		*stage = H.stage;
	audioStopMusic(0);
	bottomPictureDone();
	gMapStage = NULL;
	freeAll(&st, true);
	audioExit();
	return H.result;
}
