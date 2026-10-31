// The achievements and the stats they count (AchievementManager and StatsManager, AchievementData.ACHIEVEMENTS):
// kept in the save. With no save bound (the tests), nothing is kept: the simulation never reads them.
#pragma once
#include <stdbool.h>

struct SaveGame;

// AchievementID
enum {
	ACH_SPECIAL_REPORT, ACH_PIPED_PIEPER, ACH_BUFFOONS, ACH_EMPIRE_STRIKES, ACH_WHOS_GOING_TO, ACH_COMPLETE_SEASON,
	ACH_COMPLETE_CAST, ACH_CLASSIC_COUCH, ACH_LIKE_THE_OLD_DAYS, ACH_MASTER_OF_ONE, ACH_MOST_FEARSOME, ACH_TEAMWORK,
	ACH_KIND_BROTHER, ACH_SHARING_IS_CARING, ACH_BIGGEST_FAN, ACH_MULTITASKER, ACH_BEWARE_LAWBREAKERS, ACH_ELEPHANT,
	ACH_INEFFECTIVE, ACH_BUTTON_MASHER, ACH_AB, ACH_MODE7, ACH_COWABUNGA, ACH_COME_ON, ACH_WHO_NEEDS_A_DOCK,
	ACH_PIZZA_TIME, ACH_ANTIQUE_STORE, ACH_NO_NEED_MUTAGEN, ACH_GETTING_ALONG, ACH_RETURN_SENDER,
	ACH_COUNT
};

// StatID (StatsData.STAT_INFO, then GameStats.GAMESTAT_INFO)
enum {
	STAT_TIME_PLAYED, STAT_DEATHS, STAT_PIZZAS_EATEN, STAT_BREAKABLES_DESTROYED, STAT_ENEMIES_TOSSED_AT_SCREEN,
	STAT_CAMEOS_FREED, STAT_ENDINGS_VIEWED, STAT_KICKFLIPS_ON_CHEAPSKATE, STAT_PROJECTILES_DEFLECTED,
	STAT_HEROES_MAXED_OUT, STAT_COLLECTIBLES_PICKED_UP, STAT_TEAM_ATTACKS_PERFORMED, STAT_SIDE_MISSIONS_COMPLETED,
	STAT_COUNT
};

// LockState
enum { ACH_LOCKED, ACH_UNLOCKED, ACH_JUST_UNLOCKED };

// The save they're kept in (NULL: none)
void achievementsBind(struct SaveGame* save);
// CompleteCastAchievementInfo.Init: its requirement, the characters there are (the DLCs' with their files only)
void achievementsSetCastSize(int count);
// CanUnlockAchievements and CanUpdateStats (both off for the How To Play)
void achievementsSetEnabled(bool enabled);
bool achievementsEnabled(void);

// UnlockAchievement / UnlockAchievementAll (the one save)
void achievementUnlock(int id);
// IncrementStatForSave, then the stats' achievements checked (message 18: UpdateAchievements(StatAchievementInfo))
void statIncrement(int stat, float increment);
// The Update*Achievement helpers: the stat raised to a count it's under (by the difference, as above)
void statCatchUp(int stat, int count);
float statValue(int stat);

// UpdateAchievements(StoryProgressionAchievementInfo): a stage's (or, CompleteSeason's, all `stageCount`) completed in
// the save
void achievementsUpdateStoryProgression(int stageCount);
// UpdateAchievements(CompleteCastAchievementInfo)
void achievementsUpdateCompleteCast(void);

// The Dojo's: an achievement's id ("SpecialReport"), whether it's hidden while locked, its lock state, and a stat
// one's status while locked ("12/20"; false for the others: then mnuChallengeCompleted once unlocked, else nothing)
const char* achievementId(int id);
bool        achievementHidden(int id);
int         achievementState(int id);
bool        achievementProgress(int id, char* buf, int size);

// Whether the save changed since the last call (the game writes it at its next save point: the engine's own saving
// is in the background)
bool achievementsTakeDirty(void);
