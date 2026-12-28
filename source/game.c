// Play mode: a character fighting through a stage: the stage's scene (its enemies, camera blocks, spawners,
// breakables and projectiles, from the level file) with collision and the stage's camera path.
//
// The game's controls, laid out by button position like a standard controller (A bottom = jump,
// X left = attack, B right = dodge):
//   Circle Pad / D-pad  move (double-tap a side to sprint)
//   B                   jump (tap again quickly for a super jump)
//   Y                   attack (hold for a heavy swing; with jump for a rising kick)
//   A                   dodge (backflip; toward where you face, a round-off)
//   START               pause menu (the game's: options, move list, return to the title; its Debug item opens
//                       the debug menu: stage, character and difficulty choice, collision overlay, the bottom
//                       screen's stats, quit)
// (Special and taunt, the game's top face button and right shoulder, come with their moves.)
#include <3ds.h>
#include <citro2d.h>
#include <ctype.h>
#include <malloc.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#ifdef COOP_SELFTEST
#include <sys/stat.h>
#endif

#include "anim.h"
#include "audio.h"
#include "hud.h"
#include "titlecard.h"
#include "ending.h"
#include "credits.h"
#include "breakable.h"
#include "camblock.h"
#include "camera.h"
#include "completion.h"
#include "character_format.h"
#include "data.h"
#include "enemy.h"
#include "player.h"
#include "projectile.h"
#include "scene.h"
#include "settings.h"
#include "fx.h"
#include "particles.h"
#include "font.h"
#include "menu.h"
#include "playlog.h"
#include "pickup.h"
#include "minigame.h"
#include "exotic.h"
#include "cutscene.h"
#include "autoscroll.h"
#include "vehicle.h"
#include "spawner.h"
#include "spawncoord.h"
#include "hazard.h"
#include "statichazard.h"
#include "survival.h"
#include "trigger.h"
#include "pal.h"
#include "stage.h"
#include "roomexit.h"
#include "stageroom.h"
#include "achievements.h"
#include "lz11.h"
#include "challenge.h"
#include "frontend.h"
#include "howtoplay.h"
#include "save.h"
#include "snapshot.h"
#include "netlink.h"
#include "netxfer.h"
#include "party.h"
#include "viewers.h"
#include "worldmap.h"
#include "../include/level_format.h"
#ifdef INPUT_RECORDER
#include "recorder.h"
#endif
#include "testinput.h"

// GamePlayerInfo.SelectedPalette starts at 1 (row 0 is the editor's debug palette).
#define DEFAULT_PALETTE 1
// Each player's palette (GamePlayerInfo.SelectedPalette: its texture row, picked at the character select); P1's is the
// one player's (and the How To Play's and survival's players')
static int gPlayerPalettes[SCENE_MAX_PLAYERS] = { DEFAULT_PALETTE, DEFAULT_PALETTE };
#define gPlayerPalette gPlayerPalettes[0]
// The game's players (P1 first; local wireless co-op: one per 3DS, the same on every one of them)
static Player gPlayers[SCENE_MAX_PLAYERS];
#define gPlayer gPlayers[0]
// Each player still in the game (PlayerManager.Players): co-op's player whose 3DS has left it is out for the rest of it
static bool gInSession[SCENE_MAX_PLAYERS];
// GameInfo.ArcadePastScoreTotal / SurvivalPastScoreTotal: the scores of the players that have left the game
static int  gPastScoreTotal;
static int gPlayerCount = 1;
static GameCoop*   gCoop;            // (a local wireless co-op game's; NULL: one player on this 3DS)
// A player in the game whose hero isn't picked yet (GameCoop.picking: joined as it goes, CharacterSelectionPanel's game
// mode picking it): no character (GamePlayerInfo.GetActorTemplate empty: the spawner doesn't bring it in), score 0
static bool picking(int k) { return gCoop && (gCoop->picking >> k & 1u); } // (k: a PlayerID, 0 to SCENE_MAX_PLAYERS - 1)
// (co-op, the last level's endings starting: CutsceneContext.DisconnectOnStart, each 3DS's own game from there)
static bool        gCoopParting;
static const char* gSecondPlayerSet; // (co-op: P2's animation set, its sound bank loaded beside P1's)
// A player's palette: its own (a co-op game's players), else P1's
static int paletteOf(const Player* p)
{
	return p >= gPlayers && p < gPlayers + gPlayerCount ? gPlayerPalettes[p - gPlayers] : gPlayerPalette;
}
// GameInfo.DifficultySetting (picked at the main menu): 0 easy, 1 normal, 2 hard
static int gDifficulty = 1;
// GameInfo.GameMode: Story (a stage from the world map), else Arcade
static bool gStory;
// Story mode: the hero playing (its HeroInfo in the save: the player's score and power level are its)
// Story mode: each player's save (PlayerInfo.Save) and its hero (the character the player picked). One player: this 3DS's
// own save. Co-op: the other 3DS's player's is the copy of its save the party brought. The game changes every player's
// save alike (MainHUD's GetUniquePlayerSaves, ChallengeInfo's and the pickups' Scene2d.Players), so on both 3DSes the
// copies change as the real ones do; each 3DS writes only its own.
static SaveGame* gStorySaves[SCENE_MAX_PLAYERS];
static SaveHero* gStoryHeroes[SCENE_MAX_PLAYERS];
// Story mode: the stage's name (StageData.Name: "StageNN") and its challenges
static char       gStoryStage[16];
static Challenges gChallenges;

// SaveGame.IsSideMissionCameoFreed / IsSideMissionCollectiblePickedUp (by its GUID, in any stage's record)
static bool storyPickupInSave(const SaveGame* s, int kind, const uint8_t guid[16])
{
	for (int i = 0; i < s->levelCount; i++) {
		const SaveLevelInfo* l = &s->levels[i];
		if (kind == PICKUP_CAMEO_PICKUP ? saveHasGuid(l->cameos, l->cameoCount, (const SaveGuid*)guid)
		                                : saveHasGuid(l->collectibles, l->collectibleCount, (const SaveGuid*)guid))
			return true;
	}
	return false;
}

// (CameoPickup / SideMissionCollectible.Reset: not there once every player's save has it)
static bool storyPickupFound(int kind, const uint8_t guid[16])
{
	for (int k = 0; k < gPlayerCount; k++)
		if (!storyPickupInSave(gStorySaves[k], kind, guid))
			return false;
	return true;
}

// SaveGame.OnSideMissionCameoFreed / OnSideMissionCollectiblePickUp: in this stage's record (a collectible completing
// its type: its side mission redeemable), saved
static void storyPickupFind(int kind, const uint8_t guid[16])
{
	for (int k = 0; k < gPlayerCount; k++) { // (every player's save: ApplyPickupEffect's, CameoPickup's)
		SaveGame* s = gStorySaves[k];
		SaveLevelInfo* l = saveLevelInfoOrCreate(s, gStoryStage);
		if (!l)
			continue;
		if (kind == PICKUP_CAMEO_PICKUP)
			saveAddGuid(l->cameos, &l->cameoCount, (const SaveGuid*)guid);
		else if (saveAddGuid(l->collectibles, &l->collectibleCount, (const SaveGuid*)guid))
			worldMapCollectibleFound(s, guid);
	}
	worldMapUpdatePickupStat(kind == PICKUP_CAMEO_PICKUP); // (this 3DS's achievements)
	saveWriteLater();
}

// ChallengeInfo.CheckAlreadyCompleted: this stage's record has it
static bool storyChallengeSaved(const uint8_t guid[16])
{
	const SaveLevelInfo* l = saveLevelInfo(gStorySaves[0], gStoryStage); // (the host's, on every 3DS)
	return l && saveHasGuid(l->challenges, l->challengeCount, (const SaveGuid*)guid);
}

static Hud* gStoryHud; // (the HUD the challenges' popups go to)

// Message 30 (ChallengeUpdate): completed, it's saved; either way, the HUD's popup
static void storyChallengeUpdate(void* ctx, const Challenge* c, bool completed)
{
	(void)ctx;
	if (completed) { // (OnChallengeCompleted: every player's save)
		for (int k = 0; k < gPlayerCount; k++) {
			SaveLevelInfo* l = saveLevelInfoOrCreate(gStorySaves[k], gStoryStage);
			if (l)
				saveAddGuid(l->challenges, &l->challengeCount, (const SaveGuid*)c->data->id);
		}
		saveWriteLater();
	}
	hudChallengeUpdate(gStoryHud, completed, completed ? c->data->completed : c->data->failed);
}

// MainHUD on message 34 (PowerLevelUp): a popup for the reward and one for the unlock, the character's portrait
static void storyPowerLevelUps(Player* p, Hud* hud)
{
	for (int i = 0; i < p->powerLevelUps; i++) {
		int type = p->powerLevelUpTypes[i][0], bonus = p->powerLevelUpTypes[i][1];
		const char* desc = type == POWER_LEVEL_EXTRA_H_P ? gSettings.powerLevelUpHP
		                 : type == POWER_LEVEL_EXTRA_N_P ? gSettings.powerLevelUpNP
		                 : type == POWER_LEVEL_EXTRA_LIFE ? gSettings.powerLevelUpLife : NULL;
		if (desc)
			hudPowerLevelUp(hud, p->pf->internalName, paletteOf(p), desc, "");
		if (bonus == POWER_BONUS_SPECIAL_ATTACK_AIR)
			hudPowerLevelUp(hud, p->pf->internalName, paletteOf(p), gSettings.powerLevelUpAir, gSettings.powerLevelUpAirDesc);
		else if (bonus == POWER_BONUS_SPECIAL_ATTACK_DODGE)
			hudPowerLevelUp(hud, p->pf->internalName, paletteOf(p), gSettings.powerLevelUpDodge,
			                gSettings.powerLevelUpDodgeDesc);
		else if (bonus == POWER_BONUS_RADICAL_MODE)
			hudPowerLevelUp(hud, p->pf->internalName, paletteOf(p), gSettings.powerLevelUpRadical,
			                gSettings.powerLevelUpRadicalDesc);
	}
	SaveHero* hero = gStoryHeroes[p->playerId];
	if (p->powerLevelUps > 0 && hero) {
		hero->powerLevel = p->powerLevel;
		if (gStorySaves[p->playerId] == saveGet()) // (this 3DS's own player's: its achievements)
			statCatchUp(STAT_HEROES_MAXED_OUT, frontendHeroesMaxedOut(gSettings.powerLevelCount));
	}
	p->powerLevelUps = 0;
}

// The achievements and stats changed since the save was last written: written (in the background, as the engine's)
static void saveAchievements(void)
{
	if (achievementsTakeDirty())
		saveWriteLater();
}

// Stage.Uninit in arcade mode: RequestSave(StatsAchievementsSave), the save written whether anything changed or not.
// SaveSystem waits out a load: the next arcade stage's comes after its title card (the others' screens load at once).
static bool gArcadeSaveAfterLoad;

// Message 19 (CinematicDone): a character's ending (its name after the last "_") viewed, the endings' stat counting
// the heroes who've had theirs
static void cinematicDone(const char* path)
{
	const char* u = strrchr(path, '_');
	if (!u || u == path || !frontendIsCharacter(u + 1))
		return;
	SaveGame* s = saveGet();
	SaveHero* h = saveHero(s, u + 1);
	if (h)
		h->endingViewed = 1;
	int viewed = 0;
	for (int i = 0; i < s->heroCount; i++)
		viewed += s->heroes[i].endingViewed != 0;
	statCatchUp(STAT_ENDINGS_VIEWED, viewed);
	achievementsUpdateCompleteCast();
}

// The hero's score and power level kept in the save (HeroInfo's are the player's in the game: always the same)
static void storyKeepHero(const Player* p)
{
	SaveHero* hero = gStory ? gStoryHeroes[p->playerId] : NULL;
	if (!hero)
		return;
	hero->score = p->score;
	hero->powerLevel = p->powerLevel;
}

static void storyKeepHeroes(void)
{
	for (int k = 0; k < gPlayerCount; k++)
		storyKeepHero(&gPlayers[k]);
}

// MainHUD on message 74 in story mode: the stage's completion count up, its best time, saved (StageData.Name:
// "StageNN")
static void storyLevelCompleted(int stageNumber, float time)
{
	char name[16];
	snprintf(name, sizeof(name), "Stage%02d", stageNumber);
	for (int k = 0; k < gPlayerCount; k++) { // (GetUniquePlayerSaves: every player's)
		SaveLevelInfo* l = saveLevelInfoOrCreate(gStorySaves[k], name);
		if (!l)
			continue;
		l->completionCount++;
		if (l->bestTime == -1 || l->bestTime > time) // (SaveGame.INVALID_TIME)
			l->bestTime = time;
	}
	saveWriteLater();
}
// BasicAnimatedGameObject.ShaderPaletteIndex's default, for objects without their own.
#define OBJECT_PALETTE 1
// Effects and particles: AnimatedGameObject.Reset's CurrentAnimationTextureID (0).
#define FX_PALETTE 0
// The original runs a fixed 60 updates per second; so does this, one per 3DS frame.
#define FRAME_TIME (1.0f / 60.0f)
// The pause menu's on screen this many frames before the playtest log's written out (an SD card write can take long)
#define PAUSE_LOG_WRITE_FRAMES 10
#define VIEW_FOLLOW 10.0f  // how quickly the 3DS view slides within the camera frame
// How much of the player the 3DS view keeps visible when sliding within the frame.
#define VIEW_SIDE_ROOM 48
#define VIEW_HEAD_ROOM 72
#define VIEW_FEET_ROOM 12
// Global settings and the characters' class settings are the same in every level; stages without a level
// file of their own (not ported yet) take them from this one.
#define SETTINGS_LEVEL "level/Stage_01.lvl"

// ---- Input ----

// Face buttons for the game's player actions.
#define BUTTON_JUMP     KEY_B
#define BUTTON_ATTACK   KEY_Y
#define BUTTON_BACKFLIP KEY_A
#define BUTTON_SPECIAL  KEY_X // (the pad's top face button, as in the game)
// The shoulders as the game's pad has them (InputActions/Player: PlayerTaunt on the right bumper, PlayerCheerUpRevive on
// the left): R taunts, L cheers an ally up or, held, revives a downed one
#define BUTTON_TAUNT    KEY_R
#define BUTTON_CHEER_UP KEY_L

// The game reads the movement stick through FNA's circular dead zone, then counts each direction once
// its axis passes 0.5 (the player input actions' dead zone); "just pressed" is an axis passing it this
// frame. The Circle Pad stands in for the stick.
#define STICK_RANGE 156.0f
#define FNA_STICK_DEAD_ZONE (7849.0f / 32768.0f)
#define STICK_ACTION_DEAD_ZONE 0.5f

static float signf(float v) { return (float)((v > 0) - (v < 0)); }

static void stickFromCircle(int dx, int dy, float* x, float* y)
{
	float sx = dx / STICK_RANGE, sy = dy / STICK_RANGE;
	float len = sqrtf(sx * sx + sy * sy);
	if (len <= FNA_STICK_DEAD_ZONE) {
		*x = *y = 0;
		return;
	}
	float k = fminf((len - FNA_STICK_DEAD_ZONE) / (1 - FNA_STICK_DEAD_ZONE), 1) / len;
	*x = sx * k;
	*y = sy * k;
}

static void readStick(float* x, float* y)
{
	circlePosition cp;
	hidCircleRead(&cp);
	stickFromCircle(cp.dx, cp.dy, x, y);
}

// InputManagerBase.GetDirectionFromStick for one axis.
static float stickAxis(float v, float old, bool justPressed)
{
	const float t = STICK_ACTION_DEAD_ZONE;
	if (v < -t) {
		if (!justPressed || signf(v) != (old > -t ? 0 : signf(old)))
			return v;
	} else if (v > t && (!justPressed || signf(v) != (old < t ? 0 : signf(old)))) {
		return v;
	}
	return 0;
}

// A frame's input from its buttons (held, down) and circle pad (readStick's)
static PlayerInput inputFrom(u32 held, u32 down, float sx, float sy, float* oldStickX, float* oldStickY)
{
	PlayerInput in = { 0 };
	in.analogX = stickAxis(sx, *oldStickX, false);
	in.analogY = stickAxis(sy, *oldStickY, false);
	in.analogPressedX = stickAxis(sx, *oldStickX, true);
	in.analogPressedY = stickAxis(sy, *oldStickY, true);
	*oldStickX = sx;
	*oldStickY = sy;
	in.digitalX = ((held & KEY_DRIGHT) ? 1 : 0) - ((held & KEY_DLEFT) ? 1 : 0);
	in.digitalY = ((held & KEY_DUP) ? 1 : 0) - ((held & KEY_DDOWN) ? 1 : 0);
	in.digitalPressedX = ((down & KEY_DRIGHT) ? 1 : 0) - ((down & KEY_DLEFT) ? 1 : 0);
	in.digitalPressedY = ((down & KEY_DUP) ? 1 : 0) - ((down & KEY_DDOWN) ? 1 : 0);
	static const struct { u32 key; uint8_t button; } kButtons[] = {
		{ BUTTON_JUMP, PLAYER_BUTTON_JUMP }, { BUTTON_ATTACK, PLAYER_BUTTON_ATTACK }, { BUTTON_BACKFLIP, PLAYER_BUTTON_BACKFLIP },
		{ BUTTON_SPECIAL, PLAYER_BUTTON_SPECIAL }, { BUTTON_TAUNT, PLAYER_BUTTON_TAUNT },
		{ BUTTON_CHEER_UP, PLAYER_BUTTON_CHEER_UP },
	};
	for (size_t i = 0; i < sizeof(kButtons) / sizeof(kButtons[0]); i++) {
		if (held & kButtons[i].key)
			in.held |= kButtons[i].button;
		if (down & kButtons[i].key)
			in.pressed |= kButtons[i].button;
	}
	return in;
}

// ---- Animation sets ----

// Game logic needs only a set's data, loaded with the level. Drawing needs its sheets in the object's
// palette row: loaded the first time something is drawn with them (the level's pools reference many sets,
// mostly projectiles that never appear), except the enemies', loaded up front so fights don't stall.
#define MAX_DATA_SETS  160
#define MAX_SHEET_SETS 256

typedef struct {
	char    path[96];
	char    file[160]; // (where it was read from: setFilePath's)
	AnimSet set;
	bool    ok;
} DataSet;

typedef struct {
	const AnimSet* data;
	int            row;
	AnimSet        view;
	bool           ok;
} SheetSet;

static DataSet  gDataSets[MAX_DATA_SETS];
static int      gDataSetCount;
static SheetSet gSheetSets[MAX_SHEET_SETS];
static int      gSheetSetCount;
// (each view's set and row, apart from the views: sheetSet's lookups, every actor's every frame, read only these)
static struct {
	const AnimSet* data;
	int            row;
} gSheetKeys[MAX_SHEET_SETS];
static const AnimSet* gWarningData; // (the HUD's warning icon: warningScreenX)
static float          gViewX;       // (the 3DS view's left within the stage, this frame)
// A render priority offset as a Y offset on the actors' layer (GetRenderPriority: the priority step is 1 / the layer count,
// spread over half a playfield height: 2 * playfieldH * layers per unit; smaller priority, in front, is a bigger Y)
static float          gPriorityDY;
static const AnimSet* gReticleData, *gBlobData; // (ShadowRenderer's FX\FlyingPosition and FX\Proto_shadow)
static StageMask      gPuddleMask, gStatueMask; // (PuddleRendererObject's map, the Statue's shadow mask)
static const AnimSet* sheetSet(const AnimSet* data, int row);

// An animation's frame (absolute index) this long since it started, looping (an animator nobody ticks: drawing only)
static uint32_t animFrameAtTime(const AnimSet* set, const char* name, float t)
{
	int a = animFind(set, name);
	if (a < 0)
		a = 0;
	const TanmAnim* an = &set->anims[a];
	if (an->frameCount == 0)
		return an->firstFrame;
	float total = 0;
	for (uint32_t k = 0; k < an->frameCount; k++)
		total += set->frames[an->firstFrame + k].duration;
	if (total > 0)
		t = fmodf(t, total);
	for (uint32_t k = 0; k < an->frameCount; k++) {
		t -= set->frames[an->firstFrame + k].duration;
		if (t < 0)
			return an->firstFrame + k;
	}
	return an->firstFrame + an->frameCount - 1;
}

// ShadowRenderer's blob animator in place of the silhouette: Reticle ("Active", the hover board stage's level default
// type) or Blob ("Idle", 0.75 of its size from 20 above its floor)
static void actorShadowBlob(const Character* c, StageActor* a, bool reticle)
{
	const AnimSet* data = reticle ? gReticleData : gBlobData;
	const AnimSet* set = data ? sheetSet(data, FX_PALETTE) : NULL;
	if (!set)
		return;
	a->shadowBlobSet = set;
	a->shadowBlobFrame = animFrameAtTime(data, reticle ? "Active" : "Idle", c->shadowAnimTime);
	a->shadowReticle = reticle;
	a->shadowBlobScale = !reticle && c->obj.pos.z - fmaxf(a->floorHeight, 0) >= 20 ? 0.75f : 1;
}

// The level's own copies of shared sets it draws only a few animations of (tools/pack_level_subsets.py: the same set,
// its animations' sheets first): anim/level/<Stage_NN>/sets.txt lists the sets, each read from
// anim/level/<Stage_NN>/<the set's path under anim/> in its place
static char  gLevelCopies[16]; // (the level's file's name, Stage_NN; "" when none)
static char* gLevelCopyList;   // (its sets.txt)

static void setLevelCopies(const char* levelPath)
{
	free(gLevelCopyList);
	gLevelCopyList = NULL;
	gLevelCopies[0] = 0;
	const char* name = strrchr(levelPath, '/');
	const char* dot = strrchr(levelPath, '.');
	if (!name || !dot || dot <= name + 1 || dot - name - 1 >= (int)sizeof(gLevelCopies))
		return;
	snprintf(gLevelCopies, sizeof(gLevelCopies), "%.*s", (int)(dot - name - 1), name + 1);
	char rel[64];
	snprintf(rel, sizeof(rel), "anim/level/%s/sets.txt", gLevelCopies);
	size_t size;
	char* text = dataReadFile(rel, &size);
	if (text) {
		char* t = realloc(text, size + 1);
		if (t) {
			t[size] = 0;
			gLevelCopyList = t;
		} else
			free(text);
	}
}

// Where a set is read from: the level's copy of it, if it has one
static void setFilePath(const char* path, char* out, size_t size)
{
	size_t n = strlen(path);
	for (const char* s = gLevelCopyList; s && *s;) {
		const char* end = strchr(s, '\n');
		size_t len = end ? (size_t)(end - s) : strlen(s);
		if (len == n && !strncmp(s, path, n) && !strncmp(path, "anim/", 5)) {
			snprintf(out, size, "anim/level/%s/%s", gLevelCopies, path + 5);
			return;
		}
		s = end ? end + 1 : s + len;
	}
	snprintf(out, size, "%s", path);
}

static const AnimSet* dataSet(const char* path)
{
	int slot = -1; // (a slot freeSets emptied, else a new one: the sets it kept stay where they are)
	for (int i = 0; i < gDataSetCount; i++) {
		if (!strcmp(gDataSets[i].path, path))
			return gDataSets[i].ok ? &gDataSets[i].set : NULL;
		if (slot < 0 && !gDataSets[i].path[0])
			slot = i;
	}
	if (slot < 0 && gDataSetCount >= MAX_DATA_SETS)
		return NULL;
	DataSet* d = &gDataSets[slot >= 0 ? slot : gDataSetCount++];
	snprintf(d->path, sizeof(d->path), "%s", path);
	setFilePath(path, d->file, sizeof(d->file));
	size_t size;
	void* blob = dataReadFile(d->file, &size);
	d->ok = blob && animDataParse(&d->set, blob, size); // (a failed parse frees the blob)
	if (d->ok) { // (the snapshot's: pointers to the set and into its file are the joining 3DS's own copy's)
		char key[112];
		snprintf(key, sizeof(key), "set %s", path);
		snapAsset(key, &d->set, sizeof(d->set));
		snprintf(key, sizeof(key), "file %s", path);
		snapAsset(key, d->set.blob, size);
	}
	return d->ok ? &d->set : NULL;
}

// (sheetSet's answers, remembered: a set and row find the same view until the table's emptied, freeSets)
#define SHEET_MEMO 64
static struct {
	const AnimSet* data;
	int            row, index;
} gSheetMemo[SHEET_MEMO];

static int sheetSetFind(const AnimSet* data, int row)
{
	for (int i = 0; i < gSheetSetCount; i++)
		if (gSheetKeys[i].data == data && gSheetKeys[i].row == row)
			return i;
	// (a set without palette rows looks the same in every row: the one view of it, whichever row asked first)
	if (!data->hdr->paletteRows)
		for (int i = 0; i < gSheetSetCount; i++)
			if (gSheetKeys[i].data == data)
				return i;
	return -1;
}

static const AnimSet* sheetSet(const AnimSet* data, int row)
{
	if (!data)
		return NULL;
	unsigned slot = (unsigned)(((uintptr_t)data >> 4) ^ (uintptr_t)row * 7) % SHEET_MEMO;
	int i = gSheetMemo[slot].data == data && gSheetMemo[slot].row == row ? gSheetMemo[slot].index : sheetSetFind(data, row);
	if (i >= 0) {
		gSheetMemo[slot].data = data;
		gSheetMemo[slot].row = row;
		gSheetMemo[slot].index = i;
		return gSheetSets[i].ok ? &gSheetSets[i].view : NULL;
	}
	int at = -1; // (a slot freeSets emptied, else a new one)
	for (int k = 0; k < gSheetSetCount && at < 0; k++)
		if (!gSheetKeys[k].data)
			at = k;
	if (at < 0 && gSheetSetCount >= MAX_SHEET_SETS)
		return NULL;
	if (at < 0)
		at = gSheetSetCount++;
	gSheetKeys[at].data = data;
	gSheetKeys[at].row = row;
	SheetSet* v = &gSheetSets[at];
	v->data = data;
	v->row = row;
	// (another of its rows already has its sheets: the same index sheets, drawn through this row's palette)
	const AnimSet* owner = NULL;
	for (int k = 0; k < gSheetSetCount && !owner; k++)
		if (k != at && gSheetSets[k].data == data && gSheetSets[k].ok && !gSheetSets[k].view.sharesSheets)
			owner = &gSheetSets[k].view;
	v->ok = animLoadSheetsShared(&v->view, data, row, owner);
	return v->ok ? &v->view : NULL;
}

// The playtest log's memory report at a stage's start: graphics memory free, the tables' use, and the sets holding the
// most
static void playlogMemoryReport(void)
{
	playlogNote("%s", palSummary());
	size_t bytes[MAX_SHEET_SETS];
	size_t total = 0;
	for (int i = 0; i < gSheetSetCount; i++) {
		bytes[i] = 0;
		const AnimSet* v = &gSheetSets[i].view;
		if (!gSheetSets[i].ok || v->sharesSheets || !v->sheets)
			continue;
		for (int k = 0; k < v->hdr->sheetCount; k++)
			if (!v->sheetState || v->sheetState[k] == 1)
				bytes[i] += ((const C3D_Tex*)v->sheets)[k].size;
		total += bytes[i];
	}
	playlogNote("memory: %.1f MB graphics memory free, %.1f MB video memory; %d/%d sets, %d/%d data sets; the sets' "
	            "sheets %.1f MB", linearSpaceFree() / 1048576.0f, vramSpaceFree() / 1048576.0f, gSheetSetCount,
	            MAX_SHEET_SETS, gDataSetCount, MAX_DATA_SETS, total / 1048576.0f);
	const char* names[MAX_SHEET_SETS];
	for (int i = 0; i < gSheetSetCount; i++) {
		names[i] = "?";
		for (int d = 0; d < gDataSetCount; d++)
			if (gSheetSets[i].data == &gDataSets[d].set)
				names[i] = gDataSets[d].path;
	}
	// (the biggest)
	bool shown[MAX_SHEET_SETS] = { false };
	for (int n = 0; n < 12; n++) {
		int best = -1;
		for (int i = 0; i < gSheetSetCount; i++)
			if (!shown[i] && bytes[i] && (best < 0 || bytes[i] > bytes[best]))
				best = i;
		if (best < 0)
			break;
		shown[best] = true;
		playlogNote("memory: %.1f MB %s row %d", bytes[best] / 1048576.0f, names[best], gSheetSets[best].row);
	}
}

// Out of memory for a sheet: frees the effects' sheet drawn longest ago (not this frame or the last). Effects
// come and go; characters' and the stage's sheets stay.
static bool evictEffectSheet(void)
{
	uint32_t now = animFrameStamp(), best = UINT32_MAX;
	AnimSet* bestSet = NULL;
	int bestSheet = -1;
	for (int i = 0; i < gSheetSetCount; i++) {
		AnimSet* v = &gSheetSets[i].view;
		if (!gSheetSets[i].ok || gSheetSets[i].row != FX_PALETTE || !v->sheetState || v->sharesSheets)
			continue;
		for (int k = 0; k < v->hdr->sheetCount; k++)
			if (v->sheetState[k] == 1 && v->sheetUsed[k] + 1 < now && v->sheetUsed[k] < best) {
				best = v->sheetUsed[k];
				bestSet = v;
				bestSheet = k;
			}
	}
	if (!bestSet)
		return false;
	playlogNote("memory: EVICTED %s row %d", animString(bestSet, bestSet->sheetNames[bestSheet]), bestSet->paletteRow);
	C3D_TexDelete(&((C3D_Tex*)bestSet->sheets)[bestSheet]);
	memset(&((C3D_Tex*)bestSet->sheets)[bestSheet], 0, sizeof(C3D_Tex));
	bestSet->sheetState[bestSheet] = 0;
	return true;
}

// The stage's lender (stageSetAnimSetLender): a stage's animated pieces drawn from the level's view of the same set
// (the stage's own copy is a trimmed copy of it, stage/.../<stage>_decor/<set>.anm of anim/<set>.anm) when the level
// holds that set in that palette row (or it has no palette rows: one view for them all). The pieces are the same
// animations, frame for frame; the BG sets of Stages 10 and 12, both the stage's and the level's objects', were
// two copies (8 and 12 MB).
static bool lendStageSet(const char* path, int palette, AnimSet* out)
{
	const char* rest = strstr(path, "_decor/");
	if (!rest)
		return false;
	char full[160];
	snprintf(full, sizeof(full), "anim/%s", rest + 7);
	for (int d = 0; d < gDataSetCount; d++) {
		if (!gDataSets[d].ok || strcmp(gDataSets[d].path, full) != 0)
			continue;
		const AnimSet* data = &gDataSets[d].set;
		for (int i = 0; i < gSheetSetCount; i++) // (as sheetSet finds a view: by the row asked for)
			if (gSheetSets[i].data == data && gSheetSets[i].ok && (!data->hdr->paletteRows || gSheetSets[i].row == palette)) {
				*out = gSheetSets[i].view;
				return true;
			}
		return false;
	}
	return false;
}

// Loads a set's sheets up front: all of them, or (anims non-NULL) those of the named animations.
static void preloadSheets(const AnimSet* data, int row, const char* const* anims, int animCount)
{
	AnimSet* v = (AnimSet*)sheetSet(data, row);
	if (!v)
		return;
	if (!anims) {
		// (all but the animations packed apart, if it has any: rarely played, they load if they ever are)
		bool apart = false;
		for (int i = 0; i < v->hdr->animCount && !apart; i++)
			apart = v->anims[i].flags & TANM_ANIM_APART;
		if (!apart) {
			animLoadAllSheets(v);
			return;
		}
		for (int i = 0; i < v->hdr->animCount; i++)
			if (!(v->anims[i].flags & TANM_ANIM_APART))
				animLoadAnimSheets(v, i);
		return;
	}
	for (int i = 0; i < animCount; i++)
		animLoadAnimSheets(v, animFind(v, anims[i]));
}

static void preloadAllSheets(const AnimSet* data, int row) { preloadSheets(data, row, NULL, 0); }

// A playable character's animation of a move not played here: Radical Mode outside story mode, and the co-op ones
// (reviving, the team attacks). tools/pack_anims.py's UNPORTED_PLAYER_ANIMS packs them on sheets of their own; the
// preload leaves them out (drawn some day, they'd load then).
static bool unportedPlayerAnim(const char* name)
{
	static const char* const kPrefixes[] = { "radicalmode", "revive", "sandwichattack", "tubularspin", "homerunswing" };
	for (unsigned i = gStory ? 1 : 0; i < sizeof(kPrefixes) / sizeof(kPrefixes[0]); i++)
		if (!strncasecmp(name, kPrefixes[i], strlen(kPrefixes[i])))
			return true;
	return false;
}

// A playable character's set, all but those animations' sheets
static void preloadPlayerSheets(const AnimSet* data, int row)
{
	if (!data)
		return;
	const char** names = malloc(sizeof(char*) * (data->hdr->animCount ? data->hdr->animCount : 1));
	if (!names) {
		preloadSheets(data, row, NULL, 0);
		return;
	}
	int n = 0;
	for (int i = 0; i < data->hdr->animCount; i++) {
		const char* name = animString(data, data->anims[i].name);
		if (!unportedPlayerAnim(name))
			names[n++] = name;
	}
	preloadSheets(data, row, names, n);
	free(names);
}

// Whether the level file names that set ("anim/....anm", one of its fields)
#define LEVEL_MAX_NAMES 512
static int levelSetNames(const uint8_t* blob, size_t size, const char** names)
{
	int n = 0;
	for (size_t i = 0; blob && i + 5 < size && n < LEVEL_MAX_NAMES; i++)
		if (blob[i] == 'a' && (i == 0 || blob[i - 1] == 0) && !memcmp(blob + i, "anim/", 5) &&
		    memchr(blob + i, 0, size - i)) {
			names[n++] = (const char*)blob + i;
			i += strlen((const char*)blob + i);
		}
	return n;
}

// The sets and their sheets freed; with the next level's file (setLevelCopies already its), those it names too (read
// from the same file: not one of either level's own copies), the player's set (`player`) and the HUD's kept, not
// read again
static void freeSets(const void* nextLevel, size_t nextSize, const char* player)
{
	static bool keep[MAX_DATA_SETS];
	static const char* names[LEVEL_MAX_NAMES];
	int nameCount = nextLevel ? levelSetNames(nextLevel, nextSize, names) : 0;
	for (int i = 0; i < gDataSetCount; i++) {
		DataSet* d = &gDataSets[i];
		keep[i] = false;
		if (!nextLevel || !d->ok)
			continue;
		char file[160];
		setFilePath(d->path, file, sizeof(file));
		bool named = (player && !strcmp(d->path, player)) || !strncmp(d->path, "anim/HUD/", 9);
		for (int k = 0; k < nameCount && !named; k++)
			named = !strcmp(names[k], d->path);
		keep[i] = named && !strcmp(file, d->file);
	}
	for (int i = 0; i < gSheetSetCount; i++) {
		int d = -1;
		for (int k = 0; k < gDataSetCount && d < 0; k++)
			if (gSheetKeys[i].data == &gDataSets[k].set)
				d = k;
		if (d >= 0 && keep[d])
			continue;
		if (gSheetSets[i].ok)
			animFreeSheets(&gSheetSets[i].view);
		memset(&gSheetSets[i], 0, sizeof(gSheetSets[i]));
		gSheetKeys[i].data = NULL;
	}
	for (int i = 0; i < gDataSetCount; i++)
		if (!keep[i]) {
			if (gDataSets[i].ok) {
				snapAssetForget(gDataSets[i].set.blob);
				snapAssetForget(&gDataSets[i].set);
				animDataFree(&gDataSets[i].set);
			}
			memset(&gDataSets[i], 0, sizeof(gDataSets[i]));
		}
	while (gSheetSetCount > 0 && !gSheetKeys[gSheetSetCount - 1].data)
		gSheetSetCount--;
	while (gDataSetCount > 0 && !gDataSets[gDataSetCount - 1].path[0])
		gDataSetCount--;
	memset(gSheetMemo, 0, sizeof(gSheetMemo));
}

// A set's sheets, every row's, freed; its data kept (the game's objects point into it). Drawn again, they're loaded again.
// (How many rows' views went.)
static int freeSetSheets(const AnimSet* data)
{
	int n = 0;
	for (int i = 0; data && i < gSheetSetCount; i++) {
		if (gSheetKeys[i].data != data)
			continue;
		if (gSheetSets[i].ok)
			animFreeSheets(&gSheetSets[i].view);
		memset(&gSheetSets[i], 0, sizeof(gSheetSets[i]));
		gSheetKeys[i].data = NULL;
		n++;
	}
	while (gSheetSetCount > 0 && !gSheetKeys[gSheetSetCount - 1].data)
		gSheetSetCount--;
	if (n)
		memset(gSheetMemo, 0, sizeof(gSheetMemo));
	return n;
}

// ---- Level ----

// Stage.Init's rooms: one scene each (most stages have one), with its own camera, stage and playfield.
#define LEVEL_MAX_ROOMS 4

typedef struct {
	void*                blob;        // the level file
	const LvlHeader*     lh;
	const LvlPlayerClass* classes;
	LevelGroups          groups;
	Enemy*               enemies;
	Projectile*          projectiles;
	Breakable*           breakables;
	AnimatedSpawner*     spawners;
	CamBlock*            blocks;
	WaveProxy*           proxies;
	Bumper*              bumpers;
	Trigger3D*           triggers;
	FX*                  fxs;
	ParticleFX*          particleFXs;
	BasicAnim*           basicAnims;
	TextureObject*       textures;        // the TextureGameObjects with a triggered fade
	Pickup*              pickups;
	BalloonCoordinator*  balloonCoords;
	LeatherheadTrap*     traps;           // Leatherhead's arena (indexed by LvlExotic)
	FrogCoaster*         coasters;
	VacuumPortal*        portals;
	MouserFactory*       factories;
	FireLinkParticle*    fireLinks;
	SpawnCoordinator*    coordinators;
	Hazard*              hazards;
	StaticHazard*        staticHazards;   // the fourth stage's monkeys
	BaxterLaser**        baxterLasers;    // (by static hazard: Baxter's cannons, a Character each)
	uint32_t             staticHazardCount;
	AutoScroll*          autoScrolls;     // the autoscroll stages' scroll, camera block sequencer, arrangements, rides
	Sequencer*           sequencers;
	Arrangement*         arrangements;
	VehicleSpawner*      vehicleSpawners;
	const char**         basicLayers;  // each BasicAnim's render priority, once linked to its stage anim (else NULL)
	const char**         fxLayers;     // each FX's render priority (NULL: the default one), one pointer per name
	int*                 basicRows;    // ...and its palette row
	uint8_t*             basicVariants; // ...and its texture variant (its CurrentPalette's, a multi-texture set's)
	CutscenePlayer*      cutscenePlayers;
	RoomExit*            roomExits;
	CutsceneLibrary      cutsceneLib;
	const AnimSet**      patternSets;
	ParticleLibrary      particles;
	CameraObject         camObjs[LEVEL_MAX_ROOMS]; // each room's BeatEmUpCamera
	int                  roomCount, roomFirst[LEVEL_MAX_ROOMS], roomObjects[LEVEL_MAX_ROOMS];
	SceneObject**        grown;        // the projectiles and effects made when their pools ran out
	int                  grownCount;
	SurvivalPortal*      survivalPortals; // (a survival dimension's: its reward and dimension portals)
	bool                 linearObjects;   // (a survival dimension's enemies and projectiles: in the linear heap)
} Level;
static Level gLevel;
// The How To Play (its HUD running its level's sequences: levelLoad adds them to the scene as the level has them)
static HowToPlay gHtp;

// calloc in the linear heap (freed with linearFree)
static void* linearCalloc(size_t n, size_t size)
{
	void* p = linearAlloc(n * size);
	if (p)
		memset(p, 0, n * size);
	return p;
}

// A level file, in linear memory (freed with linearFree): at 2+ MB it was the heap's biggest block, and a heap broken up
// by the stages before could fail to hold it in one piece (the stage then played with no level). NULL if it can't be
// read; *exists: whether the file's there.
static size_t gReadLevelSize; // (the last readLevel's file size)
static void* readLevel(const char* path, bool* exists)
{
	size_t size;
	LvlHeader* lh = dataReadFileLinear(path, &size);
	if (exists)
		*exists = size > 0;
	// (tools/pack_level.py's are LZ11, a tenth of the size: decoded into a block of their own)
	size_t head, full = lh ? lz11Size((const uint8_t*)lh, size, &head) : 0;
	if (full) {
		void* d = linearAlloc(full);
		bool ok = d && lz11Decode((const uint8_t*)lh + head, size - head, d, full);
		linearFree(lh);
		if (!ok && d)
			linearFree(d);
		lh = ok ? d : NULL;
		size = ok ? full : 0;
	}
	gReadLevelSize = size;
	if (lh && (size < sizeof(*lh) || lh->magic != LVL_MAGIC || lh->version != LVL_VERSION)) {
		linearFree(lh);
		lh = NULL;
	}
	if (lh) {
		char key[112];
		snprintf(key, sizeof(key), "level %s", path);
		snapAsset(key, lh, size);
	}
	return lh;
}

static void levelFree(Level* L)
{
	if (L->enemies)
		for (uint32_t i = 0; i < L->lh->enemyCount; i++) {
			SNAP_FREE(L->enemies[i].c.hits);
			enemyFreeBoss(&L->enemies[i]);
		}
	if (L->projectiles)
		for (uint32_t i = 0; i < L->lh->projectileCount; i++) {
			SNAP_FREE(L->projectiles[i].c.hits);
			projectileFree(&L->projectiles[i]);
		}
	if (L->breakables)
		for (uint32_t i = 0; i < L->lh->breakableCount; i++)
			SNAP_FREE(L->breakables[i].c.hits);
	if (L->linearObjects) {
		SNAP_UNTRACK(L->enemies);
		SNAP_UNTRACK(L->projectiles);
		if (L->enemies)
			linearFree(L->enemies);
		if (L->projectiles)
			linearFree(L->projectiles);
	} else {
		SNAP_FREE(L->enemies);
		SNAP_FREE(L->projectiles);
	}
	SNAP_FREE(L->breakables);
	SNAP_FREE(L->spawners);
	SNAP_FREE(L->blocks);
	SNAP_FREE(L->proxies);
	SNAP_FREE(L->bumpers);
	SNAP_FREE(L->triggers);
	if (L->particleFXs)
		for (uint32_t i = 0; i < L->lh->particleFXCount; i++)
			particleFXFree(&L->particleFXs[i]);
	SNAP_FREE(L->fxs);
	SNAP_FREE(L->survivalPortals);
	SNAP_FREE(L->particleFXs);
	SNAP_FREE(L->basicAnims);
	SNAP_FREE(L->textures);
	SNAP_FREE(L->pickups);
	SNAP_FREE(L->balloonCoords);
	SNAP_FREE(L->traps);
	SNAP_FREE(L->coasters);
	SNAP_FREE(L->portals);
	SNAP_FREE(L->factories);
	SNAP_FREE(L->fireLinks);
	SNAP_FREE(L->coordinators);
	SNAP_FREE(L->hazards);
	SNAP_FREE(L->staticHazards);
	if (L->baxterLasers)
		for (uint32_t i = 0; i < L->staticHazardCount; i++)
			SNAP_FREE(L->baxterLasers[i]);
	SNAP_FREE(L->baxterLasers);
	SNAP_FREE(L->autoScrolls);
	SNAP_FREE(L->sequencers);
	SNAP_FREE(L->arrangements);
	SNAP_FREE(L->vehicleSpawners);
	SNAP_FREE(L->basicLayers);
	SNAP_FREE(L->fxLayers);
	SNAP_FREE(L->basicRows);
	SNAP_FREE(L->basicVariants);
	if (L->cutscenePlayers)
		for (uint32_t i = 0; i < L->lh->cutscenePlayerCount; i++)
			cutscenePlayerFree(&L->cutscenePlayers[i]);
	SNAP_FREE(L->cutscenePlayers);
	SNAP_FREE(L->roomExits);
	for (int i = 0; i < L->grownCount; i++) {
		SceneObject* o = L->grown[i];
		SNAP_FREE((void*)o->name);
		if (o->kind == OBJ_PROJECTILE) {
			SNAP_FREE(((Projectile*)o)->c.hits);
			projectileFree((Projectile*)o);
		} else if (o->kind == OBJ_ENEMY) {
			SNAP_FREE(((Enemy*)o)->c.hits);
			enemyFreeBoss((Enemy*)o);
		} else if (o->kind == OBJ_PARTICLEFX) {
			particleFXFree((ParticleFX*)o);
		}
		SNAP_FREE(o);
	}
	SNAP_FREE(L->grown);
	SNAP_FREE((void*)L->patternSets);
	if (L->blob) {
		snapAssetForget(L->blob);
		linearFree(L->blob); // (readLevel's)
	}
	memset(L, 0, sizeof(*L));
}

// GameObjectPoolManager.AddPoolInternal for a pool that's run out: new copies of its first object, named on from
// the pool's last (POOLED_<name>_<index>). (Projectiles, effects and particle effects: the pools seen running out;
// enemies too in co-op, more spawned than one player's pool has: Mother Mouser's mousers. A copy shares the first
// object's sets, whose sheets the level load preloaded.)
static int growPool(Scene* s, int pool, SceneObject** out, int count, void* ctx)
{
	Level* L = ctx;
	const uint8_t* lvl = L->blob;
	const LvlPool* pd = (const LvlPool*)(lvl + L->lh->poolsOffset) + pool;
	const LvlObject* t = (const LvlObject*)(lvl + L->lh->objectsOffset) + pd->firstObject;
	if (t->kind != LVL_OBJ_PROJECTILE && t->kind != LVL_OBJ_FX && t->kind != LVL_OBJ_PARTICLEFX &&
	    t->kind != LVL_OBJ_ENEMY)
		return 0;
	const AnimSet* set = NULL;
	const LvlEnemy* ed = NULL;
	const LvlBoss* bd = NULL;
	const AnimSet* equip = NULL;   // (an enemy's weapons)
	const AnimSet* shield = NULL;  // (its EnforcerShield)
	const AnimSet* overlay = NULL; // (a boss's: Bebop's blast charging, Baxter's shield, ...)
	const AnimSet* krang = NULL;   // (the Statue of Tyranny's Krang and antenna)
	const AnimSet* antenna = NULL;
	if (t->kind == LVL_OBJ_PROJECTILE)
		set = dataSet(((const LvlProjectile*)(lvl + L->lh->projectilesOffset) + t->data)->animSet);
	else if (t->kind == LVL_OBJ_FX)
		set = dataSet(((const LvlFX*)(lvl + L->lh->fxOffset) + t->data)->animSet);
	else if (t->kind == LVL_OBJ_ENEMY) { // (as levelLoad sets them up)
		ed = (const LvlEnemy*)(lvl + L->lh->enemiesOffset) + t->data;
		set = dataSet(ed->e.animSet);
		if (ed->e.equipmentAnimSet[0] && !(equip = dataSet(ed->e.equipmentAnimSet)))
			return 0;
		if (ed->e.shieldAnimSet[0])
			shield = dataSet(ed->e.shieldAnimSet);
		if (ed->e.boss >= 0 && (uint32_t)ed->e.boss < L->lh->bossCount) {
			bd = (const LvlBoss*)(lvl + L->lh->bossesOffset) + ed->e.boss;
			const char* path = bd->blastFXAnimSet[0] ? bd->blastFXAnimSet : bd->bxShieldAnimSet[0] ? bd->bxShieldAnimSet : bd->stSpecialFXAnimSet[0] ? bd->stSpecialFXAnimSet : bd->cdPOVAnimSet;
			overlay = path[0] ? dataSet(path) : NULL;
			krang = bd->stKrangAnimSet[0] ? dataSet(bd->stKrangAnimSet) : NULL;
			antenna = bd->stAntennaAnimSet[0] ? dataSet(bd->stAntennaAnimSet) : NULL;
		}
	}
	SceneObject** grown = SNAP_REALLOC(L->grown, L->grownCount + count, SceneObject*);
	if ((t->kind != LVL_OBJ_PARTICLEFX && !set) || !grown)
		return 0;
	L->grown = grown;
	size_t base = strlen(t->name);
	const char* us = strrchr(t->name, '_');
	if (us)
		base = (size_t)(us - t->name);
	int made = 0;
	for (; made < count; made++) {
		SceneObject* o = NULL;
		char* name = SNAP_CALLOC(base + 8, char);
		if (t->kind == LVL_OBJ_PROJECTILE) {
			Projectile* p = SCENE_OBJECTS_ALLOC(1, Projectile);
			if (p && name) {
				projectileInit(p, (const LvlProjectile*)(lvl + L->lh->projectilesOffset) + t->data, t, set, s->attacks,
				               &L->particles, s);
				o = &p->c.obj;
			} else {
				SNAP_FREE(p);
			}
		} else if (t->kind == LVL_OBJ_ENEMY) {
			Enemy* en = SCENE_OBJECTS_ALLOC(1, Enemy);
			if (en && name) {
				enemyInit(en, ed, t, set, equip, (const LvlEquipPair*)(lvl + L->lh->equipPairsOffset), s->attacks, s);
				if (shield)
					enemyInitShield(en, shield);
				if (bd) {
					enemyInitBoss(en, bd, overlay, s->attacks);
					if (krang || antenna)
						enemyStatueSetLayers(en, krang, antenna);
				}
				o = &en->c.obj;
			} else {
				SNAP_FREE(en);
			}
		} else if (t->kind == LVL_OBJ_FX) {
			FX* fx = SNAP_CALLOC(1, FX);
			if (fx && name) {
				fxInit(fx, (const LvlFX*)(lvl + L->lh->fxOffset) + t->data, t, set, s);
				o = &fx->obj;
			} else {
				SNAP_FREE(fx);
			}
		} else {
			ParticleFX* pfx = SNAP_CALLOC(1, ParticleFX);
			if (pfx && name) {
				particleFXInit(pfx, (const LvlParticleFX*)(lvl + L->lh->particleFXOffset) + t->data, t, &L->particles, s);
				o = &pfx->obj;
			} else {
				SNAP_FREE(pfx);
			}
		}
		if (!o) {
			SNAP_FREE(name);
			break;
		}
		snprintf(name, base + 8, "%.*s_%03d", (int)base, t->name, s->pools[pool].count + made);
		o->name = name;
		L->grown[L->grownCount++] = o;
		out[made] = o;
	}
	return made;
}

// Level objects not ported yet that still take part in waves (ICameraBlockWaveObject).
static bool isWaveObjectType(const char* type)
{
	return !strcmp(type, "CutscenePlayer") || !strcmp(type, "AnimatedSpawner") || !strcmp(type, "Breakable") ||
	       !strcmp(type, "Throwable");
}

static const LvlPlayerClass* levelPlayerClass(const Level* L, const char* name)
{
	for (uint32_t k = 0; L->lh && k < L->lh->playerClassCount; k++)
		if (!strcmp(L->classes[k].name, name))
			return &L->classes[k];
	return NULL;
}

// A particle pattern's sheets: those of the animations its particles play (particles.c: the start one if it has
// one, the idle one, the end one if it has one; the first for a name the set doesn't have)
static void preloadPatternSheets(const Level* L, uint32_t pattern)
{
	AnimSet* v = (AnimSet*)sheetSet(L->patternSets[pattern], FX_PALETTE);
	if (!v)
		return;
	const LvlParticlePattern* pp = &L->particles.particlePatterns[pattern];
	const char* names[3];
	int n = 0;
	if (pp->startAnimationEnabled)
		names[n++] = pp->startAnimation;
	names[n++] = pp->idleAnimation;
	if (pp->endAnimationEnabled && pp->idleAnimationLoopCount > 0)
		names[n++] = pp->endAnimation;
	for (int i = 0; i < n; i++) {
		int a = names[i][0] ? animFind(v, names[i]) : -1;
		animLoadAnimSheets(v, a < 0 ? 0 : a);
	}
}

// Loads the sheets of a pool's effect up front (an FX's animation set, or only the named animations of it; or a
// ParticleFX's particles').
static void preloadFXAnims(const Level* L, Scene* s, const char* path, const char* const* anims, int animCount)
{
	int pool = scenePoolIndex(s, path);
	if (pool < 0 || s->pools[pool].count == 0)
		return;
	const SceneObject* o = s->pools[pool].objects[0];
	if (o->kind == OBJ_FX) {
		preloadSheets(((const FX*)o)->anim.set, FX_PALETTE, anims, animCount);
	} else if (o->kind == OBJ_PARTICLEFX) {
		const ParticleFX* pfx = (const ParticleFX*)o;
		for (int i = 0; i < pfx->systemCount; i++) {
			const LvlParticleProject* pr = pfx->systems[i].project;
			for (int q = 0; q < pr->particlePatternCount; q++)
				preloadPatternSheets(L, pr->firstParticlePattern + q);
		}
	}
}

static void preloadFX(const Level* L, Scene* s, const char* path) { preloadFXAnims(L, s, path, NULL, 0); }

// An effect's start animation (FX.Reset's: its data's StartAnimation, else the first)
static void preloadFXObjectStart(const FX* fx)
{
	AnimSet* v = fx->anim.set ? (AnimSet*)sheetSet(fx->anim.set, FX_PALETTE) : NULL;
	if (!v)
		return;
	int start = fx->data->startAnimation[0] ? animFind(v, fx->data->startAnimation) : -1;
	animLoadAnimSheets(v, start >= 0 ? start : 0);
}

// ...of one spawned by its path alone (a death effect; a SpawnFX:<name> event): its start animation is all it plays
static void preloadFXStart(const Level* L, Scene* s, const char* path)
{
	int pool = scenePoolIndex(s, path);
	if (pool < 0 || s->pools[pool].count == 0)
		return;
	const SceneObject* o = s->pools[pool].objects[0];
	if (o->kind != OBJ_FX) {
		preloadFX(L, s, path);
		return;
	}
	preloadFXObjectStart((const FX*)o);
}

// An effect set (anim/FX/...): packed per animation, so loading some of its animations loads only their sheets
static bool isEffectSet(const AnimSet* data)
{
	for (int d = 0; data && d < gDataSetCount; d++)
		if (data == &gDataSets[d].set)
			return strncmp(gDataSets[d].path, "anim/FX/", 8) == 0;
	return false;
}

// The sheets of the projectile an attack shoots (directly, or through its projectile attack).
static void preloadAttackProjectile(const Level* L, Scene* s, const AttackStats* a)
{
	for (int k = 0; k < 2 && a; k++) {
		if (a->projectilePath[0]) {
			int pool = scenePoolIndex(s, a->projectilePath);
			if (pool >= 0 && s->pools[pool].count > 0 && s->pools[pool].objects[0]->kind == OBJ_PROJECTILE) {
				const Projectile* pr = (const Projectile*)s->pools[pool].objects[0];
				if (isEffectSet(pr->c.anim.set)) {
					// (an effect set, packed per animation, its sheets loaded by them: only the animations the
					// projectile's data names, and the first (with none named): the exploding blast, 2 of the
					// explosions' 7 MB)
					const LvlProjectile* d = pr->data;
					const char* names[18] = {
						d->activeAnimation, d->activeVerticalUpAnimation, d->activeVerticalDownAnimation,
						d->activeDiagonalUpAnimation, d->activeDiagonalDownAnimation, d->preActiveAnimation,
						d->preActiveVerticalUpAnimation, d->preActiveVerticalDownAnimation,
						d->preActiveDiagonalUpAnimation, d->preActiveDiagonalDownAnimation, d->deathAnimation,
						d->deathGroundAnimation, d->postDeathAnimation, d->idleAnimation, d->warningAnimation,
						animString(pr->c.anim.set, pr->c.anim.set->anims[0].name),
						d->hasShadow ? d->shadowOverrideAnimation : NULL, // (its shadow's own animation)
					};
					const char* named[18];
					int n = 0;
					for (int q = 0; q < 17; q++)
						if (names[q] && names[q][0])
							named[n++] = names[q];
					preloadSheets(pr->c.anim.set, OBJECT_PALETTE, named, n);
				} else {
					preloadSheets(pr->c.anim.set, OBJECT_PALETTE, NULL, 0);
				}
				// (and its death effects: Rocksteady's grenades' explosion)
				if (pr->data->deathParticleFXPath[0])
					preloadFXStart(L, s, pr->data->deathParticleFXPath);
				if (pr->data->postDeathParticleFXPath[0])
					preloadFXStart(L, s, pr->data->postDeathParticleFXPath);
				// (and its trail's particles)
				if (pr->hasTrail) {
					const LvlParticleProject* tp = pr->trail.systems[0].project;
					for (int q = 0; q < tp->particlePatternCount; q++)
						preloadPatternSheets(L, tp->firstParticlePattern + q);
				}
			}
		}
		a = a->projectileAttack >= 0 ? attackAt(s->attacks, a->projectileAttack) : NULL;
	}
}

// A stage decoration's (BasicAnimatedGameObject's) sheets: those of the animations it plays (fx.c basicAnim*: its
// current one, its trigger one; the first for a name its set doesn't have) and any a cutscene plays on it
// (PlayAnimationCutsceneAction on a cast that is it). Not all of its set: Stage 15's explosion cluster is one
// animation of a 7 MB set.
static void preloadBasicAnim(const Level* L, uint32_t b)
{
	const BasicAnim* ba = &L->basicAnims[b];
	AnimSet* v = (AnimSet*)sheetSet(ba->anim.set, L->basicRows[b]);
	if (!v || !ba->data)
		return;
	const char* names[2] = { ba->data->currentAnimation, ba->data->triggerAnimation };
	for (int i = 0; i < 2; i++) {
		int a = names[i][0] ? animFind(v, names[i]) : -1;
		if (a >= 0 || i == 0)
			animLoadAnimSheets(v, a >= 0 ? a : 0);
	}
	for (uint32_t i = 0; i < L->lh->cutscenePlayerCount; i++) {
		const CutscenePlayer* cp = &L->cutscenePlayers[i];
		if (!cp->data || !cp->cs || !cp->casts)
			continue;
		for (int k = 0; k < cp->cs->actionCount; k++) {
			const LvlCutsceneAction* act = &cp->actionData[k];
			if (act->kind != CS_PLAY_ANIMATION || act->cast < 0 || act->cast >= cp->cs->castCount ||
			    cp->casts[act->cast].obj != &ba->obj || !act->anim[0])
				continue;
			int a = animFind(v, act->anim);
			animLoadAnimSheets(v, a >= 0 ? a : 0);
		}
	}
}

// ...and those of every effect an animation set's "SpawnFX:" events spawn.
static void preloadAnimEventFX(const Level* L, Scene* s, const AnimSet* set)
{
	if (!set)
		return;
	for (uint32_t i = 0; i < set->hdr->msgCount; i++) {
		if (set->msgs[i].kind != TANM_MSG_EVENT)
			continue;
		const char* ev = animString(set, set->msgs[i].data);
		if (strncmp(ev, "SpawnFX:", 8) != 0)
			continue;
		char path[80];
		const char* end = strchr(ev + 8, ':');
		snprintf(path, sizeof(path), "FX\\%.*s", end ? (int)(end - (ev + 8)) : (int)strlen(ev + 8), ev + 8);
		// (SpawnFX:Name:Animation: the effect plays that animation, its sheets all it needs)
		char anim[48] = "";
		if (end) {
			const char* aend = strchr(end + 1, ':');
			snprintf(anim, sizeof(anim), "%.*s", aend ? (int)(aend - (end + 1)) : (int)strlen(end + 1), end + 1);
		}
		const char* anims[] = { anim };
		if (anim[0])
			preloadFXAnims(L, s, path, anims, 1);
		else
			preloadFXStart(L, s, path);
	}
}

// The level file's settings and classes; with `objects`, also its objects, joining the scene in the game's
// order, and its pools. Returns false (with the path that failed) when an animation set can't be read.
static bool levelLoad(Level* L, void* blob, bool objects, Scene* scenes, const AttackList* attacks, const char** failed)
{
	stageSetAnimSetLender(lendStageSet);
	Scene* s = &scenes[0];
	memset(L, 0, sizeof(*L));
	L->blob = blob;
	const uint8_t* lvl = blob;
	const LvlHeader* lh = L->lh = blob;
	L->classes = (const LvlPlayerClass*)(lvl + lh->playerClassesOffset);
	gSettings = *(const LvlSettings*)(lvl + lh->settingsOffset);
	flashBuildSettingsAnims();
	if (!objects)
		return true;

	const LvlObject* objs = (const LvlObject*)(lvl + lh->objectsOffset);
	const LvlEnemy* enemies = (const LvlEnemy*)(lvl + lh->enemiesOffset);
	const LvlCamBlock* blocks = (const LvlCamBlock*)(lvl + lh->camBlocksOffset);
	const LvlWave* waves = (const LvlWave*)(lvl + lh->wavesOffset);
	const LvlWave* endBlocks = (const LvlWave*)(lvl + lh->endBlocksOffset);
	const LvlSpawner* spawnerData = (const LvlSpawner*)(lvl + lh->spawnersOffset);
	const LvlPool* poolData = (const LvlPool*)(lvl + lh->poolsOffset);
	const LvlProjectile* projData = (const LvlProjectile*)(lvl + lh->projectilesOffset);
	const LvlBreakable* brkData = (const LvlBreakable*)(lvl + lh->breakablesOffset);
	const LvlEquipPair* equipPairs = (const LvlEquipPair*)(lvl + lh->equipPairsOffset);
	const LvlTrigger3D* trigData = (const LvlTrigger3D*)(lvl + lh->trigger3DsOffset);
	const LvlFX* fxData = (const LvlFX*)(lvl + lh->fxOffset);
	const LvlParticleFX* pfxData = (const LvlParticleFX*)(lvl + lh->particleFXOffset);
	const LvlBasicAnim* basicData = (const LvlBasicAnim*)(lvl + lh->basicAnimsOffset);
	enemySetBossGroups(&L->groups);
	enemySetDizzySet(dataSet("anim/FX/Dizzy/Dizzy.anm"));
	enemySetWarningSet(gWarningData = dataSet("anim/HUD/Warning/Warning.anm"));
	hazardSetWarningSet(gWarningData);
	projectileSetWarningSet(gWarningData);
	// (ShadowRenderer's blob and reticle sprites, LoadAnimationData's: the hover board stage's reticles, the moving
	// turrets' blobs; small, loaded with every level)
	gReticleData = dataSet("anim/FX/FlyingPosition/FlyingPosition.anm");
	gBlobData = dataSet("anim/FX/Proto_shadow/Proto_shadow.anm");
	if (gReticleData)
		preloadAllSheets(gReticleData, FX_PALETTE);
	if (gBlobData)
		preloadAllSheets(gBlobData, FX_PALETTE);
	L->groups = (LevelGroups){ (const LvlGroup*)(lvl + lh->groupsOffset), (const int32_t*)(lvl + lh->groupMembersOffset),
	                           (int)lh->groupCount };
	int nall = (int)lh->objectCount, nobj = 0; // all objects (pooled ones last); the scene's own
	while (nobj < nall && !(objs[nobj].flags & LVL_OBJ_POOLED))
		nobj++;
	// (each room's objects one after another; one room: all of them)
	const LvlRoom* rooms = (const LvlRoom*)(lvl + lh->roomsOffset);
	L->roomCount = lh->roomCount ? (int)lh->roomCount : 1;
	if (L->roomCount > LEVEL_MAX_ROOMS) {
		*failed = "(too many rooms)";
		return false;
	}
	for (int rm = 0; rm < L->roomCount; rm++) {
		L->roomFirst[rm] = lh->roomCount ? rooms[rm].firstObject : 0;
		L->roomObjects[rm] = lh->roomCount ? rooms[rm].objectCount : nobj;
	}
	// (a survival dimension's thousand-odd enemies and projectiles, every wave's: ~6 MB, more than the Old 3DS's 12 MB
	// heap has room for beside the rest; in the linear heap, which the arenas' sheet loading leaves room in)
	L->linearObjects = lh->survivalOffset != 0;
	L->enemies = L->linearObjects ? linearCalloc(lh->enemyCount ? lh->enemyCount : 1, sizeof(Enemy))
	                              : SCENE_OBJECTS_ALLOC(lh->enemyCount ? lh->enemyCount : 1, Enemy);
	L->projectiles = L->linearObjects ? linearCalloc(lh->projectileCount ? lh->projectileCount : 1, sizeof(Projectile))
	                                  : SCENE_OBJECTS_ALLOC(lh->projectileCount ? lh->projectileCount : 1, Projectile);
	if (L->linearObjects) { // (the snapshot's too, in their heap: a joining 3DS makes them there)
		SNAP_TRACK_LINEAR(L->enemies, lh->enemyCount ? lh->enemyCount : 1, Enemy);
		SNAP_TRACK_LINEAR(L->projectiles, lh->projectileCount ? lh->projectileCount : 1, Projectile);
	}
	L->breakables = SCENE_OBJECTS_ALLOC(lh->breakableCount ? lh->breakableCount : 1, Breakable);
	L->spawners = SNAP_CALLOC(lh->spawnerCount ? lh->spawnerCount : 1, AnimatedSpawner);
	L->blocks = SNAP_CALLOC(lh->camBlockCount ? lh->camBlockCount : 1, CamBlock);
	L->proxies = SNAP_CALLOC(nobj ? nobj : 1, WaveProxy);
	L->bumpers = SNAP_CALLOC(nobj ? nobj : 1, Bumper);
	L->triggers = SNAP_CALLOC(lh->trigger3DCount ? lh->trigger3DCount : 1, Trigger3D);
	L->fxs = SNAP_CALLOC(lh->fxCount ? lh->fxCount : 1, FX);
	L->particleFXs = SNAP_CALLOC(lh->particleFXCount ? lh->particleFXCount : 1, ParticleFX);
	L->basicAnims = SNAP_CALLOC(lh->basicAnimCount ? lh->basicAnimCount : 1, BasicAnim);
	L->textures = SNAP_CALLOC(lh->textureCount ? lh->textureCount : 1, TextureObject);
	L->pickups = SNAP_CALLOC(lh->pickupCount ? lh->pickupCount : 1, Pickup);
	L->survivalPortals = SNAP_CALLOC(lh->survivalPortalCount ? lh->survivalPortalCount : 1, SurvivalPortal);
	int balloonCoordCount = 0;
	for (uint32_t i = 0; i < lh->objectCount; i++)
		balloonCoordCount += objs[i].kind == LVL_OBJ_BALLOON_COORDINATOR;
	L->balloonCoords = SNAP_CALLOC(balloonCoordCount ? balloonCoordCount : 1, BalloonCoordinator);
	balloonCoordCount = 0;
	L->traps = SNAP_CALLOC(lh->exoticCount ? lh->exoticCount : 1, LeatherheadTrap);
	L->coasters = SCENE_OBJECTS_ALLOC(lh->exoticCount ? lh->exoticCount : 1, FrogCoaster);
	L->portals = SNAP_CALLOC(lh->exoticCount ? lh->exoticCount : 1, VacuumPortal);
	L->factories = SNAP_CALLOC(lh->exoticCount ? lh->exoticCount : 1, MouserFactory);
	L->fireLinks = SNAP_CALLOC(lh->exoticCount ? lh->exoticCount : 1, FireLinkParticle);
	L->coordinators = SNAP_CALLOC(lh->spawnCoordinatorCount ? lh->spawnCoordinatorCount : 1, SpawnCoordinator);
	L->hazards = SCENE_OBJECTS_ALLOC(lh->hazardCount ? lh->hazardCount : 1, Hazard);
	L->staticHazards = SCENE_OBJECTS_ALLOC(lh->staticHazardCount ? lh->staticHazardCount : 1, StaticHazard);
	L->baxterLasers = SNAP_CALLOC(lh->staticHazardCount ? lh->staticHazardCount : 1, BaxterLaser*);
	L->staticHazardCount = lh->staticHazardCount;
	L->autoScrolls = SNAP_CALLOC(lh->autoScrollCount ? lh->autoScrollCount : 1, AutoScroll);
	L->sequencers = SNAP_CALLOC(lh->sequencerCount ? lh->sequencerCount : 1, Sequencer);
	L->arrangements = SNAP_CALLOC(lh->arrangementCount ? lh->arrangementCount : 1, Arrangement);
	L->vehicleSpawners = SNAP_CALLOC(lh->vehicleSpawnerCount ? lh->vehicleSpawnerCount : 1, VehicleSpawner);
	L->basicLayers = SNAP_CALLOC(lh->basicAnimCount ? lh->basicAnimCount : 1, const char*);
	// (the FX's render priorities, each name one pointer: the stage keeps the layers it looked up by pointer)
	L->fxLayers = SNAP_CALLOC(lh->fxCount ? lh->fxCount : 1, const char*);
	{
		const char* names[8];
		int nameCount = 0;
		for (uint32_t i = 0; L->fxLayers && i < lh->fxCount; i++) {
			const char* p = fxData[i].renderPriority;
			if (!p[0])
				continue;
			int k = 0;
			while (k < nameCount && strcmp(names[k], p) != 0)
				k++;
			if (k == nameCount && nameCount < 8)
				names[nameCount++] = p;
			L->fxLayers[i] = k < nameCount ? names[k] : p;
		}
	}
	L->basicRows = SNAP_CALLOC(lh->basicAnimCount ? lh->basicAnimCount : 1, int);
	L->basicVariants = SNAP_CALLOC(lh->basicAnimCount ? lh->basicAnimCount : 1, uint8_t);
	L->cutscenePlayers = SNAP_CALLOC(lh->cutscenePlayerCount ? lh->cutscenePlayerCount : 1, CutscenePlayer);
	L->cutsceneLib = (CutsceneLibrary){
		(const LvlCutscene*)(lvl + lh->cutscenesOffset), (const LvlCutsceneCast*)(lvl + lh->cutsceneCastsOffset),
		(const LvlCutsceneAction*)(lvl + lh->cutsceneActionsOffset),
		(const LvlCutsceneVO*)(lvl + lh->cutsceneVOsOffset),
	};
	L->patternSets = (const AnimSet**)SNAP_CALLOC(lh->particlePatternCount ? lh->particlePatternCount : 1, AnimSet*);
	if (!L->autoScrolls || !L->sequencers || !L->arrangements || !L->vehicleSpawners) {
		*failed = "(out of memory)";
		return false;
	}
	// The boards (VehicleSpawner.Init and the riding enemies' classes load them)
	if (lh->vehicleSpawnerCount > 0) {
		vehicleSetAnimSet(VEHICLE_CHEAPSKATE_FOOT, dataSet("anim/Objects/FootBoard/FootBoard.anm"));
		vehicleSetAnimSet(VEHICLE_CHEAPSKATE_PLAYER, dataSet("anim/Objects/Cheapskate/Cheapskate.anm"));
		vehicleSetAnimSet(VEHICLE_HOVER_CHEAPSKATE_FOOT, dataSet("anim/Objects/FootBoard_Flying/FootBoard_Flying.anm"));
		vehicleSetAnimSet(VEHICLE_HOVER_CHEAPSKATE_PLAYER, dataSet("anim/Objects/CheapskateFlying/CheapskateFlying.anm"));
	} else {
		for (int k = VEHICLE_CHEAPSKATE_FOOT; k <= VEHICLE_HOVER_CHEAPSKATE_PLAYER; k++)
			vehicleSetAnimSet(k, NULL);
	}
	if (!L->fxs || !L->particleFXs || !L->basicAnims || !L->textures || !L->pickups || !L->coordinators || !L->hazards || !L->staticHazards || !L->patternSets || !L->triggers || !L->enemies || !L->projectiles || !L->breakables || !L->spawners || !L->blocks || !L->proxies || !L->bumpers) {
		*failed = "(out of memory)";
		return false;
	}
	// The particle systems' data, with each pattern's animation set.
	L->particles = (ParticleLibrary){
		.projects = (const LvlParticleProject*)(lvl + lh->particleProjectsOffset),
		.emitterInstances = (const LvlEmitterInstance*)(lvl + lh->emitterInstancesOffset),
		.emitterPatterns = (const LvlEmitterPattern*)(lvl + lh->emitterPatternsOffset),
		.particleInstances = (const LvlParticleInstance*)(lvl + lh->particleInstancesOffset),
		.particlePatterns = (const LvlParticlePattern*)(lvl + lh->particlePatternsOffset),
		.patternSets = L->patternSets,
	};
	for (uint32_t i = 0; i < lh->particlePatternCount; i++)
		if (L->particles.particlePatterns[i].animSet[0])
			L->patternSets[i] = dataSet(L->particles.particlePatterns[i].animSet);
	RoomExit* roomExits = SNAP_CALLOC(lh->roomExitCount ? lh->roomExitCount : 1, RoomExit);
	L->roomExits = roomExits;
	if (!roomExits) {
		*failed = "(out of memory)";
		return false;
	}
	// Each room's objects join its scene (the pools' join the first room's: spawned, they join the current one)
	for (int i = 0; i < nall; i++) {
		const LvlObject* o = &objs[i];
		const char* path = NULL;
		const AnimSet* set = NULL;
		int room = 0;
		for (int rm = 0; rm < L->roomCount; rm++)
			if (i >= L->roomFirst[rm] && i < L->roomFirst[rm] + L->roomObjects[rm])
				room = rm;
		s = &scenes[room];
		if (o->kind == LVL_OBJ_PLAYER_SPAWN)
			sceneAddSpawnPoint(s, o->data, (Vec3){ o->pos[0], o->pos[1], o->pos[2] });
		switch (o->kind) {
		case LVL_OBJ_ENEMY: {
			const LvlEnemy* e = &enemies[o->data];
			const AnimSet* equip = NULL;
			if (!(set = dataSet(path = e->e.animSet)) ||
			    (e->e.equipmentAnimSet[0] && !(equip = dataSet(path = e->e.equipmentAnimSet))))
				break;
			enemyInit(&L->enemies[o->data], e, o, set, equip, equipPairs, attacks, s);
			if (e->e.shieldAnimSet[0]) { // (its EnforcerShield, drawn over it)
				const AnimSet* shield = dataSet(e->e.shieldAnimSet);
				enemyInitShield(&L->enemies[o->data], shield);
				preloadSheets(shield, e->e.shaderPaletteIndex, NULL, 0);
			}
			if (e->e.boss >= 0 && (uint32_t)e->e.boss < lh->bossCount) {
				const LvlBoss* bd = (const LvlBoss*)(lvl + lh->bossesOffset) + e->e.boss;
				// (Bebop's blast charging, drawn over him; Baxter's shield)
				const char* overlay = bd->blastFXAnimSet[0] ? bd->blastFXAnimSet : bd->bxShieldAnimSet[0] ? bd->bxShieldAnimSet : bd->stSpecialFXAnimSet[0] ? bd->stSpecialFXAnimSet : bd->cdPOVAnimSet;
				const AnimSet* blast = overlay[0] ? dataSet(overlay) : NULL;
				enemyInitBoss(&L->enemies[o->data], bd, blast, attacks);
				preloadSheets(blast, OBJECT_PALETTE, NULL, 0);
				if (bd->stKrangAnimSet[0] || bd->stAntennaAnimSet[0]) { // (the Statue of Tyranny's Krang and antenna)
					const AnimSet* krang = bd->stKrangAnimSet[0] ? dataSet(bd->stKrangAnimSet) : NULL;
					const AnimSet* antenna = bd->stAntennaAnimSet[0] ? dataSet(bd->stAntennaAnimSet) : NULL;
					enemyStatueSetLayers(&L->enemies[o->data], krang, antenna);
					preloadSheets(krang, OBJECT_PALETTE, NULL, 0);
					preloadSheets(antenna, OBJECT_PALETTE, NULL, 0);
				}
			}
			break;
		}
		case LVL_OBJ_CAMBLOCK: {
			const LvlCamBlock* b = &blocks[o->data];
			camBlockInit(&L->blocks[o->data], b, waves + b->firstWave, endBlocks + b->firstEndBlock, &L->groups, o, s);
			set = (const AnimSet*)1;
			break;
		}
		case LVL_OBJ_BUMPER:
			bumperInit(&L->bumpers[i], s, o->name, (Vec3){ o->pos[0], o->pos[1], o->pos[2] }, o->startActive,
			           (BodyBox){ o->box.x, o->box.y, o->box.w, o->box.h }, o->flags);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_CAMERA:
			cameraObjectInit(&L->camObjs[room], o, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_ROOM_EXIT:
			roomExitInit(&roomExits[o->data], (const LvlRoomExit*)(lvl + lh->roomExitsOffset) + o->data, o, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_PROJECTILE: {
			const LvlProjectile* pd = &projData[o->data];
			if ((set = dataSet(path = pd->animSet)))
				projectileInit(&L->projectiles[o->data], pd, o, set, attacks, &L->particles, s);
			break;
		}
		case LVL_OBJ_BREAKABLE: {
			const LvlBreakable* bd = &brkData[o->data];
			if ((set = dataSet(path = bd->b.animSet)))
				breakableInit(&L->breakables[o->data], bd, o, set, attacks, s);
			break;
		}
		case LVL_OBJ_FX:
			if ((set = dataSet(path = fxData[o->data].animSet)))
				fxInit(&L->fxs[o->data], &fxData[o->data], o, set, s);
			break;
		case LVL_OBJ_PARTICLEFX:
			particleFXInit(&L->particleFXs[o->data], &pfxData[o->data], o, &L->particles, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_SURVIVAL_PORTAL: {
			const LvlSurvivalPortal* sd = (const LvlSurvivalPortal*)(lvl + lh->survivalPortalsOffset) + o->data;
			if ((set = dataSet(path = sd->animSet)))
				survivalPortalInit(&L->survivalPortals[o->data], sd, o, set, s);
			break;
		}
		case LVL_OBJ_BASICANIM:
			if (!basicData[o->data].animSet[0]) { // (no set: an empty animator)
				basicAnimInit(&L->basicAnims[o->data], &basicData[o->data], o, NULL, s);
				set = (const AnimSet*)1;
			} else if ((set = dataSet(path = basicData[o->data].animSet))) {
				basicAnimInit(&L->basicAnims[o->data], &basicData[o->data], o, set, s);
			}
			break;
		case LVL_OBJ_TEXTURE:
			textureObjectInit(&L->textures[o->data], (const LvlTexture*)(lvl + lh->texturesOffset) + o->data, o, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_BALLOON_COORDINATOR:
			balloonCoordinatorInit(&L->balloonCoords[balloonCoordCount++], o, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_LEATHERHEAD_TRAP:
		case LVL_OBJ_VACUUM_PORTAL:
		case LVL_OBJ_MOUSER_FACTORY:
		case LVL_OBJ_FIRE_LINK_PARTICLE:
		case LVL_OBJ_FROG_COASTER: {
			const LvlExotic* xd = (const LvlExotic*)(lvl + lh->exoticsOffset) + o->data;
			if ((set = dataSet(path = xd->animSet))) {
				if (o->kind == LVL_OBJ_LEATHERHEAD_TRAP)
					leatherheadTrapInit(&L->traps[o->data], xd, o, set, s);
				else if (o->kind == LVL_OBJ_VACUUM_PORTAL)
					vacuumPortalInit(&L->portals[o->data], xd, o, set, s);
				else if (o->kind == LVL_OBJ_MOUSER_FACTORY)
					mouserFactoryInit(&L->factories[o->data], xd, o, set, s);
				else if (o->kind == LVL_OBJ_FIRE_LINK_PARTICLE)
					fireLinkParticleInit(&L->fireLinks[o->data], xd, o, set, s);
				else
					frogCoasterInit(&L->coasters[o->data], xd, o, set, s);
			}
			break;
		}
		case LVL_OBJ_PICKUP: {
			const LvlPickup* pd = (const LvlPickup*)(lvl + lh->pickupsOffset) + o->data;
			if ((set = dataSet(path = pd->animSet)))
				pickupInit(&L->pickups[o->data], pd, o, set, s);
			break;
		}
		case LVL_OBJ_HAZARD: {
			const LvlHazard* hd = (const LvlHazard*)(lvl + lh->hazardsOffset) + o->data;
			if ((set = hd->animSet[0] ? dataSet(path = hd->animSet) : animEmptySet())) // (none: ElectricHazard)
				hazardInit(&L->hazards[o->data], hd, o, set, attacks, s);
			if (set && hd->isLavaPit) { // (its cover and embers)
				const AnimSet* cover = dataSet(hd->overlayAnimSet), *embers = dataSet(hd->embersAnimSet);
				hazardInitLavaPit(&L->hazards[o->data], cover, embers);
				preloadSheets(cover, OBJECT_PALETTE, NULL, 0);
				preloadSheets(embers, OBJECT_PALETTE, NULL, 0);
			}
			break;
		}
		case LVL_OBJ_STATIC_HAZARD: {
			const LvlStaticHazard* hd = (const LvlStaticHazard*)(lvl + lh->staticHazardsOffset) + o->data;
			if ((set = dataSet(path = hd->animSet))) {
				if (hd->isBaxterLaser) {
					if ((L->baxterLasers[o->data] = SNAP_CALLOC(1, BaxterLaser)))
						baxterLaserInit(L->baxterLasers[o->data], hd, o, set, s);
				} else {
					staticHazardInit(&L->staticHazards[o->data], hd, o, set, attacks, s);
				}
			}
			break;
		}
		case LVL_OBJ_SPAWN_COORDINATOR: {
			const LvlSpawnCoordinator* cd = (const LvlSpawnCoordinator*)(lvl + lh->spawnCoordinatorsOffset) + o->data;
			if ((set = dataSet(path = cd->animSet)))
				spawnCoordinatorInit(&L->coordinators[o->data], cd, o, set, s);
			break;
		}
		case LVL_OBJ_TRIGGER3D:
			trigger3DInit(&L->triggers[o->data], &trigData[o->data], o, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_AUTOSCROLL:
			autoScrollInit(&L->autoScrolls[o->data], (const LvlAutoScroll*)(lvl + lh->autoScrollsOffset) + o->data, o, s);
			autoScrollLoadLayers(&L->autoScrolls[o->data], dataSet);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_SEQUENCER:
			sequencerInit(&L->sequencers[o->data], (const LvlSequencer*)(lvl + lh->sequencersOffset) + o->data, o, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_ARRANGEMENT:
			arrangementInit(&L->arrangements[o->data], (const LvlArrangement*)(lvl + lh->arrangementsOffset) + o->data, o, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_VEHICLE_SPAWNER:
			vehicleSpawnerInit(&L->vehicleSpawners[o->data],
			                   (const LvlVehicleSpawner*)(lvl + lh->vehicleSpawnersOffset) + o->data, o, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_CUTSCENE_PLAYER:
			cutscenePlayerInit(&L->cutscenePlayers[o->data],
			                   (const LvlCutscenePlayer*)(lvl + lh->cutscenePlayersOffset) + o->data, &L->cutsceneLib, o,
			                   dataSet, s);
			set = (const AnimSet*)1;
			break;
		case LVL_OBJ_SPAWNER: {
			const LvlSpawner* sd = &spawnerData[o->data];
			if ((set = dataSet(path = sd->animSet))) {
				spawnerInit(&L->spawners[o->data], sd, o, set, s);
				if (sd->equipAnimSet[0]) { // (its equipment: the weapon it holds as it comes in)
					const AnimSet* eq = dataSet(sd->equipAnimSet);
					spawnerSetEquipment(&L->spawners[o->data], eq);
					if (eq)
						preloadAllSheets(eq, OBJECT_PALETTE);
				}
			}
			break;
		}
		case LVL_OBJ_HOWTOPLAY_SEQUENCE: { // (the How To Play's: gameHowToPlay's HUD runs them)
			SceneObject* q = howToPlayAddSequence(&gHtp, o, (const LvlHowToPlaySequence*)(lvl + lh->howToPlayOffset) + o->data);
			if (q)
				sceneAdd(s, q);
			set = (const AnimSet*)1;
			break;
		}
		default:
			if (i < nobj) // (only the rooms' own objects; pools hold enemies and projectiles)
				waveProxyInit(&L->proxies[i], o, isWaveObjectType(o->type), s);
			set = (const AnimSet*)1;
			break;
		}
		if (!set) {
			*failed = path;
			return false;
		}
	}
	// The pools, in every room's scene (one's copies of a room's object only in that room's: elsewhere it's empty,
	// keeping the pools' indices)
	for (int rm = 0; rm < L->roomCount; rm++)
	for (uint32_t i = 0; i < lh->poolCount && i < SCENE_MAX_POOLS; i++) {
		s = &scenes[rm];
		ScenePool* sp = &s->pools[s->poolCount++];
		sp->key = poolData[i].key;
		sp->sceneObject = poolData[i].sceneObject;
		sp->objects = &s->poolObjects[s->poolObjectCount];
		if (poolData[i].sceneObject >= 0 && poolData[i].sceneRoom != rm) {
			sp->sceneObject = -1; // (its object's index is another room's)
			continue;
		}
		for (int k = 0; k < poolData[i].count && s->poolObjectCount < SCENE_MAX_POOLED_OBJECTS; k++, s->poolObjectCount++) {
			const LvlObject* o = &objs[poolData[i].firstObject + k];
			sp->objects[sp->count++] = o->kind == LVL_OBJ_PROJECTILE ? &L->projectiles[o->data].c.obj
			                         : o->kind == LVL_OBJ_FX         ? &L->fxs[o->data].obj
			                         : o->kind == LVL_OBJ_PARTICLEFX ? &L->particleFXs[o->data].obj
			                         : o->kind == LVL_OBJ_HAZARD     ? &L->hazards[o->data].c.obj
			                         : o->kind == LVL_OBJ_SPAWNER    ? &L->spawners[o->data].obj
			                         : o->kind == LVL_OBJ_PICKUP     ? &L->pickups[o->data].obj
			                         : o->kind == LVL_OBJ_BREAKABLE  ? &L->breakables[o->data].c.obj
			                         : o->kind == LVL_OBJ_FIRE_LINK_PARTICLE ? &L->fireLinks[o->data].obj
			                                                         : &L->enemies[o->data].c.obj;
		}
	}
	// CameraBlockSequencer.Init: its blocks (all of them in its scene by now)
	for (int rm = 0; rm < L->roomCount; rm++)
		for (int i = L->roomFirst[rm]; i < L->roomFirst[rm] + L->roomObjects[rm]; i++)
			if (objs[i].kind == LVL_OBJ_SEQUENCER)
				sequencerSetup(&L->sequencers[objs[i].data], &scenes[rm]);
	// Cutscene.Init: the casts find their objects.
	for (uint32_t i = 0; i < lh->cutscenePlayerCount; i++)
		cutscenePlayerResolve(&L->cutscenePlayers[i]);
	if (lh->howToPlayCount > 0) {
		// (the How To Play's scene is its context: Init, then Reset, its HUD's first; gameHowToPlay's. Its scene file
		// has the spawner off, the only one: its sequences spawn their players themselves)
		scenes[0].spawnerOffOnStart = true;
	} else if (lh->survivalOffset) {
		// A survival dimension's: SurvivalManager.LoadDimension's scene (its spawner off, Init's reset and its own,
		// then SwitchToScene: the new scene's already the active one, so it loses focus and regains it)
		scenes[0].spawnerOffOnStart = true;
		sceneReset(&scenes[0]);
		sceneReset(&scenes[0]);
		sceneLoseFocus(&scenes[0]);
		sceneRegainFocus(&scenes[0]);
	} else {
		playerResetCheerUps(); // (Stage.Reset's GameInfo.OnBeforeResetStage: a stage's only, not survival's or How To Play's)
		// Stage.Init: each room loaded (its load's reset) and out of play; then Stage.Reset: each room reset and out of
		// play again, then the first one's turn (the last one leaving again). A single room's the same: its enemies start
		// over as it loses focus (the active ones) and as it regains it (all of them), drawing their random values each
		// time (the game's global order of draws; checked against the real game's load with TMN3DS-SyncDemo)
		for (int pass = 0; pass < 2; pass++)
			for (int rm = 0; rm < L->roomCount; rm++) {
				sceneReset(&scenes[rm]);
				sceneLoseFocus(&scenes[rm]);
			}
		sceneLoseFocus(&scenes[L->roomCount - 1]);
		sceneRegainFocus(&scenes[0]);
	}
	for (int rm = 0; rm < L->roomCount; rm++)
		cameraObjectCollectBlocks(&L->camObjs[rm], &scenes[rm]);
	s = &scenes[0]; // (the preloads: every room's pools have the stage's effects and projectiles)

	// The common effects' sheets, up front (hit sparks, dust, the heavy swing's glow, ninja power and super
	// jump), and their particles'.
	const char* common[] = { gSettings.hitVFXPath, gSettings.environmentalVFXPath, gSettings.heavyAttackChargeFX,
	                         gSettings.heavyAttackChargeSparkFX, gSettings.ninjaPowerFlashFXPath, gSettings.superJumpFX };
	for (unsigned k = 0; k < sizeof(common) / sizeof(common[0]); k++)
		preloadFX(L, s, common[k]);
	// The super dive kick's lines and impacts (the special's spark is the player's, loaded with it).
	static const char* const diveKick[] = { "Speedlines", "Impact1", "Impact2" };
	preloadFXAnims(L, s, gSettings.superDiveKickFX, diveKick, 3);
	// The ice breaking off a frozen player (where the level has it: Baxter's freezing)
	static const char* const frozenEnd[] = { "HitstunFrozenEndVfx" };
	preloadFXAnims(L, s, gSettings.hitstunFrozenVFXPath, frozenEnd, 1);
	const LvlPathList* lists[] = { &gSettings.particleHitLightVFXPath, &gSettings.particleHitHeavyVFXPath,
	                               &gSettings.particleKOVFXPath, &gSettings.particleGroundKOVFXPath };
	for (unsigned k = 0; k < sizeof(lists) / sizeof(lists[0]); k++)
		for (int j = 0; j < lists[k]->count; j++)
			preloadFX(L, s, lists[k]->paths[j]);
	// Throwables' breaking effects, and what the enemies' animation events spawn (their weapons' too).
	for (uint32_t i = 0; i < lh->projectileCount; i++)
		if (projData[i].isThrowable) {
			preloadFXStart(L, s, projData[i].deathParticleFXPath);
			preloadFXStart(L, s, projData[i].postDeathParticleFXPath);
		}
	for (uint32_t i = 0; i < lh->enemyCount; i++) {
		preloadAnimEventFX(L, s, L->enemies[i].c.anim.set);
		if (L->enemies[i].c.hasEquip)
			preloadAnimEventFX(L, s, L->enemies[i].c.equip.set);
	}
	// The autoscroll stages': the backdrop's layers, the boards (each rider's palette row) and their effects.
	for (uint32_t i = 0; i < lh->autoScrollCount; i++)
		for (int k = 0; k < L->autoScrolls[i].layerCount; k++)
			preloadAllSheets(L->autoScrolls[i].layers[k].set, OBJECT_PALETTE);
	if (lh->vehicleSpawnerCount > 0) {
		// (a hover board stage: the flying boards; a blimp's riders get theirs when it drops them)
		bool hover = s->allowSpawningOverPits;
		preloadAllSheets(dataSet(hover ? "anim/Objects/CheapskateFlying/CheapskateFlying.anm"
		                               : "anim/Objects/Cheapskate/Cheapskate.anm"), DEFAULT_PALETTE);
		const AnimSet* footBoard = dataSet(hover ? "anim/Objects/FootBoard_Flying/FootBoard_Flying.anm"
		                                         : "anim/Objects/FootBoard/FootBoard.anm");
		const LvlPool* poolData = (const LvlPool*)((const uint8_t*)L->blob + lh->poolsOffset);
		const LvlObject* lobjs = (const LvlObject*)((const uint8_t*)L->blob + lh->objectsOffset);
		bool* rides = calloc(lh->enemyCount ? lh->enemyCount : 1, sizeof(bool));
		for (uint32_t i = 0; rides && i < lh->enemyCount; i++) {
			rides[i] |= L->enemies[i].c.cls && L->enemies[i].c.cls->vehicleStartingType != VEHICLE_NONE;
			if (enemies[i].e.kind != ENEMY_FOOT_BLIMP)
				continue;
			for (int k = 0; k < enemies[i].e.blimpSpawnCount; k++) { // (its riders' pools)
				int pi = enemies[i].e.blimpSpawns[k].pool;
				for (int j = 0; pi >= 0 && j < poolData[pi].count; j++) {
					const LvlObject* po = &lobjs[poolData[pi].firstObject + j];
					if (po->kind == LVL_OBJ_ENEMY)
						rides[po->data] = true;
				}
			}
		}
		for (uint32_t i = 0; rides && i < lh->enemyCount; i++)
			if (rides[i])
				preloadAllSheets(footBoard, enemies[i].e.shaderPaletteIndex);
		free(rides);
		const char* boardFX[] = { "FX\\CheapskateParticlesEnemy", "FX\\CheapskateParticles", gSettings.footboardFXPath,
		                          gSettings.cheapskateFXPath, gSettings.footboardFlyingFXPath, gSettings.cheapskateFlyingFXPath };
		for (unsigned k = 0; k < sizeof(boardFX) / sizeof(boardFX[0]); k++)
			if (boardFX[k][0])
				preloadFX(L, s, boardFX[k]);
	}
	// The enemies' sheets, up front (their weapons' too); a set in several palette rows shares one copy. (A survival
	// dimension's: only its pools' enemies; its waves' are loaded with their arena, game_survival.inl's)
	bool* pooledEnemy = lh->survivalOffset ? calloc(lh->enemyCount ? lh->enemyCount : 1, 1) : NULL;
	for (uint32_t p = 0; pooledEnemy && p < lh->poolCount; p++)
		for (int j = 0; j < poolData[p].count; j++) {
			const LvlObject* po = &((const LvlObject*)(lvl + lh->objectsOffset))[poolData[p].firstObject + j];
			if (po->kind == LVL_OBJ_ENEMY && (uint32_t)po->data < lh->enemyCount)
				pooledEnemy[po->data] = true;
		}
	for (uint32_t i = 0; i < lh->enemyCount; i++) {
		const Character* c = &L->enemies[i].c;
		if (!pooledEnemy || pooledEnemy[i])
			preloadSheets(c->anim.set, enemies[i].e.shaderPaletteIndex, NULL, 0);
		if (c->cls && c->cls->preDeathFXPath[0])
			preloadFXStart(L, s, c->cls->preDeathFXPath);
		if (c->cls && c->cls->deathFXPath[0])
			preloadFXStart(L, s, c->cls->deathFXPath);
		if (c->hasEquip && (!pooledEnemy || pooledEnemy[i]))
			preloadSheets(c->equip.set, OBJECT_PALETTE, NULL, 0);
	}
	free(pooledEnemy);
	// So nothing loads mid-level: throwables', breakables' and spawners' sheets, and those of the projectiles the
	// enemies and breakables here can shoot (the player's are loaded with it; the level's pools hold every
	// character's).
	for (uint32_t i = 0; i < lh->projectileCount; i++)
		if (projData[i].isThrowable && L->projectiles[i].c.anim.set)
			preloadSheets(L->projectiles[i].c.anim.set, OBJECT_PALETTE, NULL, 0);
	// (a projectile placed in the stage, in play from the start: the animation it starts on, drawn on the first frame;
	// the Paradox dimension's BurstflameEnd, which no attack there shoots)
	for (uint32_t i = 0; i < lh->projectileCount; i++) {
		const Projectile* pj = &L->projectiles[i];
		AnimSet* v = pj->c.anim.set && !projData[i].isThrowable && !pj->c.obj.pooled && pj->c.obj.active
		           ? (AnimSet*)sheetSet(pj->c.anim.set, OBJECT_PALETTE) : NULL;
		if (v && pj->c.anim.anim >= 0)
			animLoadAnimSheets(v, pj->c.anim.anim);
	}
	for (uint32_t i = 0; i < lh->enemyCount; i++) {
		const Enemy* e = &L->enemies[i];
		const AttackStats* used[] = { e->defaultAttack, e->attack2, e->attackFinisher, e->jumpKickAttack,
		                              e->groundPoundAttack, e->counterPunchAttack, e->meleeAttack, e->throwAttack,
		                              e->jumpStabAttack, e->jumpStabAttackStrategy, e->kiteAttack, e->specialAttack2,
		                              e->specialAttack3, e->specialAttack4 };
		for (unsigned k = 0; k < sizeof(used) / sizeof(used[0]); k++)
			preloadAttackProjectile(L, s, used[k]);
	}
	for (uint32_t i = 0; i < lh->breakableCount; i++) {
		const Character* c = &L->breakables[i].c;
		if (c->anim.set)
			preloadSheets(c->anim.set, OBJECT_PALETTE, NULL, 0);
		// (and the effects it breaks with: the crates' splinters)
		if (c->cls && c->cls->preDeathFXPath[0])
			preloadFXStart(L, s, c->cls->preDeathFXPath);
		if (c->cls && c->cls->deathFXPath[0])
			preloadFXStart(L, s, c->cls->deathFXPath);
		if (c->hasEquip && c->equip.set)
			preloadSheets(c->equip.set, OBJECT_PALETTE, NULL, 0);
		preloadAttackProjectile(L, s, L->breakables[i].attackOnDeath);
		preloadAttackProjectile(L, s, L->breakables[i].attackOnDeath2);
	}
	for (uint32_t i = 0; i < lh->spawnerCount; i++)
		if (L->spawners[i].anim.set)
			preloadSheets(L->spawners[i].anim.set, L->spawners[i].data->shaderPaletteIndex, NULL, 0);
	// The hazards (the parked cars, the manholes) and their death effects, and the scenery enemies spawn through
	// (and its shards).
	for (uint32_t i = 0; i < lh->hazardCount; i++) {
		const Hazard* h = &L->hazards[i];
		if (!h->data || !h->c.anim.set)
			continue;
		preloadSheets(h->c.anim.set, OBJECT_PALETTE, NULL, 0);
		if (h->data->deathFXPath[0])
			preloadFXStart(L, s, h->data->deathFXPath);
		preloadAttackProjectile(L, s, attackAt(s->attacks, h->data->openAttack)); // (the lava pits' spit)
	}
	// Baxter's cannons, and their overlays
	for (uint32_t i = 0; i < lh->staticHazardCount; i++) {
		const BaxterLaser* bl = L->baxterLasers[i];
		if (bl && bl->c.anim.set)
			preloadSheets(bl->c.anim.set, OBJECT_PALETTE, NULL, 0);
		if (bl && bl->overlay.set)
			preloadSheets(bl->overlay.set, OBJECT_PALETTE, NULL, 0);
	}
	// The monkeys, and what they throw.
	for (uint32_t i = 0; i < lh->staticHazardCount; i++) {
		const StaticHazard* h = &L->staticHazards[i];
		if (!h->data || !h->anim.set)
			continue;
		preloadSheets(h->anim.set, OBJECT_PALETTE, NULL, 0);
		preloadAttackProjectile(L, s, h->attack);
	}
	for (uint32_t i = 0; i < lh->spawnCoordinatorCount; i++) {
		const SpawnCoordinator* sc = &L->coordinators[i];
		if (sc->anim.set)
			preloadSheets(sc->anim.set, OBJECT_PALETTE, NULL, 0);
		if (sc->overlay.set)
			preloadSheets(sc->overlay.set, OBJECT_PALETTE, NULL, 0);
	}
	// The enemies' special attacks' and the bosses' projectiles, and the motorcycles' warning.
	bool warning = false;
	for (uint32_t i = 0; i < lh->enemyCount; i++) {
		const Enemy* e = &L->enemies[i];
		preloadAttackProjectile(L, s, e->specialAttack);
		const AttackStats* boss[ENEMY_MAX_BOSS_ATTACKS];
		int nb = enemyBossAttacks(e, s->attacks, boss);
		for (int k = 0; k < nb; k++)
			preloadAttackProjectile(L, s, boss[k]);
		warning |= e->warning.set != NULL;
	}
	// (...and the hazards' on an autoscroll stage)
	for (uint32_t i = 0; i < lh->hazardCount && lh->autoScrollCount > 0; i++)
		warning |= L->hazards[i].data->playWarningInAutoscroll;
	// (...and the falling objects' warning markers)
	for (uint32_t i = 0; i < lh->projectileCount; i++)
		warning |= L->projectiles[i].data && L->projectiles[i].data->isThrowable && L->projectiles[i].data->showWarningMarker;
	if (warning)
		preloadSheets(dataSet("anim/HUD/Warning/Warning.anm"), 0, NULL, 0);
	// The effects placed in the stage (switched on by its camera blocks: the warnings in the board stages; the vacuum
	// portals' explosions, whose particles draw a frame as the stage starts)
	for (uint32_t i = 0; i < lh->fxCount; i++)
		if (L->fxs[i].data && !L->fxs[i].obj.pooled)
			preloadFXObjectStart(&L->fxs[i]);
	for (uint32_t i = 0; i < lh->particleFXCount; i++) {
		const ParticleFX* pfx = &L->particleFXs[i];
		if (pfx->obj.pooled)
			continue;
		for (int k = 0; k < pfx->systemCount; k++) {
			const LvlParticleProject* pr = pfx->systems[k].project;
			for (int q = 0; pr && q < pr->particlePatternCount; q++)
				preloadPatternSheets(L, pr->firstParticlePattern + q);
		}
	}
	// The arenas' pieces (Leatherhead's traps and frog coaster, the vacuum portals, the Mouser factory, the fire links),
	// in the objects' row they're drawn in
	for (uint32_t i = 0; i < lh->exoticCount; i++) {
		const AnimSet* sets[] = { L->traps[i].anim.set, L->portals[i].anim.set, L->fireLinks[i].anim.set,
		                          L->coasters[i].c.anim.set, L->factories[i].gearLeft.set, L->factories[i].gearRight.set,
		                          L->factories[i].conveyor.set, L->factories[i].hook.set };
		for (unsigned k = 0; k < sizeof(sets) / sizeof(sets[0]); k++)
			if (sets[k])
				preloadSheets(sets[k], OBJECT_PALETTE, NULL, 0);
	}
	// The motorcycles' wheelie dust, and the Whirlwind pizza's spin (when the level has one)
	for (uint32_t i = 0; i < lh->enemyCount; i++)
		if (enemies[i].e.kind == ENEMY_FOOT_MOTORCYCLE && enemies[i].e.wheelieDustFXPath[0])
			preloadFX(L, s, enemies[i].e.wheelieDustFXPath);
	for (uint32_t i = 0; i < lh->pickupCount; i++) {
		const Pickup* p = &L->pickups[i];
		if (p->data && p->data->kind == PICKUP_STATUS_EFFECT_PIZZA && p->data->statusEffectType == 0) { // (Whirlwind)
			preloadFX(L, s, gSettings.whirlwindAttackFX);
			break;
		}
	}
	// The spark of a projectile knocked back (Player.HandleDeflect)
	for (int k = 0; k < gSettings.projectileDeflectVFXPath.count && k < 8; k++)
		preloadFX(L, s, gSettings.projectileDeflectVFXPath.paths[k]);
	preloadSheets(dataSet("anim/FX/Dizzy/Dizzy.anm"), FX_PALETTE, NULL, 0); // (the enemies' dizzy stars)
	{
		static const char* const ok[] = { "OkWhite" }; // (the completion screen's Accept prompt)
		preloadSheets(dataSet("anim/Menu/Common/Icons/Icons.anm"), OBJECT_PALETTE, ok, 1);
	}
	// The pickups (in their palette and their flashing one; an opened box's steam) and the heal's effect.
	for (uint32_t i = 0; i < lh->pickupCount; i++) {
		const Pickup* p = &L->pickups[i];
		if (!p->data)
			continue;
		preloadSheets(p->anim.set, p->data->shaderPaletteIndex, NULL, 0);
		preloadSheets(p->anim.set, p->data->flashPalette, NULL, 0);
		if (p->steam.set)
			preloadSheets(p->steam.set, p->data->shaderPaletteIndex, NULL, 0);
	}
	preloadFX(L, s, gSettings.healFXPath);
	// What the cutscenes spawn from pools (SpawnGameObjectCutsceneAction: Stage 16's falling rubble), as it plays
	// spawned (an effect its start animation, a particle effect its patterns; the other kinds' sets load above)
	for (uint32_t i = 0; i < lh->cutscenePlayerCount; i++) {
		const CutscenePlayer* cp = &L->cutscenePlayers[i];
		if (!cp->data || !cp->cs || !cp->scene)
			continue;
		for (int a = 0; a < cp->cs->actionCount; a++) {
			int pool = cp->actionData[a].pool;
			if (cp->actionData[a].kind != CS_SPAWN_GAMEOBJECT || pool < 0 || pool >= cp->scene->poolCount ||
			    cp->scene->pools[pool].count == 0)
				continue;
			const SceneObject* o = cp->scene->pools[pool].objects[0];
			if (o->kind == OBJ_FX) {
				preloadFXObjectStart((const FX*)o);
			} else if (o->kind == OBJ_PARTICLEFX) {
				const ParticleFX* pfx = (const ParticleFX*)o;
				for (int k = 0; k < pfx->systemCount; k++)
					for (int q = 0; pfx->systems[k].project && q < pfx->systems[k].project->particlePatternCount; q++)
						preloadPatternSheets(L, pfx->systems[k].project->firstParticlePattern + q);
			}
		}
	}
	// What the overlay cutscenes show (the boss's name banner): the animations its casts start with and are told
	// to play (a banner set holds every boss's).
	for (uint32_t i = 0; i < lh->cutscenePlayerCount; i++) {
		const CutscenePlayer* cp = &L->cutscenePlayers[i];
		if (!cp->data || !cp->data->renderedAsOverlay || !cp->casts)
			continue;
		for (int k = 0; k < cp->cs->castCount; k++) {
			const CutsceneCast* c = &cp->casts[k];
			if (c->data->kind != CS_CAST_ANIMATION || !c->anim.set)
				continue;
			const char* anims[32];
			int n = 0;
			if (c->data->startAnimation[0])
				anims[n++] = c->data->startAnimation;
			for (int a = 0; a < cp->cs->actionCount && n < 32; a++)
				if (cp->actionData[a].cast == k && cp->actionData[a].anim[0])
					anims[n++] = cp->actionData[a].anim;
			preloadSheets(c->anim.set, OBJECT_PALETTE, anims, n);
		}
	}
	return true;
}

// A player's sheets (with `coop`, the How To Play's, its co-op moves' and radical mode's animations too, packed apart
// from the others), and what it draws besides itself, in its palette row
static void preloadPlayer(Level* L, Scene* scene, const Player* pl, const AnimSet* playerSet, bool coop)
{
	preloadPlayerSheets(playerSet, paletteOf(pl));
	AnimSet* v = coop ? (AnimSet*)sheetSet(playerSet, paletteOf(pl)) : NULL;
	for (int i = 0; v && i < v->hdr->animCount; i++) {
		const char* name = animString(v, v->anims[i].name);
		if (!strncasecmp(name, "revive", 6) || !strncasecmp(name, "radicalmode", 11))
			animLoadAnimSheets(v, i);
	}
	if (pl->c.hasEquip && pl->c.equip.set) // (its equipment: Karai's chain)
		preloadSheets(pl->c.equip.set, OBJECT_PALETTE, NULL, 0);
	// The player's special spark (one animation of a big set of every character's).
	char spark[64];
	snprintf(spark, sizeof(spark), "Specialspark%s", pl->pf->internalName);
	const char* sparkAnims[] = { spark };
	preloadFXAnims(L, scene, gSettings.specialSparkFX, sparkAnims, 1);
	// April's and Casey's dive kick dunk
	if (!strcmp(pl->chr->name, "April"))
		preloadFX(L, scene, gSettings.superDiveKickImpactAprilDunkFXPath);
	else if (!strcmp(pl->chr->name, "Casey"))
		preloadFX(L, scene, gSettings.superDiveKickImpactCaseyDunkFXPath);
	// Its other layers, the effects its animations spawn, and its own effects set (if it has one).
	if (pl->underlay.set) // (the player's own set, in its row: no copy of it)
		preloadPlayerSheets(pl->underlay.set, paletteOf(pl));
	if (pl->vfxLayer.set)
		preloadPlayerSheets(pl->vfxLayer.set, paletteOf(pl));
	preloadAnimEventFX(L, scene, playerSet);
	char ownFX[64];
	snprintf(ownFX, sizeof(ownFX), "FX\\%sFX", pl->pf->internalName);
	preloadFX(L, scene, ownFX);
	for (int k = 0; k < TCHR_ATTACK_COUNT; k++)
		preloadAttackProjectile(L, scene, pl->attackStats[k]);
}

// ---- Drawing ----

static C2D_TextBuf gTextBuf;

// The game's fonts the cutscenes and the completion screen use (FontID names), loaded with the game.
// (the last only in story mode: the pause menu's challenges' values)
static const char* const kFontNames[] = { "HamatoYoshiOutline", "NutshellNewsOutline", "BigAppleEmboss",
                                          "BigAppleOutline", "AverageJoe", "NutshellNewsEmboss" };
static GameFont gFonts[sizeof(kFontNames) / sizeof(kFontNames[0])];

// The HUD's Accept button glyph (tools/pack_buttons.py: the game's Switch A, Nintendo's layout like the 3DS's).
static struct {
	C3D_Tex tex;
	int     w, h;
	bool    ok;
} gButtonA;

static void loadButtonGlyphs(void)
{
	size_t size;
	uint16_t* wh = dataReadFile("menu/ButtonA.btn", &size);
	if (wh && size >= 4 && dataLoadTexture("menu/ButtonA.t3x", &gButtonA.tex)) {
		gButtonA.w = wh[0];
		gButtonA.h = wh[1];
		gButtonA.ok = true;
	}
	free(wh);
}

static void freeButtonGlyphs(void)
{
	if (gButtonA.ok)
		C3D_TexDelete(&gButtonA.tex);
	gButtonA.ok = false;
}

static const char kIconsSet[] = "anim/Menu/Common/Icons/Icons.anm";

// MainHUD's ButtonDisplay with only Accept active (the completion screen waiting for A): the A button, then the
// OK icon, at the game screen's bottom right, 9 pixels in (ButtonDisplay.RefreshLayout and Render, horizontal).
// (ox, oy): where the game screen's (0, 0) is drawn.
static void drawAcceptPrompt(float ox, float oy)
{
	const AnimSet* icons = sheetSet(dataSet(kIconsSet), OBJECT_PALETTE);
	int icon = icons ? animFind(icons, "OkWhite") : -1;
	if (!gButtonA.ok || icon < 0)
		return;
	uint32_t iconFrame = icons->anims[icon].firstFrame;
	const float* bo = gSettings.buttonDisplayButtonOffset;
	const float* to = gSettings.buttonDisplayTextOffset;
	const float* io = gSettings.buttonDisplayIconOffset;
	// RefreshLayout: from the origin, left by the icon (no text with an icon), the offsets and the button
	float x = (float)CAMERA_FRAME_W - 9, y = (float)CAMERA_FRAME_H - 9;
	x -= (float)((int)icons->frames[iconFrame].rectW + (int)bo[0] + (int)to[0] + gButtonA.w);
	x += bo[0] + to[0];
	// Render: the button (ButtonRender.Render: its bottom a pixel above the baseline), then the icon
	float by = gSettings.buttonDisplayButtonVerticalCenter ? (float)(int)((float)gButtonA.h / 4.0f) + bo[1] : bo[1];
	float bx = floorf(x), btop = floorf(y + by) - (float)gButtonA.h - 1;
	Tex3DS_SubTexture sub = {
		.width = (u16)gButtonA.w, .height = (u16)gButtonA.h,
		.left = 0, .right = (float)gButtonA.w / gButtonA.tex.width,
		.top = 1.0f, .bottom = 1.0f - (float)gButtonA.h / gButtonA.tex.height,
	};
	C2D_Image img = { &gButtonA.tex, &sub };
	C2D_DrawImageAt(img, ox + bx, oy + btop, 0.9f, NULL, 1.0f, 1.0f);
	x += (float)gButtonA.w + io[0];
	animDrawFrame(icons, 0, iconFrame, ox + x, oy + y + io[1], 0.9f, false);
}

static const GameFont* fontNamed(const char* name)
{
	for (unsigned i = 0; i < sizeof(kFontNames) / sizeof(kFontNames[0]); i++)
		if (!strcmp(kFontNames[i], name)) {
			if (!gFonts[i].ok) // (one the stage didn't load: the arcade's NutshellNewsEmboss, the pause's dash's)
				fontLoad(&gFonts[i], kFontNames[i]);
			return gFonts[i].ok ? &gFonts[i] : NULL;
		}
	return NULL;
}

// ---- Speech bubbles (SpeechBubbleFX.RenderOverlay) ----

// A texture of tools/pack_buttons.py's (menu/<name>.t3x, its size in .btn)
typedef struct {
	C3D_Tex tex;
	int     w, h;
	bool    ok;
} Glyph;

static Glyph gBubble, gBubbleTip;
// menu/GameStrings.txt: the lines the game shows (id, text): the speech bubbles', the level complete's awards
static struct { char id[64]; char text[96]; } gGameStrings[48];
static int gGameStringCount;

static void loadGlyphNamed(Glyph* g, const char* name)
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

static void freeGlyph(Glyph* g)
{
	if (g->ok)
		C3D_TexDelete(&g->tex);
	g->ok = false;
}

static void loadSpeechBubbles(void)
{
	loadGlyphNamed(&gBubble, "BubbleRoundedNinePatch");
	loadGlyphNamed(&gBubbleTip, "BubbleRoundedTip");
	gGameStringCount = 0;
	size_t size;
	char* raw = dataReadFile("menu/GameStrings.txt", &size);
	char* t = raw ? realloc(raw, size + 1) : NULL;
	if (!t) {
		free(raw);
		return;
	}
	t[size] = 0;
	for (char* line = strtok(t, "\n"); line && gGameStringCount < (int)(sizeof(gGameStrings) / sizeof(gGameStrings[0]));
	     line = strtok(NULL, "\n")) {
		char* tab = strchr(line, '\t');
		if (!tab)
			continue;
		*tab = 0;
		snprintf(gGameStrings[gGameStringCount].id, sizeof(gGameStrings[0].id), "%s", line);
		snprintf(gGameStrings[gGameStringCount].text, sizeof(gGameStrings[0].text), "%s", tab + 1);
		gGameStringCount++;
	}
	free(t);
}

static void freeSpeechBubbles(void)
{
	freeGlyph(&gBubble);
	freeGlyph(&gBubbleTip);
	gGameStringCount = 0;
}

static const char* gameString(const char* id)
{
	for (int i = 0; i < gGameStringCount; i++)
		if (!strcmp(gGameStrings[i].id, id))
			return gGameStrings[i].text;
	return id; // (LocID.GetString: a missing string shows its ID)
}

// A part of a glyph's texture (sx, sy, sw, sh) drawn over (dx, dy, dw, dh), its alpha times `alpha`
static void drawGlyphPart(const Glyph* g, float sx, float sy, float sw, float sh, float dx, float dy, float dw, float dh,
                          float alpha)
{
	if (!g->ok || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
		return;
	Tex3DS_SubTexture sub = {
		.width = (u16)sw, .height = (u16)sh,
		.left = sx / g->tex.width, .right = (sx + sw) / g->tex.width,
		.top = 1.0f - sy / g->tex.height, .bottom = 1.0f - (sy + sh) / g->tex.height,
	};
	C2D_Image img = { (C3D_Tex*)&g->tex, &sub };
	C2D_ImageTint tint;
	C2D_AlphaImageTint(&tint, alpha);
	C2D_DrawImageAt(img, dx, dy, 0.9f, &tint, dw / sw, dh / sh);
}

// Renderer.WrapString(font, text, 0, width): broken at the last space before a line runs wider than `width`
static int wrapString(const GameFont* f, const char* text, int width, char lines[][96], int max)
{
	int n = 0, len = (int)strlen(text), space = 0, start = 0;
	char buf[96];
	for (int i = 0; i < len;) {
		char ch = text[i];
		if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
			space = i++;
			continue;
		}
		snprintf(buf, sizeof(buf), "%.*s", i + 1 - start, text + start);
		if (fontMeasureWidth(f, buf) > (float)width && space - start > 0) {
			if (n < max)
				snprintf(lines[n++], 96, "%.*s", space - start, text + start);
			start = space + 1;
		}
		i++;
	}
	if (n < max)
		snprintf(lines[n++], 96, "%s", text + start);
	return n;
}

// SideMissionCollectible's and CameoPickup's StateCollected Render: the celebration ("<name> found!", AverageJoe, white
// over a black outline, centered) over the player who took it, sliding in and fading in half a second after the pickup,
// out after 4 s (pickupCelebration: its place within the camera's frame and its alpha), at render priority 0: over the
// scene, under the HUD
static void drawPickupCelebrations(const Scene* s, float camX, float camY, float drawX, float drawY)
{
	const GameFont* f = fontNamed("AverageJoe");
	if (!f)
		return;
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		if (o->kind != OBJ_PICKUP || !o->active)
			continue;
		const char* text;
		float alpha, x, y;
		if (!pickupCelebration((const Pickup*)o, camX, camY, 0, 0, &text, &alpha, &x, &y) || !(alpha > 0))
			continue;
		// (MeasureString: its width, and its tallest glyph's height)
		int h = 0;
		for (const unsigned char* c = (const unsigned char*)text; *c; c++) {
			int gh = *c < 0x80 ? fontGlyphHeight(f, *c) : 0;
			h = gh > h ? gh : h;
		}
		pickupCelebration((const Pickup*)o, camX, camY, fontMeasureWidth(f, text), (float)h, &text, &alpha, &x, &y);
		u8 a = (u8)(255.0f * alpha);
		menuDrawTextAligned(f, text, x - drawX, y - drawY, 1, 1, C2D_Color32(255, 255, 255, a), C2D_Color32(0, 0, 0, a));
	}
}

// SpeechBubbleFX.RenderOverlay: the bubble (a nine-patch growing with its progress, fading in 4 steps, rising 20 px
// into place, shaking), its tip under it once 70% open, its text (black, centered, 12 px a line) once open
static void drawSpeechBubbles(const Scene* s, float drawX, float drawY)
{
	const GameFont* f = fontNamed("AverageJoe");
	for (int i = 0; i < SCENE_MAX_BUBBLES; i++) {
		const SpeechBubble* b = &s->bubbles[i];
		if (!b->active || !(b->progress > 0) || !gBubble.ok || !gBubbleTip.ok || !f)
			continue;
		// Start: the text wrapped to 66 px, the bubble its width (80 if more than a line) + 14, its lines' height + 5
		char lines[4][96];
		int n = wrapString(f, gameString(b->locId), 66, lines, 4);
		int textW = n == 1 ? (int)fontMeasureWidth(f, lines[0]) : 80;
		int fullW = textW + 14, fullH = (n > 1 ? n : 1) * 12 + 5;
		float fade = floorf(fminf(fmaxf(b->progress / 0.5f, 0), 1) * 4.0f) / 4.0f;
		float rise = fminf(fmaxf(b->progress, 0), 1);
		float shake = fminf(fmaxf(b->shakeTimer / 0.1f, 0), 1);
		shake = shake * shake * shake;
		float vx = b->x - sinf((b->shakeTimer + b->shakeTimer * b->shakeTimer) * 55.0f) * 2.0f * shake;
		float vy = b->y + (1 - rise) * 20.0f - sinf(shake * (float)M_PI) * 1.0f;
		vx = floorf(vx);
		vy = floorf(vy);
		int w = (int)((float)fullW * b->progress), h = (int)((float)fullH * b->progress);
		w = w > 28 ? w : 28;
		h = h > 16 ? h : 16;
		float bx = vx + (float)(-(w / 2)), by = vy - 8 - (float)h;
		int my = h / 2 < 8 ? 8 : h / 2 > 14 ? 14 : h / 2; // (its top and bottom margins)
		const float mx = 14;
		float sx = bx - drawX, sy = by - drawY;
		float tw = (float)gBubble.w - 2 * mx, th = (float)gBubble.h - 2 * (float)my;
		float cw = (float)w - 2 * mx, ch = (float)h - 2 * (float)my;
		float srcX[3] = { 0, mx, mx + tw }, srcW[3] = { mx, tw, mx }, dstX[3] = { sx, sx + mx, sx + mx + cw }, dstW[3] = { mx, cw, mx };
		float srcY[3] = { 0, (float)my, (float)my + th }, srcH[3] = { (float)my, th, (float)my };
		float dstY[3] = { sy, sy + (float)my, sy + (float)my + ch }, dstH[3] = { (float)my, ch, (float)my };
		for (int r = 0; r < 3; r++)
			for (int c = 0; c < 3; c++)
				drawGlyphPart(&gBubble, srcX[c], srcY[r], srcW[c], srcH[r], dstX[c], dstY[r], dstW[c], dstH[r], fade);
		float tip = fminf(fmaxf((b->progress - 0.7f) / 0.3f, 0), 1);
		if (tip > 0) {
			float tipH = (float)(int)((float)gBubbleTip.h * tip);
			drawGlyphPart(&gBubbleTip, 0, 0, (float)gBubbleTip.w, tipH, vx + (float)(-(gBubbleTip.w / 2)) - drawX,
			              vy - (float)gBubbleTip.h + 1 - drawY, (float)gBubbleTip.w, tipH, fade);
		}
		if (!(b->progress >= 1))
			continue;
		float ty = by + (float)my - 2;
		if (n == 1)
			ty += 6;
		for (int k = 0; k < n; k++) {
			menuDrawTextAligned(f, lines[k], vx - drawX, ty - drawY, 1, 1, C2D_Color32(0, 0, 0, (u8)(255.0f * fade)), 0);
			ty += 12;
		}
	}
}

// Text in the system font with an outline (the game's outlined fonts aren't ported), centered on (x, y) when
// centered, else from its top left.
static void drawOutlinedText(const char* str, float x, float y, float scale, u32 color, u32 outline, bool centered)
{
	if (!gTextBuf)
		gTextBuf = C2D_TextBufNew(512);
	C2D_TextBufClear(gTextBuf);
	C2D_Text t;
	C2D_TextParse(&t, gTextBuf, str);
	C2D_TextOptimize(&t);
	float w, h;
	C2D_TextGetDimensions(&t, scale, scale, &w, &h);
	if (centered) {
		x -= w / 2;
		y -= h / 2;
	}
	for (int dy = -1; dy <= 1; dy++)
		for (int dx = -1; dx <= 1; dx++)
			if (dx || dy)
				C2D_DrawText(&t, C2D_WithColor, x + dx * 2, y + dy * 2, 0.6f, scale, scale, outline);
	C2D_DrawText(&t, C2D_WithColor, x, y, 0.6f, scale, scale, color);
}

// A text cast's left edge from its point: Renderer.DrawTextAligned centers or right-aligns it on x only
static float castTextAlign(const CutsceneCast* c, const GameFont* font)
{
	float scale = c->data->scale > 0 ? c->data->scale : 1;
	float w = fontMeasureWidth(font, c->data->text);
	return c->data->alignment == 1 ? ceilf(w * 0.5f) * scale : c->data->alignment == 2 ? w * scale : 0;
}

// (the 3DS's screen is narrower than the game's: a boss banner's texts start at least this far from its left edge)
#define BANNER_TEXT_MARGIN 4.0f

// CutscenePlayer.RenderOverlay: a playing cutscene drawn over everything, its casts placed on the screen (the
// boss banners: their sprites and text).
static void drawCutsceneOverlays(const Scene* s, float camX, float camY, float viewX, float viewY)
{
	for (int i = 0; i < s->objectCount; i++) {
		if (sceneKindAt(s, i) != OBJ_CUTSCENE)
			continue;
		const SceneObject* o = s->objects[i];
		if (!o->active)
			continue;
		const CutscenePlayer* cp = (const CutscenePlayer*)o;
		if (!cp->data->renderedAsOverlay || cp->state != 1)
			continue;
		// (its texts moved right together, the name and the line under it still lined up, when one would start past
		// the 3DS screen's left edge: the view, following the player inside the game's wider screen, cuts its left)
		float textShift = 0;
		for (int k = 0; k < cp->cs->castCount; k++) {
			const CutsceneCast* c = &cp->casts[k];
			const GameFont* font = c->data->kind == CS_CAST_TEXT && c->data->text[0] ? fontNamed(c->data->font) : NULL;
			if (!font)
				continue;
			float left = camX + c->pos.x + c->offset.x - viewX - castTextAlign(c, font);
			textShift = fmaxf(textShift, BANNER_TEXT_MARGIN - left);
		}
		for (int k = 0; k < cp->cs->castCount; k++) {
			const CutsceneCast* c = &cp->casts[k];
			if (!c->visible || c->alpha <= 0)
				continue;
			float x = camX + c->pos.x + c->offset.x - viewX, y = camY + c->pos.y + c->offset.y - viewY;
			if (c->data->kind == CS_CAST_ANIMATION && c->anim.set && c->anim.visible) {
				const AnimSet* set = sheetSet(c->anim.set, OBJECT_PALETTE);
				if (!set)
					continue;
				C2D_ImageTint tint;
				C2D_PlainImageTint(&tint, C2D_Color32f(1, 1, 1, c->alpha), 0);
				animDrawFrameTinted(set, 0, animatorFrame(&c->anim), x, y, 0.6f, c->flipped, c->alpha < 1 ? &tint : NULL);
			} else if (c->data->kind == CS_CAST_TEXT && c->data->text[0]) {
				const uint8_t* tc = c->data->textColor, *oc = c->data->outlineColor;
				u32 color = C2D_Color32(tc[0], tc[1], tc[2], (u8)(tc[3] * c->alpha));
				u32 outline = C2D_Color32(oc[0], oc[1], oc[2], (u8)(oc[3] * c->alpha));
				const GameFont* font = fontNamed(c->data->font);
				if (font) {
					// Renderer.DrawTextAligned: centered or right-aligned on x only (y is the baseline)
					float scale = c->data->scale > 0 ? c->data->scale : 1;
					x += textShift - castTextAlign(c, font);
					fontDraw(font, c->data->text, x, y, scale, color, outline, 0.6f);
				} else {
					// (No such font packed: the system font stands in.)
					float scale = (strstr(c->data->font, "HamatoYoshi") ? 0.85f : 0.5f) * c->data->scale;
					drawOutlinedText(c->data->text, x, y, scale, color, outline, c->data->alignment == 1);
				}
			}
		}
	}
}

// The level complete screen's shake. MainHUD ticks in Scene2d.Tick before Playfield.PostTick, where the camera's
// PostTick runs its shake: the engine's shakes from that frame on. The game ticks the screen after the scene's tick, so
// the camera's turn this frame is run here (none in a freeze frame: the scene's PostTick doesn't run then).
static void completionShake(void* ctx, float x, float y, float duration)
{
	Scene* s = (Scene*)ctx;
	sceneCameraShake(s, x, y, duration);
	if (s->frozeThisFrame)
		return;
	for (int i = 0; i < s->objectCount; i++)
		if (s->objects[i]->kind == OBJ_CAMERA && s->objects[i]->active && s->objects[i]->initialized) {
			sceneUpdateCameraShake(s, FRAME_TIME);
			break;
		}
}

// MainHUD.CanShowCompletionHUD: the player is on the ground (or celebrating), and not down with lives left; and no
// power level popup up (story mode). The engine checks after the frame's message 34 and TickPowerLevelUp, the game
// before storyPowerLevelUps and hudTick: the frame's new popups, and the one showing as that tick leaves it.
static bool canShowCompletionHUD(const Player* pl, const Hud* mainHud)
{
	const Character* c = &pl->c;
	if (c->obj.active) {
		bool ko = c->state == PLAYER_STATE_KO || c->state == PLAYER_STATE_KO + 1;
		if ((!charIsOnGround(c) && c->state != PLAYER_STATE_LEVEL_CELEBRATION) || (ko && pl->lifeCount > 0))
			return false;
	}
	if (gStory)
		for (int i = 0; i < pl->powerLevelUps; i++) { // (storyPowerLevelUps' popups, as it shows them)
			int type = pl->powerLevelUpTypes[i][0], bonus = pl->powerLevelUpTypes[i][1];
			if (type == POWER_LEVEL_EXTRA_H_P || type == POWER_LEVEL_EXTRA_N_P || type == POWER_LEVEL_EXTRA_LIFE ||
			    bonus == POWER_BONUS_SPECIAL_ATTACK_AIR || bonus == POWER_BONUS_SPECIAL_ATTACK_DODGE ||
			    bonus == POWER_BONUS_RADICAL_MODE)
				return false;
		}
	return !hudPowerLevelUpShownAfter(mainHud, FRAME_TIME);
}

// ---- MainHUD's go arrow (UpdateGoArrow) ----
// Once an enemy is down, a player in control and the camera free but standing still a while, the HUD flashes an
// arrow the way the camera path goes (announced by "Go!" the first time after each camera block).

static const char kGoArrowSet[] = "anim/HUD/Go/Go.anm";
static const float kGoArrowPos[2] = { 396, 73 }; // (the HUD's GoArrow control, on its 480x270 screen)

// Each room's scene has its own MainHUD, so its own arrow.
typedef struct {
	Animator anim;
	bool     canBeDisplayed; // _goArrowCanBeDisplayed: a camera path, no auto scroll (not survival)
	bool     visible, foundPlayer, unlocked, hasCameraPos, playedVO, killedOneEnemy;
	float    cameraX, cameraY;
	float    initialNagTimer, repeatNagTimer;
	int      repeatNagCount;
} GoArrow;
static GoArrow gGo[LEVEL_MAX_ROOMS];

// MainHUD.Reset's, for each room's scene
static void goArrowReset(const Scene* scenes, int roomCount)
{
	const AnimSet* set = dataSet(kGoArrowSet);
	memset(gGo, 0, sizeof(gGo));
	for (int r = 0; r < roomCount; r++) {
		GoArrow* go = &gGo[r];
		if (set) {
			animatorInit(&go->anim, set);
			go->anim.visible = false; // (hidden: its sound isn't heard as it loads)
			int a = animFind(set, "Go"); // (StartAnim)
			if (a >= 0)
				animatorSetAnim(&go->anim, a);
		}
		go->unlocked = true;
		go->initialNagTimer = 3.5f;
		go->canBeDisplayed = !sceneAutoScroll(&scenes[r]) && scenes[r].camera->waypointCount > 0;
	}
	if (set)
		preloadSheets(set, 0, NULL, 0); // (preloaded with the level)
}

// The arrow's animation for the camera path where the screen is: up or down where it climbs or drops more than it
// goes along, else across.
static const char* goArrowAnim(const GoArrow* go, const StageCamera* cam)
{
	const char* anim = "Go";
	int sx = (int)cam->x, sy = (int)cam->y; // GetScreenZone
	for (int i = 1; i < cam->waypointCount; i++) {
		float x0 = cam->waypoints[i - 1][0], y0 = cam->waypoints[i - 1][1];
		float vx = cam->waypoints[i][0] - x0, vy = cam->waypoints[i][1] - y0;
		int rx = (int)x0, ry = vy < 0 ? (int)(y0 + vy) : (int)y0, rw = (int)vx, rh = (int)fabsf(vy);
		if (!(rx < sx + CAMERA_FRAME_W && sx < rx + rw && ry < sy + CAMERA_FRAME_H && sy < ry + rh)) // (Intersects)
			continue;
		anim = "Go";
		float len = sqrtf(vx * vx + vy * vy);
		if (len > 0) {
			vx /= len;
			vy /= len;
		}
		if (!(fabsf(vy) >= fabsf(vx)))
			continue;
		if (vy < 0)
			anim = "Goup";
		else if (go->anim.set && animFind(go->anim.set, "Godown") >= 0)
			anim = "Godown";
	}
	return anim;
}

static void goArrowUpdate(GoArrow* go, Scene* s, const StageCamera* cam, bool hudBusy, float dt)
{
	if (!go->anim.set || !go->canBeDisplayed)
		return;
	if (go->visible) // (the HUD's own tick of the arrow)
		animatorTick(&go->anim, dt);
	bool foundPlayerBefore = go->foundPlayer, unlockedBefore = go->unlocked;
	bool hadCameraPos = go->hasCameraPos;
	float cameraXBefore = go->cameraX, cameraYBefore = go->cameraY;
	go->foundPlayer = false; // IsAnyPlayerInControl
	for (int i = 0; i < s->playerCount; i++) {
		if (playerHasControl(s->players[i]))
			go->foundPlayer = true;
		if (s->players[i]->enemiesDefeated > 0)
			go->killedOneEnemy = true;
	}
	go->unlocked = !cam->blocked;
	go->cameraX = cam->x;
	go->cameraY = cam->y;
	go->hasCameraPos = true;
	if (!foundPlayerBefore && go->foundPlayer && go->killedOneEnemy) {
		cameraXBefore = go->cameraX;
		cameraYBefore = go->cameraY;
		hadCameraPos = true;
	}
	if (cutsceneDetectLock(s) || hudBusy) // (a cutscene, or the completion screen)
		go->unlocked = false;
	if (go->unlocked && go->foundPlayer && go->killedOneEnemy) {
		if (!unlockedBefore) {
			go->initialNagTimer = 0.35f;
			go->repeatNagTimer = 0;
			go->playedVO = false;
		}
		if (hadCameraPos && (go->cameraX != cameraXBefore || go->cameraY != cameraYBefore)) {
			go->initialNagTimer = 3.5f;
			go->repeatNagTimer = 0;
			go->repeatNagCount = 0;
		} else {
			go->initialNagTimer -= dt;
		}
		if (go->initialNagTimer <= 0 && !go->visible) {
			go->repeatNagTimer -= dt;
			if (go->repeatNagTimer <= 0) {
				if (!go->playedVO) {
					audioPlayName("VO\\GoMessage");
					go->playedVO = true;
				}
				go->visible = true;
				go->anim.visible = true;
				animatorReplay(&go->anim);
				// Play: only a different animation starts over
				const char* anim = goArrowAnim(go, cam);
				if (strcmp(animatorName(&go->anim), anim) != 0)
					animatorSetAnim(&go->anim, animFind(go->anim.set, anim));
				go->repeatNagTimer = 0.7f;
				if (++go->repeatNagCount >= 3) {
					go->repeatNagTimer = 3;
					go->repeatNagCount = 0;
				}
			}
		}
	} else {
		go->initialNagTimer = 3.5f;
		go->repeatNagCount = 0;
		go->visible = false;
	}
	if (go->visible && go->anim.finished)
		go->visible = false;
}

static void goArrowDraw(const GoArrow* go, float ox, float oy)
{
	if (!go->visible || !go->anim.set)
		return;
	const AnimSet* set = sheetSet(go->anim.set, 0); // (its control's palette)
	if (set)
		animDrawFrame(set, 0, animatorFrame(&go->anim), ox + kGoArrowPos[0], oy + kGoArrowPos[1], 0.9f, false);
}

// FootMotorcycle.RenderHUD and Hazard.RenderHUD (WarningIcon.RenderHUD): its warning at the screen's edge on its side
// (the 3DS screen's edges), at its height.
static void drawEnemyWarning(const Scene* s, int i, float drawY)
{
	ObjectKind kind = sceneKindAt(s, i);
	if (kind != OBJ_ENEMY && kind != OBJ_HAZARD)
		return;
	const SceneObject* o = s->objects[i];
	const Animator* w = kind == OBJ_ENEMY ? &((const Enemy*)o)->warning : &((const Hazard*)o)->warning;
	if (!o->active || !w->set || !w->visible)
		return;
	const AnimSet* set = sheetSet(w->set, 0);
	const float cx = s->camera->x + CAMERA_FRAME_W / 2.0f;
	if (set)
		animDrawFrame(set, 0, animatorFrame(w), o->pos.x < cx ? 0.0f : 400.0f, o->pos.y - o->pos.z - drawY, 0.9f, false);
}

static void drawEnemyWarnings(const Scene* s, float drawX, float drawY)
{
	for (int i = 0; i < s->objectCount; i++)
		drawEnemyWarning(s, i, drawY);
	(void)drawX;
}

// Throwable.RenderHUD: a falling object's warning marker on the ground under where it warned from (where it was, at
// its height, then down by how high above the ground it was placed)
static void drawThrowableMarker(const Scene* s, int i, float drawX, float drawY)
{
	if (sceneKindAt(s, i) != OBJ_PROJECTILE)
		return;
	const Projectile* p = (const Projectile*)s->objects[i];
	if (!p->c.obj.active || !p->warningMarkerVisible || !p->marker.set)
		return;
	const AnimSet* set = sheetSet(p->marker.set, 0);
	if (set)
		animDrawFrame(set, 0, animatorFrame(&p->marker), p->markerPos.x - drawX,
		              p->markerPos.y - p->markerPos.z + p->markerOffsetY - drawY, 0.9f, false);
}

static void drawThrowableMarkers(const Scene* s, float drawX, float drawY)
{
	for (int i = 0; i < s->objectCount; i++)
		drawThrowableMarker(s, i, drawX, drawY);
}

// GameCamera2d.RenderHUD: its HUD (none on a stage's camera), then its fader (ColorFadeFX.Render) over the screen. At
// the HUD's depth: the HUD drawn after it shows over it, what's under it is covered.
static void drawCameraFader(const Scene* s)
{
	if (s->faderState == FADER_FADED_IN || s->faderColor[3] == 0)
		return;
	const uint8_t* fc = s->faderColor;
	int fa = (int)(sceneFaderIntensity(s) * (fc[3] / 255.0f) * 255.0f);
	C2D_DrawRectSolid(0, 0, 0.9f, 400, 240, C2D_Color32(fc[0], fc[1], fc[2], (u8)fa));
}

// MainHUD.Render's RenderGameObjectForHUD: every active object's RenderHUD in the scene's order. The camera is one of
// them, so its fader is drawn a second time here (Scene2d.Render drew it once already, CurrentCamera.RenderHUD into the
// HUD view): the game under it darkened twice, the warnings and markers after the camera in the list once, the
// panels and the HUD menu (drawn after this) not at all.
static void drawObjectHUDs(const Scene* s, float drawX, float drawY)
{
	for (int i = 0; i < s->objectCount; i++) {
		if (sceneKindAt(s, i) == OBJ_CAMERA && s->objects[i]->active)
			drawCameraFader(s);
		drawEnemyWarning(s, i, drawY);
		drawThrowableMarker(s, i, drawX, drawY);
	}
}

// SurvivalPortal.Render's "x<amount>" beside a crystal reward's icon (DrawTextAligned at the front: over the stage)
static bool survivalPortalIconAt(const SurvivalPortal* p, float* x, float* y, float* z);
static void drawSurvivalPortalTexts(const Scene* s, float drawX, float drawY)
{
	const GameFont* f = fontNamed("NutshellNewsOutline");
	for (int i = 0; f && i < s->objectCount; i++) {
		if (sceneKindAt(s, i) != OBJ_SURVIVAL_PORTAL)
			continue;
		const SurvivalPortal* p = (const SurvivalPortal*)s->objects[i];
		float x, y, z;
		if (!p->obj.active || p->iconAmount < 0 || !p->iconVisible || !p->icon.set || !p->icon.visible ||
		    !survivalPortalIconAt(p, &x, &y, &z))
			continue;
		char text[16];
		snprintf(text, sizeof(text), "x%d", p->iconAmount);
		float ox = p->iconAmount < 10 ? 2.0f : -2.0f, oy = 5.0f;
		menuDrawTextAligned(f, text, x + ox - drawX, y - z + oy - drawY, 0, 1, 0xFFFFFFFF, 0xFF000000);
	}
}

// ChromeDome.Render's first-person view (FakeHUD: over the stage, under the HUD): his fist, then his helmet's view and
// its UI over it, on the camera, flashing with him (TintedFlashEffect: the fist and the helmet)
static void drawChromeDomeViews(const Scene* s, float drawX, float drawY)
{
	for (int i = 0; i < s->objectCount; i++) {
		if (sceneKindAt(s, i) != OBJ_ENEMY)
			continue;
		const SceneObject* o = s->objects[i];
		ChromeDomeView v;
		if (!enemyChromeDomeView((const Enemy*)o, s, &v))
			continue;
		uint8_t color[4], mode;
		bool flashing = flashCurrent(&((const Character*)o)->flash, color, &mode) && color[3];
		// (the color with its amount as the tint, as actorFlash makes it: AlphaBlend's lerp, or Flash mode's color
		// through anim.c's flash stage, which takes it from the tint)
		C2D_ImageTint tint;
		bool tinted = flashing && (mode == FLASH_MODE_ALPHA_BLEND || mode == FLASH_MODE_FLASH);
		if (tinted)
			C2D_PlainImageTint(&tint, C2D_Color32(color[0], color[1], color[2], 255), color[3] / 255.0f);
		const Animator* parts[3] = { v.punch, v.hud, v.hudOverlay };
		for (int k = 0; k < 3; k++) {
			const Animator* a = parts[k];
			const AnimSet* set = a->visible ? sheetSet(a->set, OBJECT_PALETTE) : NULL;
			if (!set)
				continue;
			float x = (k == 0 ? v.x : v.hudX) - drawX, y = (k == 0 ? v.y : v.hudY) - drawY;
			bool flip = k == 0 && v.flipped, flash = flashing && k < 2;
			if (flash && mode == FLASH_MODE_FLASH)
				animBeginFlash(C2D_Color32(color[0], color[1], color[2], 255), color[3] / 255.0f);
			if (flash && mode == FLASH_MODE_TRAIL)
				animBeginTrail(color);
			animDrawFrameTinted(set, 0, animatorFrame(a), x, y, 0.85f, flip, flash && tinted ? &tint : NULL);
			if (flash && mode == FLASH_MODE_FLASH)
				animEndFlash();
			if (flash && mode == FLASH_MODE_TRAIL)
				animEndTrail();
		}
	}
}

// RadicalModeHUD.Render (radical mode's start, the scene held): (its start) the three trails' four copies each closing
// in on the player, in their colors, the last first, then the player (its RadicalModeStart, or its frame held in the
// air); (its flash) the player in the flash's color, then the flash (FX/RadicalMode's Fx<character>) over it. MainHUD
// draws it before its HUD menu (so under the menu's RadicalMode group: drawRadicalModeGroup), the How To Play after.
static void drawRadicalModeHUD(const Player* p, float drawX, float drawY, float depth)
{
	const __typeof__(p->radicalHud)* r = &p->radicalHud;
	if (r->state == 0)
		return;
	const AnimSet* set = r->player.set ? sheetSet(r->player.set, gPlayerPalette) : NULL;
	if (!set)
		return;
	float x = r->playerX - drawX, y = r->playerY - drawY;
	uint8_t color[4], mode;
	if (r->state == 1) {
		static const float dirs[4][2] = { { 1, 1 }, { 1, -1 }, { -1, -1 }, { -1, 1 } };
		for (int k = 2; k >= 0; k--) {
			if (!r->trailVisible[k] || !flashCurrent(&r->trailFlash[k], color, &mode))
				continue;
			float off = 48.0f * (r->trailProgress[k] > 0 ? r->trailProgress[k] : 0);
			animBeginTrail(color);
			for (int l = 0; l < 4; l++)
				animDrawFrame(set, 0, animatorFrame(&r->trails[k]), floorf(x + off * dirs[l][0]),
				              floorf(y + off * dirs[l][1]), depth, r->playerFlipped);
			animEndTrail();
		}
		animDrawFrame(set, 0, animatorFrame(&r->player), floorf(x), floorf(y), depth, r->playerFlipped);
		if (r->underlay.visible) // (RadicalModePlayerUnderlay: Mondo's skateboard, after him)
			animDrawFrame(set, 0, animatorFrame(&r->underlay), floorf(x), floorf(y), depth, r->playerFlipped);
	} else {
		if (flashCurrent(&r->flashFlash, color, &mode)) {
			animBeginTrail(color);
			animDrawFrame(set, 0, animatorFrame(&r->player), floorf(x), floorf(y), depth, r->playerFlipped);
			animEndTrail();
		}
		const AnimSet* fx = r->flashSet && r->flash.visible ? sheetSet(r->flashSet, OBJECT_PALETTE) : NULL;
		if (fx)
			animDrawFrame(fx, 0, animatorFrame(&r->flash), floorf(x), floorf(y), depth, false);
	}
}

// The HUD menu's RadicalMode group (shown while radical mode's start or flash is), drawn in the menu's order: after the
// panels, the boss bars and the popups, before the balloon minigame's title. Its background (RadicalModeBackground,
// black at 192, eased in and out) over all that and what RadicalModeHUD.Render drew before it (MainHUD: the trails),
// then RadicalModePlayer, RadicalModePlayerUnderlay and RadicalModeFlash as they are (the player plainly, the flash
// again).
static void drawRadicalModeGroup(const Player* p, float drawX, float drawY, float depth)
{
	const __typeof__(p->radicalHud)* r = &p->radicalHud;
	if (r->state == 0)
		return;
	float bp = r->backgroundShown;
	C2D_DrawRectSolid(0, 0, depth, 400, 240, C2D_Color32(0, 0, 0, (u8)(int)(192.0f * bp))); // (Color.Lerp: truncated)
	const AnimSet* set = r->player.set ? sheetSet(r->player.set, gPlayerPalette) : NULL;
	float x = r->playerX - drawX, y = r->playerY - drawY;
	if (set) {
		animDrawFrame(set, 0, animatorFrame(&r->player), floorf(x), floorf(y), depth, r->playerFlipped);
		if (r->underlay.visible)
			animDrawFrame(set, 0, animatorFrame(&r->underlay), floorf(x), floorf(y), depth, r->playerFlipped);
	}
	const AnimSet* fx = r->flashSet && r->flash.visible ? sheetSet(r->flashSet, OBJECT_PALETTE) : NULL;
	if (fx)
		animDrawFrame(fx, 0, animatorFrame(&r->flash), floorf(x), floorf(y), depth, false);
}

// MainHUD at the level's end: the level complete message gives the completion screen its tally; once the boss's
// outro is over it shows (when the player can), A has it disappear, then the post-credit cutscene plays.
// The stage's end (message 75, GameInfo.OnEndStage): the screen fades to black over a second (the context
// switch: the stage stops ticking meanwhile, and the music fades out with the screen), then the stage unloads,
// fading its music out over 1.5 s (Stage.Uninit), and the CutsceneContext plays the stage's endings (its general
// one, then the player's character's if it has them: stages.txt, tools/pack_stagelist.py); once they're over, the
// context switch to the next arcade stage fades the music out over a second, the screen black, then that stage
// loads (state 10). After the last stage its endings end with the pizza party, then the context switch goes to the
// credits (state 11: the stage freed first, then the CreditsMenu loaded and played like a context of its own, then
// back to the menu: the arcade's leaderboard isn't ported). Holding START a second skips the cutscenes left (CutsceneContext's HoldToSkipControl).
#define END_STAGE_FADE 1.0f
#define STORY_BANK "Story" // (the story intro's sounds, tools/pack_story_audio.py; the endings' are in their stage's bank)
static float gEndStageFade;
static bool  gContextSwitching, gContextSwitched; // (SwitchToContext from the stage: stageSwitchToContext)
static Ending* gEnding;
static HoldToSkip gSkip;
static char gEndings[3][64]; // CutsceneContext.CutscenesToLoad
static int gEndingCount, gEndingNext;
static int gNextStage; // CutsceneContext.NextContext: the next arcade stage's number (0: none)
static bool gLastLevel; // (StageData.IsLastLevel: its next context the credits)
static int gStageTotal; // (StageList's stages: CompleteSeason's "All")
// The player info across an arcade game's stages: its lives and score stay (GamePlayerInfo.StartLevel resets the
// rest: HP, ninja power, combo, the stage's tally, which a fresh player has already). Set on going to the next
// stage; any other load starts a new game.
typedef struct {
	bool carry;
	int  score[SCENE_MAX_PLAYERS], lives[SCENE_MAX_PLAYERS]; // (each player's)
} ArcadeCarry;
static ArcadeCarry gArcadeInfo;
// GameInfo.ArcadeContinuesLeft (ResetArcade: ArcadeStartingContinueCount for the difficulty, set with the first
// stage's settings; -1 until then)
static int gContinuesLeft = -1;
// A co-op arcade game's players out of lives (CharacterSelectionPanel's game mode, each PlayerID's panel past StateReady):
// CONT_PROMPT its Continue? (StateContinue: YES or NO, gContNo its NO), CONT_OVER its Game Over (StateGameOver), CONT_NONE
// neither. Alike on every 3DS, from the players' lockstep inputs: MainHUD.ShouldGameOver reads them. gContScore: a
// continue's score held over (_gameOverArcadeScoreToTransfer, its player's again once a player spawns); gContPicking: its
// hero being picked again after a continue (its lives the starting ones: it can spawn, CanCurrentlySpawn).
enum { CONT_NONE, CONT_PROMPT, CONT_OVER };
static int  gContState[SCENE_MAX_PLAYERS];
static bool gContNo[SCENE_MAX_PLAYERS];
static int  gContScore[SCENE_MAX_PLAYERS];
static bool gContPicking[SCENE_MAX_PLAYERS];
// GameInfo.ArcadeSessionTime: the arcade game's earlier stages' times (ApplyLevelEndArcadeStats, at a stage's end and
// the game over), the pause menu's timer counting on from it
static float gArcadeSessionTime;
// MainHUD's game over: called (one player in arcade: KO with no lives left), and the 2 s before OnGameOver
static bool  gCalledGameOver;
static float gDelayGameOver;

// The stage's line of stages.txt: its endings (for the character) and its arcade successor.
static void readStageEnd(int stage, const char* character)
{
	gEndingCount = gEndingNext = gNextStage = gStageTotal = 0;
	gLastLevel = false;
	size_t size;
	char* text = dataReadFile("stages.txt", &size);
	if (!text)
		return;
	char* t = realloc(text, size + 1);
	if (!t) {
		free(text);
		return;
	}
	t[size] = 0;
	for (char* line = strtok(t, "\n"); line; line = strtok(NULL, "\n")) {
		char* f[5] = { line, NULL, NULL, NULL, NULL };
		for (int k = 1; k < 5; k++) {
			char* tab = f[k - 1] ? strchr(f[k - 1], '\t') : NULL;
			if (tab) {
				*tab = 0;
				f[k] = tab + 1;
			}
		}
		gStageTotal++;
		if (atoi(f[0]) != stage || !f[3])
			continue;
		gNextStage = f[1] ? atoi(f[1]) : 0;
		if (f[2][0])
			snprintf(gEndings[gEndingCount++], sizeof(gEndings[0]), "%s", f[2]);
		if (f[3][0]) // (StageData.GetCharacterEnding)
			snprintf(gEndings[gEndingCount++], sizeof(gEndings[0]), "%s%s", f[3], character);
		gLastLevel = f[4] && atoi(f[4]) != 0;
		if (gLastLevel) // (GameInfo.OnEndStage: the last level's endings end with the pizza party)
			snprintf(gEndings[gEndingCount++], sizeof(gEndings[0]), "%s", "PizzaParty");
	}
	free(t);
}

// CutsceneContext: the next ending that's there (NULL once they're over).
static Ending* nextEnding(void)
{
	// (its pictures load here, on the black screen: not late loads)
	bool logging = animSetLateLogging(false);
	const char* last;
	int late = animLateLoads(&last);
	char saved[96];
	snprintf(saved, sizeof(saved), "%s", last);
	Ending* e = NULL;
	dataDecodeBegin(); // (its pictures decoded as the next are read)
	while (!e && gEndingNext < gEndingCount)
		e = endingCreate(gEndings[gEndingNext++]);
	dataDecodeEnd();
	animSetLateLoads(late, saved);
	animSetLateLogging(logging);
	return e;
}

static void stageSwitchToContext(float duration);
static void cutsceneContextDoneLoading(void);

// What the level complete screen shows of each of PlayerManager's players (n of them; by PlayerID, a co-op player that's
// left the game none): its character, palette and colors (CharacterInfo.InternalName, MenuColor, MenuStarAColor;
// GamePlayerInfo.SelectedPalette)
static void completionPlayers(LevelCompleteInfo* info, int n)
{
	info->players = n;
	for (int k = 0; k < COMPLETION_PLAYERS; k++) {
		info->character[k][0] = 0;
		info->palette[k] = 1;
		memset(info->menuColor[k], 255, 4);
		memset(info->menuStarAColor[k], 255, 4);
	}
	for (int k = 0; k < gPlayerCount && k < SCENE_MAX_PLAYERS; k++) {
		const Player* p = &gPlayers[k];
		if (!p->pf || !gInSession[k] || picking(k)) // (one still picking its hero: none)
			continue;
		snprintf(info->character[k], sizeof(info->character[k]), "%s", p->pf->internalName);
		info->palette[k] = paletteOf(p);
		memcpy(info->menuStarAColor[k], p->pf->infoMenuStarAColor, 4);
		frontendCharMenuColor(p->pf->internalName, info->menuColor[k]);
	}
}

static int tickLevelEnd(Scene* s, Player* pl, const Hud* mainHud, CompletionHUD* hud, int state, bool* postCreditStarted,
                        bool accept, u32 held, int stageIndex, char* const* stagePaths)
{
	// (message 74 comes once: not again after the screen has gone, which clears its tally)
	if (s->levelCompleted && !hud->hasInfo && state == 0) {
		// (GameInfo.CreateLevelCompleteInfo's: the scene's levelComplete* fields)
		LevelCompleteInfo info = { 0 };
		info.timeInStage = s->levelCompleteTime;
		info.totalHitCount = s->levelCompleteHits;
		info.longestHitStreak = s->levelCompleteStreak;
		info.award = s->levelCompleteInfo ? s->levelCompleteAward : COMPLETION_AWARD_NONE;
		info.awardWinner = s->levelCompleteInfo ? s->levelCompleteAwardWinner : -1;
		info.longestHitStreakWinners = s->levelCompleteStreakWinners;
		for (int k = 0; k < COMPLETION_PLAYERS; k++)
			info.totalKOs[k] = s->levelCompleteInfo && k < SCENE_MAX_PLAYERS ? s->levelCompleteKOs[k] : -1;
		completionPlayers(&info, sceneSessionPlayers(s));
		// (GameInfo.CurrentStageData.Index: the stage's number)
		const char* n = strstr(stagePaths[stageIndex], "Stage_");
		completionSetInfo(hud, &info, n ? atoi(n + 6) : 1);
		if (s->story) { // (MainHUD on message 74 in story mode: the stage's completion count and best time saved)
			storyKeepHeroes();
			storyLevelCompleted(n ? atoi(n + 6) : 1, s->levelCompleteTime);
		}
		audioPlayMusic(gSettings.completionMusic, "", false, false, 1); // (MainHUD on message 74)
	}
	// (MainHUD.Tick switches to the screen at its end, after its state machine has ticked: the screen's constructor
	// now, its first tick the next frame. None of MainHUD.Tick in a freeze frame: Scene2d.TickFreezeFrame returns
	// before the HUD's tick, so neither the switch nor the screen's states 4 and 5.)
	if (s->frozeThisFrame && (state == 0 || state == 4 || state == 5))
		return state;
	bool justShown = false;
	if (s->levelCompletionRequested && canShowCompletionHUD(pl, mainHud)) {
		if (state != 4) {
			state = 4;
			completionShow(hud);
			justShown = true;
		}
		s->levelCompletionRequested = false;
	}
	if (state == 4 && !justShown) {
		// (GameHUD.Tick: its state's tick first, then the buttons, unless the state's changed: an accepted screen still
		// shows that frame and goes the next)
		completionTick(hud, FRAME_TIME, completionShake, s);
		if (completionIsDisappearing(hud)) {
			// MainHUD.StateCompletionHUD's destructor resets the screen: it's gone at once (its own disappearing,
			// a part at a time, never gets to show).
			completionReset(hud);
			state = 5;
			*postCreditStarted = false;
		} else if (accept) {
			completionConfirm(hud); // (MainHUD.Accept)
		}
	} else if (state == 5) {
		completionTick(hud, FRAME_TIME, completionShake, s);
		if (!completionOnScreen(hud) && !*postCreditStarted) {
			SceneObject* o = s->postCreditCutscene ? sceneFindByName(s, s->postCreditCutscene) : NULL;
			if (o)
				sceneSetActive(s, o, true);
			*postCreditStarted = true;
		} else if (*postCreditStarted) {
			SceneObject* o = s->postCreditCutscene ? sceneFindByName(s, s->postCreditCutscene) : NULL;
			if (!o || !o->active || o->kind != OBJ_CUTSCENE || cutscenePlayerIsDone((CutscenePlayer*)o)) {
				state = 6; // (message 75: GameInfo.OnEndStage: CutsceneContext.SwitchTo, 1 s black, the music faded)
				stageSwitchToContext(END_STAGE_FADE);
			}
		}
	} else if (state == 6) {
		// (faded out, the switch: Stage.Uninit's StopMusic(1.5), the CutsceneContext's load, its first cutscene)
		if (gContextSwitched) {
			gContextSwitching = gContextSwitched = false;
			audioStopMusic(1.5f);
			// (LocalHostPlayer's character: in co-op this 3DS's player's)
			readStageEnd(s->stageNumber, (gCoop ? &gPlayers[gCoop->local] : pl)->pf->internalName);
			if (gCoop && gLastLevel) // (the last level's: OnEndStage's CutsceneContext.DisconnectOnStart)
				gCoopParting = true;
			// GameInfo.OnEndStage: the arcade's last level's achievements (ClassicCouch's needs more than one player),
			// then the story's progress
			if (gLastLevel && !gStory) {
				if (gDifficulty == 2)
					achievementUnlock(ACH_LIKE_THE_OLD_DAYS);
				if (gPlayerCount > 1) // (PlayerManager.Players.Count: every 3DS's own)
					achievementUnlock(ACH_CLASSIC_COUCH);
				if (gContinuesLeft == gSettings.arcadeStartingContinueCount[gDifficulty])
					achievementUnlock(ACH_MASTER_OF_ONE);
			}
			achievementsUpdateStoryProgression(gStageTotal);
			saveAchievements();
			gEnding = nextEnding();
			holdToSkipReset(&gSkip);
			if (gEnding) {
				cutsceneContextDoneLoading();
				state = 8;
			} else { // (no cutscene: OnEndStage switched to the next context straight away)
				state = gLastLevel ? 11 : gStory ? 16 : gNextStage > 0 ? 10 : 7;
			}
		}
	} else if (state == 8) {
		// CutsceneContext.Tick: its player's (StateWaiting's tick starts it; its actions; StateFinished the tick after
		// they're done), then the hold to skip; done, the next cutscene at once (Init, Reset: waiting), else End
		endingTick(gEnding, FRAME_TIME);
		holdToSkipTick(&gSkip, held, FRAME_TIME);
		if (endingIsDone(gEnding)) {
			if (gEnding && gEndingNext > 0)
				cinematicDone(gEndings[gEndingNext - 1]);
			if (gEndingNext < gEndingCount) {
				endingDestroy(gEnding);
				gEnding = nextEnding();
			}
			if (!gEnding || endingIsDone(gEnding)) { // (End: SwitchToContext(NextContext, 1 s black, fadeOutMusicEnd))
				stageSwitchToContext(END_STAGE_FADE);
				state = 9;
			}
		} else if (holdToSkipTriggered(&gSkip)) { // (CutsceneContext.End: the cutscenes left marked done)
			for (int k = gEnding && gEndingNext > 0 ? gEndingNext - 1 : gEndingCount; k < gEndingCount; k++)
				cinematicDone(gEndings[k]);
			stageSwitchToContext(END_STAGE_FADE);
			state = 9;
		}
	} else if (state == 9) {
		// (the cutscene, no longer ticked, fading out over a second; faded out, the switch: the next context)
		if (gContextSwitched) {
			gContextSwitching = gContextSwitched = false;
			endingDestroy(gEnding);
			gEnding = NULL;
			saveAchievements();
			// (11: the CreditsMenu; 16: story mode's world map, GameInfo.OnEndStage's)
			state = gLastLevel ? 11 : gStory ? 16 : gNextStage > 0 ? 10 : 7;
		}
	} else if (state == 14) { // (OnGameOver: SwitchToContext(GameOverMenu, 1 s black): faded out, the switch)
		if (gContextSwitched) {
			gContextSwitching = gContextSwitched = false;
			saveAchievements();
			state = 15;
		}
	}
	return state;
}

// Draws the heightmap over the stage: walls red, raised ground yellow, pits blue.
static void drawCollision(const Stage* st, float viewX, float viewY)
{
	const TstgHeader* h = st->hdr;
	int ts = h->hmTileSize;
	for (int ty = (int)viewY / ts; ty <= (int)(viewY + 240) / ts && ty < h->hmHeight; ty++) {
		for (int tx = (int)viewX / ts; tx <= (int)(viewX + 400) / ts && tx < h->hmWidth; tx++) {
			int16_t height;
			uint16_t flags;
			if (!stageCell(st, tx, ty, &height, &flags))
				continue;
			u32 color;
			if (height >= TSTG_HM_WALL_HEIGHT)
				color = C2D_Color32(255, 40, 40, 90);
			else if (height <= TSTG_HM_PIT_HEIGHT)
				color = C2D_Color32(40, 80, 255, 110);
			else if (height > 0)
				color = C2D_Color32(255, 220, 0, (u8)(60 + (height > 120 ? 120 : height)));
			else
				continue;
			C2D_DrawRectSolid(tx * ts - viewX, ty * ts - viewY, 0.9f, ts, ts, color);
		}
	}
}

static int findStageIndex(char* const* paths, int count, const char* needle)
{
	for (int i = 0; i < count; i++)
		if (strstr(paths[i], needle))
			return i;
	return 0;
}

// The level file for a stage: level/<the stage's folder>.lvl.
// ---- Sound ----

// The scene's random generator for the sounds' picks (the game's shared one).
static int audioRandInt(void* ctx, const char* site, int start, int end) { return sceneRandomInt(ctx, site, start, end); }
static float audioRandFloat(void* ctx, const char* site, float start, float end)
{
	return sceneRandomFloat(ctx, site, start, end);
}

static void playSoundHook(const char* name) { audioPlayName(name); }
static void playHook(int id) { audioPlay(id, -1); }
static const AudioHooks kAudioHooks = { audioFind, audioIsLooped, playHook, audioStop, audioIsPlaying,
                                        audioPlayMusic, audioStopMusic, audioCurrentMusic };

// Stage's generic level intro line: whether it's still to come, and its retry delay.
static bool  gPlayedLevelIntroVO;
static float gDelayLevelIntroVO = 0.5f;

// ContextManager as a stage starts (DoneLoading once the title card's out): the updates still to come that return
// before the stage's tick (DoneLoading's own, then _justDoneLoading's). Its LoadingState.FadeIn is gContextLoading.
static int gContextSkips;

// DoneLoading: StartContextFadeIn (Stage.ContextFadeIn: the stage's music) and RequestFadeIn(0.3): the stage fades in
// from the title card's black, ContextManager loading until the fade's in.
static void stageContextDoneLoading(Scene* scene)
{
	scenePlayMusic(scene);
	contextFadeIn(0.3f);
	gContextLoading = true;
	gContextSkips = 2;
}

// SwitchToContext from the stage (its game over's: the stage no longer ticked while it fades out over a second, the music
// with it; LoadingState.FadeOut), and its last update (faded out: the next context's load)
static const uint8_t kContextBlack[4] = { 0, 0, 0, 255 };

static void stageSwitchToContext(float duration)
{
	contextFadeOut(duration, kContextBlack);
	gContextFade.requestFadeOut = false;
	audioStopMusic(duration); // (fadeOutMusic)
	gContextSwitching = true;
	gContextSwitched = false;
}

// The CutsceneContext's DoneLoading (the stage's endings): RequestFadeIn(0.3) from the switch's black, ContextManager
// loading (the animations' sounds off) until it's in; that update and the next return before the context's tick
static void cutsceneContextDoneLoading(void)
{
	contextFadeIn(0.3f);
	gContextLoading = true;
	gContextSkips = 2;
}

// ContextManager.Tick's part before the stage's: true when it returns first (the stage and its HUD not ticked, a START
// press then lost): the load's last two updates, and the one after the fade-in's in (LoadingState.None from then on).
// Otherwise its fade ticks on, paused or not.
static bool stageContextTick(void)
{
	if (gContextSkips > 0) {
		gContextSkips--;
		return true;
	}
	if (gContextFade.changed && gContextFade.state == FADER_FADED_OUT && gContextSwitching && !gContextFade.requestFadeOut) {
		gContextSwitched = true; // (SwitchToContext's switch: this update the next context's load)
		return false;
	}
	if (gContextFade.changed && gContextFade.state == FADER_FADED_IN) {
		gContextFade.requestFadeOut = false;
		if (gContextLoading) {
			gContextLoading = false;
			return true;
		}
	}
	contextFadeTick(FRAME_TIME);
	return false;
}

// A level's sounds: its bank (sound/<level>.bnk) and the player character's (sound/<its animation folder>.bnk),
// every sound's state fresh, and its stage music (Stage.Init: Scene2d.PlayMusic).
// A level's sound bank: its file's name (level/Stage_01.lvl: Stage_01)
static void levelBankName(const char* levelPath, char* name, size_t max)
{
	const char* base = strrchr(levelPath, '/');
	base = base ? base + 1 : levelPath;
	snprintf(name, max, "%.*s", (int)strcspn(base, "."), base);
}

// The level's sound bank and the character's (its animation folder, anim/Players/<Folder>/<Folder>.anm), the last
// level's freed first. Done before anything else of the level loads: a bank is one block of several MB, which the
// last one's hole (with the stage's sheets around it) may not hold.
static void loadLevelBanks(const char* levelPath, const char* charAnimSet)
{
	char name[64], folder[64] = "";
	levelBankName(levelPath, name, sizeof(name));
	const char* p = strstr(charAnimSet, "Players/");
	if (p) {
		p += 8;
		snprintf(folder, sizeof(folder), "%.*s", (int)strcspn(p, "/"), p);
	}
	// (another level's: its bank goes, the character's stays: their sounds in common are the same)
	if (!audioBankLoaded(name))
		audioFreeBanksExcept(folder[0] ? folder : NULL);
	audioLoadBank(name);
	if (folder[0])
		audioLoadBank(folder);
	// (co-op: P2's character's too, another character's)
	p = gSecondPlayerSet ? strstr(gSecondPlayerSet, "Players/") : NULL;
	if (p) {
		char second[64];
		p += 8;
		snprintf(second, sizeof(second), "%.*s", (int)strcspn(p, "/"), p);
		if (strcmp(second, folder))
			audioLoadBank(second);
	}
}

static void startLevelAudio(Scene* s, const char* levelPath, const char* charAnimSet)
{
	audioStopMusic(0);
	char name[64];
	levelBankName(levelPath, name, sizeof(name));
	audioResetAll();
	AudioRandom r = { audioRandInt, audioRandFloat, s };
	audioSetRandom(&r);
	loadLevelBanks(levelPath, charAnimSet); // (loaded at the level's start: here only if they didn't fit then)
	char txt[96];
	snprintf(txt, sizeof(txt), "sound/%s.txt", name);
	size_t size;
	char* raw = dataReadFile(txt, &size);
	if (raw) {
		char t[256];
		size_t n = size < sizeof(t) - 1 ? size : sizeof(t) - 1;
		memcpy(t, raw, n);
		t[n] = 0;
		free(raw);
		char music[64] = "", intro[64] = "";
		char* m = strstr(t, "music=");
		char* i = strstr(t, "musicIntro=");
		char* skip = strstr(t, "skipGenericIntroVO=");
		// Stage.Reset: the generic intro line plays at the stage's chance (the draw is the game's, played or not)
		gPlayedLevelIntroVO = (skip && skip[19] == '1') ||
		                      sceneRandomInt(s, "Stage.Reset", 0, 100) > gSettings.levelIntroChangeToPlay;
		gDelayLevelIntroVO = 0.5f;
		if (m)
			sscanf(m + 6, "%63[^\r\n]", music);
		if (i)
			sscanf(i + 11, "%63[^\r\n]", intro);
		snprintf(s->music, sizeof(s->music), "%s", music);
		snprintf(s->musicIntro, sizeof(s->musicIntro), "%s", intro);
		// (it starts once the title card is over: Stage.ContextFadeIn's Scene2d.PlayMusic)
	}
}

static void levelPathFor(const char* stagePath, char* out, size_t size)
{
	const char* end = strrchr(stagePath, '/');
	const char* start = end;
	while (start && start > stagePath && start[-1] != '/')
		start--;
	if (!end || !start)
		snprintf(out, size, "level/none.lvl");
	else
		snprintf(out, size, "level/%.*s.lvl", (int)(end - start), start);
}

// The 3DS shows a 400x240 window of the game camera's 480x270 frame: centered, sliding toward an edge
// only as far as needed to keep the player's sprite in view. (A 3DS-only presentation choice; gameplay
// uses the full frame, as in the original.)
typedef struct {
	float slideX, slideY; // unrounded top-left within the frame
	float x, y;           // the view actually drawn, in whole pixels
} ScreenView;

// Character.Position's setter: its shadow's floor (and a rider's board's) the body's floor height, or with the body
// off (a cutscene's player) the playfield's height where it is
static float shadowFloorHeight(const Character* c)
{
	if (c->bodyEnabled || !c->scene || !c->scene->map)
		return c->floorHeight;
	return (float)physicsHeightAt(c->scene->map, c->obj.pos.x, c->obj.pos.y, NULL);
}

static void viewUpdate(ScreenView* v, const StageCamera* cam, const Stage* st, const Player* pl, bool snap)
{
	float wantX = cam->x + (CAMERA_FRAME_W - 400) / 2.0f, wantY = cam->y + (CAMERA_FRAME_H - 240) / 2.0f;
	if (pl) { // (before the player's in: the camera frame's middle)
		const Vec3 p = pl->c.obj.pos;
		float x = p.x, feet = p.y - shadowFloorHeight(&pl->c), head = p.y - p.z - VIEW_HEAD_ROOM;
		if (x - VIEW_SIDE_ROOM < wantX) wantX = x - VIEW_SIDE_ROOM;
		if (x + VIEW_SIDE_ROOM > wantX + 400) wantX = x + VIEW_SIDE_ROOM - 400;
		if (feet + VIEW_FEET_ROOM > wantY + 240) wantY = feet + VIEW_FEET_ROOM - 240;
		if (head < wantY) wantY = head;
	}
	wantX = fminf(fmaxf(wantX, cam->x), cam->x + CAMERA_FRAME_W - 400);
	wantY = fminf(fmaxf(wantY, cam->y), cam->y + CAMERA_FRAME_H - 240);
	// (the slide is the window's place in the frame: the camera's own moves, its cuts too, carry it at once, so it never
	// shows what the game's camera doesn't)
	float k = snap ? 1.0f : 1.0f - expf(-VIEW_FOLLOW * FRAME_TIME);
	v->slideX += (wantX - cam->x - v->slideX) * k;
	v->slideY += (wantY - cam->y - v->slideY) * k;
	// Whole pixels only, so the 1:1 art never shimmers.
	v->x = roundf(fminf(fmaxf(cam->x + v->slideX, 0), fmaxf(st->hdr->playfieldW - 400.0f, 0)));
	v->y = roundf(fminf(fmaxf(cam->y + v->slideY, 0), fmaxf(st->hdr->playfieldH - 240.0f, 0)));
}

// GameObject2d.IsInsidePit as drawing sees it (Actor2d: its body's; Player: in a cutscene without a body, under the
// ground), unless the stage doesn't draw the pits (DisablePitRendering)
static bool actorInsidePit(const Character* c)
{
	if (c->scene && c->scene->disablePitRendering)
		return false;
	if (c->obj.kind == OBJ_PLAYER && !c->bodyEnabled && c->state == PLAYER_STATE_CUTSCENE)
		return c->obj.pos.z < 0;
	return c->col.insidePit;
}

// The tinted flash (hurt flash, death flash and dim) on an actor. Only its AlphaBlend mode, lerp(sprite, color, alpha),
// maps onto the 3DS's tint as is; Flash mode goes through anim.c's luminance stage.
static void actorFlash(const TintedFlash* f, StageActor* out)
{
	uint8_t color[4], mode;
	bool flashing = flashCurrent(f, color, &mode);
	if (flashing && mode == FLASH_MODE_ALPHA_BLEND && color[3]) {
		out->tinted = true;
		out->tint = C2D_Color32(color[0], color[1], color[2], 255);
		out->tintBlend = color[3] / 255.0f;
	} else if (flashing && mode == FLASH_MODE_FLASH && color[3]) {
		// Flash mode (the hurt, heal and super jump flashes): each pixel toward min(its lightness + the color, 1)
		// (anim.c animBeginFlash).
		out->tinted = true;
		out->flashMode = true;
		out->tint = C2D_Color32(color[0], color[1], color[2], 255);
		out->tintBlend = color[3] / 255.0f;
	} else if (flashing && mode == FLASH_MODE_TRAIL) { // (the specials' flash: anim.c animBeginTrail)
		out->trailMode = true;
		memcpy(out->trailColor, color, 4);
	}
}

// A character as drawn by Character.Render: its animator (unless hidden or blinking), its weapon over it,
// and its shadow.
static bool characterActor(const Character* c, int row, bool shadow, StageActor* out)
{
	if (!c->visible || c->invisibleFromBlinking || !c->anim.visible)
		return false;
	const AnimSet* set = sheetSet(c->anim.set, row);
	if (!set)
		return false;
	*out = (StageActor){
		.set = set,
		.frame = animatorFrame(&c->anim),
		.x = c->obj.pos.x + c->animOffset.x, .y = c->obj.pos.y + c->animOffset.y, .z = c->obj.pos.z + c->animOffset.z,
		.flipX = c->obj.flipped,
		.scale = c->scale, // (Character.Scale: the animator and its equipment)
		.rotation = c->animRotation,
		.layer = c->renderLayer,
		.inPit = actorInsidePit(c),
		.shadow = shadow && c->shadowVisible && !charHasFlyingVehicle(c), // (a hover board's rider: none)
		.floorHeight = shadowFloorHeight(c),
	};
	if (c->hasEquip && c->equip.visible && (out->overlaySet = sheetSet(c->equip.set, OBJECT_PALETTE))) {
		out->overlayFrame = animatorFrame(&c->equip);
		if (out->shadow) { // (RenderShadowLayers: _shadowEquipment, its weapon's silhouette with its own)
			out->shadowEquipSet = out->overlaySet;
			out->shadowEquipFrame = out->overlayFrame;
		}
	}
	// (the hover board stage: every shadow of the level's default type a reticle)
	if (out->shadow && c->scene && c->scene->allowSpawningOverPits)
		actorShadowBlob(c, out, true);
	// (Character._overlayAnimator, when it's shown: its own frame from the character's sheets)
	if (c->overlay.visible && c->overlay.set && (out->charOverlaySet = sheetSet(c->overlay.set, row))) {
		out->charOverlayFrame = animatorFrame(&c->overlay);
		out->charOverlayDX = c->overlayOffset.x;
		out->charOverlayDY = c->overlayOffset.y - c->overlayOffset.z;
	}
	if (c->animShade[0] | c->animShade[1] | c->animShade[2]) // (Animator.AnimColor: a cutscene's ColorFade, its main frame only)
		out->multiply = C2D_Color32(255 - c->animShade[0], 255 - c->animShade[1], 255 - c->animShade[2], 255);
	actorFlash(&c->flash, out);
	return true;
}

// Survival: a mutated player (Player.Render's ShouldRenderMutation part: PlayerMutation.Render, BebopMutation.Render)
// drawn as its mutation: that animator where the player is, facing its way, in its own flash, its outline in the hero's
// menu color pulsing, the outline trail under it; its shadow (PlayerMutation.RenderShadow: the mutation's frame where
// the player's would be; the player's own isn't drawn while mutated). Bebop's gun glow is the second actor (`glow`,
// priority 0 of Render(): over everything). Returns false when the player is drawn as itself.
static bool mutationActor(const Player* p, StageActor* a, StageActor* glow, bool* hasGlow)
{
	*hasGlow = false;
	static const TchrCharacter* lastChr;
	static uint8_t menu[4];
	if (p->chr != lastChr) {
		lastChr = p->chr;
		if (!p->chr || !frontendCharMenuColor(p->chr->name, menu))
			menu[0] = menu[1] = menu[2] = menu[3] = 255;
	}
	PlayerMutationDraw d;
	if (!playerMutationDraw(p, menu, &d))
		return false;
	const AnimSet* set = d.anim->visible ? sheetSet(d.anim->set, OBJECT_PALETTE) : NULL; // (its CurrentAnimationTextureID 1)
	if (!set)
		return true; // (nothing of it shows: nor does the player)
	const Character* c = &p->c;
	*a = (StageActor){
		.set = set,
		.frame = animatorFrame(d.anim),
		.x = c->obj.pos.x + c->animOffset.x, .y = c->obj.pos.y + c->animOffset.y, .z = c->obj.pos.z + c->animOffset.z,
		.flipX = c->obj.flipped,
		.layer = c->renderLayer,
		.inPit = actorInsidePit(c),
		.shadow = c->shadowVisible,
		.floorHeight = shadowFloorHeight(c),
		.outline = true,
		.outlineColor = C2D_Color32(d.outline[0], d.outline[1], d.outline[2], 255),
		.outlineGhostCount = d.ghostCount,
	};
	for (int k = 0; k < d.ghostCount; k++)
		a->outlineGhosts[k] = (__typeof__(a->outlineGhosts[0])){ d.ghosts[k].frame, d.ghosts[k].x, d.ghosts[k].y,
		                                                       d.ghosts[k].flipped,
		                                                       C2D_Color32(d.ghosts[k].color[0], d.ghosts[k].color[1],
		                                                                   d.ghosts[k].color[2], 255) };
	actorFlash(d.flash, a);
	const AnimSet* gs = d.blastFX ? sheetSet(d.blastFX->set, OBJECT_PALETTE) : NULL;
	if (gs) {
		*glow = (StageActor){ .set = gs, .frame = animatorFrame(d.blastFX), .x = d.blastX, .y = d.blastY, .z = 0,
		                      .layer = "HUD" };
		*hasGlow = true;
	}
	return true;
}

// A rider's board (Character.RenderFlat): where the shadow is, plus its offset (RefreshVehicleAnimationForRender,
// which is what places the board for the game too).
static void boardActor(Character* c, int row, StageActor* a)
{
	float floor = charHasFlyingVehicle(c) ? 0 : fmaxf(shadowFloorHeight(c), 0); // (a hover board's shadow: floor height 0)
	if (!charVehicleRefreshForRender(c, c->obj.pos.x, c->obj.pos.y - floor))
		return;
	const CharVehicle* v = &c->vehicle;
	if (!(a->boardSet = sheetSet(v->anim.set, row)))
		return;
	a->boardFrame = animatorFrame(&v->anim);
	a->boardX = v->animPos[0];
	a->boardY = v->animPos[1];
	a->boardFlipX = v->animFlipped;
	if (a->shadow && !charHasFlyingVehicle(c)) { // (RenderShadowLayers: the shadow's source the board for a pass)
		a->shadowVehicleSet = a->boardSet;
		a->shadowVehicleFrame = a->boardFrame;
		a->shadowVehicleFlipX = a->boardFlipX;
	}
	// (Character.RenderFlat: its back spark first, its FX's animator shown for that draw only)
	const FX* sp = v->sparkBack;
	if (sp && sp->obj.active && sp->anim.set && (a->boardSparkSet = sheetSet(sp->anim.set, FX_PALETTE))) {
		a->boardSparkFrame = animatorFrame(&sp->anim);
		a->boardSparkX = sp->obj.pos.x;
		a->boardSparkY = sp->obj.pos.y - sp->obj.pos.z;
	}
}

// Rectangle.Raycast: the segment from (x0, y0) to (x1, y1) touches the rectangle
static bool segmentTouchesRect(float x0, float y0, float x1, float y1, Rect r)
{
	float t0 = 0, t1 = 1, dx = x1 - x0, dy = y1 - y0;
	const float p[4] = { -dx, dx, -dy, dy };
	const float q[4] = { x0 - (float)r.x, (float)(r.x + r.w) - x0, y0 - (float)r.y, (float)(r.y + r.h) - y0 };
	for (int i = 0; i < 4; i++) {
		if (p[i] == 0) {
			if (q[i] < 0)
				return false;
			continue;
		}
		float t = q[i] / p[i];
		if (p[i] < 0) {
			if (t > t1)
				return false;
			if (t > t0)
				t0 = t;
		} else {
			if (t < t0)
				return false;
			if (t < t1)
				t1 = t;
		}
	}
	return true;
}

// Laser.StateAttack's Render: for each character the beam's sprite rays (300 pixels down its angle, 32 left and 40
// right of it) cross, the beam's frame below that character's depth again, just behind the character, so the beam
// shows in front of what's behind them. The actors go after out[n] (the laser's own); returns the last one's index.
static int laserBeamActors(const Scene* s, const StaticHazard* h, const AnimSet* set, StageActor* out, int n, int max)
{
	const Vec3 P = h->obj.pos;
	const TanmFrame* f = &h->anim.set->frames[animatorFrame(&h->anim)];
	float dx = (float)cos((double)h->data->beamAngle), dy = (float)sin((double)h->data->beamAngle); // (Vector2FromAngle)
	if (fabsf(dx) < 1e-7f)
		dx = 0;
	if (fabsf(dy) < 1e-7f)
		dy = 0;
	float sy = P.y - P.z, lx = P.x - 32, rx = P.x + 40;
	for (int i = 0; i < s->objectCount && n + 1 < max; i++) {
		const SceneObject* o = s->objects[i];
		if (!o->active || (o->kind != OBJ_PLAYER && o->kind != OBJ_ENEMY && o->kind != OBJ_BREAKABLE))
			continue;
		const Character* c = (const Character*)o;
		if (!c->anim.set)
			continue;
		const TanmFrame* cf = &c->anim.set->frames[animatorFrame(&c->anim)];
		Rect r = { cf->rectX, cf->rectY, cf->rectW, cf->rectH }; // (Animator.GetCurrentFrameRect)
		if (o->flipped)
			r.x = -r.w - r.x;
		r.x += (int)(o->pos.x + c->animOffset.x);
		r.y += (int)((o->pos.y + c->animOffset.y) - (o->pos.z + c->animOffset.z));
		if (!segmentTouchesRect(lx, sy, lx + dx * 300, sy + dy * 300, r) &&
		    !segmentTouchesRect(rx, sy, rx + dx * 300, sy + dy * 300, r))
			continue;
		if (o->pos.y < P.y) // (the game asserts this doesn't happen)
			continue;
		float rows = roundf(o->pos.y - P.y + (float)f->rectY);                          // (the source's first row)
		float size = roundf((float)f->rectH - (o->pos.y - P.y - (float)f->rectY) + P.z); // (its size, both ways)
		float top = sy + (float)f->rectY + (float)f->rectH - size;                       // (where it's drawn)
		float w = fminf(fmaxf(size, 0), (float)f->rectW), hgt = fminf(fmaxf(size, 0), (float)f->rectH);
		if (w <= 0 || hgt <= 0)
			continue;
		float originY = top - (float)f->rectY - rows; // (the frame placed so that row lands at top)
		float depth = o->pos.y - 0.0001f;
		n++;
		out[n] = (StageActor){ .set = set, .frame = animatorFrame(&h->anim), .x = P.x, .y = depth, .z = depth - originY,
		                       .layer = c->renderLayer, .clipped = true, .clipL = P.x + (float)f->rectX, .clipT = top,
		                       .clipR = P.x + (float)f->rectX + w, .clipB = top + hgt };
	}
	return n;
}

// Everything in the scene to draw, in its list order.
// The warning icons placed in a stage (WarningRightFX: the board stages' "something's coming"), pinned by the game
// to its 480-wide camera frame's edge; the 3DS's 400-wide view of the frame (ScreenView, where it is this frame)
// shows them as far from its own edge (drawing only)
static float warningScreenX(const Scene* s, float x)
{
	float cx = s->camera->x;
	return x > cx + CAMERA_FRAME_W / 2.0f ? x - (cx + CAMERA_FRAME_W) + (gViewX + 400.0f) : x - cx + gViewX;
}

// The kinds sceneActors draws (its cases below: objects of the others aren't read)
#define KIND_BIT(k) (1u << (k))
_Static_assert(OBJ_SURVIVAL_PORTAL < 32, "the drawn kinds are a 32-bit mask");
static const uint32_t kDrawnKinds =
	KIND_BIT(OBJ_PLAYER) | KIND_BIT(OBJ_ENEMY) | KIND_BIT(OBJ_BREAKABLE) | KIND_BIT(OBJ_LEATHERHEAD_TRAP) |
	KIND_BIT(OBJ_FIRE_LINK_PARTICLE) | KIND_BIT(OBJ_VACUUM_PORTAL) | KIND_BIT(OBJ_MOUSER_FACTORY) |
	KIND_BIT(OBJ_BAXTER_LASER) | KIND_BIT(OBJ_FROG_COASTER) | KIND_BIT(OBJ_HAZARD) | KIND_BIT(OBJ_PROJECTILE) |
	KIND_BIT(OBJ_FX) | KIND_BIT(OBJ_PARTICLEFX) | KIND_BIT(OBJ_BASICANIM) | KIND_BIT(OBJ_PICKUP) |
	KIND_BIT(OBJ_STATIC_HAZARD) | KIND_BIT(OBJ_SPAWN_COORDINATOR) | KIND_BIT(OBJ_AUTOSCROLL) | KIND_BIT(OBJ_SPAWNER) |
	KIND_BIT(OBJ_SURVIVAL_PORTAL);

// (survival's, game_survival.inl's: a survival dimension drawn, its foreground's fade, its stage)
static bool         gSurvActive;
static float        gSurvForegroundAlpha;
static const Stage* gSurvStage;
static bool survForegroundLayer(const Stage* st, const char* layer);

// SurvivalPortal.Render's icons: where the reward's icon (and its "x<amount>") floats, its anchor 0 (facing as the
// portal), up and down by its floating step; ICON_WITH_AMOUNT_OFFSET's X with an amount (its text's at AMOUNT_OFFSET)
static bool survivalPortalIconAt(const SurvivalPortal* p, float* x, float* y, float* z)
{
	const SceneObject* o = &p->obj;
	if (!o->visibleOnScreen || !p->visible || !p->anim.set || !p->anim.visible)
		return false;
	const TanmFrame* fr = &p->anim.set->frames[animatorFrame(&p->anim)];
	float ax = 0, ay = 0;
	if (fr->anchorCount > 0) {
		ax = (float)p->anim.set->anchors[fr->anchorFirst].x;
		ay = (float)p->anim.set->anchors[fr->anchorFirst].y;
	}
	*x = o->pos.x + (o->flipped ? -ax : ax);
	*y = o->pos.y + (float)p->floatingIconStep; // (Vector3.UnitY * step: down the screen)
	*z = o->pos.z - ay;
	return true;
}

// ParticleFX.Render: each live particle drawn on its own (they sort by their own Y), added at out[n]; returns the new n
static int particleActors(const ParticleFX* pfx, StageActor* out, int n, int max)
{
	for (int k = 0; k < pfx->systemCount; k++) {
		const ParticleSystem* sys = &pfx->systems[k];
		for (int j = 0; j < sys->particleCount && n < max; j++) {
			const Particle* pt = &sys->particles[j];
			if (!pt->active || pt->shouldRelease || !particleVisible(pt) || !pt->anim.set)
				continue;
			const AnimSet* set = sheetSet(pt->anim.set, FX_PALETTE);
			if (!set)
				continue;
			Vec3 pos = particlePosition(sys, pt);
			out[n++] = (StageActor){ .set = set, .frame = animatorFrame(&pt->anim), .x = pos.x, .y = pos.y, .z = pos.z,
			                         .flipX = pt->animFlipX, .flipY = pt->animFlipY, .rotation = pt->animRotation,
			                         .layer = particlePriority(pt) };
		}
	}
	return n;
}

static __attribute__((noinline)) StageActor* actorSlotAgain(StageActor* out, int n) { return out + n; }

// The draw list's entry n, checked. On the console (Stage 15, the PizzaMonster ground below, three times at the same
// spot) its address came out as the list's plus &gPriorityDY: the multiply's result (n * the entry's size) never
// reached the add, a value no code path gives. Not the game's doing, but tied to the instructions there, so: the
// address made opaque to the compiler (it can't drop the check) and, out of the list, worked out again (out of line)
// and noted in the playtest log.
static inline StageActor* actorSlot(StageActor* out, int n, int max)
{
	StageActor* p = out + n;
	__asm__ volatile("" : "+r"(p));
	uintptr_t off = (uintptr_t)p - (uintptr_t)out;
	if (off >= (uintptr_t)max * sizeof *out || off % sizeof *out) {
		StageActor* again = actorSlotAgain(out, n);
		playlogNote("GUARD sceneActors: entry %d came out at %p, not %p (the list at %p)", n, (void*)p, (void*)again,
		            (void*)out);
		p = again;
	}
	return p;
}

// An actor drawn plainly: its frame alone, untinted, unscaled, unturned, opaque (stageDraw's actor drawing comes down to
// fadeEnd and animDrawFrameTinted with no tint), with nothing else to draw (no shadow, board, overlays, afterimages)
static bool actorPlain(const StageActor* a)
{
	return !a->underlaySet && !a->overlaySet && !a->charOverlaySet && !a->rankSet && !a->vfxSet && !a->boardSet &&
	       !a->boardSparkSet && !a->shadow && !(a->alpha > 0 && a->alpha < 1) && !a->colorFade && !a->ghostCount &&
	       !a->outlineGhostCount && !a->outline && !a->hidden && !a->clipped && !a->flipY && (a->scale <= 0 || a->scale == 1) &&
	       a->rotation == 0 && !a->multiply && !a->tinted && !a->flashMode && !a->trailMode;
}

static int sceneActors(const Scene* s, StageActor* out, int max)
{
	int n = 0;
	for (int i = 0; i < s->objectCount && n < max; i++) {
		if (!(kDrawnKinds & KIND_BIT(sceneKindAt(s, i))))
			continue;
		const SceneObject* o = s->objects[i];
		if (!o->active)
			continue;
		StageActor* a = &out[n];
		bool ok = false;
		switch (o->kind) {
		case OBJ_PLAYER: {
			const Player* p = (const Player*)o;
			// Player.RenderSurvivalGameOver: survival's game over lightmote (its overlay animator, where the mote is, in
			// its palette), at its priority less 1e-5 (just in front of it)
			if (p->survivalGameOverActive && p->lightmote.set && p->lightmote.visible && n + 1 < max) {
				const AnimSet* ls = sheetSet(p->lightmote.set, paletteOf(p));
				if (ls) {
					float sy = p->c.obj.pos.y + 0.001f;
					out[n++] = (StageActor){ .set = ls, .frame = animatorFrame(&p->lightmote), .x = p->lightmotePos.x,
					                         .y = sy, .z = sy - (p->lightmotePos.y - p->lightmotePos.z),
					                         .flipX = p->c.obj.flipped, .layer = p->c.renderLayer };
					a = &out[n];
				}
			}
			StageActor glow;
			bool hasGlow = false;
			if (playerIsMutationApplied(p) && mutationActor(p, a, &glow, &hasGlow)) {
				// (drawn as its mutation; its VFX layer still drawn where it is, in its palette: Player.Render)
				ok = a->set != NULL;
				if (ok && p->vfxLayer.visible && (a->vfxSet = sheetSet(p->vfxLayer.set, paletteOf(p)))) {
					a->vfxFrame = animatorFrame(&p->vfxLayer);
					a->vfxBehind = p->vfxBehind;
				}
				if (ok && hasGlow && n + 1 < max) {
					n++;
					out[n] = glow;
					a = &out[n];
				}
				break;
			}
			ok = characterActor(&p->c, paletteOf(p), true, a);
			if (ok && playerIsMutationApplied(p)) // (ShouldRenderPrimaryShadow: none while mutated, the morph's frames)
				a->shadow = false;
			// (squished, state 81: AnimatorOrientation Flat, drawn in the flat pass at _squishedRenderPriority, the
			// main ground's layer: under every standing thing)
			if (ok && p->drawFlat)
				a->layer = "BG/Main Ground";
			if (ok)
				boardActor((Character*)&p->c, DEFAULT_PALETTE, a);
			// (OverlayComponent.Render: the player's texture, its palette row: Mondo's skateboard in his costume)
			if (ok && p->underlayVisible && (a->underlaySet = sheetSet(p->underlay.set, paletteOf(p)))) {
				a->underlayFrame = animatorFrame(&p->underlay);
				a->underlayOver = p->underlayOver;
			}
			// Character.Render: the special trail's afterimages.
			if (ok) {
				PlayerTrailGhost g[3];
				int ng = playerTrailGhosts(p, g, 3);
				for (int k = 0; k < ng; k++)
					a->ghosts[k] = (__typeof__(a->ghosts[0])){ g[k].frame, g[k].x, g[k].y, g[k].flipped,
					                                           C2D_Color32(g[k].color[0], g[k].color[1], g[k].color[2], g[k].color[3]) };
				a->ghostCount = ng;
			}
			// Player.Render: the VFX layer, at the player's animation position and palette.
			// (Player.Render: the VFX layer in the player's texture too)
			if (ok && p->vfxLayer.visible && (a->vfxSet = sheetSet(p->vfxLayer.set, paletteOf(p)))) {
				a->vfxFrame = animatorFrame(&p->vfxLayer);
				a->vfxBehind = p->vfxBehind;
				// (in the infinite ninja power flash, the flash's own draw of it)
				a->vfxTinted = p->c.flash.active && p->c.flash.anim == &p->infiniteNinjaPowerFlash;
			}
			break;
		}
		case OBJ_ENEMY: {
			// (its CurrentAnimationTextureID: its ShaderPaletteIndex, or survival's rank's)
			ok = characterActor((const Character*)o, ((const Enemy*)o)->paletteIndex, true, a);
			int selfIndex = n; // (its own actor, for what's set on it below)
			{ // Knucklehead.RenderShadow: its drop's shadow, drawn with its animator stopped too (Character.RenderShadow
			  // asks ShouldRenderShadow, not the animator's Visible), at its floor, in Dropactive's frame
				const Character* kc = (const Character*)o;
				bool pinned;
				int over;
				if (enemyKnuckleheadShadow((const Enemy*)o, &pinned, &over)) {
					if (!ok && kc->visible && !kc->invisibleFromBlinking && !kc->anim.visible && kc->shadowVisible &&
					    o->visibleOnScreen && kc->anim.set) {
						const AnimSet* ks = sheetSet(kc->anim.set, ((const Enemy*)o)->paletteIndex);
						if (ks) {
							*a = (StageActor){ .set = ks, .frame = animatorFrame(&kc->anim), .x = o->pos.x, .y = o->pos.y,
							                   .z = o->pos.z, .hidden = true, .shadow = true,
							                   .floorHeight = shadowFloorHeight(kc), .layer = kc->renderLayer };
							ok = true;
						}
					}
					// (only _shadow's: _shadowEquipment, the walker's, keeps the object position the Position setter gave
					// it, up where the walker is: stage.c's drawShadow)
					if (ok && pinned) {
						a->hasShadowZ = true;
						a->shadowZ = kc->floorHeight;
						a->floorHeight = kc->floorHeight;
					}
					if (ok && over >= 0) { // (GetDrawArguments: the override animation at the current frame, clamped)
						const TanmAnim* oa = &kc->anim.set->anims[over];
						int k = kc->anim.frame < (int)oa->frameCount ? kc->anim.frame : (int)oa->frameCount - 1;
						a->hasShadowFrame = oa->frameCount > 0;
						a->shadowFrame = oa->firstFrame + (uint32_t)(k > 0 ? k : 0);
						// (_shadowEquipment's: the equipment's own Dropactive, at the equipment animator's frame)
						int eo = a->shadowEquipSet && kc->equip.set ? animFind(kc->equip.set, "Dropactive") : -1;
						if (eo >= 0 && kc->equip.set->anims[eo].frameCount > 0) {
							const TanmAnim* ea = &kc->equip.set->anims[eo];
							int ek = kc->equip.frame < (int)ea->frameCount ? kc->equip.frame : (int)ea->frameCount - 1;
							a->shadowEquipFrame = ea->firstFrame + (uint32_t)(ek > 0 ? ek : 0);
						}
					}
				}
			}
			if (ok)
				a->overlayBehind = enemyEquipmentBehind((const Enemy*)o); // (EquipmentRenderInFront)
			{ // Enemy.RenderCustomOverlay: survival's rank armor (its OverlayComponent: shown, the enemy drawn)
				const Enemy* re = (const Enemy*)o;
				if (ok && !a->hidden && re->rankOverlaySet && re->rankOverlay.visible &&
				    (a->rankSet = sheetSet(re->rankOverlaySet, re->rankOverlayPalette)))
					a->rankFrame = animatorFrame(&re->rankOverlay);
			}
			if (ok && ((const Character*)o)->textureFade > 0) { // (Character.SetTextureColor: survival's boss fade)
				float fade = ((const Character*)o)->textureFade;
				if (fade >= 1) {
					a->hidden = true; // (its shadow stays: the color is only its animators')
					a->overlaySet = NULL;
					a->charOverlaySet = NULL;
				} else {
					a->alpha = 1 - fade;
					a->colorFade = true;
				}
			}
			{ // PizzaMonster.Render: its ground animation (where it last played it) at its priority - 1e-5, just in front of
			  // it (its flash's copy at its own priority, behind that: hidden)
				bool gf;
				Vec3 gp;
				const Animator* g = enemyPizzaMonsterGround((const Enemy*)o, &gf, &gp);
				const AnimSet* gs = g && o->visibleOnScreen ? sheetSet(g->set, ((const Enemy*)o)->data->e.shaderPaletteIndex) : NULL;
				if (gs && n + 1 < max) {
					if (ok)
						n++;
					float gy = o->pos.y + 1e-5f * gPriorityDY;
					StageActor* ga = actorSlot(out, n, max);  // (see actorSlot: where the console crashed)
					*ga = (StageActor){ .set = gs, .frame = animatorFrame(g), .x = gp.x, .y = gy, .z = gy - (gp.y - gp.z),
					                    .flipX = gf };
					if (!ok) { // (the monster itself isn't drawn: the ground animation in its place)
						ok = true;
					}
					a = ga;
				}
			}
			{ // Shredder.Render (a clone): its aura's copies first, tinted its color (the Trail flash), under it
				float off[4][2], al[4];
				uint32_t rgba;
				int na = ok ? enemyShredderCloneAura((const Enemy*)o, off, al, 4, &rgba) : 0;
				for (int k = 0; k < na && n + 1 < max; k++) {
					StageActor copy = *a;
					copy.x += off[k][0];
					copy.y -= 0.001f * (float)(k + 1); // (2D offsets: along X and up the screen)
					copy.z -= off[k][1];
					copy.alpha = al[k];
					copy.shadow = false;
					copy.overlaySet = NULL;
					copy.charOverlaySet = NULL;
					copy.tinted = true;
					copy.tint = C2D_Color32(rgba & 0xff, (rgba >> 8) & 0xff, (rgba >> 16) & 0xff, 255);
					copy.tintBlend = (float)((rgba >> 24) & 0xff) / 255.0f;
					copy.flashMode = false;
					n++;
					out[n] = out[n - 1];
					out[n - 1] = copy;
					a = &out[n];
				}
			}
			if (ok)
				boardActor((Character*)o, ((const Enemy*)o)->data->e.shaderPaletteIndex, a);
			// SuperShredder.Render (Character's): his dash's trail
			if (ok) {
				extern int enemySuperShredderTrailGhosts(const Enemy* e, PlayerTrailGhost* out, int max);
				PlayerTrailGhost g[3];
				int ng = enemySuperShredderTrailGhosts((const Enemy*)o, g, 3);
				if (!ng) { // (MouserModel3's jump attack: Character.Render's trail)
					extern int enemyMouserModel3TrailGhosts(const Enemy* e, PlayerTrailGhost* out, int max);
					ng = enemyMouserModel3TrailGhosts((const Enemy*)o, g, 3);
				}
				for (int k = 0; k < ng; k++)
					a->ghosts[k] = (__typeof__(a->ghosts[0])){ g[k].frame, g[k].x, g[k].y, g[k].flipped,
					                                           C2D_Color32(g[k].color[0], g[k].color[1], g[k].color[2], g[k].color[3]) };
				if (ng)
					a->ghostCount = ng;
			}
			// FootArbalest.Render: its bolt (the ammo animator) over its crossbow, where and as the crossbow is
			const Character* ac = (const Character*)o;
			const AnimSet* ammoSet = ok && ac->ammo && ac->ammo->visible && !a->hidden ? sheetSet(ac->ammo->set, OBJECT_PALETTE) : NULL;
			if (ammoSet && n + 1 < max) {
				StageActor bolt = { .set = ammoSet, .frame = animatorFrame(ac->ammo), .x = a->x, .y = a->y + 0.002f, .z = a->z,
				                    .flipX = a->flipX, .alpha = a->alpha, .scale = a->scale, .layer = a->layer,
				                    .tinted = a->tinted, .tint = a->tint, .tintBlend = a->tintBlend, .flashMode = a->flashMode };
				n++;
				out[n] = bolt;
				a = &out[n];
			}
			// The Tenderizer's gunner (its passenger animator), over it where it is, never flipped
			Character* pc = (Character*)o;
			const AnimSet* paSet = ok && pc->boxAnimator && pc->boxAnimator->visible && !enemyIsMouserModel3((const Enemy*)o)
			                           ? sheetSet(pc->boxAnimator->set, OBJECT_PALETTE) : NULL;
			if (paSet && n + 1 < max) {
				Vec3 pp = { pc->obj.pos.x + pc->animOffset.x, pc->obj.pos.y + pc->animOffset.y, pc->obj.pos.z + pc->animOffset.z };
				pc->boxAnimPos[0] = pp.x; // (Render: _passengerAnimator.SetPosition)
				pc->boxAnimPos[1] = pp.y - pp.z;
				n++;
				out[n] = (StageActor){ .set = paSet, .frame = animatorFrame(pc->boxAnimator), .x = pp.x, .y = pp.y + 0.001f, .z = pp.z };
				a = &out[n];
			}
			// Enemy.Render: the dizzy stars at the frame's "Dizzy" anchor (Bebop dazed or down, a spear-dizzied Foot).
			const Enemy* en = (const Enemy*)o;
			const Character* ec = &en->c;
			const AnimSet* dzSet = ok && en->hasDizzyFX ? sheetSet(en->dizzyFX.set, FX_PALETTE) : NULL;
			if (dzSet && n + 1 < max) {
				const TanmFrame* fr = &ec->anim.set->frames[animatorFrame(&ec->anim)];
				for (uint32_t k = 0; k < fr->anchorCount; k++) {
					const TanmAnchor* an = &ec->anim.set->anchors[fr->anchorFirst + k];
					if (strcmp(animString(ec->anim.set, an->name), "Dizzy") != 0)
						continue;
					float ax = ec->obj.pos.x + ec->animOffset.x + (ec->obj.flipped ? -an->x : an->x);
					float ay = (ec->obj.pos.y + ec->animOffset.y) - (ec->obj.pos.z + ec->animOffset.z) + an->y;
					n++;
					// (_dizzyFX.Render(): priority 0, in front of everything, the foreground too)
					out[n] = (StageActor){ .set = dzSet, .frame = animatorFrame(&en->dizzyFX), .x = ax,
					                       .y = ec->obj.pos.y + 0.01f, .z = ec->obj.pos.y + 0.01f - ay, .layer = "HUD" };
					a = &out[n];
					break;
				}
			}
			// TriceratonEnforcer.Render / Zorax.Render: its shield over it (a damaged one tinted red)
			{
				const Animator* sa;
				Vec3 sp;
				bool sf;
				float dmg;
				const AnimSet* shSet = ok && en->shield && enemyShieldDraw(en, &sa, &sp, &sf, &dmg)
				                           ? sheetSet(sa->set, en->data->e.shaderPaletteIndex) : NULL;
				if (shSet && n + 1 < max) {
					const uint8_t* tc = gSettings.enforcerShieldDamageTintShaderColor;
					// (Color.WithAlpha(damage): FNA's float color truncated to a byte; the flash's amount that over 255)
					int a8 = (int)(dmg * 255.0f);
					n++;
					out[n] = (StageActor){ .set = shSet, .frame = animatorFrame(sa), .x = sp.x, .y = sp.y + 0.001f, .z = sp.z,
					                       .flipX = sf, .layer = a->layer, .tinted = dmg > 0,
					                       .tint = C2D_Color32(tc[0], tc[1], tc[2], 255), .tintBlend = (float)a8 / 255.0f,
					                       .flashMode = true };
					a = &out[n];
					// (and again over that, in the same flash, with EnforcerShieldDamageTextureModulateColor at that alpha,
					// which Renderer.DrawTexture multiplies whole by the alpha again (FNA's Color * float, each channel
					// truncated): premultiplied, that red times the alpha added, what's behind kept times 1 - its square)
					const uint8_t* mc = gSettings.enforcerShieldDamageTextureModulateColor;
					float s = (float)a8 / 255.0f;
					u32 red = C2D_Color32((u8)(mc[0] * s), (u8)(mc[1] * s), (u8)(mc[2] * s), (u8)(a8 * s));
					if (red && n + 1 < max) { // (all of it 0: nothing added, nothing taken)
						n++;
						out[n] = out[n - 1];
						out[n].y += 0.0001f;
						out[n].z += 0.0001f;
						out[n].multiply = red;
						a = &out[n];
					}
				}
			}
			// MouserModel3.Render: its arms (ArmObject.Render: the arm tile so many times back toward it, the claw at the tip)
			{
				const Animator* arm;
				Vec3 ap;
				bool af;
				int tiles, tw;
				const AnimSet* amSet = ok && enemyIsMouserModel3(en) && enemyMouserModel3Arms(en, &arm, &ap, &af, &tiles, &tw)
				                           ? sheetSet(arm->set, en->data->e.shaderPaletteIndex) : NULL;
				int tile = amSet ? animFind(arm->set, "Arm") : -1;
				if (amSet) {
					float step = (float)tw * (af ? -1.0f : 1.0f);
					for (int k = 0; k < tiles && tile >= 0 && n + 1 < max; k++) {
						n++;
						out[n] = (StageActor){ .set = amSet, .frame = arm->set->anims[tile].firstFrame,
						                       .x = ap.x - step * (float)(k + 1), .y = ap.y, .z = ap.z, .flipX = af };
					}
					if (n + 1 < max) {
						n++;
						out[n] = (StageActor){ .set = amSet, .frame = animatorFrame(arm), .x = ap.x, .y = ap.y, .z = ap.z, .flipX = af };
					}
					a = &out[n];
				}
			}
			// RoadkillRodney's lasso (LassoObject.Render): its rope tiles from his hand (his first anchor, as it is
			// now) toward where it was thrown, and its tip when it missed.
			const AnimSet* lsSet = ok && en->lasso.set && en->lasso.visible && en->lassoTileWidth > 0
			                           ? sheetSet(en->lasso.set, en->data->e.shaderPaletteIndex) : NULL;
			if (lsSet) {
				const TanmFrame* fr = &ec->anim.set->frames[animatorFrame(&ec->anim)];
				float ax = 0, ay = 0;
				if (fr->anchorCount > 0) {
					ax = (float)ec->anim.set->anchors[fr->anchorFirst].x;
					ay = (float)ec->anim.set->anchors[fr->anchorFirst].y;
				}
				float lx = ec->obj.pos.x + (ec->obj.flipped ? -ax : ax), ly = ec->obj.pos.y - 0.001f, lz = ec->obj.pos.z - ay;
				float step = (float)en->lassoTileWidth * (en->lassoFlipped ? -1.0f : 1.0f);
				int frame = animatorFrame(&en->lasso);
				int tip = animFind(en->lasso.set, "LassoTipTile");
				int tipFrame = tip >= 0 ? (int)en->lasso.set->anims[tip].firstFrame +
				                          (frame - (int)en->lasso.set->anims[en->lasso.anim].firstFrame) : -1;
				int count = en->lassoTileCount + (en->lassoMiss && tipFrame >= 0 ? 1 : 0);
				for (int k = 0; k < count && n + 1 < max; k++) {
					n++;
					out[n] = (StageActor){ .set = lsSet, .frame = k < en->lassoTileCount ? frame : tipFrame,
					                       .x = lx + step * (float)k, .y = ly, .z = lz, .flipX = en->lassoFlipped };
				}
				a = &out[n];
			}
			// Bebop's blast charging at his gun (his first anchor), over him; Wingnut's trails, volleys and smoke
			// where it puts them.
			const Animator* fx = enemyBossOverlay((const Enemy*)o);
			const AnimSet* fxSet = fx ? sheetSet(fx->set, OBJECT_PALETTE) : NULL;
			if (ok && fxSet && n + 1 < max) {
				float fx2, fy2;
				bool ffx, ffy;
				n++;
				if (enemyBossOverlayPlacement((const Enemy*)o, &fx2, &fy2, &ffx, &ffy)) {
					// (Baxter's shield, Character's overlay animator: its priority - 1e-5, just in front, in his flash;
					// Wingnut's effects: his priority + 0.01, well behind him)
					bool shield = enemyBossOverlayBehind((const Enemy*)o);
					float fy = o->pos.y + (shield ? 1e-5f : -0.01f) * gPriorityDY;
					out[n] = (StageActor){ .set = fxSet, .frame = animatorFrame(fx), .x = fx2, .y = fy,
					                       .z = fy - fy2, .flipX = ffx, .flipY = ffy, .layer = a->layer };
					if (shield)
						actorFlash(&((const Character*)o)->flash, &out[n]);
				} else {
					Vec3 p = charProjectileSpawnPosition((const Character*)o);
					// (Bebop.Render's _blastFXAnim.Render(): priority 0, in front of everything)
					out[n] = (StageActor){ .set = fxSet, .frame = animatorFrame(fx), .x = p.x, .y = p.y + 0.01f, .z = p.z + 0.01f,
					                       .layer = "HUD" };
				}
				a = &out[n];
			}
			// StatueOfTyranny.RenderShadow: through its shadow mask (ForceShadowFromPit), its arms' shadows and its own
			// through its Tiara Laser only
			bool statue = enemyStatueLayer(en, 0, &(float){ 0 }, &(float){ 0 }, &(float){ 0 }) != NULL;
			if (ok && statue) {
				StageActor* self = &out[selfIndex];
				self->shadow = self->shadow && enemyStatueBodyShadow(en);
				self->shadowFromPit = true;
				self->shadowMask = gStatueMask.ok ? &gStatueMask : NULL;
			}
			// StatueOfTyranny.Render: its back arm (at its own place, behind it), then over it Krang, the antenna, its effect
			// and its front arm (at its own place); its arms flash with it (TintedFlashEffect.Render(arm.Animator): its own
			// flash, not the layer's before)
			const StageActor* body = &out[selfIndex];
			for (int k = 0; ok && k < 5 && n + 1 < max; k++) {
				float lx, ly, lz;
				const Animator* la = enemyStatueLayer(en, k, &lx, &ly, &lz);
				bool arm = k == 0 || k == 4;
				const AnimSet* ls = la && la->visible ? sheetSet(la->set, arm ? en->data->e.shaderPaletteIndex : OBJECT_PALETTE) : NULL;
				if (!ls)
					continue;
				if (!arm) { // (its own priority, just over it)
					lz = ly - lz;
					ly = o->pos.y + 0.001f * (float)k;
					lz = ly - lz;
				}
				n++;
				out[n] = (StageActor){ .set = ls, .frame = animatorFrame(la), .x = lx, .y = ly, .z = lz, .flipX = o->flipped,
				                       .layer = a->layer, .tinted = arm && body->tinted, .tint = body->tint,
				                       .tintBlend = body->tintBlend, .flashMode = body->flashMode };
				if (arm) { // (an arm: a BasicShadowAnimatedGameObject, its shadow's floor never set: 0)
					out[n].shadow = true;
					out[n].floorHeight = 0;
					out[n].shadowFromPit = true;
					out[n].shadowMask = gStatueMask.ok ? &gStatueMask : NULL;
				}
				a = &out[n];
			}
			// SuperShredder.Render: his back effect just under him, his front one just over him (where he is)
			for (int k = 0; ok && k < 2 && n + 1 < max; k++) {
				const Animator* la = enemySuperShredderLayer(en, k);
				const AnimSet* ls = la ? sheetSet(la->set, en->data->e.shaderPaletteIndex) : NULL;
				if (!ls)
					continue;
				float ly = o->pos.y + (k == 0 ? -0.001f : 0.001f);
				n++;
				out[n] = (StageActor){ .set = ls, .frame = animatorFrame(la), .x = o->pos.x, .y = ly, .z = o->pos.z + (ly - o->pos.y),
				                       .flipX = o->flipped, .layer = a->layer };
				a = &out[n];
			}
			// FootBlimp.Render: its "Overlay" animation's frame (the one it's on), over the stage on the Foreground layer
			if (ok && en->blimp && n + 1 < max) {
				int ov = animFind(ec->anim.set, "Overlay");
				if (ov >= 0 && ec->anim.frame < (int)ec->anim.set->anims[ov].frameCount) {
					n++;
					out[n] = *a;
					out[n].frame = ec->anim.set->anims[ov].firstFrame + (uint32_t)ec->anim.frame;
					out[n].layer = "Foreground";
					out[n].shadow = false;
					out[n].overlaySet = NULL;
					out[n].charOverlaySet = NULL;
					a = &out[n];
				}
			}
			break;
		}
		case OBJ_BREAKABLE: {
			const Breakable* b = (const Breakable*)o;
			ok = characterActor(&b->c, OBJECT_PALETTE, true, a);
			if (ok && a->shadow && b->data->b.shadowType == 2) // (ClassShadowType Blob: the moving turrets)
				actorShadowBlob(&b->c, a, false);
			// BalloonMiniGame.Render: its balloon at the pump's first anchor (unflipped), growing as the pump's hurt
			const AnimSet* bs = ok && b->data->b.isBalloon && b->balloon.visible ? sheetSet(b->balloon.set, OBJECT_PALETTE) : NULL;
			if (bs && n + 1 < max) {
				const TanmFrame* fr = &b->c.anim.set->frames[animatorFrame(&b->c.anim)];
				float ax = 0, ay = 0;
				if (fr->anchorCount > 0) {
					ax = (float)b->c.anim.set->anchors[fr->anchorFirst].x;
					ay = (float)b->c.anim.set->anchors[fr->anchorFirst].y;
				}
				float k = b->c.maxHP > 0 ? 1.0f - (float)b->c.hp / (float)b->c.maxHP : 1.0f;
				n++;
				out[n] = (StageActor){ .set = bs, .frame = animatorFrame(&b->balloon), .x = o->pos.x + ax, .y = o->pos.y + 0.01f,
				                       .z = o->pos.z - ay, .scale = 1.0f + 1.0f * k };
				a = &out[n];
			}
			break;
		}
		case OBJ_LEATHERHEAD_TRAP: {
			const LeatherheadTrap* t = (const LeatherheadTrap*)o;
			const AnimSet* set = t->anim.visible ? sheetSet(t->anim.set, OBJECT_PALETTE) : NULL;
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&t->anim), .x = o->pos.x, .y = o->pos.y, .z = o->pos.z,
				                   .flipX = o->flipped, .layer = t->data->renderPriority };
			break;
		}
		case OBJ_FIRE_LINK_PARTICLE: {
			const FireLinkParticle* fl = (const FireLinkParticle*)o;
			const AnimSet* set = fl->anim.visible ? sheetSet(fl->anim.set, OBJECT_PALETTE) : NULL;
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&fl->anim), .x = o->pos.x, .y = o->pos.y, .z = o->pos.z,
				                   .flipX = o->flipped };
			break;
		}
		case OBJ_VACUUM_PORTAL: {
			const VacuumPortal* vp = (const VacuumPortal*)o;
			const AnimSet* set = vp->anim.visible ? sheetSet(vp->anim.set, OBJECT_PALETTE) : NULL;
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&vp->anim), .x = o->pos.x, .y = o->pos.y, .z = o->pos.z,
				                   .flipX = o->flipped, .layer = vp->data->renderPriority };
			break;
		}
		case OBJ_MOUSER_FACTORY: {
			// MouserFactory.Render: the conveyor's tiles, its hooks going round (along one side, back along the other),
			// then its gears at either end; all on its render priority, at its 2D position
			const MouserFactory* mf = (const MouserFactory*)o;
			const LvlExotic* d = mf->data;
			float sx = o->pos.x, sy = o->pos.y - o->pos.z;
			const AnimSet* cs = sheetSet(mf->conveyor.set, OBJECT_PALETTE);
			for (int k = -1; cs && k < d->size + 1 && n < max; k++)
				out[n++] = (StageActor){ .set = cs, .frame = animatorFrame(&mf->conveyor),
				                         .x = sx + (float)(mf->gearLeftRenderWidth + k * mf->conveyorRenderWidth), .y = o->pos.y,
				                         .z = o->pos.y - sy, .layer = d->renderPriority };
			const AnimSet* hs = sheetSet(mf->hook.set, OBJECT_PALETTE);
			float start = mf->hookPositionStartX + mf->progress * d->spacing;
			for (int k = 0; hs && k < mf->hookAmount && n + 1 < max; k++) {
				float hx = start + (float)k * d->spacing;
				if (!(hx < mf->hookPositionBoundX))
					continue;
				float y1 = sy + (d->moveRight ? d->hookPositionBottomY : d->hookPositionTopY);
				float y2 = sy + (d->moveRight ? d->hookPositionTopY : d->hookPositionBottomY);
				out[n++] = (StageActor){ .set = hs, .frame = animatorFrame(&mf->hook), .x = hx, .y = o->pos.y, .z = o->pos.y - y1,
				                         .layer = d->renderPriority };
				out[n++] = (StageActor){ .set = hs, .frame = animatorFrame(&mf->hook),
				                         .x = mf->hookPositionBoundX - (hx - mf->hookPositionStartX), .y = o->pos.y,
				                         .z = o->pos.y - y2, .layer = d->renderPriority };
			}
			const AnimSet* gl = sheetSet(mf->gearLeft.set, OBJECT_PALETTE);
			if (gl && n < max)
				out[n++] = (StageActor){ .set = gl, .frame = animatorFrame(&mf->gearLeft), .x = sx, .y = o->pos.y,
				                         .z = o->pos.y - sy, .layer = d->renderPriority };
			const AnimSet* gr = sheetSet(mf->gearRight.set, OBJECT_PALETTE);
			if (gr && n < max)
				out[n++] = (StageActor){ .set = gr, .frame = animatorFrame(&mf->gearRight), .x = mf->rightGearX, .y = o->pos.y,
				                         .z = o->pos.y - mf->rightGearY, .layer = d->renderPriority };
			break;
		}
		case OBJ_BAXTER_LASER: {
			// StaticHazard.Render (BaxterLaser: its overlay over it)
			BaxterLaser* bl = (BaxterLaser*)o;
			const AnimSet* set = bl->c.anim.visible ? sheetSet(bl->c.anim.set, OBJECT_PALETTE) : NULL;
			const AnimSet* os = bl->overlay.visible ? sheetSet(bl->overlay.set, OBJECT_PALETTE) : NULL;
			if (set) {
				*a = (StageActor){ .set = set, .frame = animatorFrame(&bl->c.anim), .x = o->pos.x, .y = o->pos.y, .z = o->pos.z,
				                   .flipX = o->flipped };
				ok = true;
				if (os && n + 1 < max)
					a = &out[++n];
				else
					os = NULL;
			}
			if (os) {
				// (RenderOverlayUnder false: its priority + 1e-5, just behind it)
				float oy = o->pos.y - 1e-5f * gPriorityDY;
				*a = (StageActor){ .set = os, .frame = animatorFrame(&bl->overlay), .x = o->pos.x, .y = oy,
				                   .z = o->pos.z - (o->pos.y - oy), .flipX = o->flipped };
				ok = true;
			}
			break;
		}
		case OBJ_FROG_COASTER: {
			const FrogCoaster* fc = (const FrogCoaster*)o;
			ok = characterActor(&fc->c, OBJECT_PALETTE, false, a);
			if (ok)
				a->layer = fc->data->renderPriority;
			break;
		}
		case OBJ_HAZARD: {
			// The parked cars rolling out, and the manholes (flat on the floor, on their layer)
			const Hazard* h = (const Hazard*)o;
			// (one drawn alone that's too far left or right to be seen: not made, as stageDraw would leave it out; most
			// of Stage 15's are, all the way along)
			const Character* hc = &h->c;
			if (!h->isExpandable && !h->hasOverlay && !h->hasEmbers && !hc->hasEquip && hc->anim.set &&
			    !stageReachesScreen(o->pos.x + hc->animOffset.x,
			                        stageFrameReach(hc->anim.set, animatorFrame(&hc->anim), hc->animRotation != 0) *
			                            (hc->scale > 1 ? hc->scale : 1),
			                        gViewX - s->shakeOffsetX)) // (where stageDraw has the view)
				break;
			// (an ExpandableHazard's row, drawn as nothing but its frame: only its copies from the first to the last that
			// reach the screen, the others being what stageDraw would leave out; none, not made. Stage 15's 91 rows are
			// 360 copies, most of them far off the screen all along.)
			int from = 0, to = h->isExpandable ? h->expandSize - 1 : 0;
			if (h->isExpandable && !h->hasOverlay && !h->hasEmbers && !hc->hasEquip && !hc->overlay.visible &&
			    hc->anim.set) {
				float reach = stageFrameReach(hc->anim.set, animatorFrame(&hc->anim), hc->animRotation != 0) *
				              (hc->scale > 1 ? hc->scale : 1);
				float x0 = o->pos.x + hc->animOffset.x, viewX = gViewX - s->shakeOffsetX;
				from = -1;
				for (int k = 0; k < h->expandSize; k++)
					if (stageReachesScreen(k ? x0 + (float)(k * h->expandSpacing) : x0, reach, viewX)) {
						if (from < 0)
							from = k;
						to = k;
					}
				if (from < 0)
					break;
			}
			ok = characterActor(hc, OBJECT_PALETTE, h->data->hasShadow && !h->isExpandable, a);
			if (ok)
				a->layer = h->data->renderPriority;
			// ExpandableHazard.Render: its row, so many apart (its own Render: no shadow). Drawn plainly (Stage 15's
			// spikes: 100-250 copies on the screen at once in places), one actor for them all (StageActor.repeat): one
			// item to sort and set up, its copies drawn one after another in its place, as their own items would be.
			if (ok && h->isExpandable) {
				const StageActor first = *a;
				if (from > 0)
					a->x = first.x + (float)(from * h->expandSpacing);
				if (to > from && actorPlain(a)) {
					a->repeat = (uint16_t)(to - from + 1);
					a->repeatFrom = (uint16_t)from;
					a->repeatSpacing = h->expandSpacing;
					a->repeatX = first.x;
				} else {
					for (int k = from + 1; k <= to && n + 1 < max; k++) {
						n++;
						out[n] = first;
						out[n].x = first.x + (float)(k * h->expandSpacing);
						a = &out[n];
					}
				}
			}
			// LavaPit.Render: its cover, then its embers, just under it (where it last placed them)
			const Animator* under[2] = { h->hasOverlay ? &h->overlay : NULL, h->hasEmbers ? &h->embers : NULL };
			for (int k = 0; ok && k < 2 && n + 1 < max; k++) {
				const AnimSet* us = under[k] && under[k]->visible ? sheetSet(under[k]->set, OBJECT_PALETTE) : NULL;
				if (!us)
					continue;
				n++;
				out[n] = (StageActor){ .set = us, .frame = animatorFrame(under[k]), .x = h->overlayPos.x,
				                       .y = h->overlayPos.y - 0.011f + 0.001f * (float)k, .z = h->overlayPos.z,
				                       .flipX = h->c.obj.flipped, .layer = h->data->renderPriority };
				a = &out[n];
			}
			break;
		}
		case OBJ_PROJECTILE: {
			// Projectile.RenderShadow: the level's default shadow (none where that's a reticle: a stage spawning over pits),
			// flipped as it is, from its shadow animation if it has one (GetDrawArguments: the same frame, clamped)
			const Projectile* pj = (const Projectile*)o;
			// (Projectile.Render: its trail's particles first, whether or not it's shown itself)
			if (pj->hasTrail) {
				n = particleActors(&pj->trail, out, n, max);
				if (n >= max)
					break;
				a = &out[n];
			}
			ok = characterActor((const Character*)o, OBJECT_PALETTE, pj->data->hasShadow && !s->allowSpawningOverPits, a);
			if (ok)
				a->flipY = pj->verticalFlipped; // (its Animator.VerticalFlipped: aimed down, or up with CanFlipVertical)
			if (ok && a->shadow) {
				a->shadowFlipY = pj->verticalFlipped;
				if (pj->shadowOverrideAnim >= 0) {
					const TanmAnim* sa = &pj->c.anim.set->anims[pj->shadowOverrideAnim];
					int k = pj->c.anim.frame < (int)sa->frameCount ? pj->c.anim.frame : (int)sa->frameCount - 1;
					a->hasShadowFrame = sa->frameCount > 0;
					a->shadowFrame = sa->firstFrame + (uint32_t)(k > 0 ? k : 0);
				}
			}
			// SplinterSuperFlyingKick.Render: its motion trail's afterimages, under it
			if (ok) {
				extern int projectileMotionTrailGhosts(const Projectile* p, PlayerTrailGhost* out, int max);
				PlayerTrailGhost g[3];
				int ng = projectileMotionTrailGhosts((const Projectile*)o, g, 3);
				for (int k = 0; k < ng; k++)
					a->ghosts[k] = (__typeof__(a->ghosts[0])){ g[k].frame, g[k].x, g[k].y, g[k].flipped,
					                                           C2D_Color32(g[k].color[0], g[k].color[1], g[k].color[2], g[k].color[3]) };
				a->ghostCount = ng;
			}
			break;
		}
		case OBJ_FX: {
			// (on its render priority's layer: the warnings over the foreground, some effects behind the actors)
			const FX* fx = (const FX*)o;
			int fi = (int)(fx - gLevel.fxs);
			const char* layer = fi >= 0 && fi < (int)gLevel.lh->fxCount ? gLevel.fxLayers[fi] : NULL;
			const AnimSet* set = fx->anim.visible && !fx->flat ? sheetSet(fx->anim.set, FX_PALETTE) : NULL;
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&fx->anim),
				                   .x = fx->anim.set == gWarningData && s->camera ? warningScreenX(s, o->pos.x) : o->pos.x,
				                   .y = o->pos.y, .z = o->pos.z, .flipX = o->flipped, .alpha = fx->alpha, .layer = layer };
			break;
		}
		case OBJ_PARTICLEFX:
			n = particleActors((const ParticleFX*)o, out, n, max);
			break;
		case OBJ_BASICANIM: {
			// A decoration or cutscene puppet: as its object is (where cutscenes move it, shown or not).
			const BasicAnim* b = (const BasicAnim*)o;
			int bi = (int)(b - gLevel.basicAnims);
			const char* layer = bi >= 0 && bi < (int)gLevel.lh->basicAnimCount ? gLevel.basicLayers[bi] : NULL;
			const AnimSet* set = layer && b->anim.set && b->anim.visible ? sheetSet(b->anim.set, gLevel.basicRows[bi]) : NULL;
			// BasicShadowAnimatedGameObject.PostTick: its shadow lies on the floor under its detection zone (or the
			// overridden height).
			float floor = 0;
			if (set && b->data->hasShadow) {
				if (b->data->shadowFloorHeightOverride > -1)
					floor = b->data->shadowFloorHeightOverride;
				else if (s->map) {
					const Rect* z = &b->data->shadowDetectionZone;
					uint16_t flags;
					bool empty;
					floor = physicsFindFloor(s->map, (BodyBox){ z->x, z->y, z->w, z->h }, o->pos.x, o->pos.y, &flags, &empty);
				}
			}
			// (SurvivalManager.SetForegroundAlpha: a foreground decoration at the manager's alpha too)
			float alpha = b->alpha;
			if (gSurvActive && gSurvStage && survForegroundLayer(gSurvStage, layer))
				alpha *= gSurvForegroundAlpha;
			if (set && alpha <= 0)
				set = NULL;
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&b->anim), .x = o->pos.x, .y = o->pos.y, .z = o->pos.z,
				                   .flipX = o->flipped, .alpha = alpha < 1 ? alpha : 0, .layer = layer,
				                   .shadow = b->data->hasShadow, .floorHeight = floor, .scale = b->scale,
				                   .colorFade = true, .variant = gLevel.basicVariants[bi] };
			break;
		}
		case OBJ_SURVIVAL_PORTAL: {
			// SurvivalPortal.Render: the portal in its tier's palette (SetTier: CurrentAnimationTextureID), then over it
			// its icon and mini icon (priority 2e-5 in front: their palette 0, a crystal's the dimension's), its overlay
			// (3e-5 in front, the portal's palette)
			const SurvivalPortal* p = (const SurvivalPortal*)o;
			const AnimSet* set = p->visible && p->anim.visible ? sheetSet(p->anim.set, p->tier) : NULL;
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&p->anim), .x = o->pos.x, .y = o->pos.y, .z = o->pos.z,
				                   .flipX = o->flipped };
			float ix, iy, iz;
			if (ok && survivalPortalIconAt(p, &ix, &iy, &iz)) {
				const Animator* icons[2] = { &p->icon, &p->miniIcon };
				bool shown[2] = { p->iconVisible, p->miniIconVisible };
				for (int k = 0; k < 2 && n + 1 < max; k++) {
					const Animator* ic = icons[k];
					if (!shown[k] || !ic->set || !ic->visible)
						continue;
					int row = p->iconSet == SURV_ICONS_CRYSTAL && gSurvival ? survivalCrystalPalette(gSurvival->info) : 0;
					const AnimSet* is = sheetSet(ic->set, row);
					if (!is)
						continue;
					float dx = k == 0 && p->iconAmount >= 0 ? (p->iconAmount < 10 ? -7.0f : -11.0f) : 0;
					n++;
					// (its depth just in front of the portal's; its height made up for it, where the game draws it)
					out[n] = (StageActor){ .set = is, .frame = animatorFrame(ic), .x = ix + dx, .y = o->pos.y + 0.002f,
					                       .z = iz - (iy - o->pos.y) + 0.002f, .flipX = o->flipped };
					a = &out[n];
				}
			}
			const AnimSet* os = ok && p->overlay.set && p->overlay.visible ? sheetSet(p->overlay.set, p->tier) : NULL;
			if (os && n + 1 < max) {
				n++;
				out[n] = (StageActor){ .set = os, .frame = animatorFrame(&p->overlay), .x = o->pos.x, .y = o->pos.y + 0.003f,
				                       .z = o->pos.z + 0.003f, .flipX = o->flipped };
				a = &out[n];
			}
			break;
		}
		case OBJ_PICKUP: {
			// A pickup (and an opened box's steam, over it); flashing, it's drawn in its flash palette (a crystal shard
			// otherwise in its dimension's crystal palette).
			const Pickup* p = (const Pickup*)o;
			int row = pickupShouldRenderFlash(p) ? p->data->flashPalette
			          : pickupIsCrystalShard(p)  ? p->crystalPalette
			                                     : p->data->shaderPaletteIndex;
			const AnimSet* set = p->visible && p->anim.visible ? sheetSet(p->anim.set, row) : NULL;
			if ((ok = set != NULL)) {
				*a = (StageActor){ .set = set, .frame = animatorFrame(&p->anim), .x = o->pos.x + p->animOffset.x,
				                   .y = o->pos.y + p->animOffset.y, .z = o->pos.z + p->animOffset.z, .flipX = o->flipped,
				                   .layer = p->foreground ? "Foreground" : NULL };
				// FlyingPizza.RenderShadow (CrystalShardPickup's, CameoPickup's): on screen, the level's default shadow
				// (none where that's a reticle) on the floor under it: its body's, or with the body off the playfield's
				// height where it is. At the pickup's position (_shadow.ObjectPosition: the Position setter's), not the
				// sprite's (a crystal shard's 8 up, a shaking one's)
				if (p->data->hasShadow && o->visibleOnScreen && !s->allowSpawningOverPits) {
					a->shadow = true;
					a->shadowDX = -p->animOffset.x;
					a->shadowDY = -p->animOffset.y;
					a->hasShadowZ = true;
					a->shadowZ = o->pos.z;
					if (s->map && p->bodyEnabled) {
						const Rect* b = &p->data->collisionBox;
						uint16_t flags;
						bool empty;
						a->floorHeight = physicsFindFloor(s->map, (BodyBox){ b->x, b->y, b->w, b->h }, o->pos.x, o->pos.y,
						                                  &flags, &empty);
					} else if (s->map) {
						a->floorHeight = (float)physicsHeightAt(s->map, o->pos.x, o->pos.y, NULL);
					}
				}
			}
			if (ok && p->steam.visible && n + 1 < max) {
				const AnimSet* ss = sheetSet(p->steam.set, p->data->shaderPaletteIndex);
				if (ss) {
					n++;
					out[n] = (StageActor){ .set = ss, .frame = animatorFrame(&p->steam), .x = o->pos.x, .y = o->pos.y + 0.01f,
					                       .z = o->pos.z };
					a = &out[n];
				}
			}
			break;
		}
		case OBJ_STATIC_HAZARD: {
			// StaticHazard.Render: its overlay just under it, facing as it does (which the overlay keeps from now on)
			StaticHazard* h = (StaticHazard*)o;
			const AnimSet* set = h->anim.visible ? sheetSet(h->anim.set, OBJECT_PALETTE) : NULL;
			const AnimSet* os = h->overlay.visible ? sheetSet(h->overlay.set, OBJECT_PALETTE) : NULL;
			if (os) {
				h->overlayFlipped = o->flipped;
				// (StaticHazard.Render: RenderOverlayUnder, its priority - 1e-5, just in front of it)
				float oy = o->pos.y + 1e-5f * gPriorityDY;
				*a = (StageActor){ .set = os, .frame = animatorFrame(&h->overlay), .x = o->pos.x, .y = oy,
				                   .z = o->pos.z + (oy - o->pos.y), .flipX = o->flipped };
				ok = true;
				if (set && n + 1 < max)
					a = &out[++n];
				else
					set = NULL;
			}
			if (set) {
				*a = (StageActor){ .set = set, .frame = animatorFrame(&h->anim), .x = o->pos.x, .y = o->pos.y, .z = o->pos.z,
				                   .flipX = o->flipped };
				ok = true;
			}
			if (set && h->data->isLaser && h->state == STATIC_HAZARD_ATTACK)
				n = laserBeamActors(s, h, set, out, n, max);
			break;
		}
		case OBJ_SPAWN_COORDINATOR: {
			// The scenery an enemy spawns through (a window, a bush); its overlay (the shards) just behind it.
			const SpawnCoordinator* sc = (const SpawnCoordinator*)o;
			const AnimSet* set = sc->anim.set && sc->anim.visible ? sheetSet(sc->anim.set, OBJECT_PALETTE) : NULL;
			// (on its own layer: the grates the Mousers break through on Stage 5's wall, behind the characters)
			const char* layer = sc->data->renderPriority[0] ? sc->data->renderPriority : NULL;
			if ((ok = set != NULL))
				*a = (StageActor){ .set = set, .frame = animatorFrame(&sc->anim), .x = o->pos.x, .y = o->pos.y,
				                   .z = o->pos.z, .flipX = o->flipped, .layer = layer };
			// (AnimatedSpawnCoordinator.Render: its overlay, whenever it shows, at its priority - 1e-5: just in front)
			if (sc->overlay.set && sc->overlay.visible && n + 1 < max) {
				const AnimSet* os = sheetSet(sc->overlay.set, OBJECT_PALETTE);
				if (os) {
					if (ok)
						n++;
					float oy = o->pos.y + 1e-5f * gPriorityDY;
					out[n] = (StageActor){ .set = os, .frame = animatorFrame(&sc->overlay), .x = o->pos.x,
					                       .y = oy, .z = o->pos.z + (oy - o->pos.y), .flipX = o->flipped, .layer = layer };
					a = &out[n];
					ok = true;
				}
			}
			break;
		}
		case OBJ_AUTOSCROLL: {
			// The scrolling backdrop: each layer's sprites, on the layer's render priority
			ScrollSpriteDraw d[AUTOSCROLL_MAX_LAYERS * SCROLL_LAYER_MAX_SPRITES];
			int nd = autoScrollSprites((const AutoScroll*)o, d, (int)(sizeof(d) / sizeof(d[0])));
			for (int k = 0; k < nd && n < max; k++) {
				const AnimSet* set = sheetSet(d[k].set, OBJECT_PALETTE);
				if (set)
					out[n++] = (StageActor){ .set = set, .frame = d[k].frame, .x = d[k].x, .y = d[k].y, .layer = d[k].priority };
			}
			break;
		}
		case OBJ_SPAWNER: {
			// (in its own palette row, on its own layer: the Foot jumping in over Stage 4's fence, behind it)
			const AnimatedSpawner* sp = (const AnimatedSpawner*)o;
			const AnimSet* set = sp->anim.visible ? sheetSet(sp->anim.set, sp->data->shaderPaletteIndex) : NULL;
			if ((ok = set != NULL)) {
				*a = (StageActor){ .set = set, .frame = animatorFrame(&sp->anim), .x = o->pos.x, .y = o->pos.y,
				                   .z = o->pos.z, .flipX = o->flipped,
				                   .layer = sp->data->renderPriority[0] ? sp->data->renderPriority : NULL };
				// BasicShadowAnimatedGameObject.RenderShadow (ShadowEnabled): on the floor under its detection zone, or
				// at its override height
				if (sp->data->shadowEnabled) {
					a->shadow = true;
					if (sp->data->shadowFloorHeightOverride > -1) {
						a->floorHeight = sp->data->shadowFloorHeightOverride;
					} else if (s->map) {
						const Rect* z = &sp->data->shadowDetectionZone;
						uint16_t flags;
						bool empty;
						a->floorHeight = physicsFindFloor(s->map, (BodyBox){ z->x, z->y, z->w, z->h }, o->pos.x, o->pos.y,
						                                  &flags, &empty);
					}
				}
				// AnimatedSpawner.Render: its equipment over it, where it is, while both show
				const AnimSet* es = sp->hasEquip && sp->equip.visible ? sheetSet(sp->equip.set, OBJECT_PALETTE) : NULL;
				if (es && n + 1 < max) {
					n++;
					out[n] = (StageActor){ .set = es, .frame = animatorFrame(&sp->equip), .x = o->pos.x, .y = o->pos.y + 0.0001f,
					                       .z = o->pos.z + 0.0001f, .flipX = sp->data->horizontalFlip, .layer = out[n - 1].layer };
					a = &out[n];
				}
			}
			break;
		}
		default:
			break;
		}
		if (ok)
			n++;
	}
	return n;
}

// ---- Play ----

typedef struct {
	void*                blob;
	const TchrHeader*    hdr;
	const TchrCharacter* chars;
} Characters;

static bool loadCharacters(Characters* c)
{
	size_t size;
	c->blob = dataReadFile("characters.bin", &size);
	c->hdr = c->blob;
	if (!c->blob || size < sizeof(TchrHeader) || c->hdr->magic != TCHR_MAGIC || c->hdr->version != TCHR_VERSION ||
	    size < sizeof(TchrHeader) + c->hdr->count * sizeof(TchrCharacter)) {
		free(c->blob);
		c->blob = NULL;
		return false;
	}
	c->chars = (const TchrCharacter*)(c->hdr + 1);
	snapAsset("characters.bin", c->blob, size);
	return true;
}

static bool loadAttacks(void** blob, AttackList* attacks)
{
	size_t size;
	uint8_t* atk = *blob = dataReadFile("attacks.bin", &size);
	if (!atk || size < 12 || size < 12 + ((const uint32_t*)atk)[2] * sizeof(AttackStats)) {
		free(atk);
		*blob = NULL;
		return false;
	}
	*attacks = (AttackList){ (const AttackStats*)(atk + 12), (int)((const uint32_t*)atk)[2] };
	snapAsset("attacks.bin", atk, size);
	return true;
}

// ---- The recorder build's Record and Play the recording (make RECORDER=1; see recorder.h) ----
//
// Every stage's load starts a log of the frames the game ticks. Record marks the frame it's picked at; the next pause
// ends the recording, the log so far kept as the take. Play the recording loads the take's stage again as it started
// (the same picks, the random generator, the arcade's carried score and lives, story mode's save), runs its frames
// unseen and silent up to the mark, plays the rest on screen, then pauses where the recording did. The bottom screen
// says what it's doing; a fingerprint of the game's state every half second tells if the replay went its own way.
#ifdef INPUT_RECORDER

// What a stage's load starts from (the random generator's: before the load, and after the title card)
typedef struct {
	int      stageIndex, character, palette, difficulty, continuesLeft;
	bool     carry, disableShake;
	int      score, lives;
	Random   rngAtLoad, rngAtStart;
	SaveGame save;
} RecStart;

enum { REC_OFF, REC_RECORDING, REC_FAST, REC_PLAYING };

static struct {
	RecLog    live;         // (the stage's frames since its load)
	RecLog    take;         // (the recording: a live log up to where it ended)
	uint32_t  takeFrom;     // (the take's frame Record was picked at)
	bool      takePaused;   // (it ended with a pause, the replay too; else with the stage)
	uint32_t  recordFrom;   // (the recording's, while it's on)
	int       state;
	bool      playLoad;     // (the next load is the take's replay)
	RecCursor cursor;       // (the take, as it's replayed)
	uint32_t  frame;        // (the frames ticked since the load)
	int       idleTicks;    // (the sounds' clock's ticks since the last frame, the game halted)
	Random    rngAfter;     // (the random generator after the last frame)
	bool      shakeAfter;   // (gDisableCameraShake then)
	int       desyncFrame;  // (the replay's first fingerprint not the take's: after that frame; -1: none)
	bool      loadDiffered; // (the replay's random generator after the title card wasn't the take's)
	char      message[48];  // (the bottom screen's line, a while)
	int       messageFrames;
	u64       fastShown;    // (the fast-forward's progress, last shown)
} gRec;

static bool recReplaying(void) { return gRec.state == REC_FAST || gRec.state == REC_PLAYING; }

static void recMessage(const char* text)
{
	snprintf(gRec.message, sizeof(gRec.message), "%s", text);
	gRec.messageFrames = 10 * 60;
}

// "m:ss" of a frame count
static void recTime(uint32_t frames, char* out, size_t size)
{
	unsigned s = frames / 60;
	snprintf(out, size, "%u:%02u", s / 60, s % 60);
}

// The replay over (its end, START, a load, the game's end): the game the player's again
static void recStopReplay(const char* why)
{
	if (!recReplaying())
		return;
	audioMuteOutput(false);
	gRec.state = REC_OFF;
	char t[16], text[48];
	recTime((uint32_t)(gRec.desyncFrame >= 0 ? gRec.desyncFrame : 0), t, sizeof(t));
	if (gRec.loadDiffered)
		snprintf(text, sizeof(text), "%s (off from the start)", why);
	else if (gRec.desyncFrame >= 0)
		snprintf(text, sizeof(text), "%s (off from %s on)", why, t);
	else
		snprintf(text, sizeof(text), "%s", why);
	recMessage(text);
	playlogNote("recorder: %s, replay frame %u of %u, desync %d, load %s", why, gRec.cursor.frame, gRec.take.frames,
	            gRec.desyncFrame, gRec.loadDiffered ? "differed" : "same");
}

// The recording's end (the pause, or its stage's end): the live log so far kept as the take
static void recEndRecording(bool paused)
{
	if (gRec.state != REC_RECORDING)
		return;
	gRec.state = REC_OFF;
	char t[16], text[48];
	if (gRec.frame <= gRec.recordFrom) {
		recMessage("Nothing recorded");
	} else if (gRec.live.full || !recLogCopy(&gRec.take, &gRec.live)) {
		recMessage("Out of memory: not recorded");
	} else {
		gRec.takeFrom = gRec.recordFrom;
		gRec.takePaused = paused;
		recTime(gRec.take.frames - gRec.takeFrom, t, sizeof(t));
		snprintf(text, sizeof(text), "Recorded %s", t);
		recMessage(text);
		playlogNote("recorder: recorded frames %u to %u, %u runs, %d events (%d with the generator), %.1f KB",
		            gRec.takeFrom, gRec.take.frames, (unsigned)gRec.take.runCount, gRec.take.eventCount,
		            gRec.take.rngCount, recLogBytes(&gRec.take) / 1024.0f);
	}
}

// A stage's load starting (before anything of it): a recording ends with its stage; the take's replay starts from
// what the take's load did; every load's start kept in a new live log
static void recLoadStart(int* stageIndex, int* character)
{
	recEndRecording(false);
	bool replay = gRec.playLoad && gRec.take.start;
	gRec.playLoad = false;
	recStopReplay("Replay stopped: the stage ended");
	if (replay) {
		const RecStart* t = gRec.take.start;
		*stageIndex = t->stageIndex;
		*character = t->character;
		gPlayerPalette = t->palette;
		gDifficulty = t->difficulty;
		gContinuesLeft = t->continuesLeft;
		gArcadeInfo.carry = t->carry;
		gArcadeInfo.score[0] = t->score;
		gArcadeInfo.lives[0] = t->lives;
		gDisableCameraShake = t->disableShake;
		gRandom = t->rngAtLoad;
		if (gStory)
			*saveGet() = t->save;
		recCursorStart(&gRec.cursor, &gRec.take);
		gRec.state = REC_FAST; // (from the load's end: recLoadDone)
		gRec.desyncFrame = -1;
		gRec.loadDiffered = false;
		gRec.messageFrames = 0;
	}
	RecStart* s = recLogReset(&gRec.live, sizeof(RecStart)); // (zeroed)
	if (s) {
		s->stageIndex = *stageIndex;
		s->character = *character;
		s->palette = gPlayerPalette;
		s->difficulty = gDifficulty;
		s->continuesLeft = gContinuesLeft;
		s->carry = gArcadeInfo.carry;
		s->score = gArcadeInfo.score[0];
		s->lives = gArcadeInfo.lives[0];
		s->disableShake = gDisableCameraShake;
		s->rngAtLoad = gRandom;
		if (gStory)
			s->save = *saveGet();
	}
	gRec.frame = 0;
}

// The load done (the title card played, the stage's music on): its first frame next
static void recLoadDone(bool loaded)
{
	RecStart* s = gRec.live.start;
	if (recReplaying()) {
		const RecStart* t = gRec.take.start;
		if (!loaded) {
			recStopReplay("Replay stopped: the stage didn't load");
		} else {
			// (a load that went otherwise: the generator as the take's had it all the same, the replay may still hold)
			if (memcmp(&gRandom, &t->rngAtStart, sizeof(Random))) {
				gRec.loadDiffered = true;
				gRandom = t->rngAtStart;
			}
			if (gRec.takeFrom > 0) {
				gRec.state = REC_FAST;
				audioMuteOutput(true);
				gRec.fastShown = 0;
			} else {
				gRec.state = REC_PLAYING;
			}
		}
	}
	if (s)
		s->rngAtStart = gRandom;
	gRec.rngAfter = gRandom;
	gRec.shakeAfter = gDisableCameraShake;
	gRec.idleTicks = 0;
}

// A frame the game ticks, its input (the player's, or the take's with what happened before it in the take): logged
// with what happened before it (the game halted meanwhile)
static void recFrameInput(RecInput* in, Scene* scene)
{
	if (recReplaying()) {
		const RecEvent* ev;
		RecInput taken;
		if (recCursorNext(&gRec.cursor, &ev, &taken)) {
			gRec.idleTicks = 0;
			if (ev) {
				for (int i = 0; i < ev->idleTicks; i++)
					audioTick(FRAME_TIME);
				gRec.idleTicks = ev->idleTicks;
				if (ev->shake >= 0) { // (as the pause menu's Options left it)
					gDisableCameraShake = ev->shake != 0;
					scene->disableCameraShake = gDisableCameraShake;
				}
				if (ev->rng >= 0)
					gRandom = gRec.take.rngs[ev->rng];
			}
			*in = taken;
		} else {
			recStopReplay("Replay done");
		}
	}
	bool rngChanged = memcmp(&gRandom, &gRec.rngAfter, sizeof(Random)) != 0;
	int shake = gDisableCameraShake != gRec.shakeAfter ? gDisableCameraShake : -1;
	if (gRec.idleTicks || rngChanged || shake >= 0)
		recLogAddEvent(&gRec.live, gRec.idleTicks, shake, rngChanged ? &gRandom : NULL);
	gRec.idleTicks = 0;
	recLogAddFrame(&gRec.live, in);
	gRec.frame++;
}

// The game's state in a number: the random generator's place, every object's kind, place and activity, the player's
static uint32_t recFingerprint(const Scene* s, const Player* pl)
{
	uint32_t h = 2166136261u;
#define REC_MIX(v) (h = (h ^ (uint32_t)(v)) * 16777619u)
	REC_MIX(gRandom.mti);
	REC_MIX(gRandom.mt[gRandom.mti % 624]);
	REC_MIX(s->objectCount);
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		uint32_t p[3];
		memcpy(p, &o->pos, sizeof(p));
		REC_MIX(o->kind);
		REC_MIX(o->active);
		REC_MIX(p[0]);
		REC_MIX(p[1]);
		REC_MIX(p[2]);
	}
	REC_MIX(pl->c.hp);
	REC_MIX(pl->c.state);
	REC_MIX(pl->score);
	REC_MIX(pl->lifeCount);
#undef REC_MIX
	return h;
}

// The frame ticked: its fingerprint (every REC_PRINT_EVERY frames; a replay's checked against the take's), the
// fast-forward on screen once it's at the mark
static void recFrameDone(const Scene* scene, const Player* pl)
{
	if (gRec.frame % REC_PRINT_EVERY == 0) {
		uint32_t print = recFingerprint(scene, pl);
		recLogAddPrint(&gRec.live, print);
		int i = (int)(gRec.frame / REC_PRINT_EVERY) - 1;
		if (recReplaying() && gRec.desyncFrame < 0 && i < gRec.take.printCount && gRec.take.prints[i] != print) {
			gRec.desyncFrame = (int)gRec.frame - 1;
			playlogNote("recorder: the replay's fingerprint differs after frame %d", gRec.desyncFrame);
		}
	}
	gRec.rngAfter = gRandom;
	gRec.shakeAfter = gDisableCameraShake;
	if (gRec.state == REC_FAST && gRec.cursor.frame >= gRec.takeFrom) {
		gRec.state = REC_PLAYING;
		audioMuteOutput(false);
		consoleClear();
	}
}

// The frame's buttons for the menus and the pause: during a replay only START (which stops it), and at the take's
// end the pause it ended with
static u32 recLoopDown(u32 down)
{
	if (!recReplaying())
		return down;
	if (down & KEY_START) {
		recStopReplay("Replay stopped");
		return KEY_START;
	}
	if (gRec.cursor.frame >= gRec.take.frames) {
		bool pause = gRec.takePaused;
		recStopReplay("Replay done");
		return pause ? KEY_START : 0;
	}
	return 0;
}

// The fast-forward's progress on the bottom screen (and a moment for the other threads now and then)
static void recShowFast(void)
{
	u64 now = svcGetSystemTick();
	if (gRec.fastShown && now - gRec.fastShown < 250 * CPU_TICKS_PER_MSEC)
		return;
	gRec.fastShown = now;
	printf("\x1b[1;1HGetting to the recording: %u%%\x1b[K", (unsigned)(gRec.cursor.frame * 100ull / gRec.takeFrom));
	svcSleepThread(1000000);
}

// The bottom screen's line for the recorder (false: none). The replay on screen has none: the bottom screen stays blank
// while it's filmed (its messages wait until it's over)
static bool recStatusLine(char* out, size_t size)
{
	char t[16];
	if (gRec.state == REC_RECORDING) {
		recTime(gRec.frame - gRec.recordFrom, t, sizeof(t));
		snprintf(out, size, "REC %s  (pause to stop)", t);
	} else if (gRec.state == REC_PLAYING) {
		return false;
	} else if (gRec.messageFrames > 0) {
		gRec.messageFrames -= 15;
		snprintf(out, size, "%s", gRec.message);
	} else {
		return false;
	}
	return true;
}

static void recFree(void)
{
	recStopReplay("Replay stopped");
	recLogFree(&gRec.live);
	recLogFree(&gRec.take);
	memset(&gRec, 0, sizeof(gRec));
}
#endif

// ---- Pause menu ----

enum { MENU_RESUME,
#ifdef INPUT_RECORDER
       MENU_RECORD, MENU_PLAY,
#endif
       MENU_STAGE, MENU_CHARACTER, MENU_DIFFICULTY, MENU_OVERLAY, MENU_STATS, MENU_SWEEP, MENU_QUIT,
       MENU_COUNT };

typedef struct {
	bool open;
	int  item;
	int  stage, character, difficulty; // the choices shown, applied with A (the stage loaded again)
} PauseMenu;

// The difficulties as the game names them (mnuEasy, mnuNormal, mnuHard)
static const char* const kDebugDifficulty[3] = { "Chill (easy)", "Okay (normal)", "Gnarly (hard)" };

static void printPauseMenu(const PauseMenu* m, char* const* stagePaths, int stageCount, const Characters* chars,
                           bool overlay, bool stats)
{
	consoleClear();
	printf("TMN3DS  -  Paused\n\n");
	for (int i = 0; i < MENU_COUNT; i++) {
		printf("%s ", i == m->item ? "\x1b[33m>" : " ");
		switch (i) {
		case MENU_RESUME:    printf("Resume"); break;
#ifdef INPUT_RECORDER
		case MENU_RECORD:    printf("Record (until you pause)"); break;
		case MENU_PLAY:
			if (gRec.take.start) {
				char t[16];
				recTime(gRec.take.frames - gRec.takeFrom, t, sizeof(t));
				printf("Play the recording (%s)", t);
			} else {
				printf("Play the recording (none yet)");
			}
			break;
#endif
		case MENU_STAGE:    printf("Stage      < %s >", stageCount ? stagePaths[m->stage] + 6 : "none"); break;
		case MENU_CHARACTER: printf("Character  < %s >", chars->chars[m->character].name); break;
		case MENU_DIFFICULTY: printf("Difficulty < %s >", kDebugDifficulty[m->difficulty]); break;
		case MENU_OVERLAY:   printf("Collision overlay  %s", overlay ? "on" : "off"); break;
		case MENU_STATS:     printf("Debug stats        %s", stats ? "on" : "off"); break;
		case MENU_SWEEP:     printf("Memory sweep (every stage)"); break;
		case MENU_QUIT:      printf("Quit to main menu"); break;
		}
		printf("\x1b[0m\n");
	}
	printf("\x1b[26;1HUp/Down choose   Left/Right change\nA select   B back   START resume");
}

// The CreditsMenu (after the last stage's endings, the stage freed): loaded behind the black, then played (MenuAccept
// held: fast), then a second's black before the menu.
// The port's stereoscopic 3D: the top screen's right eye (the stage's frames, while the 3D slider is up); the other
// frames are the plain picture (frameBegin2D: 3D off for them)
static C3D_RenderTarget* gTopRight;

static void frameBegin2D(void)
{
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	gfxSet3D(false);
}

// A context's start in the game's own loops (the credits, a cutscene): after its load, the switch that led to it
// finished (a front end's: its audio tick; the stage's: its audio tick and frame), then DoneLoading's fade in
static void gameContextStart(C3D_RenderTarget* top)
{
	frontendFinishSwitch();
	frontendFinishGameSwitch(top);
	contextFadeReset();
	contextFadeOut(0, kContextBlack);
	gContextSwitching = gContextSwitched = false;
	cutsceneContextDoneLoading();
}

// The context's end done (its switch's last update): what follows isn't one of these
static void gameContextEnd(void)
{
	if (gContextSwitched) // (its loop drew its switch's last update)
		frontendSwitchDrawn();
	gContextSwitching = gContextSwitched = false;
	gContextLoading = false;
	gContextSkips = 0;
}

static void drawContextFade(void)
{
	if (gContextFade.state != FADER_FADED_IN) {
		const uint8_t* cc = gContextFade.color;
		C2D_DrawRectSolid(0, 0, 1, 400, 240, C2D_Color32(cc[0], cc[1], cc[2], (u8)(contextFadeIntensity() * 255.0f)));
	}
}

// CreditsMenu, its own context: its music asked for as it loads (Reset), DoneLoading's fade in; at its end (stopped,
// 2 s on) SwitchToContext(next, 1 s, black), the credits held under the fade
static void creditsBottomDraw(const void* ctx) // (the bottom screen's picture: the sky, the game screen's middle)
{
	creditsDrawSky(ctx, -(float)(CAMERA_FRAME_W - 320) / 2, -(float)(CAMERA_FRAME_H - 240) / 2);
}

static void playCredits(C3D_RenderTarget* top)
{
	Credits* c = creditsCreate();
	gameContextStart(top);
	if (c && !bottomPictureShow(C2D_Color32(0, 0, 0, 255), creditsBottomDraw, c))
		playlogNote("bottom screen: no picture for the credits");
	while (c && aptMainLoop()) {
		hidScanInput();
		bool skipTick = stageContextTick();
		if (!skipTick && !gContextSwitching) {
			creditsTick(c, FRAME_TIME, (hidKeysHeld() & KEY_A) != 0);
			if (creditsIsDone(c))
				stageSwitchToContext(1);
		}
		if (!gContextSwitched) // (the switch's last update: its audio tick after the next context's load)
			audioTick(FRAME_TIME);
		frameBegin2D();
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C2D_SceneBegin(top);
		creditsDraw(c);
		// (MenuBase's ButtonDisplay, CreditsMenu's Accept (holding it speeds the credits up): at the 3DS screen's bottom
		// right, as the menus' and the completion screen's prompts)
		drawAcceptPrompt(400.0f - CAMERA_FRAME_W, 240.0f - CAMERA_FRAME_H);
		drawContextFade();
		C3D_FrameEnd(0);
		bottomPictureFade(frontendBottomShown()); // (the bottom screen's picture with the fade)
		if (gContextSwitched)
			break;
	}
	gameContextEnd();
	bottomPictureDone();
	creditsDestroy(c);
}

// A cutscene in the CutsceneContext (holding START a second skips it): DoneLoading's fade in, its player's ticks (its
// first starts it), then End: SwitchToContext(next, 1 s, black, the music faded), the cutscene held under the fade.
static int coopStep(GameCoop* coop, NetInput out[NET_MAX_PLAYERS]);
static void coopBeginSession(GameCoop* coop, uint32_t session);
static uint32_t gCoopCutscenes; // (co-op: the cutscenes played in step this game, each a lockstep session of its own)
static bool     gNetMute;       // (gameCoopMute: this 3DS's buttons not in the step)

static void playCutscene(C3D_RenderTarget* top, Ending* e)
{
	HoldToSkip skip;
	holdToSkipReset(&skip);
	gameContextStart(top);
	// (co-op: in step on every 3DS, the host's hold skips it, as CutsceneContext.End's message from the host does)
	GameCoop* coop = gCoop;
	if (coop)
		coopBeginSession(coop, 0x10000000u | gCoopCutscenes++);
	while (aptMainLoop()) {
		hidScanInput();
#ifdef SURVIVAL_TEST
		testScreen("cutscene");
#endif
		u32 held = hidKeysHeld();
		bool stepped = true;
		if (coop) {
			NetInput in[NET_MAX_PLAYERS];
			int r = coopStep(coop, in);
			if (r < 0) // (the other 3DS gone: the game's over, coop->ended says why)
				break;
			stepped = r > 0;
			held = stepped ? in[coop->host].held : 0;
		} else if (partyIsHost() && partyState() != PARTY_OFFLINE) {
			// (a solo game's party, its host's (started alone, kept from the map, made in a pause): answered, a guest in it
			// meanwhile waiting in its character select till the game's going, then joining it)
			partyUpdate();
		}
		bool skipTick = !stepped || stageContextTick();
		if (!skipTick && !gContextSwitching) {
			endingTick(e, FRAME_TIME);
			holdToSkipTick(&skip, held, FRAME_TIME);
			if (endingIsDone(e) || holdToSkipTriggered(&skip))
				stageSwitchToContext(END_STAGE_FADE);
		}
		if (!gContextSwitched) // (the switch's last update: its audio tick after the next context's load)
			audioTick(FRAME_TIME);
		frameBegin2D();
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C2D_SceneBegin(top);
		endingDraw(e);
		if (!gContextLoading && !gContextSwitching) // (RenderOverDrapes: not while ContextManager's loading)
			holdToSkipDraw(&skip, endingSkipPrompt(e));
		drawContextFade();
		C3D_FrameEnd(0);
		bottomPictureFade(frontendBottomShown()); // (its card's picture on the bottom screen, if it has one: with the fade)
		if (gContextSwitched)
			break;
	}
	gameContextEnd();
	endingDestroy(e);
	bottomPictureDone();
}

// CharacterSelect.StartLevel: the story intro (its sounds' bank loaded for it), then the stage.
static void playStoryIntro(C3D_RenderTarget* top)
{
	audioLoadBank(STORY_BANK);
	// (its pictures all loaded before it starts: with the menus if there was room, else now, behind the black)
	Ending* e = frontendTakeIntro();
	if (!e) {
		e = endingCreate("StoryIntro");
		endingPreload(e);
	}
	if (e) {
		bottomPictureCard(1, NULL); // (the bottom screen: the first stage's card's picture, the stage it leads to)
		playCutscene(top, e);
	}
}

// CreditsMenu in story mode, every side mission completed: the statue ending (its pictures in first, behind the
// black; only music, no sounds), then the context the credits would have gone to.
static void playStatueEnding(C3D_RenderTarget* top)
{
	Ending* e = endingCreate("StatueEnding");
	if (!e)
		return;
	endingPreload(e);
	bottomPictureCard(16, NULL); // (the bottom screen: the last stage's card's picture, as its endings had)
	playCutscene(top, e);
}

static void waitForStart(void)
{
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			return;
		gspWaitForVBlank();
	}
}

// The rooms' scenes and everything in them (large, so not on the stack), each with its camera, stage and playfield.
static Scene        gScenes[LEVEL_MAX_ROOMS];
static StageCamera  gCams[LEVEL_MAX_ROOMS];
static Stage        gStages[LEVEL_MAX_ROOMS]; // (every room's data; only the current room's graphics)
static CollisionMap gMaps[LEVEL_MAX_ROOMS];
static StageRooms   gStageRooms;
static Level      gLevel;
#define STAGE_MAX_ACTORS 512 // (what's drawn at once: the scene's active objects, not its whole list)
static StageActor gActors[STAGE_MAX_ACTORS];

// The playtest log's memory report, the rest of graphics memory: the stages' sheets, the stages' own animated pieces'
// sets, the sound banks
static void playlogOtherMemory(void)
{
	size_t sheets = 0, decor = 0;
	for (int r = 0; r < LEVEL_MAX_ROOMS; r++) {
		const Stage* st = &gStages[r];
		if (!st->hdr)
			continue;
		for (int k = 0; st->sheets && k < st->hdr->sheetCount; k++)
			if (st->sheets[k].data)
				sheets += st->sheets[k].size;
		for (int i = 0; st->animSets && i < st->hdr->animSetCount; i++) {
			const AnimSet* a = &st->animSets[i];
			for (int k = 0; a->blob && !a->sharesSheets && a->sheets && k < a->hdr->sheetCount; k++) // (borrowed: counted)
				if (((const C3D_Tex*)a->sheets)[k].data)
					decor += ((const C3D_Tex*)a->sheets)[k].size;
		}
	}
	playlogNote("memory: also stage sheets %.1f MB, stage pieces' sets %.1f MB, sound banks %.1f MB",
	            sheets / 1048576.0f, decor / 1048576.0f, audioBankBytes() / 1048576.0f);
	// (the heap: what's in use now, the most it's held (main.c: never trimmed in a playtest build), its size)
	struct mallinfo mi = mallinfo();
	playlogNote("memory: heap %.1f MB in use, %.1f MB at most, of %.1f MB (%s)", mi.uordblks / 1048576.0f,
	            mi.arena / 1048576.0f, envGetHeapSize() / 1048576.0f, dataIsNew3DS() ? "New 3DS" : "Old 3DS");
}
// Each player has joined the scene (the intro or the spawner brings it in)
static bool       gPlayersIn[SCENE_MAX_PLAYERS];
#define gPlayerIn gPlayersIn[0]

// PlayerManager's players, for a scene: the ones still in the game (their PlayerIDs in the party's order) and their
// characters
static void setSessionPlayers(Scene* s)
{
	int8_t ids[SCENE_MAX_PLAYERS];
	int n = 0;
	for (int k = 0; k < gPlayerCount; k++)
		if (gInSession[k]) {
			s->sessionCharacters[n] = gPlayers[k].pf && !picking(k) ? gPlayers[k].pf->internalName : NULL; // (picking: none)
			ids[n++] = (int8_t)k;
		}
	s->sessionCharacterCount = n;
	s->sessionPicking = gCoop ? gCoop->picking : 0;
	if (gPlayerCount > 1)
		sceneSetSession(s, n, ids);
}

// The player the 3DS's view keeps on screen (drawing only): this 3DS's once it's in, else the first one in
static const Player* viewPlayer(void)
{
	int local = gCoop ? gCoop->local : 0;
	if (gPlayersIn[local])
		return &gPlayers[local];
	for (int k = 0; k < gPlayerCount; k++)
		if (gPlayersIn[k])
			return &gPlayers[k];
	return NULL;
}

static int gRoomsLoaded; // the rooms with their stage's data loaded and their scene set up
static int gRoom;        // the room playing (its scene, camera and stage the stage loop's scene, cam and st)

// PlayerManager.RemovePlayer for a co-op player whose 3DS has left the game, before the frame's tick: out of
// PlayerManager's players, then message 4 (JoinLeaveGame): the player itself (the host's handling: its grabs let go, an
// attack stopped), the enemies (their target, the Rat King's and Slash's throws), the survival manager (its votes);
// GameInfo's past score total takes its score. Then Scene2d.CleanupRemovedPlayers: out of the scene.
static void coopPlayerLeft(Scene* scene, int k)
{
	if (!gInSession[k])
		return;
	gInSession[k] = false;
	Player* p = &gPlayers[k];
	for (int r = 0; r < gRoomsLoaded; r++)
		setSessionPlayers(&gScenes[r]);
	if (gPlayersIn[k])
		playerLeaveGame(p);
	for (int i = 0; i < scene->objectCount; i++)
		if (scene->objects[i]->kind == OBJ_ENEMY && !scene->objects[i]->disposed)
			enemyOnPlayerLeft((Enemy*)scene->objects[i], scene, p);
	if (gSurvival)
		survivalOnPlayerLeft(gSurvival, k);
	gPastScoreTotal += picking(k) ? 0 : p->score; // (GamePlayerInfo.Score: 0 with no hero picked)
	if (gCoop)
		gCoop->picking &= ~(1u << k);
	gContState[k] = CONT_NONE; // (its panel back to PressToJoin)
	gContPicking[k] = false;
	gContScore[k] = 0;
	if (gPlayersIn[k]) {
		playerRemoveLeft(p, scene);
		gPlayersIn[k] = false;
	}
	playlogNote("co-op: player %d out of the game (score %d)", k + 1, p->score);
}

// ---- PuddleRendererObject (Stages 1, 4, 5; drawing only) and the Statue's shadow mask (Stage 16) ----

#define MAX_PUDDLES 30
// (gPuddleMask, gStatueMask: declared with the actors' globals)
static const AnimSet* gWaterData;    // (FX\Water: its Walkripple)
static float gPuddleDuration, gPuddleCheckTimer;
static struct { Vec3 pos; float time; } gPuddles[MAX_PUDDLES];
static int gPuddleCount;

// Ripples drawn in the flat pass through the puddle map: each at its frame for its age (GetFrameIDAtTime)
static void puddlesDraw(void* ctx, float viewX, float viewY)
{
	(void)ctx;
	const AnimSet* set = gWaterData && gPuddleCount ? sheetSet(gWaterData, FX_PALETTE) : NULL;
	if (!set)
		return;
	int a = animFind(gWaterData, "Walkripple");
	if (a < 0)
		return;
	const TanmAnim* an = &gWaterData->anims[a];
	stageMaskBegin(&gPuddleMask, viewX, viewY);
	for (int i = 0; i < gPuddleCount; i++) {
		float t = gPuddles[i].time;
		uint32_t f = an->firstFrame + (an->frameCount ? an->frameCount - 1 : 0);
		for (uint32_t k = 0; k < an->frameCount; k++) {
			t -= gWaterData->frames[an->firstFrame + k].duration;
			if (t < 0) {
				f = an->firstFrame + k;
				break;
			}
		}
		animDrawFrame(set, 0, f, floorf(gPuddles[i].pos.x - viewX), floorf(gPuddles[i].pos.y - gPuddles[i].pos.z - viewY), 0.5f,
		              false);
	}
	stageMaskEnd(&gPuddleMask, viewX, viewY);
}

// Its Init (a stage with a puddle map), and the Statue's mask
static void puddlesStart(int stageNumber, const Stage* st)
{
	stageMaskFree(&gPuddleMask);
	stageMaskFree(&gStatueMask);
	gPuddleCount = 0;
	gPuddleCheckTimer = 2;
	char base[48];
	snprintf(base, sizeof(base), "level/Stage_%02d_puddles", stageNumber);
	if (stageMaskLoad(&gPuddleMask, base, (float)st->hdr->playfieldW)) {
		gWaterData = dataSet("anim/FX/Water/Water.anm");
		int a = gWaterData ? animFind(gWaterData, "Walkripple") : -1;
		gPuddleDuration = 0;
		if (a >= 0) {
			preloadSheets(gWaterData, FX_PALETTE, (const char* const[]){ "Walkripple" }, 1);
			for (uint32_t k = 0; k < gWaterData->anims[a].frameCount; k++)
				gPuddleDuration += gWaterData->frames[gWaterData->anims[a].firstFrame + k].duration;
		}
		stageSetFlatHook(puddlesDraw, NULL);
	} else {
		stageSetFlatHook(NULL, NULL);
	}
	snprintf(base, sizeof(base), "level/Stage_%02d_statuemask", stageNumber);
	stageMaskLoad(&gStatueMask, base, (float)st->hdr->playfieldW);
}

static void puddlesFree(void)
{
	stageMaskFree(&gPuddleMask);
	stageMaskFree(&gStatueMask);
	stageSetFlatHook(NULL, NULL);
	gPuddleCount = 0;
}

// UpdatePuddles: the old ones gone once played; every character on the ground just landed (or, each second, moving)
// on screen leaves one where it is, 30 at most
static void puddlesTick(const Scene* s, float dt)
{
	if (!gPuddleMask.ok)
		return;
	for (int i = gPuddleCount - 1; i >= 0; i--) {
		gPuddles[i].time += dt;
		if (gPuddles[i].time > gPuddleDuration) {
			memmove(&gPuddles[i], &gPuddles[i + 1], (size_t)(gPuddleCount - i - 1) * sizeof(gPuddles[0]));
			gPuddleCount--;
		}
	}
	gPuddleCheckTimer -= dt;
	if (gPuddleCount >= MAX_PUDDLES)
		return;
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		if (o->kind != OBJ_PLAYER && o->kind != OBJ_ENEMY && o->kind != OBJ_BREAKABLE)
			continue;
		const Character* c = (const Character*)o;
		bool landed = charOnGround(c) && !c->previouslyOnGround; // (JustLanded)
		if (!charOnGround(c) || !o->active)
			continue;
		if (!landed && gPuddleCheckTimer < 0)
			landed = c->speed.x * c->speed.x + c->speed.y * c->speed.y > 0;
		if (landed && o->visibleOnScreen && gPuddleCount < MAX_PUDDLES) {
			gPuddles[gPuddleCount].pos = o->pos;
			gPuddles[gPuddleCount++].time = 0;
		}
	}
	if (gPuddleCheckTimer < 0)
		gPuddleCheckTimer = 1;
}

static void freeRooms(void)
{
	puddlesFree();
	for (int r = 0; r < gRoomsLoaded; r++) {
		sceneFree(&gScenes[r]);
		stageFree(&gStages[r]);
	}
	gRoomsLoaded = 0;
	dataPrefetchDrop(); // (a later room's sheets read ahead, never asked for)
}

static void onRoomExit(Scene* s, const LvlRoomExit* exit, void* ctx)
{
	(void)ctx;
	stageRoomsOnRoomExit(&gStageRooms, s, exit);
}

// Scene2d.SpawnPlayer for the intro cutscene and the spawner: a player (set up with the level) joins the scene there,
// and the camera starts following it too.
static bool gameSpawnPlayer(Scene* s, int id, Vec3 pos, bool forced, void* ctx)
{
	(void)ctx;
	if (id < 0 || id >= gPlayerCount || gPlayersIn[id] || !gInSession[id] || picking(id))
		return false;
	Player* p = &gPlayers[id];
	if (!gStory && p->lifeCount <= 0) // (GamePlayerInfo.CanCurrentlySpawn: lives left, story mode aside)
		return false;
	sceneAdd(s, &p->c.obj);
	playerLinkMessages(p);
	playerSpawn(p, pos.x, pos.y, pos.z, forced);
	cameraAddTarget(s->camera, p->c.obj.pos.x, p->c.obj.pos.y, p->c.floorHeight);
	gPlayersIn[id] = true;
	// (message 16, PlayerSpawned: every panel's; one holding a continue's score gives it back to its player)
	for (int k = 0; k < gPlayerCount; k++)
		if (gContScore[k] > 0) {
			gPlayers[k].score = gContScore[k];
			gContScore[k] = 0;
			playlogNote("continue: player %d's score %d back (player %d spawned)", k + 1, gPlayers[k].score, id + 1);
		}
	return true;
}

// Whether any player's in the scene
static bool anyPlayerIn(void)
{
	for (int i = 0; i < gPlayerCount; i++)
		if (gPlayersIn[i])
			return true;
	return false;
}

// Out of the scene, the last objects added to it (a player just set up, before its intro or the spawner brings it in)
static void sceneTakeBackLast(Scene* s)
{
	sceneUnaddPlayer(s, (Player*)s->objects[s->objectCount - 1]);
	s->objectCount--;
	if (!s->started)
		s->levelCount--;
}

// Whether the level starts with a cutscene that brings the player in: one that spawns it, or one that holds the
// spawner off (ApplyLockIfLevelStartCutscene) until it's over (the spawner then drops it in at its spawn point).
static bool levelIntroSpawnsPlayer(const Level* L)
{
	for (uint32_t i = 0; i < L->lh->cutscenePlayerCount; i++) {
		const CutscenePlayer* cp = &L->cutscenePlayers[i];
		if (!cp->proxy.obj.startActive || cp->scene != &gScenes[0]) // (the first room's)
			continue;
		if (cp->data->canSendCutsceneLock)
			return true;
		for (int k = 0; k < cp->cs->actionCount; k++)
			if (cp->actionData[k].kind == CS_SPAWN_PLAYER)
				return true;
	}
	return false;
}

#ifdef BOSS_TEST
// Test build (make BOSS_TEST=<stage number>): that stage starts just before its boss's camera block (the one whose
// zone holds the boss). The intro cutscenes that bring the player in are off, and the camera blocks before the
// boss's are dropped (the camera would lock onto them).
static bool bossTestSetup(Level* L, Scene* s, float* x, float* y)
{
	const SceneObject* bossEnemy = NULL;
	for (int i = 0; i < s->objectCount && !bossEnemy; i++)
		if (s->objects[i]->kind == OBJ_ENEMY && enemyIsBoss((const Enemy*)s->objects[i]))
			bossEnemy = s->objects[i];
	CamBlock* boss = NULL;
	for (int i = 0; i < s->objectCount && bossEnemy; i++) {
		if (s->objects[i]->kind != OBJ_CAMBLOCK)
			continue;
		CamBlock* b = (CamBlock*)s->objects[i];
		Rect z = rectOffset(b->data->zone, (int)b->obj.pos.x, (int)b->obj.pos.y);
		if (rectContainsPoint(z, bossEnemy->initialPos.x, bossEnemy->initialPos.y))
			boss = b;
	}
	if (!boss)
		return false;
	for (uint32_t i = 0; i < L->lh->cutscenePlayerCount; i++) {
		CutscenePlayer* cp = &L->cutscenePlayers[i];
		if (!cp->proxy.obj.startActive)
			continue;
		for (int k = 0; k < cp->cs->actionCount; k++)
			if (cp->actionData[k].kind == CS_SPAWN_PLAYER)
				cp->proxy.obj.startActive = false;
	}
	sceneReset(s);
	cameraObjectCollectBlocks(&L->camObjs[0], s);
	CameraObject* c = &L->camObjs[0];
	int n = 0;
	for (int i = 0; i < c->blockCount; i++)
		if (c->blocks[i]->data->pathPosRatio >= boss->data->pathPosRatio)
			c->blocks[n++] = c->blocks[i];
	c->blockCount = n;
	// (a little left of the block's zone, on the floor)
	*x = boss->obj.pos.x + boss->data->zone.x - 120;
	*y = boss->obj.pos.y + boss->data->zone.y + boss->data->zone.h - 30;
	return true;
}
#endif

// Each BasicAnim with its stage anim (same place, where the stage file has it, and animation): the scene object draws
// it from then on, on the anim's layer and palette.
static void linkStageAnims(Level* L, Stage* st, int room)
{
	const LvlObject* objs = (const LvlObject*)((const uint8_t*)L->blob + L->lh->objectsOffset);
	for (int k = L->roomFirst[room]; k < L->roomFirst[room] + L->roomObjects[room]; k++) {
		if (objs[k].kind != LVL_OBJ_BASICANIM)
			continue;
		uint32_t b = (uint32_t)objs[k].data;
		const BasicAnim* ba = &L->basicAnims[b];
		if (!ba->data)
			continue;
		for (uint32_t i = 0; i < st->hdr->animCount; i++) {
			const TstgAnim* a = &st->anims[i];
			if (st->animLive[i] || a->parallaxX != 0 || a->parallaxY != 0 || a->x != ba->data->decorPos[0] ||
			    a->y != ba->data->decorPos[1] || a->z != ba->data->decorPos[2] ||
			    strcasecmp(stageString(st, a->anim), ba->data->currentAnimation) != 0)
				continue;
			st->animLive[i] = true;
			L->basicLayers[b] = stageString(st, st->priorities[a->priority].name);
			L->basicRows[b] = a->palette;
			L->basicVariants[b] = a->variant;
			break;
		}
	}
	// The triggered fades: a texture's (its static image: the stage sprite the packer found for it) and a fading
	// BasicAnim's that the stage still draws (its anim, wherever the stage file has it, parallax and all) are drawn
	// with the object's alpha.
	memset(st->spriteAlpha, 0, st->hdr->spriteCount * sizeof(*st->spriteAlpha));
	memset(st->animAlpha, 0, st->hdr->animCount * sizeof(*st->animAlpha));
	for (int k = L->roomFirst[room]; k < L->roomFirst[room] + L->roomObjects[room]; k++) {
		if (objs[k].kind == LVL_OBJ_TEXTURE) {
			const TextureObject* t = &L->textures[objs[k].data];
			int i = t->data->stageSprite;
			if (i >= 0 && (uint32_t)i < st->hdr->spriteCount && !st->spriteAlpha[i])
				st->spriteAlpha[i] = &t->alpha;
		} else if (objs[k].kind == LVL_OBJ_BASICANIM) {
			const BasicAnim* ba = &L->basicAnims[objs[k].data];
			if (!ba->data || ba->fade.own == ba->fade.triggered)
				continue;
			for (uint32_t i = 0; i < st->hdr->animCount; i++) {
				const TstgAnim* a = &st->anims[i];
				if (!st->animLive[i] && !st->animAlpha[i] && a->x == ba->data->decorPos[0] && a->y == ba->data->decorPos[1] &&
				    a->z == ba->data->decorPos[2] && strcasecmp(stageString(st, a->anim), ba->data->currentAnimation) == 0) {
					st->animAlpha[i] = &ba->alpha;
					break;
				}
			}
		}
	}
}

// ---- The title card (GameContextManager, while a stage loads) ----

#define TITLE_CARD_FADE 0.5f  // (ColorFadeFX, in and out)
#define TITLE_CARD_SONG 6.0f  // (_songPlayingTimer: the card stays at least this long once in)

static void drawTitleCardFrame(C3D_RenderTarget* top, const TitleCard* tc, float fade)
{
	animNextFrame();
	frameBegin2D();
	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	C2D_SceneBegin(top);
	titleCardDraw(tc, fade);
	C3D_FrameEnd(0);
}

// SwitchToContext to a stage and the card's ticks: the card fades in from black; once in, the title card jingle
// plays, its voice line a second later, and it stays until its song's 6 seconds are up. (The game loads the stage
// meanwhile. Here all of it is loaded first, the card's pictures before the stage's (they'd find no room after:
// its corners take 12 MB), then the card plays, and titleCardOut fades it out.) The card back (NULL: none). ticked: the
// switch's last update (the load's, the card's first tick) drawn already, black, by the context before.
static TitleCard* titleCardIn(C3D_RenderTarget* top, TitleCard* tc, bool ticked)
{
	if (!tc)
		return NULL;
	float fade = TITLE_CARD_FADE, song = TITLE_CARD_SONG, delayVO = 1;
	bool fadedIn = false, playedJingle = false;
	if (ticked) {
		fade -= FRAME_TIME;
		titleCardTick(tc, FRAME_TIME);
	}
	while (aptMainLoop()) {
		hidScanInput();
		if (!fadedIn) {
			fade -= FRAME_TIME;
			if (fade <= 0)
				fadedIn = true;
		}
		titleCardTick(tc, FRAME_TIME);
		if (fadedIn) {
			if (!playedJingle) {
				playedJingle = true;
				audioPlayMusic("MISC_Title_Card", "", false, false, 1);
			}
			if (delayVO > 0) {
				delayVO -= FRAME_TIME;
				if (delayVO <= 0)
					audioPlayName(titleCardVO(tc));
			}
			if (song > 0)
				song -= FRAME_TIME;
		}
		audioTick(FRAME_TIME);
		titleCardBottomFade(fadedIn ? 1 : 1 - fade / TITLE_CARD_FADE); // (the bottom screen's picture with it)
		drawTitleCardFrame(top, tc, fadedIn ? 0 : fade / TITLE_CARD_FADE);
		if (fadedIn && song <= 0)
			break;
	}
	return tc;
}

// _titleCardFade.StartFade(0.5)'s update: the card ticks and is still drawn whole (its fade's intensity 1 - Progress,
// 0 as it starts); the fade out from the next update on.
static void titleCardStartFade(C3D_RenderTarget* top, TitleCard* tc)
{
	if (!aptMainLoop())
		return;
	hidScanInput();
	titleCardTick(tc, FRAME_TIME);
	audioTick(FRAME_TIME);
	drawTitleCardFrame(top, tc, 0);
}

// The stage loaded: the card fades out to black (then the stage shows), and goes.
static void titleCardOut(C3D_RenderTarget* top, TitleCard* tc)
{
	if (!tc)
		return;
	titleCardStartFade(top, tc);
	for (float t = TITLE_CARD_FADE; t > 0 && aptMainLoop();) {
		hidScanInput();
		t -= FRAME_TIME;
		titleCardTick(tc, FRAME_TIME);
		audioTick(FRAME_TIME);
		drawTitleCardFrame(top, tc, 1 - (t > 0 ? t : 0) / TITLE_CARD_FADE);
	}
	titleCardDestroy(tc);
}

// ---- The debug menu's memory sweep: every stage entry loaded in turn and played a few seconds, then a table of each
// one's graphics memory free and heap (in use, the most it's held: main.c's playtest builds never trim it), on the
// bottom screen and in the playtest log. For the Old 3DS's heap size (main.c's SMALL_HEAP_SIZE). ----

#define SWEEP_SECONDS 3.0f
#define SWEEP_MAX     32

typedef struct {
	char  name[16];
	float freeMB, heapMB, heapPeakMB; // (freeMB < 0: it didn't load)
} SweepRow;

// "Stage/Stage_07/Level_07_part2_complete.stg" -> "Level_07_part2"
static void sweepName(const char* path, char* out, size_t max)
{
	const char* base = strrchr(path, '/');
	base = base ? base + 1 : path;
	size_t n = strcspn(base, ".");
	const char* c = strstr(base, "_complete");
	if (c && (size_t)(c - base) < n)
		n = (size_t)(c - base);
	snprintf(out, max, "%.*s", (int)n, base);
}

static void sweepRecord(SweepRow* row, const char* path, bool loaded)
{
	struct mallinfo mi = mallinfo();
	sweepName(path, row->name, sizeof(row->name));
	row->freeMB = loaded ? linearSpaceFree() / 1048576.0f : -1;
	row->heapMB = mi.uordblks / 1048576.0f;
	row->heapPeakMB = mi.arena / 1048576.0f;
	playlogNote("sweep: %s %s, graphics free %.1f MB, heap %.1f MB in use, %.1f MB at most, of %.1f MB", row->name,
	            loaded ? "loaded" : "FAILED to load", loaded ? row->freeMB : 0.0f, row->heapMB, row->heapPeakMB,
	            envGetHeapSize() / 1048576.0f);
}

static void sweepPrint(const SweepRow* rows, int count)
{
	consoleClear();
	// (the graphics memory there is in all: what a stage's free memory is out of)
	printf("%s: heap %.0f MB, graphics %.1f MB\n", dataIsNew3DS() ? "New 3DS" : "Old 3DS",
	       envGetHeapSize() / 1048576.0f, envGetLinearHeapSize() / 1048576.0f);
	playlogNote("sweep: %s, heap %.1f MB, graphics %.1f MB in all", dataIsNew3DS() ? "New 3DS" : "Old 3DS",
	            envGetHeapSize() / 1048576.0f, envGetLinearHeapSize() / 1048576.0f);
	printf("%-15s %6s %6s %6s\n", "stage", "free", "heap", "peak");
	float peak = 0, leastFree = 1e9f;
	for (int i = 0; i < count; i++) {
		if (rows[i].freeMB < 0)
			printf("%-15s \x1b[31mfailed\x1b[0m %6.1f %6.1f\n", rows[i].name, rows[i].heapMB, rows[i].heapPeakMB);
		else
			printf("%-15s %6.1f %6.1f %6.1f\n", rows[i].name, rows[i].freeMB, rows[i].heapMB, rows[i].heapPeakMB);
		peak = rows[i].heapPeakMB > peak ? rows[i].heapPeakMB : peak;
		if (rows[i].freeMB >= 0 && rows[i].freeMB < leastFree)
			leastFree = rows[i].freeMB;
	}
	printf("heap peak %.1f MB, least free %.1f MB\nSTART: the menu", peak, leastFree);
	playlogNote("sweep: done, heap peak %.1f MB, least graphics free %.1f MB", peak, leastFree);
	playlogFlush();
}

// What the pause menu shows: the stage's time (arcade: the session's before it too) and the difficulty; story mode's
// challenges, the stage's secrets found (the save's record of it) of its total, the player's character and power level
static PauseInfo pauseInfo(const Scene* scene, const Player* pl, const GameStory* story)
{
	PauseInfo info = { (gStory ? 0 : gArcadeSessionTime) + scene->timeInStage, gDifficulty, gStory };
	// (the multiplayer dash: an arcade game with no other player in it, this 3DS the party's host or no party yet;
	// another 3DS can join it as it goes)
	int me = gCoop ? gCoop->local : 0;
	bool alone = true;
	for (int k = 0; k < gPlayerCount; k++)
		if (k != me && gInSession[k])
			alone = false;
	info.partyUp = alone && me == 0 && (partyState() == PARTY_OFFLINE || partyIsHost());
	info.animSet = pl->chr ? pl->chr->animSet : NULL;
	info.heroPalette = paletteOf(pl);
	if (gStory) {
		const SaveLevelInfo* l = saveLevelInfo(saveGet(), gStoryStage);
		info.challenges = &gChallenges;
		info.secretsFound = l ? l->cameoCount + l->collectibleCount : 0;
		info.secretsTotal = story ? story->secrets : 0;
		info.character = pl->pf ? pl->pf->internalName : "";
		info.palette = gPlayerPalette;
		info.powerLevel = pl->powerLevel;
	}
	return info;
}

// Scene2d.Tick's last part: the cameras (followed, their shake: the camera object's PostTick), then the spawner. A
// frame's, after the objects and the HUD; a pause's resume's, held back from the frame that paused.
static void stageCameraTick(Scene* scene, StageCamera* cam, Stage* st, Player* pl)
{
	(void)pl;
	if (!anyPlayerIn()) {
		cameraUpdateNoPlayer(cam); // (no one to follow yet: the camera holds)
	} else if (gPlayerCount == 1) {
		if (playerShouldCameraTarget(pl))
			cameraUpdate(cam, pl->c.obj.pos.x, pl->c.obj.pos.y, pl->c.floorHeight, FRAME_TIME);
		else
			cameraUpdateNoTarget(cam, FRAME_TIME);
	} else { // (GameCamera2d's targets: the players it follows, their box's middle)
		float points[SCENE_MAX_PLAYERS][2];
		int n = 0;
		for (int i = 0; i < gPlayerCount; i++)
			if (gPlayersIn[i] && playerCameraPoint(&gPlayers[i], &points[n][0], &points[n][1]))
				n++;
		if (n > 0)
			cameraUpdateGroup(cam, (const float (*)[2])points, n, FRAME_TIME);
		else
			cameraUpdateNoTarget(cam, FRAME_TIME);
	}
	stageUpdate(st, FRAME_TIME); // (the camera's shake: the camera object's PostTick)
	sceneTickSpawner(scene, FRAME_TIME); // (the player in, once the spawner's on)
}

static bool gPauseResumePending; // (the frame that paused: its PostTick and cameras still to come, at the resume)

// ---- Local wireless co-op: the lockstep (netplay.c) ----

static Netplay  gNet;
static uint32_t gNetSession; // (each stage load's number: another's packets dropped)
static u32      gNetDown;    // (hidKeysDown since this 3DS's last input went)
static int      gNetWaiting; // (frames waited for the others' inputs)
static uint32_t gNetWaitedTotal; // (all this game's)
static int      gPausedBy;   // (co-op: the player whose START paused the game: the pause menu is theirs)

static float    gNetOldX[SCENE_MAX_PLAYERS], gNetOldY[SCENE_MAX_PLAYERS]; // (each player's stick the frame before)

static uint32_t netNowMs(void) { return (uint32_t)osGetTime(); }

// The game's state in a number: the random generator's place, every object's kind, place and activity, every
// player's numbers. Compared between the 3DSes every NET_PRINT_EVERY frames.
static uint32_t coopFingerprint(const Scene* s)
{
	uint32_t h = 2166136261u;
#define NET_MIX(v) (h = (h ^ (uint32_t)(v)) * 16777619u)
	NET_MIX(gRandom.mti);
	NET_MIX(gRandom.mt[gRandom.mti % 624]);
	NET_MIX(s->objectCount);
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		uint32_t p[3];
		memcpy(p, &o->pos, sizeof(p));
		NET_MIX(o->kind);
		NET_MIX(o->active);
		NET_MIX(p[0]);
		NET_MIX(p[1]);
		NET_MIX(p[2]);
	}
	for (int k = 0; k < gPlayerCount; k++) {
		const Player* pl = &gPlayers[k];
		NET_MIX(gPlayersIn[k]);
		NET_MIX(pl->c.hp);
		NET_MIX(pl->c.state);
		NET_MIX(pl->score);
		NET_MIX(pl->lifeCount);
	}
#undef NET_MIX
	return h;
}

// What each of the last frames was (PERF_LOG builds), written to playtest.log when the 3DSes part: the two logs side by
// side give the first frame that differs, and whether it's the inputs, the random generator, a player or an object.
#define NET_TRACE 256
typedef struct {
	uint32_t frame, objects, held[NET_MAX_PLAYERS];
	int16_t  mti, count, state[NET_MAX_PLAYERS], hp[NET_MAX_PLAYERS], cx[NET_MAX_PLAYERS], cy[NET_MAX_PLAYERS];
	float    x[NET_MAX_PLAYERS], y[NET_MAX_PLAYERS];
	bool     paused;
} NetTrace;
static NetTrace gNetTrace[NET_TRACE];
static uint32_t gNetTraced;

static void coopTraceReset(void) { gNetTraced = 0; }

static void coopTraceFrame(const Scene* s, const NetInput* in, uint32_t frame, bool paused)
{
#ifdef PERF_LOG
	NetTrace* t = &gNetTrace[gNetTraced++ % NET_TRACE];
	uint32_t h = 2166136261u;
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		uint32_t p[3];
		memcpy(p, &o->pos, sizeof(p));
		h = (h ^ ((uint32_t)o->kind << 1 | o->active)) * 16777619u;
		for (int k = 0; k < 3; k++)
			h = (h ^ p[k]) * 16777619u;
	}
	*t = (NetTrace){ .frame = frame, .objects = h, .mti = (int16_t)gRandom.mti, .count = (int16_t)s->objectCount, .paused = paused };
	for (int k = 0; k < gPlayerCount; k++) {
		const Character* c = &gPlayers[k].c;
		t->held[k] = in[k].held;
		t->cx[k] = in[k].cx;
		t->cy[k] = in[k].cy;
		t->state[k] = (int16_t)c->state;
		t->hp[k] = (int16_t)c->hp;
		t->x[k] = c->obj.pos.x;
		t->y[k] = c->obj.pos.y;
	}
#else
	(void)s, (void)in, (void)frame, (void)paused;
#endif
}

static void coopTraceWrite(void)
{
#ifdef PERF_LOG
	uint32_t n = gNetTraced < NET_TRACE ? gNetTraced : NET_TRACE;
	for (uint32_t i = gNetTraced - n; i < gNetTraced; i++) {
		const NetTrace* t = &gNetTrace[i % NET_TRACE];
		playlogNote("T %u%s rng %d obj %d %08lx | %lx %d,%d st %d hp %d %.3f,%.3f | %lx %d,%d st %d hp %d %.3f,%.3f", (unsigned)t->frame,
		            t->paused ? "p" : "", t->mti, t->count, (unsigned long)t->objects, (unsigned long)t->held[0], t->cx[0], t->cy[0],
		            t->state[0], t->hp[0], t->x[0], t->y[0], (unsigned long)t->held[1], t->cx[1], t->cy[1], t->state[1], t->hp[1],
		            t->x[1], t->y[1]);
		if (i % 16 == 0)
			playlogFlush();
	}
	playlogFlush();
#endif
}

// The random generator at a stage load's start and end: seeded alike on every 3DS (what each one's menus and loading
// drew from it before isn't the others')
static void coopSeed(const GameCoop* coop, uint32_t salt)
{
	randomSeed(&gRandom, (int)(coop->seed ^ (gNetSession * 2654435761u) ^ salt));
}

// The stage loaded: its lockstep from its first frame (every 3DS's first inputs empty)
static void coopLoadDone(GameCoop* coop)
{
	coopSeed(coop, 0x5BD1E995u);
	netplayStart(&gNet, &coop->link, gNetSession, coop->local, coop->players, netNowMs()); // (those that left: still out)
	gNetDown = 0;
	gNetWaiting = 0;
	gPausedBy = 0;
	memset(gNetOldX, 0, sizeof(gNetOldX));
	memset(gNetOldY, 0, sizeof(gNetOldY));
}

#ifdef COOP_SELFTEST
// The self-test build's (make COOP_SELFTEST=<frames>) player 1: a fixed pattern for each frame, not the buttons (walking
// right, back now and then, across the lanes, attacks, jumps, a special)
static u32 selftestHeld(uint32_t f)
{
	u32 held = 0;
	if (f % 24 < 2)
		held |= KEY_Y;
	if (f % 170 < 3)
		held |= KEY_B;
	if (f % 1000 == 500)
		held |= KEY_X;
	return held;
}
NetInput coopSelftestInput(uint32_t f)
{
	uint32_t t = f % 600;
	NetInput in = { selftestHeld(f), f ? selftestHeld(f) & ~selftestHeld(f - 1) : 0, 0, 0 };
	in.cx = (int16_t)(t < 420 ? 150 : t < 520 ? -150 : 0);
	in.cy = (int16_t)((f / 600) % 2 ? 90 : -90);
	return in;
}
static FILE* gSelftestCapture; // (the top screen every 300 frames: demo/coop_capture.raw, the demo build's records)
#endif

// The line shown while waiting for the other 3DS, on the bottom screen's last two rows over the stage's picture: what's
// under it kept, and put back once it's done; the console's cursor home after it, so its own every-so-often clear, for
// when something's been printed, leaves the picture be
#define WAIT_LINE_H 16
static void coopWaitLine(bool show)
{
	static u16 under[GSP_SCREEN_HEIGHT_BOTTOM][WAIT_LINE_H]; // (the screen's columns from its left, each from its bottom)
	u16 fbW, fbH;
	u16* fb = (u16*)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &fbW, &fbH);
	if (!fb || fbH != GSP_SCREEN_HEIGHT_BOTTOM || gfxGetScreenFormat(GFX_BOTTOM) != GSP_RGB565_OES)
		return;
	for (int x = 0; x < fbH; x++) {
		if (show)
			memcpy(under[x], fb + x * fbW, sizeof(under[x]));
		else
			memcpy(fb + x * fbW, under[x], sizeof(under[x]));
	}
	if (show) // (40 columns: a longer line would go on to a next row, and scroll the screen)
		printf("\x1b[29;1HWaiting for the other 3DS...\x1b[K\x1b[30;1HSTART+SELECT: leave\x1b[K\x1b[1;1H");
	else
		GSPGPU_FlushDataCache(fb, (u32)fbW * fbH * 2);
}

// A party's game begun (its lockstep's number: a quit counts in any of its loads; everyone in it)
static void coopGameStart(GameCoop* coop)
{
	if (!coop || coop->started)
		return;
	coop->started = true;
	coop->host = 0;
	coop->left = 0;
	netplaySetGame(&gNet, coop->seed);
}

// A player out of the game from a frame on (its inputs up to it played; UINT32_MAX: all of them here): the lockstep
// stops waiting for it, and the host's part is the one left's (PC's host migration)
static void coopDrop(GameCoop* coop, int player, uint32_t at)
{
	if (player == coop->local || (coop->left >> player & 1))
		return;
	netplayDrop(&gNet, player, at);
	coop->left |= 1u << player;
	if (coop->host == player)
		coop->host = coop->local;
	playlogNote("co-op: player %d left the game (its inputs end at frame %u; frame %u)", player + 1,
	            (unsigned)gNet.until[player], (unsigned)gNet.frame);
}

// The next frame's inputs, every player's (this 3DS's read and sent; a player that's left the game, empty ones): 1 once
// they're all in, 0 waiting for them, -1 the game's over (coop->ended says why)
static int coopStep(GameCoop* coop, NetInput out[NET_MAX_PLAYERS])
{
	gNetDown |= hidKeysDown();
	if (gNetMute) // (this 3DS's buttons its own meanwhile: none in the step, none kept for after)
		gNetDown = 0;
	if (netplayWantsLocal(&gNet)) {
		circlePosition cp;
		hidCircleRead(&cp);
		NetInput in = { hidKeysHeld(), gNetDown, cp.dx, cp.dy };
		if (gNetMute)
			in = (NetInput){ 0 };
#ifdef COOP_SELFTEST
		{ // (P1 the pattern; P2, the guest's, P1's half a second late, as the loopback's would be)
			uint32_t f = gNet.have[gNet.local];
			in = (NetInput){ 0 };
			if (gNet.local == 0)
				in = coopSelftestInput(f);
			else if (f >= COOP_SELFTEST_LAG + NET_INPUT_DELAY && f - COOP_SELFTEST_LAG < gNet.have[0])
				in = gNet.in[0][(f - COOP_SELFTEST_LAG) % NET_RING];
		}
#endif
		gNetDown = 0;
		netplayAddLocal(&gNet, &in);
	}
#ifdef COOP_SELFTEST
	if (gNet.frame >= COOP_SELFTEST) { // (its frames done)
		coop->ended = COOP_END_MENU;
		playlogNote("coop selftest: done, %u frames, %u stalls", (unsigned)gNet.frame, (unsigned)gNetWaitedTotal);
		return -1;
	}
#endif
	netplayPump(&gNet, netNowMs());
	if (gNet.desyncFrame >= 0) {
		coop->ended = COOP_END_DESYNC;
		coop->desyncFrame = gNet.desyncFrame;
		playlogNote("co-op: desync, the fingerprints differ at frame %lld (player %d here)", (long long)gNet.desyncFrame,
		            coop->local + 1);
		coopTraceWrite();
		return -1;
	}
	if (netplayPeerQuit(&gNet) && gNet.quitDesync) { // (it saw the games part before this one did: its record here too)
		coop->ended = COOP_END_DESYNC;
		coop->desyncFrame = gNet.frame;
		playlogNote("co-op: desync, seen by the other 3DS; at frame %u here (player %d)", (unsigned)gNet.frame, coop->local + 1);
		coopTraceWrite();
		return -1;
	}
	// (a player whose 3DS left the game (said so, or a while without a word from it; before its first one this load, it
	// may still be loading): out of it, its inputs here played, empty ones after them; the game goes on without it, the
	// host's part the one left's (PC's host migration))
	uint32_t gone = netplayQuitters(&gNet) | netplaySilent(&gNet, gNet.packetsIn ? 8000u : 60000u);
	for (int p = 0; p < gNet.players; p++)
		if (gone >> p & 1)
			coopDrop(coop, p, UINT32_MAX);
	if (netplayReady(&gNet)) {
		netplayTake(&gNet, out);
		if (gNetWaiting >= 30)
			coopWaitLine(false);
		gNetWaiting = 0;
		return 1;
	}
	if ((hidKeysHeld() & (KEY_START | KEY_SELECT)) == (KEY_START | KEY_SELECT)) {
		netplaySendQuit(&gNet);
		coop->ended = COOP_END_GAVE_UP;
		return -1;
	}
	gNetWaitedTotal++;
	if (++gNetWaiting == 30)
		coopWaitLine(true);
	return 0;
}

// Co-op outside a stage (story mode's world map): its own lockstep session, alike on every 3DS (another number than any
// stage load's), every player's first inputs empty
static void coopBeginSession(GameCoop* coop, uint32_t session)
{
	netplayStart(&gNet, &coop->link, session, coop->local, coop->players, netNowMs());
	gNetDown = 0;
	gNetWaiting = 0;
	gNetMute = false;
}

// (the world map: this 3DS's own Turtle Lair up, its player's buttons its own, empty ones in the step)
void gameCoopMute(bool mute) { gNetMute = mute; }

void gameCoopBegin(GameCoop* coop, uint32_t session)
{
	coop->ended = COOP_END_QUIT;
	coopBeginSession(coop, session);
}

int gameCoopStep(GameCoop* coop, NetInput out[NET_MAX_PLAYERS]) { return coopStep(coop, out); }

uint32_t gameCoopLeft(const GameCoop* coop) { return coop->left; }

// The last level's endings starting in co-op (CutsceneContext.DisconnectOnStart): the other 3DS told, this one's game
// its own from here (its player's ending, skip, credits), *coop NULL, *parted the game's
static void coopPart(GameCoop** coop, GameCoop** parted)
{
	if (!*coop || !gCoopParting)
		return;
	gCoopParting = false;
	netplaySendQuit(&gNet);
	playlogNote("co-op: the last level's endings, each 3DS's own (frame %u, packets %u in, %u out)", (unsigned)gNet.frame,
	            (unsigned)gNet.packetsIn, (unsigned)gNet.packetsOut);
	*parted = *coop;
	*coop = NULL;
	gCoop = NULL;
	pauseSetWhose(PAUSE_ALONE);
}

void gameCoopPrint(uint32_t frame, uint32_t print) { netplayPrint(&gNet, frame, print); }

void gameCoopLeave(void) { netplaySendQuit(&gNet); }

// (a co-op menu's buttons: the host's from the lockstep)
static GameCoop* gCoopMenu;
static int coopMenuStep(u32* down)
{
	NetInput in[NET_MAX_PLAYERS];
	int r = coopStep(gCoopMenu, in);
	*down = r > 0 ? in[gCoopMenu->host].down : 0;
	return r;
}

// Every player out (MainHUD.ShouldGameOver): each one in the scene KO'd with no lives left, none still to come in with
// lives (the spawner's yet to bring it in: one picking its hero again after a continue too). Then in arcade, a co-op
// game's: everyone's panel at Game Over, or no continues left, or a player alone (CharacterSelectionContainer
// .EveryoneGameOver, ArcadeContinuesLeft, PlayerManager.Players.Count).
static bool playersOut(void)
{
	bool any = false;
	int players = 0;
	for (int k = 0; k < gPlayerCount; k++) {
		if (!gInSession[k]) // (PlayerManager's players only)
			continue;
		players++;
		const Player* p = &gPlayers[k];
		bool ko = p->c.state == PLAYER_STATE_KO || p->c.state == 63;
		if (gPlayersIn[k] ? !(ko && p->lifeCount <= 0) : (!picking(k) || gContPicking[k]) && p->lifeCount > 0)
			return false; // (CanCurrentlySpawn)
		any |= gPlayersIn[k];
	}
	if (!any)
		return false;
	if (gStory || !gCoop)
		return true;
	bool everyoneOver = true;
	for (int k = 0; k < gPlayerCount; k++)
		if (gInSession[k] && gContState[k] != CONT_OVER)
			everyoneOver = false;
	if (everyoneOver)
		return true;
	return gContinuesLeft > 0 ? players <= 1 : true;
}

// The players' buttons together (co-op: what's the game's, not one player's: the completion screen, the HUD)
static u32 netAll(const NetInput* in, bool held)
{
	u32 all = 0;
	for (int k = 0; k < gPlayerCount; k++)
		all |= held ? in[k].held : in[k].down;
	return all;
}

// MainHUD.Paused = true: the pause menu open
static bool openPause(const Scene* scene, const Player* pl, const GameStory* story,
                      const GameFont* (*fonts)(const char* name), int* logWriteIn)
{
	PauseInfo info = pauseInfo(scene, pl, story);
	// (without the preload, its sheets load as it opens: not late loads)
	bool logging = animSetLateLogging(false);
	const char* last;
	int late = animLateLoads(&last);
	char saved[96];
	snprintf(saved, sizeof(saved), "%s", last);
	bool open = pauseOpen(fonts, &info);
	animSetLateLoads(late, saved);
	animSetLateLogging(logging);
	// (the log written out a few frames later, the menu already shown: an SD card write can take long)
	*logWriteIn = PAUSE_LOG_WRITE_FRAMES;
#ifdef INPUT_RECORDER
	if (open) // (the recording's end)
		recEndRecording(true);
#endif
	return open;
}

// The snapshot (snapshot.h, a player joining a co-op game in progress): the stage's state as the game holds it. The
// rest of what's here is this 3DS's own: graphics, sounds, the HUD's look, the network.
static void gameSnapStatics(void)
{
	// (the program's code and data, where every copy of the build has them: pointers there stay as they are)
	extern char __start__[], __end__[];
	snapSetImage((uintptr_t)__start__, (uintptr_t)__end__);
	snapSetLinear(linearAlloc, linearFree); // (a survival dimension's enemies and projectiles: in the linear heap)
	sceneSnapStatics();
	SNAP_STATIC(gScenes, Scene);
	SNAP_STATIC(gCams, StageCamera);
	SNAP_STATIC(gMaps, CollisionMap);
	SNAP_STATIC(gStageRooms, StageRooms);
	SNAP_STATIC(gLevel, Level);
	SNAP_STATIC(gPlayers, Player);
	SNAP_STATIC(gPlayersIn, bool);
	SNAP_STATIC(gInSession, bool);
	SNAP_STATIC(gPastScoreTotal, int);
	SNAP_STATIC(gChallenges, Challenges);
	SNAP_STATIC(gArcadeInfo, ArcadeCarry);
	SNAP_STATIC(gContinuesLeft, int);
	SNAP_STATIC(gContState, int);
	SNAP_STATIC(gContNo, bool);
	SNAP_STATIC(gContScore, int);
	SNAP_STATIC(gContPicking, bool);
	SNAP_STATIC(gArcadeSessionTime, float);
	SNAP_STATIC(gPlayedLevelIntroVO, bool); // (its line's pick draws from the game's generator)
	SNAP_STATIC(gDelayLevelIntroVO, float);
	SNAP_STATIC(gContextSkips, int);
	SNAP_STATIC(gContextSwitching, bool);
	SNAP_STATIC(gContextSwitched, bool);
	SNAP_STATIC(gCalledGameOver, bool);
	SNAP_STATIC(gDelayGameOver, float);
	SNAP_STATIC(gNetOldX, float); // (the players' sticks a frame ago: their "just pressed")
	SNAP_STATIC(gNetOldY, float);
	SNAP_STATIC(gRoom, int);
}

// (the party's host, a place free in its game for a guest that may be waiting in its character select: the guest told
// the game stops a while, a load's)
static void holdWaitingGuest(const GameCoop* coop)
{
	if (partyIsHost() && (!coop || (coop->local == 0 && coop->left)))
		partyHold();
}

// The joining side: the host's state just taken in place of the stage this 3DS loaded (its first room playing). What's
// this 3DS's own follows it: the playing room's graphics (and the first one's gone), its scene, camera and stage.
static void takeSnapshotRoom(Scene** scene, StageCamera** cam, Stage** st)
{
	sceneSnapRestored();
	int room = gRoom >= 0 && gRoom < gRoomsLoaded ? gRoom : 0;
	if (room != 0) {
		stageFreeGraphics(*st);
		*st = &gStages[room];
		dataDecodeBegin();
		if (!stageLoadGraphics(*st))
			printf("\x1b[31mCan't load the room's stage graphics.\x1b[0m\n");
		stageLoadAnimSets(*st);
		dataDecodeEnd();
	}
	*scene = &gScenes[room];
	*cam = &gCams[room];
}

#ifdef SNAP_SELFTEST
// The snapshot's self-test build (make COOP_SELFTEST=<frames> SNAP_SELFTEST=<frame>): at that frame of the stage the
// state's copied out; the next SNAPTEST_FRAMES frames are played, their inputs and fingerprints kept; then the stage's
// loaded again, the copy taken in as a joining 3DS would, and those frames played again from the same inputs. Every
// frame's fingerprint must be the same (playtest.log: "snaptest").
#define SNAPTEST_FRAMES 600
static struct {
	int        phase; // 0 playing to the frame, 1 keeping the frames, 2 loading again, 3 playing them again, 4 done
	SnapBuffer desc, bytes;
	NetInput   in[SNAPTEST_FRAMES][NET_MAX_PLAYERS];
	uint32_t   print[SNAPTEST_FRAMES];
	int        n, at;
} gSnapTest;

static bool snapTestLoadAsset(void* ctx, const char* key)
{
	(void)ctx;
	return !strncmp(key, "set ", 4) && dataSet(key + 4) != NULL;
}
#endif

#include "game_join.inl"

// ---- A co-op arcade game's continues (CharacterSelectionPanel's game mode: StateReady out of lives, StateContinue,
// UseContinue, StateGameOver). The PC's host decides a continue and tells the others (ContinueAction, ConfirmUseContinue);
// here every 3DS does it at once from the player's lockstep buttons. ----

// PlayerManager.Players.Count
static int sessionPlayerCount(void)
{
	int n = 0;
	for (int k = 0; k < gPlayerCount; k++)
		n += gInSession[k];
	return n;
}

static bool coopArcade(void) { return gCoop && !gStory; }

// (a continue taken this frame: its panel's StateSelectCharacter ticks from the next one, its A not a pick too)
static bool gContJustNow[SCENE_MAX_PLAYERS];

// StateSelectCharacter after StateContinue: its hero and palette as they were (CurrentSelection, CurrentPalette), the
// player picking from its own save's heroes (its options' copy: the same on both 3DSes)
static void continuePick(const JoinEnv* e, Scene* scene, int k)
{
	GameCoop* coop = gCoop;
	JoinHeroes* o = &gPickHeroes[k];
	memset(o, 0, sizeof(*o));
	o->open = coop->controls[k].heroesOpen;
	memcpy(o->palettes, coop->controls[k].heroPalettes, sizeof(o->palettes));
	o->classicPalette = coop->controls[k].classicPalette;
	coop->picking |= 1u << k;
	for (int r = 0; r < gRoomsLoaded; r++)
		setSessionPlayers(&gScenes[r]);
	scene->spawnPlayer = gameSpawnPlayer;
	pickPreloadPanels();
	int hero = pickHeroOfProject(coop->animProject[k]);
	gPickHero[k] = hero >= 0 ? hero : pickAvailable(coop, k, k - 1, 1);
	gPickPalette[k] = coop->selectedPalette[k] > 0 ? coop->selectedPalette[k] : DEFAULT_PALETTE;
	pickShow(e, k);
}

// UseContinue: a continue less, the player's score held for the next spawn, out of the scene (Scene2d.RemovePlayer), its
// hero picked again with the lives a game starts with (SelectedCharacter 255, SelectedPalette 1)
static void continueUse(const JoinEnv* e, Scene* scene, int k)
{
	Player* p = &gPlayers[k];
	gContinuesLeft--;
	gContScore[k] = p->score;
	p->score = 0;
	if (gPlayersIn[k]) {
		playerRemoveLeft(p, scene);
		gPlayersIn[k] = false;
	}
	p->lifeCount = gSettings.arcadeStartingLifeCount[gDifficulty];
	gContState[k] = CONT_NONE;
	gContPicking[k] = true;
	gContJustNow[k] = true;
	continuePick(e, scene, k);
	playlogNote("continue: player %d continues (%d left, score %d held), picking its hero again (frame %u)", k + 1,
	            gContinuesLeft, gContScore[k], (unsigned)gNet.frame);
}

// The players' panels past StateReady (CharacterSelectionContainer.Tick: MainHUD.Tick's, before its ShouldGameOver), each
// from its own player's buttons: out of lives with no health, its Continue? (more than one player, continues left) or
// its Game Over; Continue?'s left and right its YES or NO (MenuMove), A its choice (MenuAccept: UseContinue, or Game
// Over); the continues gone meanwhile, Game Over.
static void continueTick(const JoinEnv* e, Scene* scene, const NetInput* in)
{
	memset(gContJustNow, 0, sizeof(gContJustNow));
	if (!coopArcade())
		return;
	int players = sessionPlayerCount();
	for (int k = 0; k < gPlayerCount; k++) {
		if (!gInSession[k] || picking(k))
			continue;
		const Player* p = &gPlayers[k];
		if (gContState[k] == CONT_NONE) {
			if (gPlayersIn[k] && p->lifeCount <= 0 && p->c.hp == 0) {
				gContState[k] = players > 1 && gContinuesLeft > 0 ? CONT_PROMPT : CONT_OVER;
				gContNo[k] = false; // (StateContinue's constructor: ContinueSelection YES)
				playlogNote("continue: player %d out of lives: %s (%d continues left, frame %u)", k + 1,
				            gContState[k] == CONT_PROMPT ? "Continue?" : "Game Over", gContinuesLeft, (unsigned)gNet.frame);
			}
		} else if (gContState[k] == CONT_PROMPT) {
			if (gContinuesLeft <= 0) {
				gContState[k] = CONT_OVER;
				continue;
			}
			u32 down = in[k].down;
			if (down & (KEY_LEFT | KEY_RIGHT))
				gContNo[k] = !gContNo[k];
			if (!(down & KEY_A))
				continue;
			if (!gContNo[k]) {
				continueUse(e, scene, k);
			} else { // (CancelContinue)
				gContState[k] = CONT_OVER;
				playlogNote("continue: player %d said no (frame %u)", k + 1, (unsigned)gNet.frame);
			}
		}
	}
}

// Each player's panel as the continues have it, for the HUDs' tick (drawing only)
static void continuePanelsShow(const JoinEnv* e)
{
	for (int k = 0; coopArcade() && k < gPlayerCount; k++)
		if (gInSession[k] && !picking(k))
			hudPanelContinue(k ? e->hudOthers[k] : e->hud,
			                 gContState[k] == CONT_PROMPT ? 6 : gContState[k] == CONT_OVER ? 5 : 0, !gContNo[k],
			                 gContinuesLeft);
}

// CharacterSelectionContainer.Reset (a scene's MainHUD.Reset: the stage's start, a room's): each player's new panel as
// its player is: out of lives in arcade, its Continue? with continues left, else its Game Over (asked again: the old
// panel's answer and a continue's score held over gone with it). One still picking its hero (pickers: at a room's; the
// stage's start has joinPickResume) picks from the start again (StateSelectCharacter's constructor from none).
static void continuePanelsReset(const JoinEnv* e, bool pickers)
{
	for (int k = 0; k < SCENE_MAX_PLAYERS; k++) {
		gContScore[k] = 0;
		gContNo[k] = false;
		gContState[k] = CONT_NONE;
		if (k >= gPlayerCount || !gInSession[k]) {
			gContPicking[k] = false;
			continue;
		}
		if (picking(k)) {
			if (pickers) {
				gPickHero[k] = pickAvailable(gCoop, k, k - 1, 1);
				gPickPalette[k] = DEFAULT_PALETTE;
				pickShow(e, k);
			}
			continue;
		}
		gContPicking[k] = false;
		if (coopArcade() && gPlayers[k].lifeCount <= 0)
			gContState[k] = gContinuesLeft <= 0 ? CONT_OVER : CONT_PROMPT;
	}
}

// (the joining 3DS: its JOIN_READY said each frame of this session till the host's first inputs come; 0 none)
static uint32_t gJoinReadySession;

bool gameRun(C3D_RenderTarget* top, const char* animProject, int palette, int difficulty, GameStory* story,
             GameCoop* coop)
{
	gameSnapStatics();
	joinSnapStatics();
	gStory = story != NULL;
	gCoop = coop;
	memset(gContState, 0, sizeof(gContState)); // (a new game's panels)
	memset(gContPicking, 0, sizeof(gContPicking));
	memset(gContScore, 0, sizeof(gContScore));
	gPlayerCount = coop ? coop->players : 1;
	if (coop)
		coop->ended = COOP_END_QUIT;
	const int local = coop ? coop->local : 0; // (this 3DS's player)
	const bool partyGame = coop != NULL;      // (a party's game from its start; else a solo one, its pause able to make one)
	coopGameStart(coop);
	void* coopControls = coop ? coop->controls : NULL; // (the players' control options: every 3DS's own copy, alike)
	if (coopControls)
		snapAsset("coop controls", coopControls, sizeof(coop->controls));
	for (int k = 0; k < SCENE_MAX_PLAYERS; k++)
		gInSession[k] = k < gPlayerCount && !(coop && (coop->left >> k & 1));
	gPastScoreTotal = 0;
	if (coop) { // (nothing left from what this 3DS played before: the other's is another)
		gNetSession = 0;
		gNetWaitedTotal = 0;
		gPauseResumePending = false;
		fxForgetRandomized();
		coopTraceReset();
	}
	if (story) {
		story->ended = STORY_END_QUIT;
		story->openedCoop = NULL;
	}
	for (int k = 0; k < SCENE_MAX_PLAYERS; k++) { // (each player's save: this 3DS's own, the other's the party's copy)
		gStorySaves[k] = coop && k != local && coop->saves[k] ? coop->saves[k] : saveGet();
		gStoryHeroes[k] = NULL;
	}
	gPickupStoryFound = story ? storyPickupFound : NULL; // (the save's cameos and collectibles)
	gPickupStoryFind = story ? storyPickupFind : NULL;
	if (story)
		worldMapReadPickups(); // (now, not at the first pickup: no SD card read during play)
	consoleClear();
	if (STEREO_3D_ON) // (else none: never in 3D)
		gTopRight = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);
	Characters chars;
	void* attackBlob;
	static AttackList attacks; // (static: the scenes and objects keep its address, the same on every 3DS)
	if (!loadCharacters(&chars) || !loadAttacks(&attackBlob, &attacks)) {
		printf("\x1b[31mCan't read " TMN_DATA_ROOT "characters.bin or attacks.bin.\x1b[0m\nSTART for menu.\n");
		free(chars.blob);
		waitForStart();
		return false;
	}
	for (unsigned i = 0; i < sizeof(gFonts) / sizeof(gFonts[0]); i++)
		if (gStory || strcmp(kFontNames[i], "NutshellNewsEmboss"))
			fontLoad(&gFonts[i], kFontNames[i]);
	static CompletionHUD completionHUD;
	const CompletionEnv completionEnv = { dataSet, sheetSet, preloadAllSheets, gameString, fontNamed };
	completionLoad(&completionHUD, &completionEnv);
	loadButtonGlyphs();
	loadSpeechBubbles();
	const HudEnv hudEnv = { dataSet, sheetSet, fontNamed, preloadAllSheets, gStory, false, paletteOf };
	Hud* hud = hudCreate(&hudEnv);
	// (co-op: the other players' HUDs, each its player's panel and what shows over it; MainHUD's own parts are P1's)
	Hud* hudOthers[SCENE_MAX_PLAYERS] = { NULL };
	for (int k = 1; k < gPlayerCount; k++)
		hudOthers[k] = hudCreate(&hudEnv);
	audioInit(); // (without the DSP firmware the sounds' logic still runs, silently)
	gPlaySoundHook = playSoundHook;
	gPlayerSetLoader = dataSet; // (radical mode's flash)
	gAudioHooks = &kAudioHooks;
	char* const* stagePaths;
	int stageCount = stageFindAll(&stagePaths);
#ifdef BOSS_TEST
	char bossTestStage[16];
	snprintf(bossTestStage, sizeof(bossTestStage), "Stage_%02d/", BOSS_TEST);
	int stageIndex = findStageIndex(stagePaths, stageCount, bossTestStage);
#else
	int stageIndex;
	if (story) { // (the world map's stage; a new story's first one after the story intro, CharacterSelect.StartLevel)
		char want[16];
		snprintf(want, sizeof(want), "Stage_%02d/", story->stage);
		stageIndex = findStageIndex(stagePaths, stageCount, want);
		if (story->intro)
			playStoryIntro(top); // (co-op: in step; the other 3DS gone meanwhile, the game's over: coop->ended)
	} else if (coop) { // (the party's stage; no story intro: each 3DS's would end when its player skipped it)
		char want[16];
		snprintf(want, sizeof(want), "Stage_%02d/", coop->stage);
		stageIndex = findStageIndex(stagePaths, stageCount, want);
	} else {
		stageIndex = findStageIndex(stagePaths, stageCount, "Stage_01/");
		playStoryIntro(top); // (a new arcade game: the story intro first)
	}
#endif
	// The characters picked (their animation folders, anim/Players/<animProject>/), each in its palette
	int characters[SCENE_MAX_PLAYERS] = { 0 };
	for (int k = 0; k < gPlayerCount; k++) {
		const char* project = coop ? coop->animProject[k] : animProject;
		char folder[40];
		snprintf(folder, sizeof(folder), "/%s/", project ? project : "");
		for (int i = 0; project && i < chars.hdr->count; i++)
			if (strstr(chars.chars[i].animSet, folder))
				characters[k] = i;
		int pal = coop ? coop->palette[k] : palette;
		gPlayerPalettes[k] = pal > 0 ? pal : DEFAULT_PALETTE;
	}
	int character = characters[0]; // (P1's: the debug menu's and the recorder's)
	const JoinEnv joinEnv = { &chars, characters, &attacks, hud, hudOthers, &completionHUD, joinAddPlayer };
	gJoinReadySession = 0;
	if (coop)
		difficulty = coop->difficulty;
	gDifficulty = difficulty < 0 ? 0 : difficulty > 2 ? 2 : difficulty;
	gContinuesLeft = -1;
	gArcadeInfo.carry = false;
	gArcadeSessionTime = 0;
	// (co-op: the host's option on every 3DS, the camera's shake being part of the game)
	gDisableCameraShake = coop ? coop->disableShake : !frontendShakingEnabled();
	gCharShakingEnabled = !gDisableCameraShake;
	bool toTitle = false; // (the game over or the credits: back to the title screen)

	Stage* st = &gStages[0]; // (the current room's)
	Player* pl = &gPlayer;
	Scene* scene = &gScenes[0];
	StageCamera* cam = &gCams[0];
	bool stageLoaded = false, loaded = false, overlay = false, needLoad = true, quit = false, hasLevel = false;
	if (coop && coop->ended != COOP_END_QUIT) // (lost during the story intro: no stage)
		quit = true;
	bool stats = false; // (the bottom screen's numbers: shown only when the debug menu turns them on)
	int sweep = -1;           // (the memory sweep: the stage entry it's on; -1: none)
	float sweepTime = 0;
	bool sweepShown = false;  // (its table on the bottom screen, kept there)
	static SweepRow sweepRows[SWEEP_MAX];
	ScreenView view = { 0 };
	PauseMenu menu = { 0 }; // (the debug menu: from the pause menu's Debug item, or START with no stage loaded)
	bool paused = false;    // (MainHUD.Paused: the pause menu open, the game not ticking)
	float quitFade = -1;    // (the pause menu's return to the main menu: SwitchToContext's second of black)
	bool quitToMap = false; // (story mode: to the world map instead, the pause menu's Return to Map)
	bool lateLogStage = false; // (the playtest log takes late sheet loads: a stage playing, from its title card's end)
	float oldStickX = 0, oldStickY = 0;
	float tickMs = 0, tickMsMax = 0, cpuMs = 0, gpuMs = 0, cpuMsMax = 0, gpuMsMax = 0;
	int maxParticles = 0, maxFX = 0, frames = 0, slowFrames = 0;
	float frameTickMs = 0; // (this frame's update time, for the playtest log)
	u64 lastFrameEnd = svcGetSystemTick();
	int statusTimer = 0;
	// (the bottom screen's console, for its cursor: a clear leaves it at 1,1, anything printed moves it)
	PrintConsole* console = consoleSelect(consoleGetDefault());
	consoleSelect(console);
	// MainHUD's states for the level's end: 0 playing, 4 the completion screen, 5 the post-credit cutscene, 6 the
	// stage ending (fading out), 7 ended, 8 the stage's ending cutscenes, 9 switching to the next stage, 10 loading it,
	// 11 the credits, 14-15 the game over.
	int hudState = 0;
	bool postCreditStarted = false;
	GameCoop* parted = NULL; // (co-op: the game left at the last level's endings, each 3DS's own from there)
	gCoopParting = false;
	int logWriteIn = 0; // (paused frames until the playtest log's written out)

	while (!quit && aptMainLoop()) {
		if (needLoad) {
			needLoad = false;
			// (the switch to this stage's last update: its load. GameContextManager ticks the title card in it, so an owed
			// one (a game loop's) is the card's first frame; one drawn already (black: a front end's, a cutscene's) had
			// the card's first tick, a front end's audio tick still to do; none (the app's start, a replay's reload): a
			// black frame while it loads)
			int switchFrame = frontendTakeSwitch();
			if (switchFrame == 1)
				frontendFinishSwitch();
#ifdef INPUT_RECORDER
			recLoadStart(&stageIndex, &character); // (a replay's: its stage, character and the rest as they were)
#endif
			// (the playtest log: the last stage's entries out while the screen's black, none from the loading)
			lateLogStage = false;
			animSetLateLogging(false);
			playlogFlush();
			if (coop) { // (the load's own draws alike on every 3DS)
				gNetSession++;
				coopSeed(coop, 0);
			}
			hudState = 0;
			gCalledGameOver = false;
			gDelayGameOver = 0;
			gContextSwitching = gContextSwitched = false;
			postCreditStarted = false;
			gEndStageFade = 0;
			endingDestroy(gEnding);
			gEnding = NULL;
			memset(gGo, 0, sizeof(gGo)); // (their set is freed with the others: set up again once the level is in)
			completionReset(&completionHUD);
			consoleClear();
			freeRooms(); // (also those of a level that failed to load partway)
			if (loaded || stageLoaded)
				levelFree(&gLevel);
			// The next level's file first: the sets it names too are kept as the others go, not read again (story
			// mode: the level's story mode export, Stage_NN_story.lvl; its banks and copies the stage's own)
			char levelPath[96] = "";
			bool levelThere = false;
			void* blob = NULL;
			size_t blobSize = 0;
			if (stageCount) {
				levelPathFor(stagePaths[stageIndex], levelPath, sizeof(levelPath));
				setLevelCopies(levelPath); // (before any of its sets is read)
				char storyPath[104];
				if (gStory)
					snprintf(storyPath, sizeof(storyPath), "%.*s_story.lvl", (int)(strrchr(levelPath, '.') - levelPath),
					         levelPath);
				blob = readLevel(gStory ? storyPath : levelPath, &levelThere);
				blobSize = blob ? gReadLevelSize : 0;
			}
			if (coop) // (P1's as the co-op game has it now: picked again after a continue, maybe another)
				character = characters[0];
			if (loaded || stageLoaded)
				freeSets(blob, blobSize, chars.chars[character].animSet);
			st = &gStages[0];
			scene = &gScenes[0];
			cam = &gCams[0];
			gRoom = 0;
			stageLoaded = loaded = false;
			if (!stageCount) {
				printf("\x1b[31mNo stages found.\x1b[0m START for the menu.\n");
			} else {
				const TchrCharacter* chr = &chars.chars[character];
				gSecondPlayerSet = gPlayerCount > 1 ? chars.chars[characters[1]].animSet : NULL; // (its sounds too)
				// (black while it loads: the title card comes after. After a switch the screen's black already)
				if (switchFrame == 0) {
					frameBegin2D();
					C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
					C2D_SceneBegin(top);
					C3D_FrameEnd(0);
				}
				printf("Loading...\n");
				holdWaitingGuest(coop);
				dataDecodeBegin(); // (its textures decoded as the next ones are read; all done before the card's in)
				audioFreePreloadedMusic(); // (the menus' and the story intro's songs: not the stage's)
				loadLevelBanks(levelPath, chr->animSet);
				// The stage's title card's pictures first (StageData.Index: the stage's number), played once it's all in
				TitleCard* card;
				{
					const char* n = strstr(stagePaths[stageIndex], "Stage_");
					dataUseVideoMemory(false); // (the card's pictures go when it does)
					card = titleCardCreate(n ? atoi(n + 6) : 0, fontNamed);
					dataUseVideoMemory(true); // (the stage's, from here on)
					titleCardShowOnBottom(card); // (its grey picture on the bottom screen for the stage)
				}
				int pausePreloaded = 0; // (for the log: 1 loaded now, -1 failed, 0 kept from before)
				size_t pauseBytes = 0;
				hasLevel = blob != NULL;
				if (!blob && !levelThere) // (a stage without a level of its own: the settings' only)
					blob = readLevel(SETTINGS_LEVEL, NULL);
				const AnimSet* playerSets[SCENE_MAX_PLAYERS];
				for (int k = 0; k < gPlayerCount; k++)
					playerSets[k] = dataSet(chars.chars[characters[k]].animSet);
				const char* failed = NULL;
				// The level's rooms' stages (most levels have one: the stage picked): the first room's whole, the
				// others' data until they're the current room
				const LvlHeader* blh = blob;
				const LvlRoom* rooms = hasLevel ? (const LvlRoom*)((const uint8_t*)blob + blh->roomsOffset) : NULL;
				int roomCount = hasLevel && blh->roomCount ? (int)blh->roomCount : 1;
				if (roomCount > LEVEL_MAX_ROOMS)
					roomCount = LEVEL_MAX_ROOMS;
				// (a level that's there but couldn't be read fails the stage: it won't play without it)
				stageLoaded = blob != NULL;
				if (!blob)
					failed = levelThere ? levelPath : SETTINGS_LEVEL;
				for (int r = 0; r < roomCount && stageLoaded; r++) {
					const char* path = hasLevel && blh->roomCount ? rooms[r].stagePath : stagePaths[stageIndex];
					stageLoaded = r == 0 ? stageLoad(&gStages[r], path) : stageLoadData(&gStages[r], path);
					if (!stageLoaded) {
						failed = path;
						break;
					}
					// The game places each room's camera before its first frame: from its stage's camera object.
					const Stage* rs = &gStages[r];
					gMaps[r] = stageCollisionMap(rs);
					const TstgObject* stored = stageFindObject(rs, "BeatEmUpCamera");
					cameraInit(&gCams[r], rs->path, rs->hdr->pathCount, (float)(rs->hdr->hmWidth * rs->hdr->hmTileSize),
					           (float)(rs->hdr->hmHeight * rs->hdr->hmTileSize), stored ? stored->x : 0,
					           stored ? stored->y : 0);
					sceneInit(&gScenes[r], &gCams[r], &gMaps[r], &attacks);
					gScenes[r].difficulty = gDifficulty;
					gScenes[r].story = gStory;
					gScenes[r].roomExit = onRoomExit;
					gScenes[r].growPool = growPool;
					gScenes[r].growPoolCtx = &gLevel;
					gRoomsLoaded = r + 1;
				}
				// The later rooms' stage sheets, a small room's (two sheets at most: Stage 16's boss room, the middle rooms
				// of Stages 7 and 13, 15-50 KB), read now: its switch then reads them from memory, not the SD card
				dataPrefetchDrop();
				for (int r = 1; stageLoaded && r < gRoomsLoaded; r++)
					if (gStages[r].hdr->sheetCount <= 2)
						for (int i = 0; i < gStages[r].hdr->sheetCount; i++)
							dataPrefetch(stageString(&gStages[r], gStages[r].sheetNames[i]));
				stageRoomsReset(&gStageRooms);
				contextFadeReset();
				gContextLoading = true; // (ContextManager.Loading while the stage loads: the animations' sounds off)
				gContextSkips = 0;
				if (!stageLoaded) {
					// (failed: the level, or the room's stage, that didn't load)
				} else if (!playerSets[0] || (gPlayerCount > 1 && !playerSets[1])) {
					failed = !playerSets[0] ? chr->animSet : chars.chars[characters[1]].animSet;
				} else {
					enemyResetWanderSpots();
					if (levelLoad(&gLevel, blob, hasLevel, gScenes, &attacks, &failed)) {
						for (int k = 0; k < gPlayerCount; k++) {
							Player* p = &gPlayers[k];
							const TchrCharacter* kc = &chars.chars[characters[k]];
							playerInit(p, kc, &chars.hdr->settings, playerSets[k], &attacks, scene, NULL, NULL);
							p->playerId = k;
							p->controls = coop ? &coop->controls[k] : NULL;
							// (Player.LoadPlayerInfo: this 3DS's player's; one joining picks its hero in the game)
							if (!strcmp(kc->name, "Casey") && k == local && !picking(k) && !(coop && coop->joining))
								achievementUnlock(ACH_BEWARE_LAWBREAKERS);
							const LvlPlayerClass* cls = levelPlayerClass(&gLevel, kc->name);
							if (cls)
								playerSetClass(p, cls);
						}
						// (PlayerManager's players, for every room: their characters, in the scene yet or not; a co-op
						// player that's left the game not among them)
						for (int r = 0; r < gRoomsLoaded; r++) {
							setSessionPlayers(&gScenes[r]);
							gScenes[r].localPlayerId = local; // (this 3DS's player: its save's stats and achievements)
						}
						for (int k = 0; gStory && k < gPlayerCount; k++) { // (each hero's power level and score: its player's save's)
							SaveHero* h = saveHero(gStorySaves[k], chars.chars[characters[k]].name);
							playerSetStoryProgress(&gPlayers[k], h ? h->powerLevel : 0, h ? h->score : 0);
							gStoryHeroes[k] = h;
						}
						for (int k = 0; gArcadeInfo.carry && k < gPlayerCount; k++) {
							gPlayers[k].score = gArcadeInfo.score[k];
							gPlayers[k].lifeCount = gArcadeInfo.lives[k];
						}
						gArcadeInfo.carry = false;
						if (gContinuesLeft < 0)
							gContinuesLeft = gSettings.arcadeStartingContinueCount[gDifficulty];
						continuePanelsReset(&joinEnv, false); // (the stage's MainHUD.Reset)
#ifdef BOSS_TEST
						float bossX = 0, bossY = 0;
						bool bossTest = hasLevel && bossTestSetup(&gLevel, scene, &bossX, &bossY);
#endif
						// (the players after P1: the intro or the spawner brings them in, out of the scene until then; they
						// joined it last)
						for (int k = gPlayerCount - 1; k >= 1; k--) {
							sceneTakeBackLast(scene);
							gPlayersIn[k] = false;
						}
						// (not one out of lives outside story mode, nor one picking its hero: CanCurrentlySpawn)
						gPlayerIn = gInSession[0] && !picking(0) && (gStory || pl->lifeCount > 0) &&
						            (!hasLevel || !levelIntroSpawnsPlayer(&gLevel));
						if (!gPlayerIn) // The intro brings it in: out of the scene until then (or never: it left).
							sceneTakeBackLast(scene);
						if (!gPlayerIn || gPlayerCount > 1)
							scene->spawnPlayer = gameSpawnPlayer;
						for (int r = 0; hasLevel && r < gLevel.roomCount; r++)
							linkStageAnims(&gLevel, &gStages[r], r);
						for (uint32_t b = 0; hasLevel && b < gLevel.lh->basicAnimCount; b++)
							if (gLevel.basicLayers[b])
								preloadBasicAnim(&gLevel, b);
						// Most stages start with an intro cutscene that brings the players in; cutscenes aren't
						// ported yet, so start where it leaves the first player. Other stages use the spawn
						// point.
						if (gPlayerIn) {
							const TstgObject* spawn = stageFindObject(st, "IntroPlayerStart");
							if (!spawn)
								spawn = stageFindObject(st, "PlayerSpawnPoint");
							playerSpawn(pl, spawn ? spawn->x : 120, spawn ? spawn->y : st->hdr->playfieldH / 2.0f,
							            spawn ? spawn->z : 0, false);
#ifdef BOSS_TEST
							if (bossTest)
								playerSpawn(pl, bossX, bossY, 0, false);
#endif
							cameraStart(cam, pl->c.obj.pos.x, pl->c.obj.pos.y, pl->c.floorHeight);
						}
						viewUpdate(&view, cam, st, viewPlayer(), true);
						for (int k = 0; k < gPlayerCount; k++) // (co-op: the revive animations too)
							preloadPlayer(&gLevel, scene, &gPlayers[k], playerSets[k], gPlayerCount > 1);
						// The stage's animated scenery.
						stageLoadAnimSets(st);
						startLevelAudio(scene, levelPath, chr->animSet);
						audioSetWakeVoice(chars.chars[characters[local]].name); // (the lid opened: the player's character
						                                                        // select line)
						goArrowReset(gScenes, gRoomsLoaded);
						{
							// (StageData.Index: the stage's number)
							const char* n = strstr(stagePaths[stageIndex], "Stage_");
							for (int r = 0; r < gRoomsLoaded; r++)
								gScenes[r].stageNumber = n ? atoi(n + 6) : 0;
							puddlesStart(n ? atoi(n + 6) : 0, st); // (its PuddleRendererObject, the Statue's mask)
							// (story mode: GameInfo.StartStage's challenges, the save's completed ones completed)
							if (gStory) {
								snprintf(gStoryStage, sizeof(gStoryStage), "Stage%02d", n ? atoi(n + 6) : 0);
								challengesStart(&gChallenges, &gSettings, gDifficulty, storyChallengeSaved);
								gChallenges.onUpdate = storyChallengeUpdate;
								gStoryHud = hud;
								for (int r = 0; r < gRoomsLoaded; r++)
									gScenes[r].challenges = &gChallenges;
							}
						}
						hudStart(hud, scene, pl);
						if (coop) { // (each player's panel: its own HUD's, ready once the player's in the scene)
							hudCoopStart(hud);
							for (int k = 1; k < gPlayerCount; k++)
								hudPanelStart(hudOthers[k], &gPlayers[k]);
							for (int k = 0; k < gPlayerCount; k++) // (a player that's left: no panel)
								if (!gInSession[k])
									hudPanelLeave(k ? hudOthers[k] : hud);
							// (the level complete screen's portraits, star and banner)
							LevelCompleteInfo players;
							completionPlayers(&players, sceneSessionPlayers(scene));
							completionCoopStart(&completionHUD, &players);
						}
						if (pl && pl->pf)
							hudPreloadPowerLevelUp(hud, pl->pf->internalName, gPlayerPalette);
						// The pause menu, its move list's too, so pausing loads nothing (in the linear heap: the
						// video memory left to the stage's sheets). Every stage's is the same: kept from the one
						// before, freed only for the game over's and the credits' menus and as the game ends.
						dataUseVideoMemory(false);
						{
							size_t before = linearSpaceFree();
							PauseInfo info = pauseInfo(scene, pl, story);
							if (!pausePreload(fontNamed, &info))
								pausePreloaded = -1;
							else if (linearSpaceFree() < before) {
								pausePreloaded = 1;
								pauseBytes = before - linearSpaceFree();
							}
						}
						dataUseVideoMemory(true);
						// (one still picking its hero: its panel picking, the heroes the front end's, in with the pause menu)
						for (int k = 0; coop && k < gPlayerCount; k++)
							if (gInSession[k] && picking(k))
								joinPickResume(&joinEnv, scene, k);
						if (gStory && pl->unlockedRadicalMode) // (radical mode's flash, with the level)
							preloadAllSheets(dataSet("anim/FX/RadicalMode/RadicalMode.anm"), OBJECT_PALETTE);
						animResetLateLoads(); // (from here on, a sheet loading is one the preload missed)
						loaded = true;
						if (!titleCardBottomShown()) // (the bottom screen's picture stays)
							consoleClear();
					}
				}
				if (blob && gLevel.blob != blob)
					linearFree(blob);
				dataDecodeEnd();
				if (!loaded) // (the playtest log too)
					playlogNote("failed to load %s: graphics memory free %.1f MB", failed ? failed : "the stage",
					            linearSpaceFree() / 1048576.0f);
				if (loaded) {
					// The stage's title card, then its music
					titleCardOut(top, titleCardIn(top, card, switchFrame == 1));
					// (the preload's sheets that didn't fit beside the card's, loaded now it's gone: behind the
					// black, not as the stage plays)
					int retried = 0;
					for (int i = 0; i < gSheetSetCount; i++)
						if (gSheetSets[i].ok)
							retried += animRetryFailedSheets(&gSheetSets[i].view);
					dataUseVideoMemory(false);
					retried += pauseRetrySheets();
					dataUseVideoMemory(true);
					animResetLateLoads(); // (the card's own sheets aren't the level's)
					if (gArcadeSaveAfterLoad) { // (the stage before's Stage.Uninit save, its load over)
						gArcadeSaveAfterLoad = false;
						saveWriteLater();
					}
					{
						char context[32];
						const char* n = strstr(stagePaths[stageIndex], "Stage_");
						snprintf(context, sizeof(context), "Stage_%02d", n ? atoi(n + 6) : 0);
						playlogSetContext(context);
						playlogNewStage();
						playlogNote("start: %s, difficulty %d, %d lives, %d sheets loaded after the title card",
						            chars.chars[character].name, gDifficulty, pl->lifeCount, retried);
						if (pausePreloaded > 0)
							playlogNote("pause menu: preloaded, %.1f MB", pauseBytes / 1048576.0f);
						else if (pausePreloaded < 0)
							playlogNote("pause menu: the preload failed (it loads as it opens)");
						lateLogStage = true;
						playlogMemoryReport();
						playlogOtherMemory();
						// (the stage's start written out now, behind the black: not as the first pause opens, an
						// SD card write of up to half a second on an Old 3DS)
						playlogFlush();
					}
					stageContextDoneLoading(scene); // (its music, and its fade-in)
					if (!titleCardBottomShown()) // (the bottom screen's picture stays)
						consoleClear();
				}
				if (!loaded && sweep >= 0) { // (the sweep: noted, on to the next)
					titleCardDestroy(card);
					sweepRecord(&sweepRows[sweep], stagePaths[stageIndex], false);
				} else if (!loaded) {
					titleCardDestroy(card);
					printf("\x1b[31mFailed to load %s.\x1b[0m\n", failed ? failed : "the stage");
					printf("Graphics memory free: %.1f MB\n", linearSpaceFree() / 1048576.0f);
					printf("START for the menu.\n");
				}
			}
#ifdef INPUT_RECORDER
			recLoadDone(loaded);
#endif
			statusTimer = 0;
			if (coop && loaded) {
				coopLoadDone(coop);
				if (coop->joining) { // (joining the host's game as it goes: its state in place of this load's)
					if (!joinerTakeGame(&joinEnv, coop, &scene, &cam, &st)) {
						coop->ended = COOP_END_LOST;
						quit = true;
						continue;
					}
					viewUpdate(&view, cam, st, viewPlayer(), true);
					gJoinReadySession = gNetSession;
					if (gRoom) { // (the log's: the room it's joined in)
						char context[32];
						const char* n = strstr(stagePaths[stageIndex], "Stage_");
						snprintf(context, sizeof(context), "Stage_%02d room %d", n ? atoi(n + 6) : 0, gRoom + 1);
						playlogSetContext(context);
					}
				}
#ifdef SNAP_SELFTEST
				if (gSnapTest.phase == 2) {
					u64 t = svcGetSystemTick();
					bool ok = snapApplyBegin(gSnapTest.desc.data, gSnapTest.desc.size, snapTestLoadAsset, NULL) &&
					          snapApplyBytes(0, gSnapTest.bytes.data, gSnapTest.bytes.size) && snapApplyEnd();
					SnapStats ss = snapStats();
					playlogNote("snaptest: taken in %s (%.1f ms): %d pointers fixed (%d moved), %d kept%s%s", ok ? "OK" : "FAILED",
					            (svcGetSystemTick() - t) / (float)CPU_TICKS_PER_MSEC, ss.pointersFixed, ss.pointersMoved,
					            ss.pointersKept, ok ? "" : ": ", ok ? "" : snapError());
					if (ok) {
						takeSnapshotRoom(&scene, &cam, &st);
						if (gRoom)
							hudRoomChanged(hud);
						viewUpdate(&view, cam, st, viewPlayer(), true);
						gSnapTest.phase = 3;
						gSnapTest.at = 0;
					} else {
						gSnapTest.phase = 4;
					}
					playlogFlush();
				}
#endif
			} else if (coop) { // (the other 3DS's waiting for this one: it's told)
				netplayStart(&gNet, &coop->link, gNetSession, coop->local, coop->players, netNowMs());
				netplaySendQuit(&gNet);
				coop->ended = COOP_END_LEFT;
				quit = true;
				continue;
			}
		}

		// (the party's host, a place free in its game, or a solo arcade game with a party made from its pause: the party's
		// answered, a guest that's picked its hero taken in)
		if (loaded && partyIsHost() && partyState() != PARTY_OFFLINE && (coop ? !coop->joining && coop->local == 0 : true)) {
			int place = coop ? -1 : 1;
			for (int k = 1; coop && k < gPlayerCount; k++)
				if (!gInSession[k])
					place = k;
			if (place == 1) {
				static int saveIn;
				if (gStory && --saveIn <= 0) { // (story mode: this 3DS's save as it is now, for a joining player's 3DS)
					partySetSave(saveGet(), sizeof(SaveGame));
					saveIn = 30;
				}
				partyInGame(true);
				PartyMember guest;
				PlayerControls guestControls;
				if (partyJoinWanted(&guest, &guestControls) && joinSafe(scene, menu.open, hudState)) {
					if (paused) { // (waiting in the pause menu: closed, the game going on with the new player)
						pauseClose();
						paused = false;
					}
					if (!coop) { // (a solo game: from here a co-op one; story mode's goes on in step after the stage)
						coop = joinOpenCoop(hud, hudOthers, &hudEnv, scene);
						if (story)
							story->openedCoop = coop;
					}
					hostTakeJoin(&joinEnv, coop, scene, scene->stageNumber, place, &guest, &guestControls);
				}
			}
		}
		// (the joining 3DS: in, its JOIN_READY said till the host's first inputs show it's heard)
		if (coop && gJoinReadySession) {
			if (gNetSession == gJoinReadySession && gNet.have[coop->host] <= NET_INPUT_DELAY)
				joinSend(coop, gJoinReadySession, JOIN_READY, 0, 0);
			else
				gJoinReadySession = 0;
		}
		hidScanInput();
		u32 down = hidKeysDown();
#ifdef INPUT_RECORDER
		down = recLoopDown(down); // (a replay's: the player's START only, which stops it)
#endif
		// Co-op: the frame's inputs, every player's (this 3DS's sent); the game holds until they're all in, the screen
		// as it was
		static NetInput netIn[NET_MAX_PLAYERS];
		if (coop && loaded) {
			int r = coopStep(coop, netIn);
			if (r < 0) {
				quit = true;
				continue;
			}
			if (r == 0) {
				gspWaitForVBlank();
				continue;
			}
#ifdef SNAP_SELFTEST
			if (gSnapTest.phase == 1)
				memcpy(gSnapTest.in[gSnapTest.n], netIn, sizeof(gSnapTest.in[0]));
			else if (gSnapTest.phase == 3 && gSnapTest.at < gSnapTest.n)
				memcpy(netIn, gSnapTest.in[gSnapTest.at], sizeof(gSnapTest.in[0]));
#endif
			for (int k = 0; k < gPlayerCount; k++) // (one picking its hero, or at its Continue?: its panel doesn't pause)
				if (picking(k) || gContState[k] == CONT_PROMPT) {
					netIn[k].down &= ~(u32)KEY_START;
					netIn[k].held &= ~(u32)KEY_START;
				}
			down = netAll(netIn, false); // (START from anyone pauses)
			for (int k = 0; k < gPlayerCount; k++)
				if (gInSession[k] && !netplayIn(&gNet, k, gNet.frame - 1)) {
					coopPlayerLeft(scene, k);
					hudPanelLeave(k ? hudOthers[k] : hud);
					if (k != local && partyIsHost())
						partyGuestGone(); // (another 3DS can join the game in its place)
					if (paused && gPausedBy == k) { // (its pause menu: this player's now, the game paused still)
						pauseClose();
						paused = openPause(scene, &gPlayers[local], story, fontNamed, &logWriteIn);
						gPausedBy = local;
					}
				}
		}
		// (ContextManager.Tick: the stage start's updates that don't tick the stage, and its fade; not with the debug
		// menu open, the port's own, which halts everything)
		bool contextSkip = loaded && !menu.open && stageContextTick();
		bool pausedAtStart = paused; // (MainHUD paused as the frame began: its resume's frame doesn't tick the objects)
		if (menu.open) {
			// The game is paused while the menu is open.
			bool changed = true;
			if (down & KEY_B) {
				menu.open = false; // (back to the pause menu, if it was opened from it)
			} else if (down & KEY_START) {
				menu.open = false;
				if (paused) {
					pauseClose();
					paused = false;
				}
			} else if (down & KEY_DUP) {
				menu.item = (menu.item + MENU_COUNT - 1) % MENU_COUNT;
			} else if (down & KEY_DDOWN) {
				menu.item = (menu.item + 1) % MENU_COUNT;
			} else if (down & (KEY_DLEFT | KEY_DRIGHT)) {
				int step = (down & KEY_DRIGHT) ? 1 : -1;
				if (menu.item == MENU_STAGE && stageCount)
					menu.stage = (menu.stage + step + stageCount) % stageCount;
				else if (menu.item == MENU_CHARACTER)
					menu.character = (menu.character + step + chars.hdr->count) % chars.hdr->count;
				else if (menu.item == MENU_DIFFICULTY)
					menu.difficulty = (menu.difficulty + step + 3) % 3;
				else if (menu.item == MENU_OVERLAY)
					overlay = !overlay;
				else if (menu.item == MENU_STATS)
					stats = !stats;
				else
					changed = false;
			} else if (down & KEY_A) {
				switch (menu.item) {
				case MENU_RESUME:
					menu.open = false;
					if (paused) {
						pauseClose();
						paused = false;
					}
					break;
#ifdef INPUT_RECORDER
				case MENU_RECORD: // (the game on again from here, recorded until the next pause)
					if (!loaded) {
						changed = false;
						break;
					}
					menu.open = false;
					if (paused) {
						pauseClose();
						paused = false;
					}
					if (gRec.live.full || !gRec.live.start) {
						recMessage("Out of memory: can't record");
					} else {
						gRec.recordFrom = gRec.frame;
						gRec.state = REC_RECORDING;
					}
					break;
				case MENU_PLAY: // (the take's stage loaded again: recLoadStart)
					if (!gRec.take.start) {
						changed = false;
						break;
					}
					gRec.playLoad = true;
					needLoad = true;
					menu.open = false;
					break;
#endif
				case MENU_STAGE:
				case MENU_CHARACTER:
				case MENU_DIFFICULTY:
					if (gDifficulty != menu.difficulty) {
						gDifficulty = menu.difficulty;
						gContinuesLeft = -1; // (a new arcade game's: ArcadeStartingContinueCount for it, set at the load)
					}
					stageIndex = menu.stage;
					if (character != menu.character)
						gPlayerPalette = DEFAULT_PALETTE;
					character = menu.character;
					needLoad = true;
					menu.open = false;
					break;
				case MENU_OVERLAY:
					overlay = !overlay;
					break;
				case MENU_STATS:
					stats = !stats;
					break;
				case MENU_SWEEP: // (from the first stage entry on)
					if (stageCount > 0) {
						sweep = 0;
						sweepTime = 0;
						stageIndex = 0;
						needLoad = true;
						menu.open = false;
					}
					break;
				case MENU_QUIT:
					quit = true;
					break;
				}
			} else {
				changed = false;
			}
			if (!menu.open) {
				consoleClear();
				statusTimer = 0;
			} else if (changed) {
				printPauseMenu(&menu, stagePaths, stageCount, &chars, overlay, stats);
			}
			if (needLoad || quit) {
				if (paused) {
					pauseClose();
					paused = false;
				}
				continue;
			}
		} else if (quitFade >= 0) {
			// SwitchToContext(main menu or world map, 1 s, black): faded out, the switch (Stage.Uninit's StopMusic(1.5),
			// the next context's load: its audio tick and frame that context's)
			if (gContextSwitched) {
				gContextSwitching = gContextSwitched = false;
				audioStopMusic(1.5f);
				frontendGameSwitched();
				quitFade = -1;
				quit = true;
				toTitle = true;
				if (story) { // (the main menu, or the pause menu's Return to Map)
					storyKeepHeroes();
					saveWrite();
					story->ended = quitToMap ? STORY_END_MAP : STORY_END_MAIN_MENU;
				} else {
					saveWriteLater(); // (Stage.Uninit's)
				}
				saveAchievements();
				continue;
			}
		} else if (paused && contextSkip) {
			// (ContextManager returned before the stage's tick: MainHUD's not ticked either)
		} else if (paused) {
			// MainHUD's pause states (the music and the sounds playing on: the game's not ticked)
			if (logWriteIn > 0 && --logWriteIn == 0)
				playlogFlush(); // (a quiet moment, the menu on screen: the log out)
			PauseInfo info = pauseInfo(scene, coop ? &gPlayers[local] : pl, story);
			pauseSetWhose(!coop ? PAUSE_ALONE : gPausedBy == local ? PAUSE_OURS : PAUSE_THEIRS);
			int r = pauseUpdate(coop ? netIn[gPausedBy].down : down, &info);
			hudPausedTick(hud, pauseInPausedState(), FRAME_TIME);
			// (ShakingChanged: the active scene's DisableCameraShake, and every scene's at its reset)
			if (!coop) { // (co-op: the host's, as the game started)
				gDisableCameraShake = !frontendShakingEnabled();
				gCharShakingEnabled = frontendShakingEnabled();
			}
			scene->disableCameraShake = gDisableCameraShake;
			if (r == PAUSE_RESUME) {
				pauseClose();
				paused = false;
			} else if (r == PAUSE_QUIT && coop && gPausedBy != local) {
				// (the other player's return to the main menu: its 3DS leaves the game (Disconnect), its inputs from the
				// next frame on none; the menu stays, this player's now (Paused stays: START resumes))
				coopDrop(coop, gPausedBy, gNet.frame);
				pauseClose();
				paused = openPause(scene, &gPlayers[local], story, fontNamed, &logWriteIn);
				gPausedBy = local;
			} else if (r == PAUSE_QUIT || r == PAUSE_MAP) {
				// (SwitchToContext(the main menu or the world map, 1 s, black, the music faded): the stage no longer
				// ticked, the pause menu under the fade)
				quitFade = 0;
				quitToMap = r == PAUSE_MAP;
				stageSwitchToContext(1);
				if (coop)
					coop->ended = COOP_END_MENU;
				if (coop && r == PAUSE_QUIT) { // (this 3DS leaves the game (Disconnect): the other told now, its fade its own)
					netplaySendQuit(&gNet);
					playlogNote("co-op: this 3DS left the game (frame %u)", (unsigned)gNet.frame);
					parted = coop;
					coop = NULL;
					gCoop = NULL;
					pauseSetWhose(PAUSE_ALONE);
				}
			} else if (r == PAUSE_DEBUG) {
				menu = (PauseMenu){ .open = true, .item = MENU_RESUME, .stage = stageIndex, .character = character,
				                    .difficulty = gDifficulty };
				printPauseMenu(&menu, stagePaths, stageCount, &chars, overlay, stats);
			}
		} else if ((down & KEY_START) && !loaded) { // (no stage: the debug menu, to pick another)
			menu = (PauseMenu){ .open = true, .item = MENU_RESUME, .stage = stageIndex, .character = character,
			                    .difficulty = gDifficulty };
			printPauseMenu(&menu, stagePaths, stageCount, &chars, overlay, stats);
		}
		if (paused || pausedAtStart || menu.open || quitFade >= 0 || contextSkip) {
			audioTick(FRAME_TIME);
#ifdef INPUT_RECORDER
			if (!contextSkip) // (ContextManager's own skipped updates: the game has those too)
				gRec.idleTicks++; // (the game halted, the sounds' clock on: the next frame's event)
#endif
		}
		// (not the pause menu's own sheets: only the stage's are late loads)
		animSetLateLogging(lateLogStage && !paused && !menu.open && quitFade < 0);

		// The memory sweep: the next stage entry once this one's played a few seconds (or failed to load)
		if (sweep >= 0 && !menu.open && !paused && (!loaded || (sweepTime += FRAME_TIME) >= SWEEP_SECONDS)) {
			if (loaded)
				sweepRecord(&sweepRows[sweep], stagePaths[stageIndex], true);
			sweepTime = 0;
			if (++sweep < stageCount && sweep < SWEEP_MAX) {
				stageIndex = sweep;
				needLoad = true;
			} else {
				sweepPrint(sweepRows, sweep);
				sweep = -1;
				sweepShown = true;
			}
		}

		if (!loaded) {
			gspWaitForVBlank();
			continue;
		}

		// (From the stage's end on, the context switch's fade: ContextManager doesn't tick the stage any more.)
		bool halted = menu.open || paused || pausedAtStart || quitFade >= 0;
		// (MainHUD's tick unpaused the scene: Scene2d.Tick's PostTick and cameras then, held back from the frame that
		// paused, and Stage.Tick's time; the objects not ticked)
		if (pausedAtStart && !paused && gPauseResumePending) {
			gPauseResumePending = false;
			scenePostTick(scene, FRAME_TIME);
			if (!scene->frozeThisFrame)
				stageCameraTick(scene, cam, st, pl);
			scene->timeInStage += FRAME_TIME;
			if (scene->timeInStage > 3599.99f)
				scene->timeInStage = 3599.99f;
		}
		// MainHUD.CanMenuPause (playing, the level not completed): START pauses in this frame's HUD tick
		bool pauseRequest = !halted && (down & KEY_START) && hudState == 0 && !scene->levelCompletionRequested &&
							!contextSkip;
		if (coop && pauseRequest) // (the first player whose START it was)
			for (int k = gPlayerCount - 1; k >= 0; k--)
				if (netIn[k].down & KEY_START)
					gPausedBy = k;
		if (!halted && contextSkip) {
			// (ContextManager returned before the stage's tick: only the sounds' clock on, above)
		} else if (!halted && hudState >= 6) {
			// (the frame's buttons for the game; co-op: the host's, the stage's cutscenes' skip being its alone,
			// CutsceneContext.End's message from the host)
			u32 simHeld = coop ? netIn[coop->host].held : hidKeysHeld();
#ifdef INPUT_RECORDER
			{
				RecInput rin = { simHeld, down, 0, 0 };
				recFrameInput(&rin, scene);
				simHeld = rin.held;
			}
#endif
			hudState = tickLevelEnd(scene, coop ? &gPlayers[coop->host] : pl, hud, &completionHUD, hudState,
			                        &postCreditStarted, false, simHeld, stageIndex, stagePaths);
			coopPart(&coop, &parted);
			// (AudioManager.Tick: after the context's tick; a switch's last update handed over to the next context, its
			// audio tick and frame after that one's load)
			if (hudState == 10 || hudState == 11 || hudState == 15 || hudState == 16)
				frontendGameSwitched();
			else
				audioTick(FRAME_TIME);
#ifdef INPUT_RECORDER
			recFrameDone(scene, pl);
#endif
			if (hudState == 11) {
				gArcadeSessionTime += scene->timeInStage; // (ApplyLevelEndArcadeStats)
				// The CreditsMenu, its own context: the stage gone first, then the credits loaded, then the menu
				playlogNote("stage complete, %.1f s", scene->timeInStage);
				audioStopAll();
				audioStopMusic(0);
				freeRooms();
				pauseFree();
				levelFree(&gLevel);
				freeSets(NULL, 0, NULL);
				loaded = stageLoaded = false;
				audioFreeBanks();
				animSetLateLogging(false); // (the credits' and what follows' own sheets: not the stage's late loads)
				if (!story)
					saveWriteLater(); // (Stage.Uninit's)
				playCredits(top);
				playlogNote("credits over");
				quit = true;
				toTitle = true;
				if (coop || parted)
					(coop ? coop : parted)->ended = COOP_END_TITLE;
				if (story) { // (CreditsMenu in story mode: the statue ending with every side mission completed, a hero
				             // just unlocked's CharacterUnlockMenu, then the main menu)
					if (saveGet()->completedSideCount >= 5)
						playStatueEnding(top);
					frontendCharacterUnlock(top);
					story->ended = STORY_END_MAIN_MENU;
				}
				continue;
			}
			if (hudState == 16) { // (story mode: GameInfo.OnEndStage's world map)
				playlogNote("stage complete, %.1f s", scene->timeInStage);
				storyKeepHeroes();
				story->ended = STORY_END_COMPLETED;
				quit = true;
				continue;
			}
			if (hudState == 15) {
				gArcadeSessionTime += scene->timeInStage; // (ApplyLevelEndArcadeStats)
				// GameOverMenu, its own context: the stage gone first
				int lives = gSettings.arcadeStartingLifeCount[gDifficulty];
				audioStopAll();
				audioStopMusic(0);
				freeRooms();
				pauseFree(); // (before the game over's menus: the frontend's data and sets are one)
				levelFree(&gLevel);
				freeSets(NULL, 0, NULL);
				loaded = stageLoaded = false;
				audioFreeBanks();
				if (story) { // (GameOverMenu in story mode: Retry, Go to Map, Select Hero or Quit to Menu)
					storyKeepHeroes();
					saveWrite();
					static const int kEnds[4] = { STORY_END_RETRY, STORY_END_MAP, STORY_END_SELECT_HERO,
					                              STORY_END_MAIN_MENU };
					if (coop) { // (the menu in step on every 3DS, the host's: a session of its own)
						gCoopMenu = coop;
						gameCoopBegin(coop, 0x20000000u | gNetSession);
						frontendSetCoopInput(coopMenuStep);
					}
					int g = frontendStoryGameOver(top); // (its switch's last update: the next context's to finish)
					frontendSetCoopInput(NULL);
					story->ended = g >= 0 && g < 4 ? kEnds[g] : STORY_END_QUIT;
					if (coop && g >= 0) // (the co-op game goes on: the map, the stage again...)
						coop->ended = COOP_END_MENU;
					quit = true;
					continue;
				}
				saveWriteLater(); // (Stage.Uninit's)
				if (coop) { // (the menu in step on every 3DS, the host's: a session of its own)
					gCoopMenu = coop;
					gameCoopBegin(coop, 0x20000000u | gNetSession);
					frontendSetCoopInput(coopMenuStep);
				}
				int r = frontendGameOver(top, &gContinuesLeft); // (its switch's last update: the next context's to finish)
				frontendSetCoopInput(NULL);
				if (r == 1) {
					// (SetupContinue: every player's lives the starting ones; SwitchToStage: the stage again, the scores
					// kept)
					gArcadeInfo.carry = true;
					for (int k = 0; k < gPlayerCount; k++) {
						gArcadeInfo.score[k] = gPlayers[k].score;
						gArcadeInfo.lives[k] = lives;
					}
					needLoad = true;
					if (coop)
						playlogNote("continue: the game over's continue, the stage again (%d left)", gContinuesLeft);
				} else {
					quit = true;
					toTitle = r == 0;
					if (coop && r == 0) // (ExitToArcadeResults: the party left, here the title for both)
						coop->ended = COOP_END_TITLE;
				}
				continue;
			}
			if (hudState == 10) {
				playlogNote("stage complete, %.1f s", scene->timeInStage);
				// The next arcade stage (GameInfo.CurrentStageData = its successor): loaded like any, the player
				// info kept
				hudState = 7;
				gArcadeSessionTime += scene->timeInStage; // (ApplyLevelEndArcadeStats)
				gArcadeInfo.carry = true;
				for (int k = 0; k < gPlayerCount; k++) {
					gArcadeInfo.score[k] = gPlayers[k].score;
					gArcadeInfo.lives[k] = gPlayers[k].lifeCount;
				}
				gArcadeSaveAfterLoad = true; // (Stage.Uninit's save)
				char want[16];
				snprintf(want, sizeof(want), "Stage_%02d", gNextStage);
				for (int k = 0; k < stageCount; k++)
					if (strstr(stagePaths[k], want)) {
						stageIndex = k;
						needLoad = true;
						break;
					}
				continue;
			}
		} else if (!halted) {
			u32 simDown = down, simHeld = hidKeysHeld(); // (the frame's buttons and circle pad for the game)
			float sx, sy;
			readStick(&sx, &sy);
#ifdef INPUT_RECORDER
			{
				RecInput rin = { simHeld, simDown, sx, sy };
				recFrameInput(&rin, scene);
				simDown = rin.down;
				simHeld = rin.held;
				sx = rin.sx;
				sy = rin.sy;
			}
#endif
			static PlayerInput in; // (static: the player keeps a pointer to it, the same on every 3DS)
			in = inputFrom(simHeld, simDown, sx, sy, &oldStickX, &oldStickY);
			// Same order as the game: the scene's objects update (against the camera as it was), then the
			// camera follows.
			playerSetInput(pl, &in);
			if (coop) { // (each player's own; the HUD's buttons everyone's, the completion screen's the host's)
				static PlayerInput ins[SCENE_MAX_PLAYERS]; // (playerSetInput keeps a pointer)
				for (int k = 0; k < gPlayerCount; k++) {
					float kx, ky;
					stickFromCircle(netIn[k].cx, netIn[k].cy, &kx, &ky);
					ins[k] = inputFrom(netIn[k].held, netIn[k].down, kx, ky, &gNetOldX[k], &gNetOldY[k]);
					playerSetInput(&gPlayers[k], &ins[k]);
				}
				simDown = down;
				simHeld = netAll(netIn, true);
			}
			u64 tickStart = svcGetSystemTick();
			// (the playfield's color overlays: first in its object list, freeze frames or not)
			sceneTickColorOverlays(scene, FRAME_TIME);
			stageRoomsTickBefore(&gStageRooms, scene, FRAME_TIME);
			// (START: MainHUD's tick, after the objects' and their collisions', pauses the scene: Playfield.PostTick and
			// the cameras then wait for the resume, and the stage's time stops; not in a freeze frame, whose HUD
			// doesn't tick)
			scene->skipPostTick = pauseRequest;
			sceneTick(scene, FRAME_TIME);
			scene->skipPostTick = false;
			bool pausing = pauseRequest && !scene->frozeThisFrame;
			puddlesTick(scene, FRAME_TIME); // (PuddleRendererObject.Tick: drawing only)
			// Stage.Tick: the time in the stage (a level's time stops at an hour), not once paused
			if (!pausing) {
				scene->timeInStage += FRAME_TIME;
				if (scene->timeInStage > 3599.99f)
					scene->timeInStage = 3599.99f;
			}
			// ...and the generic intro line, by a random player in control (retried every half second)
			if (!gPlayedLevelIntroVO) {
				gDelayLevelIntroVO -= FRAME_TIME;
				if (gDelayLevelIntroVO <= 0) {
					Player* list[SCENE_MAX_PLAYERS];
					int n = 0;
					for (int k = 0; k < scene->tickPlayerCount; k++) // (GetGameObjectsOfType<Player>: the list's order)
						list[n++] = scene->tickPlayers[k];
					while (n > 0 && !gPlayedLevelIntroVO) {
						int r = sceneRandomInt(scene, "Stage.Tick", 0, n - 1);
						if (playerHasControl(list[r])) {
							audioPlayName(list[r]->pf->infoLevelIntroSound);
							gPlayedLevelIntroVO = true;
						} else {
							for (int j = r; j < n - 1; j++) // (RemoveAt)
								list[j] = list[j + 1];
							n--;
						}
					}
					gDelayLevelIntroVO = 0.5f;
				}
			}
			float ms = (svcGetSystemTick() - tickStart) / (float)CPU_TICKS_PER_MSEC;
			frameTickMs = ms;
			tickMs = tickMs * 0.9f + ms * 0.1f;
			if (ms > tickMsMax)
				tickMsMax = ms;
			// (A freeze frame holds the cameras and everything else but its objects' freeze-frame ticks; the frame MainHUD
			// pauses, Scene2d.Tick's PostTick and cameras wait for the resume.)
			if (!scene->frozeThisFrame && !pausing)
				stageCameraTick(scene, cam, st, pl);
			// Stage.Tick, after the scene's: faded out, on to the next room
			const char* entrance = NULL;
			int to = stageRoomsTickAfter(&gStageRooms, scene, FRAME_TIME, &entrance);
			if (to >= 0 && to < gLevel.roomCount) {
				Scene* from = scene;
				// (Player.LoseFocus: out of the old room; each player info goes on to the next room's player)
				PlayerCarry carries[SCENE_MAX_PLAYERS];
				for (int k = 0; k < gPlayerCount; k++) {
					carries[k] = playerSaveCarry(&gPlayers[k]);
					if (gPlayersIn[k])
						sceneRemovePlayer(from, &gPlayers[k]);
				}
				// The next room's stage graphics in place of this one's (the screen's black meanwhile)
				stageFreeGraphics(st);
				scene = &gScenes[to];
				cam = &gCams[to];
				st = &gStages[to];
				gRoom = to;
				dataDecodeBegin(); // (its textures decoded as the next ones are read)
				if (!stageLoadGraphics(st))
					printf("\x1b[31mCan't load the next room's stage graphics.\x1b[0m\n");
				stageLoadAnimSets(st);
				dataDecodeEnd();
				scene->timeInStage = from->timeInStage; // (Stage.Tick's time: the stage's, not the room's)
				// Its players (the pools' next ones), set up as the first ones were, out of the scene until they're spawned
				for (int k = 0; k < gPlayerCount; k++) {
					const TchrCharacter* kc = &chars.chars[characters[k]];
					playerInit(&gPlayers[k], kc, &chars.hdr->settings, dataSet(kc->animSet), &attacks, scene, NULL, NULL);
					gPlayers[k].playerId = k;
					gPlayers[k].controls = coop ? &coop->controls[k] : NULL;
					const LvlPlayerClass* cls = levelPlayerClass(&gLevel, kc->name);
					if (cls)
						playerSetClass(&gPlayers[k], cls);
					playerApplyCarry(&gPlayers[k], &carries[k]);
				}
				for (int k = 0; k < gPlayerCount; k++) {
					sceneTakeBackLast(scene);
					gPlayersIn[k] = false;
				}
				scene->spawnPlayer = gameSpawnPlayer;
				// StageRoom.Entrances by name, else its default (the last entrance or spawn point in its list)
				const LvlObject* objs = (const LvlObject*)((const uint8_t*)gLevel.blob + gLevel.lh->objectsOffset);
				Vec3 entrancePos = { 0, 0, 0 };
				bool named = false;
				for (int k = gLevel.roomFirst[to]; k < gLevel.roomFirst[to] + gLevel.roomObjects[to]; k++)
					if (objs[k].kind == LVL_OBJ_ROOM_ENTRANCE || objs[k].kind == LVL_OBJ_PLAYER_SPAWN) {
						if (!named)
							entrancePos = (Vec3){ objs[k].pos[0], objs[k].pos[1], objs[k].pos[2] };
						if (entrance && !strcmp(objs[k].name, entrance)) {
							entrancePos = (Vec3){ objs[k].pos[0], objs[k].pos[1], objs[k].pos[2] };
							named = true;
						}
					}
				stageRoomsSwitch(from, scene, entrancePos);
				hudRoomChanged(hud);
				if (coop)
					continuePanelsReset(&joinEnv, true); // (the room's MainHUD.Reset)
				viewUpdate(&view, cam, st, viewPlayer(), true);
				{
					char context[32];
					const char* n = strstr(stagePaths[stageIndex], "Stage_");
					snprintf(context, sizeof(context), "Stage_%02d room %d", n ? atoi(n + 6) : 0, to + 1);
					playlogSetContext(context);
					playlogNote("room %d", to + 1);
				}
			}
			viewUpdate(&view, cam, st, viewPlayer(), false);
			enemyChromeDomeRender(scene); // (the frame's Render: what the game reads back from it)
			playerMutationRender(scene);
			// (MainHUD.ShowCompletionHUD: the screen's PauseOwner is the host's player, the only one whose A it takes)
			hudState = tickLevelEnd(scene, coop ? &gPlayers[coop->host] : pl, hud, &completionHUD, hudState,
			                        &postCreditStarted, ((coop ? netIn[coop->host].down : simDown) & KEY_A) != 0, simHeld,
			                        stageIndex, stagePaths);
			coopPart(&coop, &parted);
#ifdef PLAYTEST
			// (the playtest build: the lives topped up, so a playthrough doesn't end in a game over)
			if (pl->lifeCount < 3)
				pl->lifeCount = 9;
#endif
			// MainHUD.Tick: its panels first (co-op arcade: a player out of lives, its Continue?), then ShouldGameOver
			// (arcade): every player KO with no lives left; 2 s on, OnGameOver (like the GO arrow's: not in a freeze
			// frame)
			if (!scene->frozeThisFrame && coop)
				continueTick(&joinEnv, scene, netIn);
			if (!scene->frozeThisFrame && hudState == 0 && !gCalledGameOver && playersOut()) {
				gCalledGameOver = true;
				gDelayGameOver = 2;
			}
			if (!scene->frozeThisFrame && gCalledGameOver && gDelayGameOver > 0) {
				gDelayGameOver -= FRAME_TIME;
				if (gDelayGameOver <= 0 && hudState == 0) {
					hudState = 14; // (OnGameOver: SwitchToContext(GameOverMenu, 1 s, black))
					playlogNote("game over");
					playlogFlush();
					stageSwitchToContext(1);
				}
			}
			if (!scene->frozeThisFrame && !pausing) // (MainHUD.Tick: UpdateGoArrow unless paused)
				goArrowUpdate(&gGo[scene - gScenes], scene, cam, hudState != 0 || scene->levelCompletionRequested,
				              FRAME_TIME);
			for (int k = 0; gStory && k < gPlayerCount; k++) // (message 34's popups: MainHUD's, for each player)
				storyPowerLevelUps(&gPlayers[k], hud);
			// MainHUD.Tick: not in a freeze frame (Scene2d.TickFreezeFrame returns before the HUD's tick)
			if (!scene->frozeThisFrame) {
				u32 p1Down = coop ? netIn[0].down : simDown; // (each HUD's prompts flash with its own player's buttons)
				hudButtonsPressed(hud, (p1Down & KEY_A) != 0, (p1Down & KEY_X) != 0, (p1Down & BUTTON_TAUNT) != 0);
				if (coop && gInSession[0]) { // (P1 picking its hero again after a continue, in its panel)
					if (picking(0)) {
						if (!gContJustNow[0])
							joinPickTick(&joinEnv, scene, 0, netIn[0].down);
					} else {
						hudPanelInScene(hud, gPlayersIn[0]);
					}
				}
				continuePanelsShow(&joinEnv);
				hudTick(hud, scene, pl, cam, hudState != 0, FRAME_TIME);
				for (int k = 1; k < gPlayerCount && coop; k++) {
					if (!gInSession[k])
						continue;
					if (picking(k)) { // (its hero being picked in its panel: the same on both 3DSes)
						if (!gContJustNow[k])
							joinPickTick(&joinEnv, scene, k, netIn[k].down);
					} else {
						hudButtonsPressed(hudOthers[k], (netIn[k].down & KEY_A) != 0, (netIn[k].down & KEY_X) != 0,
						                  (netIn[k].down & BUTTON_TAUNT) != 0);
						hudPanelInScene(hudOthers[k], gPlayersIn[k]);
					}
					hudPlayerTick(hudOthers[k], &gPlayers[k], 80.0f * (float)k, 0, FRAME_TIME);
				}
			}
			if (pausing) { // (MainHUD.Paused: the pause menu; the frame's PostTick and cameras held for the resume)
				paused = openPause(scene, coop ? &gPlayers[local] : pl, story, fontNamed, &logWriteIn);
				gPauseResumePending = paused;
			}
			// AudioManager.Tick: after the context's whole tick in the game's frame (the scene's, the camera's, a room's
			// switch and the HUD's), so the sounds those asked for again this frame play again in it
			audioTick(FRAME_TIME);
#ifdef INPUT_RECORDER
			recFrameDone(scene, pl);
#endif
		}
		if (coop && loaded && gNet.frame > 0)
			coopTraceFrame(scene, netIn, gNet.frame - 1, paused);
#ifdef SNAP_SELFTEST
		if (coop && loaded && gNet.frame > 0) {
			uint32_t fp = coopFingerprint(scene);
			if (gSnapTest.phase == 0 && gNet.frame - 1 == SNAP_SELFTEST) {
				u64 t = svcGetSystemTick();
				bool ok = snapDescribe(&gSnapTest.desc) && snapCopyOut(&gSnapTest.bytes);
				SnapStats ss = snapStats();
				playlogNote("snaptest: copied out at frame %d (%.1f ms) %s: %d statics %u bytes, %d blocks %u bytes, %d loaded; "
				            "description %u bytes%s%s", SNAP_SELFTEST, (svcGetSystemTick() - t) / (float)CPU_TICKS_PER_MSEC,
				            ok ? "OK" : "FAILED", ss.statics, (unsigned)ss.staticBytes, ss.heap, (unsigned)ss.heapBytes, ss.assets,
				            (unsigned)gSnapTest.desc.size, snapRegistrationError() ? ": " : "",
				            snapRegistrationError() ? snapRegistrationError() : "");
				gSnapTest.phase = ok ? 1 : 4;
				gSnapTest.n = 0;
			} else if (gSnapTest.phase == 1) {
				gSnapTest.print[gSnapTest.n++] = fp;
				if (gSnapTest.n == SNAPTEST_FRAMES) {
					gSnapTest.phase = 2;
					needLoad = true; // (the same stage again)
				}
			} else if (gSnapTest.phase == 3) {
				if (fp != gSnapTest.print[gSnapTest.at]) {
					playlogNote("snaptest: DIFFERS at frame %d after the copy (fingerprint %08lx, before %08lx)", gSnapTest.at + 1,
					            (unsigned long)fp, (unsigned long)gSnapTest.print[gSnapTest.at]);
					gSnapTest.phase = 4;
				} else if (++gSnapTest.at == gSnapTest.n) {
					playlogNote("snaptest: all %d frames after the copy the same", gSnapTest.n);
					gSnapTest.phase = 4;
				}
				if (gSnapTest.phase == 4)
					playlogFlush();
			}
		}
#endif
		// (co-op: every NET_PRINT_EVERY frames, the game's fingerprint, checked against the other 3DS's)
		if (coop && loaded && gNet.frame > 0 && (gNet.frame - 1) % NET_PRINT_EVERY == 0) {
			netplayPrint(&gNet, gNet.frame - 1, coopFingerprint(scene));
#ifdef COOP_SELFTEST
			playlogNote("coop print %u %08lx players %d in %d%d p1 %.1f,%.1f p2 %.1f,%.1f", (unsigned)(gNet.frame - 1),
			            (unsigned long)coopFingerprint(scene), scene->playerCount, gPlayersIn[0], gPlayersIn[1],
			            gPlayers[0].c.obj.pos.x, gPlayers[0].c.obj.pos.y, gPlayers[1].c.obj.pos.x, gPlayers[1].c.obj.pos.y);
#endif
		}
#ifdef INPUT_RECORDER
		if (gRec.state == REC_FAST && !halted) {
			// (getting to the recording: nothing drawn, no waiting for the screen; but the frame's actors still made, as
			// the drawing would: their boards' places, which the game's logic reads back, are set there)
			animSetSheetEvictor(evictEffectSheet);
			animNextFrame();
			gViewX = view.x;
			gPriorityDY = 2.0f * (float)st->hdr->playfieldH * (float)st->hdr->priorityCount; // (a render priority's step as a Y)
			sceneActors(scene, gActors, STAGE_MAX_ACTORS);
			recShowFast();
			continue;
		}
#endif

		animSetSheetEvictor(evictEffectSheet);
		animNextFrame();
		u64 t0 = svcGetSystemTick();
		gViewX = view.x;
		gPriorityDY = 2.0f * (float)st->hdr->playfieldH * (float)st->hdr->priorityCount; // (a render priority's step as a Y)
		int actorCount = sceneActors(scene, gActors, STAGE_MAX_ACTORS);
		// The port's stereoscopic 3D (the slider up): the picture an eye at a time, the stage's layers at their depths
		float slider = osGet3DSliderState();
		bool stereo = slider > 0 && gTopRight;
		float bottomOut = -1; // (the bottom screen's picture at the stage's end: its shade, written after the frame)
		bool  bottomCutscene = false;
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
#ifdef COOP_SELFTEST
		// (the last frame's picture, the GPU done with it: every 300 frames)
		if (coop && gNet.frame > 1 && (gNet.frame - 1) % 300 == 0) {
			if (!gSelftestCapture) {
				mkdir(TMN_DATA_ROOT "demo", 0777);
				gSelftestCapture = fopen(TMN_DATA_ROOT "demo/coop_capture.raw", "wb");
			}
			if (gSelftestCapture) {
				uint32_t hdr[4] = { 0x304D5246u, gNet.frame - 1, top->frameBuf.width, top->frameBuf.height };
				fwrite(hdr, 4, 4, gSelftestCapture);
				fwrite(top->frameBuf.colorBuf, 4, (size_t)top->frameBuf.width * top->frameBuf.height, gSelftestCapture);
			}
		}
#endif
		gfxSet3D(stereo);
		for (int eye = 0; eye < (stereo ? 2 : 1); eye++) {
			C3D_RenderTarget* target = eye ? gTopRight : top;
			stageSetStereo(stereo ? (eye ? slider : -slider) : 0);
			const uint8_t* bg = st->hdr->bgColor;
			C2D_TargetClear(target, C2D_Color32(bg[0], bg[1], bg[2], 255));
			C2D_SceneBegin(target);
			// The camera shake moves the whole picture (the renderer's offset).
			float drawX = view.x - scene->shakeOffsetX, drawY = view.y - scene->shakeOffsetY;
			// (the color overlays: the specials' dim, a cutscene's ambient colors, an arrangement's flash)
			memcpy(st->backgroundColor, scene->backgroundOverlay.output, 4);
			memcpy(st->foregroundColor, scene->foregroundOverlay.output, 4);
			stageDraw(st, drawX, drawY, cam->x + CAMERA_FRAME_W / 2.0f, cam->y + CAMERA_FRAME_H / 2.0f, gActors, actorCount);
			drawCutsceneOverlays(scene, cam->x, cam->y, drawX, drawY);
			drawSpeechBubbles(scene, drawX, drawY);
			drawPickupCelebrations(scene, cam->x, cam->y, drawX, drawY);
			drawChromeDomeViews(scene, drawX, drawY);
			// Scene2d.Render's HUD view: Player.RenderOverlay (the playfield's overlay), then the camera's RenderHUD (its
			// fader). Then MainHUD.Render: the objects' RenderHUD (the warnings, the markers, the camera's fader again),
			// its RadicalModeHUD's, then its HUD menu (the RadicalMode group between its popups and the balloon
			// minigame's title; the pause menu in it)
			if (gPlayerIn)
				hudDrawOverlay(hud, scene, pl, drawX, drawY);
			for (int k = 1; k < gPlayerCount; k++)
				if (gPlayersIn[k])
					hudDrawOverlay(hudOthers[k], scene, &gPlayers[k], drawX, drawY);
			drawCameraFader(scene);
			drawObjectHUDs(scene, drawX, drawY);
			for (int k = 0; k < gPlayerCount; k++)
				if (gPlayersIn[k])
					drawRadicalModeHUD(&gPlayers[k], drawX, drawY, 0.9f);
			// The HUD menu's UnpausedGroup first (its go arrow; under the panels' and popups' groups and the RadicalMode
			// group after it). The go arrow keeps to the screen's top right corner: the 3DS screen's, as the game's sits on
			// its own.
			if (!paused)
				goArrowDraw(&gGo[scene - gScenes], 400.0f - CAMERA_FRAME_W, 0);
			if (loaded) {
				hudDraw(hud, scene, pl);
				for (int k = 1; k < gPlayerCount; k++) // (the panels in a row, P1's first: each in its place already)
					if (gInSession[k])
						hudPanelDraw(hudOthers[k], 0, 0);
				for (int k = 0; k < gPlayerCount; k++)
					if (gPlayersIn[k])
						drawRadicalModeGroup(&gPlayers[k], drawX, drawY, 0.9f);
				hudDrawTop(hud);
			}
			if (paused)
				pauseDraw();
			// MainHUD.Render's base.Render after its HUD menu: its state's (StateCompletionHUD: the completion screen),
			// the game's 480x270 screen centered on the top screen (wherever the 3DS view sits within the camera's frame).
			// Under ContextManager's fade, as all of MainHUD (only RenderOverFade's survival messages go over it).
			completionDraw(&completionHUD, (400.0f - CAMERA_FRAME_W) / 2, (240.0f - CAMERA_FRAME_H) / 2, fontNamed);
			// (The prompt hangs off the screen's bottom right corner: the 3DS screen's, not the centered game screen's.)
			// (CompletionHUD.StateActiveIdle: the host's only)
			if (completionIsIdle(&completionHUD) && (!coop || coop->host == local))
				drawAcceptPrompt(400.0f - CAMERA_FRAME_W, 240.0f - CAMERA_FRAME_H);
			// (the stage gone from the stage's end on, its switch's fade out done: black under the cutscenes)
			if (hudState >= 7 && hudState != 14 && !gEnding)
				C2D_DrawRectSolid(0, 0, 1, 400, 240, C2D_Color32(0, 0, 0, 255));
			if (gEnding) { // (the CutsceneContext's: its hold to skip not while ContextManager's loading)
				C2D_DrawRectSolid(0, 0, 1, 400, 240, C2D_Color32(0, 0, 0, 255));
				endingDraw(gEnding);
				if (!gContextLoading && !gContextSwitching)
					holdToSkipDraw(&gSkip, endingSkipPrompt(gEnding));
			}
			// ContextManager's fade (over the context and its HUD; faded out, the game isn't drawn at all: all its color)
			if (gContextFade.state != FADER_FADED_IN) {
				const uint8_t* cc = gContextFade.color;
				C2D_DrawRectSolid(0, 0, 1, 400, 240, C2D_Color32(cc[0], cc[1], cc[2], (u8)(contextFadeIntensity() * 255.0f)));
			}
			// (the bottom screen's picture with it at the stage's end, its switch's fade to black; black once that's out,
			// as the top is from then on)
			if (hudState == 6)
				bottomOut = 1 - contextFadeIntensity();
			else if (hudState >= 7 && hudState != 14)
				bottomOut = 0;
			bottomCutscene = gEnding && (hudState == 8 || hudState == 9); // (then the card's picture again, with them)
			if (overlay)
				drawCollision(st, drawX, drawY);
		}
		stageSetStereo(0);
		C3D_FrameEnd(0);
		// (written while the GPU draws the frame, not before it can start: the CPU's pixels beside its)
		if (bottomOut >= 0)
			titleCardBottomFadeOut(bottomOut);
		if (bottomCutscene) // (the stage's cutscenes: its card's picture, faded in and out with their context's fade)
			bottomPictureFade(frontendBottomShown());
		(void)t0;
		// citro3d's measures of the last frame: CPU time building it, GPU time drawing it. Maxima start after
		// the first seconds (when sheets are still loading).
		float cpu = C3D_GetProcessingTime(), gpu = C3D_GetDrawingTime();
		cpuMs = cpuMs * 0.9f + cpu * 0.1f;
		gpuMs = gpuMs * 0.9f + gpu * 0.1f;
		// (the playtest log: this frame, if it was slow, with what the game was doing)
		{
			u64 now = svcGetSystemTick();
			float frameMs = (now - lastFrameEnd) / (float)CPU_TICKS_PER_MSEC;
			lastFrameEnd = now;
			const char* doing = !loaded ? "no stage" : menu.open ? "debug menu" : paused ? "paused" : quitFade >= 0 ? "quitting"
			                  : hudState >= 6 ? "stage end" : hudState != 0 ? "completion" : "play";
			playlogFrame(frameTickMs, cpu, gpu, frameMs, doing, pl->c.obj.pos.x, pl->c.obj.pos.y);
			frameTickMs = 0;
		}
		if (++frames > 180) {
			if (cpu > cpuMsMax)
				cpuMsMax = cpu;
			if (gpu > gpuMsMax)
				gpuMsMax = gpu;
			if (cpu + (tickMs > 0 ? tickMs : 0) > 16.6f || gpu > 16.6f)
				slowFrames++;
		} else {
			tickMsMax = 0;
		}

		if (menu.open || needLoad)
			sweepShown = false;
		if (sweepShown) {
			// (the sweep's table stays)
		} else if (!menu.open && --statusTimer <= 0 && !stats) {
			statusTimer = 15;
#ifdef INPUT_RECORDER
			char recLine[64];
			if (recStatusLine(recLine, sizeof(recLine))) // (the recorder's line: written over, not cleared first)
				printf("\x1b[1;1H%s\x1b[K", recLine);
			else
#endif
			// (an empty bottom screen: the clear draws every cell, long enough on the Old 3DS to drop a frame, so only
			// when something's been printed since the last one)
			if (console->cursorX != 1 || console->cursorY != 1)
				consoleClear();
		} else if (!menu.open && statusTimer <= 0) {
			statusTimer = 15;
#ifdef INPUT_RECORDER
			char recLine[64];
			if (recStatusLine(recLine, sizeof(recLine)))
				printf("\x1b[30;1H%s\x1b[K", recLine);
#endif
			int enemies = 0;
			for (int i = 0; i < scene->objectCount; i++)
				if (scene->objects[i]->kind == OBJ_ENEMY && scene->objects[i]->active)
					enemies++;
			const Character* c = &pl->c;
			printf("\x1b[1;1HTMN3DS play mode\x1b[K\n\n");
			printf("stage  %s%s\x1b[K\n", stagePaths[stageIndex] + 6, hasLevel ? "" : " (no level)");
			printf("char   %s  hp %d\x1b[K\n", pl->chr->name, (int)c->hp);
			printf("state  %s\x1b[K\n", playerStateName(c->state));
			printf("anim   %s:%d\x1b[K\n", animatorName(&c->anim), c->anim.frame);
			printf("pos    %.0f, %.0f  z %.0f  floor %.0f\x1b[K\n", c->obj.pos.x, c->obj.pos.y, c->obj.pos.z,
			       c->floorHeight);
			printf("enemies %d  %s\x1b[K\n", enemies, scene->currentCameraBlock ? "camera locked" : "");
			printf("frame  %d, %d  view %d, %d\x1b[K\n\n", (int)cam->x, (int)cam->y, (int)view.x, (int)view.y);
			int particles = 0, effects = 0;
			for (int i = 0; i < scene->objectCount; i++) {
				const SceneObject* o = scene->objects[i];
				if (o->kind == OBJ_FX && o->active)
					effects++;
				if (o->kind == OBJ_PARTICLEFX && o->active)
					for (int k = 0; k < ((const ParticleFX*)o)->systemCount; k++)
						particles += ((const ParticleFX*)o)->systems[k].particleCount;
			}
			if (particles > maxParticles)
				maxParticles = particles;
			if (effects > maxFX)
				maxFX = effects;
			printf("linear free %.1f MB  sets %d/%d, sheets %d/%d\x1b[K\n", linearSpaceFree() / 1048576.0f,
			       gDataSetCount, MAX_DATA_SETS, gSheetSetCount, MAX_SHEET_SETS);
			int voicePeak, voiceFails;
			audioVoiceStats(&voicePeak, &voiceFails);
			printf("sound %s, %.1f MB, voices %d/22 (%d dropped)  %s\x1b[K\n",
			       audioHasDSP() ? "on" : "off (no /3ds/dspfirm.cdc)", audioBankBytes() / 1048576.0f, voicePeak,
			       voiceFails, audioCurrentMusic());
			const char* lastLate;
			int late = animLateLoads(&lastLate);
			printf("late sheets %d %.30s\x1b[K\n", late, late ? lastLate + (strlen(lastLate) > 30 ? strlen(lastLate) - 30 : 0) : "");
			printf("update %.1f ms (max %.1f)\x1b[K\n", tickMs, tickMsMax);
			printf("draw cpu %.1f (max %.1f) gpu %.1f (max %.1f)\x1b[K\n", cpuMs, cpuMsMax, gpuMs, gpuMsMax);
			printf("slow frames %d\x1b[K\n", slowFrames);
			printf("fx %d (max %d)  particles %d (max %d)\x1b[K\n\x1b[K", effects, maxFX, particles, maxParticles);
			printf("\x1b[25;1HMove: pad (double-tap: sprint)\nB jump   Y attack (hold: heavy)\nA dodge  X special\nL taunt  START menu");
		}
	}
	if (paused)
		pauseClose();
	// (story mode: a stage over, the co-op game goes on, to the map or the stage again: the other 3DS not told it's left)
	bool storyGoesOn = story && coop && (coop->ended == COOP_END_QUIT || coop->ended == COOP_END_MENU) &&
	                   (story->ended == STORY_END_COMPLETED || story->ended == STORY_END_MAP ||
	                    story->ended == STORY_END_RETRY || story->ended == STORY_END_SELECT_HERO);
	if (coop) { // (the other 3DS told, if it's still there)
		if (!storyGoesOn)
			netplaySendQuit(&gNet);
		playlogNote("co-op: over (%d) at frame %u, packets %u in, %u out", coop->ended, (unsigned)gNet.frame,
		            (unsigned)gNet.packetsIn, (unsigned)gNet.packetsOut);
	}
	pauseSetWhose(PAUSE_ALONE);
	gCoop = NULL;
	gPlayerCount = 1;
	gSecondPlayerSet = NULL;
#ifdef COOP_SELFTEST
	if (gSelftestCapture)
		fclose(gSelftestCapture);
	gSelftestCapture = NULL;
#endif
#ifdef INPUT_RECORDER
	recFree(); // (a recording's only for the game it was made in)
#endif
	pauseFree();
	animSetLateLogging(false);
	audioSetWakeVoice(NULL); // (the menus: a random character's)
	playlogNote("left the game");
	playlogFlush();
	freeRooms();
	if (loaded || stageLoaded) {
		levelFree(&gLevel);
		freeSets(NULL, 0, NULL);
	}
	for (unsigned i = 0; i < sizeof(gFonts) / sizeof(gFonts[0]); i++)
		fontFree(&gFonts[i]);
	completionFree(&completionHUD);
	hudDestroy(hud);
	for (int k = 1; k < SCENE_MAX_PLAYERS; k++)
		hudDestroy(hudOthers[k]);
	freeButtonGlyphs();
	freeSpeechBubbles();
	gPlaySoundHook = NULL;
	gAudioHooks = NULL;
	gContextLoading = false;
	audioExit();
	snapAssetForget(attackBlob);
	snapAssetForget(chars.blob);
	snapAssetForget(coopControls);
	snapAssetForget(gOpenCoop.controls);
	// (a party made in this solo game: over with it; story mode's that a player joined goes on, on the world map. Story
	// mode's host's party alone goes on too, to the map, the stage again or the character select (WorldMap's lobby:
	// GameOverMenu and MainHUD disconnect only for the main menu), its game shut meanwhile: a guest waiting to join it to
	// the party's character select, the host's map taking it there, told to wait out the loads)
	if (!partyGame && partyState() != PARTY_OFFLINE && !(story && story->openedCoop)) {
		bool goesOn = story && partyIsHost() &&
		              (story->ended == STORY_END_COMPLETED || story->ended == STORY_END_MAP ||
		               story->ended == STORY_END_RETRY || story->ended == STORY_END_SELECT_HERO);
		if (goesOn) {
			partyInGame(false);
			partyHold();
		} else
			partyLeave();
	}
	gOpenCoop.started = false;
	free(attackBlob);
	free(chars.blob);
	gfxSet3D(false);
	if (gTopRight) {
		C3D_FrameSync(); // (the last frame's done with it)
		C3D_RenderTargetDelete(gTopRight);
		gTopRight = NULL;
	}
	dataUseVideoMemory(false);
	return toTitle;
}

// ---- How To Play (GameSettings.GameContextHowToPlay: its scene as the context, its HUD HowToPlay) ----

#define HTP_LEVEL     "level/HowToPlay.lvl"
#define HTP_STAGE     "stage/HowToPlay.stg"
#define HTP_BANK      "HowToPlay"
#define HTP_MAX_CHARS 8
#define HTP_EXIT_FADE 1.0f // (Exit: SwitchToContext to the character select, a second's black, the music fading)
#define HTP_HUD_DEPTH 0.9f // (its HUD's: the menus', drawn in order)
// The panels' places (ShowCharacterPanels: the one player's, or radical mode's tutorial's and two players' first, and
// the second's), on the game's screen; on the 3DS's, a panel's frame kept HTP_PANEL_MARGIN px in from its sides
static const float kHtpPanel1P[2] = { 23, 97 }, kHtpPanel2P1[2] = { 101, 76 }, kHtpPanel2P2[2] = { 298, 76 };
#define HTP_PANEL_MARGIN 4.0f
// (the panels and their notes at the game's y from the 3DS screen's top, as the title and the progress are
// (frontend.c's HTP_TOP_DY): under the progress as in the game, not beside it)
#define HTP_PANEL_DY ((float)(CAMERA_FRAME_H - 240) / 2)

// Its players: one per character its sequences use (HowToPlaySequence.SpawnPlayer: Scene2d.SpawnPlayer of the
// character's pool, the same object each time), each with its panel (CharacterSelectionPanel: a player's own, set up
// again for each new player)
typedef struct {
	const TchrCharacter* chr;
	Player               p;
	Hud*                 panel;
	bool                 panelStarted;
	float                panelX, panelY; // (where ShowCharacterPanels last put it)
} HtpChar;
static HtpChar           gHtpChars[HTP_MAX_CHARS];
static int               gHtpCharCount;
static const Characters* gHtpCharacters;
static const AttackList* gHtpAttacks;
static HtpChar*          gHtpShown[2]; // (the panels shown: the sequence's players')
static int               gHtpPanelsSerial;
static u32               gHtpHeld;     // (this frame's buttons held: the hold to skip's)

static HtpChar* htpChar(const char* name)
{
	for (int i = 0; i < gHtpCharCount; i++)
		if (!strcmp(gHtpChars[i].chr->name, name))
			return &gHtpChars[i];
	return NULL;
}

static HtpChar* htpCharOf(const Player* p)
{
	for (int i = 0; p && i < gHtpCharCount; i++)
		if (&gHtpChars[i].p == p)
			return &gHtpChars[i];
	return NULL;
}

static void htpRefresh(void* ctx) { howToPlayRefreshInput(ctx); }

// Scene2d.SpawnPlayer: the pool's object at the scene's list's end, set up and reset where it spawns, then SpawnIn
// (not at the start: dropping in), on its sequence's controller
static Player* htpSpawnPlayer(void* ctx, const char* character, Vec3 pos, HtpController* controller)
{
	Scene* s = ctx;
	HtpChar* hc = htpChar(character);
	if (!hc)
		return NULL;
	Player* p = &hc->p;
	playerInit(p, hc->chr, &gHtpCharacters->hdr->settings, dataSet(hc->chr->animSet), gHtpAttacks, s, NULL, NULL);
	p->c.obj.pooled = true;
	const LvlPlayerClass* cls = levelPlayerClass(&gLevel, hc->chr->name);
	if (cls)
		playerSetClass(p, cls);
	// (GamePlayerInfo's Score and PowerLevel in story mode: the save's hero's, the save AddPlayer gave it the local
	// one; its StartGame's stats come from them. Arcade: MainMenu's ResetArcade just cleared the arcade scores: 0.)
	if (s->story) {
		const SaveHero* h = saveHero(saveGet(), hc->chr->name);
		p->powerLevel = h ? h->powerLevel : 0;
		p->score = h ? h->score : 0;
	}
	playerLinkMessages(p);
	playerSetInput(p, &controller->input);
	p->inputRefresh = htpRefresh;
	p->inputRefreshCtx = controller;
	p->c.obj.initialPos = pos;
	playerSpawn(p, pos.x, pos.y, pos.z, false);
	p->spawnDroppingIn = true;
	sceneBroadcast(s, NULL, MSG_PLAYER_SPAWNED, p);
	hc->panelStarted = false; // (a new PlayerInfo: its panel from the start)
	return p;
}

// Scene2d.RemovePlayer: out (the pool takes it back at the playfield's PostTick)
static void htpDespawnPlayer(void* ctx, Player* p)
{
	p->c.obj.active = false;
	sceneRemovePlayer(ctx, p);
	p->inputRefresh = NULL;
}

static PlainCamera gHtpCamera; // (its scene's GameCamera2d: its players its targets)

static bool htpInScene(const Scene* s, const Player* p)
{
	for (int i = 0; i < s->playerCount; i++)
		if (s->players[i] == p)
			return true;
	return false;
}

// CharacterSelectionContainer.Tick: every player's panel (Show/HideCharacterPanels: which show, and where)
static void htpPanelsTick(HowToPlay* h, Scene* s, float dt)
{
	if (!h->characterPanels)
		gHtpShown[0] = gHtpShown[1] = NULL;
	if (h->panelsSerial != gHtpPanelsSerial) {
		gHtpPanelsSerial = h->panelsSerial;
		bool two = h->panelPlayers[0] && h->panelPlayers[1];
		for (int k = 0; k < 2; k++) {
			HtpChar* hc = htpCharOf(h->panelPlayers[k]);
			gHtpShown[k] = hc;
			if (!hc)
				continue;
			const float* at = k ? kHtpPanel2P2 : two || h->panelsRadical ? kHtpPanel2P1 : kHtpPanel1P;
			hc->panelX = at[0];
			hc->panelY = at[1];
			hudPanelSkipStatAnimations(hc->panel);
		}
	}
	for (int i = 0; i < gHtpCharCount; i++) {
		HtpChar* hc = &gHtpChars[i];
		if (!hc->panel || !htpInScene(s, &hc->p))
			continue;
		if (!hc->panelStarted) {
			hudPanelStart(hc->panel, &hc->p);
			hc->panelStarted = true;
		}
		hudPanelTick(hc->panel, &hc->p, hc->panelX, hc->panelY, dt);
	}
}

// The HUD's tick (Scene2d.Tick's, freeze frames too): the sequences, the panels, then its menus
static void htpSceneHudTick(Scene* s, float dt, void* ctx)
{
	HowToPlay* h = ctx;
	howToPlayHudTick(h, dt);
	htpPanelsTick(h, s, dt);
	htpHudTick(h, gHtpHeld, dt);
}

// A shown panel's offset on the 3DS (ox: the game screen's left there): its frame kept HTP_PANEL_MARGIN px in from
// the screen's sides; its frame (GetCharacterPanelZone) into zone
static float htpPanelFit(const HtpChar* hc, float ox, float zone[4])
{
	if (!hudPanelZone(hc->panel, &zone[0], &zone[1], &zone[2], &zone[3]))
		return 0;
	float left = ox + zone[0], right = left + zone[2];
	if (left < HTP_PANEL_MARGIN)
		return HTP_PANEL_MARGIN - left;
	if (right > 400 - HTP_PANEL_MARGIN)
		return 400 - HTP_PANEL_MARGIN - right;
	return 0;
}

static void htpDraw(C3D_RenderTarget* top, Stage* st, Scene* scene, const StageCamera* cam, const ScreenView* view,
                    float exitFade)
{
	animSetSheetEvictor(evictEffectSheet);
	animNextFrame();
	gViewX = view->x;
	gPriorityDY = 2.0f * (float)st->hdr->playfieldH * (float)st->hdr->priorityCount; // (a render priority's step as a Y)
	int actorCount = sceneActors(scene, gActors, STAGE_MAX_ACTORS);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	gfxSet3D(false);
	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255)); // (the camera's view is clear where nothing's drawn: the menu shows)
	C2D_SceneBegin(top);
	// The HUD's screen is the game camera's frame (its 480x270), the camera's shake the game's alone
	float ox = cam->x - view->x, oy = cam->y - view->y;
	float drawX = view->x - scene->shakeOffsetX, drawY = view->y - scene->shakeOffsetY;
	htpHudDrawUnder(ox, oy);
	memcpy(st->backgroundColor, scene->backgroundOverlay.output, 4);
	memcpy(st->foregroundColor, scene->foregroundOverlay.output, 4);
	stageDraw(st, drawX, drawY, cam->x + CAMERA_FRAME_W / 2.0f, cam->y + CAMERA_FRAME_H / 2.0f, gActors, actorCount);
	drawEnemyWarnings(scene, drawX, drawY);
	drawThrowableMarkers(scene, drawX, drawY);
	// Player.RenderOverlay, each player's (drawn by its panel's HUD): the co-op's revive bubble and button
	for (int i = 0; i < scene->playerCount; i++) {
		const HtpChar* hc = htpCharOf(scene->players[i]);
		if (hc && hc->panelStarted)
			hudDrawOverlay(hc->panel, scene, scene->players[i], drawX, drawY);
	}
	// (the HUD view's: the camera's RenderHUD, its fader, under the How To Play's HUD; HowToPlay.Render draws no
	// objects' RenderHUD, so only this once)
	drawCameraFader(scene);
	// HowToPlay.Render: its menu over the game, the panels, its HUD menu (the RadicalMode group), the notes by the
	// panels, radical mode's HUD, the action flashes
	htpHudDraw(&gHtp, ox, oy);
	float dx[2] = { 0, 0 }, zone[2][4] = { { 0 } };
	for (int k = 0; k < 2; k++)
		if (gHtpShown[k]) {
			dx[k] = htpPanelFit(gHtpShown[k], ox, zone[k]);
			hudPanelDraw(gHtpShown[k]->panel, ox + dx[k], oy + HTP_PANEL_DY);
		}
	for (int i = 0; i < scene->playerCount; i++)
		drawRadicalModeGroup(scene->players[i], drawX, drawY, HTP_HUD_DEPTH);
	for (int k = 0; k < 2; k++)
		if (gHtpShown[k] && htpInScene(scene, &gHtpShown[k]->p))
			htpHudDrawNotes(howToPlayPlayerIndex(&gHtp, &gHtpShown[k]->p), zone[k][0], zone[k][1], zone[k][2],
			                zone[k][3], ox + dx[k], oy + HTP_PANEL_DY);
	for (int i = 0; i < scene->playerCount; i++)
		drawRadicalModeHUD(scene->players[i], drawX, drawY, HTP_HUD_DEPTH);
	htpHudDrawFlashes(&gHtp, ox, oy);
	// (the context's fade, then Exit's black)
	if (gContextFade.state != FADER_FADED_IN) {
		const uint8_t* cc = gContextFade.color;
		C2D_DrawRectSolid(0, 0, 1, 400, 240, C2D_Color32(cc[0], cc[1], cc[2], (u8)(contextFadeIntensity() * 255.0f)));
	}
	if (exitFade >= 0)
		C2D_DrawRectSolid(0, 0, 1, 400, 240, C2D_Color32(0, 0, 0, (u8)(255 * (exitFade > 1 ? 1 : exitFade))));
	C3D_FrameEnd(0);
	bottomPictureFade(frontendBottomShown()); // (the bottom screen's picture with the context's fade)
}

static bool runHowToPlay(C3D_RenderTarget* top, int difficulty, bool story);

// HowToPlay.Init / Uninit: no achievements or stats while it plays
bool gameHowToPlay(C3D_RenderTarget* top, int difficulty, bool story)
{
	bool was = achievementsEnabled();
	achievementsSetEnabled(false);
	bool ok = runHowToPlay(top, difficulty, story);
	achievementsSetEnabled(was);
	return ok;
}

static bool runHowToPlay(C3D_RenderTarget* top, int difficulty, bool story)
{
	consoleClear();
	printf("Loading...\n");
	// (black while it loads: none of its own after a front end's switch, whose last update's frame (black) it drew;
	// an owed one's (a game loop's switch) is this one)
	if (frontendTakeSwitch() != 1) {
		frameBegin2D();
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C2D_SceneBegin(top);
		C3D_FrameEnd(0);
	}
	Characters chars;
	void* attackBlob = NULL;
	static AttackList attacks; // (static: the scenes and objects keep its address, the same on every 3DS)
	if (!loadCharacters(&chars) || !loadAttacks(&attackBlob, &attacks)) {
		free(chars.blob);
		return aptMainLoop();
	}
	gStory = story;
	for (unsigned i = 0; i < sizeof(gFonts) / sizeof(gFonts[0]); i++)
		if (gStory || strcmp(kFontNames[i], "NutshellNewsEmboss"))
			fontLoad(&gFonts[i], kFontNames[i]);
	audioInit();
	gPlaySoundHook = playSoundHook;
	gPlayerSetLoader = dataSet;
	gAudioHooks = &kAudioHooks;
	gPlayerPalette = DEFAULT_PALETTE; // (GamePlayerInfo.SelectedPalette: the players' first)
	gDifficulty = difficulty < 0 ? 0 : difficulty > 2 ? 2 : difficulty;
	gDisableCameraShake = !frontendShakingEnabled();
	gCharShakingEnabled = frontendShakingEnabled();
	gHtpCharacters = &chars;
	gHtpAttacks = &attacks;
	gHtpCharCount = 0;
	gHtpShown[0] = gHtpShown[1] = NULL;
	gHtpPanelsSerial = 0;
	Stage* st = &gStages[0];
	Scene* scene = &gScenes[0];
	StageCamera* cam = &gCams[0];
	const char* failed = NULL;
	bool loaded = false;
	dataUseVideoMemory(true);
	dataDecodeBegin(); // (its textures decoded as the next ones are read)
	void* blob = readLevel(HTP_LEVEL, NULL);
	if (!blob)
		failed = HTP_LEVEL;
	else if (!stageLoad(st, HTP_STAGE))
		failed = HTP_STAGE;
	if (!failed) {
		gRoomsLoaded = 1;
		gMaps[0] = stageCollisionMap(st);
		cameraInit(cam, st->path, st->hdr->pathCount, (float)(st->hdr->hmWidth * st->hdr->hmTileSize),
		           (float)(st->hdr->hmHeight * st->hdr->hmTileSize), 0, 0);
		cam->x = cam->y = 0; // (its GameCamera2d, where the scene has it)
		plainCameraInit(&gHtpCamera, (float)(st->hdr->hmWidth * st->hdr->hmTileSize),
		                (float)(st->hdr->hmHeight * st->hdr->hmTileSize));
		sceneInit(scene, cam, &gMaps[0], &attacks);
		scene->difficulty = gDifficulty;
		scene->story = story;
		scene->growPool = growPool;
		scene->growPoolCtx = &gLevel;
		stageRoomsReset(&gStageRooms);
		contextFadeReset();
		HtpHost host = { htpSpawnPlayer, htpDespawnPlayer, scene };
		howToPlayInit(&gHtp, scene, &host, story);
		// (its characters: the sequences')
		const LvlHeader* lh = blob;
		const LvlHowToPlaySequence* seqs = (const LvlHowToPlaySequence*)((const uint8_t*)blob + lh->howToPlayOffset);
		for (uint32_t i = 0; i < lh->howToPlayCount; i++)
			for (int k = 0; k < 2; k++) {
				const char* name = k ? seqs[i].secondPlayerCharacter : seqs[i].playerCharacter;
				for (int c = 0; name[0] && !htpChar(name) && c < (int)chars.hdr->count && gHtpCharCount < HTP_MAX_CHARS; c++)
					if (!strcmp(chars.chars[c].name, name))
						gHtpChars[gHtpCharCount++] = (HtpChar){ .chr = &chars.chars[c] };
			}
		enemyResetWanderSpots();
		if (levelLoad(&gLevel, blob, true, gScenes, &attacks, &failed)) {
			howToPlaySetGroups(&gLevel.groups);
			scene->hudTick = htpSceneHudTick;
			scene->hudTickCtx = &gHtp;
			scene->hudTickInFreezeFrame = true; // (HowToPlay.IgnoreFreezeFrame)
			scene->plainCamera = true; // (its GameCamera2d: no camera collisions)
			// The sounds: its bank and its characters'
			audioFreeBanks();
			audioLoadBank(HTP_BANK);
			for (int i = 0; i < gHtpCharCount; i++) {
				const char* p = strstr(gHtpChars[i].chr->animSet, "Players/");
				if (p) {
					char folder[64];
					snprintf(folder, sizeof(folder), "%.*s", (int)strcspn(p + 8, "/"), p + 8);
					audioLoadBank(folder);
				}
			}
			// Each character's player set up once, out of the scene (its sequence brings it in), so everything it
			// draws loads now, its panel's too
			const HudEnv hudEnv = { dataSet, sheetSet, fontNamed, preloadAllSheets, gStory };
			for (int i = 0; i < gHtpCharCount && !failed; i++) {
				HtpChar* hc = &gHtpChars[i];
				const AnimSet* set = dataSet(hc->chr->animSet);
				if (!set) {
					failed = hc->chr->animSet;
					break;
				}
				playerInit(&hc->p, hc->chr, &chars.hdr->settings, set, &attacks, scene, NULL, NULL);
				const LvlPlayerClass* cls = levelPlayerClass(&gLevel, hc->chr->name);
				if (cls)
					playerSetClass(&hc->p, cls);
				sceneUnaddPlayer(scene, &hc->p);
				scene->objectCount--;
				if (!scene->started)
					scene->levelCount--;
				preloadPlayer(&gLevel, scene, &hc->p, set, true); // (the co-op moves' too)
				hc->panel = hudCreate(&hudEnv);
				hudPanelStart(hc->panel, &hc->p);
			}
			// (the co-op moves' effects, and radical mode's flash in story mode)
			preloadFX(&gLevel, scene, gSettings.cheerUpFXPath);
			preloadFX(&gLevel, scene, gSettings.reviveFXPath);
			if (gStory)
				preloadAllSheets(dataSet("anim/FX/RadicalMode/RadicalMode.anm"), OBJECT_PALETTE);
			stageLoadAnimSets(st);
			// Its HUD's menus (in the linear heap: the video memory left to the game's sheets)
			dataUseVideoMemory(false);
			if (!failed && !htpHudLoad(fontNamed, story))
				failed = "menu/HowToPlayFG.mnu";
			dataUseVideoMemory(true);
			if (!failed) {
				// The context's Init and Reset: the HUD's reset first (the sequences out, in name order), then the
				// scene's objects'
				howToPlayReset(&gHtp);
				sceneReset(scene);
				htpHudReset(&gHtp);
				audioResetAll();
				AudioRandom r = { audioRandInt, audioRandFloat, scene };
				audioSetRandom(&r);
				audioPlayMusic("MISC_How_To_Play_Loop", "MISC_How_To_Play_Intro", true, false, 1);
				animResetLateLoads();
				loaded = true;
			}
		}
	}
	if (blob && gLevel.blob != blob)
		linearFree(blob);
	dataDecodeEnd();
	if (!loaded) {
		consoleClear();
		printf("\x1b[31mFailed to load %s.\x1b[0m\n", failed ? failed : "the How To Play");
		printf("Graphics memory free: %.1f MB\nSTART to go on.\n", linearSpaceFree() / 1048576.0f);
		playlogNote("failed to load %s: graphics memory free %.1f MB", failed ? failed : "the How To Play",
		            linearSpaceFree() / 1048576.0f);
	} else {
		// (its memory in the playtest log only, not on the bottom screen. The playtest log: its start, its memory,
		// written out behind the black; from here on its late sheets and slow frames)
		playlogSetContext("HowToPlay");
		playlogNewStage();
		playlogNote("start: How To Play (%s), difficulty %d", story ? "story" : "arcade", gDifficulty);
		playlogMemoryReport();
		playlogOtherMemory();
		playlogFlush();
		// (the bottom screen: its background's picture, grey, the loading line kept till the fade in begins)
		htpHudBottomPicture();
		animSetLateLogging(true);
	}
	ScreenView view = { 0 };
	viewUpdate(&view, cam, st, NULL, true);
	if (loaded) {
		// ContextManager.DoneLoading: StartContextFadeIn (nothing for it: its music came with Scene2d.Reset) and
		// RequestFadeIn(0.3), loading (the animations' sounds off) until the fade's in; that update and
		// _justDoneLoading's next return before its tick
		frontendFinishSwitch(); // (the main menu's switch to it: its last update's audio tick, its music asked for)
		contextFadeIn(0.3f);
		gContextLoading = true;
		gContextSkips = 2;
	}
	gContextSwitching = gContextSwitched = false;
	float exitFade = -1;
	bool closing = false;
	u64 lastFrameEnd = svcGetSystemTick();
	while (loaded && !(closing = !aptMainLoop())) {
		hidScanInput();
		u32 down = hidKeysDown();
		gHtpHeld = hidKeysHeld();
		float tickMs = 0; // (this frame's update time, for the playtest log)
		if (exitFade >= 0) {
			// (Exit's SwitchToContext: the How To Play no longer ticked, a second's black, the music fading with it;
			// faded out, the switch: the next context's load, its audio tick and frame that context's)
			stageContextTick();
			if (gContextSwitched) {
				gContextSwitching = gContextSwitched = false;
				frontendGameSwitched();
				break;
			}
			howToPlayControllersTick(&gHtp, FRAME_TIME); // (PlayerManager.Tick: every update)
			audioTick(FRAME_TIME);
		} else {
			u64 tickStart = svcGetSystemTick();
			// ContextManager.Tick: the updates that return first (the load's last two, the one after the fade in's
			// in), else its fade, then the How To Play's tick
			bool ticked = !stageContextTick(); // (stageContextTick: true when ContextManager returns first)
			// (the local player's controller: the pages' LB and RB, the 3DS's L and R)
			gHtp.flipBackPressed = ticked && (down & KEY_L) != 0;
			gHtp.flipNextPressed = ticked && (down & KEY_R) != 0;
			if (ticked)
				sceneTickColorOverlays(scene, FRAME_TIME);
			if (ticked)
				sceneTick(scene, FRAME_TIME); // (its HUD's tick in it)
			if (ticked && !scene->frozeThisFrame) {
				// (its GameCamera2d's PostTick: following its players (the scene's), its first spending its reset, the
				// scene then seen on screen)
				float points[HTP_MAX_CHARS][2];
				int n = 0;
				for (int i = 0; i < gHtpCharCount; i++)
					if (htpInScene(scene, &gHtpChars[i].p) && playerCameraPoint(&gHtpChars[i].p, &points[n][0], &points[n][1]))
						n++;
				plainCameraUpdate(&gHtpCamera, points, n, FRAME_TIME);
				cameraUpdateNoPlayer(cam);
				cam->x = gHtpCamera.x;
				cam->y = gHtpCamera.y;
				stageUpdate(st, FRAME_TIME);
				sceneTickSpawner(scene, FRAME_TIME);
			}
			// (PlayerManager.Tick, after ContextManager's, every update: the scripted controllers' timers run on in the
			// updates the context skips; then AudioManager.Tick)
			howToPlayControllersTick(&gHtp, FRAME_TIME);
			audioTick(FRAME_TIME);
			if (gHtp.exited) {
				exitFade = 0;
				stageSwitchToContext(HTP_EXIT_FADE);
			}
			tickMs = (svcGetSystemTick() - tickStart) / (float)CPU_TICKS_PER_MSEC;
		}
		htpDraw(top, st, scene, cam, &view, -1); // (Exit's fade: ContextManager's, drawn with it)
		// (the playtest log: this frame, if it was slow, at its first player)
		u64 now = svcGetSystemTick();
		float frameMs = (now - lastFrameEnd) / (float)CPU_TICKS_PER_MSEC;
		lastFrameEnd = now;
		const Player* first = scene->playerCount > 0 ? scene->players[0] : NULL;
		playlogFrame(tickMs, C3D_GetProcessingTime(), C3D_GetDrawingTime(), frameMs, exitFade >= 0 ? "leaving" : "play",
		             first ? first->c.obj.pos.x : 0, first ? first->c.obj.pos.y : 0);
	}
	animSetLateLogging(false);
	gContextLoading = false; // (the screens after it: not a context)
	gContextSkips = 0;
	if (loaded) {
		playlogNote("left the How To Play");
		playlogFlush();
	}
	if (!loaded) // (on to the character select all the same, once START's pressed)
		waitForStart();
	bottomPictureDone();
	htpHudFree();
	for (int i = 0; i < gHtpCharCount; i++) {
		hudDestroy(gHtpChars[i].panel);
		gHtpChars[i].panel = NULL;
	}
	gHtpCharCount = 0;
	freeRooms();
	levelFree(&gLevel);
	freeSets(NULL, 0, NULL);
	for (unsigned i = 0; i < sizeof(gFonts) / sizeof(gFonts[0]); i++)
		fontFree(&gFonts[i]);
	gPlaySoundHook = NULL;
	gAudioHooks = NULL;
	audioStopAll();
	audioExit();
	snapAssetForget(attackBlob);
	snapAssetForget(chars.blob);
	free(attackBlob);
	free(chars.blob);
	dataUseVideoMemory(false);
	consoleClear();
	return !closing;
}

#include "game_survival.inl"
