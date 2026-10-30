// Story mode's challenges (ChallengeInfo, the current stage's for the game's difficulty: StageData.GetChallenges): each
// counts the messages it listens to (enemies defeated with some attacks, actions, getting hurt or grabbed, falling...)
// until it's completed (points for the players, saved) or failed. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "../include/level_format.h"

struct Scene;
struct Character;

#define CHALLENGE_MAX 3 // (StageData's per difficulty)

typedef struct {
	const LvlChallenge* data;
	int                 remaining;      // RemainingCount
	bool                completed, failed;
	const void*         defeated[48];   // enemiesDefeated: the characters counted already
	int                 defeatedCount;
} Challenge;

typedef struct Challenges {
	Challenge items[CHALLENGE_MAX];
	int       count;
	// Message 30 (ChallengeUpdate: completed or failed), for the HUD's popup and the save (a completed one's GUID)
	void (*onUpdate)(void* ctx, const Challenge* c, bool completed);
	void* ctx;
} Challenges;

// GameInfo.StartStage in story mode: the level's challenges for that difficulty, reset (ResetChallenges), those the
// save has completed already completed (CheckAlreadyCompleted: completedAlready(guid), NULL for none)
void challengesStart(Challenges* ch, const LvlSettings* settings, int difficulty,
                     bool (*completedAlready)(const uint8_t guid[16]));

// The messages (ChallengeInfo.ProcessMessage), each for the scene's challenges (none: nothing happens)
// 27 AttackResult: the victim (a player?), its HP lost, its damage type (DAMAGE_*), the attack's name
void challengesAttackResult(struct Scene* s, bool victimIsPlayer, int hpLoss, int damageType, const char* attack);
// 28 CharacterThrown (a shoulder throw): its attack's name
void challengesThrown(struct Scene* s, const char* attack);
// 29 ChallengeAttack: an enemy defeated (its class name), by that attack (NULL: none)
void challengesEnemyDefeated(struct Scene* s, const void* victim, const char* victimClass, const char* attack);
// 31 PlayerAction: "SpecialAttack", "QuickStand", "EscapeRoll", "FlingSlam", "FlingToss"...
void challengesPlayerAction(struct Scene* s, const char* action);
// 37: a player fell in a pit; 38: an enemy tossed into one; 39: a player grabbed
void challengesPlayerFellInPit(struct Scene* s);
void challengesEnemyInPit(struct Scene* s);
void challengesPlayerGrabbed(struct Scene* s);
// 41: a breakable broken by a toss (its name)
void challengesTossBreak(struct Scene* s, const char* breakableName);
// 74 LevelCompleted: the ones that were only not to be failed, completed
void challengesLevelCompleted(struct Scene* s);
