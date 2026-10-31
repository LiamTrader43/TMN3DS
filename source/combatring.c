#include "combatring.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "enemy.h"
#include "player.h"
#include "settings.h"

#define VULNERABILITY_REACH_X 8.0f // Player.VulnerabilityReachX

// ParisMath.Clamp (a maximum below the minimum gives the minimum)
static float clampRange(float v, float min, float max) { return v > max ? (max < min ? min : max) : v < min ? min : v; }

static float dist2(float ax, float ay, float bx, float by)
{
	float dx = ax - bx, dy = ay - by;
	return dx * dx + dy * dy;
}

void ringInit(CombatRing* r, struct Player* owner)
{
	memset(r, 0, sizeof(*r));
	r->owner = owner;
	const float* w = gSettings.combatRingWaitSlotOffset;
	const struct { int priority, type; float dirX, ox, oy; } defs[7] = {
		{ 0, SLOT_ATTACK, -1, 0, 0 }, { 0, SLOT_ATTACK, 1, 0, 0 }, { 1, SLOT_GRAB, 0, 0, 0 },
		{ 2, SLOT_WAIT, 0, w[0] * -1.0f, w[1] * -1.0f }, { 2, SLOT_WAIT, 0, w[0] * 1.0f, w[1] * -1.0f },
		{ 2, SLOT_WAIT, 0, w[0] * -1.0f, w[1] * 1.0f }, { 2, SLOT_WAIT, 0, w[0] * 1.0f, w[1] * 1.0f },
	};
	const int ids[7] = { 0, 1, 0, 0, 1, 2, 3 };
	for (int i = 0; i < 7; i++) {
		r->slots[i] = (CombatRingSlot){ r, NULL, defs[i].priority, ids[i], defs[i].type, defs[i].dirX, { defs[i].ox, defs[i].oy } };
	}
}

void ringReset(CombatRing* r, const Scene* s)
{
	r->tokenHolderCount = 0;
	r->tokenCooldownCount = 0;
	r->tokens = gSettings.combatRingTokens[s->difficulty];
	for (int i = 0; i < 7; i++)
		r->slots[i].occupant = NULL;
}

void ringTick(CombatRing* r, const Scene* s, float dt)
{
	for (int i = r->tokenCooldownCount - 1; i >= 0; i--) {
		r->tokenCooldowns[i] -= dt;
		if (r->tokenCooldowns[i] <= 0) {
			memmove(&r->tokenCooldowns[i], &r->tokenCooldowns[i + 1], (size_t)(r->tokenCooldownCount - i - 1) * sizeof(float));
			r->tokenCooldownCount--;
		}
	}
	if (s->camera)
		r->combatBounds = rectInflate(sceneScreenZone(s), -24, -6);
}

bool ringIsFull(const CombatRing* r)
{
	for (int i = 0; i < 7; i++)
		if (!r->slots[i].occupant)
			return false;
	return true;
}

bool ringHasToken(const CombatRing* r, const Enemy* e)
{
	for (int i = 0; i < r->tokenHolderCount; i++)
		if (r->tokenHolders[i] == e)
			return true;
	return false;
}

bool ringRequestToken(CombatRing* r, Enemy* e, bool priority)
{
	if (!playerCanBeAttacked(r->owner))
		return false;
	if (ringHasToken(r, e))
		return true;
	int n = r->tokens - r->tokenHolderCount;
	if (!priority)
		n -= r->tokenCooldownCount;
	if (n > 0 && r->tokenHolderCount < RING_MAX_TOKENS) {
		r->tokenHolders[r->tokenHolderCount++] = e;
		return true;
	}
	return false;
}

void ringReleaseToken(CombatRing* r, Enemy* e, bool doCooldown)
{
	for (int i = 0; i < r->tokenHolderCount; i++) {
		if (r->tokenHolders[i] == e) {
			memmove(&r->tokenHolders[i], &r->tokenHolders[i + 1], (size_t)(r->tokenHolderCount - i - 1) * sizeof(Enemy*));
			r->tokenHolderCount--;
			break;
		}
	}
	if (!doCooldown || r->tokenCooldownCount >= RING_MAX_TOKENS)
		return;
	const Scene* s = r->owner->c.scene;
	float n = gSettings.combatRingTokenBaseCooldown[s->difficulty];
	int hp = r->owner->c.hp;
	if (hp >= 16)
		n += gSettings.combatRingTokenPlayerMaxHPCooldown;
	else if (hp >= 10)
		n += gSettings.combatRingTokenPlayerHighHPCooldown;
	else
		n = hp < 5 ? n + gSettings.combatRingTokenPlayerLowHPCooldown : n + gSettings.combatRingTokenPlayerMedHPCooldown;
	r->tokenCooldowns[r->tokenCooldownCount++] = n;
}

void ringCancelTokenCooldowns(CombatRing* r) { r->tokenCooldownCount = 0; }

bool ringIsPositionInsideCameraBounds(const CombatRing* r, const Enemy* observer, float x, float y)
{
	if (!rectContainsPoint(r->combatBounds, x, y))
		return observer && enemyIsBoss(observer) && y > (float)(r->combatBounds.y + r->combatBounds.h); // (bosses: below)
	return true;
}

static bool isGrabSlotAvailable(const CombatRing* r, const Enemy* observer)
{
	const CombatRingSlot* l = &r->slots[RING_ATTACK_LEFT], *rt = &r->slots[RING_ATTACK_RIGHT];
	if (!l->occupant || l->occupant == observer) {
		if (rt->occupant)
			return rt->occupant != observer;
		return false;
	}
	return true;
}

Vec3 slotPosition(const CombatRingSlot* slot, const Scene* s, const Enemy* observer)
{
	Vec3 g = playerGroundPosition(slot->ring->owner, s);
	switch (slot->type) {
	case SLOT_ATTACK: {
		float min;
		if (enemyAttackReachXMin(observer, &min)) {
			// AttackSlot.GetPosition(observer, Range): anywhere within its reach range from the owner (where the
			// observer stands, or as far inside the combat bounds as it goes)
			float a = g.x + (VULNERABILITY_REACH_X + min) * slot->dirX;
			float b = g.x + (VULNERABILITY_REACH_X + enemyCurrentAttackReachX(observer)) * slot->dirX;
			if (slot->dirX < 0) {
				float t = a;
				a = b;
				b = t;
			}
			Vec3 v = { clampRange(observer->c.obj.pos.x, a, b), g.y, g.z };
			if (enemyUseAttackReachFurthestInsideCombatBounds(observer)) {
				const Rect cb = slot->ring->combatBounds;
				v.x = slot->dirX > 0 ? clampRange((float)(cb.x + cb.w) - 0.1f, a, b) : clampRange((float)cb.x + 0.1f, a, b);
			}
			return v;
		}
		float k = (VULNERABILITY_REACH_X + enemyCurrentAttackReachX(observer)) * slot->dirX;
		return (Vec3){ g.x + 1.0f * k, g.y + 0.0f * k, g.z + 0.0f * k };
	}
	case SLOT_GRAB: {
		float dir = !(observer->c.obj.pos.x < g.x) ? 1.0f : -1.0f;
		const CharClass* oc = observer->c.cls, *pc = slot->ring->owner->c.cls;
		float vx = oc->grabReach[0] / 2.0f + pc->grabZone[0] / 2.0f, vy = oc->grabReach[1] / 2.0f + pc->grabZone[1] / 2.0f;
		vx *= dir;
		vy = -vy;
		return (Vec3){ g.x + vx, g.y + vy, g.z + g.z };
	}
	default:
		return (Vec3){ g.x + slot->offset[0], g.y + slot->offset[1], g.z + 0 };
	}
}

bool slotIsBlockedFor(const CombatRingSlot* slot, Scene* s, const Enemy* observer)
{
	Vec3 v = slotPosition(slot, s, observer);
	if (!ringIsPositionInsideCameraBounds(slot->ring, observer, v.x, v.y - v.z))
		return true;
	if (enemyIgnorePathFindingHeight(observer))
		return false;
	uint16_t flags;
	bool empty;
	int16_t h = physicsFindFloor(s->map, observer->c.box, v.x, v.y, &flags, &empty);
	if (!(flags & (s->allowSpawningOverPits ? 0x0300 : 0x0100))) // FLOOR (and PIT when the scene allows spawning over them)
		return true;
	const Character* owner = &slot->ring->owner->c;
	int16_t oh = physicsHeightAt(s->map, owner->obj.pos.x, owner->obj.pos.y, NULL);
	if ((float)abs(h - oh) > gSettings.enemyReachableHeight)
		return true;
	// (The counter-threat check never applies offline.) How To Play: only the attack slot on its right, no grab slot,
	// unless the sequence lets enemies at its back
	const struct Player* pl = slot->ring->owner;
	if (pl->htp.active && !pl->htp.allowBackAttacks &&
	    ((slot->type == SLOT_ATTACK && slot != &slot->ring->slots[RING_ATTACK_RIGHT]) || slot->type == SLOT_GRAB))
		return true;
	return false;
}

bool ringTryAcquireBestSlot(CombatRing* r, Scene* s, Enemy* observer, int requestedTypes)
{
	float best = FLT_MAX;
	int bestIndex = -1;
	CombatRingSlot* bestSlot = NULL;
	Enemy* bestOccupant = NULL;
	for (int i = 0; i < 7; i++) {
		CombatRingSlot* slot = &r->slots[i];
		if (slotIsBlockedFor(slot, s, observer) || (requestedTypes & slot->type) != slot->type ||
		    (i == RING_GRAB && (!observer->data->e.canAcquireGrabSlot || !isGrabSlotAvailable(r, observer))))
			continue;
		Enemy* occupant = slot->occupant;
		Vec3 p = slotPosition(slot, s, observer);
		float d = dist2(observer->c.obj.pos.x, observer->c.obj.pos.y, p.x, p.y);
		if (!occupant || occupant == observer) {
			if (!bestSlot || slot->priority < bestSlot->priority || (slot->priority == bestSlot->priority && d < best)) {
				best = d;
				bestSlot = slot;
				bestIndex = i;
				bestOccupant = occupant;
			}
			continue;
		}
		float occupantDist = (float)sqrt((double)dist2(occupant->c.obj.pos.x, occupant->c.obj.pos.y, p.x, p.y));
		double myDist = sqrt((double)d);
		if (!ringHasToken(r, occupant) && (!bestSlot || slot->priority <= bestSlot->priority) &&
		    myDist < (double)(occupantDist - 20.0f) && d < best) {
			best = d;
			bestSlot = slot;
			bestIndex = i;
			bestOccupant = occupant;
		}
	}
	if (bestIndex >= 0) {
		CombatRingSlot* slot = &r->slots[bestIndex];
		if (!bestOccupant) {
			enemyAcquireSlot(observer, s, slot);
		} else if (bestOccupant != observer) {
			enemyReleaseSlot(bestOccupant, s, slot);
			enemyAcquireSlot(observer, s, slot);
		}
		return true;
	}
	enemyReleaseCurrentSlot(observer, s);
	return false;
}

bool ringValidateSeekDestinationAngle(const CombatRing* r, const Enemy* requester, float x, float y)
{
	Vec3 o = r->owner->c.obj.pos, q = requester->c.obj.pos;
	float ax = o.x - q.x, ay = o.y - q.y, bx = x - q.x, by = y - q.y;
	if (bx * bx + by * by < ax * ax + ay * ay)
		return true;
	return fabsf(parisAngleBetween(ax, ay, bx, by)) > 0.3926991f; // pi / 8
}

static bool farFromSlot(const CombatRing* r, const Scene* s, int slotIndex, float x, float y, float minDist2)
{
	const CombatRingSlot* slot = &r->slots[slotIndex];
	if (!slot->occupant)
		return true;
	Vec3 p = slotPosition(slot, s, slot->occupant);
	return !(dist2(p.x, p.y, x, y) < minDist2);
}

bool ringGetBuzzPosition(CombatRing* r, Scene* s, Enemy* requester, bool onlyFacingRequester, float* outX, float* outY)
{
	Vec3 o = r->owner->c.obj.pos, q = requester->c.obj.pos;
	Rect range = rectOffset(gSettings.combatRingBuzzArea, (int)o.x, (int)o.y);
	if (onlyFacingRequester) {
		if (requester->c.obj.flipped) {
			if ((float)(range.x + range.w) > q.x)
				range.w -= (int)((float)(range.x + range.w) - q.x);
		} else if ((float)range.x < q.x) {
			int n = (int)(q.x - (float)range.x);
			range.x += n;
			range.w -= n;
		}
	}
	float slots2 = gSettings.combatRingBuzzMinDistFromOtherSlots * gSettings.combatRingBuzzMinDistFromOtherSlots;
	float owner2 = gSettings.combatRingBuzzMinDistFromOwner * gSettings.combatRingBuzzMinDistFromOwner;
	for (int i = 0; i < 16; i++) {
		// Rectangle.GetRandom: X then Y, each inclusive of both edges.
		float x = (float)sceneRandomInt(s, "CombatRing.GetBuzzPosition", range.x, range.x + range.w);
		float y = (float)sceneRandomInt(s, "CombatRing.GetBuzzPosition", range.y, range.y + range.h);
		if (!rectContainsPoint(r->combatBounds, x, y) || dist2(o.x, o.y, x, y) < owner2 || dist2(q.x, q.y, x, y) < owner2 ||
		    !farFromSlot(r, s, RING_ATTACK_LEFT, x, y, slots2) || !farFromSlot(r, s, RING_ATTACK_RIGHT, x, y, slots2))
			continue;
		uint16_t flags;
		bool empty;
		int16_t h = physicsFindFloor(s->map, requester->c.box, x, y, &flags, &empty);
		if (flags == 0x0100 && (float)h == q.z && ringValidateSeekDestinationAngle(r, requester, x, y) &&
		    farFromSlot(r, s, RING_WAIT_BL, x, y, slots2) && farFromSlot(r, s, RING_WAIT_BR, x, y, slots2) &&
		    farFromSlot(r, s, RING_WAIT_TL, x, y, slots2) && farFromSlot(r, s, RING_WAIT_TR, x, y, slots2)) {
			*outX = x;
			*outY = y;
			return true;
		}
	}
	return false;
}
