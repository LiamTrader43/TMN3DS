#include "achievements.h"

#include <stdio.h>
#include <string.h>

#include "save.h"

_Static_assert(ACH_COUNT <= SAVE_MAX_ACHIEVEMENTS && STAT_COUNT <= SAVE_MAX_STATS, "the save's room");

// AchievementData.ACHIEVEMENTS: each one's id and whether it's hidden while locked; a StoryProgressionAchievementInfo's
// stage ("All": every one), a StatAchievementInfo's stat and requirement (-1: none)
static const struct {
	const char* id;
	bool        hidden;
	const char* stage;
	int         stat, requirement;
} kAchievements[ACH_COUNT] = {
	[ACH_SPECIAL_REPORT]     = { "SpecialReport", true, "Stage01", -1, 0 },
	[ACH_PIPED_PIEPER]       = { "PipedPieper", true, "Stage05", -1, 0 },
	[ACH_BUFFOONS]           = { "Buffoons", true, "Stage07", -1, 0 },
	[ACH_EMPIRE_STRIKES]     = { "EmpireStrikes", true, "Stage11", -1, 0 },
	[ACH_WHOS_GOING_TO]      = { "WhosGoingTo", true, "Stage13", -1, 0 },
	[ACH_COMPLETE_SEASON]    = { "CompleteSeason", false, "All", -1, 0 },
	[ACH_COMPLETE_CAST]      = { "CompleteCast", false, NULL, STAT_ENDINGS_VIEWED, 7 },
	[ACH_CLASSIC_COUCH]      = { "ClassicCouch", false, NULL, -1, 0 },
	[ACH_LIKE_THE_OLD_DAYS]  = { "LikeTheOldDays", false, NULL, -1, 0 },
	[ACH_MASTER_OF_ONE]      = { "MasterOfOne", false, NULL, -1, 0 },
	[ACH_MOST_FEARSOME]      = { "MostFearsome", false, NULL, -1, 0 },
	[ACH_TEAMWORK]           = { "Teamwork", false, NULL, STAT_TEAM_ATTACKS_PERFORMED, 10 },
	[ACH_KIND_BROTHER]       = { "KindBrother", false, NULL, -1, 0 },
	[ACH_SHARING_IS_CARING]  = { "SharingIsCaring", false, NULL, -1, 0 },
	[ACH_BIGGEST_FAN]        = { "BiggestFan", false, NULL, STAT_CAMEOS_FREED, 10 },
	[ACH_MULTITASKER]        = { "Multitasker", false, NULL, STAT_SIDE_MISSIONS_COMPLETED, 5 },
	[ACH_BEWARE_LAWBREAKERS] = { "BewareLawbreakers", true, NULL, -1, 0 },
	[ACH_ELEPHANT]           = { "Elephant", false, NULL, STAT_BREAKABLES_DESTROYED, 200 },
	[ACH_INEFFECTIVE]        = { "Ineffective", true, NULL, -1, 0 },
	[ACH_BUTTON_MASHER]      = { "ButtonMasher", true, NULL, -1, 0 },
	[ACH_AB]                 = { "AB", true, NULL, -1, 0 },
	[ACH_MODE7]              = { "Mode7", true, NULL, STAT_ENEMIES_TOSSED_AT_SCREEN, 16 },
	[ACH_COWABUNGA]          = { "Cowabunga", false, NULL, -1, 0 },
	[ACH_COME_ON]            = { "ComeOn", true, NULL, -1, 0 },
	[ACH_WHO_NEEDS_A_DOCK]   = { "WhoNeedsADock", true, NULL, -1, 0 },
	[ACH_PIZZA_TIME]         = { "PizzaTime", false, NULL, STAT_PIZZAS_EATEN, 20 },
	[ACH_ANTIQUE_STORE]      = { "AntiqueStore", false, NULL, STAT_COLLECTIBLES_PICKED_UP, 5 },
	[ACH_NO_NEED_MUTAGEN]    = { "NoNeedMutagen", false, NULL, STAT_HEROES_MAXED_OUT, 7 },
	[ACH_GETTING_ALONG]      = { "GettingAlong", true, NULL, -1, 0 },
	[ACH_RETURN_SENDER]      = { "ReturnSender", false, NULL, STAT_PROJECTILES_DEFLECTED, 10 },
};

static SaveGame* gSave;
static int       gCastSize = 7; // (CompleteCastAchievementInfo's before its Init)
static bool      gEnabled = true;
static bool      gDirty;

void achievementsBind(SaveGame* save) { gSave = save; }
void achievementsSetCastSize(int count) { gCastSize = count; }
void achievementsSetEnabled(bool enabled) { gEnabled = enabled; }
bool achievementsEnabled(void) { return gEnabled; }

static int requirement(int id) { return id == ACH_COMPLETE_CAST ? gCastSize : kAchievements[id].requirement; }

// (The background thread's DoUnlock follows within half a second: Unlocked, the platform's own unlock, the save
// saved. There's no platform here: unlocked at once.)
static void unlock(int id)
{
	if (gSave->achievements[id] == ACH_LOCKED) {
		gSave->achievements[id] = ACH_UNLOCKED;
		gDirty = true;
	}
}

void achievementUnlock(int id)
{
	if (gEnabled && gSave && id >= 0 && id < ACH_COUNT)
		unlock(id);
}

// UpdateAchievements(StatAchievementInfo): every locked stat achievement whose stat has reached its requirement
static void updateStats(void)
{
	for (int i = 0; i < ACH_COUNT; i++)
		if (kAchievements[i].stat >= 0 && gSave->stats[kAchievements[i].stat] >= (float)requirement(i))
			unlock(i);
}

void statIncrement(int stat, float increment)
{
	if (!gEnabled || !gSave || stat < 0 || stat >= STAT_COUNT)
		return;
	gSave->stats[stat] += increment;
	gDirty = true;
	updateStats();
}

void statCatchUp(int stat, int count)
{
	if (gSave && stat >= 0 && stat < STAT_COUNT && count - (int)gSave->stats[stat] > 0)
		statIncrement(stat, (float)(count - (int)gSave->stats[stat]));
}

float statValue(int stat) { return gSave && stat >= 0 && stat < STAT_COUNT ? gSave->stats[stat] : 0; }

// SaveGame.IsLevelCompleted
static bool levelCompleted(const char* stage)
{
	for (int i = 0; i < gSave->levelCount; i++)
		if (!strncmp(gSave->levels[i].stage, stage, SAVE_NAME_LEN - 1))
			return gSave->levels[i].completionCount > 0;
	return false;
}

void achievementsUpdateStoryProgression(int stageCount)
{
	if (!gEnabled || !gSave)
		return;
	for (int i = 0; i < ACH_COUNT; i++) {
		const char* stage = kAchievements[i].stage;
		if (!stage)
			continue;
		bool done = true;
		if (!strcmp(stage, "All")) {
			for (int k = 1; k <= stageCount && done; k++) {
				char name[16];
				snprintf(name, sizeof(name), "Stage%02d", k);
				done = levelCompleted(name);
			}
		} else {
			done = levelCompleted(stage);
		}
		if (done)
			unlock(i);
	}
}

void achievementsUpdateCompleteCast(void)
{
	if (gEnabled && gSave && gSave->stats[STAT_ENDINGS_VIEWED] >= (float)gCastSize)
		unlock(ACH_COMPLETE_CAST);
}

const char* achievementId(int id) { return id >= 0 && id < ACH_COUNT ? kAchievements[id].id : ""; }
bool achievementHidden(int id) { return id >= 0 && id < ACH_COUNT && kAchievements[id].hidden; }
int achievementState(int id) { return gSave && id >= 0 && id < ACH_COUNT ? gSave->achievements[id] : ACH_LOCKED; }

// StatAchievementInfo.GetStateString while locked: its stat's value (clamped to the requirement) out of it
bool achievementProgress(int id, char* buf, int size)
{
	if (id < 0 || id >= ACH_COUNT || kAchievements[id].stat < 0 || achievementState(id) != ACH_LOCKED)
		return false;
	int req = requirement(id), value = (int)statValue(kAchievements[id].stat);
	snprintf(buf, (size_t)size, "%d/%d", value < 0 ? 0 : value > req ? req : value, req);
	return true;
}

bool achievementsTakeDirty(void)
{
	bool d = gDirty;
	gDirty = false;
	return d;
}
