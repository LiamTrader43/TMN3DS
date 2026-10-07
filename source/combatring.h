// The game's CombatRing: the positions around a player that enemies take up (two attack slots, a grab
// slot and four waiting slots) and the attack tokens that limit how many enemies attack at once.
// Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "combat.h"
#include "scene.h"

struct Character;
struct Enemy;
struct Player;

// CombatRingSlotType
enum { SLOT_ATTACK = 1, SLOT_GRAB = 2, SLOT_WAIT = 4, SLOT_CROWD = 8 };

typedef struct CombatRing CombatRing;

typedef struct {
	CombatRing*   ring;
	struct Enemy* occupant;
	int           priority;
	int           id;
	int           type;      // SLOT_*
	float         dirX;      // attack slots
	float         offset[2]; // wait slots
} CombatRingSlot;

#define RING_MAX_TOKENS 16

struct CombatRing {
	struct Player*  owner;
	CombatRingSlot  slots[7]; // attack left, attack right, grab, wait TL, TR, BL, BR
	int             tokens;
	struct Enemy*   tokenHolders[RING_MAX_TOKENS];
	int             tokenHolderCount;
	float           tokenCooldowns[RING_MAX_TOKENS];
	int             tokenCooldownCount;
	Rect            combatBounds;
};

enum { RING_ATTACK_LEFT, RING_ATTACK_RIGHT, RING_GRAB, RING_WAIT_TL, RING_WAIT_TR, RING_WAIT_BL, RING_WAIT_BR };

void ringInit(CombatRing* r, struct Player* owner);
void ringReset(CombatRing* r, const Scene* s);
void ringTick(CombatRing* r, const Scene* s, float dt);
bool ringIsFull(const CombatRing* r);
bool ringHasToken(const CombatRing* r, const struct Enemy* e);
bool ringRequestToken(CombatRing* r, struct Enemy* e, bool priority);
void ringReleaseToken(CombatRing* r, struct Enemy* e, bool doCooldown);
void ringCancelTokenCooldowns(CombatRing* r);
bool ringTryAcquireBestSlot(CombatRing* r, Scene* s, struct Enemy* observer, int requestedTypes);
bool ringIsPositionInsideCameraBounds(const CombatRing* r, const struct Enemy* observer, float x, float y);
bool ringValidateSeekDestinationAngle(const CombatRing* r, const struct Enemy* requester, float x, float y);
// GetBuzzPosition: a random spot around the owner to hover at; false if none found.
bool ringGetBuzzPosition(CombatRing* r, Scene* s, struct Enemy* requester, bool onlyFacingRequester, float* x, float* y);

// CombatRingSlot.GetPosition (for this observer) and IsBlockedFor.
Vec3 slotPosition(const CombatRingSlot* slot, const Scene* s, const struct Enemy* observer);
bool slotIsBlockedFor(const CombatRingSlot* slot, Scene* s, const struct Enemy* observer);
