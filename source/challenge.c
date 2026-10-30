#include "challenge.h"

#include <string.h>

#include "combat.h"
#include "player.h"
#include "scene.h"
#include "settings.h"

void challengesStart(Challenges* ch, const LvlSettings* settings, int difficulty,
                     bool (*completedAlready)(const uint8_t guid[16]))
{
	ch->count = 0;
	for (int i = 0; i < settings->challengeCount && i < 9; i++) {
		const LvlChallenge* d = &settings->challenges[i];
		if (d->difficulty != difficulty || ch->count >= CHALLENGE_MAX)
			continue;
		Challenge* c = &ch->items[ch->count++];
		memset(c, 0, sizeof(*c));
		c->data = d;
		// ResetChallenges, then CheckAlreadyCompleted
		c->remaining = d->count;
		if (completedAlready && completedAlready(d->id)) {
			c->completed = true;
			c->remaining = 0;
		}
	}
}

// The settings' pairs of a kind (0 enemies' groups, 1 attacks' groups, 2 hurt-from types) have (a, b)
static bool hasPair(int kind, const char* a, const char* b)
{
	if (!a || !b)
		return false;
	for (int i = 0; i < gSettings.challengePairCount && i < 192; i++) {
		const LvlChallengePair* p = &gSettings.challengePairs[i];
		if (p->kind == kind && !strcmp(p->a, a) && !strcmp(p->b, b))
			return true;
	}
	return false;
}

static Challenges* challengesOf(struct Scene* s) { return s && s->story ? s->challenges : NULL; }

// OnChallengeCompleted (the Completed setter): the players' points (with the scene ready), the save, message 30
static void complete(struct Scene* s, Challenges* ch, Challenge* c)
{
	c->completed = true;
	if (!s->started)
		return;
	for (int i = 0; i < s->playerCount; i++)
		playerIncrementScore(s->players[i], gSettings.challengeCompleteScoreReward);
	if (ch->onUpdate)
		ch->onUpdate(ch->ctx, c, true);
}

// OnChallengeFailed (the Failed setter): message 30
static void fail(Challenges* ch, Challenge* c)
{
	c->failed = true;
	if (ch->onUpdate)
		ch->onUpdate(ch->ctx, c, false);
}

// The RemainingCount setter: down to 0, completed (unless it's a challenge not to let it get there)
static void setRemaining(struct Scene* s, Challenges* ch, Challenge* c, int value)
{
	c->remaining = value;
	if (value > 0)
		return; // (OnChallengeUpdated: no popup, SHOW_UPDATE is off)
	int t = c->data->type;
	if (c->data->count > 0 && t != CHALLENGE_PLAYER_GRABBED && t != CHALLENGE_HURT_FROM)
		complete(s, ch, c);
}

// The challenges still running (ProcessMessage returns for the completed and failed ones)
#define EACH(s, ch, c)                                                                                                  \
	Challenges* ch = challengesOf(s);                                                                                   \
	for (int k_ = 0; ch && k_ < ch->count; k_++)                                                                        \
		for (Challenge* c = &ch->items[k_]; c && !c->completed && !c->failed; c = NULL)

void challengesAttackResult(struct Scene* s, bool victimIsPlayer, int hpLoss, int damageType, const char* attack)
{
	bool hurt = hpLoss > 0 || damageType == DAMAGE_FREEZE || damageType == DAMAGE_PARADOX_CRYSTAL_FREEZE;
	EACH(s, ch, c) {
		int t = c->data->type;
		if (t == CHALLENGE_LEVEL_UNHARMED && victimIsPlayer && hurt) {
			fail(ch, c);
		} else if (t == CHALLENGE_HURT_FROM && victimIsPlayer && hurt) {
			if (attack && attack[0] && hasPair(2, c->data->item1, attack)) {
				setRemaining(s, ch, c, c->remaining - 1);
				if (c->remaining <= 0)
					fail(ch, c);
			}
		} else if (t == CHALLENGE_PERFORM_ACTIONS) {
			if (attack && attack[0] && hasPair(1, c->data->item1, attack))
				setRemaining(s, ch, c, c->remaining - 1);
		}
	}
}

void challengesThrown(struct Scene* s, const char* attack)
{
	EACH(s, ch, c) {
		if (c->data->type == CHALLENGE_PERFORM_ACTIONS && attack && attack[0] && hasPair(1, c->data->item1, attack))
			setRemaining(s, ch, c, c->remaining - 1);
	}
}

void challengesEnemyDefeated(struct Scene* s, const void* victim, const char* victimClass, const char* attack)
{
	if (!victim || !attack)
		return;
	EACH(s, ch, c) {
		int t = c->data->type;
		if (t == CHALLENGE_DEFEAT_ENEMIES) {
			bool counted = false;
			for (int i = 0; i < c->defeatedCount; i++)
				counted |= c->defeated[i] == victim;
			if (hasPair(0, c->data->item1, victimClass) && hasPair(1, c->data->item2, attack) && !counted) {
				if (c->defeatedCount < (int)(sizeof(c->defeated) / sizeof(c->defeated[0])))
					c->defeated[c->defeatedCount++] = victim;
				setRemaining(s, ch, c, c->remaining - 1);
			}
		} else if (t == CHALLENGE_DEFEAT_ENEMIES_USING_ATTACK) {
			if (hasPair(2, c->data->item2, attack))
				setRemaining(s, ch, c, c->remaining - 1);
		}
	}
}

void challengesPlayerAction(struct Scene* s, const char* action)
{
	EACH(s, ch, c) {
		if (c->data->type == CHALLENGE_LEVEL_NO_SPECIAL && !strcmp(action, "SpecialAttack"))
			fail(ch, c);
		if (!c->failed && c->data->type == CHALLENGE_PERFORM_ACTIONS && !strcmp(action, c->data->item1))
			setRemaining(s, ch, c, c->remaining - 1);
	}
}

void challengesPlayerFellInPit(struct Scene* s)
{
	EACH(s, ch, c) {
		if (c->data->type == CHALLENGE_LEVEL_NO_FALLING_IN_PIT)
			fail(ch, c);
	}
}

void challengesEnemyInPit(struct Scene* s)
{
	EACH(s, ch, c) {
		if (c->data->type == CHALLENGE_TOSS_ENEMIES_IN_PIT)
			setRemaining(s, ch, c, c->remaining - 1);
	}
}

void challengesPlayerGrabbed(struct Scene* s)
{
	EACH(s, ch, c) {
		if (c->data->type == CHALLENGE_PLAYER_GRABBED) {
			setRemaining(s, ch, c, c->remaining - 1);
			if (c->remaining <= 0)
				fail(ch, c);
		}
	}
}

void challengesTossBreak(struct Scene* s, const char* breakableName)
{
	if (!breakableName)
		return;
	size_t n = strcspn(breakableName, "_"); // (its name up to the first underscore)
	EACH(s, ch, c) {
		if (c->data->type == CHALLENGE_TOSS_BREAK && strlen(c->data->item1) == n && !strncmp(breakableName, c->data->item1, n))
			setRemaining(s, ch, c, c->remaining - 1);
	}
}

void challengesLevelCompleted(struct Scene* s)
{
	EACH(s, ch, c) {
		int t = c->data->type; // (LevelUnharmed, LevelNoSpecial, LevelNoFallingInPit, PlayerGrabbed, HurtFrom)
		if ((unsigned)(t - 3) <= 2u || (unsigned)(t - 7) <= 1u)
			complete(s, ch, c);
	}
}
