// Survival mode: SurvivalInfo, SurvivalManager, the portals and MainHUD's survival logic (see survival.h).
#include "survival.h"
#include "settings.h"
#include <stdio.h>
#define SURVIVAL_PI 3.14159265358979323846 // (Math.PI)
int gSurvivalDebugFrame; // (the harness's frame, for SURVIVAL_DEBUG prints)

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "camblock.h"
#include "character.h"
#include "cutscene.h"
#include "enemy.h"
#include "fx.h"
#include "hazard.h"
#include "breakable.h"
#include "pickup.h"
#include "player.h"
#include "projectile.h"
#include "autoscroll.h"
#include "camera.h"
#include "combat.h"

Survival* gSurvival;

#define DIM(sm) (&(sm)->info->dims[(sm)->info->currentDimension])
#define SET (sm->data)

// ---- SurvivalInfo ----

// MainHUD.SetCrystalShardsCount: the counter's group (the icon in it) shifts by the counter's default width less that
// of "<count/10>9/<max>" ("9/<max>" under 10; MenuTextControl.GetSize: its font's character widths, less one per gap);
// the gauge's ratio (drawing)
static void hudSetCrystalShardsCount(Survival* sm, int count, int max)
{
	SurvivalHud* h = &sm->hud;
	char text[32];
	if (count > 9)
		snprintf(text, sizeof(text), "%d9/%d", count / 10, max);
	else
		snprintf(text, sizeof(text), "9/%d", max);
	float x = 0;
	int len = 0;
	for (const char* q = text; *q; q++, len++)
		x += *q == '/' ? SET->hudCharWidths[10] : *q >= '0' && *q <= '9' ? SET->hudCharWidths[*q - '0'] : 0;
	x -= (float)(len - 1);
	float num2 = SET->hudCountDefaultSize - x;
	float to = SET->hudLeftSideInitialX + num2; // (InitialPosition + UnitX * num2)
	float delta = to - h->leftSideX;          // (MenuObject.Position: its children moved by as much)
	h->leftSideX = to;
	if (SET->hudIconInLeftSide)
		h->shardsIcon.x += delta;
	h->countShown = count;
	h->countMax = max;
}

static void infoSetCrystalShardsRequired(SurvivalInfo* info, Survival* sm, int value)
{
	info->crystalShardsRequired = value < 255 ? value : 255;
	if (sm)
		hudSetCrystalShardsCount(sm, info->crystalShardCount, info->crystalShardsRequired);
}

static void infoSetCrystalShardCount(SurvivalInfo* info, Survival* sm, int value)
{
	int before = info->crystalShardCount;
	info->crystalShardCount = value;
	if (sm) { // (MainHUD.SetCrystalShardsCount / SetCrystalAcquired)
		hudSetCrystalShardsCount(sm, info->crystalShardCount, info->crystalShardsRequired);
		sm->hud.crystalAcquired = info->crystalShardCount >= info->crystalShardsRequired;
		sm->hud.crystalAcquiredFirstTime = before < info->crystalShardsRequired;
		if (sm->hud.crystalAcquired && sm->hud.crystalAcquiredFirstTime)
			scenePlaySound(sm->s, "CrystalShard_Complete");
	}
}

static void infoSetActiveModifier(SurvivalInfo* info, Survival* sm, int modifier);

// SurvivalInfo.Reset
static void infoReset(SurvivalInfo* info, int startingCrystalsRequired)
{
	info->success = info->locked = info->canComboPointsExpire = false;
	info->crystalShardCount = 0;
	info->crystalShardCountEach = 0;
	info->crystalShardCountTimer = 0;
	info->currentDimension = -1;
	info->dimensionsVisitedCount = 0;
	info->ultraRadPlayers = 0;
	info->isGameOverDone = false;
	info->waveCount = 0;
	info->previousPerkRatio = 0;
	info->level = 1;
	info->hasDefeatedFinalBoss = false;
	info->lastReward = REWARD_COUNT;
	info->pendingNinjaPizza = info->pendingPowerPizza = false;
	info->pendingMutationPlayerID = info->spawningMutationPlayerID = info->pendingMutationIndex = 255;
	info->hasLastArenaPartyPizza = info->hasLastArenaPerks = false;
	memset(info->hasPerkStamp, 0, sizeof(info->hasPerkStamp));
	info->arenaCount = 0;
	info->activeModifier = MODIFIER_NONE;
	info->hasLastActiveModifier = false;
	info->hasLastPortalTier = false;
	info->manuallyTriggerCameraBlocks = false;
	infoSetActiveModifier(info, NULL, MODIFIER_NONE);
	info->crystalShardsRequired = startingCrystalsRequired;
}

static bool visited(const SurvivalInfo* info, int d)
{
	for (int i = 0; i < info->dimensionsVisitedCount; i++)
		if (info->dimensionsVisited[i] == d)
			return true;
	return false;
}

static int dimensionByName(const SurvivalInfo* info, const char* name)
{
	for (int i = 0; i < info->dimCount; i++)
		if (!strcmp(info->dims[i].name, name))
			return i;
	return -1;
}

// ParisMath.GetRandom(MersenneTwister, int, int): inclusive
static int waveRandomInt(SurvivalInfo* info, int start, int end) { return randomInt(&info->waveRandom, start, end); }
static double waveRandomDouble(SurvivalInfo* info) { return randomDouble(&info->waveRandom); }

int survivalSelectNextDimension(SurvivalInfo* info)
{
	if (info->currentDimension >= 0 && info->dims[info->currentDimension].nextDimension[0]) {
		int next = dimensionByName(info, info->dims[info->currentDimension].nextDimension);
		if (next >= 0 && (!info->dims[next].hasFinalBoss || !info->hasDefeatedFinalBoss))
			return next;
	}
	if (info->dimensionsVisitedCount >= 5)
		info->dimensionsVisitedCount = 0;
	// GetDimensionsByLevel(effectiveLevel): the dimensions available at that level (its LevelsAvailable range)
	int list[8], n = 0;
	int level = (info->level - 1) % 5 + 1;
	for (int i = 0; i < info->dimCount; i++)
		if (info->dims[i].levelsAvailable[0] <= (float)level && (float)level <= info->dims[i].levelsAvailable[1])
			list[n++] = i;
	if (n > 0) {
		int m = 0;
		for (int i = 0; i < n; i++)
			if (!visited(info, list[i]))
				list[m++] = list[i];
		if (m > 0)
			return list[waveRandomInt(info, 0, m - 1)];
	}
	return 0;
}

void survivalInfoStart(SurvivalInfo* info, const LvlSurvival* sv, int waveSeed, int firstDimension, int skipToLevel)
{
	randomSeed(&info->waveRandom, waveSeed);
	info->dimCount = sv->dimensionCount;
	memcpy(info->dims, sv->dimensions, sizeof(info->dims));
	info->startingCrystalsRequired = sv->startingCrystalsRequired;
	info->incrementCrystalsRequired = sv->incrementCrystalsRequired;
	info->travelDeeperScore = sv->travelDeeperScore;
	// GameInfo.ResetSurvival
	infoReset(info, sv->startingCrystalsRequired);
	info->score = 0;
	info->highestPlayerCount = 0;
	info->sessionTime = 0;
	// SurvivalInfo.Start (not kids mode; SkipToLevel: DimensionSkipMenu's level, its crystals required as if played up to it)
	info->level = skipToLevel > 0 ? skipToLevel : 1;
	info->dimensionsVisitedCount = 0;
	info->crystalShardsRequired = sv->startingCrystalsRequired;
	if (skipToLevel > 0)
		info->crystalShardsRequired += sv->incrementCrystalsRequired * (skipToLevel - 1);
	info->currentDimension = -1;
	info->currentDimension = survivalSelectNextDimension(info); // (GetRandomStartingDimension)
	info->dimensionsVisited[info->dimensionsVisitedCount++] = info->currentDimension;
	// (CharacterSelect.StartSurvival with a dimension's name)
	if (firstDimension >= 0) {
		info->currentDimension = firstDimension;
		if (!visited(info, firstDimension))
			info->dimensionsVisited[info->dimensionsVisitedCount++] = firstDimension;
	}
}

int survivalCrystalPalette(const SurvivalInfo* info)
{
	// SurvivalInfo.GetCrystalPalette
	const char* n = info->currentDimension >= 0 ? info->dims[info->currentDimension].name : "";
	return !strcmp(n, "Future") ? 1 : !strcmp(n, "Usagi") ? 3 : !strcmp(n, "Gaming") ? 4 : !strcmp(n, "Comics") ? 5
	     : !strcmp(n, "Aftermath") ? 6 : 2;
}

static void infoStampPerk(SurvivalInfo* info, int perk)
{
	info->hasPerkStamp[perk - 3] = true;
	info->perkStamp[perk - 3] = info->arenaCount + 1;
	info->hasLastArenaPerks = true;
	info->lastArenaPerks = info->arenaCount;
}

static int perkDuration(const Survival* sm, int perk) { return sm->data->perkDurations[perk - 3].v; }

bool survivalIsPerkActive(const SurvivalInfo* info, int perk)
{
	if (!gSurvival || !info->hasPerkStamp[perk - 3])
		return false;
	return info->arenaCount - info->perkStamp[perk - 3] < perkDuration(gSurvival, perk);
}

static bool infoIsAnyPerkActive(const SurvivalInfo* info)
{
	for (int i = 3; i <= 10; i++)
		if (survivalIsPerkActive(info, i))
			return true;
	return false;
}

static void infoSetActiveModifier(SurvivalInfo* info, Survival* sm, int modifier)
{
	info->modifierLowGravity = info->modifierBouncingEnemies = false; // (ModifierProfile.Reset)
	gLowGravity.active = false;
	info->modifierFasterEnemies = info->modifierExplodingEnemies = false;
	if (info->activeModifier == MODIFIER_STRONG_WINDS && sm) { // (the winds' particles stop emitting, kept as they are)
		if (sm->fxStrongWinds)
			particleFXStopEmitters(sm->fxStrongWinds);
		if (sm->fxStrongWindsIntro)
			particleFXStopEmitters(sm->fxStrongWindsIntro);
	}
	info->activeModifier = modifier;
	if (modifier != MODIFIER_NONE) {
		info->hasLastActiveModifier = true;
		info->lastActiveModifier = modifier;
		switch (modifier) {
		case MODIFIER_FASTER_ENEMIES: info->modifierFasterEnemies = true; break;
		case MODIFIER_EXPLODING_ENEMIES: info->modifierExplodingEnemies = true; break;
		case MODIFIER_LOW_GRAVITY:
			info->modifierLowGravity = true;
			if (sm) {
				gLowGravity = (LowGravity){ true, sm->data->lowGravityAcceleration, sm->data->lowGravityMaxSpeed,
				                            sm->data->lowGravityJumpAcceleration };
				scenePlaySound(sm->s, "StageModifier_LowGravity");
			}
			break;
		case MODIFIER_BOUNCING_ENEMIES: info->modifierBouncingEnemies = true; break;
		}
	}
	if (!sm)
		return;
	for (int i = 0; i < sm->s->tickPlayerCount; i++) // (GetGameObjectsOfType<Player>: this tick's cached list)
		playerSetupPushback(sm->s->tickPlayers[i]);
}

void survivalAddCrystalShards(Survival* sm, int amount, bool showCountEach)
{
	SurvivalInfo* info = sm->info;
	for (int i = 0; i < sm->s->playerCount; i++)
		playerIncrementScore(sm->s->players[i], amount);
	// (message 133)
	if (showCountEach) {
		int n = amount < 255 ? amount : 255;
		if (info->crystalShardCountEach > 0)
			info->crystalShardCountEach += n;
		else {
			info->crystalShardCountEach = n;
			info->crystalShardCountTimer = 0;
		}
	} else {
		int v = info->crystalShardCount + amount;
		infoSetCrystalShardCount(info, sm, v < 255 ? v : 255);
	}
}

void survivalInfoTick(SurvivalInfo* info, Survival* sm, float dt)
{
	if (!sm)
		return;
	if (info->crystalShardCountEach > 0) {
		if (info->crystalShardCountTimer > 0) {
			info->crystalShardCountTimer -= dt;
			return;
		}
		info->crystalShardCountEach--;
		info->crystalShardCountTimer += 0.05f;
		infoSetCrystalShardCount(info, sm, info->crystalShardCount + 1);
		scenePlaySound(sm->s, "CrystalShardAdd");
	}
}

// ---- SurvivalManager ----

static void changeState(Survival* sm, uint8_t st);

static void playReviveVFXOnPlayerHUD(Survival* sm, int index);

// The session's players (PlayerManager.Players, by PlayerID) and their GamePlayerInfo: Lives and HP are its player's
// while it's in the scene, the host's (as it left) while it's out
static int sessionPlayers(const Survival* sm) { return sceneSessionPlayers(sm->s); }
// (a loop over them: each one's PlayerID, in PlayerManager's order; one that's left the game isn't in it)
#define FOR_SESSION_ID(sm, id) \
	for (int id##Index = 0, id = 0; id##Index < sessionPlayers(sm) && ((id = sceneSessionId((sm)->s, id##Index)), 1); id##Index++)
static Player* playerOfId(Survival* sm, int id) { return (Player*)scenePlayerById(sm->s, id); }
static bool infoOf(Survival* sm, int id, int* lives, int* hp)
{
	Player* p = playerOfId(sm, id);
	if (p) {
		*lives = p->lifeCount;
		*hp = p->c.hp;
		return true;
	}
	return sm->host.playerInfo && sm->host.playerInfo(sm->host.ctx, id, lives, hp);
}
static int infoLives(Survival* sm, int id)
{
	int lives = 0, hp = 0;
	return infoOf(sm, id, &lives, &hp) ? lives : 0;
}
static int infoHP(Survival* sm, int id)
{
	int lives = 0, hp = 0;
	return infoOf(sm, id, &lives, &hp) ? hp : 0;
}
// (Lives++ and HP = RevivedHP: the crystal meter's and the final boss's revive of a player out of lives)
static void infoRevive(Survival* sm, int id)
{
	Player* p = playerOfId(sm, id);
	if (p) {
		p->lifeCount++;
		playerSetHP(p, gSettings.revivedHP);
	} else if (sm->host.setPlayerInfo) {
		sm->host.setPlayerInfo(sm->host.ctx, id, infoLives(sm, id) + 1, gSettings.revivedHP);
	}
}
// GamePlayerInfo.CanBeConsideredToVote: in the scene, with lives left
static bool canBeConsideredToVote(Survival* sm, int id)
{
	Player* p = playerOfId(sm, id);
	return p && p->lifeCount > 0;
}
static int consideredToVote(Survival* sm)
{
	int n = 0;
	FOR_SESSION_ID(sm, id)
		n += canBeConsideredToVote(sm, id);
	return n;
}
static bool ultraRadHas(const SurvivalInfo* info, int id) { return id >= 0 && id < 8 && (info->ultraRadPlayers >> id & 1); }
// SurvivalInfo.IsUltraRadActive: the perk active, and a player in the scene alive with it
static bool isUltraRadActive(Survival* sm)
{
	if (!survivalIsPerkActive(sm->info, 7))
		return false;
	for (int i = 0; i < sm->s->playerCount; i++) {
		const Player* p = (const Player*)sm->s->players[i];
		if (ultraRadHas(sm->info, p->playerId) && !charIsDead(&p->c))
			return true;
	}
	return false;
}
// MainHUD.ToggleVoteTimer / SetVoteTimer
static void hudToggleVoteTimer(Survival* sm, bool on) { sm->hud.voteTimerVisible = on; }
static void hudSetVoteTimer(Survival* sm, float timer, float ratio)
{
	sm->hud.voteTimer = timer;
	sm->hud.voteTimerRatio = ratio;
}

static SceneObject* levelObject(Survival* sm, int index) { return index >= 0 ? sceneLevelObject(sm->s, index) : NULL; }

// SetForegroundAlpha: the stage's decorations at or above AboveForeground fade (drawing: game.c reads it); an active
// boss fading out is drawn on that layer meanwhile, its texture color faded (Character.SetTextureColor)
static void setForegroundAlpha(Survival* sm, float alpha, bool fadeOut)
{
	sm->foregroundAlpha = alpha;
	Scene* s = sm->s;
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind != OBJ_ENEMY || !o->active || !enemyIsBoss((const Enemy*)o))
			continue;
		Character* c = (Character*)o;
		c->renderLayer = fadeOut && alpha > 0 && alpha < 1 ? "AboveForeground" : NULL;
		if (fadeOut)
			c->textureFade = 1 - alpha;
	}
}

static void hideForeground(Survival* sm) { setForegroundAlpha(sm, 0, false); }
static void showForeground(Survival* sm) { setForegroundAlpha(sm, 1, false); }
static void setPlayfieldTint(Survival* sm, float alpha)
{
	sm->playfieldTint = alpha;
	sm->s->backgroundAmbient[0] = sm->s->backgroundAmbient[1] = sm->s->backgroundAmbient[2] = 0;
	sm->s->backgroundAmbient[3] = (uint8_t)(alpha * 255.0f + 0.5f); // (Color.Black.WithAlpha)
}
static void resetPlayfieldTint(Survival* sm)
{
	sm->playfieldTint = 0;
	memset(sm->s->backgroundAmbient, 0, 4);
}

static void resetForegroundFadeIn(Survival* sm)
{
	sm->foregroundFadeEnabled = false;
	sm->foregroundFadeDelayTimer = sm->foregroundFadeAlphaTimer = 0;
}

static void enableForegroundFadeIn(Survival* sm)
{
	if (sm->foregroundFadeEnabled)
		return;
	sm->foregroundFadeEnabled = true;
	sm->foregroundFadeDelayTimer = sm->info->spawningMutationPlayerID != 255 ? SET->foregroundFadeDelayAfterMutationIntro
	                                                                         : SET->foregroundFadeDelayAfterNormalIntro;
	sm->foregroundFadeAlphaTimer = 0;
}

static void updateForegroundFadeIn(Survival* sm, float dt)
{
	if (!sm->foregroundFadeEnabled)
		return;
	sm->foregroundFadeDelayTimer -= dt;
	if (sm->foregroundFadeDelayTimer <= 0) {
		sm->foregroundFadeAlphaTimer += dt;
		if (sm->info->currentDimension >= 0 && DIM(sm)->foregroundVisibleBeforeIntro) {
			showForeground(sm);
			return;
		}
		float a = sm->foregroundFadeAlphaTimer / SET->backgroundFadeInDuration;
		setForegroundAlpha(sm, a < 0 ? 0 : a > 1 ? 1 : a, false);
	}
}

// (an object's place in the dimension's objects, for its flags)
// The first of the dimension's objects that is o (-1: none), by a search of their addresses' order
static int dimensionIndex(const Survival* sm, const SceneObject* o)
{
	int lo = 0, hi = sm->dimensionObjectCount;
	while (lo < hi) {
		int mid = (lo + hi) / 2;
		if ((uintptr_t)sm->dimensionObjects[sm->dimensionOrder[mid]] < (uintptr_t)o)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo < sm->dimensionObjectCount && sm->dimensionObjects[sm->dimensionOrder[lo]] == o ? sm->dimensionOrder[lo] : -1;
}

// (the order dimensionIndex searches: by address, then by index)
static const Survival* gOrdering;
static int byAddress(const void* a, const void* b)
{
	uint16_t i = *(const uint16_t*)a, j = *(const uint16_t*)b;
	uintptr_t x = (uintptr_t)gOrdering->dimensionObjects[i], y = (uintptr_t)gOrdering->dimensionObjects[j];
	return x != y ? (x < y ? -1 : 1) : (int)i - (int)j;
}

static void orderDimensionObjects(Survival* sm)
{
	for (int i = 0; i < sm->dimensionObjectCount; i++)
		sm->dimensionOrder[i] = (uint16_t)i;
	gOrdering = sm;
	qsort(sm->dimensionOrder, (size_t)sm->dimensionObjectCount, sizeof(sm->dimensionOrder[0]), byAddress);
}

void survivalSnapRestored(Survival* sm) { orderDimensionObjects(sm); }

static void groupForEach(Survival* sm, int group, void (*fn)(Survival*, int levelIndex, void*), void* ctx)
{
	if (group < 0 || group >= sm->groups->groupCount)
		return;
	const LvlGroup* g = &sm->groups->groups[group];
	for (int k = 0; k < g->memberCount; k++) {
		int m = sm->groups->members[g->firstMember + k];
		if (m >= 0)
			fn(sm, m, ctx);
	}
}


// GameObject2d.Init (then Reset) for one joining it again: its message links (AddMessageLinks) and its reset
static void objectReinit(Survival* sm, SceneObject* o)
{
	o->initialized = true;
	sceneRelink(sm->s, o);
	if (o->kind == OBJ_ENEMY || o->kind == OBJ_BREAKABLE)
		charSetupPushback((Character*)o); // (Character.Init)
	if (o->vt && o->vt->reset)
		o->vt->reset(o, sm->s);
}

// CleanupBeforeArena: the players out of the scene; pooled objects inactive; every tagged object out of the list
static void cleanupBeforeArena(Survival* sm)
{
	Scene* s = sm->s;
	// (GetGameObjectsOfType<Player>, the scene list's order: each one's Scene2d.RemovePlayer, inactive, Removed)
	for (int i = 0; i < s->tickPlayerCount; i++) {
		Player* p = (Player*)s->tickPlayers[i];
		for (int k = 0; k < s->playerCount; k++)
			if (s->players[k] == p) {
				playerRemoveFromScene(p, s);
				break;
			}
	}
	while (s->playerCount > 0) // (any left: not in this tick's list)
		playerRemoveFromScene((Player*)s->players[s->playerCount - 1], s);
	for (int i = s->objectCount - 1; i >= 0; i--) {
		SceneObject* o = s->objects[i];
		if (o->pooled)
			sceneSetActive(s, o, false);
		else {
			int d = dimensionIndex(sm, o);
			if (d >= 0 && !sm->untagged[d]) {
				// GameObject2d.Uninit: its messages unlinked (the lists cut once for them all, before they're next used), no
				// longer initialized
				sceneUnlinkLater(s, o);
				o->initialized = false;
				sceneRemoveObject(s, o);
			}
		}
	}
	sceneUnlinkFlush(s);
}

// CleanupAfterArena: hazards reset (not those left on outside the arena), engaged enemies and turrets killed
static void cleanupAfterArena(Survival* sm)
{
	Scene* s = sm->s;
	for (int i = s->objectCount - 1; i >= 0; i--) {
		SceneObject* o = i < s->objectCount ? s->objects[i] : NULL;
		if (!o || !o->active)
			continue;
		if (o->kind == OBJ_HAZARD) {
			if (!hazardSurvivalEnabledOutsideArena((Hazard*)o) && o->vt->reset)
				o->vt->reset(o, s);
		} else if (o->kind == OBJ_ENEMY) {
			Enemy* e = (Enemy*)o;
			if (o->active && !enemyIsKO(e) && e->hasEnteredCombat) {
				e->canBeExplodingEnemy = false;
				enemyKill(e, s);
			}
		} else if (o->kind == OBJ_BREAKABLE && breakableIsTurret((Breakable*)o) && !breakableIsKO((Breakable*)o)) {
			breakableKill((Breakable*)o, s);
		}
	}
}

static bool canSelectWave(const Survival* sm, int wave) { return !(sm->lastActivatedWave >= 0 && wave == sm->lastActivatedWave); }

// Helpers.Shuffle
static void shuffleInts(SurvivalInfo* info, int* list, int n)
{
	for (int i = n - 1; i > 0; i--) {
		int r = waveRandomInt(info, 0, i);
		int t = list[r];
		list[r] = list[i];
		list[i] = t;
	}
}

static int selectNextWave(Survival* sm, int waveType)
{
	int tries = 3;
	while (--tries > 0) {
		if (sm->wavesAvailableCount == 0) {
			for (int i = 0; i < SET->waveCount && i < SURVIVAL_MAX_WAVES; i++)
				sm->wavesAvailable[sm->wavesAvailableCount++] = i;
			shuffleInts(sm->info, sm->wavesAvailable, sm->wavesAvailableCount);
			int n = 0;
			for (int i = 0; i < sm->wavesAvailableCount; i++)
				if (canSelectWave(sm, sm->wavesAvailable[i]))
					n++;
			if (n == 0)
				sm->lastActivatedWave = -1;
		}
		for (int i = sm->wavesAvailableCount - 1; i >= 0; i--) {
			int w = sm->wavesAvailable[i];
			if (SET->waves[w].waveType == waveType && canSelectWave(sm, w)) {
				memmove(&sm->wavesAvailable[i], &sm->wavesAvailable[i + 1], (size_t)(sm->wavesAvailableCount - i - 1) * sizeof(int));
				sm->wavesAvailableCount--;
				return w;
			}
		}
		sm->wavesAvailableCount = 0;
	}
	return -1;
}

static int portalTierFromReward(const Survival* sm, int reward)
{
	switch (reward) {
	case REWARD_CRYSTAL_SHARDS_SMALL: case REWARD_PARTY_PIZZA: case REWARD_NINJA_PIZZA: return 1;
	case REWARD_CRYSTAL_SHARDS_MED: case REWARD_POWER_PIZZA: return 2;
	case REWARD_CRYSTAL_SHARDS_LARGE: return 3;
	default:
		if (reward >= REWARD_PERK_VAMPIRE && reward <= REWARD_PERK_HEALTHIER)
			return 3;
		if (reward >= REWARD_BOSS_ROCKSTEADY && reward <= REWARD_BOSS_SHREDDER)
			return SET->rewardBossTransformationPortalTier;
		return 1;
	}
}

static SurvivalCamBlockInfo* blockInfo(Survival* sm, const CamBlock* b)
{
	for (int i = 0; i < sm->blockCount; i++)
		if (sm->blocks[i].camBlock == &b->obj)
			return &sm->blocks[i];
	return NULL;
}

static bool recentBackground(const Survival* sm, int g)
{
	for (int i = 0; i < sm->recentBackgroundCount; i++)
		if (sm->recentBackgroundGroups[i] == g)
			return true;
	return false;
}

static int selectBackgroundGroup(Survival* sm, const SurvivalCamBlockInfo* b)
{
	if (b->backgroundGroupCount == 0)
		return -1;
	int tries = 5, g;
	for (;;) {
		g = b->backgroundGroups[waveRandomInt(sm->info, 0, b->backgroundGroupCount - 1)];
		if (!recentBackground(sm, g))
			break;
		if (--tries <= 0) {
			if (sm->recentBackgroundCount <= 0)
				break;
			tries = 5;
			memmove(&sm->recentBackgroundGroups[0], &sm->recentBackgroundGroups[1],
			        (size_t)(sm->recentBackgroundCount - 1) * sizeof(int));
			sm->recentBackgroundCount--;
		}
	}
	return g;
}

static void setMemberActive(Survival* sm, int index, void* ctx)
{
	SceneObject* o = levelObject(sm, index);
	if (o)
		sceneSetActive(sm->s, o, *(bool*)ctx);
}

static void switchBackground(Survival* sm, int group)
{
	if (group < 0)
		return;
	bool on = true;
	groupForEach(sm, group, setMemberActive, &on);
	sm->activeBackgroundGroup = group;
}

static void markMember(Survival* sm, int index, void* ctx)
{
	(void)ctx;
	SceneObject* o = levelObject(sm, index);
	int d = o ? dimensionIndex(sm, o) : -1;
	if (d >= 0)
		sm->activeMember[d] = true;
}

static void recomputeActiveWaveMembers(Survival* sm, int backgroundGroup)
{
	memset(sm->activeMember, 0, sizeof(sm->activeMember));
	if (sm->activeCamBlock) {
		CamBlock* b = sm->activeCamBlock;
		for (int i = 0; i < b->data->waveCount; i++)
			groupForEach(sm, b->waves[i].group, markMember, NULL);
		if (b->data->introWave >= 0)
			groupForEach(sm, b->waves[b->data->introWave].group, markMember, NULL);
	}
	if (backgroundGroup >= 0)
		groupForEach(sm, backgroundGroup, markMember, NULL);
}

static void activateWaveMembers(Survival* sm)
{
	Scene* s = sm->s;
	for (int i = 0; i < sm->dimensionObjectCount; i++)
		if (sm->activeMember[i])
			sceneAdd(s, sm->dimensionObjects[i]);
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		int d = o->pooled ? -1 : dimensionIndex(sm, o);
		if (d >= 0 && !sm->untagged[d] && sm->activeMember[d])
			objectReinit(sm, o);
	}
}

static void sendModifier(Survival* sm, int modifier) { infoSetActiveModifier(sm->info, sm, modifier); } // (message 142)

static void startWave(Survival* sm, int wave, int backgroundGroup);

// PrepareNextWave (the host's: then message 125, StartWave)
static void prepareNextWave(Survival* sm, int portalTier)
{
	SurvivalInfo* info = sm->info;
	int type = SURVIVAL_WAVE_MODERATE_BATTLE;
	switch (portalTier) {
	case 1: type = SURVIVAL_WAVE_MODERATE_BATTLE; break;
	case 2: type = SURVIVAL_WAVE_HARD_BATTLE; break;
	case 3:
		sm->chanceBossBattle += SET->bossBattleCumulativeChance;
		type = !(waveRandomDouble(info) < (double)sm->chanceBossBattle) ? SURVIVAL_WAVE_HARD_BATTLE : SURVIVAL_WAVE_BOSS_BATTLE;
		break;
	}
	if (type == SURVIVAL_WAVE_BOSS_BATTLE && info->hasPerkStamp[0] && info->perkStamp[0] == info->arenaCount + 1) {
		type = SURVIVAL_WAVE_HARD_BATTLE; // (a vampire perk starting with this arena)
		sm->chanceBossBattle = 0;
	}
	if (type == SURVIVAL_WAVE_BOSS_BATTLE)
		sm->chanceBossBattle = 0 - SET->bossBattleCumulativeChance;
	if (info->currentDimension >= 0 && DIM(sm)->hasFinalBoss)
		type = SURVIVAL_WAVE_FINAL_BOSS_BATTLE;
	int w = selectNextWave(sm, type);
	if (w < 0)
		return;
	CamBlock* b = (CamBlock*)levelObject(sm, SET->waves[w].camBlock);
	if (!b)
		return;
	if (b->obj.vt->reset)
		b->obj.vt->reset(&b->obj, sm->s); // (cameraBlockTrigger.Reset)
	SurvivalCamBlockInfo* bi = blockInfo(sm, b);
	shuffleInts(info, bi->spawnPoints, bi->spawnPointCount);
	sm->activeSpawnPositionCount = bi->spawnPointCount;
	for (int i = 0; i < bi->spawnPointCount; i++) {
		SceneObject* sp = levelObject(sm, bi->spawnPoints[i]);
		sm->activeSpawnPositions[i] = sp ? sp->pos : (Vec3){ 0, 0, 0 };
	}
	int bg = selectBackgroundGroup(sm, bi);
	if (bg >= 0 && !recentBackground(sm, bg)) {
		sm->recentBackgroundGroups[sm->recentBackgroundCount++] = bg;
		if (sm->recentBackgroundCount > 3) {
			memmove(&sm->recentBackgroundGroups[0], &sm->recentBackgroundGroups[1], 3 * sizeof(int));
			sm->recentBackgroundCount = 3;
		}
	}
	// (message 125: SurvivalWaveStartExtraInfo)
	sm->activeSpawnPortal = (SurvivalPortal*)levelObject(sm, bi->spawnPortal);
	startWave(sm, w, bg);
	sm->nextWave = w;
}

static void startWave(Survival* sm, int wave, int backgroundGroup)
{
	Scene* s = sm->s;
	cleanupBeforeArena(sm);
	if (wave < 0)
		return;
	CamBlock* b = (CamBlock*)levelObject(sm, SET->waves[wave].camBlock);
	if (!b)
		return;
	sm->nextWave = wave;
	sm->activeCamBlock = b;
	recomputeActiveWaveMembers(sm, backgroundGroup);
	activateWaveMembers(sm);
	switchBackground(sm, backgroundGroup);
	if (sm->host.arenaStarted) // (drawing only: the host's sheets)
		sm->host.arenaStarted(sm->host.ctx);
	if (DIM(sm)->foregroundVisibleBeforeIntro)
		showForeground(sm);
	else
		hideForeground(sm);
	if (b->obj.vt->reset)
		b->obj.vt->reset(&b->obj, s);
	// (the camera: ForceReset, at the block's zone's origin)
	Rect z = { b->data->zone.x + (int)b->obj.pos.x, b->data->zone.y + (int)b->obj.pos.y, b->data->zone.w, b->data->zone.h };
	cameraSurvivalPlace(s->camera, (float)z.x, (float)z.y);
	// The intro cutscene's hops to the spawn positions, its spawns at the spawn portal
	CutscenePlayer* cp = sm->spawnIntroCutscenePlayer;
	int hop = 0, spawn = 0;
	for (int k = 0; cp && k < cp->cs->actionCount; k++) {
		int kind = cp->actionData[k].kind;
		if (kind == CS_HOP || kind == CS_SURVIVAL_SPAWN_IN) {
			int i = hop < sm->activeSpawnPositionCount ? hop : sm->activeSpawnPositionCount - 1;
			cp->actions[k].overridePos = true;
			cp->actions[k].overrideTarget = sm->activeSpawnPositions[i < 0 ? 0 : i];
			hop++;
		} else if (kind == CS_SPAWN_PLAYER) {
			Vec3 sp = survivalPortalSpawnPosition(sm->activeSpawnPortal);
			cp->actions[k].overridePos = true;
			cp->actions[k].overrideTarget = (Vec3){ sp.x, sp.y + 16, 0 };
			spawn++;
		}
	}
	sm->info->waveCount++; // (IncreaseWaveCount; the lobby lock is online play's)
	sm->nextWave = -1;
	sm->currentWave = wave;
	sm->lastActivatedWave = wave;
	if (b->data->hasSurvivalBoss) { // (its first wave's members reset, active, told the wave started; then post-reset)
		SceneObject* list[CAMBLOCK_MAX_CONTENT];
		int n = 0;
		const LvlGroup* g = b->waves[0].group >= 0 ? &sm->groups->groups[b->waves[0].group] : NULL;
		for (int k = 0; g && k < g->memberCount && n < CAMBLOCK_MAX_CONTENT; k++) {
			SceneObject* o = levelObject(sm, sm->groups->members[g->firstMember + k]);
			if (!o || o->index < 0) // (GetGameObjectDataByID: in the scene's list)
				continue;
			if (o->vt->reset)
				o->vt->reset(o, s);
			sceneSetActive(s, o, true);
			list[n++] = o;
			sceneSendTo(s, NULL, o, MSG_WAVE_START, NULL);
		}
		for (int k = 0; k < n; k++)
			if (list[k]->vt->postReset)
				list[k]->vt->postReset(list[k], s);
	}
	if (!sm->info->kidsMode) {
		int modifier = MODIFIER_NONE;
		int type = SET->waves[wave].waveType;
		if (type == SURVIVAL_WAVE_MODERATE_BATTLE || type == SURVIVAL_WAVE_HARD_BATTLE) {
			int idx = sm->info->level - 1, beyond = 0;
			if (idx >= SET->modifierChanceCount) {
				int last = SET->modifierChanceCount - 1;
				beyond = idx - last;
				idx = last;
			}
			float chance = SET->modifierChance[idx].v + (float)beyond * SET->modifierChanceAddBeyond;
			if (chance > SET->modifierChanceMax)
				chance = SET->modifierChanceMax;
			if (waveRandomDouble(sm->info) < (double)chance) {
				do
					modifier = waveRandomInt(sm->info, 1, 6);
				while (sm->info->hasLastActiveModifier && sm->info->lastActiveModifier == modifier);
			}
		}
		sendModifier(sm, modifier);
	}
	resetForegroundFadeIn(sm);
	changeState(sm, sm->isNewDimension ? SURV_NEW_DIMENSION_INTRO : SURV_PENDING);
}

static void hudShowPerk(Survival* sm, int perk);

// SelectReward
static int selectReward(Survival* sm)
{
	SurvivalInfo* info = sm->info;
	if (sm->currentRewardCount == 0 && !info->kidsMode &&
	    info->arenaCount - (info->hasLastArenaPartyPizza ? info->lastArenaPartyPizza : 0) >= SET->partyPizzaArenaForceDropThreshold) {
		info->hasLastArenaPartyPizza = true; // (StampLastArenaPartyPizza)
		info->lastArenaPartyPizza = info->arenaCount;
		return REWARD_PARTY_PIZZA;
	}
	bool in[REWARD_COUNT];
	for (int i = 0; i < REWARD_COUNT; i++)
		in[i] = true;
	// (a player in the scene, alive and mutated)
	bool mutated = false;
	FOR_SESSION_ID(sm, id) {
		Player* p = playerOfId(sm, id);
		if (p && !charIsDead(&p->c) && playerIsMutationApplied(p))
			mutated = true;
	}
	bool one = camBlockCurrentDifficulty(sm->s) == 1;
	for (int r = 0; r < sm->currentRewardCount; r++) {
		int cur = sm->currentRewards[r];
		if (cur != REWARD_COUNT)
			in[cur] = false;
		if (one && mutated && cur >= REWARD_PERK_VAMPIRE && cur <= REWARD_PERK_HEALTHIER) // (WaveDifficulty.One)
			for (int j = REWARD_PERK_VAMPIRE; j <= REWARD_PERK_HEALTHIER; j++)
				in[j] = false;
	}
	if (info->hasLastArenaPartyPizza && info->arenaCount - info->lastArenaPartyPizza <= SET->partyPizzaArenaCooldown)
		in[REWARD_PARTY_PIZZA] = false;
	if ((info->hasLastArenaPerks && info->arenaCount - info->lastArenaPerks <= SET->perksArenaCooldown) || infoIsAnyPerkActive(info))
		for (int j = REWARD_PERK_VAMPIRE; j <= REWARD_PERK_HEALTHIER; j++)
			in[j] = false;
	if (mutated)
		for (int j = REWARD_BOSS_ROCKSTEADY; j <= REWARD_BOSS_SHREDDER; j++)
			in[j] = false;
	int list[REWARD_COUNT], n = 0;
	for (int i = 0; i < REWARD_COUNT; i++)
		if (in[i])
			list[n++] = i;
	if (n == 0)
		list[n++] = !info->kidsMode ? REWARD_CRYSTAL_SHARDS_MED : REWARD_CRYSTAL_SHARDS_SMALL;
	float total = 0;
	for (int i = 0; i < n; i++)
		total += SET->rewardWeights[list[i]].v;
	float pick = (float)(waveRandomDouble(info) * (double)total);
	float acc = 0;
	for (int i = 0; i < n; i++) {
		acc += SET->rewardWeights[list[i]].v;
		if (pick < acc)
			return list[i];
	}
	return list[0];
}

// ApplyReward (the host's: then its messages, 134..138)
static void applyReward(Survival* sm, int reward)
{
	SurvivalInfo* info = sm->info;
	Scene* s = sm->s;
	switch (reward) {
	case REWARD_PARTY_PIZZA: // (134)
		for (int i = 0; i < s->playerCount; i++) {
			Player* p = (Player*)s->players[i];
			if (!charIsDead(&p->c)) {
				playerSurvivalFullHeal(p);
				scenePlaySound(s, "Object_PartyPizza");
			}
		}
		info->hasLastArenaPartyPizza = true;
		info->lastArenaPartyPizza = info->arenaCount;
		return;
	case REWARD_NINJA_PIZZA: info->pendingNinjaPizza = true; return; // (135)
	case REWARD_POWER_PIZZA: info->pendingPowerPizza = true; return; // (136)
	default: break;
	}
	if (reward >= REWARD_PERK_VAMPIRE && reward <= REWARD_PERK_HEALTHIER) { // (137)
		int perk = 3 + (reward - REWARD_PERK_VAMPIRE);
		infoStampPerk(info, perk);
		if (perk == PLAYER_STATUS_ULTRA_RAD) { // (every player in the scene alive)
			info->ultraRadPlayers = 0;
			for (int i = 0; i < s->playerCount; i++) {
				const Player* p = (const Player*)s->players[i];
				if (!charIsDead(&p->c) && p->playerId >= 0 && p->playerId < 8)
					info->ultraRadPlayers |= (uint8_t)(1u << p->playerId);
			}
		}
		hudShowPerk(sm, perk); // (message 35 to all: MainHUD's perk popup)
		return;
	}
	if (reward < REWARD_BOSS_ROCKSTEADY || reward > REWARD_BOSS_SHREDDER)
		return;
	// A boss transformation: a player in the scene alive and not mutated gets it (one not picked lately first) (138)
	int list[SCENE_MAX_PLAYERS], n = 0;
	FOR_SESSION_ID(sm, id) {
		Player* p = playerOfId(sm, id);
		if (p && !charIsDead(&p->c) && !playerIsMutationApplied(p)) {
			list[n++] = id;
		} else { // (out of _pastPlayerMutationSelectedIDs)
			for (int k = 0; k < sm->pastMutationCount; k++)
				if (sm->pastMutationIds[k] == id) {
					memmove(&sm->pastMutationIds[k], &sm->pastMutationIds[k + 1], (size_t)(sm->pastMutationCount - k - 1));
					sm->pastMutationCount--;
					break;
				}
		}
	}
	if (n <= 0)
		return;
	int pick = list[waveRandomInt(info, 0, n - 1)];
	if (n > 1) {
		int list2[SCENE_MAX_PLAYERS], n2 = 0;
		for (int i = 0; i < n; i++) {
			bool past = false;
			for (int k = 0; k < sm->pastMutationCount; k++)
				past |= sm->pastMutationIds[k] == list[i];
			if (!past)
				list2[n2++] = list[i];
		}
		if (n2 > 0) {
			pick = list2[waveRandomInt(info, 0, n2 - 1)];
		} else if (sm->pastMutationCount > 0) { // (everyone had one: the last one picked is left out, the list starts over)
			int last = sm->pastMutationIds[sm->pastMutationCount - 1];
			sm->pastMutationCount = 0;
			for (int i = 0; i < n; i++)
				if (list[i] == last) {
					memmove(&list[i], &list[i + 1], (size_t)(n - i - 1) * sizeof(int));
					n--;
					break;
				}
			pick = list[waveRandomInt(info, 0, n - 1)];
		}
	}
	bool past = false;
	for (int k = 0; k < sm->pastMutationCount; k++)
		past |= sm->pastMutationIds[k] == pick;
	if (!past && sm->pastMutationCount < SCENE_MAX_PLAYERS)
		sm->pastMutationIds[sm->pastMutationCount++] = (uint8_t)pick;
	info->pendingMutationIndex = reward - REWARD_BOSS_ROCKSTEADY;
	info->pendingMutationPlayerID = pick;
}

static void startPortalVote(Survival* sm, int category)
{
	changeState(sm, category == PORTAL_CATEGORY_REWARD ? SURV_REWARD_PORTAL : SURV_DCP);
}

static void portalReset(SurvivalPortal* p, Scene* s);
static void portalOpen(SurvivalPortal* p, Scene* s, bool setOpened, bool forced);
static void portalSetState(SurvivalPortal* p, Scene* s, uint8_t st);

// GeneratePortals (then message 129, its handler)
static void generatePortals(Survival* sm, int category, bool fromCutscene)
{
	SurvivalCamBlockInfo* bi = blockInfo(sm, sm->activeCamBlock);
	shuffleInts(sm->info, bi->portals, bi->portalCount);
	for (int i = 0; i < bi->portalCount; i++) {
		SceneObject* o = levelObject(sm, bi->portals[i]);
		if (o)
			sceneSetActive(sm->s, o, false);
	}
	sm->activePortalCount = 0;
	for (int i = 0; i < 2 && i < bi->portalCount; i++) {
		SurvivalPortal* p = (SurvivalPortal*)levelObject(sm, bi->portals[i]);
		portalReset(p, sm->s);
		sm->activePortals[sm->activePortalCount++] = p;
	}
	int types[2], rewards[2];
	sm->currentRewardCount = 0;
	for (int j = 0; j < sm->activePortalCount; j++) {
		SurvivalPortal* p = sm->activePortals[j];
		if (category == PORTAL_CATEGORY_REWARD) {
			types[j] = PORTAL_REWARD;
			rewards[j] = selectReward(sm);
			if (rewards[j] == REWARD_PARTY_PIZZA && survivalIsPerkActive(sm->info, PLAYER_STATUS_HEALTHIER)) { // (IsPerkActive(10))
				bool small = false;
				for (int k = 0; k < sm->currentRewardCount; k++)
					small |= sm->currentRewards[k] == REWARD_CRYSTAL_SHARDS_SMALL;
				rewards[j] = small ? REWARD_CRYSTAL_SHARDS_MED : REWARD_CRYSTAL_SHARDS_SMALL;
			}
			sm->currentRewards[sm->currentRewardCount++] = rewards[j];
		} else {
			SurvivalPortal* other = sm->activePortals[j == 0 ? 1 : 0];
			types[j] = sm->activePortalCount == 2 && p->obj.pos.x < other->obj.pos.x ? PORTAL_RETURN_HOME : PORTAL_TRAVEL_DEEPER;
			rewards[j] = REWARD_COUNT;
		}
	}
	// (message 129: every portal off, the chosen ones reset with their type and reward)
	sm->generatedPortals = true;
	for (int i = 0; i < sm->s->objectCount; i++)
		if (sm->s->objects[i]->kind == OBJ_SURVIVAL_PORTAL)
			sceneSetActive(sm->s, sm->s->objects[i], false);
	for (int j = 0; j < sm->activePortalCount; j++) {
		SurvivalPortal* p = sm->activePortals[j];
		portalReset(p, sm->s);
		p->portalType = types[j];
		p->rewardType = rewards[j];
	}
	if (fromCutscene) {
		for (int j = 0; j < sm->activePortalCount; j++)
			portalOpen(sm->activePortals[j], sm->s, false, false);
		sm->generatedPortalsFromCutscene = true;
		sm->hud.dimensionalPortals = true;
	} else {
		startPortalVote(sm, category);
	}
}

// GetVoteWinner: the portal with the most votes (the first of them), none if they're tied or there are none
static SurvivalPortal* voteWinner(Survival* sm)
{
	int total = 0;
	for (int i = 0; i < sm->activePortalCount; i++)
		total += sm->activePortals[i]->voteCount;
	bool tied = true; // (IsVoteTied)
	for (int i = 1; i < sm->activePortalCount; i++)
		if (sm->activePortals[i]->voteCount != sm->activePortals[0]->voteCount)
			tied = false;
	if (total <= 0 || tied)
		return NULL;
	SurvivalPortal* best = NULL;
	int most = 0;
	for (int i = 0; i < sm->activePortalCount; i++)
		if (sm->activePortals[i]->voteCount > most) {
			most = sm->activePortals[i]->voteCount;
			best = sm->activePortals[i];
		}
	return best;
}

static int totalVotes(const Survival* sm)
{
	int n = 0;
	for (int i = 0; i < sm->activePortalCount; i++)
		n += sm->activePortals[i]->voteCount;
	return n;
}

static void finishRewardPortal(Survival* sm)
{
	changeState(sm, sm->info->crystalShardCount >= sm->info->crystalShardsRequired ? SURV_CRYSTAL_METER_ACQUISITION // (127)
	                                                                               : SURV_REWARD_CLOSE);            // (145)
}

static void requestReturnHome(Survival* sm) { changeState(sm, SURV_RETURN_HOME); }
static void requestTravelDeeper(Survival* sm) { changeState(sm, SURV_TRAVEL_DEEPER); }

void survivalOnWaveCleared(Survival* sm)
{
	if (survivalIsInArena(sm) && (!sm->activeCamBlockSequencer || sequencerLevelProgression(sm->activeCamBlockSequencer) >= 1))
		changeState(sm, SURV_CELEBRATION_PENDING); // (126)
}


void survivalApplyEnemyRanks(Survival* sm)
{
	if (sm->info->kidsMode)
		return;
	float w[3];
	int level = sm->info->level - 1;
	// (by CameraBlockTrigger.GetCurrentDifficulty: the solo weights, or the two-or-three players' (the co-op cap is two))
	bool solo = camBlockCurrentDifficulty(sm->s) == 1;
	const LvlFloat* lists[3] = { solo ? SET->rank1Weights : SET->rank1Weights23, solo ? SET->rank2Weights : SET->rank2Weights23,
	                             solo ? SET->rank3Weights : SET->rank3Weights23 };
	const int counts[3] = { solo ? SET->rank1WeightCount : SET->rank1WeightCount23, solo ? SET->rank2WeightCount : SET->rank2WeightCount23,
	                        solo ? SET->rank3WeightCount : SET->rank3WeightCount23 };
	for (int r = 0; r < 3; r++) {
		int i = level >= counts[r] ? counts[r] - 1 : level;
		w[r] = lists[r][i].v;
	}
	float total = w[0] + w[1] + w[2];
	Scene* s = sm->s;
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind != OBJ_ENEMY || !o->active)
			continue;
		Enemy* e = (Enemy*)o;
		if (e->rank > 0)
			continue;
		int rank = 3;
		float v = (float)waveRandomDouble(sm->info) * total;
		if (v < w[0])
			rank = 1;
		else if (v < w[0] + w[1])
			rank = 2;
		enemySetRank(e, s, rank); // (message 139)
#ifdef SURVIVAL_DEBUG
		if (getenv("SCNRANKS"))
			printf("  f%d rank %s -> %d (v %.4f)\n", gSurvivalDebugFrame, o->name ? o->name : "?", rank, v);
#endif
	}
}

// ---- SurvivalPortal ----

bool gPlayerCanVote[SCENE_MAX_PLAYERS]; // (GamePlayerInfo.CanVote, by PlayerID)

static bool inBits(uint8_t bits, int id) { return id >= 0 && id < 8 && (bits >> id & 1); }
static bool portalHasVote(const SurvivalPortal* p, int id)
{
	for (int i = 0; i < p->voteCount; i++)
		if (p->votes[i] == id)
			return true;
	return false;
}
// CanSubmitVote: not in its votes yet, and the player can vote
static bool portalCanSubmitVote(const SurvivalPortal* p, int id)
{
	return id >= 0 && id < SCENE_MAX_PLAYERS && !portalHasVote(p, id) && gPlayerCanVote[id];
}

static const AnimSet* gIconSets[SURV_ICONS_COUNT];

void survivalPortalSetIconSets(const AnimSet* sets[SURV_ICONS_COUNT])
{
	for (int i = 0; i < SURV_ICONS_COUNT; i++)
		gIconSets[i] = sets[i];
}

const AnimSet* survivalPortalIconSet(int which) { return which >= 0 && which < SURV_ICONS_COUNT ? gIconSets[which] : NULL; }

Vec3 survivalPortalSpawnPosition(const SurvivalPortal* p)
{
	return p ? (Vec3){ p->obj.pos.x, p->obj.pos.y, p->obj.pos.z + p->data->spawnHeightOffset } : (Vec3){ 0, 0, 0 };
}

static void playAnim(SurvivalPortal* p, const char* name) { animatorPlay(&p->anim, name, false, 1); }
static bool animIs(const SurvivalPortal* p, const char* name)
{
	const char* n = animatorName(&p->anim);
	return n && !strcmp(n, name);
}

void survivalPortalFlash(SurvivalPortal* p)
{
	if (animIs(p, "Activating"))
		animatorReplay(&p->anim);
	else
		playAnim(p, "Activating");
	animatorSetFrame(&p->anim, 1);
}

// SetTier: its palette (CurrentAnimationTextureID) and its overlay's animation
void survivalPortalSetTier(SurvivalPortal* p, int tier)
{
	p->tier = tier;
	if (tier == 2)
		animatorPlay(&p->overlay, "Moderate", false, 1);
	else if (tier == 3)
		animatorPlay(&p->overlay, "Hard", false, 1);
	else
		animatorStop(&p->overlay);
}

static bool portalTouching(const SurvivalPortal* p, const Player* pl)
{
	return ellipseCollide(p->obj.pos.x, p->obj.pos.y, p->data->portalReach[0], p->data->portalReach[1], pl->c.obj.pos.x,
	                      pl->c.obj.pos.y, 1.0, 1.0);
}

static void portalStateRun(SurvivalPortal* p, Scene* s, uint8_t st, int step, float dt);

static void portalSetState(SurvivalPortal* p, Scene* s, uint8_t st) // (FSM.ChangeState)
{
	portalStateRun(p, s, p->state, 3, 0);
	p->state = st;
	portalStateRun(p, s, st, 0, 0);
}

static void portalStateRun(SurvivalPortal* p, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case SURV_PORTAL_HIDDEN:
		if (step == 0)
			p->visible = false;
		else if (step == 3)
			p->visible = true;
		break;
	case SURV_PORTAL_OPENING:
	case SURV_PORTAL_FAKE_OPENING:
		if (step == 0)
			playAnim(p, "Opening");
		else if (step == 1 && p->anim.finished)
			portalSetState(p, s, st == SURV_PORTAL_OPENING ? SURV_PORTAL_OPENED : SURV_PORTAL_FAKE_OPENED);
		break;
	case SURV_PORTAL_OPENED:
		if (step == 0) {
			playAnim(p, "Idle");
			p->iconVisible = !p->icon.paused;
			p->miniIconVisible = !p->miniIcon.paused;
		} else if (step == 1) {
			if (p->anim.finished && animIs(p, "Activating"))
				playAnim(p, "Idle");
			for (int i = 0; i < s->playerCount; i++) {
				Player* pl = (Player*)s->players[i];
				int id = pl->playerId;
				if (!playerIsActivePlayerObject(pl)) // (every player's local here)
					continue;
				if (inBits(p->startedInside, id)) {
					if (!portalTouching(p, pl))
						p->startedInside &= (uint8_t)~(1u << id);
				} else if (portalCanSubmitVote(p, id) && portalTouching(p, pl)) {
					// SubmitVote
					p->votes[p->voteCount++] = (uint8_t)id;
					gPlayerCanVote[id] = false;
					playerRequestSuckedInSurvivalPortal(pl, p);
				}
			}
			scenePlaySound(s, p->data->openedSound);
		} else if (step == 3) {
			p->iconVisible = p->miniIconVisible = false;
		}
		break;
	case SURV_PORTAL_FAKE_OPENED:
		if (step == 0)
			playAnim(p, "Idle");
		break;
	case SURV_PORTAL_ACTIVATING:
		if (step == 0) {
			playAnim(p, "Activating");
			p->iconVisible = !p->icon.paused;
			p->miniIconVisible = !p->miniIcon.paused;
		} else if (step == 1) {
			if (p->anim.finished)
				portalSetState(p, s, SURV_PORTAL_ACTIVATED);
		} else if (step == 3) {
			p->iconVisible = p->miniIconVisible = false;
		}
		break;
	case SURV_PORTAL_ACTIVATED:
		if (step == 0) {
			playAnim(p, "Idle");
			p->iconVisible = !p->icon.paused;
			p->miniIconVisible = !p->miniIcon.paused;
		} else if (step == 3) {
			p->iconVisible = p->miniIconVisible = false;
		}
		break;
	case SURV_PORTAL_DEACTIVATING:
		if (step == 0) {
			if (!animIs(p, "Activating")) {
				playAnim(p, "Deactivating");
				animatorStop(&p->overlay);
			}
		} else if (step == 1 && p->anim.finished) {
			if (animIs(p, "Activating")) {
				playAnim(p, "Deactivating");
				animatorStop(&p->overlay);
			} else {
				portalSetState(p, s, SURV_PORTAL_DEACTIVATED);
			}
		}
		break;
	case SURV_PORTAL_DEACTIVATED:
		if (step == 0) {
			animatorStop(&p->icon);
			animatorStop(&p->miniIcon);
			animatorStop(&p->overlay);
			sceneSetActive(s, &p->obj, false);
		}
		break;
	case SURV_PORTAL_TRANSFORM:
		if (step == 0) {
			p->localTimer = 1;
		} else if (step == 1) {
			p->visible = fmod((double)p->localTimer, (double)gSettings.deathBlinkInterval * 2.0) < (double)gSettings.deathBlinkInterval;
			p->localTimer -= dt;
			if (p->localTimer <= 0)
				portalSetState(p, s, SURV_PORTAL_DEACTIVATING);
		}
		break;
	}
}

static void portalReset(SurvivalPortal* p, Scene* s)
{
	SceneObject* o = &p->obj;
	// (GameObject2d / AnimatedGameObject / Actor2d.Reset)
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
	animatorReset(&p->anim);
	p->visible = true;
	o->flipped = !p->data->faceRightOnStart;
	p->portalType = p->data->isSpawnPortal ? PORTAL_SPAWN : PORTAL_TYPE_COUNT; // (SurvivalSpawnPortal.Reset)
	p->rewardType = REWARD_COUNT;
	animatorReset(&p->overlay);
	animatorStop(&p->overlay);
	if (p->icon.set) // (no set until a reward's icon plays)
		animatorReset(&p->icon);
	animatorStop(&p->icon);
	if (p->miniIcon.set)
		animatorReset(&p->miniIcon);
	animatorStop(&p->miniIcon);
	p->iconAmount = -1;
	p->floatingIconStep = 0;
	p->floatingIconStepDirection = 1;
	p->floatingIconStepDuration = 0.096f;
	p->voteCount = 0;
	p->startedInside = 0;
	for (int i = 0; i < s->playerCount; i++) {
		const Player* pl = (const Player*)s->players[i];
		if (portalTouching(p, pl) && pl->playerId >= 0 && pl->playerId < 8)
			p->startedInside |= (uint8_t)(1u << pl->playerId);
	}
	p->state = SURV_PORTAL_HIDDEN; // (FSM.SetState: the constructor, no destructor)
	portalStateRun(p, s, SURV_PORTAL_HIDDEN, 0, 0);
}

static void portalResetVT(SceneObject* o, Scene* s) { portalReset((SurvivalPortal*)o, s); }

static void iconPlay(SurvivalPortal* p, Animator* a, int set, const char* anim)
{
	const AnimSet* as = survivalPortalIconSet(set);
	if (!as)
		return;
	if (a->set != as)
		animatorInit(a, as);
	animatorPlay(a, anim, false, 1);
}

static void portalOpen(SurvivalPortal* p, Scene* s, bool setOpened, bool forced)
{
	if (!forced && (p->state == SURV_PORTAL_OPENING || p->state == SURV_PORTAL_OPENED))
		return;
	animatorStop(&p->icon);
	animatorStop(&p->miniIcon);
	p->iconSet = -1;
	int r = p->rewardType;
	if (p->portalType == PORTAL_REWARD) {
		int set = r <= REWARD_CRYSTAL_SHARDS_LARGE ? SURV_ICONS_CRYSTAL : r <= REWARD_POWER_PIZZA ? SURV_ICONS_PIZZA
		        : r <= REWARD_PERK_HEALTHIER ? SURV_ICONS_PERK : r <= REWARD_BOSS_SHREDDER ? SURV_ICONS_TRANSFORMATION : -1;
		p->iconSet = set;
		const char* anim = r <= REWARD_CRYSTAL_SHARDS_LARGE ? "Crystalshard" : r == REWARD_PARTY_PIZZA ? "Partypizza"
		                 : r == REWARD_NINJA_PIZZA ? "Nppizza" : r == REWARD_POWER_PIZZA ? "Powerpizza"
		                 : r <= REWARD_PERK_HEALTHIER ? "Perk" : "Transformation";
		if (set >= 0)
			iconPlay(p, &p->icon, set, anim);
		snprintf(p->iconAnim, sizeof(p->iconAnim), "%s", anim);
		static const char* const mini[] = { "Perkvampire", "Perkbrute", "Perkallin", "Perktrickster", "Perkultrarad", "Perkchef",
		                                     "Perkrush", "Perkhealthier", "Transformationrocksteady", "Transformationbebop",
		                                     "Transformationshredder" };
		if (r >= REWARD_PERK_VAMPIRE && r <= REWARD_BOSS_SHREDDER) {
			iconPlay(p, &p->miniIcon, set, mini[r - REWARD_PERK_VAMPIRE]);
			snprintf(p->miniIconAnim, sizeof(p->miniIconAnim), "%s", mini[r - REWARD_PERK_VAMPIRE]);
		} else {
			animatorStop(&p->miniIcon);
		}
	} else if (p->portalType == PORTAL_RETURN_HOME || p->portalType == PORTAL_TRAVEL_DEEPER) {
		p->iconSet = SURV_ICONS_EXTRACT;
		iconPlay(p, &p->icon, SURV_ICONS_EXTRACT, p->portalType == PORTAL_RETURN_HOME ? "Returnhome" : "Traveldeeper");
	}
	p->iconAmount = r == REWARD_CRYSTAL_SHARDS_SMALL ? gSurvival->data->crystalShardsSmall
	              : r == REWARD_CRYSTAL_SHARDS_MED   ? gSurvival->data->crystalShardsMedium
	              : r == REWARD_CRYSTAL_SHARDS_LARGE ? gSurvival->data->crystalShardsLarge : -1;
	p->iconVisible = p->miniIconVisible = false;
	portalSetState(p, s, setOpened ? SURV_PORTAL_OPENED : SURV_PORTAL_OPENING);
}

static void portalTick(SceneObject* o, Scene* s, float dt)
{
	SurvivalPortal* p = (SurvivalPortal*)o;
	if (p->visible) {
		animatorTick(&p->overlay, dt);
		animatorTick(&p->icon, dt);
		animatorTick(&p->miniIcon, dt);
		p->floatingIconStepDuration -= dt;
		if (p->floatingIconStepDuration <= 0) {
			p->floatingIconStep += p->floatingIconStepDirection;
			if (p->floatingIconStep > 3) {
				p->floatingIconStepDirection *= -1;
				p->floatingIconStep = 3;
			} else if (p->floatingIconStep < 0) {
				p->floatingIconStepDirection *= -1;
				p->floatingIconStep = 0;
			}
			p->floatingIconStepDuration = 0.096f;
		}
	}
	animatorTick(&p->anim, dt); // (AnimatedGameObject.Tick, then Actor2d's FSM)
	portalStateRun(p, s, p->state, 1, dt);
}

static void portalVisibility(SceneObject* o, Scene* s)
{
	SurvivalPortal* p = (SurvivalPortal*)o;
	const TanmFrame* f = &p->anim.set->frames[animatorFrame(&p->anim)];
	int x = f->rectX, w = f->rectW;
	if (o->flipped && w > 0)
		x = -w - x;
	Rect r = { x + (int)o->pos.x, f->rectY + (int)(o->pos.y - o->pos.z), w, f->rectH };
	o->visibleOnScreen = rectIntersects(r, sceneScreenZone(s));
}

static const ObjectVT portalVT = {
	.reset = portalResetVT,
	.tick = portalTick,
	.updateVisibility = portalVisibility,
};

// AnimatedGameObject.AnimationMessageReceived: its SpawnFX messages (at its position)
static void portalAnimEvent(void* ctx, const Animator* a, const char* event)
{
	SurvivalPortal* p = ctx;
	fxSpawnFromMessage(p->scene, event, p->obj.pos, a, p->obj.flipped, p->obj.flipped);
}

void survivalPortalInit(SurvivalPortal* p, const LvlSurvivalPortal* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(p, 0, sizeof(*p));
	p->data = data;
	p->obj.vt = &portalVT;
	p->obj.kind = OBJ_SURVIVAL_PORTAL;
	p->obj.name = obj->name;
	p->obj.startActive = p->obj.active = obj->startActive;
	p->obj.initialPos = p->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	p->obj.initialized = true;
	animatorInit(&p->anim, set);
	p->anim.audible = &p->obj.animAudible;
	p->anim.onEvent = portalAnimEvent;
	p->anim.eventCtx = p;
	p->scene = s;
	animatorInit(&p->overlay, set); // (its overlay: the same set, AnimationSet)
	animatorStop(&p->overlay);
	p->iconAmount = -1;
	p->iconSet = -1;
	sceneAdd(s, &p->obj);
}

// ---- MainHUD's survival logic ----

static void hudResetPanels(Survival* sm);

void survivalHudInit(Survival* sm)
{
	SurvivalHud* h = &sm->hud;
	memset(h, 0, sizeof(*h));
	h->shardsIcon = (Vec3){ sm->data->hudShardsIcon[0], sm->data->hudShardsIcon[1], 0 };
	h->leftSideX = sm->data->hudLeftSideInitialX;
	h->shardsIconVisible = true;
	h->shardsIconPalette = survivalCrystalPalette(sm->info);
	h->modifierShown = MODIFIER_NONE;
	hudResetPanels(sm);
	// (the collapse's controls: their start animations, from the HUD's start)
	const AnimSet* set = gMutationSetLoader && SET->collapseAnimSet[0] ? gMutationSetLoader(SET->collapseAnimSet) : NULL;
	if (set) {
		animatorInit(&h->collapseHole, set);
		animatorSetAnim(&h->collapseHole, animFind(set, SET->collapseHoleAnim));
		animatorInit(&h->collapseOverlay, set);
		animatorSetAnim(&h->collapseOverlay, animFind(set, SET->collapseOverlayAnim));
	}
}

static void hudSpawnCrystalShardReward(Survival* sm, float x, float y, float speedX, float speedY)
{
	SurvivalHud* h = &sm->hud;
	int i = h->shardSpawnIndex;
	h->shards[i].speedX = speedX;
	h->shards[i].speedY = speedY;
	h->shards[i].x = x;
	h->shards[i].y = y;
	h->shards[i].visible = true;
	h->shards[i].palette = -1; // (AnimationTextureIDMax: the white flash)
	h->shards[i].timer = 0.15f;
	if (++h->shardSpawnIndex >= SURVIVAL_REWARD_SHARDS)
		h->shardSpawnIndex = 0;
	scenePlaySound(sm->s, "CrystalShard_PortalSpawn");
	h->crystalShardRewardActive = true;
}

static void normalizedOrZero(float* x, float* y)
{
	float len = sqrtf(*x * *x + *y * *y);
	if (len > 0) { // (Vector2.Normalize: times 1/length)
		float k = 1.0f / len;
		*x *= k;
		*y *= k;
	} else {
		*x = *y = 0;
	}
}

// UpdateCrystalShardReward: each shard turns toward the meter's icon, speeds up; one past it is in (a crystal shard)
static void hudUpdateCrystalShardReward(Survival* sm, float dt)
{
	SurvivalHud* h = &sm->hud;
	Scene* s = sm->s;
	if (h->crystalShardRewardActive) {
		h->crystalShardRewardActive = false;
		for (int i = 0; i < SURVIVAL_REWARD_SHARDS; i++) {
			if (h->shards[i].timer > 0) {
				h->shards[i].timer -= dt;
				if (h->shards[i].timer <= 0)
					h->shards[i].palette = survivalCrystalPalette(sm->info);
			}
			if (!h->shards[i].visible)
				continue;
			float tx = h->shardsIcon.x - h->shards[i].x, ty = h->shardsIcon.y - h->shards[i].y;
			normalizedOrZero(&tx, &ty);
			float speed = sqrtf(h->shards[i].speedX * h->shards[i].speedX + h->shards[i].speedY * h->shards[i].speedY) *
			              (1.0f + sm->data->hudSpawnCrystalShardSpeedIncrease);
			float vx = h->shards[i].speedX, vy = h->shards[i].speedY;
			normalizedOrZero(&vx, &vy);
			float f = sm->data->hudSpawnCrystalShardOrientationFactor, g = 1.0f - f;
			float nx = vx * g + tx * f, ny = vy * g + ty * f;
			normalizedOrZero(&nx, &ny);
			h->shards[i].speedX = nx * speed;
			h->shards[i].speedY = ny * speed;
			h->shards[i].x += h->shards[i].speedX * dt;
			h->shards[i].y += h->shards[i].speedY * dt;
#ifdef SURVIVAL_DEBUG
			if (getenv("SCNSHARDS"))
				printf("  f%d shard %d (%.4f %.4f) speed (%.4f %.4f) icon (%.1f %.1f)\n", gSurvivalDebugFrame, i, h->shards[i].x,
				       h->shards[i].y, h->shards[i].speedX, h->shards[i].speedY, h->shardsIcon.x, h->shardsIcon.y);
#endif
			if (h->shards[i].x > h->shardsIcon.x || h->shards[i].y > h->shardsIcon.y) {
				h->shards[i].visible = false;
				// (its arrival's effect: VFX, Particle or Particle2 around the icon)
				int k = sceneRandomInt(s, "MainHUD.UpdateCrystalShardReward", 0, 4);
				float spread = k == 0 ? 3.0f : k <= 2 ? 8.0f : 9.0f;
				// (ParisMath.GetRandom(Vector2, Vector2): x, then y)
				float rx = sceneRandomFloat(s, "MainHUD.UpdateCrystalShardReward", -spread, spread);
				float ry = sceneRandomFloat(s, "MainHUD.UpdateCrystalShardReward", -spread, spread);
				h->shards[i].vfxAnim = k == 0 ? 0 : k <= 2 ? 1 : 2;
				h->shards[i].vfxX = h->shardsIcon.x + rx;
				h->shards[i].vfxY = h->shardsIcon.y + ry;
				h->shards[i].vfxVisible = true;
				if (h->reviveSet) {
					animatorInit(&h->shards[i].vfx, h->reviveSet);
					animatorPlay(&h->shards[i].vfx, k == 0 ? "VFX" : k <= 2 ? "Particle" : "Particle2", false, 1);
				}
				survivalAddCrystalShards(sm, 1, true);
			} else {
				h->crystalShardRewardActive = true;
			}
		}
	}
	for (int i = 0; i < SURVIVAL_REWARD_SHARDS; i++)
		if (h->shards[i].vfxVisible && (!h->reviveSet || h->shards[i].vfx.finished))
			h->shards[i].vfxVisible = false;
}

static void hudUpdateCrystalSpin(Survival* sm, float dt);
static void hudStartCrystalSpin(Survival* sm, float x, float y)
{
	SurvivalHud* h = &sm->hud;
	float ix = sm->data->hudShardsIcon[0], iy = sm->data->hudShardsIcon[1];
	h->shardsIcon = (Vec3){ ix, iy, 0 };
	h->spinPortalX = x;
	h->spinPortalY = y;
	h->spinCenterX = ix;
	h->spinCenterY = y;
	float dx = h->spinCenterX - h->shardsIcon.x, dy = h->spinCenterY - h->shardsIcon.y;
	h->spinCircleSize = sqrtf(dx * dx + dy * dy);
	h->spinSpeed = sm->data->hudCrystalSpinSpeed;
	h->spinTime = 0;
	h->spinStartAngle = 0;
	h->spinActive = true;
	SceneObject* t = sm->data->crystalSpinTrailPool >= 0 ? sceneSpawnPooled(sm->s, sm->data->crystalSpinTrailPool, (Vec3){ 0, 0, 0 }) : NULL;
	h->spinTrail = t && t->kind == OBJ_PARTICLEFX ? (ParticleFX*)t : NULL;
	hudUpdateCrystalSpin(sm, 0);
	h->spinFlashTimer = 0;
	scenePlaySound(sm->s, "CrystalSpiral");
}

// UpdateCrystalSpin (IsCrystalSpinFinished: the icon hidden)
static void hudUpdateCrystalSpin(Survival* sm, float dt)
{
	SurvivalHud* h = &sm->hud;
	float ix = sm->data->hudShardsIcon[0];
	float dx = h->shardsIcon.x - h->spinCenterX, dy = h->shardsIcon.y - h->spinCenterY;
	if (dx * dx + dy * dy > 4) {
		if (h->spinCenterX > h->spinPortalX) {
			float t = h->spinTime / sm->data->hudCrystalSpinCenterShiftFactor;
			t = t < 0 ? 0 : t > 1 ? 1 : t;
			float k = 1 - (1 - t) * (1 - t); // (Easing.Power.EaseOut(t, 2))
			h->spinCenterX = ix - (ix - h->spinPortalX) * k;
		} else {
			h->spinCenterX = h->spinPortalX;
			h->spinCenterY = h->spinPortalY;
		}
		h->spinTime += dt;
		h->spinSpeed *= 1.0f + h->spinTime * sm->data->hudCrystalSpinSpeedIncrease;
		float a = h->spinStartAngle + h->spinTime * h->spinSpeed;
		h->shardsIcon.x = h->spinCenterX + (float)sin(a) * h->spinCircleSize;
		h->shardsIcon.y = h->spinCenterY + (float)cos(a) * h->spinCircleSize;
		h->spinCircleSize -= sm->data->hudCrystalSpinCircleShrinkSpeed * (1.0f + h->spinTime * 0.5f);
		if (h->spinTrail) // (CurrentCamera.Position + the icon's)
			particleFXSetPosition(h->spinTrail, (Vec3){ sm->s->camera->x + h->shardsIcon.x, sm->s->camera->y + h->shardsIcon.y, 0 });
	} else if (h->spinFlashTimer <= 0 && h->shardsIconVisible) {
		h->shardsIcon.x = h->spinCenterX;
		h->shardsIcon.y = h->spinCenterY;
		h->shardsIconPalette = -1; // (AnimationTextureIDMax)
		h->spinFlashTimer = 0.15f;
		if (h->spinTrail)
			particleFXStopEmitters(h->spinTrail);
	} else if (h->spinFlashTimer > 0) {
		h->spinFlashTimer -= dt;
		if (h->spinFlashTimer <= 0) {
			h->shardsIconVisible = false;
			h->spinActive = false;
		}
	}
}

static void hudResetCrystalSpin(Survival* sm)
{
	SurvivalHud* h = &sm->hud;
	h->shardsIconPalette = survivalCrystalPalette(sm->info);
	h->shardsIcon = (Vec3){ sm->data->hudShardsIcon[0], sm->data->hudShardsIcon[1], 0 };
	if (h->spinTrail)
		particleFXStopEmitters(h->spinTrail);
	h->spinTrail = NULL;
}

// ShowSurvivalPerk (message 35's popup): its time (HasActiveSurvivalPerkPopup)
static void hudShowPerk(Survival* sm, int perk)
{
	sm->hud.perkPopup = perk;
	sm->hud.perkTimer = 5; // (ShowSurvivalPerk)
	sm->hud.perkAnimateTimer = 0;
	scenePlaySound(sm->s, sm->data->perkSound);
}

// UpdateSurvivalPortalCollapse (the manager's tick: its shake offset, drawing) and IsSurvivalPortalCollapseDone: both of
// the HUD's collapse animations finished (they tick with the HUD's menu). Without their set, its length in time.
void survivalHudUpdateCollapse(Survival* sm, float dt)
{
	SurvivalHud* h = &sm->hud;
	if (!h->collapseActive)
		return;
	if (h->collapseHole.set && h->collapseOverlay.set) {
		h->collapseDone = h->collapseHole.finished && h->collapseOverlay.finished;
		return;
	}
	h->collapseTimer += dt;
	if (h->collapseTimer >= survivalCollapseDuration(sm))
		h->collapseDone = true;
}

// (a player whose hero isn't picked yet: GamePlayerInfo.SelectedCharacter 255)
static bool infoPicking(const Survival* sm, int id) { return id >= 0 && id < 32 && (sm->s->sessionPicking >> id & 1); }

// CharacterSelectionPanel.Reset (Game mode, MainHUD.Reset's): its hero not picked yet, picking it; out of lives in
// survival, game over; in the scene, ready; else waiting for its player to spawn
static void hudResetPanels(Survival* sm)
{
	for (int id = 0; id < SCENE_MAX_PLAYERS; id++)
		sm->hud.panelState[id] = !sceneSessionHas(sm->s, id) ? SURV_PANEL_PRESS_TO_JOIN
		                         : infoPicking(sm, id)     ? SURV_PANEL_SELECT_CHARACTER
		                         : infoLives(sm, id) <= 0  ? SURV_PANEL_GAME_OVER
		                         : playerOfId(sm, id)      ? SURV_PANEL_READY
		                                                   : SURV_PANEL_WAIT_FOR_SPAWN;
}

// CharacterSelectionContainer.Tick (MainHUD.Tick's first): each panel's tick (ready once its player's in the scene, game
// over once it's out of lives and HP), then GameInfo.SurvivalHighestPlayerCount = Max(it, the panels ready)
static void hudTickPanels(Survival* sm)
{
	int ready = 0;
	FOR_SESSION_ID(sm, id) {
		uint8_t* st = &sm->hud.panelState[id];
		if (*st == SURV_PANEL_PRESS_TO_JOIN) // (a player joined as it goes: StatePressToJoin's PlayerInGame)
			*st = SURV_PANEL_SELECT_CHARACTER;
		else if (*st == SURV_PANEL_SELECT_CHARACTER && !infoPicking(sm, id)) // (its hero picked)
			*st = playerOfId(sm, id) ? SURV_PANEL_READY : SURV_PANEL_WAIT_FOR_SPAWN;
		else if (*st == SURV_PANEL_WAIT_FOR_SPAWN && playerOfId(sm, id))
			*st = SURV_PANEL_READY;
		else if (*st == SURV_PANEL_READY && infoLives(sm, id) <= 0 && infoHP(sm, id) == 0)
			*st = SURV_PANEL_GAME_OVER;
	}
	for (int id = 0; id < SCENE_MAX_PLAYERS; id++) { // (a panel whose player's left the game: back to press to join)
		if (!sceneSessionHas(sm->s, id))
			sm->hud.panelState[id] = SURV_PANEL_PRESS_TO_JOIN;
		ready += sm->hud.panelState[id] == SURV_PANEL_READY;
	}
	if (ready > sm->info->highestPlayerCount)
		sm->info->highestPlayerCount = ready;
}

// CharacterSelectionContainer.EveryoneGameOver: every panel in play game over
static bool hudEveryoneGameOver(const Survival* sm)
{
	for (int id = 0; id < SCENE_MAX_PLAYERS; id++)
		if (sm->hud.panelState[id] != SURV_PANEL_PRESS_TO_JOIN && sm->hud.panelState[id] != SURV_PANEL_GAME_OVER)
			return false;
	return true;
}

// MainHUD.ShouldGameOver (survival): no player in the scene still up or with lives left, and someone in it out of lives
// with the spawner on (GamePlayerInfo.ShouldBeGameOverSurvival), or every panel game over
static bool hudShouldGameOver(Survival* sm)
{
	Scene* s = sm->s;
	if (sm->hud.calledGameOver)
		return false;
	bool flag = false;
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
#ifdef SURVIVAL_DEBUG
		if (getenv("SCNGO") && gSurvivalDebugFrame >= atoi(getenv("SCNGO")) && gSurvivalDebugFrame < atoi(getenv("SCNGO")) + 4)
			printf("  f%d go? lives %d state %d ko %d spawnerOff %d active %d\n", gSurvivalDebugFrame, p->lifeCount, p->c.state,
			       playerIsInStateKO(p), s->spawnerOff, p->c.obj.active);
#endif
		if (p->lifeCount <= 0 && !s->spawnerOff) // (GamePlayerInfo.ShouldBeGameOverSurvival)
			flag = true;
		if (!playerIsInStateKO(p) || p->lifeCount > 0)
			return false;
	}
	return hudEveryoneGameOver(sm) || flag;
}

void survivalHudTick(Survival* sm, float dt)
{
	SurvivalHud* h = &sm->hud;
	hudTickPanels(sm);
	if (hudShouldGameOver(sm)) { // (SurvivalManager.StartGameOver: message 149)
		changeState(sm, SURV_GAME_OVER_PENDING);
		h->calledGameOver = true;
	} else if (sm->info->isGameOverDone) {
		// MainHUD.OnGameOver: GameInfo.OnGameOver (the arena's end stats, no dimension), then the results (after the
		// game over ending, once the final boss was beaten). (Every tick it's done: ContextManager takes the first.)
		sm->info->currentDimension = -1;
		if (sm->host.onGameOver)
			sm->host.onGameOver(sm->host.ctx);
		if (sm->host.switchContext)
			sm->host.switchContext(sm->host.ctx, sm->info->hasDefeatedFinalBoss ? SURVIVAL_LEAVE_GAME_OVER_ENDING
			                                                                     : SURVIVAL_LEAVE_RESULTS, 1);
	}
	hudUpdateCrystalShardReward(sm, dt);
	if (h->collapseHole.set) // (its menu's controls: _hud.Tick)
		animatorTick(&h->collapseHole, dt);
	if (h->collapseOverlay.set)
		animatorTick(&h->collapseOverlay, dt);
	for (int i = 0; i < SURVIVAL_REWARD_SHARDS; i++)
		if (h->shards[i].vfxVisible && h->reviveSet)
			animatorTick(&h->shards[i].vfx, dt);
	if (h->perkTimer > 0) { // (TickSurvivalPerk)
		h->perkTimer -= dt;
		h->perkAnimateTimer += dt;
	}
}

// OnDimensionLoaded: the camera blocks' infos (the level's), the background groups' members off, the dimension's
// objects listed, every tagged one out of the scene's list; then the first wave (the host's PrepareNextWave)
static void onDimensionLoaded(Survival* sm)
{
	Scene* s = sm->s;
	sm->blockCount = 0;
	for (int i = 0; i < SET->camBlockCount && i < SURVIVAL_MAX_BLOCKS; i++) {
		const LvlSurvivalCamBlock* d = &SET->camBlocks[i];
		SurvivalCamBlockInfo* b = &sm->blocks[sm->blockCount++];
		b->camBlock = levelObject(sm, d->camBlock);
		b->spawnPointCount = d->spawnPointCount;
		for (int k = 0; k < d->spawnPointCount; k++)
			b->spawnPoints[k] = d->spawnPoints[k].index;
		b->spawnPortal = d->spawnPortal;
		b->portalCount = d->portalCount;
		for (int k = 0; k < d->portalCount; k++)
			b->portals[k] = d->portals[k].index;
		b->backgroundGroupCount = d->backgroundGroupCount;
		for (int k = 0; k < d->backgroundGroupCount; k++)
			b->backgroundGroups[k] = d->backgroundGroups[k].index;
	}
	// (each background group's members off: the groups in the scene's order, as OnDimensionLoaded goes through them)
	bool done[SURVIVAL_MAX_BLOCKS * 8] = { false };
	int doneList[SURVIVAL_MAX_BLOCKS * 8], doneCount = 0;
	for (int i = 0; i < sm->blockCount; i++)
		for (int k = 0; k < sm->blocks[i].backgroundGroupCount; k++) {
			int g = sm->blocks[i].backgroundGroups[k];
			bool seen = false;
			for (int j = 0; j < doneCount; j++)
				seen |= doneList[j] == g;
			if (!seen && doneCount < (int)(sizeof(doneList) / sizeof(doneList[0])))
				doneList[doneCount++] = g;
		}
	(void)done;
	// (in group order)
	for (int g = 0; g < sm->groups->groupCount; g++) {
		bool bg = false;
		for (int j = 0; j < doneCount; j++)
			bg |= doneList[j] == g;
		if (!bg)
			continue;
		bool off = false;
		groupForEach(sm, g, setMemberActive, &off);
	}
	// PopulateDimensionGameObjects: the scene's list now (not pooled)
	sm->dimensionObjectCount = 0;
	for (int i = 0; i < s->objectCount && sm->dimensionObjectCount < SURVIVAL_MAX_OBJECTS; i++)
		if (!s->objects[i]->pooled)
			sm->dimensionObjects[sm->dimensionObjectCount++] = s->objects[i];
	orderDimensionObjects(sm);
	// (Scene2d.UntaggedObjects: in no group, as SwitchToScene's RepopulateGroupInfo found them)
	for (int i = 0; i < sm->dimensionObjectCount; i++)
		sm->untagged[i] = true;
	for (int g = 0; g < sm->groups->groupCount; g++) {
		const LvlGroup* gr = &sm->groups->groups[g];
		for (int k = 0; k < gr->memberCount; k++) {
			SceneObject* o = levelObject(sm, sm->groups->members[gr->firstMember + k]);
			int d = o ? dimensionIndex(sm, o) : -1;
			if (d >= 0)
				sm->untagged[d] = false;
		}
	}
	cleanupBeforeArena(sm);
	sm->recentBackgroundCount = 0;
	sm->chanceBossBattle = SET->bossBattleStartingChance - SET->bossBattleCumulativeChance;
	sm->wavesAvailableCount = 0;
	sm->isNewDimension = true;
	sm->info->manuallyTriggerCameraBlocks = true;
	prepareNextWave(sm, sm->info->hasLastPortalTier ? sm->info->lastPortalTier : 0);
	// SurvivalInfo.ToggleHUD(true)
	hudSetCrystalShardsCount(sm, sm->info->crystalShardCount, sm->info->crystalShardsRequired);
	sm->hud.showShards = !DIM(sm)->hasFinalBoss;
	sm->hud.showPerk = true;
	sm->hud.perkVisible = false; // (HidePerk)
}

// SurvivalInfo.OnSpawnedIn: a pending boss transformation on its player (LoadMutation, ActivateMutation with its morph)
static void infoOnSpawnedIn(Survival* sm)
{
	SurvivalInfo* info = sm->info;
	if (info->pendingMutationPlayerID != 255 && info->pendingMutationIndex < 3) {
		Player* p = playerOfId(sm, info->pendingMutationPlayerID);
		if (p && !charIsDead(&p->c)) {
			playerApplyMutation(p, info->pendingMutationIndex);
			info->spawningMutationPlayerID = info->pendingMutationPlayerID;
		}
		info->pendingMutationPlayerID = info->pendingMutationIndex = 255;
	}
}

static void hudSetPerk(Survival* sm, int perk, float ratio, float prevRatio)
{
	sm->hud.perkVisible = true;
	sm->hud.perk = perk;
	sm->hud.perkRatioFrom = prevRatio;
	sm->hud.perkRatio = ratio;
}

// SurvivalInfo.StartStrongWinds / StartStrongWindsIntro: their particles at the camera's center (X, its height as Y,
// the center's Y as Z), turned to blow the wind's way, emitting
static struct ParticleFX* startStrongWindsFX(Survival* sm, int pool, bool blowingRight)
{
	Scene* s = sm->s;
	float cx = s->camera->x + CAMERA_FRAME_W / 2.0f, cy = s->camera->y + CAMERA_FRAME_H / 2.0f;
	SceneObject* o = pool >= 0 ? sceneSpawnPooled(s, pool, (Vec3){ cx, (float)CAMERA_FRAME_H, cy }) : NULL;
	ParticleFX* fx = o && o->kind == OBJ_PARTICLEFX ? (ParticleFX*)o : NULL;
	if (fx) {
		particleFXSetAngleOffset(fx, (AnglePair){ blowingRight ? (float)SURVIVAL_PI : 0.0f, 0 });
		particleFXStartEmitters(fx);
	}
	return fx;
}

// SurvivalInfo.OnArenaStart: pending pizzas, the perks still running, the healthier perk's heal
static void infoOnArenaStart(Survival* sm)
{
	SurvivalInfo* info = sm->info;
	Scene* s = sm->s;
#ifdef SURVIVAL_DEBUG
	if (getenv("SCNPERK"))
		for (int i = 3; i <= 10; i++)
			printf("  f%d arena start: perk %d stamp %d at %d active %d players %d dead %d mut %d hp %d\n", gSurvivalDebugFrame, i,
			       info->hasPerkStamp[i - 3], info->perkStamp[i - 3], survivalIsPerkActive(info, i), s->playerCount,
			       s->playerCount ? charIsDead(&((Player*)s->players[0])->c) : -1,
			       s->playerCount ? playerIsMutationApplied((Player*)s->players[0]) : -1, s->playerCount ? ((Player*)s->players[0])->c.hp : -1);
#endif
	info->canComboPointsExpire = true;
	if (info->pendingNinjaPizza) {
		for (int i = 0; i < s->playerCount; i++)
			if (!charIsDead(&((Player*)s->players[i])->c))
				playerAddStatusEffect((Player*)s->players[i], PLAYER_STATUS_INFINITE_NINJA_POWER, true, SET->infiniteNinjaPowerDuration);
		scenePlaySound(s, "Object_NinpoPizza");
		info->pendingNinjaPizza = false;
	}
	if (info->pendingPowerPizza) {
		for (int i = 0; i < s->playerCount; i++)
			if (!charIsDead(&((Player*)s->players[i])->c))
				playerAddStatusEffect((Player*)s->players[i], PLAYER_STATUS_WHIRLWIND, true, SET->whirlwindDuration);
		scenePlaySound(s, "Object_PowerPizza");
		info->pendingPowerPizza = false;
	}
	for (int i = 3; i <= 10; i++) {
		if (!info->hasPerkStamp[i - 3])
			continue;
		if (survivalIsPerkActive(info, i)) {
			for (int k = 0; k < s->playerCount; k++) {
				Player* p = (Player*)s->players[k];
				if ((i != 7 || ultraRadHas(info, p->playerId)) && !charIsDead(&p->c) && !playerIsMutationApplied(p))
					playerStartPerk(p, i);
			}
			if (i == 7 && !isUltraRadActive(sm)) {
				info->hasPerkStamp[i - 3] = false;
				continue;
			}
			float d = (float)perkDuration(sm, i);
			if (d > 0) {
				float ratio = 1.0f - (float)(info->arenaCount - info->perkStamp[i - 3]) / d;
				hudSetPerk(sm, i, ratio, info->previousPerkRatio);
				info->previousPerkRatio = ratio;
			}
		} else {
			info->hasPerkStamp[i - 3] = false;
		}
	}
	bool played = false;
	for (int k = 0; k < s->playerCount; k++) {
		Player* p = (Player*)s->players[k];
		if (playerHasStatusEffect(p, PLAYER_STATUS_HEALTHIER)) {
			playerHeal(p, SET->healthierHPGain);
			playerSpawnHealFX(p);
			if (!played) {
				scenePlaySound(s, "Object_Pizza");
				played = true;
			}
		}
	}
}

// SurvivalInfo.OnArenaStop
static void infoOnArenaStop(Survival* sm)
{
	SurvivalInfo* info = sm->info;
	Scene* s = sm->s;
	info->ultraRadPlayers = 0;
	for (int k = 0; k < s->playerCount; k++) {
		Player* p = (Player*)s->players[k];
		if (playerHasStatusEffect(p, PLAYER_STATUS_ULTRA_RAD) && p->playerId >= 0 && p->playerId < 8)
			info->ultraRadPlayers |= (uint8_t)(1u << p->playerId);
		for (int i = 3; i <= 10; i++)
			playerStopPerk(p, i);
	}
	infoSetActiveModifier(info, sm, MODIFIER_NONE);
	info->canComboPointsExpire = false;
}

// SurvivalInfo.OnCelebration: the brute perk's last arena heals; whether the current perk is done
static bool infoOnCelebration(Survival* sm)
{
	SurvivalInfo* info = sm->info;
	Scene* s = sm->s;
	if (info->hasPerkStamp[5 - 3] && info->arenaCount - info->perkStamp[5 - 3] == perkDuration(sm, 5) - 1)
		for (int k = 0; k < s->playerCount; k++) {
			Player* p = (Player*)s->players[k];
			if (!charIsDead(&p->c)) {
				playerHeal(p, p->c.maxHP);
				playerSpawnHealFX(p);
				playerStartReviveFlashFX(p);
			}
		}
	bool result = false;
	for (int i = 3; i <= 10; i++) {
		bool ultra = i != 7 || isUltraRadActive(sm);
		if (info->hasPerkStamp[i - 3] && survivalIsPerkActive(info, i) && ultra) {
			float d = (float)perkDuration(sm, i), ratio = 0;
			if (d > 0) {
				ratio = 1.0f - (float)(info->arenaCount + 1 - info->perkStamp[i - 3]) / d;
				hudSetPerk(sm, i, ratio, info->previousPerkRatio);
				info->previousPerkRatio = ratio;
			}
			result = ratio <= 0;
		}
	}
	return result;
}

// ---- The states ----

static void stateSyncing(Survival* sm, int step)
{
	if (step == 1) {
		onDimensionLoaded(sm);
	} else if (step == 3) {
		if (sm->nextState != SURV_NEW_DIMENSION_INTRO && sm->nextState != SURV_PENDING)
			contextFadeIn(0.5f);
		sm->needsToStartFadedOut = false;
	}
}

static void stateNewDimensionIntro(Survival* sm, int step, float dt)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		sm->timer = SET->newDimensionWaitDuration;
		contextFadeIn(SET->newDimensionWaitDuration);
		sm->needsToStartFadedOut = false;
		sm->hud.inSurvivalFade = true;
	} else if (step == 1) {
		float before = sm->timer;
		sm->timer -= dt;
		if (sm->timer <= 0) {
			if (sm->isNewDimension) {
				sm->hud.dimensionMessage = true;
				sm->hud.dimensionNameFadeIn = true;
				sm->hud.inSurvivalFade = false;
				sm->timer = SET->newDimensionDisplayDuration;
				sm->isNewDimension = false;
			} else {
				changeState(sm, SURV_PENDING);
			}
		}
		if (!sm->isNewDimension && before > 0.5f && sm->timer <= 0.5f)
			sm->hud.dimensionNameFadeIn = false;
	} else if (step == 3) {
		sm->hud.dimensionMessage = false;
		sm->hud.inSurvivalFade = false;
		sm->isNewDimension = false;
	}
}

static void statePending(Survival* sm, int step, float dt)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		sm->playAltTrack = !sm->playAltTrack;
		if (sm->previousState != SURV_NEW_DIMENSION_INTRO) {
			contextFadeIn(SET->arenaPendingDuration);
			sm->needsToStartFadedOut = false;
			sm->hud.inSurvivalFade = true;
			const LvlSurvivalDimension* d = DIM(sm);
			if (d->musicAlt[0] && sm->playAltTrack) {
				if (sm->host.playMusic)
					sm->host.playMusic(sm->host.ctx, d->musicAlt, d->musicAltIntro);
			} else if (sm->host.playMusic) {
				sm->host.playMusic(sm->host.ctx, d->music, d->musicIntro);
			}
		} else {
			sm->playAltTrack = false;
		}
		if (gContextFade.state == FADER_FADING_OUT || gContextFade.state == FADER_FADED_OUT)
			sm->hud.inSurvivalFade = true;
		sm->timer = SET->arenaPendingDuration;
	} else if (step == 1) {
		sm->timer -= dt;
		if (sm->timer <= 0)
			changeState(sm, SURV_SPAWN_IN);
	} else if (step == 3) {
		sm->hud.inSurvivalFade = false;
	}
}

static void stateSpawnIn(Survival* sm, int step, float dt)
{
	Scene* s = sm->s;
	if (step == 0) {
		s->spawnerOff = true;
		if (sm->activeSpawnPortal) {
			sceneSetActive(s, &sm->activeSpawnPortal->obj, true);
			portalReset(sm->activeSpawnPortal, s);
			sm->activeSpawnPortal->tier = portalTierFromReward(sm, sm->info->lastReward);
			survivalPortalSetTier(sm->activeSpawnPortal, sm->activeSpawnPortal->tier);
			portalOpen(sm->activeSpawnPortal, s, false, false);
		}
		sm->spawnPortalTimer = 0;
		sm->spawnInEndedCutscene = false;
		sm->generatedPortals = sm->generatedPortalsFromCutscene = false;
	} else if (step == 1) {
		SurvivalPortal* sp = sm->activeSpawnPortal;
		if (!sp || !sm->activeCamBlock)
			return;
		if (sp->state == SURV_PORTAL_OPENED && sm->spawnPortalTimer == 0) {
			if (sm->activeCamBlockSequencer)
				sceneSetActive(s, sm->activeCamBlockSequencer, true);
			else
				camBlockTrigger(sm->activeCamBlock, s);
			sm->activeCamBlock->managedManually = true;
			camBlockForceStartIntroWave(sm->activeCamBlock, s);
			sm->spawnPortalTimer = SET->spawnPortalOpenDuration;
		} else if (sm->spawnPortalTimer > 0) {
			sm->spawnPortalTimer -= dt;
			if (sm->spawnPortalTimer <= 0)
				portalSetState(sp, s, SURV_PORTAL_DEACTIVATING); // (Deactivate)
		} else {
			if ((sp->state != SURV_PORTAL_DEACTIVATED && sp->obj.active) || !cutscenePlayerIsDone(sm->spawnIntroCutscenePlayer))
				return;
			if (!sm->spawnInEndedCutscene) {
				infoOnSpawnedIn(sm);
				enableForegroundFadeIn(sm);
				sm->spawnInEndedCutscene = true;
				return;
			}
			Player* p = sm->info->spawningMutationPlayerID != 255 ? playerOfId(sm, sm->info->spawningMutationPlayerID) : NULL;
			updateForegroundFadeIn(sm, dt);
			if (!p || (playerIsMutationApplied(p) && !playerIsMutationMorphDelayActive(p)))
				changeState(sm, sm->activeCamBlock->data->hasSurvivalBoss ? SURV_ARENA : SURV_PRE_ARENA);
		}
	} else if (step == 3) {
		sm->info->spawningMutationPlayerID = 255;
		enableForegroundFadeIn(sm);
	}
}

static void statePreArena(Survival* sm, int step, float dt)
{
	if (step == 0) {
		sm->s->spawnerOff = false;
		enableForegroundFadeIn(sm);
		sm->timer = 0;
		sm->generatedPortals = sm->generatedPortalsFromCutscene = false;
	} else if (step == 1) {
		updateForegroundFadeIn(sm, dt);
		sm->timer += dt;
		if (sm->timer >= SET->preArenaDuration)
			changeState(sm, SURV_ARENA);
	}
}

static void stateArena(Survival* sm, int step, float dt)
{
	Scene* s = sm->s;
	SurvivalInfo* info = sm->info;
	if (step == 0) {
		s->spawnerOff = false;
		enableForegroundFadeIn(sm);
		if (sm->activeCamBlock)
			sm->activeCamBlock->managedManually = false;
		sm->timer = 0;
		info->arenaCount++;
		if (sm->previousState == SURV_PRE_ARENA) {
			sm->timer = 1;
			sm->hud.goMessage = true;
		}
		sm->hud.modifierShown = info->activeModifier;
		infoOnArenaStart(sm);
		if (info->activeModifier == MODIFIER_MISSILE_ATTACKS) {
			sm->missileAttackTimer = SET->missileAttackInitialCooldown;
		} else if (info->activeModifier == MODIFIER_STRONG_WINDS) {
			sm->strongWindDirection = info->crystalShardCount % 2 == 0 ? 1.0f : -1.0f;
			sm->strongWindSpeed = 0;
			sm->strongWindCooldownTimer = SET->strongWindInitialCooldown;
			sm->strongWindDurationTimer = 0;
			sm->strongWindIntroTimer = 0;
		}
		sm->generatedPortals = sm->generatedPortalsFromCutscene = false;
	} else if (step == 1) {
		updateForegroundFadeIn(sm, dt);
		if (sm->activeCamBlock)
			sm->activeCamBlock->managedManually = false;
		if (sm->timer > 0) {
			sm->timer -= dt;
			if (sm->timer <= 0)
				sm->hud.goMessage = false;
		}
		if (info->activeModifier == MODIFIER_MISSILE_ATTACKS) {
			sm->missileAttackTimer -= dt;
			if (sm->missileAttackTimer <= 0) {
				sm->missileSpawnCount = sceneRandomInt(s, "SurvivalManager.StateArena", (int)SET->missileAttackCount.min,
				                                       (int)SET->missileAttackCount.max); // (Range.GetRandomInt)
				sm->missileSpawnTimer = 0;
				sm->missileAttackTimer = SET->missileAttackCooldown;
			}
			if (sm->missileSpawnCount > 0) {
				sm->missileSpawnTimer -= dt;
				if (sm->missileSpawnTimer <= 0) {
					sm->missileSpawnCount--;
					float cx = s->camera->x + CAMERA_FRAME_W / 2.0f, cy = s->camera->y + CAMERA_FRAME_H / 2.0f;
					projectileSpawn(s, NULL, attackAt(s->attacks, SET->missileAttack), (Vec3){ cx, cy, 999 }, (Vec3){ 0, 0, 1 });
					sm->missileSpawnTimer += SET->missileAttackSpawnDelay;
				}
			}
		} else if (info->activeModifier == MODIFIER_STRONG_WINDS) {
			if (sm->strongWindCooldownTimer > 0) {
				sm->strongWindCooldownTimer -= dt;
				if (sm->strongWindCooldownTimer <= 0) {
					sm->strongWindDurationTimer = SET->strongWindDuration;
					sm->strongWindSpeed = 0;
					sm->strongWindDirection *= -1;
					sm->fxStrongWindsIntro = startStrongWindsFX(sm, SET->strongWindsIntroFXPool, sm->strongWindDirection > 0);
					scenePlaySound(s, "StrongWind"); // (StartStrongWindsIntro)
					sm->strongWindIntroTimer = SET->strongWindIntroDuration;
				}
			} else {
				sm->strongWindDurationTimer -= dt;
				if (sm->strongWindDurationTimer <= 0) {
					sm->strongWindSpeed = 0;
					sm->strongWindCooldownTimer = SET->strongWindCooldown;
					// StopStrongWinds
					if (sm->fxStrongWinds)
						particleFXStopEmitters(sm->fxStrongWinds);
					sm->fxStrongWinds = NULL;
					if (sm->fxStrongWindsIntro)
						particleFXStopEmitters(sm->fxStrongWindsIntro);
					sm->fxStrongWindsIntro = NULL;
				} else {
					float sp = sm->strongWindSpeed + SET->strongWindAcceleration * dt;
					sm->strongWindSpeed = sp < SET->strongWindSpeed ? sp : SET->strongWindSpeed;
					for (int i = 0; i < s->objectCount; i++) {
						SceneObject* o = s->objects[i];
						if (o->kind == OBJ_PLAYER || o->kind == OBJ_ENEMY || o->kind == OBJ_BREAKABLE) // (its Characters)
							((Character*)o)->passiveSpeed = (Vec3){ sm->strongWindDirection * sm->strongWindSpeed, 0, 0 };
					}
				}
			}
			if (sm->strongWindIntroTimer > 0) {
				sm->strongWindIntroTimer -= dt;
				if (sm->strongWindIntroTimer <= 0) // (StartStrongWinds)
					sm->fxStrongWinds = startStrongWindsFX(sm, SET->strongWindsFXPool, sm->strongWindDirection > 0);
			}
		}
	} else if (step == 3) {
		infoOnArenaStop(sm);
		sm->hud.goMessage = false;
		sm->hud.modifierShown = MODIFIER_NONE;
	}
}

static void stateCelebrationPending(Survival* sm, int step, float dt)
{
	if (step == 0) {
		sm->s->spawnerOff = false;
		enableForegroundFadeIn(sm);
		sm->timer = sm->generatedPortalsFromCutscene ? 0.2f : SET->pendingCelebrationDuration;
	} else if (step == 1) {
		updateForegroundFadeIn(sm, dt);
		if (sm->timer > 0) {
			sm->timer -= dt;
			if (sm->timer <= 0)
				changeState(sm, SURV_CELEBRATION);
		}
	}
}

static void stateCelebration(Survival* sm, int step, float dt)
{
	Scene* s = sm->s;
	if (step == 0) {
		s->spawnerOff = false;
		sceneBroadcast(s, NULL, MSG_LEVEL_COMPLETE, NULL); // (74)
		// (MainHUD on 74: the level completed (no pausing), the completion music, once)
		sm->hud.levelCompleted = true;
		if (gAudioHooks && gAudioHooks->playMusic)
			gAudioHooks->playMusic(gSettings.completionMusic, "", false, false, 1);
		sm->timer = 3;
		sm->hud.awesomeMessage = true;
		if (!sm->generatedPortalsFromCutscene)
			sm->activePortalCount = 0;
		sm->isCurrentPerkDone = infoOnCelebration(sm);
		cleanupAfterArena(sm);
		if (DIM(sm)->hasFinalBoss) {
			sm->info->hasDefeatedFinalBoss = true;
			FOR_SESSION_ID(sm, id) { // (every player: SetupCrystalTracker, AddSurvivalCrystals)
				playerAddSurvivalCrystal(id, 5);
				if (infoLives(sm, id) <= 0) { // (IsLocalPlayer: each 3DS's own here)
					infoRevive(sm, id);
					playReviveVFXOnPlayerHUD(sm, id);
				}
			}
		}
		// (GameInfo.OnEndSurvivalArena: leaderboard scores)
	} else if (step == 1) {
		for (int i = 0; i < s->playerCount; i++) {
			Player* p = (Player*)s->players[i];
			if (p->c.obj.active && playerIsInStateKO_BNO(p))
				playerReviveReaction(p, true); // (message 71)
		}
		if (!(sm->timer > 0))
			return;
		sm->timer -= dt;
		if (sm->isCurrentPerkDone && sm->timer < 2) {
			sm->hud.perkRatio = 0; // (UnsetPerk)
			sm->hud.perkVisible = false;
			sm->isCurrentPerkDone = false;
		}
		if (sm->timer <= 0) {
			int category = DIM(sm)->hasFinalBoss ? PORTAL_CATEGORY_DIMENSION : PORTAL_CATEGORY_REWARD;
			if (!sm->generatedPortals)
				generatePortals(sm, category, false);
			else
				startPortalVote(sm, category); // (130)
		}
	} else if (step == 3) {
		for (int i = 0; i < s->playerCount; i++) {
			Player* p = (Player*)s->players[i];
			if (p->c.obj.active)
				p->finishCelebration = true;
		}
		sm->hud.awesomeMessage = false;
		sm->hud.levelCompleted = false; // (FinishLevelComplete)
		if (sm->isCurrentPerkDone) {
			sm->hud.perkRatio = 0;
			sm->hud.perkVisible = false;
		}
	}
}

static void stateRewardPortal(Survival* sm, int step, float dt)
{
	Scene* s = sm->s;
	if (step == 0) {
		s->spawnerOff = false;
		sm->activeSpawnPortal = NULL;
		bool out = false;
		for (int i = 0; i < s->playerCount; i++) {
			Player* p = (Player*)s->players[i];
			if (playerIsInStateKO(p) && p->lifeCount <= 0)
				out = true;
		}
		if (out) {
			SurvivalCamBlockInfo* bi = blockInfo(sm, sm->activeCamBlock);
			if (bi) {
				sm->activeSpawnPortal = (SurvivalPortal*)levelObject(sm, bi->spawnPortal);
				if (sm->activeSpawnPortal) {
					sceneSetActive(s, &sm->activeSpawnPortal->obj, true);
					portalReset(sm->activeSpawnPortal, s);
					survivalPortalSetTier(sm->activeSpawnPortal, portalTierFromReward(sm, sm->info->lastReward));
					portalSetState(sm->activeSpawnPortal, s, SURV_PORTAL_FAKE_OPENING); // (FakeOpen)
				}
			}
		}
		for (int i = 0; i < sm->activePortalCount; i++) {
			SurvivalPortal* p = sm->activePortals[i];
			survivalPortalSetTier(p, portalTierFromReward(sm, p->rewardType));
			if (!sm->generatedPortalsFromCutscene)
				portalOpen(p, s, false, false);
		}
		// (every Boss in the scene: its gauge hidden, message 80 GaugeHide; the HUD's bar for it gone)
		for (int i = 0; i < s->objectCount; i++)
			if (s->objects[i]->kind == OBJ_ENEMY && enemyIsBoss((Enemy*)s->objects[i]))
				enemyBossHideHUDGauge((Enemy*)s->objects[i]);
		// (more than one player who can vote: a vote timer)
		sm->isMultiplayerVote = consideredToVote(sm) > 1;
		sm->timer = sm->isMultiplayerVote ? SET->portalMaxDuration : 0;
		if (sm->timer > 0) {
			hudToggleVoteTimer(sm, true);
			hudSetVoteTimer(sm, sm->timer, sm->timer / SET->portalMaxDuration);
		}
		sm->winningPortal = NULL;
	} else if (step == 1) {
		FOR_SESSION_ID(sm, id)
			gPlayerCanVote[id] = infoHP(sm, id) > 0; // (GamePlayerInfo.CanVote = HP > 0)
		if (sm->activeSpawnPortal) {
			for (int i = 0; i < s->playerCount; i++) {
				Player* p = (Player*)s->players[i];
				if (playerIsInStateKO(p) && p->lifeCount <= 0 && p->isKOAtRest && !playerIsSurvivalGameOverActive(p))
					playerStartSurvivalGameOver(p);
			}
			bool all = true;
			Vec3 at = survivalPortalSpawnPosition(sm->activeSpawnPortal);
			at.z -= 16;
			for (int i = 0; i < s->playerCount; i++)
				if (playerUpdateSurvivalGameOver((Player*)s->players[i], dt, sm->activeSpawnPortal, at))
					all = false;
			if (all) {
				for (int i = 0; i < s->playerCount; i++)
					if (playerIsSurvivalGameOverActive((Player*)s->players[i]))
						playerStopSurvivalGameOver((Player*)s->players[i]);
				portalSetState(sm->activeSpawnPortal, s, SURV_PORTAL_DEACTIVATING);
				sm->activeSpawnPortal = NULL;
			}
		}
		if (sm->timer > 0) {
			sm->timer -= dt;
			hudSetVoteTimer(sm, sm->timer, sm->timer / SET->portalMaxDuration);
		}
		int considered = consideredToVote(sm);
		if (!sm->isMultiplayerVote && considered > 1) {
			sm->isMultiplayerVote = true;
			sm->timer = SET->portalMaxDuration;
			hudToggleVoteTimer(sm, true);
		} else if (sm->isMultiplayerVote && considered <= 1) {
			sm->isMultiplayerVote = false;
			sm->timer = 0;
			hudToggleVoteTimer(sm, false);
		}
		int alive = 0;
		for (int i = 0; i < s->playerCount; i++)
			alive += !charIsDead(&((Player*)s->players[i])->c);
		if (((alive > 0 && totalVotes(sm) >= alive) || (sm->timer <= 0 && sm->isMultiplayerVote)) && !sm->winningPortal) {
			sm->winningPortal = voteWinner(sm);
			if (!sm->winningPortal)
				sm->winningPortal = sm->activePortals[sceneRandomInt(s, "SurvivalManager.StateRewardPortal", 0, sm->activePortalCount - 1)];
			changeState(sm, SURV_REWARD_SELECTION); // (132, Reward)
		}
	} else if (step == 3) {
		memset(gPlayerCanVote, 0, sizeof(gPlayerCanVote));
		if (sm->activeSpawnPortal)
			portalSetState(sm->activeSpawnPortal, s, SURV_PORTAL_DEACTIVATING);
		sm->activeSpawnPortal = NULL;
		// (every pickup: crystal shards picked up at once, the others gone)
		for (int i = s->objectCount - 1; i >= 0; i--) {
			SceneObject* o = i < s->objectCount ? s->objects[i] : NULL;
			if (!o || o->kind != OBJ_PICKUP || !o->active)
				continue;
			if (pickupIsCrystalShard((Pickup*)o))
				pickupForcePickup((Pickup*)o, s);
			else
				pickupDespawn((Pickup*)o, s);
		}
		sm->activeChefPickups = 0;
	}
}

static void stateRewardSelection(Survival* sm, int step, float dt)
{
	Scene* s = sm->s;
	if (step == 0) {
		s->spawnerOff = true;
		sm->info->lastReward = sm->winningPortal ? sm->winningPortal->rewardType : REWARD_COUNT;
		for (int i = 0; i < s->playerCount; i++)
			playerRequestSuckedInSurvivalPortal((Player*)s->players[i], sm->winningPortal);
		for (int i = 0; i < s->objectCount; i++) {
			SceneObject* o = s->objects[i];
			if (o->kind == OBJ_SURVIVAL_PORTAL && o->active && (SurvivalPortal*)o != sm->winningPortal)
				portalSetState((SurvivalPortal*)o, s, SURV_PORTAL_DEACTIVATING);
		}
		sm->activePortalCount = 0;
		sm->nextWave = -1;
	} else if (step == 1) {
		if (sm->hud.voteTimerVisible) {
			sm->timer -= dt;
			hudSetVoteTimer(sm, sm->timer, sm->timer / SET->portalMaxDuration);
		}
		for (int i = 0; i < s->objectCount; i++) {
			SceneObject* o = s->objects[i];
			if (o->kind == OBJ_SURVIVAL_PORTAL && o->active && (SurvivalPortal*)o != sm->winningPortal &&
			    ((SurvivalPortal*)o)->state != SURV_PORTAL_DEACTIVATED)
				return;
		}
		changeState(sm, sm->state == SURV_REWARD_SELECTION ? SURV_REWARD_MOVE : SURV_DCP_MOVE);
	} else if (step == 3) {
		hudToggleVoteTimer(sm, false);
	}
}

// Vector3.EaseTo / EaseInTo / EaseOutTo (the settings' easing)
// Vector3.EaseTo / EaseInTo / EaseOutTo (each axis on its own; the step as given, past 1 on the last frame)
static Vec3 easeVec(Vec3 a, Vec3 b, float t, int direction, int type)
{
	return (Vec3){ cutsceneEase(a.x, b.x, (double)t, type, direction), cutsceneEase(a.y, b.y, (double)t, type, direction),
	               cutsceneEase(a.z, b.z, (double)t, type, direction) };
}

static void stateRewardMove(Survival* sm, int step, float dt)
{
	Scene* s = sm->s;
	if (step == 0) {
		s->spawnerOff = true;
		sm->rewardPortalMoveDestination = (Vec3){ s->camera->x + CAMERA_FRAME_W / 2.0f, sm->winningPortal->obj.pos.y,
		                                          sm->winningPortal->obj.pos.z };
		sm->rewardPortalMoveOrigin = sm->winningPortal->obj.pos;
		sm->timer = 0;
	} else if (step == 1) {
		sm->timer += dt;
		float k = sm->timer / SET->rewardPortalMoveDuration;
		k = k < 0 ? 0 : k > 1 ? 1 : k;
		setPlayfieldTint(sm, k);
		setForegroundAlpha(sm, 1 - k, true);
		sm->winningPortal->obj.pos = easeVec(sm->rewardPortalMoveOrigin, sm->rewardPortalMoveDestination,
		                                     sm->timer / SET->rewardPortalMoveDuration, SET->rewardPortalMoveEaseDirection,
		                                     SET->rewardPortalMoveEaseType);
		if (!(sm->timer >= SET->rewardPortalMoveDuration))
			return;
		if (sm->state == SURV_DCP_MOVE) {
			changeState(sm, SURV_DCP_CLOSE); // (147)
			return;
		}
		int r = sm->winningPortal->rewardType;
		if (r <= REWARD_CRYSTAL_SHARDS_LARGE)
			changeState(sm, SURV_REWARD_CRYSTAL_SHARDS);
		else if (r >= REWARD_PERK_VAMPIRE && r <= REWARD_PERK_HEALTHIER)
			changeState(sm, SURV_REWARD_PERK);
		else {
			applyReward(sm, r);
			if (sm->info->kidsMode)
				changeState(sm, SURV_REWARD_CRYSTAL_SHARDS);
			else
				finishRewardPortal(sm);
		}
	} else if (step == 3) {
		sm->winningPortal->obj.pos = sm->rewardPortalMoveDestination;
		resetPlayfieldTint(sm);
	}
}

static void stateRewardPerk(Survival* sm, int step, float dt)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		applyReward(sm, sm->winningPortal ? sm->winningPortal->rewardType : REWARD_COUNT);
		sm->timer = 0.5f;
		if (sm->winningPortal) {
			sm->winningPortalPerkStartingY = sm->winningPortal->obj.pos.y;
			sm->winningPortalPerkRepositionY = 190.0f - sm->winningPortal->obj.pos.y;
			sm->winningPortalPerkRepositionTimer = 0;
		}
		setPlayfieldTint(sm, 1);
		hideForeground(sm);
	} else if (step == 1) {
		if (sm->winningPortal) {
			sm->winningPortalPerkRepositionTimer += dt;
			float k = sm->winningPortalPerkRepositionTimer / 0.5f;
			k = k < 0 ? 0 : k > 1 ? 1 : k;
			sm->winningPortal->obj.pos.y = sm->winningPortalPerkStartingY + sm->winningPortalPerkRepositionY *
			                                                                    cutsceneEase(0, 1, (double)k, EASE_SINE, EASE_IN_OUT);
		}
		if (!(sm->timer > 0) || sm->hud.perkTimer > 0)
			return;
		sm->timer -= dt;
		if (sm->timer <= 0) {
			if (sm->info->kidsMode)
				changeState(sm, SURV_REWARD_CRYSTAL_SHARDS);
			else
				finishRewardPortal(sm);
		}
	} else if (step == 3) {
		resetPlayfieldTint(sm);
	}
}

static void hudSpawnCrystalShardReward(Survival* sm, float x, float y, float speedX, float speedY);

static void stateRewardCrystalShards(Survival* sm, int step, float dt)
{
	Scene* s = sm->s;
	if (step == 0) {
		s->spawnerOff = true;
		sm->hasFinishedApplyingReward = true;
		sm->crystalShardsRewardToSpawn = 0;
		int r = sm->winningPortal ? sm->winningPortal->rewardType : REWARD_COUNT;
		if (sm->info->kidsMode) {
			sm->crystalShardsRewardToSpawn = SET->crystalShardsKidsMode;
			sm->hasFinishedApplyingReward = false;
		} else if (r == REWARD_CRYSTAL_SHARDS_SMALL || r == REWARD_CRYSTAL_SHARDS_MED || r == REWARD_CRYSTAL_SHARDS_LARGE) {
			sm->crystalShardsRewardToSpawn = r == REWARD_CRYSTAL_SHARDS_SMALL ? SET->crystalShardsSmall
			                               : r == REWARD_CRYSTAL_SHARDS_MED   ? SET->crystalShardsMedium
			                                                                  : SET->crystalShardsLarge;
			sm->hasFinishedApplyingReward = false;
		} else {
			applyReward(sm, r);
		}
		setPlayfieldTint(sm, 1);
		hideForeground(sm);
		if (sm->winningPortal)
			sm->winningPortal->iconVisible = sm->winningPortal->miniIconVisible = false; // (HideIcons)
		sm->timer = 0;
	} else if (step == 1) {
		if (!sm->hasFinishedApplyingReward && sm->crystalShardsRewardToSpawn > 0) {
			sm->timer -= dt;
			if (sm->timer <= 0 && sm->winningPortal) {
				Vec3 sp = survivalPortalSpawnPosition(sm->winningPortal);
				float angle = (float)sceneRandomDouble(s, "SurvivalManager.StateRewardPortalResultsCrystalShards") * (float)SURVIVAL_PI + (float)SURVIVAL_PI;
				// (ParisMath.Vector2FromAngle: tiny components zeroed)
				float cx = (float)cos((double)angle), cy = (float)sin((double)angle);
				if (fabsf(cx) < 1e-7f)
					cx = 0;
				if (fabsf(cy) < 1e-7f)
					cy = 0;
				float sx = cx * SET->hudSpawnCrystalShardInitialSpeed, sy = cy * SET->hudSpawnCrystalShardInitialSpeed;
				// (SpawnPosition.To2D: its height up the screen)
				hudSpawnCrystalShardReward(sm, sp.x - s->camera->x, (sp.y - sp.z) - s->camera->y, sx, sy);
				if (--sm->crystalShardsRewardToSpawn > 0) {
					sm->timer = SET->hudSpawnCrystalShardDelay;
				} else {
					sm->hasFinishedApplyingReward = true;
					sm->timer = 1;
				}
			}
		}
		if (sm->hasFinishedApplyingReward)
			sm->timer -= dt;
		if (sm->hasFinishedApplyingReward && sm->timer <= 0 && !sm->hud.crystalShardRewardActive && sm->info->crystalShardCountEach <= 0)
			finishRewardPortal(sm);
	} else if (step == 3) {
		resetPlayfieldTint(sm);
	}
}

static void stateRewardClose(Survival* sm, int step)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		if (sm->winningPortal)
			portalSetState(sm->winningPortal, sm->s, SURV_PORTAL_DEACTIVATING);
		setPlayfieldTint(sm, 1);
		hideForeground(sm);
	} else if (step == 1) {
		if (sm->winningPortal && !sm->winningPortal->obj.active)
			changeState(sm, sm->state == SURV_REWARD_CLOSE ? SURV_REWARD_FADE_OUT : SURV_DCP_FADE_OUT);
	} else if (step == 3) {
		resetPlayfieldTint(sm);
	}
}

static void stateRewardFadeOut(Survival* sm, int step, float dt)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		sm->timer = 0.5f;
		setPlayfieldTint(sm, 1);
		hideForeground(sm);
	} else if (step == 1) {
		if (sm->timer > 0) {
			sm->timer -= dt;
			if (sm->timer <= 0) {
				contextFadeOut(1, (const uint8_t[4]){ 0, 0, 0, 255 });
				if (gAudioHooks && gAudioHooks->stopMusic)
					gAudioHooks->stopMusic(1); // (RequestFadeOut's music fade)
				sm->hud.inSurvivalFade = true;
			}
		} else if (gContextFade.state == FADER_FADED_OUT && sm->nextWave < 0) {
			prepareNextWave(sm, portalTierFromReward(sm, sm->winningPortal ? sm->winningPortal->rewardType : REWARD_COUNT));
		}
	} else if (step == 3) {
		sm->winningPortal = NULL;
		resetPlayfieldTint(sm);
		for (int i = 0; i < SURVIVAL_REWARD_SHARDS; i++) // (HideAllCrystalShardSpawns)
			sm->hud.shards[i].visible = sm->hud.shards[i].vfxVisible = false;
		sm->hud.inSurvivalFade = false;
	}
}

static void hudStartCrystalSpin(Survival* sm, float x, float y);
static void hudUpdateCrystalSpin(Survival* sm, float dt);
static void hudResetCrystalSpin(Survival* sm);

static void stateCrystalMeterAcquisition(Survival* sm, int step, float dt)
{
	Scene* s = sm->s;
	if (step == 0) {
		s->spawnerOff = true;
		Vec3 sp = survivalPortalSpawnPosition(sm->winningPortal);
		hudStartCrystalSpin(sm, sp.x - s->camera->x, (sp.y - sp.z) - s->camera->y); // (SpawnPosition.To2D)
		setPlayfieldTint(sm, 1);
		hideForeground(sm);
		if (sm->winningPortal)
			sm->winningPortal->iconVisible = sm->winningPortal->miniIconVisible = false;
		sm->timer = 0.5f;
	} else if (step == 1) {
		hudUpdateCrystalSpin(sm, dt);
		if (sm->hud.spinActive)
			return;
		sm->timer -= dt;
		if (!(sm->timer <= 0))
			return;
		bool revive = false;
		FOR_SESSION_ID(sm, id)
			revive |= !sm->info->kidsMode && infoLives(sm, id) <= 0;
		// (message 151)
		if (revive)
			changeState(sm, SURV_CRYSTAL_METER_REVIVE);
		else if (sm->info->kidsMode)
			requestReturnHome(sm);
		else
			changeState(sm, SURV_CRYSTAL_METER_CELEBRATION);
	} else if (step == 3) {
		resetPlayfieldTint(sm);
	}
}

// MainHUD.PlayReviveVFXOnPlayerHUD: FX\Revive's sparkle over the player's HUD panel (where it is on the camera's frame then)
static void playReviveVFXOnPlayerHUD(Survival* sm, int index)
{
	const StageCamera* cam = sm->s->camera;
	if (cam)
		sceneSpawnByPath(sm->s, "FX\\Revive", (Vec3){ cam->x + 40.0f + (float)index * 80.0f, cam->y + 20.0f, 0 });
}

static void stateCrystalMeterRevive(Survival* sm, int step, float dt)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		sm->timer = 2;
		FOR_SESSION_ID(sm, id)
			if (infoLives(sm, id) <= 0) {
				infoRevive(sm, id); // (IsLocalPlayer: each 3DS's own here)
				playReviveVFXOnPlayerHUD(sm, id);
			}
		setPlayfieldTint(sm, 1);
		hideForeground(sm);
	} else if (step == 1) {
		sm->timer -= dt;
		if (sm->timer <= 0)
			changeState(sm, SURV_CRYSTAL_METER_CELEBRATION);
	} else if (step == 3) {
		resetPlayfieldTint(sm);
	}
}

static void stateCrystalMeterCelebration(Survival* sm, int step, float dt)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		sm->activePortalCount = 0;
		if (!sm->info->kidsMode)
			FOR_SESSION_ID(sm, id) // (every player's: SetupCrystalTracker, AddSurvivalCrystals)
				playerAddSurvivalCrystal(id, DIM(sm)->dimensionNumber - 1);
		infoSetCrystalShardCount(sm->info, sm, sm->info->crystalShardCount - sm->info->crystalShardsRequired); // (OnCrystalMeterFilled)
		if (sm->winningPortal)
			portalSetState(sm->winningPortal, sm->s, SURV_PORTAL_DEACTIVATING);
		setPlayfieldTint(sm, 1);
		hideForeground(sm);
		sm->hud.inSurvivalFade = true;
		contextFadeOut(0.5f, (const uint8_t[4]){ 255, 255, 255, 255 });
		if (gAudioHooks && gAudioHooks->stopMusic)
			gAudioHooks->stopMusic(0.5f);
		sm->timer = 0;
	} else if (step == 1) {
		if (gContextFade.state != FADER_FADED_OUT)
			return;
		if (sm->timer == 0) {
			sm->hud.crystalAcquiredMessage = true;
			sm->hud.crystalAcquiredFadeIn = true;
			hudResetCrystalSpin(sm);
			sm->hud.crystalAcquired = false;
			sm->timer = 2;
		} else {
			float before = sm->timer;
			sm->timer -= dt;
			if (before > 1 && sm->timer <= 1)
				sm->hud.crystalAcquiredFadeIn = false;
		}
		if (sm->timer <= 0)
			requestTravelDeeper(sm);
	} else if (step == 3) {
		sm->hud.crystalAcquiredMessage = false;
		hudResetCrystalSpin(sm);
		sm->hud.crystalAcquired = false;
		sm->hud.inSurvivalFade = false;
		resetPlayfieldTint(sm);
	}
}

static void stateDCP(Survival* sm, int step, float dt)
{
	(void)dt;
	Scene* s = sm->s;
	if (step == 0) {
		s->spawnerOff = false;
		if (!sm->generatedPortalsFromCutscene)
			for (int i = 0; i < sm->activePortalCount; i++)
				portalOpen(sm->activePortals[i], s, false, false);
		FOR_SESSION_ID(sm, id)
			gPlayerCanVote[id] = true;
		sm->isMultiplayerVote = s->playerCount > 1;
		sm->timer = sm->isMultiplayerVote ? SET->portalMaxDuration : 0;
		if (sm->timer > 0) {
			hudToggleVoteTimer(sm, true);
			hudSetVoteTimer(sm, sm->timer, sm->timer / SET->portalMaxDuration);
		}
		sm->hud.dimensionalPortals = true;
	} else if (step == 1) {
		if (sm->timer > 0) {
			sm->timer -= dt;
			hudSetVoteTimer(sm, sm->timer, sm->timer / SET->portalMaxDuration);
		}
		if (!sm->isMultiplayerVote && s->playerCount > 1) {
			sm->isMultiplayerVote = true;
			sm->timer = SET->portalMaxDuration;
			hudToggleVoteTimer(sm, true);
		} else if (sm->isMultiplayerVote && s->playerCount <= 1) {
			sm->isMultiplayerVote = false;
			sm->timer = 0;
			hudToggleVoteTimer(sm, false);
		}
		if ((totalVotes(sm) >= s->playerCount || (sm->timer <= 0 && s->playerCount > 1)) && !sm->winningPortal) {
			sm->winningPortal = voteWinner(sm);
			if (!sm->winningPortal && sm->activePortalCount > 0)
				sm->winningPortal = sm->activePortals[0];
			sm->dimensionControlPanelSelection = sm->winningPortal ? sm->winningPortal->portalType : PORTAL_TRAVEL_DEEPER;
			changeState(sm, SURV_DCP_SELECTION); // (132, Dimension)
		}
	} else if (step == 3) {
		memset(gPlayerCanVote, 0, sizeof(gPlayerCanVote));
		sm->hud.dimensionalPortals = false;
	}
}

static void stateDCPFadeOut(Survival* sm, int step)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		sm->activePortalCount = 0;
		if (sm->winningPortal)
			portalSetState(sm->winningPortal, sm->s, SURV_PORTAL_TRANSFORM);
		setPlayfieldTint(sm, 1);
		hideForeground(sm);
	} else if (step == 1) {
		if (!sm->winningPortal || !sm->winningPortal->obj.active) {
			if (sm->dimensionControlPanelSelection == PORTAL_TRAVEL_DEEPER)
				requestTravelDeeper(sm);
			else
				requestReturnHome(sm);
		}
	} else if (step == 3) {
		sm->hud.levelCompleted = false; // (FinishLevelComplete)
		resetPlayfieldTint(sm);
	}
}

static void stateReturnHome(Survival* sm, int step)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		setPlayfieldTint(sm, 1);
		hideForeground(sm);
		sm->info->currentDimension = -1;
		sm->info->success = true; // (148, 0)
	} else if (step == 1) {
		if (sm->host.switchContext) // (the SurvivalStoryEnding cutscene, then the results)
			sm->host.switchContext(sm->host.ctx, SURVIVAL_LEAVE_RESULTS, 1);
	} else if (step == 3) {
		resetPlayfieldTint(sm);
	}
}

static void stateTravelDeeper(Survival* sm, int step, float dt)
{
	SurvivalInfo* info = sm->info;
	if (step == 0) {
		sm->s->spawnerOff = true;
		// SurvivalInfo.OnTravelDeeper
		if (info->currentDimension < 0 || !DIM(sm)->hasFinalBoss) {
			infoSetCrystalShardsRequired(info, sm, info->crystalShardsRequired + SET->incrementCrystalsRequired);
			info->level++;
		}
		for (int i = 0; i < sm->s->playerCount; i++)
			playerIncrementScore((Player*)sm->s->players[i], SET->travelDeeperScore);
		sm->timer = 3;
		sm->hud.inSurvivalFade = true;
		if (info->currentDimension < 0 || !DIM(sm)->hasFinalBoss) {
			sm->hud.levelIncreasedMessage = true;
			sm->hud.levelIncreasedFadeIn = true;
			sm->timer = 2.5f;
		}
		setPlayfieldTint(sm, 1);
		hideForeground(sm);
	} else if (step == 1) {
		float before = sm->timer;
		if (!(sm->timer > 0))
			return;
		sm->timer -= dt;
		if (sm->timer <= 0) {
			int lv = info->level < SET->dimensionSkipLevelMax ? info->level : SET->dimensionSkipLevelMax;
			survivalSaveHighestLevel(lv); // (SaveGame.HighestSurvivalLevel, a save request)
			info->hasLastPortalTier = true;
			info->lastPortalTier = portalTierFromReward(sm, sm->winningPortal ? sm->winningPortal->rewardType : REWARD_COUNT);
			// TravelToDimension(SelectNextDimension())
			int next = survivalSelectNextDimension(info);
			info->currentDimension = next;
			if (!visited(info, next) && info->dims[next].dimensionNumber >= 0)
				info->dimensionsVisited[info->dimensionsVisitedCount++] = next;
			if (sm->host.switchContext)
				sm->host.switchContext(sm->host.ctx, SURVIVAL_LEAVE_DIMENSION, 1);
		}
		if (before > 1 && sm->timer <= 1)
			sm->hud.levelIncreasedFadeIn = false;
		if (before > 0.5f && sm->timer <= 0.5f) {
			sm->hud.hidden = true; // (Scene2d.HideHUD)
			contextFadeIn(0.5f);
		}
	} else if (step == 3) {
		sm->hud.levelIncreasedMessage = false;
		sm->hud.crystalAcquiredMessage = false;
		sm->hud.inSurvivalFade = false;
		resetPlayfieldTint(sm);
	}
}

static void stateGameOverPending(Survival* sm, int step, float dt)
{
	Scene* s = sm->s;
	if (step == 0) {
		s->spawnerOff = true;
		sm->info->isGameOverDone = false;
		sm->hud.inSurvivalGameOver = true;
		sm->timer = 5;
	} else if (step == 1) {
		bool all = true;
		for (int i = 0; i < s->playerCount; i++)
			if (!((Player*)s->players[i])->isKOAtRest)
				all = false;
		sm->timer -= dt;
		if (all || sm->timer <= 0)
			changeState(sm, SURV_GAME_OVER_MOTES_MOVING);
	} else if (step == 3) {
		sm->hud.inSurvivalGameOver = false;
	}
}

static void stateGameOverMotesMoving(Survival* sm, int step, float dt)
{
	Scene* s = sm->s;
	if (step == 0) {
		s->spawnerOff = true;
		sm->hud.inSurvivalGameOver = true;
		for (int i = 0; i < s->playerCount; i++)
			playerStartSurvivalGameOver((Player*)s->players[i]);
		sm->activeSpawnPortal = NULL;
		SurvivalCamBlockInfo* bi = blockInfo(sm, sm->activeCamBlock);
		if (bi) {
			sm->activeSpawnPortal = (SurvivalPortal*)levelObject(sm, bi->spawnPortal);
			if (sm->activeSpawnPortal) {
				SurvivalPortal* sp = sm->activeSpawnPortal;
				sceneSetActive(s, &sp->obj, true);
				portalReset(sp, s);
				survivalPortalSetTier(sp, portalTierFromReward(sm, sm->info->lastReward));
				portalOpen(sp, s, false, false);
				sp->obj.pos = (Vec3){ s->camera->x + 239.0f, sp->obj.pos.y, sp->obj.pos.y - 88.0f - sp->data->spawnHeightOffset };
			}
		}
		sm->timer = 3;
	} else if (step == 1) {
		bool all = true;
		if (sm->activeSpawnPortal) {
			Vec3 at = survivalPortalSpawnPosition(sm->activeSpawnPortal);
			at.z -= 16;
			for (int i = 0; i < s->playerCount; i++)
				if (playerUpdateSurvivalGameOver((Player*)s->players[i], dt, sm->activeSpawnPortal, at))
					all = false;
		}
		sm->timer -= dt;
		if (all || sm->timer <= 0)
			changeState(sm, SURV_GAME_OVER_PORTAL_CLOSING);
	} else if (step == 3) {
		sm->hud.inSurvivalGameOver = false;
		for (int i = 0; i < s->playerCount; i++)
			playerStopSurvivalGameOver((Player*)s->players[i]);
	}
}

static void stateGameOverPortalClosing(Survival* sm, int step)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		sm->hud.inSurvivalGameOver = true;
		if (sm->activeSpawnPortal)
			portalSetState(sm->activeSpawnPortal, sm->s, SURV_PORTAL_DEACTIVATING);
	} else if (step == 1) {
		if (!sm->activeSpawnPortal || sm->activeSpawnPortal->state == SURV_PORTAL_DEACTIVATED)
			changeState(sm, SURV_GAME_OVER_DIMENSION_COLLAPSE);
	} else if (step == 3) {
		sm->hud.inSurvivalGameOver = false;
	}
}

static void stateGameOverDimensionCollapse(Survival* sm, int step, float dt)
{
	if (step == 0) {
		sm->s->spawnerOff = true;
		sm->hud.collapseActive = true; // (StartSurvivalPortalCollapse: both replayed, its sound)
		scenePlaySound(sm->s, "SurvivalGameOver");
		sm->hud.collapseDone = false;
		sm->hud.collapseTimer = 0;
		if (sm->hud.collapseHole.set)
			animatorReplay(&sm->hud.collapseHole);
		if (sm->hud.collapseOverlay.set)
			animatorReplay(&sm->hud.collapseOverlay);
		sm->hud.inSurvivalGameOver = true;
		sceneCameraShake(sm->s, SET->gameOverCollapseShake[0], SET->gameOverCollapseShake[1], 9999);
		sm->timer = 1.5f;
	} else if (step == 1) {
		if (sm->timer > 0) {
			sm->timer -= dt;
			if (sm->timer <= 0) {
				contextFadeOut(0.35f, (const uint8_t[4]){ 0, 0, 0, 255 });
				if (gAudioHooks && gAudioHooks->stopMusic)
					gAudioHooks->stopMusic(0.35f);
				sm->hud.inSurvivalFade = true;
			}
		}
		survivalHudUpdateCollapse(sm, dt);
		if (sm->hud.collapseDone)
			sm->info->isGameOverDone = true;
	} else if (step == 3) {
		sm->hud.collapseActive = false; // (StopSurvivalPortalCollapse)
		if (sm->hud.collapseHole.set)
			animatorStop(&sm->hud.collapseHole);
		if (sm->hud.collapseOverlay.set)
			animatorStop(&sm->hud.collapseOverlay);
		sm->hud.inSurvivalFade = false;
		sm->hud.inSurvivalGameOver = true;
	}
}

static void runState(Survival* sm, uint8_t st, int step, float dt)
{
	switch (st) {
	case SURV_SYNCING: stateSyncing(sm, step); break;
	case SURV_NEW_DIMENSION_INTRO: stateNewDimensionIntro(sm, step, dt); break;
	case SURV_PENDING: statePending(sm, step, dt); break;
	case SURV_SPAWN_IN: stateSpawnIn(sm, step, dt); break;
	case SURV_PRE_ARENA: statePreArena(sm, step, dt); break;
	case SURV_ARENA: stateArena(sm, step, dt); break;
	case SURV_CELEBRATION_PENDING: stateCelebrationPending(sm, step, dt); break;
	case SURV_CELEBRATION: stateCelebration(sm, step, dt); break;
	case SURV_REWARD_PORTAL: stateRewardPortal(sm, step, dt); break;
	case SURV_REWARD_SELECTION: case SURV_DCP_SELECTION:
		if (step == 0 && st == SURV_DCP_SELECTION)
			sm->s->spawnerOff = true;
		stateRewardSelection(sm, step, dt);
		break;
	case SURV_REWARD_MOVE: case SURV_DCP_MOVE: stateRewardMove(sm, step, dt); break;
	case SURV_REWARD_PERK: stateRewardPerk(sm, step, dt); break;
	case SURV_REWARD_CRYSTAL_SHARDS: stateRewardCrystalShards(sm, step, dt); break;
	case SURV_REWARD_CLOSE: case SURV_DCP_CLOSE: stateRewardClose(sm, step); break;
	case SURV_REWARD_FADE_OUT: stateRewardFadeOut(sm, step, dt); break;
	case SURV_CRYSTAL_METER_ACQUISITION: stateCrystalMeterAcquisition(sm, step, dt); break;
	case SURV_CRYSTAL_METER_REVIVE: stateCrystalMeterRevive(sm, step, dt); break;
	case SURV_CRYSTAL_METER_CELEBRATION: stateCrystalMeterCelebration(sm, step, dt); break;
	case SURV_DCP: stateDCP(sm, step, dt); break;
	case SURV_DCP_FADE_OUT: stateDCPFadeOut(sm, step); break;
	case SURV_RETURN_HOME: stateReturnHome(sm, step); break;
	case SURV_TRAVEL_DEEPER: stateTravelDeeper(sm, step, dt); break;
	case SURV_GAME_OVER_PENDING: stateGameOverPending(sm, step, dt); break;
	case SURV_GAME_OVER_MOTES_MOVING: stateGameOverMotesMoving(sm, step, dt); break;
	case SURV_GAME_OVER_PORTAL_CLOSING: stateGameOverPortalClosing(sm, step); break;
	case SURV_GAME_OVER_DIMENSION_COLLAPSE: stateGameOverDimensionCollapse(sm, step, dt); break;
	default: break;
	}
}

// FSM.ChangeState: the old state's destructor (it can read the next one), then the new one's constructor
static void changeState(Survival* sm, uint8_t st)
{
	sm->nextState = st;
	runState(sm, sm->state, 3, 0);
	sm->previousState = sm->state;
	sm->state = st;
	runState(sm, st, 0, 0);
}

bool survivalIsInArena(const Survival* sm) { return sm->state == SURV_ARENA; }
bool survivalIsInGameOverState(const Survival* sm)
{
	return sm->state >= SURV_GAME_OVER_PENDING && sm->state <= SURV_GAME_OVER_DIMENSION_COLLAPSE;
}
bool survivalIsInVictoryState(const Survival* sm)
{
	switch (sm->state) {
	case SURV_CELEBRATION: case SURV_REWARD_PORTAL: case SURV_REWARD_SELECTION: case SURV_REWARD_MOVE: case SURV_REWARD_PERK:
	case SURV_REWARD_CRYSTAL_SHARDS: case SURV_REWARD_CLOSE: case SURV_REWARD_FADE_OUT: case SURV_DCP:
	case SURV_DCP_SELECTION: case SURV_DCP_MOVE: case SURV_DCP_CLOSE: case SURV_DCP_FADE_OUT:
		return true;
	default: return false;
	}
}

void survivalInit(Survival* sm, SurvivalInfo* info, Scene* s, const LvlSurvival* data, const LevelGroups* groups,
                  const SurvivalHost* host)
{
	memset(sm, 0, sizeof(*sm));
	sm->s = s;
	sm->info = info;
	sm->data = data;
	sm->groups = groups;
	if (host)
		sm->host = *host;
	gSurvival = sm;
	sm->needsToStartFadedOut = false;
	sm->state = SURV_INACTIVE;
	sm->lastActivatedWave = sm->currentWave = sm->nextWave = sm->activeBackgroundGroup = -1;
	sm->dimensionControlPanelSelection = PORTAL_TRAVEL_DEEPER;
	// LoadDimension (the scene loaded, Init and Reset by the host)
	info->manuallyTriggerCameraBlocks = true;
	changeState(sm, SURV_LOADING);
	sm->spawnIntroCutscenePlayer = (CutscenePlayer*)levelObject(sm, data->introCutscenePlayer);
	resetPlayfieldTint(sm);
	hideForeground(sm);
	survivalHudInit(sm);
}

void survivalReset(Survival* sm)
{
	sm->isNewDimension = false;
	sm->currentWave = sm->nextWave = -1;
	sm->activeCamBlock = NULL;
	sm->timer = 0;
	sm->activePortalCount = 0;
	sm->activeSpawnPositionCount = 0;
	sm->activeBackgroundGroup = -1;
	sm->recentBackgroundCount = 0;
	resetForegroundFadeIn(sm);
	sm->wavesAvailableCount = 0;
	sm->lastActivatedWave = -1;
	sm->blockCount = 0;
	sm->strongWindDirection = sm->strongWindIntroTimer = sm->strongWindSpeed = 0;
	memset(sm->activeMember, 0, sizeof(sm->activeMember));
	sm->generatedPortals = sm->generatedPortalsFromCutscene = false;
}

void survivalTick(Survival* sm, float dt)
{
	if (sm->needsToStartFadedOut && gContextFade.state == FADER_FADING_IN) {
		contextFadeOut(0, (const uint8_t[4]){ 0, 0, 0, 255 }); // (StartImmediatelyFadedOut)
		sm->needsToStartFadedOut = false;
	}
	runState(sm, sm->state, 1, dt);
}

// Actor2d.IsPositionFullyOnScreen (the player's collision box there, within the camera's width)
static bool playerFullyOnScreenAt(const Player* p, const Scene* s, float x)
{
	const BodyBox b = p->c.box;
	return x + (float)b.x > s->camera->x && x + (float)b.x + (float)b.w < s->camera->x + (float)CAMERA_FRAME_W;
}

// (a chef pizza where the player's box has floor under it, at its height)
static SceneObject* chefPickupAt(Survival* sm, const Player* p, Vec3 v)
{
	if (!playerFullyOnScreenAt(p, sm->s, v.x))
		return NULL;
	uint16_t flags;
	bool empty;
	int16_t h = physicsFindFloor(sm->s->map, p->c.box, v.x, v.y, &flags, &empty);
	if (!(flags & 0x0100) || h >= 32767) // (FLOOR)
		return NULL;
	v.z = (float)h;
	return sceneSpawnPooled(sm->s, SET->chefPickupPool, v);
}

void survivalOnComboPointsChanged(Survival* sm, Player* p, int comboPoints)
{
	if (comboPoints <= 0 || SET->chefComboPointsStep <= 0 || comboPoints % SET->chefComboPointsStep != 0 || sm->activeChefPickups >= 16)
		return;
	if (!p || !playerHasStatusEffect(p, PLAYER_STATUS_CHEF))
		return;
	float h = p->c.obj.flipped ? -1.0f : 1.0f; // (HorizontalValue)
	Vec3 at = p->c.obj.pos;
	SceneObject* o = chefPickupAt(sm, p, (Vec3){ at.x + SET->chefPickupSpawnDistance * h, at.y, at.z });
	if (!o)
		o = chefPickupAt(sm, p, (Vec3){ at.x + SET->chefPickupSpawnDistance * -h, at.y, at.z });
	if (!o)
		sceneSpawnPooled(sm->s, SET->chefPickupPool, at);
	sm->activeChefPickups++;
}

void survivalMessage(Survival* sm, int message, intptr_t param)
{
	switch (message) {
	case 13: // (ContextLoaded)
		if (sm->state == SURV_LOADING)
			changeState(sm, SURV_SYNCING);
		break;
	case 128: // (SurvivalDimensionControlPortalGenerateCutsceneAction)
		generatePortals(sm, PORTAL_CATEGORY_DIMENSION, true);
		break;
	case 46: case 47: // (a player in or revived: the perks back on them, ReapplyPerksTo)
		if (param) {
			Player* p = (Player*)param;
			for (int i = 3; i <= 10; i++)
				if (sm->info->hasPerkStamp[i - 3] && survivalIsPerkActive(sm->info, i) && (i != 7 || ultraRadHas(sm->info, p->playerId)))
					playerStartPerk(p, i);
		}
		break;
	default: break;
	}
}

// MainHUD.CanMenuPause's survival part: not in the survival fades or its game over, the arena's level not completed
bool survivalCanPause(const Survival* sm)
{
	return !sm->hud.inSurvivalFade && !sm->hud.inSurvivalGameOver && !sm->hud.levelCompleted && !sm->hud.calledGameOver;
}

// ---- Hosts' hooks ----

void (*gSurvivalSaveHighestLevel)(int level);

void survivalSaveHighestLevel(int level)
{
	if (gSurvivalSaveHighestLevel)
		gSurvivalSaveHighestLevel(level);
}

// IsSurvivalPortalCollapseDone: the HUD's collapse hole and overlay animations both finished (their length: the host
// sets it from the HUD menu's; until then a second)
float gSurvivalCollapseDuration = 1.0f;

float survivalCollapseDuration(const Survival* sm)
{
	(void)sm;
	return gSurvivalCollapseDuration;
}

// ---- ContextManager around the survival context ----

void survivalContextSwitch(SurvivalContextRun* r, int where, float duration)
{
	if (r->loadingState == SURV_CONTEXT_FADE_OUT && r->next >= 0) // (Loading with a next context: this one ignored)
		return;
	contextFadeOut(duration, (const uint8_t[4]){ 0, 0, 0, 255 });
	if (gAudioHooks && gAudioHooks->stopMusic)
		gAudioHooks->stopMusic(duration);
	gContextFade.requestFadeOut = false;
	r->next = where;
	r->loadingState = SURV_CONTEXT_FADE_OUT;
}

void survivalContextDoneLoading(SurvivalContextRun* r)
{
	r->justDoneLoading = true;
	r->loadingState = SURV_CONTEXT_FADE_IN; // (StartContextFadeIn: SurvivalContext.ContextFadeIn plays the music: the host's)
	contextFadeIn(0.3f);               // (RequestFadeIn)
	if (gSurvival)
		survivalMessage(gSurvival, 13, 0); // (ContextLoaded)
	r->loadingState = SURV_CONTEXT_FADE_IN; // (StartContextFadeIn again)
	r->next = -1;
	gContextLoading = true; // (ContextManager.Loading in LoadingState.FadeIn: the animations' sounds off)
}

int survivalContextFrame(SurvivalContextRun* r, float dt)
{
	if (r->justDoneLoading) {
		r->justDoneLoading = false;
		return SURVIVAL_FRAME_SKIP;
	}
	if (gContextFade.changed) {
		if (gContextFade.state == FADER_FADED_OUT) {
			if (!gContextFade.requestFadeOut && r->loadingState == SURV_CONTEXT_FADE_OUT)
				return SURVIVAL_FRAME_SWITCH;
		} else if (gContextFade.state == FADER_FADED_IN) {
			gContextFade.requestFadeOut = false;
			if (r->loadingState == SURV_CONTEXT_FADE_IN) {
				r->loadingState = SURV_CONTEXT_NONE;
				gContextLoading = false; // (LoadingState.None: the sounds back)
				return SURVIVAL_FRAME_SKIP;
			}
		}
	}
	contextFadeTick(dt);
	return r->loadingState != SURV_CONTEXT_FADE_OUT ? SURVIVAL_FRAME_TICK : SURVIVAL_FRAME_FADE_OUT;
}

// SurvivalInfo.RemoveUltraRadFrom: the player out of PlayerIDUltraRadActive; with no one left in it, the HUD's perk
// gauge goes (UnsetPerk)
// SurvivalManager.OnMessage 4 (JoinLeaveGame: a player out of the game): its votes out of the portals' (while they're
// being voted on), and out of _pastPlayerMutationSelectedIDs
void survivalOnPlayerLeft(Survival* sm, int id)
{
	if (sm->state == SURV_REWARD_PORTAL || sm->state == SURV_DCP)
		for (int i = 0; i < sm->activePortalCount; i++) {
			SurvivalPortal* p = sm->activePortals[i];
			for (int k = 0; k < p->voteCount; k++)
				if (p->votes[k] == id) { // (List.Remove: the first)
					memmove(&p->votes[k], &p->votes[k + 1], (size_t)(p->voteCount - k - 1));
					p->voteCount--;
					break;
				}
		}
	for (int k = 0; k < sm->pastMutationCount; k++)
		if (sm->pastMutationIds[k] == id) {
			memmove(&sm->pastMutationIds[k], &sm->pastMutationIds[k + 1], (size_t)(sm->pastMutationCount - k - 1));
			sm->pastMutationCount--;
			break;
		}
}

void survivalRemoveUltraRadFrom(Survival* sm, Player* p)
{
	if (p && p->playerId >= 0 && p->playerId < 8)
		sm->info->ultraRadPlayers &= (uint8_t)~(1u << p->playerId);
	if (!isUltraRadActive(sm)) {
		sm->hud.perkRatio = 0; // (UnsetPerk: the gauge to 0, hidden)
		sm->hud.perkVisible = false;
	}
}
