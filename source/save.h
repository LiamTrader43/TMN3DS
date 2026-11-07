// Story mode's save (SaveGame: the story part of the game's save, in the port's own format on the SD card).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SAVE_MAX_HEROES 16 // (CharacterManager's characters)
#define SAVE_MAX_LEVELS 20 // (StageList's stages)
#define SAVE_MAX_IDS    16 // (a stage's challenges, cameos or collectibles; the cameos revealed, the side missions)
#define SAVE_NAME_LEN   16
#define SAVE_MAX_ACHIEVEMENTS 32 // (AchievementData.ACHIEVEMENTS: 30)
#define SAVE_MAX_STATS        16 // (StatsManager's stats: 13)
#define SAVE_SURVIVAL_DIMENSIONS 6 // (HeroInfo.SurvivalCrystals)

typedef struct {
	uint8_t b[16];
} SaveGuid;

// SaveGameLevelInfo: a stage played in story mode
typedef struct {
	char     stage[SAVE_NAME_LEN]; // StageName (StageData.Name: "Stage01")
	int32_t  completionCount;
	float    bestTime;             // SaveGame.INVALID_TIME (-1): none
	uint8_t  challengeCount, cameoCount, collectibleCount, reserved;
	SaveGuid challenges[SAVE_MAX_IDS], cameos[SAVE_MAX_IDS], collectibles[SAVE_MAX_IDS];
} SaveLevelInfo;

// HeroInfo.Lockstate, as LockState + 1: 0 for one never set (a save from before it was kept, or a hero not in the save
// yet: SaveGame.ResetHeroProgression's, locked with an unlock condition, else unlocked)
enum { HERO_LOCK_DEFAULT, HERO_LOCKED, HERO_UNLOCKED, HERO_JUST_UNLOCKED };

// HeroInfo (story mode's part): a character's score, power level and lock, by its internal name
typedef struct {
	char    name[SAVE_NAME_LEN];
	int32_t score, powerLevel;
	uint8_t endingViewed, lockState, reserved[2];
} SaveHero;

typedef struct SaveGame {
	char          magic[4];
	uint32_t      version;
	int32_t       storyDifficulty;       // SaveGame.StoryDifficulty (0 easy, 1 normal, 2 hard)
	int32_t       hasSeenHowToPlayStory;
	char          lastStagePlayed[SAVE_NAME_LEN];
	SaveGuid      lastVisitedWaypoint;
	int32_t       heroCount, levelCount;
	SaveHero      heroes[SAVE_MAX_HEROES];
	SaveLevelInfo levels[SAVE_MAX_LEVELS];
	// (version 2: the side missions) The cameos found and shown on the world map since (UnlockedSideMissionNPCs: the
	// found ones not among them are UnlockedSideMissionNPCsToReveal), the side missions completed
	// (CompletedSideMissions) and the ones whose collectibles are all found, not shown on the map yet
	// (RedeemableSideMissionsToReveal). The collectibles found are the levels' records (PickedUpSideMissionCollectibles).
	// Then HasSeenHowToPlayArcade (its byte 0 in the saves before it: not seen yet).
	uint8_t       revealedCameoCount, completedSideCount, redeemableCount, hasSeenHowToPlayArcade;
	SaveGuid      revealedCameos[SAVE_MAX_IDS], completedSide[SAVE_MAX_IDS], redeemable[SAVE_MAX_IDS];
	// (version 3: StatsAchievementsSave's) Each achievement's LockState (achievements.h's ids), then the stats' values
	// (its StatIDs)
	uint8_t       achievements[SAVE_MAX_ACHIEVEMENTS];
	float         stats[SAVE_MAX_STATS];
	// (version 4: survival) SaveGame.HighestSurvivalLevel, then each hero's HeroInfo.SurvivalCrystals (heroes[]'s order:
	// a crystal count per dimension, DimensionNumber - 1)
	int32_t       highestSurvivalLevel;
	uint8_t       survivalCrystals[SAVE_MAX_HEROES][SAVE_SURVIVAL_DIMENSIONS];
} SaveGame;

// The save, read from the SD card at the first use (a fresh one if there's none)
SaveGame* saveGet(void);
// Writes it to the SD card (SaveSystem's RequestSave); false if it couldn't
bool saveWrite(void);
// ...during play: a copy of it, written by a thread of its own as the game goes on (no hitch on the game's frames)
void saveWriteLater(void);
// SaveSystem.Saving for the saving icon: a write going on now, or one made since the last time this was asked
bool saveWasWriting(void);
// SaveGame.ResetStory: the stages' progress and the story's settings (the heroes' power levels stay)
void saveResetStory(SaveGame* s);
// SaveGame.ResetHeroProgression: every hero back to a score and power level of 0
void saveResetHeroes(SaveGame* s);
// The hero of that internal name (added if it isn't there yet; NULL if there's no room)
SaveHero* saveHero(SaveGame* s, const char* name);
// That hero's survival crystals (HeroInfo.SurvivalCrystals, SAVE_SURVIVAL_DIMENSIONS of them; NULL if there's no room),
// and HeroInfo.GetSurvivalCrystalTotal
uint8_t* saveHeroCrystals(SaveGame* s, const char* name);
int saveHeroCrystalTotal(SaveGame* s, const char* name);
// SaveGame.GetLevelInfo / GetOrCreateLevelInfo
SaveLevelInfo* saveLevelInfo(SaveGame* s, const char* stage);
SaveLevelInfo* saveLevelInfoOrCreate(SaveGame* s, const char* stage);
// Whether a list of a level's GUIDs has one, and adding one (false if it was there or there's no room)
bool saveHasGuid(const SaveGuid* list, int count, const SaveGuid* g);
bool saveAddGuid(SaveGuid* list, uint8_t* count, const SaveGuid* g);
// Taking one out of such a list (the others' order kept)
void saveRemoveGuid(SaveGuid* list, uint8_t* count, const SaveGuid* g);
