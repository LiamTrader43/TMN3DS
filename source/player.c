#include "player.h"

#include <ctype.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "achievements.h"
#include "autoscroll.h"
#include "breakable.h"
#include "challenge.h"
#include "enemy.h"
#include "fx.h"
#include "survival.h"
#include "hazard.h"
#include "projectile.h"
#include "cutscene.h"
#include "settings.h"
#include "stage_format.h"

static void setNP(struct Player* p, int np);
static void startSpecialActivation(struct Player* p);
static void superFlyingKickOnAttackOutcome(struct Player* p, const AttackResult* r);
static void superFlyingKickOnAnimationEvent(struct Player* p, const char* event);
static void tickDonatelloVictims(struct Player* p, float dt);

enum { BUFFER_ATTACK, BUFFER_SPECIAL, BUFFER_JUMP, BUFFER_BACKFLIP, BUFFER_TAUNT, BUFFER_PAUSE };
// Player.AttackMovementType
enum {
	MOVE_NONE, MOVE_INITIALLY_MOVING, MOVE_FIRST_TIME_MOVING, MOVE_MOVING, MOVE_INITIALLY_NOT_MOVING,
	MOVE_FIRST_TIME_NOT_MOVING, MOVE_NOT_MOVING,
};

typedef struct {
	float x, y;
} Vec2;

// What a frame's logic can see besides the player.
typedef struct {
	Player*               p;
	const PlayerInput*    in;   // NULL outside a frame (spawning)
	const CollisionMap*   map;
	StageCamera*          cam;
} Ctx;

static void changeState(Ctx* c, uint8_t state);
static Scene* S(const Player* p) { return p->c.scene; }
// (survival's mutation: mutation.inl)
static bool mutApplied(const Player* p);
static bool mutAttackState(const Player* p);
static bool mutRecognizedState(const Player* p);
static bool mutShowsAnimator(const Player* p);
static void mutPlayerTick(Player* p, float dt);
static void mutPlayerTickEnd(Player* p, float dt);
static void mutSelectStartState(Player* p);
static void stateMutationAttack(Ctx* c, int step, float dt);
static void stateMutationHitWall(Ctx* c, int step, float dt);
static void stateMutationPose(Ctx* c, int step, float dt);
static void stateMutationMorph(Ctx* c, int step, float dt);
static bool mutShootProjectileAttack(Player* p, const AttackStats* attack);
static void mutSubRun(Player* p, uint8_t st, int step, float dt);
static void startMutationAttack(Player* p, const AttackStats* attack);
static bool mutBeforeHurt(Player* p);
static void notifyDeactivateMutation(Player* p, bool animateMorph);
static float mutWalkSpeed(const Player* p);
static float mutRunSpeed(const Player* p);
static bool cvtOwnBoxFlipped(const Character* c);
static const AttackList* mutAttacks(const Player* p);
static void playerKill(Ctx* c);
static float playerDiveKickGravity(const Player* p);
static float playerSuperDiveKickGravity(const Player* p);
static float playerFlyingGuillotineGravity(const Player* p);
static float playerRisingKickAccel(const Player* p);
// CurrentWalkSpeed / CurrentRunSpeed / CurrentWalkAcceleration / CurrentWalkDeceleration: a mutation's own
static float curWalkSpeed(const Player* p);
static float curRunSpeed(const Player* p);
static Vec2 curWalkAccel(const Player* p);
static void mutOnDiveBounce(Player* p);
static void mutOnStateIdle(Player* p, int step);
static void mutOnStateWalk(Player* p, int step);
static void mutOnStateSprint(Ctx* c, int step, float dt);
static void mutOnStateJump(Player* p, int step);
static void mutOnStateFall(Player* p, int step);
static void mutOnStateLand(Player* p, int step);
static void mutOnStateKnockdownFall(Player* p, int step);
static void mutOnStateGetUp(Player* p, int step);
static void mutOnStateHurt(Player* p, int step);
static void mutOnStateIdleAnim(Player* p, int step);
static void mutOnStateCelebration(Player* p, int step);
static bool sprintOnAnalogFlick(const Player* p);
static bool autoBackAttack(const Player* p) { return p->controls ? p->controls->autoBackAttack != 0 : gAutoBackAttack; }
static bool grabEscapeMash(const Player* p) { return p->controls ? p->controls->grabEscapeMash != 0 : gGrabEscapeMash; }
static bool shouldDoBackKickAttack(Player* p);
#define ATTACK_SLOT_MUTATION (-2) // (CurrentPlayerAttack: a mutation's attack, in c.currentAttack)
static Ctx ctxOf(Player* p) { return (Ctx){ p, p->in, p->c.scene->map, p->c.scene->camera }; }

// The body's camera collision (CollisionMask's CAMERA flag).
static void setCollideWithCamera(Player* p, bool on)
{
	if (on)
		p->c.collisionMask |= COL_CAMERA;
	else
		p->c.collisionMask &= (uint16_t)~COL_CAMERA;
}

// The attack slot, and with it Character.CurrentAttack.
static void setAttackSlot(Player* p, int slot)
{
	p->currentAttack = slot;
	p->c.currentAttack = slot >= 0 && slot < TCHR_ATTACK_COUNT ? p->attackStats[slot] : NULL;
}

static const AttackStats* mutAirAttack(const Player* p)
{
	return p->mutation.dive ? p->mutation.dive : p->mutation.standardAir ? p->mutation.standardAir : p->mutation.standard;
}

// (CurrentPlayerAttack = a mutation's attack)
static void setAttackOverride(Player* p, const AttackStats* a)
{
	p->currentAttack = ATTACK_SLOT_MUTATION;
	p->c.currentAttack = a;
}

static bool isMondo(const Player* p) { return p->chr->kind == TCHR_KIND_MONDO; }
static float signf(float v) { return (float)((v > 0) - (v < 0)); }
static int hValue(const Player* p) { return p->c.obj.flipped ? -1 : 1; }
static bool animIs(const Player* p, const char* name) { return strcmp(animatorName(&p->c.anim), name) == 0; }

static Vec2 normalize(Vec2 v)
{
	float s = 1.0f / sqrtf(v.x * v.x + v.y * v.y);
	return (Vec2){ v.x * s, v.y * s };
}

// ---- Input ----

static bool isDoingRoomExit(const Player* p) { return p->roomExit != NULL; }
bool playerIsDoingRoomExit(const Player* p) { return isDoingRoomExit(p); }

PlayerCarry playerSaveCarry(const Player* p)
{
	// (its info's HP is its own; a mutation's apart)
	bool m = p->mutationHPActive;
	return (PlayerCarry){ m ? p->normalHP : p->c.hp, m ? p->normalMaxHP : p->c.maxHP, p->np, p->ninjaPowerStacks, p->lifeCount,
	                      p->score, p->comboPoints, p->totalHitCount, p->longestStreak, p->enemiesDefeated,
	                      p->comboPointsExpirationTimer, p->timeInAir, p->timeSprinting, p->loadedMutationIndex,
	                      p->activeMutationIndex, m ? p->c.hp : p->mutationHP, m ? p->c.maxHP : p->mutationMaxHP,
	                      false, p->c.pbSpeedFactor, p->isDoingQuickStand, p->maxNPStacks, p->powerLevel,
	                      p->enemiesThrown, p->totalDamageTaken, p->totalPickupsCollected, p->totalDestroyedObjects,
	                      p->totalTimeIdle, p->finalHitOnBoss, p->c.startingJumpHeight };
}

// Player.LoadPlayerInfo in story mode: the unlocks of the power levels the hero has (else its arcade ones)
static void loadPowerLevelUnlocks(Player* p)
{
	p->unlockedSpecialAir = p->unlockedSpecialDodge = p->unlockedRadicalMode = false;
	for (int i = 1; i <= p->powerLevel && i <= gSettings.powerLevelCount; i++)
		switch (gSettings.powerLevels[i - 1].bonusType) {
		case POWER_BONUS_SPECIAL_ATTACK_AIR:   p->unlockedSpecialAir = true; break;
		case POWER_BONUS_SPECIAL_ATTACK_DODGE: p->unlockedSpecialDodge = true; break;
		case POWER_BONUS_RADICAL_MODE:         p->unlockedRadicalMode = true; break;
		}
}

void playerApplyCarry(Player* p, const PlayerCarry* k)
{
	p->maxNPStacks = k->maxNPStacks;
	p->powerLevel = k->powerLevel;
	if (S(p)->story)
		loadPowerLevelUnlocks(p);
	p->c.hp = k->hp;
	p->c.maxHP = k->maxHP;
	p->loadedMutationIndex = k->loadedMutationIndex;
	p->activeMutationIndex = k->activeMutationIndex;
	p->mutationHP = k->mutationHP;
	p->mutationMaxHP = k->mutationMaxHP;
	p->np = k->np;
	p->ninjaPowerStacks = k->ninjaPowerStacks;
	p->lifeCount = k->lifeCount;
	p->score = k->score;
	p->comboPoints = k->comboPoints;
	p->totalHitCount = k->totalHitCount;
	p->longestStreak = k->longestStreak;
	p->enemiesDefeated = k->enemiesDefeated;
	p->comboPointsExpirationTimer = k->comboPointsExpirationTimer;
	p->timeInAir = k->timeInAir;
	p->timeSprinting = k->timeSprinting;
	p->enemiesThrown = k->enemiesThrown;
	p->totalDamageTaken = k->totalDamageTaken;
	p->totalPickupsCollected = k->totalPickupsCollected;
	p->totalDestroyedObjects = k->totalDestroyedObjects;
	p->totalTimeIdle = k->totalTimeIdle;
	p->finalHitOnBoss = k->finalHitOnBoss;
	if (k->keepsPushback) {
		p->c.pbSpeedFactor = k->pushbackSpeedFactor;
		p->isDoingQuickStand = k->isDoingQuickStand;
		p->c.startingJumpHeight = k->startingJumpHeight; // (Character._startingJumpHeight: no Reset clears it)
	}
}

// Player.SetupRoomExitStep: a random spot in the next step's zone ahead of it (or the last step's)
static void setupRoomExitStep(Player* p)
{
	const LvlRoomExit* x = p->roomExit;
	if (!x)
		return;
	if (x->stepCount == 0) {
		const CollisionMap* m = p->c.scene->map;
		p->roomExitTarget[0] = (float)(m->width * m->tileSize) + 100.0f; // (PlayfieldSize.X + 100)
		p->roomExitTarget[1] = p->c.obj.pos.y;
		return;
	}
	for (int i = p->roomExitStep; i < x->stepCount; i++) {
		Rect z = x->steps[i].zone; // Rectangle.GetRandom
		float rx = (float)sceneRandomInt(p->c.scene, "Player.SetupRoomExitStep", z.x, z.x + z.w);
		float ry = (float)sceneRandomInt(p->c.scene, "Player.SetupRoomExitStep", z.y, z.y + z.h);
		if (i == x->stepCount - 1 || rx > p->c.obj.pos.x) {
			p->roomExitStep = i;
			p->roomExitTarget[0] = rx;
			p->roomExitTarget[1] = x->steps[i].keepPreviousY ? p->c.obj.pos.y : ry;
			break;
		}
	}
}

void playerStartRoomExit(Player* p, const LvlRoomExit* exit, float delay01)
{
	if (!(exit->roomExitDelay > 0))
		return;
	float d = delay01 < 0 ? 0 : delay01 > 1 ? 1 : delay01;
	p->roomExitStartTimer = (float)(0.5 + (0.699999988079071 - 0.5) * (double)d); // ParisMath.Lerp(0.5, 0.7, d)
	p->roomExit = exit;
	p->roomExitStep = 0;
	setupRoomExitStep(p);
	p->c.collideWithBoundaryX = false;
}

// Player.GetDirection: stick plus d-pad, normalized, with +y down the screen. Leaving the room, its way to the exit's
// next spot (never back left).
static Vec2 getDirection(const Ctx* c)
{
	Player* p = c->p;
	if (isDoingRoomExit(p)) {
		const LvlRoomExit* x = p->roomExit;
		if (p->roomExitStartTimer > 0)
			return (Vec2){ 0, 0 };
		if (x->stepCount == 0 || p->roomExitStep == x->stepCount - 1) {
			float dx = p->roomExitTarget[0] - p->c.obj.pos.x, dy = p->roomExitTarget[1] - p->c.obj.pos.y;
			if (sqrtf(dx * dx + dy * dy) < 15)
				return (Vec2){ 0, 0 };
		} else if (p->c.obj.pos.x >= p->roomExitTarget[0] && p->roomExitStep < x->stepCount - 1) {
			p->roomExitStep++;
			setupRoomExitStep(p);
		}
		Vec2 v = { p->roomExitTarget[0] - p->c.obj.pos.x, p->roomExitTarget[1] - p->c.obj.pos.y };
		if (v.x != 0 || v.y != 0) // (NormalizedOrZero)
			v = normalize(v);
		if (v.x < 0)
			v.x = 0;
		return v;
	}
	if (!c->in || c->p->currentCutscene || charIsDead(&p->c)) // (!IsKO: none while down at no health, a life left or not)
		return (Vec2){ 0, 0 };
	Vec2 d = { c->in->analogX + c->in->digitalX, c->in->analogY + c->in->digitalY };
	if (d.x == 0 && d.y == 0)
		return d;
	d.y = -d.y;
	return normalize(d);
}

static bool isZero(Vec2 v) { return v.x == 0 && v.y == 0; }
static bool held(const Ctx* c, int button) { return c->in && (c->in->held & button); }
static bool pressed(const Ctx* c, int button) { return c->in && (c->in->pressed & button); }

static bool isActionBufferActive(Player* p, int buffer, bool clear)
{
	if (p->actionBuffers[buffer] > 0) {
		if (clear)
			p->actionBuffers[buffer] = 0;
		return true;
	}
	return false;
}

// (Leaving the room: only the exit's jumps, nothing else.)
static bool shouldJump(Player* p)
{
	if (isDoingRoomExit(p))
		return p->roomExitStartTimer <= 0 && p->roomExitStep < p->roomExit->stepCount &&
		       p->roomExit->steps[p->roomExitStep].action == ROOM_EXIT_JUMP;
	return isActionBufferActive(p, BUFFER_JUMP, false);
}
static bool shouldAttack(Player* p) { return !isDoingRoomExit(p) && isActionBufferActive(p, BUFFER_ATTACK, true); }
static bool shouldBackflip(Player* p)
{
	return !isDoingRoomExit(p) && !mutApplied(p) && isActionBufferActive(p, BUFFER_BACKFLIP, true);
}
static bool shouldSlide(Player* p) { return !isDoingRoomExit(p) && !mutApplied(p) && isActionBufferActive(p, BUFFER_JUMP, false); }
static bool shouldHeavyAttack(Player* p) { return p->attackButtonHeldTimer >= p->settings->heavyAttackHoldButtonDuration; }
static bool shouldRiseKick(Player* p)
{
	return !mutApplied(p) && isActionBufferActive(p, BUFFER_JUMP, false) && isActionBufferActive(p, BUFFER_ATTACK, false);
}
// (Specials and taunts aren't ported yet: their buttons aren't read, so these never fire. The game also
// consumes these buffers when asking.)
bool playerInRadicalMode(const Player* p) { return p->radicalModeTimer > 0; }

// Player.ShouldSpecialAttack (not in radical mode: its buffer kept)
static bool shouldSpecialAttack(Player* p, bool clear)
{
	return p->radicalModeTimer <= 0 && isActionBufferActive(p, BUFFER_SPECIAL, clear);
}
static bool shouldTaunt(Player* p) { return !mutApplied(p) && isActionBufferActive(p, BUFFER_TAUNT, true); }

// Player.UpdateActionBackBuffers: a press is remembered for a moment, and held attack/special buttons
// are timed (for heavy attacks).
static void updateActionBackBuffers(Ctx* c, float dt)
{
	Player* p = c->p;
	if (p->currentCutscene) {
		for (int i = 0; i < 6; i++)
			p->actionBuffers[i] = 0;
		return;
	}
	if (!S(p) || S(p)->freezeFrameDuration <= 0) // (Scene2d.Active's freeze frame holds them: radical mode's cut-in too)
		for (int i = 0; i < 6; i++)
			p->actionBuffers[i] -= dt;
	if (!c->in)
		return;
	float duration = p->settings->inputBackBufferDuration;
	if (pressed(c, PLAYER_BUTTON_SPECIAL)) {
		p->actionBuffers[BUFFER_SPECIAL] = duration;
		p->specialButtonHeldTimer += dt;
		p->specialButtonForceReleaseHold = false;
	} else if (held(c, PLAYER_BUTTON_SPECIAL) && !p->specialButtonForceReleaseHold) {
		p->specialButtonHeldTimer += dt;
	} else if (p->specialButtonHeldTimer > 0) {
		p->specialButtonHeldTimer = 0;
	}
	if (pressed(c, PLAYER_BUTTON_ATTACK)) {
		p->actionBuffers[BUFFER_ATTACK] = duration;
		p->attackButtonHeldTimer += dt;
		p->attackButtonForceReleaseHold = false;
	} else if (held(c, PLAYER_BUTTON_ATTACK) && !p->attackButtonForceReleaseHold) {
		p->attackButtonHeldTimer += dt;
	} else if (p->attackButtonHeldTimer > 0) {
		p->attackButtonHeldTimer = 0;
	}
	if (!held(c, PLAYER_BUTTON_ATTACK))
		p->attackButtonForceReleaseHold = false;
	if (pressed(c, PLAYER_BUTTON_JUMP))
		p->actionBuffers[BUFFER_JUMP] = duration;
	if (pressed(c, PLAYER_BUTTON_BACKFLIP))
		p->actionBuffers[BUFFER_BACKFLIP] = duration;
	if (pressed(c, PLAYER_BUTTON_TAUNT))
		p->actionBuffers[BUFFER_TAUNT] = duration;
}

// ---- Body ----

// Character.OnGround: the playfield held the body up this frame and it isn't rising.
static bool onGround(const Player* p) { return charOnGround(&p->c); } // Character.OnGround
// Actor2d.IsOnGround: on the ground since the last ground detection.
static bool isOnGround(const Player* p) { return charIsOnGround(&p->c); } // Actor2d.IsOnGround
static float currentJumpHeight(const Player* p) { return p->c.obj.pos.z - p->c.startingJumpHeight; }

// RigidBody.HasCollidedWithPlayfieldOnX/Z.
static bool hasCollidedWithPlayfieldOnX(const Player* p)
{
	if (p->c.col.correction.x == 0)
		return false;
	if ((p->c.col.correction.x > 0) != (p->c.maxSpeed.x < 0))
		return p->c.speed.x != p->c.obj.pos.x - p->c.previousPos.x;
	return true;
}

static bool hasCollidedWithPlayfieldOnZ(const Player* p)
{
	if (p->c.col.correction.z == 0)
		return false;
	if ((p->c.col.correction.z > 0) != (p->c.maxSpeed.z < 0))
		return p->c.speed.z != p->c.obj.pos.z - p->c.previousPos.z;
	return true;
}



// Player.PreventPitFalloff: an attack or dodge doesn't carry the player off a ledge into a pit.
static void preventPitFalloff(Ctx* c)
{
	Player* p = c->p;
	if (p->c.obj.pos.x - p->c.previousPos.x == 0 && p->c.obj.pos.y - p->c.previousPos.y == 0)
		return;
	uint16_t now, before;
	physicsHeightAt(c->map, p->c.obj.pos.x, p->c.obj.pos.y, &now);
	physicsHeightAt(c->map, p->c.previousPos.x, p->c.previousPos.y, &before);
	if ((now & TSTG_HM_PIT) && !(before & TSTG_HM_PIT))
		p->c.obj.pos = p->c.previousPos;
}

// ---- Animation ----

// Player.GetRunAnim, and Karai's: her lightning mode's runs.
static const char* runAnim(const Player* p)
{
	if (p->c.vehicleType != VEHICLE_NONE) // (Character.GetRunAnim: the ride's)
		return charVehicleRunAnim(&p->c, p->chr->runAnim, p->chr->idleAnim);
	if (p->chr->kind == TCHR_KIND_KARAI && p->lightningModeActive) {
		if (p->lightningModeComboPointsHigh >= (float)gSettings.karaiLightningModeComboPointsMax && p->pf->runLightningModeMaxAnim[0])
			return p->pf->runLightningModeMaxAnim;
		if (p->pf->runLightningModeAnim[0])
			return p->pf->runLightningModeAnim;
	}
	return p->chr->runAnim;
}

// Player.PlayVFXAnimationFor: the VFX layer plays "<name>Fx" in step with the player, when there is one.
static void playVFXAnimationFor(Player* p, const char* name, bool keepFrame, float speed)
{
	char fx[64];
	snprintf(fx, sizeof(fx), "%sFx", name);
	int fxAnim = animFind(p->vfxLayer.set, fx);
	if (fxAnim >= 0) {
		int frame = p->vfxLayer.frame;
		float delay = p->vfxLayer.delay;
		animatorSetAnim(&p->vfxLayer, fxAnim);
		if (keepFrame) {
			animatorSetFrame(&p->vfxLayer, frame);
			p->vfxLayer.delay = delay;
		} else {
			animatorReplay(&p->vfxLayer);
			p->vfxLayer.delay = p->c.anim.delay;
		}
		p->vfxLayer.playSpeed = speed;
		p->vfxLayer.visible = true;
	} else {
		p->vfxLayer.visible = false;
	}
}

static void playAnimation(Player* p, const char* name, bool keepFrame, float speed)
{
	char buf[64];
	const char* use = name;
	if (isMondo(p)) // (Mondo.PlayAnimation: his skateboard back under him, before the new animation's messages)
		p->underlayOver = false;
	// Character.PlayAnimation: facing left, a "<name>flip" animation replaces the regular one.
	if (p->c.obj.flipped && strlen(name) + 5 < sizeof(buf)) {
		strcpy(buf, name);
		strcat(buf, "flip");
		if (animFind(p->c.anim.set, buf) >= 0)
			use = buf;
	}
	animatorPlay(&p->c.anim, use, keepFrame, speed);
	playVFXAnimationFor(p, name, keepFrame, speed);
	if (p->c.hasEquip) {
		// Character.PlayAnimation: no equipment pairs (Karai's chain), so the equipment stops...
		animatorStop(&p->c.equip);
		// ...but Karai.PlayAttackAnimation: her heavy swings' recovery throws the chain.
		const AttackStats* a = p->c.currentAttack;
		if (a && p->c.attackState == ATTACK_STATE_RECOVERY && !strcmp(name, a->animRecovery)) {
			if (a == p->attackStats[TCHR_ATTACK_HEAVY_SWING_CHARGED])
				charPlayEquipmentAnimation(&p->c, "HeavyswingAttackWeapon2a", false, 1);
			else if (a == p->attackStats[TCHR_ATTACK_HEAVY_SWING])
				charPlayEquipmentAnimation(&p->c, "HeavyswingAttackWeapon1a", false, 1);
		}
	}
	if (isMondo(p)) {
		// Mondo's skateboard plays "<name>Skate" in step with him, when there is one.
		char skate[64];
		if (p->c.vehicleType == VEHICLE_NONE && strlen(name) + 6 < sizeof(skate)) { // (not while riding a board)
			strcpy(skate, name);
			strcat(skate, "Skate");
			if (animFind(p->underlay.set, skate) >= 0) {
				int frame = p->c.anim.frame;
				float delay = p->c.anim.delay;
				animatorPlay(&p->underlay, skate, false, 1);
				p->underlayVisible = true; // (Play/Replay: shown and running)
				p->underlay.paused = false;
				if (keepFrame) {
					animatorSetFrame(&p->underlay, frame);
					p->underlay.delay = delay;
				}
				p->underlay.playSpeed = speed;
				return;
			}
		}
		// Stop: hidden and paused (the player's next unpause starts it running again, hidden)
		p->underlayVisible = false;
		p->underlay.paused = true;
	}
}

// ---- Attacks (Character/Player attack handling) ----

// Backflips and round-offs drop any homing and aim the flying kicks that may follow at whoever is ahead.
static void resetHoming(Player* p)
{
	for (int i = 0; i < 2; i++) {
		p->c.hasHomingTimer[i] = false;
		p->c.homingTarget[i] = NULL;
		p->c.homingSpeedY[i] = 0;
	}
	charSetupHomingTarget(&p->c, p->c.scene, p->attackStats[TCHR_ATTACK_FLYING_KICK], HOMING_NORMAL);
	if (p->attackStats[TCHR_ATTACK_SUPER_FLYING_KICK])
		charSetupHomingTarget(&p->c, p->c.scene, p->attackStats[TCHR_ATTACK_SUPER_FLYING_KICK], HOMING_SUPER);
}

static const TchrAttack* slotAttack(const Player* p, int slot)
{
	if (slot < 0 || slot >= TCHR_ATTACK_COUNT || !(p->chr->attacks[slot].flags & TCHR_ATTACK_PRESENT))
		return NULL;
	return &p->chr->attacks[slot];
}

static const TchrAttack* currentAttack(const Player* p) { return slotAttack(p, p->currentAttack); }

static bool isAttackState(int state)
{
	switch (state) {
	case 6: case 7: case 8: case 9: case 10: case 11: case 12: case 13: case 14: case 15: case 16: case 17:
	case 18: case 19: case 22: case 24: case 25: case 26: case 27: case 28: case 29: case 30: case 34: case 54:
	case 55: case 56: case 57: case 83:
		return true;
	default:
		return false;
	}
}

static bool isInAerialAttack(const Player* p) { return p->c.state >= 16 && p->c.state <= 19; }
static bool isNextStateAnAttackState(const Player* p) { return isAttackState(p->c.nextState); }

// ---- Status effects ----

static int findStatusEffect(const Player* p, int type)
{
	for (int i = 0; i < p->statusEffectCount; i++)
		if (p->statusEffects[i].type == type)
			return i;
	return -1;
}

bool playerHasStatusEffect(const Player* p, int type) { return findStatusEffect(p, type) >= 0; }

static void addScorePopupText(Player* p, int type, const char* text);

void playerAddStatusEffect(Player* p, int type, bool timed, float duration)
{
	// (IsInStateKO, unless the state is changing: the KO's destructor puts survival's perks back on)
	if (((p->c.state == 62 || p->c.state == 63) && p->c.nextState == STATE_NONE) || charIsDead(&p->c) || type < 0 ||
	    type >= PLAYER_STATUS_COUNT)
		return;
	int i = findStatusEffect(p, type);
	if (i >= 0) {
		if (p->statusEffects[i].timed && timed) {
			if (duration > p->statusEffects[i].timeRemaining)
				p->statusEffects[i].timeRemaining = duration;
		} else if (p->statusEffects[i].timed && !timed) {
			p->statusEffects[i].timed = false;
		} else if (!p->statusEffects[i].timed && timed) {
			p->statusEffects[i].timed = true;
			p->statusEffects[i].timeRemaining = duration;
		}
	} else {
		i = p->statusEffectCount++;
		p->statusEffects[i].type = (uint8_t)type;
		p->statusEffects[i].timed = timed;
		p->statusEffects[i].timeRemaining = duration;
	}
	if (type == PLAYER_STATUS_INFINITE_NINJA_POWER)
		addScorePopupText(p, 1, gSettings.infiniteNinjaPopupText);
}

// Player.RemoveStatusEffect: its looping flash stops with it.
static void removeStatusEffect(Player* p, int type)
{
	int i = findStatusEffect(p, type);
	if (i < 0)
		return;
	if (type == PLAYER_STATUS_INFINITE_NINJA_POWER && p->c.flash.active && p->c.flash.anim == &p->infiniteNinjaPowerFlash)
		playerStopTintedFlash(p); // (and the trail's hue override: drawing only)
	else if (type == PLAYER_STATUS_WHIRLWIND && p->c.flash.active && p->c.flash.anim == &p->whirlwindFlash)
		playerStopTintedFlash(p);
	memmove(&p->statusEffects[i], &p->statusEffects[i + 1], (size_t)(p->statusEffectCount - i - 1) * sizeof(p->statusEffects[0]));
	p->statusEffectCount--;
}

static void playerClearStatusEffects(Player* p)
{
	for (int i = p->statusEffectCount - 1; i >= 0; i--)
		removeStatusEffect(p, p->statusEffects[i].type);
}

// Player.UpdateStatusEffects: their time runs out (the others' not while whirlwinding, nor while down or in a
// cutscene's state 64).
static void updateStatusEffects(Player* p, float dt)
{
	for (int i = p->statusEffectCount - 1; i >= 0; i--) {
		if (i >= p->statusEffectCount || !p->statusEffects[i].timed)
			continue;
		int type = p->statusEffects[i].type;
		if ((!playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND) || type == PLAYER_STATUS_WHIRLWIND) && !charIsDead(&p->c) &&
		    p->c.state != 64)
			p->statusEffects[i].timeRemaining -= dt;
		if (p->statusEffects[i].timeRemaining <= 0)
			removeStatusEffect(p, type);
	}
}

// The whirlwind's dust playing this animation (Animator.CurrentAnimationName)
static bool whirlwindFXIs(const Player* p, const char* anim)
{
	const FX* fx = p->whirlwindFX;
	return fx && fx->anim.set && fx->anim.anim == animFind(fx->anim.set, anim);
}

// Player.NinjaPowerStackCount's setter: with infinite ninja power, it only goes up (but in radical mode).
static void setNinjaPowerStacks(Player* p, int value)
{
	if (mutApplied(p)) // (mutated: its special's recharge is the gauge)
		return;
	if (!playerHasStatusEffect(p, PLAYER_STATUS_INFINITE_NINJA_POWER) || p->c.state == 74 || p->ninjaPowerStacks < value)
		p->ninjaPowerStacks = value < 0 ? 0 : value > p->maxNPStacks ? p->maxNPStacks : value; // (Clamp(0, MaxNPStacks))
}

// Player.TryStartAttack: attacks that use ninja power need a stack (or infinite ninja power).
static bool tryStartAttack(Player* p, int slot)
{
	const TchrAttack* a = slotAttack(p, slot);
	if (!a || p->spawnDroppingIn)
		return false;
	if (!(a->flags & TCHR_ATTACK_USES_NINJA_POWER))
		return true;
	if (p->ninjaPowerStacks > 0 || p->htp.active || playerHasStatusEffect(p, PLAYER_STATUS_INFINITE_NINJA_POWER)) {
		setNinjaPowerStacks(p, p->ninjaPowerStacks - 1);
		return true;
	}
	if (!(gAudioHooks && gAudioHooks->isPlaying(gAudioHooks->find(p->pf->infoNinjaPowerDepletedSound))))
		scenePlaySound(S(p), p->pf->infoNinjaPowerDepletedSound);
	p->notEnoughNinjaPowerCount++; // (message 26, NotEnoughNinjaPowerPoints)
	return false;
}


// The specials ported so far: the shared special attack and super dive kick (Karai's and Mona's specials, and
// Usagi's, Karai's, Mona's and Mondo's dive kicks, are their own), and the super flying kicks. Elsewhere the
// special button still does nothing (and spends no ninja power).
static bool isCharacter(const Player* p, const char* internalName) { return !strcmp(p->pf->internalName, internalName); }
static bool hasCustomSlam(const Player* p);
static Enemy* slamVictim(Player* p);
static void doGroundImpact(Player* p, const float reach[2], float freezeDuration);
static bool specialPorted(const Player* p, int state)
{
	switch (state) {
	case PLAYER_STATE_SPECIAL_ATTACK:    return true;
	case PLAYER_STATE_SUPER_DIVE_KICK:   return p->unlockedSpecialAir;   // (_hasUnlockedSpecialAttackAir)
	case PLAYER_STATE_SUPER_FLYING_KICK: return p->unlockedSpecialDodge; // (_hasUnlockedSpecialAttackDodge)
	default:                             return false;
	}
}

// Player.StartAttack: Character.StartAttack, then in radical mode its damage multiplied (RadicalModeDmgMultiplier)
static void playerStartAttack(Player* p, const AttackStats* attack, int homing, bool checkHoming)
{
	charStartAttack(&p->c, S(p), attack, homing, checkHoming);
	if (p->radicalModeTimer > 0 && p->c.currentAttackDamage.valid)
		p->c.currentAttackDamage.damage *= gSettings.radicalModeDmgMultiplier;
}

// Player.StartAttack for an attack slot
// Player.TryStartAttack with a mutation's attack: its special once recharged, the others any time
static bool tryStartMutationAttack(Player* p, const AttackStats* a)
{
	if (!a || p->spawnDroppingIn)
		return false;
	bool inf = playerHasStatusEffect(p, PLAYER_STATUS_INFINITE_NINJA_POWER);
	if (a == p->mutation.special) {
		if (p->mutation.specialRechargeTimer >= (float)gSettings.maxNP || inf) {
			p->mutation.specialRechargeTimer = 0;
			return true;
		}
		return false; // (message 26: the HUD's)
	}
	if (!a->isUsingNinjaPower)
		return true;
	if (playerNinjaPowerStackCount(p) > 0 || p->htp.active || inf) // (its setter does nothing while mutated)
		return true;
	if (!(gAudioHooks && gAudioHooks->isPlaying(gAudioHooks->find(p->mutation.info->ninjaPowerDepletedSound))))
		scenePlaySound(S(p), p->mutation.info->ninjaPowerDepletedSound);
	p->notEnoughNinjaPowerCount++; // (message 26, NotEnoughNinjaPowerPoints)
	return false;
}

static void startAttack(Player* p, int slot)
{
	playerStartAttack(p, slot == ATTACK_SLOT_MUTATION ? p->c.currentAttack
	                     : slot >= 0 && slot < TCHR_ATTACK_COUNT ? p->attackStats[slot] : NULL, HOMING_NORMAL, true);
}

static void stopAttack(Player* p, bool isContinuingAttack)
{
	if (!isContinuingAttack)
		setAttackSlot(p, -1);
	charStopAttack(&p->c, S(p), isContinuingAttack);
}

static void onAttackAnticEnd(Player* p) { charOnAttackAnticEnd(&p->c, S(p)); }

static void onAttackRecoveryStart(Player* p) { charOnAttackRecoveryStart(&p->c, S(p)); }

static bool updateAttack(Player* p, float dt, int homing) { return charUpdateAttack(&p->c, S(p), dt, homing); }

// Player.StartAttackAndAimAtHomingTarget: toward the homing target (just short of its vulnerability box) if
// there is one in front, otherwise straight ahead for the attack's reach.
static Vec3 startAttackAndAim(Player* p, int homing, float impulseSpeed, bool setVariableLoopTimer)
{
	Character* t = p->c.homingTarget[homing];
	if (t && !charIsFacing(&p->c, &t->obj))
		p->c.homingTarget[homing] = t = NULL;
	playerStartAttack(p, p->c.currentAttack, homing, t == NULL);
	t = p->c.homingTarget[homing]; // (StartAttack may have found one)
	Vec3 result = { 1.0f * hValue(p), 0.0f * hValue(p), 0.0f * hValue(p) };
	const AttackStats* a = p->c.currentAttack;
	if (!t) {
		if (setVariableLoopTimer) {
			p->c.hasAttackLoopTimer = true;
			p->c.attackLoopTimer = a->homingLength / impulseSpeed;
		}
	} else {
		Vec3 v = { t->obj.pos.x - p->c.obj.pos.x, t->obj.pos.y - p->c.obj.pos.y, 0 };
		Rect vb = charVulnBox(t, 0, true);
		int n = p->c.obj.flipped ? vb.x + vb.w - (int)t->obj.pos.x : vb.x - (int)t->obj.pos.x;
		if ((float)abs(n) < fabsf(v.x))
			v.x = v.x + (float)n;
		float len = (float)sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
		if (v.x != 0 || v.y != 0 || v.z != 0) {
			float inv = 1.0f / len;
			result = (Vec3){ v.x * inv, v.y * inv, v.z * inv };
		} else {
			result = v;
		}
		if (setVariableLoopTimer) {
			p->c.hasAttackLoopTimer = true;
			p->c.attackLoopTimer = len / impulseSpeed;
		}
	}
	if (!setVariableLoopTimer) {
		p->c.hasAttackLoopTimer = true;
		p->c.attackLoopTimer = a->homingLength / impulseSpeed;
	}
	p->c.hasHomingTimer[homing] = true;
	p->c.homingTimer[homing] = p->c.attackLoopTimer;
	return result;
}

static void setupCheckHeavyAttack(Ctx* c)
{
	(void)c; // (the input direction it records only matters for mutations)
	c->p->heavyAttackTriggerTimer = 0;
}

static void checkChangeDirection(Ctx* c)
{
	Vec2 d = getDirection(c);
	if (sqrtf(d.x * d.x + d.y * d.y) > 0 && d.x != 0)
		c->p->c.obj.flipped = d.x < 0;
}

// Whether an attack can be cut short now: in recovery, or (as the game words it) nothing is going on
// or the attack has hit.
static bool attackInterruptible(const Player* p, bool inRecoveryOnly)
{
	if (inRecoveryOnly)
		return p->c.attackState == ATTACK_RECOVERY;
	return p->c.attackState == ATTACK_RECOVERY || p->c.attackState == ATTACK_NONE || !p->c.currentAttackDamage.valid || p->c.currentAttackDamage.hasHit;
}

// Player.CheckHeavyAttack: jump and attack together start a rising kick; holding attack starts a heavy
// swing. Returns whether the state changed.
static bool checkHeavyAttack(Ctx* c, float dt, bool onlyTestRiseKick, bool inRecoveryOnly)
{
	Player* p = c->p;
	bool flag = attackInterruptible(p, inRecoveryOnly);
	bool riseKick = shouldRiseKick(p);
	if (!charIsFrozen(&p->c) && riseKick && flag && !p->isSuperJump && !p->hasDoneAerialRisingKick &&
	    p->c.state != PLAYER_STATE_RISING_KICK) {
		Vec2 v = getDirection(c);
		if (v.x * v.x + v.y * v.y == 0)
			v = (Vec2){ p->c.obj.flipped ? -1.0f : 1.0f, 0 };
		if (tryStartAttack(p, TCHR_ATTACK_RISING_KICK)) {
			if (v.x != 0)
				p->c.obj.flipped = v.x < 0;
			changeState(c, PLAYER_STATE_RISING_KICK);
		}
	} else if (!onlyTestRiseKick) {
		if (shouldHeavyAttack(p)) {
			p->heavyAttackTriggerTimer += dt;
			if (!charIsFrozen(&p->c) && onGround(p) && flag) {
				Vec2 v = getDirection(c);
				if (v.x * v.x + v.y * v.y == 0)
					v = (Vec2){ p->c.obj.flipped ? -1.0f : 1.0f, 0 };
				if (p->heavyAttackTriggerTimer > p->settings->heavyAttackTriggerDelay &&
				    (mutApplied(p) ? tryStartMutationAttack(p, p->mutation.heavySwing) : tryStartAttack(p, TCHR_ATTACK_HEAVY_SWING))) {
					if (v.x != 0)
						p->c.obj.flipped = v.x < 0;
					changeState(c, PLAYER_STATE_HEAVY_SWING_CHARGING);
				}
			}
		} else {
			p->heavyAttackTriggerTimer = 0;
		}
	}
	return p->c.stateChanged;
}

// Player.CheckSpecialAttack: on the ground, between attacks (or once the current one has hit), the special.
static bool checkSpecialAttack(Ctx* c, bool inRecoveryOnly)
{
	Player* p = c->p;
	if (!shouldSpecialAttack(p, true))
		return false;
	int st = p->c.attackState;
	bool between = inRecoveryOnly ? st == ATTACK_RECOVERY
	                              : (st == ATTACK_RECOVERY || st == ATTACK_NONE || !p->c.currentAttackDamage.valid ||
	                                 p->c.currentAttackDamage.hasHit);
	if (!charIsFrozen(&p->c) && isOnGround(p) && between) {
		if (mutApplied(p)) {
			if (tryStartMutationAttack(p, p->mutation.special)) {
				p->mutation.specialRechargeTimer = 0;
				startMutationAttack(p, p->mutation.special);
				return true;
			}
			return false;
		}
		if (specialPorted(p, PLAYER_STATE_SPECIAL_ATTACK) && tryStartAttack(p, TCHR_ATTACK_SPECIAL)) {
			changeState(c, PLAYER_STATE_SPECIAL_ATTACK);
			return true;
		}
		return false;
	}
	return false;
}

// Player.CanUseRadicalMode: unlocked (story mode, power level 8), every ninja power bar full (GameSettings'
// MaxNinjaPowerStacks), not already in it, not with infinite ninja power
static bool canUseRadicalMode(const Player* p)
{
	if (p->htp.radicalMode) // (How To Play's radical mode sequence: any time)
		return true;
	return p->unlockedRadicalMode && !mutApplied(p) && !playerHasStatusEffect(p, PLAYER_STATUS_INFINITE_NINJA_POWER) &&
	       p->ninjaPowerStacks == gSettings.maxNinjaPowerStacks && p->radicalModeTimer <= 0;
}

// Player.CheckRadicalMode: a taunt with radical mode there to use, on the ground, between attacks (or in an attack's
// recovery)
static bool checkRadicalMode(Ctx* c, bool inRecoveryOnly)
{
	Player* p = c->p;
	if (shouldTaunt(p) && canUseRadicalMode(p)) {
		int st = p->c.attackState;
		bool between = inRecoveryOnly ? st == ATTACK_RECOVERY
		                              : (st == ATTACK_RECOVERY || st == ATTACK_NONE || !p->c.currentAttackDamage.valid ||
		                                 p->c.currentAttackDamage.hasHit);
		if (!charIsFrozen(&p->c) && isOnGround(p) && between) {
			changeState(c, PLAYER_STATE_RADICAL_MODE_START);
			return true;
		}
	}
	return false;
}

// Player.DoBackflipOrRoundoff: toward where the player faces, a round-off; otherwise a backflip.
static void doBackflipOrRoundoff(Ctx* c, Vec2 dir)
{
	Player* p = c->p;
	int facing = p->c.turningAround ? -hValue(p) : hValue(p);
	if (dir.x * dir.x + dir.y * dir.y > 0 && fabsf(dir.x) >= fabsf(dir.y) && signf(dir.x) == (float)facing)
		changeState(c, PLAYER_STATE_ROUND_OFF);
	else
		changeState(c, PLAYER_STATE_BACKFLIP);
}

// ---- Movement ----

// Player.HandleMovement: steers toward the input direction at walking speed. Returns whether there
// is any input.
static bool handleMovement(Ctx* c, bool isIdle)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	bool sprinting = isDoingRoomExit(p) || p->c.state == PLAYER_STATE_SPRINT; // (IsSprinting)
	Vec2 a = { p->settings->jumpMoveAcceleration, p->settings->jumpMoveAcceleration };
	if (onGround(p)) {
		const float* v = isIdle ? (sprinting ? ch->runDeceleration : ch->walkDeceleration)
		                        : (sprinting ? ch->runAcceleration : ch->walkAcceleration);
		a = (Vec2){ v[0], v[1] };
		if (mutApplied(p)) { // (its decelerations its accelerations)
			float k = sprinting ? p->mutation.info->runAcceleration : p->mutation.info->walkAcceleration;
			a = (Vec2){ k, k };
		}
	}
	p->c.accel.x = a.x;
	p->c.accel.y = a.y;
	Vec2 d = getDirection(c);
	if (d.x != 0 || d.y != 0) {
		if (d.x != 0) {
			p->lastMovementFlip = d.x < 0;
			// (not while whirlwinding: it faces the way it last moved once done)
			if (p->c.state != PLAYER_STATE_WHIRLWIND_ATTACK) {
				const char* an = animatorName(&p->c.anim);
				const CharClass* cl = p->c.cls;
				// Riding (idle or running), it turns the board around
				if (p->c.obj.flipped != (d.x < 0) && p->c.vehicleType != VEHICLE_NONE &&
				    (!strcmp(an, p->c.cvt->idleAnim(&p->c)) || !strcmp(an, cl->vehicleRunStartAnim) ||
				     !strcmp(an, cl->vehicleRunAnim) || !strcmp(an, cl->vehicleRunToIdleAnim)))
					charTurnToFacePosition(&p->c, (Vec3){ p->c.obj.pos.x + d.x, p->c.obj.pos.y, p->c.obj.pos.z });
				else if (!p->c.turningAround)
					p->c.obj.flipped = d.x < 0;
			}
		}
		float walk = mutApplied(p) ? mutWalkSpeed(p) : ch->walkSpeed * p->movementSpeedMultiplier;
		p->c.maxSpeed = (Vec3){ walk * d.x, walk * d.y, charGravityMax(&p->c) };
		return true;
	}
	p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
	return false;
}

static void selectMovementState(Ctx* c, bool canGoIdle)
{
	Player* p = c->p;
	if (handleMovement(c, p->c.state == PLAYER_STATE_IDLE)) {
		if (p->c.state != PLAYER_STATE_WALK)
			changeState(c, PLAYER_STATE_WALK);
	} else if (canGoIdle && p->c.state != PLAYER_STATE_IDLE) {
		changeState(c, PLAYER_STATE_IDLE);
	}
}

static void startJump(Player* p, float verticalSpeed, bool isNewJump)
{
	p->c.speed.z = verticalSpeed;
	p->c.accel.z = charJumpGravity(&p->c);
	if (isNewJump)
		p->c.startingJumpHeight = p->c.obj.pos.z;
	charPlayVehicleAnimation(&p->c, VEHICLE_ANIM_JUMP, false, 1);
}

// The environmental dust at the player's feet.
static FX* spawnEnvFX(Player* p, const char* anim, float yOffset, bool flipped)
{
	Vec3 pos = p->c.obj.pos;
	FX* fx = fxSpawn(S(p), gSettings.environmentalVFXPath, (Vec3){ pos.x, pos.y + yOffset, pos.z });
	if (fx) {
		fxPlay(fx, anim);
		fx->obj.flipped = flipped;
	}
	return fx;
}

// The board's sparks for a dash: hard braking when facing back (left, or right for a backflip), else sprinting
static void dashSparks(Player* p, bool backwards, int phase)
{
	charSpawnVehicleSparkFX(&p->c, S(p), backwards ? VEHICLE_SPARK_HARD_BRAKE : VEHICLE_SPARK_SPRINT, phase);
}

// The super jump's burst (Player.SuperJumpFX, the character's animation).
static void spawnSuperJumpFX(Player* p)
{
	Vec3 pos = p->c.obj.pos;
	FX* fx = fxSpawn(S(p), gSettings.superJumpFX, (Vec3){ pos.x, pos.y - 0.3f, pos.z });
	if (fx) {
		fxPlay(fx, p->pf->superJumpFXAnimation);
		fx->obj.flipped = p->c.obj.flipped;
	}
	// CharacterInfo.SuperJumpFlash (not with infinite ninja power)
	if (p->superJumpFlash.count > 0 && !playerHasStatusEffect(p, PLAYER_STATUS_INFINITE_NINJA_POWER))
		charStartTintedFlash(&p->c, &p->superJumpFlash, FLASH_PLAY_ONCE);
}

static void doDoubleJump(Player* p)
{
	playAnimation(p, "JumpUp", false, 1);
	p->c.speed.z = p->settings->jumpImpulse;
	p->isDoubleJump = true;
	spawnSuperJumpFX(p);
}

static void doSuperJump(Player* p)
{
	const TchrSettings* s = p->settings;
	float spread = s->superJumpImpulseDoubleTapMax - s->superJumpImpulseDoubleTapMin;
	p->c.speed.z = s->superJumpImpulseDoubleTapMin + spread * p->superJumpDoubleTapTimer / s->superJumpDoubleTapTime;
	p->superJumpDoubleTapTimer = 0;
	p->isSuperJump = true;
	spawnEnvFX(p, "SpeedlinesSuperJump", -0.2f, p->c.obj.flipped);
	spawnSuperJumpFX(p);
}

// ---- Sprint detection: double tap a direction, or flick the stick ----

static void resetSprintCheck(Player* p)
{
	p->sprintAnalogFlickTimer = 0;
	p->sprintAnalogDoubleTapTimer = 0;
	p->sprintAnalogCheckDoubleTap = false;
	p->sprintDigitalDoubleTapTimer = 0;
	p->sprintDigitalCheckDoubleTap = false;
	p->sprintDir = 0;
}

static void startSprintCheck(Ctx* c)
{
	Player* p = c->p;
	if (!c->in)
		return;
	float ax = c->in->analogPressedX, ay = c->in->analogPressedY;
	if (sprintOnAnalogFlick(p)) {
		if (fabsf(ax) > fabsf(ay)) {
			p->sprintAnalogFlickTimer = p->settings->sprintAnalogFlickTime;
			p->sprintDir = signf(ax);
		}
	} else if (fabsf(ax) > fabsf(ay)) {
		p->sprintAnalogDoubleTapTimer = p->settings->sprintAnalogDoubleTapTime;
		p->sprintDir = signf(ax);
	}
	float dx = c->in->digitalPressedX, dy = c->in->digitalPressedY;
	if (fabsf(dx) > fabsf(dy)) {
		p->sprintDigitalDoubleTapTimer = p->settings->sprintDigitalDoubleTapTime;
		p->sprintDir = signf(dx);
	}
}

static void updateSprintCheck(Player* p, float dt, bool checkInMovement)
{
	bool flick = sprintOnAnalogFlick(p);
	if (flick && p->sprintAnalogFlickTimer > 0) {
		p->sprintAnalogFlickTimer -= dt;
	} else if (p->sprintAnalogDoubleTapTimer > 0) {
		p->sprintAnalogDoubleTapTimer -= dt;
		if (p->sprintAnalogDoubleTapTimer <= 0 && p->sprintAnalogCheckDoubleTap)
			p->sprintAnalogCheckDoubleTap = false;
	}
	if (p->sprintDigitalDoubleTapTimer > 0) {
		p->sprintDigitalDoubleTapTimer -= dt;
		if (p->sprintDigitalDoubleTapTimer <= 0 && p->sprintDigitalCheckDoubleTap)
			p->sprintDigitalCheckDoubleTap = false;
	}
	if (!checkInMovement) {
		if (p->sprintDigitalDoubleTapTimer > 0 && !p->sprintDigitalCheckDoubleTap)
			p->sprintDigitalCheckDoubleTap = true;
		if (!flick && p->sprintAnalogDoubleTapTimer > 0 && !p->sprintAnalogCheckDoubleTap)
			p->sprintAnalogCheckDoubleTap = true;
	}
}

static bool trySprint(Ctx* c, bool checkInMovement)
{
	Player* p = c->p;
	// Leaving the room on a run step: sprinting right, once it's off
	if (isDoingRoomExit(p) && (p->roomExit->stepCount == 0 || p->roomExit->steps[p->roomExitStep].action == ROOM_EXIT_RUN)) {
		if (p->roomExitStartTimer > 0)
			return false;
		p->c.obj.flipped = false;
		p->sprintDir = 1;
		return true;
	}
	if (checkInMovement) {
		if (!c->in)
			return false;
		float dx = c->in->digitalX, dy = c->in->digitalY, ax = c->in->analogX, ay = c->in->analogY;
		if (p->sprintDigitalCheckDoubleTap && p->sprintDigitalDoubleTapTimer > 0 && signf(dx) == p->sprintDir &&
		    fabsf(dx) > fabsf(dy))
			return true;
		if (p->sprintAnalogCheckDoubleTap && p->sprintAnalogDoubleTapTimer > 0 && signf(ax) == p->sprintDir &&
		    fabsf(ax) > fabsf(ay))
			return true;
	} else if (sprintOnAnalogFlick(p) && p->sprintAnalogFlickTimer > 0) {
		return true;
	}
	return false;
}

static bool doSprintCheck(Ctx* c, bool checkInMovement)
{
	if (trySprint(c, checkInMovement) && !isInAerialAttack(c->p)) {
		changeState(c, PLAYER_STATE_SPRINT);
		return true;
	}
	return false;
}

// ---- Mondo ----

static bool shouldHandleMovementJump(const Player* p)
{
	if (isMondo(p)) {
		if (p->isJumpAfterDiveKick) // (bounced off a dive kick's hit: his own steering, StateJump/StateFall)
			return false;
		if (p->hasWallJumped)
			return p->wallJumpMovementDelayTimer <= 0;
	}
	return true;
}

// RigidBody.FindFloorHeight3D, keeping the cell's flags and whether no cell was above height 0 (the
// game then returns its shared empty value).
static int16_t findFloor(const CollisionMap* m, BodyBox b, float x, float y, uint16_t* flags, bool* empty)
{
	int16_t height = 0;
	*flags = TSTG_HM_FLOOR;
	*empty = true;
	if (b.w > m->tileSize || b.h > m->tileSize) {
		height = physicsHeightAt(m, (float)(b.x + b.w / 2) + x, (float)(b.y + b.h / 2) + y, flags);
		*empty = false;
	}
	const int corners[4][2] = { { b.x, b.y }, { b.x + b.w - 1, b.y }, { b.x, b.y + b.h - 1 }, { b.x + b.w - 1, b.y + b.h - 1 } };
	for (int i = 0; i < 4; i++) {
		uint16_t f;
		int16_t h = physicsHeightAt(m, (float)corners[i][0] + x, (float)corners[i][1] + y, &f);
		if (h > height) {
			height = h;
			*flags = f;
			*empty = false;
		}
	}
	return height;
}

// Mondo.CheckIsNearWall: whether there's a wall (or the camera's edge) just ahead.
static bool checkIsNearWall(Ctx* c)
{
	Player* p = c->p;
	float dir = getDirection(c).x;
	if (dir == 0)
		dir = (float)hValue(p);
	float dist = p->chr->nearWallOrCameraDistance;
	float x = p->c.obj.pos.x + 1.0f * dir * dist, y = p->c.obj.pos.y + 0.0f * dir * dist;
	BodyBox inner = { p->c.box.x, p->c.box.y + 1, p->c.box.w, p->c.box.h - 2 };
	uint16_t flags;
	bool empty;
	int16_t h = findFloor(c->map, inner, x, y, &flags, &empty);
	if (empty || !(flags & (TSTG_HM_FLOOR | TSTG_HM_PIT)) || h >= 32767 || (float)h - p->c.obj.pos.z >= 8)
		return true;
	int left = (int)c->cam->x, right = left + CAMERA_FRAME_W;
	float reach = (float)p->chr->cameraMarginX + (float)p->c.box.w * 0.5f + dist;
	return x - reach < (float)left || x + reach > (float)right;
}

static bool wallJumpRequested(Ctx* c)
{
	Player* p = c->p;
	return !p->hasWallJumped && pressed(c, PLAYER_BUTTON_JUMP) &&
	       (checkIsNearWall(c) || ((hasCollidedWithPlayfieldOnX(p) || p->c.col.camera.x != 0) &&
	                               signf(p->c.maxSpeed.x) == (float)-hValue(p)));
}

// Mondo, in the air after a jump: the dodge button flips him away (Mondo.DoAerialBackflip).
static void mondoAirDodgeCheck(Ctx* c)
{
	Player* p = c->p;
	if (!p->c.stateChanged && !onGround(p) && !p->hasAirDodged && shouldBackflip(p)) {
		p->hasAirDodged = true;
		changeState(c, PLAYER_STATE_BACKFLIP);
	}
}

// Mondo.StateJump / StateFall after Player's: the air dodge, or else the jump a dive kick's hit bounced him into is his
// to steer once its delay is over. (StateJump checks HasChanged first; StateFall only for the dodge.)
static void mondoAirTail(Ctx* c, bool changedFirst)
{
	Player* p = c->p;
	if (changedFirst && p->c.stateChanged)
		return;
	if (!p->c.stateChanged && !onGround(p) && !p->hasAirDodged && shouldBackflip(p)) {
		p->hasAirDodged = true;
		changeState(c, PLAYER_STATE_BACKFLIP);
	} else if (p->isJumpAfterDiveKick && p->diveKickBounceMovementDelayTimer <= 0) {
		Vec2 d = getDirection(c);
		if (sqrtf(d.x * d.x + d.y * d.y) > 0) {
			float k = p->pf->jumpAfterDiveKickMoveSpeed;
			p->c.maxSpeed = (Vec3){ k * d.x, k * d.y, charGravityMax(&p->c) };
			p->c.obj.flipped = d.x < 0;
		}
	}
}

// ---- Climbing back out ----

// Player.ClimbOutPosition's setter: positions at or past the camera's sides are ignored.
static void setClimbOutPos(Player* p, const StageCamera* cam, Vec3 v)
{
	float left = v.x + (float)p->c.box.x;
	if (!(left <= cam->x) && !(left + (float)p->c.box.w >= cam->x + (float)CAMERA_FRAME_W))
		p->climbOutPos = v;
}

void playerSetClimbOutPosition(Player* p, Vec3 v) { setClimbOutPos(p, S(p)->camera, v); }

void playerSetVehicle(Player* p, uint8_t type)
{
	charSetVehicleType(&p->c, type);
}

// Player.UpdateClimbOutPosition: every 0.1s, remember where the player stands on plain floor (or over a pit, on a
// hover board).
static void updateClimbOutPosition(Ctx* c, float dt)
{
	Player* p = c->p;
	p->climbOutRepositionDelay -= dt;
	if (!(p->climbOutRepositionDelay <= 0))
		return;
	uint16_t flags;
	int16_t h = physicsHeightAt(c->map, p->c.obj.pos.x, p->c.obj.pos.y, &flags);
	if (flags == TSTG_HM_FLOOR || (charHasFlyingVehicle(&p->c) && (flags & TSTG_HM_PIT))) { // (a hover board: over pits too)
		// (not next to a manhole)
		bool nearManhole = false;
		Scene* s = S(p);
		for (int i = 0; i < s->objectCount && !nearManhole; i++) {
			const SceneObject* o = s->objects[i];
			nearManhole = o->kind == OBJ_HAZARD && ((const Hazard*)o)->data->isManhole &&
			              hazardIsNearManhole((const Hazard*)o, p->c.obj.pos.x, p->c.obj.pos.y);
		}
		if (!nearManhole)
			setClimbOutPos(p, c->cam, (Vec3){ p->c.obj.pos.x, p->c.obj.pos.y, (float)(h > 0 ? h : 0) });
	}
	p->climbOutRepositionDelay = 0.1f;
}

// Player.TeleportToClimbOutPosition: back to the climb-out position if it's on screen, otherwise to another player's
// on screen, otherwise to the nearest floor around the camera path, searching outward from the screen's center.
static void teleportToClimbOutPosition(Ctx* c, bool forceGroundLevel, float additionalOffsetZ)
{
	Player* p = c->p;
	Vec3 climb = p->climbOutPos;
	float z = climb.z;
	if (forceGroundLevel)
		z = fmaxf((float)physicsHeightAt(c->map, climb.x, climb.y, NULL), 0);
	p->c.obj.pos = (Vec3){ climb.x, climb.y, z + additionalOffsetZ };
	p->spawnDroppingIn = true;
	StageCamera* cam = c->cam;
	if (climb.x + (float)p->c.box.x > cam->x && climb.x + (float)p->c.box.x + (float)p->c.box.w < cam->x + (float)CAMERA_FRAME_W)
		return;
	// Another player's climb-out position on screen (PlayerManager's players in order: one in the scene with control)
	Scene* s = S(p);
	for (int i = 0; i < sceneSessionPlayers(s); i++) {
		Player* o = scenePlayerById(s, sceneSessionId(s, i));
		if (!o || o == p || !playerHasControl(o) || !(o->climbOutPos.x + (float)o->c.box.x > cam->x &&
		                                              o->climbOutPos.x + (float)o->c.box.x + (float)o->c.box.w < cam->x + (float)CAMERA_FRAME_W))
			continue;
		float oz = o->climbOutPos.z;
		if (forceGroundLevel)
			oz = fmaxf((float)physicsHeightAt(c->map, o->climbOutPos.x, o->climbOutPos.y, NULL), 0);
		p->c.obj.pos = (Vec3){ o->climbOutPos.x, o->climbOutPos.y, oz + additionalOffsetZ };
		return;
	}
	float centerX = cam->x + (float)CAMERA_FRAME_W / 2.0f, centerY = cam->y + (float)CAMERA_FRAME_H / 2.0f;
	float ts = (float)c->map->tileSize;
	for (float dx = (float)(p->c.box.w / 2); dx < (float)CAMERA_FRAME_W / 2.0f; dx += ts) {
		for (float sx = -1; sx <= 1; sx += 2) {
			float ratio, px, py;
			cameraClosestPathPoint(cam, centerX + 1.0f * dx * sx, centerY + 0.0f * dx * sx, &ratio, &px, &py);
			for (float dy = (float)(p->c.box.h / 2); dy < (float)CAMERA_FRAME_H / 4.0f; dy += ts) {
				for (float sy = -1; sy <= 1; sy += 2) {
					float x = px + 0.0f * sy * dy, y = py + 1.0f * sy * dy;
					uint16_t flags;
					bool empty;
					int16_t h = findFloor(c->map, p->c.box, x, y, &flags, &empty);
					if ((flags & (S(p)->allowSpawningOverPits ? TSTG_HM_FLOOR | TSTG_HM_PIT : TSTG_HM_FLOOR)) && h < 32767) {
						p->c.obj.pos = (Vec3){ x, y, (float)h + additionalOffsetZ };
						return;
					}
				}
			}
		}
	}
}

// ---- Projectiles (Character.ShootProjectileAttack, and each character's) ----

static float monaRandom(Player* p, float a, float b) { return sceneRandomFloat(S(p), "Mona.ShootProjectileAttack", a, b); }

// Projectile.Spawn with the shooter's animation number (Userdata).
static Projectile* spawnProjectile(Player* p, const AttackStats* attack, Vec3 pos, Vec3 dir, int animNumber)
{
	Projectile* pr = projectileSpawn(S(p), &p->c.obj, attack, pos, dir);
	if (pr && p->chr->kind == TCHR_KIND_KARAI && attack == (p->attackStats[TCHR_ATTACK_SPECIAL] ?
	    attackAt(S(p)->attacks, p->attackStats[TCHR_ATTACK_SPECIAL]->projectileAttack) : NULL)) {
		// Karai.ShootSpecialAttackProjectile: its own animation
		char anim[48];
		snprintf(anim, sizeof(anim), "AttackSpecial1Projectile%d", animNumber);
		projectilePlay(pr, anim);
	}
	return pr;
}

// Character.ShootProjectileAttack: at the attack's anchor, ahead and up (Mona's flying kick: straight up).
static Projectile* baseShootProjectileAttack(Player* p, const AttackStats* attack, int animNumber)
{
	Vec3 dir = { p->c.obj.flipped ? -1.0f : 1.0f, 0, 1 };
	if (isCharacter(p, "Mona") && p->c.currentAttack && p->c.currentAttack == p->attackStats[TCHR_ATTACK_FLYING_KICK])
		dir = (Vec3){ 0, 0, 1 }; // (Mona.GetProjectileSpawnDirection)
	return spawnProjectile(p, attack, charProjectileSpawnPosition(&p->c), dir, animNumber);
}

// Karai.ShootProjectileAttack for her special: a bolt each way in turn, each with one of nine animations (all
// used before any repeats).
static Projectile* karaiShootSpecial(Player* p, const AttackStats* attack)
{
	int max = (int)(sizeof(p->karaiSpecialAnims) / sizeof(p->karaiSpecialAnims[0]));
	if (p->karaiSpecialAnimCount == 0)
		for (int i = 1; i <= 9 && p->karaiSpecialAnimCount < max; i++) // ResetSpecialAttackProjectileAvailableAnims
			p->karaiSpecialAnims[p->karaiSpecialAnimCount++] = i;
	int k = sceneRandomInt(S(p), "Karai.ShootProjectileAttack", 0, p->karaiSpecialAnimCount - 1);
	int animNumber = p->karaiSpecialAnims[k];
	// (List.Remove: the first one with that number)
	for (int i = 0; i < p->karaiSpecialAnimCount; i++)
		if (p->karaiSpecialAnims[i] == animNumber) {
			memmove(&p->karaiSpecialAnims[i], &p->karaiSpecialAnims[i + 1], (size_t)(p->karaiSpecialAnimCount - i - 1) * sizeof(int));
			p->karaiSpecialAnimCount--;
			break;
		}
	// GetProjectileSpawnPosition: where she stands; GetProjectileSpawnDirection: right, left, right...
	Vec3 dir = { p->karaiSpecialProjectileCount % 2 == 0 ? 1.0f : -1.0f, 0, 0 };
	Projectile* pr = spawnProjectile(p, attack, p->c.obj.pos, dir, animNumber);
	if (pr && p->karaiSpecialProjectileCount < (int)(sizeof(p->karaiSpecialProjectiles) / sizeof(p->karaiSpecialProjectiles[0])))
		p->karaiSpecialProjectiles[p->karaiSpecialProjectileCount++] = pr;
	return pr;
}

// Mona.ShootProjectileAttack: her heavy swings', somersault's and flying kick's shots (the loop's only once), and
// her special's spread of rising shots. (Her slam's isn't ported, nor is her slam.)
static void monaShootProjectileAttack(Player* p, const AttackStats* attack)
{
	const AttackStats* cur = p->c.currentAttack;
	if (cur && (cur == p->attackStats[TCHR_ATTACK_HEAVY_SWING] || cur == p->attackStats[TCHR_ATTACK_HEAVY_SWING_CHARGED] ||
	            cur == p->attackStats[TCHR_ATTACK_SOMERSAULT])) {
		baseShootProjectileAttack(p, attack, 0);
		return;
	}
	if (cur && cur == p->attackStats[TCHR_ATTACK_FLYING_KICK] &&
	    (!animIs(p, cur->animLoop) || !p->monaShotFlyingKickLoopProjectile)) {
		if (animIs(p, cur->animLoop))
			p->monaShotFlyingKickLoopProjectile = true;
		baseShootProjectileAttack(p, attack, 0);
		return;
	}
	// Her slam's three shots: up and to each side (the side ones a little at random); the side ones don't hit the
	// victim (out of the way anyway, without a body while slammed).
	if (p->flingSlamAttack && attack == attackAt(S(p)->attacks, p->flingSlamAttack->projectileAttack)) {
		const float pi = 3.14159265358979323846f;
		for (int i = 0; i < 3; i++) {
			Vec3 pos = charProjectileSpawnPositionAt(&p->c, i);
			float angle = pi * 3.0f / 4.0f - pi / 4.0f * (float)i;
			if (i != 1)
				angle += monaRandom(p, -0.2f, 0.2f);
			float cx = (float)cos((double)angle), sy = (float)sin((double)angle);
			if (fabsf(cx) < 1e-07f)
				cx = 0;
			if (fabsf(sy) < 1e-07f)
				sy = 0;
			float y = monaRandom(p, -0.2f, 0.2f);
			Projectile* pr = spawnProjectile(p, attack, pos, (Vec3){ cx, y, sy }, 0);
			if (pr && i != 1)
				pr->ignore = p->c.syncedReactionTarget ? &p->c.syncedReactionTarget->obj : NULL;
		}
		return;
	}
	const AttackStats* special = p->attackStats[TCHR_ATTACK_SPECIAL];
	if (special && attack == attackAt(S(p)->attacks, special->projectileAttack)) {
		const float pi = 3.14159265358979323846f; // (float)Math.PI
		float angle = monaRandom(p, 0.0f, pi * 2.0f);
		for (int j = 0; j < p->pf->specialAttackProjectileCount; j++) {
			Vec3 pos = charProjectileSpawnPositionAt(&p->c, j);
			float r = monaRandom(p, 0.8f, 1.2f);
			float r2 = monaRandom(p, 0.8f, 1.2f);
			// Vector3FromAngle(angle) * r, with Z r2
			float cx = (float)cos((double)angle), sy = (float)sin((double)angle);
			if (fabsf(cx) < 1e-07f)
				cx = 0;
			if (fabsf(sy) < 1e-07f)
				sy = 0;
			spawnProjectile(p, attack, pos, (Vec3){ cx * r, sy * r, r2 }, 0);
			angle += monaRandom(p, pi / 4.0f, pi / 2.0f);
		}
	}
}

static void shootProjectileAttack(Player* p, const AttackStats* attack, int animNumber)
{
	if (!attack)
		return;
	if (mutApplied(p) && mutShootProjectileAttack(p, attack)) // (PlayerMutation.ShootProjectileAttack)
		return;
	if (isCharacter(p, "Mona"))
		monaShootProjectileAttack(p, attack);
	else if (p->chr->kind == TCHR_KIND_KARAI && p->c.currentAttack && p->c.currentAttack == p->attackStats[TCHR_ATTACK_SPECIAL])
		karaiShootSpecial(p, attack);
	else
		baseShootProjectileAttack(p, attack, animNumber);
}

static void handleSuperDiveKickDunk(Player* p);

// ---- Animation events (Character/Player.AnimationMessageReceived) ----

static void karaiSlamEvent(Player* p, Scene* s)
{
	p->karaiHasSlammedOnGround = true;
	Enemy* v = slamVictim(p);
	if (!v)
		return;
	charResetSpeed(&v->c);
	enemyPlayAnimation(v, enemyKnockdownBounceAnim(v));
	charSetPaused(&v->c, true);
	v->c.animRotation = 0;
	charSetFlipped(&v->c, p->c.obj.flipped);
	charSetPosition(&v->c, (Vec3){ p->c.obj.pos.x - 4, p->c.obj.pos.y - 0.1f, p->c.obj.pos.z });
	v->c.cvt->onAnimationEvent(&v->c, s, "Slammed");
	p->karaiIsSlammedVictimThawed = false;
	p->c.currentAttack = p->karaiSlamGroundImpactAttack;
	doGroundImpact(p, p->pf->slamGroundImpactReach, p->pf->slamGroundImpactFreeze);
}

static void onAnimationEvent(Character* ch, Scene* s, const char* event)
{
	Player* p = (Player*)ch;
	if (p->chr->kind == TCHR_KIND_KARAI && !strcmp(event, "Slam") && p->c.state == PLAYER_STATE_SLAM)
		karaiSlamEvent(p, s); // (Karai.AnimationMessageReceived, before Character's Slam)
	charOnThrowImpactEvent(ch, s, event);
	if (isCharacter(p, "Mona") && !strcmp(event, "FlingslamThrow") && slamVictim(p)) {
		// Mona.AnimationMessageReceived: the victim leaves her hands (and its damage lands with its fall)
		Enemy* v = slamVictim(p);
		Vec3 q = v->c.obj.pos;
		charSetPosition(&v->c, (Vec3){ q.x - 8.0f * (float)hValue(p), q.y, q.z + 16 });
		v->shouldCustomSlammedDoKnockdown = true;
		v->applyReactionDamageOnKnockdownBounce = true;
	}
	if (p->chr->kind == TCHR_KIND_KARAI) {
		// Karai.AnimationMessageReceived (before Player's): her super flying kick's activation, jump and landing
		// (where her lightning starts). (Her slam's Slam event is handled before Character's, above.)
		if (!strcmp(event, "Activation")) {
			startSpecialActivation(p);
		} else if (!strcmp(event, "Jump")) {
			const float* j = p->pf->superFlyingKickJumpSpeed;
			float h = (float)hValue(p);
			p->c.speed = (Vec3){ j[0] * h, 0, j[1] };
			p->c.maxSpeed = (Vec3){ j[0] * h, 0, charGravityMax(&p->c) };
			p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		} else if (!strcmp(event, "Landed")) {
			p->sfkShotCount = 0;
			p->c.localTimer = 0;
		}
	}
	// Character
	if (!strcmp(event, "EndOfAntic"))
		onAttackAnticEnd(p);
	else if (!strcmp(event, "StartOfRecovery"))
		onAttackRecoveryStart(p);
	else if (!strcmp(event, "Shoot") && p->c.currentAttack && p->c.currentAttack->projectileAttack >= 0)
		shootProjectileAttack(p, attackAt(S(p)->attacks, p->c.currentAttack->projectileAttack), 0);
	// Player
	if (!strcmp(event, "Landed") && onGround(p)) {
		p->c.maxSpeed.x = 0;
		if (p->c.state == PLAYER_STATE_BACKFLIP) {
			p->c.accel.x = p->settings->backflipDeceleration;
			if (p->c.vehicleType == VEHICLE_NONE)
				spawnEnvFX(p, "Backfliplandingdust", -0.1f, p->c.obj.flipped);
		} else if (p->c.state == PLAYER_STATE_ROUND_OFF) {
			p->c.accel.x = p->settings->roundOffDeceleration;
			if (p->c.vehicleType == VEHICLE_NONE)
				spawnEnvFX(p, "Dustjumplanding", -0.1f, p->c.obj.flipped);
		}
		else if (p->c.state == 59) // roll
			p->c.accel.x = p->settings->rollDeceleration;
		else if (p->c.state == PLAYER_STATE_SLIDING_KICK)
			p->c.accel.x = p->settings->slidingKickDeceleration;
	}
	// Mondo
	if (isMondo(p) && !strcmp(event, "Landed") && p->c.state == PLAYER_STATE_BACKFLIP && !onGround(p))
		p->c.accel.z = charGravityAccel(&p->c);
	else if (isMondo(p) && !strcmp(event, "OverlayStart")) // (his skateboard drawn over him)
		p->underlayOver = true;
	else if (isMondo(p) && !strcmp(event, "OverlayEnd"))
		p->underlayOver = false;
	superFlyingKickOnAnimationEvent(p, event);
	if (!strcmp(event, "SpecialFlash")) {
		if (!p->radicalModeTrailActive) { // (radical mode's trail and flash kept)
			p->trailActive = true;
			flashStartColor(&p->c.flash, FLASH_MODE_TRAIL, p->pf->specialFlashColor, 0, gSettings.specialFlashInterval,
			                gSettings.specialFlashIntervalTimeVisible);
			if (playerIsMutationApplied(p)) // (the mutation's too: drawing only)
				flashStartColor(&p->mutation.flash, FLASH_MODE_TRAIL, p->pf->specialFlashColor, 0,
				                gSettings.specialFlashInterval, gSettings.specialFlashIntervalTimeVisible);
		}
	} else if (!strcmp(event, "SpecialHold")) {
		if (p->specialActivationCanHoldFrame)
			charSetPaused(&p->c, true);
	} else if (!strcmp(event, "Dunk")) {
		handleSuperDiveKickDunk(p);
	}
	// Mona (after Player's): her charged heavy swing's second shot. (FlingslamThrow: with her slam.)
	if (isCharacter(p, "Mona") && !strcmp(event, "Shoot2") && p->c.currentAttack &&
	    p->c.currentAttack == p->attackStats[TCHR_ATTACK_HEAVY_SWING_CHARGED] && p->c.currentAttack->projectileAttack >= 0)
		shootProjectileAttack(p, attackAt(S(p)->attacks, p->c.currentAttack->projectileAttack), 0);
	// (Sound events, and those of attacks not ported yet, aren't handled.)
}

static void stopTrail(Player* p);

// ---- Co-op attacks: the homerun (hitting an enemy another player knocked down), the sandwich attack (two players
// hitting an enemy between them at once) ----

bool playerIsLocal(const SceneObject* o)
{
	if (!o || o->kind != OBJ_PLAYER)
		return false;
	const Player* p = (const Player*)o;
	return !S(p) || p->playerId == S(p)->localPlayerId;
}

// (a stat for this console's own player's save only: IncrementStatForSave(CurrentSave))
static void localStat(const Player* p, int stat, float n)
{
	if (playerIsLocal(&p->c.obj))
		statIncrement(stat, n);
}

// (an achievement for this console's own player's save only: UnlockAchievement(id, CurrentSave))
static void localAchievement(const Player* p, int id)
{
	if (playerIsLocal(&p->c.obj))
		achievementUnlock(id);
}

// GameInfo._stagePlayerCheerUps: how many times each character has cheered up each other one in this stage. Only a
// story or arcade stage's reset fills it (every pair at 0): survival and How To Play keep the last stage's counts, and
// nothing's counted until a stage has been played.
#define CHEER_CHARACTERS 24
static char gCheerCharacters[CHEER_CHARACTERS][32]; // (their internal names, as they come: copies, the levels' go)
static uint8_t gCheerUps[CHEER_CHARACTERS][CHEER_CHARACTERS];
static bool gCheerUpsReady;

void playerResetCheerUps(void)
{
	memset(gCheerUps, 0, sizeof(gCheerUps));
	gCheerUpsReady = true;
}

static int cheerCharacter(const Player* p)
{
	for (int i = 0; i < CHEER_CHARACTERS; i++) {
		if (!gCheerCharacters[i][0])
			snprintf(gCheerCharacters[i], sizeof(gCheerCharacters[i]), "%s", p->pf->internalName);
		if (!strcmp(gCheerCharacters[i], p->pf->internalName))
			return i;
	}
	return -1;
}

// GameInfo.IncrementPlayerCheerUp: this 3DS's player's cheer-up done; the third of the same partner in a stage is
// Sharing Is Caring, Casey cheering up Raphael is Getting Along
static void cheeredUp(const Player* p, const Player* target)
{
	if (!gCheerUpsReady || !target || !playerIsLocal(&p->c.obj))
		return;
	int a = cheerCharacter(p), b = cheerCharacter(target);
	if (a < 0 || b < 0)
		return;
	uint8_t* n = &gCheerUps[a][b];
	if (*n < 255)
		(*n)++;
	if (*n >= 3)
		achievementUnlock(ACH_SHARING_IS_CARING);
	if (isCharacter(p, "Casey") && isCharacter(target, "Raphael"))
		achievementUnlock(ACH_GETTING_ALONG);
}

// Player.StartCoopAttack: this one's call; the partner's reply once the call has stopped (the tick plays it)
static void startCoopAttack(Player* p, const Player* other)
{
	scenePlaySound(S(p), p->pf->infoCoopAttackSound);
	if (other && other->pf && other->pf->infoCoopAttackReplySound[0]) // (SoundID.GetIndex: -1 for none)
		p->coopAttackReplySound = other->pf->infoCoopAttackReplySound;
}

// Player.FindHomerunAttackVictim: an enemy another player knocked down, yet to bounce, one of whose boxes will be in
// the homerun's reach as its antic ends (where its fall takes it by then)
static Enemy* findHomerunAttackVictim(Player* p)
{
	const AttackStats* a = p->attackStats[TCHR_ATTACK_HOMERUN];
	if (!a)
		return NULL;
	float t = animTimeUntilMessageIn(p->c.anim.set, animFind(p->c.anim.set, a->anim), "EndOfAntic");
	if (t < 0)
		return NULL;
	Rect reach = charGetAttackReach(&p->c, a);
	if (p->c.obj.flipped) // (OffsetExt(actor))
		reach.x = -(reach.w + reach.x);
	reach.x += (int)p->c.obj.pos.x;
	reach.y += (int)p->c.obj.pos.y;
	Scene* s = S(p);
	for (int i = 0; i < s->objectCount; i++) {
		if (sceneKindAt(s, i) != OBJ_ENEMY)
			continue;
		Character* e = (Character*)s->objects[i];
		if (!e->obj.active || !e->cvt->isInStateKnockdown(e) || e->hasBounced || e->lastAttacker == &p->c.obj ||
		    !e->lastAttacker || e->lastAttacker->kind != OBJ_PLAYER)
			continue;
		Vec3 acc = { e->accel.x, e->accel.y, -e->accel.z }; // (Acceleration * (1, 1, -1))
		Vec3 at = { e->obj.pos.x + e->speed.x * t + 0.5f * acc.x * t * t, e->obj.pos.y + e->speed.y * t + 0.5f * acc.y * t * t,
		            e->obj.pos.z + e->speed.z * t + 0.5f * acc.z * t * t };
		int dx = (int)(at.x - e->obj.pos.x), dy = (int)((at.y - e->obj.pos.y) - (at.z - e->obj.pos.z)); // (To2D)
		for (int b = 0; b < charVulnBoxCount(e); b++)
			if (rectIntersects(rectOffset(charVulnBox(e, b, true), dx, dy), reach))
				return (Enemy*)e;
	}
	return NULL;
}

// (List.Sort of the sandwich victims by distance: .NET's introsort, unstable, as camblock.c's)
static void sandwichSwapIfGreater(PlayerSandwichInfo* k, int i, int j)
{
	if (i != j && k[i].distSqr > k[j].distSqr) {
		PlayerSandwichInfo t = k[i];
		k[i] = k[j];
		k[j] = t;
	}
}

static void sandwichSwap(PlayerSandwichInfo* k, int i, int j)
{
	PlayerSandwichInfo t = k[i];
	k[i] = k[j];
	k[j] = t;
}

static void sandwichDownHeap(PlayerSandwichInfo* k, int i, int n, int lo)
{
	PlayerSandwichInfo d = k[lo + i - 1];
	while (i <= n / 2) {
		int child = 2 * i;
		if (child < n && k[lo + child - 1].distSqr < k[lo + child].distSqr)
			child++;
		if (!(d.distSqr < k[lo + child - 1].distSqr))
			break;
		k[lo + i - 1] = k[lo + child - 1];
		i = child;
	}
	k[lo + i - 1] = d;
}

static void sandwichIntroSort(PlayerSandwichInfo* k, int lo, int hi, int depthLimit)
{
	while (hi > lo) {
		int size = hi - lo + 1;
		if (size <= 16) {
			if (size == 2) {
				sandwichSwapIfGreater(k, lo, hi);
			} else if (size == 3) {
				sandwichSwapIfGreater(k, lo, hi - 1);
				sandwichSwapIfGreater(k, lo, hi);
				sandwichSwapIfGreater(k, hi - 1, hi);
			} else {
				for (int i = lo; i < hi; i++) {
					int j = i;
					PlayerSandwichInfo t = k[i + 1];
					while (j >= lo && t.distSqr < k[j].distSqr) {
						k[j + 1] = k[j];
						j--;
					}
					k[j + 1] = t;
				}
			}
			return;
		}
		if (depthLimit == 0) {
			for (int i = size / 2; i >= 1; i--)
				sandwichDownHeap(k, i, size, lo);
			for (int i = size; i > 1; i--) {
				sandwichSwap(k, lo, lo + i - 1);
				sandwichDownHeap(k, 1, i - 1, lo);
			}
			return;
		}
		depthLimit--;
		int mid = lo + ((hi - lo) >> 1);
		sandwichSwapIfGreater(k, lo, mid);
		sandwichSwapIfGreater(k, lo, hi);
		sandwichSwapIfGreater(k, mid, hi);
		float pivot = k[mid].distSqr;
		sandwichSwap(k, mid, hi - 1);
		int left = lo, right = hi - 1;
		while (left < right) {
			while (k[++left].distSqr < pivot) {}
			while (pivot < k[--right].distSqr) {}
			if (left >= right)
				break;
			sandwichSwap(k, left, right);
		}
		if (left != hi - 1)
			sandwichSwap(k, left, hi - 1);
		sandwichIntroSort(k, left + 1, hi, depthLimit);
		hi = left - 1;
	}
}

// Player.FindSandwichAttackVictim (none in a network game, nor mutated): of the enemies it faces, on the ground at its
// depth, with this one in the zone on one of their sides, the nearest with another player (facing it too, at its depth)
// in the zone on its other side
static bool findSandwichAttackVictim(Player* p, PlayerSandwichInfo* out)
{
	if (mutApplied(p))
		return false;
	enum { MAX_CANDIDATES = 64 };
	PlayerSandwichInfo list[MAX_CANDIDATES];
	int n = 0;
	Scene* s = S(p);
	Rect z = gSettings.sandwichAttackTriggerZone;
	float px = p->c.obj.pos.x, py = p->c.obj.pos.y;
	for (int i = 0; i < s->objectCount && n < MAX_CANDIDATES; i++) {
		if (sceneKindAt(s, i) != OBJ_ENEMY)
			continue;
		Character* e = (Character*)s->objects[i];
		if (!charIsFacing(&p->c, &e->obj) || !e->obj.active || charIsDead(e) || !e->bodyEnabled || !e->obj.visibleOnScreen ||
		    !charIsOnGround(e) || e->cvt->isInStateKnockdown(e) || e->cvt->isInStateKO(e) || e->state == 8 || // (IsInStateTossed)
		    (e->cvt->isInSynchronizedAttackAsVictim && e->cvt->isInSynchronizedAttackAsVictim(e)) ||
		    e->obj.pos.z != p->c.obj.pos.z)
			continue;
		PlayerSandwichInfo in = { 0 };
		in.victim = (Enemy*)e;
		in.zoneLeft = rectOffset(rectOffset(z, -((z.x + z.w) + z.x), 0), (int)e->obj.pos.x, (int)e->obj.pos.y);
		in.zoneRight = rectOffset(z, (int)e->obj.pos.x, (int)e->obj.pos.y);
		float ddx = px - e->obj.pos.x, ddy = py - e->obj.pos.y;
		in.distSqr = ddx * ddx + ddy * ddy; // (Vector2.DistanceSquared)
		if (rectContainsPoint(in.zoneRight, px, py)) {
			in.otherPlayerCheckLeft = true;
			list[n++] = in;
		} else if (rectContainsPoint(in.zoneLeft, px, py)) {
			in.otherPlayerCheckLeft = false;
			list[n++] = in;
		}
	}
	if (n <= 0)
		return false;
	if (n > 1) {
		int log2 = 0;
		while ((2 << log2) <= n)
			log2++;
		sandwichIntroSort(list, 0, n - 1, 2 * (log2 + 1));
	}
	for (int i = 0; i < s->playerCount; i++) {
		Player* o = s->players[i];
		if (o == p || charIsDead(&o->c) || !o->c.obj.visibleOnScreen || !isOnGround(o) || !charIsFacing(&p->c, &o->c.obj) ||
		    o->c.obj.pos.z != p->c.obj.pos.z)
			continue;
		for (int k = 0; k < n; k++)
			if (rectContainsPoint(list[k].otherPlayerCheckLeft ? list[k].zoneLeft : list[k].zoneRight, o->c.obj.pos.x,
			                      o->c.obj.pos.y)) {
				*out = list[k];
				out->otherPlayer = o;
				return true;
			}
	}
	return false;
}

// Player.CanOtherStartSandwichAttack: asked recently enough for the other to join in
static bool canOtherStartSandwichAttack(const Player* p)
{
	return p->hasSandwich && p->sandwich.requestTimer <= gSettings.sandwichAttackInputWindow;
}

// Player.SetSandwichAttackInfo: told of `sender`'s victim info (NULL: its info gone)
static void setSandwichAttackInfo(Player* p, const Player* sender, PlayerSandwichInfo* info)
{
	if (!info && p->otherSandwich && p->otherSandwich->otherPlayer == sender)
		p->otherSandwich = NULL;
	else
		p->otherSandwich = info;
}

// Player.DoSandwichAttack: the other has joined in: this one's attack becomes the sandwich attack too
static void doSandwichAttack(Player* p)
{
	if (p->hasSandwich)
		p->sandwich.canStartAttack = true;
}

// ---- The tubular spin: a player starting its stationary attack throws a partner in its dive kick, who flies off
// spinning ----

// Rectangle.Raycast with a RayCastInfo's own tests: the edges that face the segment's way (the start inside doesn't
// count); ParisMath.Intersects for each
static bool segmentsIntersect(float a1x, float a1y, float a2x, float a2y, float b1x, float b1y, float b2x, float b2y)
{
	float vx = a2x - a1x, vy = a2y - a1y, wx = b2x - b1x, wy = b2y - b1y;
	float num = vx * wy - vy * wx;
	if (num == 0)
		return false;
	float dx = b1x - a1x, dy = b1y - a1y;
	float t = (dx * wy - dy * wx) / num;
	if (t < 0 || t > 1)
		return false;
	float u = (dx * vy - dy * vx) / num;
	return !(u < 0 || u > 1);
}

static bool rectRaycast(Rect r, float x0, float y0, float x1, float y1)
{
	float left = (float)r.x, right = (float)(r.x + r.w);
	float hi = (float)(r.y + r.h > r.y ? r.y + r.h : r.y), lo = (float)(r.y + r.h < r.y ? r.y + r.h : r.y);
	float dx = x1 - x0, dy = y1 - y0;
	if (dy != 0 && dy < 0 && segmentsIntersect(x0, y0, x1, y1, left, hi, right, hi)) // (Ceiling: the far edge)
		return true;
	if (dy != 0 && !(dy < 0) && segmentsIntersect(x0, y0, x1, y1, left, lo, right, lo)) // (Floor)
		return true;
	if (dx != 0 && !(dx < 0) && segmentsIntersect(x0, y0, x1, y1, left, lo, left, hi)) // (Left)
		return true;
	if (dx != 0 && dx < 0 && segmentsIntersect(x0, y0, x1, y1, right, lo, right, hi)) // (Right)
		return true;
	return false;
}

// Player.FindTubularSpinPlayerToThrow: another player in its dive kick (still catchable), on screen, the two facing each
// other, within the trigger's depth of this one, whose path over the trigger window (its speed and acceleration, in X
// and height) crosses the trigger zone in front of this one
static Player* findTubularSpinPlayerToThrow(Player* p)
{
	Scene* s = S(p);
	const Range d = gSettings.tubularSpinTriggerZoneDepth;
	for (int i = 0; i < s->playerCount; i++) {
		Player* o = s->players[i];
		if (o == p || !playerIsInDiveKick(o) || !o->canDoTubularSpin || !o->c.obj.visibleOnScreen ||
		    !charIsFacing(&p->c, &o->c.obj) || !charIsFacing(&o->c, &p->c.obj))
			continue;
		float lo = d.min + p->c.obj.pos.y, hi = d.max + p->c.obj.pos.y; // (Range.Offset, IsWithin)
		if (!(o->c.obj.pos.y >= lo && o->c.obj.pos.y <= hi))
			continue;
		Rect r = gSettings.tubularSpinTriggerZone;
		if (p->c.obj.flipped) // (Flip(IsFacingRight))
			r.x = -(r.w + r.x);
		r.x += (int)p->c.obj.pos.x; // (OffsetExt: X and height)
		r.y += (int)p->c.obj.pos.z;
		float ax = o->c.accel.x, az = 0.0f - o->c.accel.z;
		if (o->c.speed.x == o->c.maxSpeed.x)
			ax = 0;
		float w = gSettings.tubularSpinTriggerWindow, w2 = (float)pow((double)w, 2.0);
		float sx = o->c.obj.pos.x, sz = o->c.obj.pos.z;
		float ex = sx + o->c.speed.x * w + 0.5f * ax * w2, ez = sz + o->c.speed.z * w + 0.5f * az * w2;
		if (rectRaycast(r, sx, sz, ex, ez))
			return o;
	}
	return NULL;
}

static void tubularSpinMessage(Player* p, Player* sender, int type);

// (Character._delayedOutgoingMessages: sent as its next tick starts)
static void queueMessage(Player* p, Player* to, uint8_t type)
{
	if (p->delayedMessageCount < sizeof(p->delayedMessages) / sizeof(p->delayedMessages[0])) {
		p->delayedMessages[p->delayedMessageCount].to = to;
		p->delayedMessages[p->delayedMessageCount++].type = type;
	}
}

static void sendDelayedMessages(Player* p)
{
	for (int i = 0; i < p->delayedMessageCount; i++) {
		Player* to = p->delayedMessages[i].to;
		uint8_t type = p->delayedMessages[i].type;
		if (to) // (SendMessageTo: none to nobody)
			tubularSpinMessage(to, p, type);
	}
	p->delayedMessageCount = 0;
}

// Player.DoTubularSpinThrown: the thrower's call (NULL: it gave up); not in its dive kick any more, it tells the
// thrower off
static void doTubularSpinThrown(Player* p, Player* thrower)
{
	if (playerIsInDiveKick(p))
		p->tubularSpinThrownPartner = thrower;
	else
		queueMessage(p, thrower, 102);
}

// Player.CancelTubularSpinThrower: the partner won't be thrown
static void cancelTubularSpinThrower(Player* p, Player* thrown)
{
	(void)thrown;
	p->tubularSpinPlayerToThrow = NULL;
	if (p->c.state == PLAYER_STATE_TUBULAR_SPIN_THROWER) {
		Ctx c = ctxOf(p);
		changeState(&c, PLAYER_STATE_IDLE);
	}
}

// Player.DoTubularSpinThrower: the partner has come down to it: the throw (else the other is told off)
static void doTubularSpinThrower(Player* p, Player* thrown)
{
	if (p->tubularSpinPlayerToThrow == thrown) {
		localStat(p, STAT_TEAM_ATTACKS_PERFORMED, 1);
		playAnimation(p, "TubularspinThrowStartup", false, 1);
	} else if (thrown) {
		queueMessage(p, thrown, 101);
	}
}

// Player.ProcessMessage 99-102, from the other player (GameObjectNetworkMessageExtraInfo: the sender)
static void tubularSpinMessage(Player* p, Player* sender, int type)
{
	if (!sender)
		return;
	switch (type) {
	case 99: // (the thrower's call)
		doTubularSpinThrown(p, sender);
		break;
	case 100: // (the thrown, come down to the thrower)
		doTubularSpinThrower(p, sender);
		break;
	case 101: // (the thrower gave up)
		if (sender == p->tubularSpinThrownPartner)
			doTubularSpinThrown(p, NULL);
		break;
	case 102: // (the thrown won't be)
		cancelTubularSpinThrower(p, sender);
		break;
	}
}

bool playerSandwichOnlyHitsVictim(const Player* p, const Character* victim)
{
	return p->hasSandwich && p->c.state == PLAYER_STATE_SANDWICH_ATTACK && &p->sandwich.victim->c != victim;
}

// An attack opener's co-op check (Player's stationary and moving attacks, as they start): a sandwich attack if the
// other player asked for one on the same enemy; else a homerun at a knocked-down enemy; else the opener, the other
// player told of this one's sandwich victim. True if it went to the sandwich attack or the homerun.
static bool startCoopOpener(Ctx* c, uint8_t openerState)
{
	Player* p = c->p;
	p->hasSandwich = findSandwichAttackVictim(p, &p->sandwich);
	if (p->hasSandwich && p->otherSandwich && p->otherSandwich->victim == p->sandwich.victim &&
	    canOtherStartSandwichAttack(p->sandwich.otherPlayer)) {
		doSandwichAttack(p->sandwich.otherPlayer);
		changeState(c, PLAYER_STATE_SANDWICH_ATTACK);
		return true;
	}
	// (the stationary opener: a tubular spin, throwing a partner in its dive kick)
	if (openerState == PLAYER_STATE_STATIONARY_ATTACK && (p->tubularSpinPlayerToThrow = findTubularSpinPlayerToThrow(p))) {
		p->hasSandwich = false;
		changeState(c, PLAYER_STATE_TUBULAR_SPIN_THROWER);
		return true;
	}
	if (findHomerunAttackVictim(p)) {
		p->hasSandwich = false;
		changeState(c, PLAYER_STATE_HOMERUN_ATTACK);
		return true;
	}
	if (p->hasSandwich && p->sandwich.otherPlayer)
		setSandwichAttackInfo(p->sandwich.otherPlayer, p, &p->sandwich);
	changeState(c, openerState);
	return false;
}

// ---- States ----

static bool shouldRevive(Ctx* c);
static bool shouldCheerUp(Ctx* c);
static uint8_t koState(const Player* p);

static void checkIdleInputs(Ctx* c, float dt, bool canGoIdle)
{
	Player* p = c->p;
	if (playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND)) {
		if (tryStartAttack(p, TCHR_ATTACK_WHIRLWIND))
			changeState(c, PLAYER_STATE_WHIRLWIND_ATTACK);
	} else if (shouldBackflip(p)) {
		doBackflipOrRoundoff(c, getDirection(c));
	} else if (shouldJump(p)) {
		changeState(c, PLAYER_STATE_JUMP);
	} else if (!charIsFrozen(&p->c) && !onGround(p)) { // (not while frozen: no floor contact then)
		changeState(c, PLAYER_STATE_FALL);
	} else if (shouldAttack(p)) {
		if (mutApplied(p)) {
			startMutationAttack(p, p->mutation.standard);
			return;
		}
		bool back = shouldDoBackKickAttack(p);
		if (!tryStartAttack(p, back ? TCHR_ATTACK_BACK_KICK : TCHR_ATTACK_STATIONARY1))
			return;
		if (back)
			changeState(c, PLAYER_STATE_BACK_KICK);
		else
			startCoopOpener(c, PLAYER_STATE_STATIONARY_ATTACK); // (or a co-op attack)
	} else if (shouldTaunt(p)) {
		changeState(c, canUseRadicalMode(p) ? PLAYER_STATE_RADICAL_MODE_START : PLAYER_STATE_TAUNT);
	} else if (shouldRevive(c)) {
		changeState(c, PLAYER_STATE_REVIVE);
	} else if (shouldCheerUp(c)) {
		changeState(c, PLAYER_STATE_CHEER_UP);
	} else {
		if (checkHeavyAttack(c, dt, false, false) || checkSpecialAttack(c, false))
			return;
		if (!mutApplied(p) && shouldHeavyAttack(p)) {
			Vec2 d = getDirection(c);
			if (d.x * d.x + d.y * d.y > 0 && fabsf(d.y) >= fabsf(d.x) && d.y < 0 &&
			    tryStartAttack(p, TCHR_ATTACK_RISING_KICK)) {
				if (d.x != 0)
					p->c.obj.flipped = d.x < 0;
				changeState(c, PLAYER_STATE_RISING_KICK);
			}
			if (p->c.stateChanged)
				return;
		}
		selectMovementState(c, canGoIdle);
	}
}

static void stateIdle(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		bool riding = p->c.vehicleType != VEHICLE_NONE;
		charStartHandleRunToIdle(&p->c, ch->idleAnim);
		if (p->c.previousState == PLAYER_STATE_SPRINT) {
			p->c.accel = (Vec3){ ch->sprintDeceleration, ch->sprintDeceleration, charGravityAccel(&p->c) };
			if (fabsf(p->c.speed.x) > curRunSpeed(p) * 0.75f && !riding)
				spawnEnvFX(p, "DustSliding", 0.1f, p->c.speed.x < 0);
			if (!riding)
				playAnimation(p, "SprintStop", false, 1);
		} else {
			Vec2 dec = mutApplied(p) ? curWalkAccel(p) : (Vec2){ ch->walkDeceleration[0], ch->walkDeceleration[1] };
			if (dec.x == 0 && dec.y == 0)
				p->c.speed = (Vec3){ 0, 0, 0 };
			p->c.accel = (Vec3){ dec.x, dec.y, charGravityAccel(&p->c) };
			if (!riding && !animIs(p, ch->idleAnim))
				playAnimation(p, ch->idleAnim, false, 1);
		}
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		p->idleWaitTimer = p->random(p->randomCtx, p->settings->idleWaitInitialDelayMin, p->settings->idleWaitInitialDelayMax);
		p->idleWaitCount = 0;
		break;
	}
	case STEP_TICK:
		charUpdateHandleRunToIdle(&p->c, ch->idleAnim);
		if (!p->currentCutscene)
			p->totalTimeIdle += dt;
		if (!p->htp.active && !mutApplied(p)) { // (not a How To Play's player, not mutated)
			p->idleWaitTimer -= dt;
			if (p->idleWaitTimer <= 0) {
				playAnimation(p, "Idlewait", false, 1);
				p->idleWaitCount++;
				p->idleWaitTimer = p->random(p->randomCtx, p->settings->idleWaitDelayMin, p->settings->idleWaitDelayMax) +
				                   (float)p->idleWaitCount * p->settings->idleWaitConsecutiveDelayAdd;
			}
		}
		if (p->c.anim.finished && (animIs(p, "Idlewait") || animIs(p, "SprintStop")))
			playAnimation(p, ch->idleAnim, false, 1);
		updateSprintCheck(p, dt, false);
		if (charIsDead(&p->c)) // (IsKO)
			playerKill(c);
		else
			checkIdleInputs(c, dt, false);
		break;
	}
	if (mutApplied(p))
		mutOnStateIdle(p, step);
}

static bool checkGrabTrigger(Ctx* c, float dt);

static void stateWalk(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		charStartWalking(&p->c, S(p));
		p->c.accel.z = charGravityAccel(&p->c);
		p->c.maxSpeed.z = charGravityMax(&p->c);
		handleMovement(c, false);
		if (!p->c.turningAround)
			playAnimation(p, p->c.vehicleType == VEHICLE_NONE ? "Walk" : p->chr->idleAnim, false, 1);
		startSprintCheck(c);
		p->grabTriggerTimer = 0;
		p->grabTriggerPotentialTarget = NULL;
		break;
	case STEP_TICK: {
		charUpdateWalking(&p->c, S(p));
		bool moving = handleMovement(c, false);
		updateSprintCheck(p, dt, moving);
		Vec2 d = getDirection(c);
		if (p->c.vehicleType == VEHICLE_NONE && !p->c.turningAround)
			playAnimation(p, d.y < 0 ? "Walkup" : "Walk", true, 1);
		if (playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND)) {
			if (tryStartAttack(p, TCHR_ATTACK_WHIRLWIND)) {
				changeState(c, PLAYER_STATE_WHIRLWIND_ATTACK);
				return;
			}
			break;
		}
		if (shouldBackflip(p)) {
			doBackflipOrRoundoff(c, d);
			return;
		}
		if (shouldJump(p)) {
			changeState(c, PLAYER_STATE_JUMP);
			return;
		}
		if (shouldTaunt(p)) {
			changeState(c, canUseRadicalMode(p) ? PLAYER_STATE_RADICAL_MODE_START : PLAYER_STATE_TAUNT);
			return;
		}
		if (!onGround(p)) {
			changeState(c, PLAYER_STATE_FALL);
			return;
		}
		if (shouldAttack(p)) {
			if (mutApplied(p)) {
				startMutationAttack(p, p->mutation.standardMoving ? p->mutation.standardMoving : p->mutation.standard);
				return;
			}
			bool back = shouldDoBackKickAttack(p);
			if (tryStartAttack(p, back ? TCHR_ATTACK_BACK_KICK : TCHR_ATTACK_MOVING1)) {
				if (back)
					changeState(c, PLAYER_STATE_BACK_KICK);
				else
					startCoopOpener(c, PLAYER_STATE_MOVING_ATTACK); // (or a co-op attack; no tubular spin moving)
			}
			if (p->c.stateChanged)
				return;
			break;
		}
		if (shouldSpecialAttack(p, true)) {
			if (mutApplied(p)) {
				if (tryStartMutationAttack(p, p->mutation.special))
					startMutationAttack(p, p->mutation.special);
			} else if (specialPorted(p, PLAYER_STATE_SPECIAL_ATTACK) && tryStartAttack(p, TCHR_ATTACK_SPECIAL)) {
				changeState(c, PLAYER_STATE_SPECIAL_ATTACK);
			}
			return;
		}
		if (shouldRevive(c)) {
			changeState(c, PLAYER_STATE_REVIVE);
			return;
		}
		if (shouldCheerUp(c)) {
			changeState(c, PLAYER_STATE_CHEER_UP);
			return;
		}
		if (doSprintCheck(c, true))
			return;
		if (!moving) {
			if (doSprintCheck(c, false))
				return;
			if (p->sprintDigitalDoubleTapTimer <= 0 &&
			    (sprintOnAnalogFlick(p) || p->sprintAnalogDoubleTapTimer <= 0)) {
				changeState(c, PLAYER_STATE_IDLE);
				return;
			}
		} else if (shouldHeavyAttack(p)) {
			if (!(d.x * d.x + d.y * d.y > 0))
				break;
			if (fabsf(d.x) >= fabsf(d.y)) {
				p->heavyAttackTriggerTimer += dt;
				if (p->heavyAttackTriggerTimer > p->settings->heavyAttackTriggerDelay &&
				    (mutApplied(p) ? tryStartMutationAttack(p, p->mutation.heavySwing) : tryStartAttack(p, TCHR_ATTACK_HEAVY_SWING))) {
					if (d.x != 0)
						p->c.obj.flipped = d.x < 0;
					changeState(c, PLAYER_STATE_HEAVY_SWING_CHARGING);
					return;
				}
			} else {
				p->heavyAttackTriggerTimer = 0;
			}
		} else if (checkGrabTrigger(c, dt)) {
			return;
		}
		break;
	}
	case STEP_DESTRUCTOR:
		charEndWalking(&p->c, S(p));
		if (p->c.turningAround && p->c.nextState != PLAYER_STATE_IDLE) {
			p->c.obj.flipped = !p->c.obj.flipped;
			p->c.turningAround = false;
		}
		break;
	}
	if (mutApplied(p))
		mutOnStateWalk(p, step);
}

static Character* getGrabVictim(Player* p);

static void stateSprint(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	float runSpeed = mutApplied(p) ? mutRunSpeed(p) : ch->runSpeed * p->movementSpeedMultiplier;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		if (mutApplied(p) && p->mutation.info->runStartSpeedUsed)
			p->c.speed = (Vec3){ p->mutation.info->runStartSpeed * 1.0f * p->sprintDir, p->mutation.info->runStartSpeed * 0.0f * p->sprintDir,
			                     charGravityMax(&p->c) };
		p->c.accel.x = mutApplied(p) ? p->mutation.info->runAcceleration : ch->runAcceleration[0];
		p->c.accel.y = mutApplied(p) ? p->mutation.info->runAcceleration : ch->runAcceleration[1];
		Vec2 max = { runSpeed * 1.0f * p->sprintDir, runSpeed * 0.0f * p->sprintDir };
		p->c.maxSpeed = (Vec3){ max.x, max.y, charGravityMax(&p->c) };
		if (max.x != 0)
			p->c.obj.flipped = max.x < 0;
		// Player.StartRunning: Character's (the run, the board's sparks), and the dust when on foot
		charStartRunning(&p->c, S(p), runAnim(p));
		if (p->c.vehicleType == VEHICLE_NONE)
			spawnEnvFX(p, "Sprintdustfx", 0.1f, p->c.obj.flipped);
		p->c.localTimer = 0;
		break;
	}
	case STEP_TICK: {
		charUpdateRunning(&p->c, S(p));
		p->timeSprinting += dt;
		p->c.localTimer += dt;
		if (runSpeed == 0) {
			startSprintCheck(c);
			Vec2 d = getDirection(c);
			updateSprintCheck(p, dt, d.x != 0 || d.y != 0);
		}
		if (mutApplied(p) && (charHasCollidedWithPlayfieldOnX(&p->c) || p->c.col.camera.x != 0)) { // (into a wall)
			changeState(c, 84);
			return;
		}
		if (playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND)) {
			if (tryStartAttack(p, TCHR_ATTACK_WHIRLWIND)) {
				changeState(c, PLAYER_STATE_WHIRLWIND_ATTACK);
				return;
			}
			break;
		}
		if (shouldSlide(p)) {
			if (tryStartAttack(p, TCHR_ATTACK_SLIDING_KICK))
				changeState(c, PLAYER_STATE_SLIDING_KICK);
			return;
		}
		if (shouldAttack(p)) {
			if (mutApplied(p)) {
				startMutationAttack(p, p->mutation.standard);
				return;
			}
			if (tryStartAttack(p, TCHR_ATTACK_SHOULDER_BASH))
				changeState(c, PLAYER_STATE_SHOULDER_BASH);
			return;
		}
		if (shouldBackflip(p)) {
			doBackflipOrRoundoff(c, getDirection(c));
			return;
		}
		if (shouldSpecialAttack(p, true)) {
			if (mutApplied(p)) {
				if (tryStartMutationAttack(p, p->mutation.special))
					startMutationAttack(p, p->mutation.special);
			} else if (specialPorted(p, PLAYER_STATE_SPECIAL_ATTACK) && tryStartAttack(p, TCHR_ATTACK_SPECIAL)) {
				changeState(c, PLAYER_STATE_SPECIAL_ATTACK);
			}
			return;
		}
		if (shouldTaunt(p)) {
			if (canUseRadicalMode(p))
				changeState(c, PLAYER_STATE_RADICAL_MODE_START);
			return;
		}
		if (isDoingRoomExit(p) && shouldJump(p)) {
			changeState(c, PLAYER_STATE_JUMP);
			return;
		}
		if (!charIsFrozen(&p->c) && !onGround(p)) { // (not while frozen: no floor contact then)
			changeState(c, PLAYER_STATE_FALL);
			return;
		}
		if ((getGrabVictim(p) || p->c.col.camera.x != 0 || p->c.col.correction.x != 0 ||
		     (mutApplied(p) && p->mutation.info->sprintMaximumDuration > 0 && p->c.localTimer >= p->mutation.info->sprintMaximumDuration)) &&
		    !S(p)->switchingScene && !isDoingRoomExit(p)) { // (an enemy to grab right there, or a wall: it stops)
			changeState(c, PLAYER_STATE_IDLE);
			return;
		}
		Vec2 d = getDirection(c);
		if (d.x == 0 && d.y == 0 && !sprintOnAnalogFlick(p)) {
			if (p->c.localTimer >= (mutApplied(p) ? p->mutation.info->sprintMinimumDuration : p->settings->sprintMinimumDuration)) {
				changeState(c, PLAYER_STATE_IDLE);
				return;
			}
			break;
		}
		if ((fabsf(d.x) < fabsf(d.y) || (d.x != 0 && signf(d.x) != p->sprintDir)) && !isDoingRoomExit(p)) {
			if (fabsf(p->c.speed.x) > runSpeed * 0.75f && p->c.vehicleType == VEHICLE_NONE)
				spawnEnvFX(p, "DustSliding", 0.1f, p->c.speed.x < 0);
			changeState(c, PLAYER_STATE_WALK);
			return;
		}
		// (The game means to clamp d.y to +-sqrt(2)/2 here, but discards the result.)
		p->c.maxSpeed.y = p->settings->sprintMaxVerticalSpeed * d.y;
		break;
	}
	case STEP_DESTRUCTOR:
		p->sprintDir = 0;
		p->sprintAnalogFlickTimer = 0;
		resetSprintCheck(p);
		charEndRunning(&p->c, S(p));
		break;
	}
	if (mutApplied(p))
		mutOnStateSprint(c, step, dt);
}

// Steering in the air after a jump, shared by the jump and fall states.
static bool airMovement(Ctx* c)
{
	Player* p = c->p;
	bool moving = handleMovement(c, false);
	if (p->isSprintJump) {
		if (moving) {
			Vec2 d = getDirection(c);
			if (fabsf(d.x) < fabsf(d.y) || signf(d.x) != p->sprintDir)
				p->isSprintJump = false;
		} else {
			float walk = mutApplied(p) ? mutWalkSpeed(p) : p->chr->walkSpeed * p->movementSpeedMultiplier;
			p->c.maxSpeed = (Vec3){ walk * 1.0f * p->sprintDir, walk * 0.0f * p->sprintDir, charGravityMax(&p->c) };
		}
	}
	return moving;
}

// Jump attacks: the aerial combo for double jumpers, else a dive kick (or, after a super jump, the
// flying guillotine or somersault).
static void startJumpAttack(Ctx* c)
{
	Player* p = c->p;
	if (p->chr->canDoubleJump) {
		if (tryStartAttack(p, TCHR_ATTACK_AERIAL1))
			changeState(c, PLAYER_STATE_AERIAL_ATTACK);
	} else if (tryStartAttack(p, TCHR_ATTACK_DIVE_KICK)) {
		changeState(c, PLAYER_STATE_DIVE_KICK);
	}
}

static void startSuperJumpAttack(Ctx* c)
{
	Player* p = c->p;
	if (p->chr->hasFlyingGuillotine) {
		if (tryStartAttack(p, TCHR_ATTACK_FLYING_GUILLOTINE))
			changeState(c, PLAYER_STATE_FLYING_GUILLOTINE);
	} else if (tryStartAttack(p, TCHR_ATTACK_SOMERSAULT)) {
		changeState(c, PLAYER_STATE_SOMERSAULT);
	}
}

static void stateJump(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	if (isMondo(p)) {
		if (step == STEP_TICK) {
			if (p->superJumpDoubleTapTimer > 0 && wallJumpRequested(c)) {
				changeState(c, PLAYER_STATE_WALL_JUMP);
				return;
			}
			p->wallJumpMovementDelayTimer -= dt;
			p->diveKickBounceMovementDelayTimer -= dt;
		} else if (step == STEP_DESTRUCTOR && p->c.nextState != PLAYER_STATE_FALL) {
			p->wallJumpMovementDelayTimer = 0;
			p->diveKickBounceMovementDelayTimer = 0;
		}
	}
	// (Player.StateJump's destructor: the super jump flash ends unless it falls on.)
	if (step == STEP_DESTRUCTOR && p->c.flash.anim == &p->superJumpFlash && p->c.nextState != PLAYER_STATE_FALL)
		flashStop(&p->c.flash);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		playAnimation(p, "JumpUp", false, 1);
		if (shouldHandleMovementJump(p))
			handleMovement(c, false);
		p->isSprintJump = p->c.previousState == PLAYER_STATE_SPRINT;
		p->isDoubleJump = ch->canDoubleJump && (p->c.previousState == PLAYER_STATE_JUMP ||
		                                        p->c.previousState == PLAYER_STATE_FALL ||
		                                        (p->c.previousState >= 16 && p->c.previousState <= 19));
		p->isSuperJump = p->isSprintJump;
		Vec2 v = getDirection(c);
		if (p->isSprintJump)
			v = (Vec2){ p->sprintDir, 0 };
		if (sqrtf(v.x * v.x + v.y * v.y) != 0) {
			float walk = curWalkSpeed(p);
			p->c.speed.x = walk * signf(v.x);
			p->c.speed.y = walk * signf(v.y);
		}
		if (p->isSuperJump)
			startJump(p, p->settings->superJumpImpulseSprint, true);
		else
			startJump(p, p->settings->jumpImpulse, p->c.previousState != PLAYER_STATE_DIVE_KICK);
		p->superJumpDoubleTapTimer = p->settings->superJumpDoubleTapTime;
		if (p->c.vehicleType == VEHICLE_NONE)
			spawnEnvFX(p, "DustJump", -0.1f, p->c.obj.flipped);
		if (p->isSuperJump) {
			spawnEnvFX(p, "SpeedlinesSuperJump", -0.2f, p->c.obj.flipped);
			spawnSuperJumpFX(p);
		} else if (p->c.vehicleType == VEHICLE_CHEAPSKATE_PLAYER) {
			localStat(p, STAT_KICKFLIPS_ON_CHEAPSKATE, 1);
		}
		break;
	}
	case STEP_TICK:
		p->timeInAir += dt;
		if (!p->isFullJump)
			p->isFullJump = !held(c, PLAYER_BUTTON_JUMP);
		if (checkHeavyAttack(c, dt, true, false))
			return;
		if (!p->isSuperJump && !p->isDoubleJump) {
			p->superJumpDoubleTapTimer -= dt;
			if (pressed(c, PLAYER_BUTTON_JUMP) && p->superJumpDoubleTapTimer > 0) {
				if (ch->canDoubleJump && !mutApplied(p))
					doDoubleJump(p);
				else
					doSuperJump(p);
			}
		}
		if (p->c.speed.z < 0)
			p->c.accel.z = charGravityAccel(&p->c);
		if (p->c.speed.z < p->settings->jumpPeakRequiredSpeed && animIs(p, "JumpUp"))
			playAnimation(p, "JumpRoll", false, 1);
		if (shouldHandleMovementJump(p))
			airMovement(c);
		if (playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND)) {
			if (tryStartAttack(p, TCHR_ATTACK_WHIRLWIND)) {
				changeState(c, PLAYER_STATE_WHIRLWIND_ATTACK);
				return;
			}
		} else if ((double)p->c.speed.z < 0.0) {
			changeState(c, PLAYER_STATE_FALL);
		} else if (onGround(p)) {
			changeState(c, PLAYER_STATE_LAND);
		} else if (shouldSpecialAttack(p, true)) {
			if (mutApplied(p)) {
				if (tryStartMutationAttack(p, p->mutation.special))
					startMutationAttack(p, p->mutation.special);
				return;
			}
			// (Arcade unlocks the air special.)
			if (currentJumpHeight(p) > ch->superDiveKickMinHeight && specialPorted(p, PLAYER_STATE_SUPER_DIVE_KICK) &&
			    tryStartAttack(p, TCHR_ATTACK_SUPER_DIVE_KICK))
				changeState(c, PLAYER_STATE_SUPER_DIVE_KICK);
		} else if (shouldTaunt(p)) {
			if (canUseRadicalMode(p))
				changeState(c, PLAYER_STATE_RADICAL_MODE_START);
		} else if (currentJumpHeight(p) > ch->diveKickMinHeight && !p->isSuperJump && shouldAttack(p)) {
			if (mutApplied(p)) {
				startMutationAttack(p, mutAirAttack(p));
				return;
			}
			startJumpAttack(c);
		} else if (currentJumpHeight(p) > ch->flyingGuillotineMinHeight && p->isSuperJump && !p->isDoubleJump &&
		           shouldAttack(p)) {
			if (mutApplied(p)) {
				startMutationAttack(p, mutAirAttack(p));
				return;
			}
			startSuperJumpAttack(c);
		}
		if (isMondo(p))
			mondoAirTail(c, true);
		break;
	case STEP_DESTRUCTOR:
		if (isMondo(p) && p->c.nextState != PLAYER_STATE_FALL)
			p->isJumpAfterDiveKick = false;
		break;
	}
	if (mutApplied(p))
		mutOnStateJump(p, step);
}

static void stateFall(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	if (isMondo(p)) {
		if (step == STEP_TICK) {
			if (wallJumpRequested(c)) {
				changeState(c, PLAYER_STATE_WALL_JUMP);
				return;
			}
			p->wallJumpMovementDelayTimer -= dt;
			p->diveKickBounceMovementDelayTimer -= dt;
		} else if (step == STEP_DESTRUCTOR) {
			p->wallJumpMovementDelayTimer = 0;
			p->diveKickBounceMovementDelayTimer = 0;
		}
	}
	// (Player.StateFall's destructor: the super jump flash ends.)
	if (step == STEP_DESTRUCTOR && p->c.flash.anim == &p->superJumpFlash)
		flashStop(&p->c.flash);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (p->c.previousState != PLAYER_STATE_JUMP) {
			p->isSprintJump = false;
			p->isSuperJump = false;
			playAnimation(p, "JumpFall", false, 1);
		}
		if (p->spawnDroppingIn) {
			setCollideWithCamera(p, true);
			p->c.collideWithCameraTop = false;
		}
		break;
	case STEP_TICK: {
		p->timeInAir += dt;
		if (p->c.anim.finished && animIs(p, "JumpRoll"))
			playAnimation(p, "JumpFall", false, 1);
		bool moving = false;
		if (shouldHandleMovementJump(p)) {
			bool wasSprintJump = p->isSprintJump;
			moving = airMovement(c);
			if (!wasSprintJump && p->chr->canDoubleJump && !p->isDoubleJump && pressed(c, PLAYER_BUTTON_JUMP) && !mutApplied(p)) {
				doDoubleJump(p);
				changeState(c, PLAYER_STATE_JUMP);
				return;
			}
		}
		startSprintCheck(c);
		updateSprintCheck(p, dt, moving);
		if (playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND)) {
			if (tryStartAttack(p, TCHR_ATTACK_WHIRLWIND)) {
				changeState(c, PLAYER_STATE_WHIRLWIND_ATTACK);
				return;
			}
		} else if (onGround(p)) {
			if (!doSprintCheck(c, moving))
				changeState(c, PLAYER_STATE_LAND);
		} else if (shouldSpecialAttack(p, true)) {
			if (mutApplied(p)) {
				if (tryStartMutationAttack(p, p->mutation.special))
					startMutationAttack(p, p->mutation.special);
				return;
			}
			// (How To Play's scripted player: the dive kick whatever the attack says)
			if ((specialPorted(p, PLAYER_STATE_SUPER_DIVE_KICK) && tryStartAttack(p, TCHR_ATTACK_SUPER_DIVE_KICK)) ||
			    p->htp.controlled)
				changeState(c, PLAYER_STATE_SUPER_DIVE_KICK);
		} else if (shouldTaunt(p)) {
			if (canUseRadicalMode(p))
				changeState(c, PLAYER_STATE_RADICAL_MODE_START);
		} else if (!p->isSuperJump && shouldAttack(p)) {
			if (mutApplied(p)) {
				startMutationAttack(p, mutAirAttack(p));
				return;
			}
			startJumpAttack(c);
		} else if (p->isSuperJump && shouldAttack(p)) {
			if (mutApplied(p)) {
				startMutationAttack(p, mutAirAttack(p));
				return;
			}
			startSuperJumpAttack(c);
		}
		if (p->spawnDroppingIn) {
			float top = p->c.obj.pos.y + (float)p->c.box.y;
			if ((p->c.obj.visibleOnScreen && top < c->cam->y) || top + (float)p->c.box.h > c->cam->y + (float)CAMERA_FRAME_H)
				setCollideWithCamera(p, true);
		}
		if (isMondo(p))
			mondoAirTail(c, false);
		break;
	}
	case STEP_DESTRUCTOR:
		p->c.collideWithCameraTop = true;
		if (isMondo(p))
			p->isJumpAfterDiveKick = false;
		break;
	}
	if (mutApplied(p))
		mutOnStateFall(p, step);
}

static void stateLand(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->c.speed = (Vec3){ 0, 0, 0 };
		p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		if (p->c.vehicleType == VEHICLE_NONE)
			spawnEnvFX(p, "Dustjumplanding", -0.1f, p->c.obj.flipped);
		break;
	case STEP_TICK: {
		Vec2 d = getDirection(c);
		bool moving = d.x != 0 || d.y != 0;
		updateSprintCheck(p, dt, moving);
		if (!doSprintCheck(c, moving))
			selectMovementState(c, true);
		break;
	}
	}
	if (mutApplied(p))
		mutOnStateLand(p, step);
}

// Player.BaseStateAttack: the shared logic of combo attacks (and of the attacks built on them).
// Player.HandleDeflect: the attack meeting an enemy projectile coming at the player sends it back.
static void handleDeflect(Ctx* c)
{
	Player* p = c->p;
	Scene* s = S(p);
	Rect ab = charAttackBox(&p->c, 0);
	const TchrAttack* a = currentAttack(p);
	const AttackStats* ma = p->currentAttack == ATTACK_SLOT_MUTATION ? p->c.currentAttack : NULL;
	if (rectIsEmpty(ab) || (!a && !ma))
		return;
	for (int i = 0; i < s->objectCount; i++) {
		if (sceneKindAt(s, i) != OBJ_PROJECTILE)
			continue;
		SceneObject* o = s->objects[i];
		if (!o->active)
			continue;
		Projectile* pr = (Projectile*)o;
		if (!projectileCanBeDeflected(pr) || !(projectileAttackBoxType(&pr->c) & COL_PLAYER))
			continue;
		Rect vb = projectileVulnBox(pr, 0);
		Vec3 v = pr->c.speed; // (Vector3.Normalize)
		float k = 1.0f / (float)sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
		if ((p->c.obj.flipped ? -1.0f : 1.0f) * (v.x * k) < 0.6f && rectIntersects(vb, ab)) {
			Range r = ma ? (Range){ ma->depth.min + p->c.obj.pos.y, ma->depth.max + p->c.obj.pos.y }
			             : (Range){ a->depth[0] + p->c.obj.pos.y, a->depth[1] + p->c.obj.pos.y };
			Range other = charVulnBoxDepth(&pr->c);
			if (rangeIntersects(r, other)) {
				float y = sceneRandomFloat(s, "Player.HandleDeflect", fmaxf(r.min, other.min), fminf(r.max, other.max));
				Vec3 at = { (float)(vb.x > ab.x ? vb.x : ab.x), y, pr->c.obj.pos.z };
				sceneSpawnByPath(s, sceneSelectRandomizedFX(s, &gSettings.projectileDeflectVFXPath), at);
				projectileDeflect(pr, s, &p->c.obj);
				scenePlaySound(s, p->pf->deflectSound);
			}
		}
	}
}

static void baseStateAttack(Ctx* c, int step, float dt, bool enableInterruptWithBackflip)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		startAttack(p, p->currentAttack);
		setupCheckHeavyAttack(c);
		p->attackMovementState = signf(getDirection(c).x) == (float)hValue(p) ? MOVE_INITIALLY_MOVING
		                                                                       : MOVE_INITIALLY_NOT_MOVING;
		break;
	}
	case STEP_TICK: {
		handleDeflect(c);
		if (!isInAerialAttack(p) && checkHeavyAttack(c, dt, false, p->c.state == 22)) {
			p->forceHeavyAttackFullyCharged = p->c.previousState == 15 || p->c.previousState == 10 || p->c.previousState == 19;
			return;
		}
		if (isInAerialAttack(p) && !p->isDoubleJump && checkHeavyAttack(c, dt, true, false))
			return;
		bool finished = updateAttack(p, dt, HOMING_NORMAL);
		bool moving = false;
		Vec2 d = getDirection(c);
		float dirSign = signf(d.x);
		const TchrAttack* a = currentAttack(p);
		int next = a ? (dirSign == (float)hValue(p) ? a->nextMovingState : a->nextStationaryState) : TCHR_NO_STATE;
		// (mutated: its attack's own NextMovingAttack / NextStationaryAttack, no back kick)
		const AttackStats* mutNext = NULL;
		bool mutated = mutApplied(p);
		if (mutated) {
			const AttackStats* ca = p->c.currentAttack;
			mutNext = ca ? attackAt(mutAttacks(p), dirSign == (float)hValue(p) ? ca->nextMovingAttack : ca->nextStationaryAttack) : NULL;
			next = mutNext ? 0 : TCHR_NO_STATE;
		} else if (!autoBackAttack(p) && p->currentAttack != TCHR_ATTACK_BACK_KICK && dirSign > 0 && dirSign != (float)hValue(p) &&
		           onGround(p)) {
			next = slotAttack(p, TCHR_ATTACK_BACK_KICK) ? PLAYER_STATE_BACK_KICK : TCHR_NO_STATE;
		}
		bool jumpCancellable = mutated ? (p->c.currentAttack && p->c.currentAttack->isJumpCancellable)
		                               : (a && (a->flags & TCHR_ATTACK_JUMP_CANCELLABLE));
		bool inDeliveryOrRecovery = p->c.attackState == ATTACK_DELIVERY || p->c.attackState == ATTACK_RECOVERY;
		// The combo continues only once the attack has hit something, and not while frozen by the hit.
		bool canContinue = !charIsFrozen(&p->c) && (!p->c.currentAttackDamage.valid || p->c.currentAttackDamage.hasHit) &&
		                   p->c.state != 22 && inDeliveryOrRecovery;
		bool hasNext = canContinue && next != TCHR_NO_STATE;
		// While frozen, a buffered jump (into a jump-cancellable attack) and a buffered dodge wait.
		if (charIsFrozen(&p->c) && isActionBufferActive(p, BUFFER_JUMP, false) && jumpCancellable && !p->isDoubleJump)
			p->actionBuffers[BUFFER_JUMP] += dt;
		if (canContinue && jumpCancellable && !p->isDoubleJump && shouldJump(p)) {
			changeState(c, PLAYER_STATE_JUMP);
			return;
		}
		bool attackAgain = hasNext && shouldAttack(p);
		if (!attackAgain && finished && hasNext && shouldAttack(p))
			attackAgain = true;
		if (attackAgain) {
			if (mutated) { // (ShouldDoBackKickAttack: not while mutated)
				if (tryStartMutationAttack(p, mutNext))
					startMutationAttack(p, mutNext);
				return;
			}
			// (ShouldDoBackKickAttack: the Automatic back attacks option's, an enemy behind only)
			if (shouldDoBackKickAttack(p) && slotAttack(p, TCHR_ATTACK_BACK_KICK))
				next = PLAYER_STATE_BACK_KICK;
			// (The next attack's stats only matter for ninja power, which combo attacks don't use.)
			changeState(c, (uint8_t)next);
			return;
		}
		if (isOnGround(p)) {
			bool groundAttack = !isInAerialAttack(p) && inDeliveryOrRecovery;
			if ((groundAttack && canContinue) && shouldTaunt(p) && canUseRadicalMode(p)) {
				changeState(c, PLAYER_STATE_RADICAL_MODE_START);
				return;
			}
			bool special = canContinue && shouldSpecialAttack(p, true);
			if (groundAttack && special) {
				if (mutated) {
					if (tryStartMutationAttack(p, p->mutation.special))
						startMutationAttack(p, p->mutation.special);
				} else if (specialPorted(p, PLAYER_STATE_SPECIAL_ATTACK) && tryStartAttack(p, TCHR_ATTACK_SPECIAL)) {
					changeState(c, PLAYER_STATE_SPECIAL_ATTACK);
				}
				return;
			}
		} else if (mutated) { // (in the air, mutated: its special any time)
			if (shouldSpecialAttack(p, true)) {
				if (tryStartMutationAttack(p, p->mutation.special))
					startMutationAttack(p, p->mutation.special);
				return;
			}
		} else {
			bool airAttack = isInAerialAttack(p) && inDeliveryOrRecovery;
			bool special = canContinue && p->unlockedSpecialAir && shouldSpecialAttack(p, true);
			if (airAttack && special) {
				if (specialPorted(p, PLAYER_STATE_SUPER_DIVE_KICK) && tryStartAttack(p, TCHR_ATTACK_SUPER_DIVE_KICK))
					changeState(c, PLAYER_STATE_SUPER_DIVE_KICK);
				return;
			}
		}
		if (charIsFrozen(&p->c) && isActionBufferActive(p, BUFFER_BACKFLIP, false))
			p->actionBuffers[BUFFER_BACKFLIP] += dt;
		if (enableInterruptWithBackflip && !charIsFrozen(&p->c) && !isInAerialAttack(p) && shouldBackflip(p)) {
			doBackflipOrRoundoff(c, d);
			return;
		}
		moving = d.x != 0 || d.y != 0;
		if (moving) {
			if (p->attackMovementState == MOVE_INITIALLY_NOT_MOVING || p->attackMovementState == MOVE_FIRST_TIME_NOT_MOVING)
				p->attackMovementState = MOVE_FIRST_TIME_MOVING;
			else if (p->attackMovementState != MOVE_INITIALLY_MOVING)
				p->attackMovementState = MOVE_MOVING;
		} else if (p->attackMovementState == MOVE_INITIALLY_MOVING) {
			p->attackMovementState = MOVE_FIRST_TIME_NOT_MOVING;
		} else if (p->attackMovementState != MOVE_FIRST_TIME_NOT_MOVING &&
		           p->attackMovementState != MOVE_INITIALLY_NOT_MOVING) {
			p->attackMovementState = MOVE_NOT_MOVING;
		}
		startSprintCheck(c);
		updateSprintCheck(p, dt, p->attackMovementState != MOVE_NOT_MOVING);
		if (p->attackMovementState == MOVE_MOVING) {
			if (inDeliveryOrRecovery && canContinue)
				doSprintCheck(c, true);
		} else if (p->attackMovementState == MOVE_NOT_MOVING && inDeliveryOrRecovery && canContinue) {
			doSprintCheck(c, false);
		}
		if (finished) {
			if (!onGround(p))
				changeState(c, PLAYER_STATE_FALL);
			else if (!doSprintCheck(c, moving))
				selectMovementState(c, true);
		}
		break;
	}
	case STEP_POSTTICK:
		if (!playerIsInDiveKick(p))
			preventPitFalloff(c);
		break;
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		break;
	}
}

// States 6-20: the standing, moving and aerial combos, and the back kick.
static void stateComboAttack(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	static const int slots[] = {
		TCHR_ATTACK_STATIONARY1, TCHR_ATTACK_STATIONARY2, TCHR_ATTACK_STATIONARY3, TCHR_ATTACK_STATIONARY4,
		TCHR_ATTACK_STATIONARY_FINISHER, TCHR_ATTACK_MOVING1, TCHR_ATTACK_MOVING2, TCHR_ATTACK_MOVING3,
		TCHR_ATTACK_MOVING4, TCHR_ATTACK_MOVING_FINISHER, TCHR_ATTACK_AERIAL1, TCHR_ATTACK_AERIAL2,
		TCHR_ATTACK_AERIAL3, TCHR_ATTACK_AERIAL_FINISHER, TCHR_ATTACK_BACK_KICK,
	};
	int state = p->c.state;
	bool aerial = state >= 16 && state <= 19;
	if (step == STEP_CONSTRUCTOR) {
		// The openers keep their facing; follow-ups turn to the input.
		if (state != PLAYER_STATE_STATIONARY_ATTACK && state != PLAYER_STATE_MOVING_ATTACK &&
		    state != PLAYER_STATE_AERIAL_ATTACK && state != PLAYER_STATE_BACK_KICK)
			checkChangeDirection(c);
		setAttackSlot(p, slots[state - 6]);
		if (state == PLAYER_STATE_STATIONARY_ATTACK_FINISHER || state == PLAYER_STATE_MOVING_ATTACK_FINISHER ||
		    state == PLAYER_STATE_AERIAL_ATTACK_FINISHER)
			scenePlaySound(S(p), p->pf->infoComboFinisherSound);
		if (state == PLAYER_STATE_STATIONARY_ATTACK)
			p->c.localTimer = 0.02f;
		if (state == PLAYER_STATE_STATIONARY_ATTACK || state == PLAYER_STATE_MOVING_ATTACK) {
			p->otherSandwich = NULL; // (told anew)
			p->c.wasStateInterrupted = true;
		}
		if (aerial)
			p->isFullJump = true;
	} else if (step == STEP_TICK) {
		// (the openers: the other player joined this one's sandwich attack, the opener ends in one)
		if ((state == PLAYER_STATE_STATIONARY_ATTACK || state == PLAYER_STATE_MOVING_ATTACK) && p->hasSandwich) {
			p->sandwich.requestTimer += dt;
			if (p->sandwich.canStartAttack) {
				p->c.wasStateInterrupted = false;
				changeState(c, PLAYER_STATE_SANDWICH_ATTACK);
				return;
			}
		}
		if (state == PLAYER_STATE_STATIONARY_ATTACK) {
			// Jump right after the attack starts: a rising kick (the attack's own tick still runs on).
			p->c.localTimer -= dt;
			if (p->c.localTimer > 0 && shouldJump(p) && tryStartAttack(p, TCHR_ATTACK_RISING_KICK))
				changeState(c, PLAYER_STATE_RISING_KICK);
		}
		if (aerial) {
			p->timeInAir += dt;
			if (onGround(p)) {
				Vec2 d = getDirection(c);
				if (!doSprintCheck(c, !isZero(d))) {
					changeState(c, PLAYER_STATE_LAND);
					return;
				}
			}
		}
	} else if (step == STEP_DESTRUCTOR && (state == PLAYER_STATE_STATIONARY_ATTACK || state == PLAYER_STATE_MOVING_ATTACK)) {
		// (the other player no longer told of this one's victim; left for something else, the request is gone)
		if (p->hasSandwich && p->sandwich.otherPlayer)
			setSandwichAttackInfo(p->sandwich.otherPlayer, p, NULL);
		if (p->c.wasStateInterrupted) {
			p->hasSandwich = false;
			p->otherSandwich = NULL;
		}
	}
	baseStateAttack(c, step, dt, true);
}

// Player.StateHomerunAttack (21): hitting an enemy another player knocked down, with the special's trail
static void stateHomerunAttack(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	if (step == STEP_CONSTRUCTOR) {
		setAttackSlot(p, TCHR_ATTACK_HOMERUN);
		Enemy* e = findHomerunAttackVictim(p);
		if (e && e->c.lastAttacker && e->c.lastAttacker->kind == OBJ_PLAYER)
			startCoopAttack(p, (const Player*)e->c.lastAttacker);
		localStat(p, STAT_TEAM_ATTACKS_PERFORMED, 1);
		p->trailActive = true;
	} else if (step == STEP_DESTRUCTOR) {
		stopTrail(p);
	}
	baseStateAttack(c, step, dt, true);
}

// Player.StateSandwichAttack (78): both players hit the enemy between them, sliding in to meet halfway; the one who
// asked first (the one the other joined: CanStartAttack) only makes it react (no damage, always hurt); then a jump back
// out
static void stateSandwichAttack(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		setAttackSlot(p, TCHR_ATTACK_SANDWICH);
		p->c.hasAttackLoopTimer = false; // (_attackLoopTimer = null)
		localStat(p, STAT_TEAM_ATTACKS_PERFORMED, 1);
		if (p->hasSandwich) {
			const Player* o = p->sandwich.otherPlayer;
			if (o && o->playerId < p->playerId)
				startCoopAttack(p, o);
			float vx = p->sandwich.victim->c.obj.pos.x;
			float value = p->c.obj.pos.x - vx, value2 = o->c.obj.pos.x - vx;
			float num = (fabsf(value) + fabsf(value2)) * 0.5f;
			p->sandwichInitialPosX = p->c.obj.pos.x;
			p->sandwichDestinationPosX = vx + num * (float)((value > 0) - (value < 0)); // (Math.Sign)
			p->c.localTimer = 0;
		}
		break;
	case STEP_TICK: {
		const AttackStats* a = p->c.currentAttack;
		if (isOnGround(p) && a && animIs(p, a->animLoop)) { // (IsOnGround)
			p->c.attackState = ATTACK_RECOVERY;
			playAnimation(p, a->animRecovery, false, 1);
		}
		if (p->c.attackState == ATTACK_ANTIC) {
			p->c.localTimer += dt;
			float amount = p->c.localTimer / 0.11f;
			amount = amount < 0 ? 0 : amount > 1 ? 1 : amount;
			p->c.obj.pos.x = p->sandwichInitialPosX + (p->sandwichDestinationPosX - p->sandwichInitialPosX) * amount; // (Lerp)
		} else if (p->c.attackState == ATTACK_RECOVERY) {
			p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
			p->c.accel = (Vec3){ curWalkAccel(p).x, curWalkAccel(p).y, charGravityAccel(&p->c) };
		}
		if (a && p->c.anim.finished && animIs(p, a->anim)) {
			const Impulse* h = &gSettings.sandwichAttackHorizontalImpulse, *v = &gSettings.sandwichAttackVerticalImpulse;
			p->c.speed = (Vec3){ h->speed * (float)hValue(p), 0, v->speed };
			p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
			p->c.accel = (Vec3){ h->deceleration, 0, v->deceleration };
			if (p->c.vehicleType == VEHICLE_NONE)
				spawnEnvFX(p, "Roundoffdust", 0.1f, p->c.obj.flipped);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		p->hasSandwich = false;
		p->otherSandwich = NULL;
		break;
	}
	baseStateAttack(c, step, dt, true);
	// (the one asked first: its hit makes the victim react, the other's deals the damage)
	if (step == STEP_CONSTRUCTOR && p->hasSandwich && p->sandwich.canStartAttack && p->c.currentAttackDamage.valid) {
		p->c.currentAttackDamage.damage = 0; // (SetDamage(victim, 0): an enemy's)
		p->c.currentAttackDamage.damageProperties |= DAMAGE_FLAG_ALWAYS_HURT;
	}
}

static void stateShoulderBash(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	if (step == STEP_CONSTRUCTOR) {
		setAttackSlot(p, TCHR_ATTACK_SHOULDER_BASH);
		p->c.localTimer = 0.07f;
		dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_START);
	} else if (step == STEP_TICK) {
		if (p->c.localTimer > 0) {
			p->c.localTimer -= dt;
			if (p->c.localTimer <= 0 && p->c.vehicleType == VEHICLE_NONE)
				spawnEnvFX(p, "Slideattackdust", 0.1f, p->c.obj.flipped);
		}
		if (p->c.attackState == ATTACK_RECOVERY) {
			p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
			p->c.accel = (Vec3){ curWalkAccel(p).x, curWalkAccel(p).y, charGravityAccel(&p->c) };
		}
		if (!p->c.stateChanged)
			dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_LOOP);
	} else if (step == STEP_DESTRUCTOR) {
		dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_END);
	}
	baseStateAttack(c, step, dt, true);
}

// Heavy swing: holding attack charges (with a fully charged version after a while); letting go swings.
static void baseStateHeavySwingCharging(Ctx* c, int step, float dt, bool isSpecial, const char* action, const AttackStats* release,
                                        const char* chargingAnim, float chargingDuration, const AttackStats* charged);
static void mutOnStateHeavySwingCharging(Player* p, int step);
static void mutStateHeavySwing(Ctx* c, int step, float dt);

static void stateHeavySwingCharging(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	if (mutApplied(p)) { // (the mutation's heavy swing, then its OnStateHeavySwingCharging)
		const LvlMutation* in = p->mutation.info;
		baseStateHeavySwingCharging(c, step, dt, false, "HeavySwing", p->mutation.heavySwing, in->heavySwingChargingAnim,
		                            in->heavySwingChargingDuration, p->mutation.heavySwingCharged);
		mutOnStateHeavySwingCharging(p, step);
		return;
	}
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		p->c.accel = (Vec3){ curWalkAccel(p).x, curWalkAccel(p).y, charGravityAccel(&p->c) };
		setAttackSlot(p, TCHR_ATTACK_HEAVY_SWING);
		startAttack(p, p->currentAttack);
		p->c.hasAttackLoopTimer = false;
		p->c.localTimer = 0;
		{
			Vec3 pos = p->c.obj.pos;
			FX* fx = p->heavySwingChargeFX = fxSpawn(S(p), gSettings.heavyAttackChargeFX, (Vec3){ pos.x, pos.y + 0.01f, pos.z });
			if (fx) {
				fxPlay(fx, "Charging");
				fx->obj.flipped = p->c.obj.flipped;
				fx->linkAttachmentOffset = (Vec3){ 0, 0, 0 };
				fxSetLink(fx, &p->c.obj);
				fx->obj.pos = fxChildPosition(fx);
			}
		}
		challengesPlayerAction(S(p), "HeavySwing"); // (BaseStateHeavySwingCharging's playerActionName: message 31)
		p->forceHeavyAttackFullyCharged = false;
		break;
	case STEP_TICK: {
		startSprintCheck(c);
		Vec2 d = getDirection(c);
		updateSprintCheck(p, dt, !isZero(d));
		const TchrAttack* a = currentAttack(p);
		const char* chargingAnim = ch->heavySwingChargingAnim;
		bool holding = held(c, PLAYER_BUTTON_ATTACK);
		if (animIs(p, a->animLoop)) {
			if (p->c.localTimer <= 0) {
				if (holding) {
					playAnimation(p, chargingAnim, false, 1);
					p->c.hasAttackLoopTimer = false;
					if (p->forceHeavyAttackFullyCharged)
						p->c.localTimer = ch->heavySwingChargingDuration;
				} else {
					p->c.hasAttackLoopTimer = true;
					p->c.attackLoopTimer = 0;
				}
			} else if (!holding) {
				playAnimation(p, a->animLoop, false, 1);
				p->c.hasAttackLoopTimer = true;
				p->c.attackLoopTimer = 0;
			} else {
				scenePlaySound(S(p), p->pf->chargeAttackSoundLoop);
			}
		} else if (animIs(p, chargingAnim)) {
			if (holding) {
				p->c.localTimer += dt;
				if (p->c.localTimer >= ch->heavySwingChargingDuration && slotAttack(p, TCHR_ATTACK_HEAVY_SWING_CHARGED)) {
					playAnimation(p, a->animLoop, false, 1);
					setAttackSlot(p, TCHR_ATTACK_HEAVY_SWING_CHARGED);
					p->c.currentAttackDamage = damageInfoGenerate(p->c.currentAttack, &p->c.obj);
					if (p->radicalModeTimer > 0)
						p->c.currentAttackDamage.damage *= gSettings.radicalModeDmgMultiplier;
					if (p->heavySwingChargeFX)
						fxPlay(p->heavySwingChargeFX, "Hold");
					Vec3 pos = p->c.obj.pos;
					FX* spark = fxSpawn(S(p), gSettings.heavyAttackChargeSparkFX, (Vec3){ pos.x, pos.y + 0.01f, pos.z });
					if (spark) {
						char anim[64];
						snprintf(anim, sizeof(anim), "Chargedspark%s", p->pf->internalName);
						fxPlay(spark, anim);
						spark->obj.flipped = p->c.obj.flipped;
						fxSetLink(spark, &p->c.obj);
					}
				}
			} else {
				playAnimation(p, a->animLoop, false, 1);
				p->c.hasAttackLoopTimer = true;
				p->c.attackLoopTimer = 0;
			}
		}
		a = currentAttack(p);
		if (animIs(p, a->animLoop) && p->c.hasAttackLoopTimer && p->c.attackLoopTimer <= 0 && !charIsFrozen(&p->c)) {
			changeState(c, PLAYER_STATE_HEAVY_SWING);
		} else if (shouldBackflip(p)) {
			doBackflipOrRoundoff(c, getDirection(c));
		} else if (shouldJump(p)) {
			changeState(c, PLAYER_STATE_JUMP);
		} else {
			updateAttack(p, dt, HOMING_NORMAL);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		if (p->c.nextState != PLAYER_STATE_HEAVY_SWING) {
			if (p->heavySwingChargeFX)
				p->heavySwingChargeFX->obj.active = false;
			p->heavySwingChargeFX = NULL;
			stopAttack(p, isNextStateAnAttackState(p));
		}
		p->attackButtonForceReleaseHold = true;
		p->attackButtonHeldTimer = 0;
		break;
	}
}

static void stateHeavySwing(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	if (mutApplied(p)) {
		mutStateHeavySwing(c, step, dt);
		return;
	}
	switch (step) {
	case STEP_TICK: {
		handleDeflect(c);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		const TchrAttack* heavy = slotAttack(p, TCHR_ATTACK_HEAVY_SWING);
		if (heavy && animIs(p, heavy->animRecovery) && (checkSpecialAttack(c, true) || checkRadicalMode(c, true)))
			return;
		if (updateAttack(p, dt, HOMING_NORMAL)) {
			if (p->currentAttack == TCHR_ATTACK_HEAVY_SWING_CHARGED && slotAttack(p, TCHR_ATTACK_HEAVY_SWING_SECOND_CHARGED)) {
				changeState(c, PLAYER_STATE_HEAVY_SWING_SECOND);
				return;
			}
			if (p->currentAttack == TCHR_ATTACK_HEAVY_SWING && slotAttack(p, TCHR_ATTACK_HEAVY_SWING_SECOND)) {
				changeState(c, PLAYER_STATE_HEAVY_SWING_SECOND);
				return;
			}
			if (!doSprintCheck(c, moving))
				selectMovementState(c, true);
			return;
		}
		FX* glow = p->heavySwingChargeFX;
		if (glow && strcasecmp(animatorName(&glow->anim), "Attack") != 0 && heavy && animIs(p, heavy->animRecovery)) {
			if (p->currentAttack == TCHR_ATTACK_HEAVY_SWING_CHARGED) {
				fxSetAnimation(glow, "Attack");
				fxSetLink(glow, NULL);
			} else {
				glow->obj.active = false;
			}
		}
		break;
	}
	case STEP_DESTRUCTOR:
		if (p->heavySwingChargeFX)
			p->heavySwingChargeFX->obj.active = false;
		p->heavySwingChargeFX = NULL;
		stopAttack(p, isNextStateAnAttackState(p));
		p->attackButtonHeldTimer = 0;
		p->heavyAttackTriggerTimer = 0;
		break;
	}
}

static void stateHeavySwingSecond(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	if (step == STEP_CONSTRUCTOR) {
		setAttackSlot(p, p->currentAttack == TCHR_ATTACK_HEAVY_SWING_CHARGED ? TCHR_ATTACK_HEAVY_SWING_SECOND_CHARGED
		                                                                    : TCHR_ATTACK_HEAVY_SWING_SECOND);
	} else if (step == STEP_TICK) {
		if (checkSpecialAttack(c, true) || checkRadicalMode(c, true))
			return;
	}
	baseStateAttack(c, step, dt, false);
	// Karai.StateHeavySwingSecondAttack: the chain's way back
	if (p->c.hasEquip && step == STEP_CONSTRUCTOR)
		charPlayEquipmentAnimation(&p->c, p->c.currentAttack == p->attackStats[TCHR_ATTACK_HEAVY_SWING_CHARGED]
		                                      ? "HeavyswingAttackWeapon2b" : "HeavyswingAttackWeapon1b", false, 1);
	else if (p->c.hasEquip && step == STEP_DESTRUCTOR)
		animatorStop(&p->c.equip);
}

// Mondo.StateDiveKick after Player's: a hit (OnAttackOutcome) bounces him back the way he came, up into a jump.
static void mondoDiveKickTail(Ctx* c)
{
	Player* p = c->p;
	if (!isMondo(p) || !p->wantsToJumpAfterDiveKick || charIsFrozen(&p->c) || p->c.stateChanged)
		return;
	const LvlPlayerFields* f = p->pf;
	p->isJumpAfterDiveKick = true;
	p->diveKickBounceMovementDelayTimer = f->diveKickBounceMovementDelay;
	p->c.obj.flipped = !p->c.obj.flipped;
	changeState(c, PLAYER_STATE_JUMP);
	p->c.speed = (Vec3){ f->diveKickJumpHorizontalSpeed * (float)hValue(p), 0, f->diveKickJumpVerticalSpeed };
	p->c.maxSpeed = (Vec3){ p->c.speed.x, p->c.speed.y, p->c.maxSpeed.z };
	playAnimation(p, "JumpRoll", false, 1);
}

// Player.StateTubularSpinThrower (79): ready to throw the partner diving at it; the throw once it's come down (message
// 100: TubularspinThrowStartup), else back to idle (the partner gone or no longer catchable, 3 s)
static void stateTubularSpinThrower(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(&p->c);
		startCoopAttack(p, p->tubularSpinPlayerToThrow);
		playAnimation(p, "TubularspinThrowReady", false, 1);
		p->c.canBeHurt = false;
		if (p->tubularSpinPlayerToThrow)
			tubularSpinMessage(p->tubularSpinPlayerToThrow, p, 99);
		p->c.localTimer = 3;
		p->c.wasStateInterrupted = true;
		break;
	case STEP_TICK: {
		p->c.localTimer -= dt;
		bool startup = animIs(p, "TubularspinThrowStartup");
		if (!startup && p->tubularSpinPlayerToThrow && !p->tubularSpinPlayerToThrow->canDoTubularSpin)
			p->tubularSpinPlayerToThrow = NULL;
		if (!p->tubularSpinPlayerToThrow || (p->c.anim.finished && startup) || p->c.localTimer <= 0) {
			p->c.wasStateInterrupted = false;
			changeState(c, PLAYER_STATE_IDLE);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		p->c.canBeHurt = true;
		if (p->c.wasStateInterrupted && p->tubularSpinPlayerToThrow) // (left for something else: the partner told)
			tubularSpinMessage(p->tubularSpinPlayerToThrow, p, 101);
		p->tubularSpinPlayerToThrow = NULL;
		break;
	}
}

// Player.StateTubularSpinThrown (80): held at the thrower (just in front of it, then behind on the throw's frames 1-2),
// then off as a projectile from its delivery, landing in the flying guillotine's recovery; a wall or the screen's
// edge (or stopping) bounces it back
static void stateTubularSpinThrown(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		charResetSpeed(&p->c);
		p->c.canBeHurt = false;
		setAttackSlot(p, TCHR_ATTACK_TUBULAR_SPIN);
		startAttack(p, p->currentAttack);
		const Player* o = p->tubularSpinThrownPartner;
		if (o) {
			p->c.obj.pos = (Vec3){ o->c.obj.pos.x, o->c.obj.pos.y + 0.1f, o->c.obj.pos.z };
			p->c.obj.flipped = o->c.obj.flipped;
			localStat(p, STAT_TEAM_ATTACKS_PERFORMED, 1); // (the partner's save not this one's: another console's)
		}
		p->c.hasAttackLoopTimer = false; // (_attackLoopTimer = null)
		p->c.localTimer = 5;
		break;
	}
	case STEP_TICK: {
		p->c.localTimer -= dt;
		if (!p->tubularSpinThrownPartner || p->c.localTimer <= 0) {
			changeState(c, PLAYER_STATE_IDLE);
			return;
		}
		bool antic = p->c.attackState == ATTACK_ANTIC;
		updateAttack(p, dt, HOMING_NORMAL);
		const TchrAttack* a = currentAttack(p);
		const Player* o = p->tubularSpinThrownPartner;
		if (animIs(p, a->anim) && o) {
			unsigned f = (unsigned)(p->c.anim.frame - 1);
			p->c.obj.pos = (Vec3){ o->c.obj.pos.x, f <= 1u ? o->c.obj.pos.y - 0.1f : o->c.obj.pos.y + 0.1f, o->c.obj.pos.z };
		}
		if (antic && p->c.attackState == ATTACK_DELIVERY) {
			p->c.speed = (Vec3){ a->displacement[0] * (float)hValue(p), 0, 0 };
			p->c.maxSpeed = a->displacement[1] == 0 ? p->c.speed : (Vec3){ 0, 0, 0 };
			p->c.accel = (Vec3){ a->displacement[1], 0, 0 };
			p->c.obj.pos.x = p->c.obj.pos.x + gSettings.tubularSpinProjectileOffsetX * (float)hValue(p);
			if (S(p)->camera) {
				charRepositionOutsideWalls(&p->c, S(p));
				charDoCameraCollision(&p->c, S(p));
			}
		}
		bool stopped = p->c.speed.x == 0 && p->c.speed.y == 0 && p->c.speed.z == 0 && p->c.maxSpeed.x == 0 &&
		               p->c.maxSpeed.y == 0 && p->c.maxSpeed.z == 0;
		if ((isOnGround(p) && (p->c.attackState == ATTACK_DELIVERY ||
		                       (!p->tubularSpinThrownPartner && p->c.attackState == ATTACK_ANTIC))) ||
		    (stopped && p->c.attackState == ATTACK_DELIVERY)) {
			p->c.speed = (Vec3){ 0, 0, 0 };
			p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
			p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
			onAttackRecoveryStart(p);
			playAnimation(p, "FlyingguillotineRecovery", false, 1);
			spawnEnvFX(p, "DustJumpLanding", -0.1f, p->c.obj.flipped);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		p->c.canBeHurt = true;
		p->tubularSpinThrownPartner = NULL;
		break;
	}
	baseStateAttack(c, step, dt, true);
	if (step == STEP_POSTTICK && !charIsFrozen(&p->c) &&
	    (p->c.col.camera.x != 0 || p->c.col.correction.x != 0 ||
	     (p->c.obj.pos.x == p->c.previousPos.x && p->c.obj.pos.y == p->c.previousPos.y && p->c.obj.pos.z == p->c.previousPos.z)) &&
	    animIs(p, currentAttack(p)->animLoop)) {
		playAnimation(p, "TubularspinThrownBouncebackloop", false, 1);
		const Impulse* h = &gSettings.tubularSpinBounceHorizontalImpulse, *v = &gSettings.tubularSpinBounceVerticalImpulse;
		p->c.speed = (Vec3){ h->speed * (float)-hValue(p), 0, v->speed };
		p->c.maxSpeed = (Vec3){ h->deceleration == 0 ? p->c.speed.x : 0, 0, charGravityMax(&p->c) };
		p->c.accel = (Vec3){ h->deceleration, 0, v->deceleration };
	}
}

static void stateDiveKick(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		setAttackSlot(p, TCHR_ATTACK_DIVE_KICK);
		const TchrAttack* a = currentAttack(p);
		p->c.speed = (Vec3){ a->displacement[0] * (float)hValue(p), 0, p->settings->diveKickInitialVerticalSpeed };
		p->c.maxSpeed = (Vec3){ p->c.speed.x, p->c.speed.y, charGravityMax(&p->c) };
		p->c.accel.z = playerDiveKickGravity(p);
		setupCheckHeavyAttack(c);
		startAttack(p, p->currentAttack);
		p->canDoTubularSpin = true;
		p->c.localTimer = 2;
		p->c.wasStateInterrupted = true;
		break;
	}
	case STEP_TICK:
		p->timeInAir += dt;
		updateAttack(p, dt, HOMING_NORMAL);
		startSprintCheck(c);
		updateSprintCheck(p, dt, !isZero(getDirection(c)));
		// (a sandwich victim left from its last opener, the dive kick's hit gone or landed: no catching it any more)
		if (p->hasSandwich && (!p->c.currentAttackDamage.valid || p->c.currentAttackDamage.hasHit))
			p->canDoTubularSpin = false;
		p->c.localTimer -= dt;
		if (p->c.col.camera.x != 0 || p->c.col.correction.x != 0) {
			p->c.speed.x = 0;
			p->c.maxSpeed.x = 0;
		}
		if (isOnGround(p) || p->c.localTimer <= 0) {
			mondoDiveKickTail(c);
			break;
		}
		// No tubular spin partner: bounced up off a hit, the hit's spent and it rolls (message 103, DiveBounce:
		// JumpRoll); rolling, the attack button dives again.
		if (!p->tubularSpinThrownPartner) {
			if (p->c.speed.z > 0 && !charIsFrozen(&p->c) && !animIs(p, "JumpRoll") && p->c.currentAttackDamage.valid &&
			    p->c.currentAttackDamage.hasHit) {
				p->c.currentAttackDamage.hasHit = false;
				playAnimation(p, "JumpRoll", false, 1);
			} else if (shouldAttack(p) && animIs(p, "JumpRoll")) {
				p->c.speed = (Vec3){ p->c.speed.x, 0, p->settings->diveKickInitialVerticalSpeed };
				p->c.maxSpeed = (Vec3){ p->c.speed.x, p->c.speed.y, charGravityMax(&p->c) };
				p->c.accel.z = playerDiveKickGravity(p);
				playAnimation(p, currentAttack(p)->animLoop, false, 1);
			}
		}
		// (a thrower waiting, and the dive kick hit something: the thrower is told off)
		if (p->tubularSpinThrownPartner && p->c.currentAttackDamage.valid && p->c.currentAttackDamage.hasHit) {
			tubularSpinMessage(p->tubularSpinThrownPartner, p, 102);
			p->tubularSpinThrownPartner = NULL;
		}
		mondoDiveKickTail(c);
		break;
	case STEP_POSTTICK:
		if (isOnGround(p) || hasCollidedWithPlayfieldOnZ(p) || p->c.localTimer <= 0) {
			p->c.attackState = ATTACK_RECOVERY;
			p->canDoTubularSpin = false;
			p->c.wasStateInterrupted = false;
			if (checkHeavyAttack(c, dt, false, false)) {
				if (p->c.vehicleType == VEHICLE_NONE)
					spawnEnvFX(p, "DustJumpLanding", -0.1f, p->c.obj.flipped);
			} else if (!animIs(p, "RisingkickLanding")) {
				p->c.speed = (Vec3){ 0, 0, 0 };
				p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
				p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
				playAnimation(p, "RisingkickLanding", false, 1);
				if (p->c.vehicleType == VEHICLE_NONE)
					spawnEnvFX(p, "DustJumpLanding", -0.1f, p->c.obj.flipped);
			} else if (!doSprintCheck(c, !isZero(getDirection(c)))) {
				checkIdleInputs(c, dt, p->c.anim.finished);
			}
		} else if (p->tubularSpinThrownPartner &&
		           p->c.obj.pos.z < p->tubularSpinThrownPartner->c.obj.pos.z +
		                                (float)(gSettings.tubularSpinTriggerZone.y + gSettings.tubularSpinTriggerZone.h)) {
			// (down to the thrower's reach, the dive kick yet to hit: thrown)
			if (!p->c.currentAttackDamage.valid || !p->c.currentAttackDamage.hasHit) {
				tubularSpinMessage(p->tubularSpinThrownPartner, p, 100);
				p->c.wasStateInterrupted = false;
				changeState(c, PLAYER_STATE_TUBULAR_SPIN_THROWN);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		stopAttack(p, false);
		p->wantsToJumpAfterDiveKick = false; // (Mondo's)
		p->canDoTubularSpin = false;
		if (p->c.wasStateInterrupted && p->tubularSpinThrownPartner) { // (left for something else: the thrower told off)
			tubularSpinMessage(p->tubularSpinThrownPartner, p, 102);
			p->tubularSpinThrownPartner = NULL;
		}
		break;
	}
}

static void stateRisingKick(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		setupCheckHeavyAttack(c);
		setAttackSlot(p, TCHR_ATTACK_RISING_KICK);
		startAttack(p, p->currentAttack);
		uint16_t flags;
		float ground = (float)physicsHeightAt(c->map, p->c.obj.pos.x, p->c.obj.pos.y, &flags);
		if ((flags & TSTG_HM_PIT) && !p->c.col.insidePit)
			ground = (float)physicsPitHeightAt(c->map, p->c.obj.pos.x, p->c.obj.pos.y);
		float height = p->settings->risingKickHeight - (p->c.obj.pos.z - ground);
		if (height <= 0)
			height = 1;
		float accelZ = playerRisingKickAccel(p);
		float z = sqrtf(2.0f * accelZ * height);
		p->c.speed = (Vec3){ p->settings->risingKickHorizontalImpulse[0] * (float)hValue(p), 0, z };
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		p->c.accel = (Vec3){ p->settings->risingKickHorizontalImpulse[1], 0, accelZ };
		p->hasDoneAerialRisingKick = p->isFullJump;
		break;
	}
	case STEP_TICK: {
		p->timeInAir += dt;
		updateAttack(p, dt, HOMING_NORMAL);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (p->c.anim.finished) {
			if (animIs(p, "RisingkickAscending")) {
				playAnimation(p, "RisingkickAscendingLoop", false, 1);
			} else if (animIs(p, "RisingkickApex")) {
				playAnimation(p, "RisingkickDescending", false, 1);
			} else if (animIs(p, "RisingkickLanding")) {
				if (!doSprintCheck(c, moving))
					selectMovementState(c, true);
				break;
			}
		}
		// In recovery, the special button starts a super dive kick.
		if (p->c.attackState == ATTACK_RECOVERY && shouldSpecialAttack(p, false) &&
		    specialPorted(p, PLAYER_STATE_SUPER_DIVE_KICK) && tryStartAttack(p, TCHR_ATTACK_SUPER_DIVE_KICK)) {
			changeState(c, PLAYER_STATE_SUPER_DIVE_KICK);
		} else {
			if (checkHeavyAttack(c, dt, false, false) || checkSpecialAttack(c, false) || checkRadicalMode(c, false))
				break;
			if (p->c.attackState == ATTACK_RECOVERY && shouldAttack(p)) {
				if (ch->canDoubleJump) {
					if (tryStartAttack(p, TCHR_ATTACK_AERIAL1)) {
						checkChangeDirection(c);
						changeState(c, PLAYER_STATE_AERIAL_ATTACK);
						break;
					}
				} else if (tryStartAttack(p, TCHR_ATTACK_DIVE_KICK)) {
					checkChangeDirection(c);
					changeState(c, PLAYER_STATE_DIVE_KICK);
					break;
				}
			}
			if (p->c.speed.z < 25 && animIs(p, "RisingkickAscendingLoop")) {
				p->c.maxSpeed.z = charGravityMax(&p->c);
				p->c.accel.z = charJumpGravity(&p->c);
				playAnimation(p, "RisingkickApex", false, 1);
				p->c.attackState = ATTACK_RECOVERY;
			}
			if (!isOnGround(p))
				break;
			if (animIs(p, "RisingkickDescending")) {
				p->c.speed = (Vec3){ 0, 0, 0 };
				p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
				p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
				playAnimation(p, "RisingkickLanding", false, 1);
				if (p->c.vehicleType == VEHICLE_NONE)
					spawnEnvFX(p, "DustJumpLanding", -0.1f, p->c.obj.flipped);
			} else if (animIs(p, "RisingkickLanding") && !doSprintCheck(c, moving)) {
				checkIdleInputs(c, dt, false);
			}
		}
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, false);
		p->attackButtonHeldTimer = 0;
		break;
	}
	if (isMondo(p) && step == STEP_TICK)
		mondoAirDodgeCheck(c);
}

// Backflip: a hop backward (Mondo, in the air: a dodge). Attacking out of it does a flying kick.
static void stateBackflip(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	bool aerialBackflip = ch->canAerialBackflip;
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (!aerialBackflip || onGround(p)) {
			p->c.speed = (Vec3){ 0, 0, 0 };
			p->c.maxSpeed = (Vec3){ p->settings->backflipSpeed * (float)-hValue(p), 0, charGravityMax(&p->c) };
			p->c.accel = (Vec3){ p->settings->backflipAcceleration, 0, charGravityAccel(&p->c) };
		}
		playAnimation(p, "Backflip", false, 1);
		if (p->c.vehicleType == VEHICLE_NONE)
			spawnEnvFX(p, "Backflipdust", -0.1f, p->c.obj.flipped);
		resetHoming(p);
		dashSparks(p, !p->c.obj.flipped, VEHICLE_SPARK_START);
		if (isMondo(p) && aerialBackflip && !onGround(p)) {
			// Mondo.StateBackflip: in the air, he dodges toward the input (or keeps going).
			Vec2 d = getDirection(c);
			if (d.x != 0 && signf(d.x) != (float)hValue(p))
				p->c.obj.flipped = !p->c.obj.flipped;
			p->c.maxSpeed = (Vec3){ ch->aerialBackflipImpulse[0] * (float)hValue(p), 0, 0 };
			p->c.accel = (Vec3){ ch->aerialBackflipImpulse[1], 0, charGravityAccel(&p->c) };
			playAnimation(p, "Airdodge", false, 1);
		}
		break;
	case STEP_TICK: {
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (shouldAttack(p)) {
			if (!onGround(p) && (aerialBackflip || currentJumpHeight(p) > ch->diveKickMinHeight)) {
				if (tryStartAttack(p, TCHR_ATTACK_DIVE_KICK))
					changeState(c, PLAYER_STATE_DIVE_KICK);
			} else if (tryStartAttack(p, TCHR_ATTACK_FLYING_KICK)) {
				changeState(c, PLAYER_STATE_FLYING_KICK);
			}
		} else if (shouldSpecialAttack(p, true)) {
			// (Arcade unlocks the air and dodge specials.)
			if (aerialBackflip && !onGround(p) && currentJumpHeight(p) > ch->superDiveKickMinHeight) {
				if (specialPorted(p, PLAYER_STATE_SUPER_DIVE_KICK) && tryStartAttack(p, TCHR_ATTACK_SUPER_DIVE_KICK))
					changeState(c, PLAYER_STATE_SUPER_DIVE_KICK);
			} else if ((specialPorted(p, PLAYER_STATE_SUPER_FLYING_KICK) || p->htp.active) &&
			           tryStartAttack(p, TCHR_ATTACK_SUPER_FLYING_KICK)) {
				changeState(c, PLAYER_STATE_SUPER_FLYING_KICK);
			}
		} else if (shouldTaunt(p)) {
			if (canUseRadicalMode(p))
				changeState(c, PLAYER_STATE_RADICAL_MODE_START);
		} else if (!aerialBackflip && !onGround(p)) {
			changeState(c, PLAYER_STATE_FALL);
		} else if (p->c.anim.finished) {
			if (aerialBackflip && !onGround(p)) {
				p->c.maxSpeed.z = charGravityMax(&p->c);
				changeState(c, PLAYER_STATE_FALL);
			} else if (!doSprintCheck(c, moving)) {
				selectMovementState(c, true);
			}
		}
		if (!p->c.stateChanged)
			dashSparks(p, !p->c.obj.flipped, VEHICLE_SPARK_LOOP);
		break;
	}
	case STEP_POSTTICK:
		preventPitFalloff(c);
		break;
	case STEP_DESTRUCTOR:
		dashSparks(p, !p->c.obj.flipped, VEHICLE_SPARK_END);
		break;
	}
}

// Round-off: a flip forward. Attacking out of it does a flying kick.
static void stateRoundOff(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->c.speed = (Vec3){ 0, 0, 0 };
		p->c.accel = (Vec3){ p->settings->roundOffAcceleration, 0, charGravityAccel(&p->c) };
		p->c.maxSpeed = (Vec3){ p->settings->roundOffSpeed * (float)hValue(p), 0, charGravityMax(&p->c) };
		playAnimation(p, "Roundoff", false, 1);
		if (p->c.vehicleType == VEHICLE_NONE)
			spawnEnvFX(p, "Roundoffdust", -0.1f, p->c.obj.flipped);
		resetHoming(p);
		dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_START);
		break;
	case STEP_TICK: {
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (shouldAttack(p)) {
			if (tryStartAttack(p, TCHR_ATTACK_FLYING_KICK))
				changeState(c, PLAYER_STATE_FLYING_KICK);
		} else if (shouldSpecialAttack(p, true)) {
			if ((specialPorted(p, PLAYER_STATE_SUPER_FLYING_KICK) || p->htp.active) &&
			    tryStartAttack(p, TCHR_ATTACK_SUPER_FLYING_KICK))
				changeState(c, PLAYER_STATE_SUPER_FLYING_KICK);
		} else if (shouldTaunt(p)) {
			if (canUseRadicalMode(p))
				changeState(c, PLAYER_STATE_RADICAL_MODE_START);
		} else if (!onGround(p)) {
			changeState(c, PLAYER_STATE_FALL);
		} else if (p->c.anim.finished && !doSprintCheck(c, moving)) {
			selectMovementState(c, true);
		}
		if (!p->c.stateChanged)
			dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_LOOP);
		break;
	}
	case STEP_POSTTICK:
		preventPitFalloff(c);
		break;
	case STEP_DESTRUCTOR:
		dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_END);
		break;
	}
}

static void stateFlyingKick(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		p->monaShotFlyingKickLoopProjectile = false; // (Mona.StateFlyingKick)
		setupCheckHeavyAttack(c);
		setAttackSlot(p, TCHR_ATTACK_FLYING_KICK);
		p->c.maxSpeed = (Vec3){ p->c.maxSpeed.x * 0.0f, p->c.maxSpeed.y * 0.0f, p->c.maxSpeed.z * 1.0f };
		p->c.accel = (Vec3){ curWalkAccel(p).x, curWalkAccel(p).y, 0 };
		playAnimation(p, "FlyingkickStartup", false, 1);
		if (p->c.previousState == PLAYER_STATE_ROUND_OFF)
			p->c.obj.flipped = !p->c.obj.flipped;
		Vec2 d = getDirection(c);
		if (d.x != 0)
			p->c.obj.flipped = d.x < 0;
		dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_START);
		break;
	}
	case STEP_TICK: {
		p->timeInAir += dt;
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		bool finished = false;
		if (p->c.attackState != ATTACK_NONE) {
			finished = updateAttack(p, dt, HOMING_NORMAL);
			bool hasHit = p->c.currentAttackDamage.valid && p->c.currentAttackDamage.hasHit;
			if (checkHeavyAttack(c, dt, false, false)) {
				p->forceHeavyAttackFullyCharged = hasHit;
				break;
			}
			if (checkSpecialAttack(c, false) || checkRadicalMode(c, false))
				break;
			// Having hit, back on the ground, attack cancels into a combo.
			const TchrAttack* a = currentAttack(p);
			bool cancelable = a && (a->flags & TCHR_ATTACK_CANCELABLE);
			bool canCancel = hasHit && !charIsFrozen(&p->c) && isOnGround(p);
			if (cancelable && (p->c.attackState == ATTACK_DELIVERY || p->c.attackState == ATTACK_RECOVERY) && canCancel &&
			    shouldAttack(p)) {
				bool moving = getDirection(c).x != 0;
				// (The game's choice: with a direction, the stationary opener into the moving combo state.)
				if (tryStartAttack(p, moving ? TCHR_ATTACK_STATIONARY1 : TCHR_ATTACK_MOVING1)) {
					checkChangeDirection(c);
					changeState(c, moving ? PLAYER_STATE_MOVING_ATTACK : PLAYER_STATE_STATIONARY_ATTACK);
				}
				break;
			}
		}
		if (p->c.anim.finished && animIs(p, "FlyingkickStartup")) {
			Vec3 v = startAttackAndAim(p, HOMING_NORMAL, ch->flyingKickImpulse[0], true);
			p->c.speed = (Vec3){ v.x * ch->flyingKickImpulse[0], v.y * ch->flyingKickImpulse[0], v.z * ch->flyingKickImpulse[0] };
			p->c.maxSpeed = (Vec3){ 0, 0, 0 };
			p->c.accel = (Vec3){ ch->flyingKickImpulse[1], ch->flyingKickImpulse[1], ch->flyingKickImpulse[1] };
			if (p->c.vehicleType == VEHICLE_NONE)
				spawnEnvFX(p, "Slideattackdust", 0.1f, p->c.obj.flipped);
		}
		if (animIs(p, "FlyingkickLoop") && p->c.speed.x == 0) {
			if (!charIsFrozen(&p->c)) {
				playAnimation(p, "FlyingkickRecovery", false, 1);
				p->c.attackState = ATTACK_RECOVERY;
			}
		} else if (animIs(p, "FlyingkickRecovery")) {
			p->c.accel = (Vec3){ curWalkAccel(p).x, curWalkAccel(p).y, charGravityAccel(&p->c) };
			p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		}
		if (finished) {
			if (isOnGround(p)) {
				if (!doSprintCheck(c, moving))
					selectMovementState(c, true);
				else
					changeState(c, PLAYER_STATE_FALL);
			}
		} else if (!p->c.stateChanged) {
			dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_LOOP);
		}
		break;
	}
	case STEP_POSTTICK:
		preventPitFalloff(c);
		break;
	case STEP_DESTRUCTOR:
		dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_END);
		stopAttack(p, isNextStateAnAttackState(p));
		break;
	}
}

// State 61: the taunt. Finishing it fills the ninja power (with no stack stored yet).
// Player.DetectCutsceneLock
static void detectCutsceneLock(Player* p) { p->currentCutscene = cutsceneDetectLock(p->c.scene); }

void playerSetCutsceneCollisions(Player* p, bool enabled)
{
	p->cutsceneCollisionsEnabled = enabled;
	if (p->c.state == PLAYER_STATE_CUTSCENE && p->c.bodyEnabled != enabled)
		charSetBodyEnabled(&p->c, p->c.scene, enabled);
}

bool playerIsReadyForCutsceneLock(const Player* p)
{
	int st = p->c.state;
	if (!charIsDead(&p->c) && st != 62 && st != 63 && st != 73 && st != PLAYER_STATE_CUTSCENE) {
		bool jumping = st == 3 || st == 4 || st == 27 || st == 28 || st == 56 || st == 57 || st == 29 || isInAerialAttack(p);
		return onGround(p) && isOnGround(p) && !jumping;
	}
	return true;
}

// State 64: held by a cutscene (it moves and animates the player), falling to the ground; a moment after
// the cutscene lets go, back to idle.
static void stateCutscene(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		flashStop(&p->c.flash); // _tintedFlashFX.Stop
		charSetBodyEnabled(&p->c, p->c.scene, p->cutsceneCollisionsEnabled);
		p->c.canBeHurt = false;
		p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		p->c.speed = p->c.maxSpeed;
		p->c.localTimer = 0.1f;
		playAnimation(p, p->chr->idleAnim, false, 1);
		break;
	case STEP_TICK:
		if (p->c.bodyEnabled != p->cutsceneCollisionsEnabled)
			charSetBodyEnabled(&p->c, p->c.scene, p->cutsceneCollisionsEnabled);
		if (charIsDead(&p->c)) {
			changeState(c, PLAYER_STATE_KO);
		} else if (!p->currentCutscene) {
			p->c.localTimer -= dt;
			if (p->c.localTimer <= 0)
				changeState(c, PLAYER_STATE_IDLE);
		} else {
			p->c.localTimer = 0.1f;
		}
		// Mondo.StateCutscene: idling (an animation the cutscene left him in), his skateboard idles too
		// (CurrentAnimationName's setter: shown, running, its first frame's messages)
		if (isMondo(p) && animIs(p, "Idle") && p->underlay.set && strcmp(animatorName(&p->underlay), "IdleSkate") != 0) {
			int k = animFind(p->underlay.set, "IdleSkate");
			if (k >= 0) {
				animatorSetAnim(&p->underlay, k);
				p->underlayVisible = true;
			}
		}
		break;
	case STEP_DESTRUCTOR:
		if (p->c.nextState != p->c.state) {
			p->cutsceneCollisionsEnabled = true;
			charSetBodyEnabled(&p->c, p->c.scene, true);
			p->currentCutscene = NULL;
			p->c.canBeHurt = true;
		}
		break;
	}
}

// MathHelper.CatmullRom (FNA)
static float catmullRom(float v1, float v2, float v3, float v4, float amount)
{
	double sq = (double)(amount * amount);
	double cu = sq * (double)amount;
	return (float)(0.5 * (2.0 * (double)v2 + (double)((v3 - v1) * amount) +
	                      (2.0 * (double)v1 - 5.0 * (double)v2 + 4.0 * (double)v3 - (double)v4) * sq +
	                      (3.0 * (double)v2 - (double)v1 - 3.0 * (double)v3 + (double)v4) * cu));
}

// The How To Play hop's SplinePositionTween.Tick: along the curve through start and end, pulled by the control point
static void howToPlayHopTick(Player* p, float dt)
{
	p->htp.hopTimer += dt;
	if (p->htp.hopDuration != 0) {
		float t = p->htp.hopTimer / p->htp.hopDuration;
		p->htp.hopProgress = t < 0 ? 0 : t > 1 ? 1 : t;
	} else {
		p->htp.hopProgress = 1;
	}
	Vec3 c = p->htp.hopControl, s = p->htp.hopStart, e = p->htp.hopEnd;
	float k = p->htp.hopProgress;
	p->htp.hopPos = (Vec3){ catmullRom(c.x, s.x, e.x, c.x, k), catmullRom(c.y, s.y, e.y, c.y, k),
	                        catmullRom(c.z, s.z, e.z, c.z, k) };
}

// State 72: the How To Play's hop (in, out, to the next sequence's place), its body out of the way
// ---- Co-op: cheering up and reviving another player ----

// (Player.Init: each reach's radius, its larger side)
static float cheerUpReachRadius(const Player* p) { return fmaxf(p->pf->cheerUpReach[0], p->pf->cheerUpReach[1]); }
static float reviveReachRadius(const Player* p) { return fmaxf(p->pf->reviveReach[0], p->pf->reviveReach[1]); }

// Character.HP's setter: within the health stat's range
static void setPlayerHP(Player* p, int hp) { p->c.hp = hp < p->c.minHP ? p->c.minHP : hp > p->c.maxHP ? p->c.maxHP : hp; }

static bool isInStateKO(const Player* p) { return p->c.state == PLAYER_STATE_KO || p->c.state == PLAYER_STATE_KO_BNO; }
static bool isReadyForCheeredUp(const Player* p) { return p->c.state == PLAYER_STATE_IDLE || p->c.state == PLAYER_STATE_WALK; }
static bool isReadyForCheerUp(const Player* p) { return p->c.state == PLAYER_STATE_CHEER_UP && p->c.anim.paused; }
static bool canBeRevived(const Player* p) { return p->c.state == PLAYER_STATE_KO_BNO; }

// Player.HasOtherPlayerToReviveMe: another player still standing (or mutated: its own HP's out, the mutation's isn't)

static bool hasOtherPlayerToReviveMe(const Player* p)
{
	const Scene* s = S(p);
	for (int i = 0; i < s->playerCount; i++) {
		const Player* o = s->players[i];
		if (o != p && (!charIsDead(&o->c) || mutApplied(o)) && !isInStateKO(o))
			return true;
	}
	return false;
}

// Player.Kill's choice (and a knockdown's, KO'd): waiting for a revive with another player standing (not in survival's
// kids mode), else down
static uint8_t koState(const Player* p)
{
	return hasOtherPlayerToReviveMe(p) && !(gSurvival && gSurvival->info->kidsMode) ? PLAYER_STATE_KO_BNO : PLAYER_STATE_KO;
}


// Player.Kill: down (or waiting for a revive, not in survival's kids mode); mutated, the mutation ends instead
static void playerKill(Ctx* c)
{
	Player* p = c->p;
	if (playerIsInStateKO(p))
		return;
	if (mutApplied(p)) {
		notifyDeactivateMutation(p, true);
		return;
	}
	bool bno = hasOtherPlayerToReviveMe(p) && !(gSurvival && gSurvival->info->kidsMode);
	changeState(c, bno ? PLAYER_STATE_KO_BNO : PLAYER_STATE_KO);
}

// Two players' reaches overlapping (the distance against their radii, then the ellipses)
static bool reachesTouch(const Player* p, const float reach[2], float radius, const Player* o, const float oReach[2],
                         float oRadius)
{
	float dx = o->c.obj.pos.x - p->c.obj.pos.x, dy = o->c.obj.pos.y - p->c.obj.pos.y;
	float r = radius + oRadius;
	return dx * dx + dy * dy < r * r &&
	       ellipseCollide(p->c.obj.pos.x, p->c.obj.pos.y, reach[0], reach[1], o->c.obj.pos.x, o->c.obj.pos.y, oReach[0], oReach[1]);
}

// Player.ShouldCheerUp: the button, with another player ready for it right there, both facing each other
static bool shouldCheerUp(Ctx* c)
{
	Player* p = c->p;
	if (charIsDead(&p->c) || !pressed(c, PLAYER_BUTTON_CHEER_UP))
		return false;
	Scene* s = S(p);
	for (int i = 0; i < s->playerCount; i++) {
		Player* o = s->players[i];
		if (o != p && !charIsDead(&o->c) && isReadyForCheeredUp(o) && o->c.obj.visibleOnScreen && onGround(o) &&
		    charIsFacing(&p->c, &o->c.obj) && charIsFacing(&o->c, &p->c.obj) && o->c.obj.pos.z == p->c.obj.pos.z &&
		    reachesTouch(p, p->pf->cheerUpReach, cheerUpReachRadius(p), o, o->pf->cheerUpReach, cheerUpReachRadius(o))) {
			p->cheerUpTarget = o;
			return true;
		}
	}
	return false;
}

// Player.FindPlayerToRevive: a downed player in reach that no one is reviving
static Player* findPlayerToRevive(Player* p)
{
	Scene* s = S(p);
	for (int i = 0; i < s->playerCount; i++) {
		Player* o = s->players[i];
		if (o != p && canBeRevived(o) && o->c.obj.visibleOnScreen && !o->myReviveInstigator &&
		    reachesTouch(p, p->pf->reviveReach, reviveReachRadius(p), o, o->pf->reviveReach, reviveReachRadius(o)))
			return o;
	}
	return NULL;
}

// Player.ShouldRevive
static bool shouldRevive(Ctx* c)
{
	if (!pressed(c, PLAYER_BUTTON_CHEER_UP))
		return false;
	c->p->reviveTarget = findPlayerToRevive(c->p);
	return c->p->reviveTarget != NULL;
}

// Player.OnCheeredUp: cheered up by another (its HP given back, or none to give)
static void onCheeredUp(Player* p, Player* instigator, int hpToGive)
{
	p->cheerUpTarget = instigator;
	p->c.canChangeBetweenTicks = true;
	p->cheerUpHPTransfered = hpToGive;
	Ctx c = ctxOf(p);
	changeState(&c, hpToGive > 0 ? PLAYER_STATE_CHEERED_UP : PLAYER_STATE_CHEERED_UP_NO_EFFECT);
}

// Player.SetReviveInstigator: who's reviving it (a downed one waiting alone drifts with the playfield again)
static void setReviveInstigator(Player* p, Player* instigator)
{
	p->myReviveInstigator = instigator;
	p->isMyReviveInstigatorAcknowledged = false;
	p->c.affectedByPassiveSpeed = !instigator && canBeRevived(p);
}

static bool isReviving(const Player* p, const Player* target)
{
	return p->c.state == PLAYER_STATE_REVIVE && p->reviveTarget == target;
}

// (the effect at the player's place, offset as it faces: InvertFacing)
static void spawnFXAt(Player* p, const char* path, float ox, float oy, float oz)
{
	Vec3 pos = p->c.obj.pos;
	if (p->c.obj.flipped)
		ox = -ox;
	fxSpawn(S(p), path, (Vec3){ pos.x + ox, pos.y + oy, pos.z + oz });
}

// (Easing.EaseInOut, sine both ways: from its start to beside the other, its reposition out of walls)
static void easeBeside(Player* p, const Player* other, float offsetX, float progress)
{
	float tx = other->c.obj.pos.x + offsetX * (float)-hValue(p), ty = other->c.obj.pos.y;
	p->c.obj.pos.x = cutsceneEase(p->cheerUpInitialPosition[0], tx, progress, EASE_SINE, EASE_IN_OUT);
	p->c.obj.pos.y = cutsceneEase(p->cheerUpInitialPosition[1], ty, progress, EASE_SINE, EASE_IN_OUT);
	charRepositionOutsideWalls(&p->c, S(p));
}

// State 66: cheering another up, its HP passed on (given back once the other's had it), eased to its side
static void stateCheerUp(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		charResetSpeed(ch);
		Player* t = p->cheerUpTarget;
		charFaceObject(ch, t ? &t->c.obj : NULL);
		playAnimation(p, "Cheerup", false, 1);
		if (t) {
			int give = t->c.maxHP - t->c.hp;
			give = give < 0 ? 0 : give > gSettings.cheerUpHPTransfered ? gSettings.cheerUpHPTransfered : give;
			p->cheerUpHPToGive = give;
			if (give > 0) {
				if (ch->hp > give)
					setPlayerHP(p, ch->hp - give);
				else
					p->cheerUpHPToGive = 0;
			}
			onCheeredUp(t, p, p->cheerUpHPToGive);
		}
		p->cheerUpEaseInDuration = 0.18f;
		p->cheerUpInitialPosition[0] = ch->obj.pos.x;
		p->cheerUpInitialPosition[1] = ch->obj.pos.y;
		ch->localTimer = p->cheerUpEaseInDuration;
		p->cheerUpFXHasPlayed = false;
		break;
	}
	case STEP_TICK: {
		Player* t = p->cheerUpTarget;
		charFaceObject(ch, t ? &t->c.obj : NULL);
		if (ch->anim.paused && !ch->anim.finished) {
			ch->localTimer -= dt;
			if (ch->localTimer <= 0 || !t || !t->cheerUpTarget) {
				charSetPaused(ch, false);
				setPlayerHP(p, ch->hp + p->cheerUpHPToGive);
			}
		} else if (!p->cheerUpFXHasPlayed) {
			ch->localTimer -= dt;
			float value = 1.0f - ch->localTimer / p->cheerUpEaseInDuration;
			value = value < 0 ? 0 : value > 1 ? 1 : value;
			if (t)
				easeBeside(p, t, p->pf->cheerUpPositionOffsetX, value);
			if (value >= 1) {
				charSetPaused(ch, true);
				ch->localTimer = 1;
				p->cheerUpFXHasPlayed = true;
			}
		}
		if (ch->anim.finished) {
			cheeredUp(p, p->cheerUpTarget);
			changeState(c, PLAYER_STATE_IDLE);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		p->cheerUpTarget = NULL;
		break;
	}
}

// States 67 and 68 (Player.BaseStateCheeredUp): cheered up, its effect once the other's ready, the other carrying on;
// 67 with HP passed on, given then
static void stateCheeredUp(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	bool fxHadPlayed = p->cheerUpFXHasPlayed;
	switch (step) {
	case STEP_CONSTRUCTOR:
		ch->speed = (Vec3){ 0, 0, 0 };
		ch->accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		charFaceObject(ch, p->cheerUpTarget ? &p->cheerUpTarget->c.obj : NULL);
		playAnimation(p, "Cheerup", false, 1);
		ch->localTimer = 0.18f;
		p->cheerUpFXHasPlayed = false;
		break;
	case STEP_TICK: {
		Player* t = p->cheerUpTarget;
		ch->localTimer -= dt;
		if (!p->cheerUpFXHasPlayed && t && ch->localTimer <= 0 && isReadyForCheerUp(t)) {
			spawnFXAt(p, gSettings.cheerUpFXPath, 28, 0, 77);
			p->cheerUpFXHasPlayed = true;
			charSetPaused(&t->c, false);
		}
		if (ch->anim.finished)
			changeState(c, PLAYER_STATE_IDLE);
		if (ch->state == PLAYER_STATE_CHEERED_UP && !ch->stateChanged && !fxHadPlayed && p->cheerUpFXHasPlayed)
			setPlayerHP(p, ch->hp + p->cheerUpHPTransfered);
		break;
	}
	case STEP_DESTRUCTOR:
		p->cheerUpTarget = NULL;
		break;
	}
}

// State 69: reviving a downed player, eased to its side, while the button's held (the gauge filling; if the other
// hasn't acknowledged it within a second, given up)
static void stateRevive(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		ch->speed = (Vec3){ 0, 0, 0 };
		ch->accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		ch->affectedByPassiveSpeed = false;
		charFaceObject(ch, p->reviveTarget ? &p->reviveTarget->c.obj : NULL);
		playAnimation(p, "ReviveStart", false, 1);
		p->isAcknowledgedReviveInstigator = false;
		if (p->reviveTarget)
			setReviveInstigator(p->reviveTarget, p);
		ch->localTimer = 1;
		p->cheerUpEaseInDuration = 0.18f;
		p->reviveEasingTimer = p->cheerUpEaseInDuration;
		p->cheerUpInitialPosition[0] = ch->obj.pos.x;
		p->cheerUpInitialPosition[1] = ch->obj.pos.y;
		p->reviveSuccess = false;
		break;
	case STEP_TICK: {
		if (ch->anim.finished && animIs(p, "ReviveStart"))
			playAnimation(p, "Revive", false, 1);
		if (p->reviveTarget && p->reviveEasingTimer > 0) {
			p->reviveEasingTimer -= dt;
			float value = 1.0f - p->reviveEasingTimer / p->cheerUpEaseInDuration;
			value = value < 0 ? 0 : value > 1 ? 1 : value;
			easeBeside(p, p->reviveTarget, p->pf->revivePositionOffsetX, value);
		}
		float hold = gSettings.reviveInstigatorHoldDuration;
		p->reviveInstigatorTimer += dt;
		p->reviveInstigatorTimer = p->reviveInstigatorTimer < 0 ? 0 : p->reviveInstigatorTimer > hold ? hold : p->reviveInstigatorTimer;
		float ratio = 1;
		if (hold > 0)
			ratio = fminf(p->reviveInstigatorTimer / hold, 1);
		ch->localTimer -= dt;
		if (!held(c, PLAYER_BUTTON_CHEER_UP) || (ch->localTimer <= 0 && !p->isAcknowledgedReviveInstigator)) {
			p->reviveSuccess = false;
			changeState(c, PLAYER_STATE_IDLE);
			return;
		}
		if (ratio >= 1) {
			if (p->reviveTarget) { // (message 71: it's revived; GameInfo.PerformedPlayerRevive: Kind Brother, the reviver's)
				Ctx tc = ctxOf(p->reviveTarget);
				changeState(&tc, PLAYER_STATE_REVIVE_REACTION);
				localAchievement(p, ACH_KIND_BROTHER);
			}
			changeState(c, PLAYER_STATE_REVIVE_RECOVERY);
			p->reviveSuccess = true;
		}
		break;
	}
	case STEP_DESTRUCTOR:
		// (given up: message 96 to the other, no longer revived by it)
		if (!p->reviveSuccess && p->reviveTarget && p->reviveTarget->myReviveInstigator == p)
			p->reviveTarget->myReviveInstigator = NULL;
		p->reviveInstigatorTimer = 0;
		if (p->isAcknowledgedReviveInstigator && p->reviveTarget)
			setReviveInstigator(p->reviveTarget, NULL);
		ch->affectedByPassiveSpeed = true;
		break;
	}
	if (mutApplied(p)) // (PlayerMutation.OnStateRevive)
		mutOnStateIdleAnim(p, step);
}

// State 70: the revive's end
static void stateReviveRecovery(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		playAnimation(p, "ReviveEnd", false, 1);
		scenePlaySound(S(p), p->pf->infoRevivingSound);
		ch->affectedByPassiveSpeed = false;
		break;
	case STEP_TICK: {
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (ch->anim.finished && !doSprintCheck(c, moving))
			selectMovementState(c, true);
		break;
	}
	case STEP_DESTRUCTOR:
		ch->affectedByPassiveSpeed = true;
		break;
	}
	if (mutApplied(p)) // (PlayerMutation.OnStateReviveRecovery)
		mutOnStateIdleAnim(p, step);
}

// State 71: revived, its effect (and its flash), then back up with RevivedHP
static void stateReviveReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		ch->canBeHurt = false;
		ch->speed = (Vec3){ 0, 0, 0 };
		ch->accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		ch->affectedByPassiveSpeed = false;
		spawnFXAt(p, gSettings.reviveFXPath, p->pf->reviveFXOffset[0], p->pf->reviveFXOffset[1], p->pf->reviveFXOffset[2]);
		charStartTintedFlash(ch, &p->reviveFlash, FLASH_PLAY_ONCE); // (StartReviveFlashFX)
		ch->localTimer = p->pf->reviveAnimDelay;
		break;
	case STEP_TICK:
		if (ch->localTimer > 0) {
			ch->localTimer -= dt;
			if (ch->localTimer <= 0) {
				setPlayerHP(p, ch->hp + gSettings.revivedHP);
				// (message 47 to all: survival mode's)
				charFaceObject(ch, p->reviveTarget ? &p->reviveTarget->c.obj : NULL);
				playAnimation(p, "KnockdownGetup", false, 1);
			}
		}
		if (ch->anim.finished && animIs(p, "KnockdownGetup"))
			changeState(c, PLAYER_STATE_IDLE);
		break;
	case STEP_DESTRUCTOR:
		ch->canBeHurt = true;
		ch->affectedByPassiveSpeed = true;
		flashStop(&ch->flash); // (StopTintedFlashEffect)
		break;
	}
}

// State 63: down with another player standing, waiting a while for its revive (the timer held while it's being
// revived), else KO
static void stateKOBNO(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		setNinjaPowerStacks(p, p->ninjaPowerStacks - 1);
		ch->canBeHurt = false;
		ch->maxSpeed = (Vec3){ 0, 0, ch->maxSpeed.z };
		playerClearStatusEffects(p);
		playAnimation(p, "KnockdownStunned", false, 1);
		p->reviveAnimVisible = true; // (its revive animation from the start)
		p->reviveAnimPaused = false;
		p->reviveAnimWasPaused = false;
		ch->localTimer = gSettings.koBNODuration;
		break;
	case STEP_TICK: {
		scenePlaySound(S(p), "Player_KnockdownStun_Loop");
		bool revived = false;
		Player* r = p->myReviveInstigator;
		if (r && r->c.obj.active) {
			revived = isReviving(r, p);
			if (!p->isMyReviveInstigatorAcknowledged) {
				// (message 95: the instigator's revive acknowledged)
				if (r->c.state == PLAYER_STATE_REVIVE && r->reviveTarget == p) {
					r->isAcknowledgedReviveInstigator = true;
					p->isMyReviveInstigatorAcknowledged = true;
				}
				p->isMyReviveInstigatorAcknowledged = true;
				r->reviveTarget = p;
			}
		}
		if (p->reviveAnimWasPaused != revived) {
			p->reviveAnimPaused = revived;
			p->reviveAnimWasPaused = revived;
		}
		// (a cutscene pausing KOs, the Paradox final boss's: held down through it; its message 98 is the bubble's resume,
		// a co-op network one)
		if (p->currentCutscene && p->currentCutscene->kind == OBJ_CUTSCENE &&
		    ((const CutscenePlayer*)p->currentCutscene)->data &&
		    ((const CutscenePlayer*)p->currentCutscene)->data->isPausingPlayerKO)
			break;
		if (!hasOtherPlayerToReviveMe(p) || (p->lifeCount <= 0 && ch->obj.active) || p->currentCutscene) {
			changeState(c, PLAYER_STATE_KO);
			break;
		}
		if (!p->reviveAnimPaused)
			ch->localTimer -= dt;
		if (p->shouldCelebrate)
			changeState(c, PLAYER_STATE_LEVEL_CELEBRATION);
		else if (ch->localTimer <= 0)
			changeState(c, PLAYER_STATE_KO);
		break;
	}
	case STEP_DESTRUCTOR:
		if (ch->nextState != PLAYER_STATE_KO)
			ch->collideWithCameraBottom = true;
		ch->canBeHurt = true;
		p->reviveAnimVisible = false;
		setReviveInstigator(p, NULL);
		break;
	}
}

static void stateHowToPlayHop(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		charSetBodyEnabled(&p->c, p->c.scene, false);
		sceneInvalidate(p->c.scene, &p->c.obj);
		p->c.obj.pos = p->htp.hopStart;
		Vec3 s = p->htp.hopStart, e = p->htp.hopEnd, k = p->htp.hopControl;
		float dx = s.x - e.x, dy = s.y - e.y;
		if (e.x != k.x || e.y != k.y || e.z != k.z)
			playAnimation(p, "JumpUp", false, 1);
		else if (sqrtf(dx * dx + dy * dy) > 2.0f)
			playAnimation(p, "Walk", false, 1);
		break;
	}
	case STEP_TICK: {
		float before = p->htp.hopProgress;
		howToPlayHopTick(p, dt);
		p->c.obj.pos = p->htp.hopPos;
		if (before < 0.5f && p->htp.hopProgress >= 0.5f && animIs(p, "JumpUp"))
			playAnimation(p, "JumpFall", false, 1);
		if (p->htp.hopProgress >= 1) {
			Vec3 s = p->htp.hopStart, e = p->htp.hopEnd;
			float dx = s.x - e.x, dy = s.y - e.y, dz = s.z - e.z;
			if (sqrtf(dx * dx + dy * dy + dz * dz) >= 8.0f)
				spawnEnvFX(p, "Dustjumplanding", -0.1f, p->c.obj.flipped);
			changeState(c, PLAYER_STATE_IDLE);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		if (p->htp.hopRestoreCollisions) {
			charSetBodyEnabled(&p->c, p->c.scene, true);
			sceneInvalidate(p->c.scene, &p->c.obj);
		}
		break;
	}
}

// State 82: hurt in the How To Play, held until its sequence's freeze frame (its dramatic pause) is over
static void stateHowToPlayDramaticPause(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (p->c.previousState == PLAYER_STATE_KNOCKDOWN_FALL && !animIs(p, "KnockdownBounce"))
			playAnimation(p, "KnockdownBounce", false, 1);
		p->htp.hurtShouldPause = true;
		break;
	case STEP_TICK:
		p->c.localTimer -= dt;
		if (p->htp.hurtDidPause && p->c.scene->freezeFrameDuration <= 0)
			changeState(c, p->htp.dramaticPauseNextState);
		break;
	case STEP_DESTRUCTOR:
		p->htp.dramaticPauseNextState = PLAYER_STATE_NONE;
		break;
	}
}

void playerStartHowToPlayHop(Player* p, Vec3 start, Vec3 end, Vec3 control, float duration, bool restoreCollisions)
{
	p->htp.hopStart = start;
	p->htp.hopEnd = end;
	p->htp.hopControl = control;
	p->htp.hopTimer = 0;
	p->htp.hopDuration = duration;
	howToPlayHopTick(p, 0);
	p->htp.hopRestoreCollisions = restoreCollisions;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_HOWTOPLAY_HOP);
}

void playerEnterHowToPlay(Player* p)
{
	Vec3 pos = p->c.obj.pos;
	p->unlockedSpecialAir = p->unlockedSpecialDodge = p->unlockedRadicalMode = true;
	playerStartHowToPlayHop(p, (Vec3){ -64, pos.y, pos.z }, pos, (Vec3){ pos.x, pos.y, pos.z - 600 }, 1, true);
}

void playerExitHowToPlay(Player* p)
{
	Vec3 pos = p->c.obj.pos;
	Vec3 end = { pos.x + (float)((p->c.obj.flipped ? -1 : 1) * 64), 270.0f + 112, pos.z }; // (GameResolution.Y + 112)
	playerStartHowToPlayHop(p, pos, end, (Vec3){ end.x, end.y, end.z - 600 }, 1, false);
}

bool playerHowToPlayHopping(const Player* p) { return p->c.state == PLAYER_STATE_HOWTOPLAY_HOP; }

void playerForceIdle(Player* p)
{
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_IDLE);
}

bool playerIsInStateGrab(const Player* p) { return p && p->c.state == PLAYER_STATE_GRAB; }

static void applyStoryStats(Player* p);

// (its score and power level: the save hero's in story mode, as GamePlayerInfo reads them; the caller sets them)
void playerStartGame(Player* p)
{
	Scene* s = p->c.scene;
	p->c.maxHP = gSettings.startingMaxHP > 0 ? gSettings.startingMaxHP : 1;
	p->maxNPStacks = 1;
	int difficulty = s->difficulty < 0 ? 0 : s->difficulty > 2 ? 2 : s->difficulty;
	if (s->story)
		applyStoryStats(p);
	else
		p->lifeCount = gSettings.arcadeStartingLifeCount[difficulty];
	// (StartLevel)
	p->c.hp = p->c.maxHP;
	p->np = 0;
	p->ninjaPowerStacks = 0;
	p->comboPoints = 0;
	p->comboPointsExpirationTimer = 0;
	p->totalHitCount = p->longestStreak = p->enemiesDefeated = 0;
	p->finalHitOnBoss = false;
	p->timeInAir = p->timeSprinting = p->totalTimeIdle = 0;
	p->enemiesThrown = p->totalDamageTaken = p->totalPickupsCollected = p->totalDestroyedObjects = 0;
}

// State 73: the level is complete; it celebrates (its body out of the way) until the level ends.
static void stateLevelCelebration(Ctx* c, int step, float dt)
{
	(void)dt;
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->shouldCelebrate = false;
		if (p->shouldCelebrateWithVO) {
			p->shouldCelebrateWithVO = false;
			scenePlaySound(S(p), mutApplied(p) ? p->mutation.info->victorySound : p->pf->infoVictorySound); // (CharacterCommonInfo)
		}
		charSetBodyEnabled(&p->c, p->c.scene, false);
		sceneInvalidate(p->c.scene, &p->c.obj);
		if (!mutApplied(p)) // (mutated: the mutation's own celebration)
			playAnimation(p, animFind(p->c.anim.set, "LevelCompleteStartup") >= 0 ? "LevelcompleteStartup" : "LevelcompleteLoop",
			              false, 1);
		p->finishCelebration = false;
		break;
	case STEP_TICK:
		if ((mutApplied(p) ? p->mutation.anim.finished : p->c.anim.finished) && animIs(p, "LevelcompleteStartup"))
			playAnimation(p, "LevelcompleteLoop", false, 1);
		if (gSurvival && p->finishCelebration) { // (survival: on to the portals)
			changeState(c, PLAYER_STATE_IDLE);
			return;
		}
		break;
	case STEP_DESTRUCTOR:
		charSetBodyEnabled(&p->c, p->c.scene, true);
		sceneInvalidate(p->c.scene, &p->c.obj);
		break;
	}
	if (mutApplied(p))
		mutOnStateCelebration(p, step);
}

static float radicalTimeInAnimation(const Animator* a);
static void stateTaunt(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->c.speed = (Vec3){ 0, 0, 0 };
		p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		scenePlaySound(S(p), p->pf->infoTauntSound);
		playAnimation(p, "Taunt", false, 1);
		if (playerHasStatusEffect(p, PLAYER_STATUS_TRICKSTER)) // (survival's Trickster perk: untouchable)
			p->c.canBeHurt = false;
		break;
	case STEP_TICK: {
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (!onGround(p)) {
			changeState(c, PLAYER_STATE_FALL);
		} else if (playerHasStatusEffect(p, PLAYER_STATUS_TRICKSTER) &&
		           (radicalTimeInAnimation(&p->c.anim) > 1 || p->c.anim.finished)) {
			// (the Trickster perk: a second of it is enough, then away somewhere)
			if (p->radicalModeTimer <= 0 && playerNinjaPowerStackCount(p) == 0)
				setNP(p, gSettings.maxNP);
			changeState(c, PLAYER_STATE_TELEPORT_RANDOM);
		} else if (p->c.anim.finished) {
			if (p->radicalModeTimer <= 0 && playerNinjaPowerStackCount(p) == 0)
				setNP(p, gSettings.maxNP);
			if (!doSprintCheck(c, moving))
				selectMovementState(c, true);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		if (gSurvival && p->c.nextState == PLAYER_STATE_LEVEL_CELEBRATION && p->radicalModeTimer <= 0 && playerNinjaPowerStackCount(p) == 0)
			setNP(p, gSettings.maxNP);
		p->attackButtonHeldTimer = 0;
		p->c.canBeHurt = true;
		break;
	}
}

// ---- Specials ----

// Player.StartSpecialActivation: the scene holds for a moment while the special starts, with a spark at the
// player's side (one at a time: during another freeze frame it waits for that one to end).
static void startSpecialActivation(Player* p)
{
	Scene* s = S(p);
	challengesPlayerAction(s, "SpecialAttack"); // (message 31, PlayerAction: the stage's challenges)
	if (s->freezeFrameDuration <= 0) {
		Vec3 pos = p->c.obj.pos;
		float ox = p->c.obj.flipped ? -p->pf->specialFlashOffset[0] : p->pf->specialFlashOffset[0];
		// (Vector2.ToVector3 puts the offset's y on the ground's y axis.)
		FX* fx = p->specialSparkFX = fxSpawn(s, gSettings.specialSparkFX,
		                                     (Vec3){ pos.x + ox, pos.y + p->pf->specialFlashOffset[1] + 0.01f, pos.z });
		if (fx) {
			char anim[64];
			snprintf(anim, sizeof(anim), "Specialspark%s", p->pf->internalName);
			fxPlay(fx, anim);
			fxSetLink(fx, &p->c.obj);
		}
		p->specialActivationFreezeFramePending = false;
		p->specialActivationFreezeFrameActive = true;
		p->specialActivationFreezeFrameTimer = 0;
		s->freezeFrameDuration = gSettings.specialActivationFreezeFrameDuration;
	} else {
		p->specialActivationFreezeFramePending = true;
	}
}

static void stopSpecialActivation(Player* p)
{
	p->specialActivationFreezeFrameActive = false;
	p->specialActivationCanHoldFrame = false;
	charSetPaused(&p->c, false);
	if (gSettings.specialActivationScreenDimInOutDuration > 0)
		memset(S(p)->backgroundAmbient, 0, 4); // (Color.Transparent)
	p->c.animOffset = (Vec3){ 0, 0, 0 };
	p->specialSparkFX = NULL;
}

// ---- Radical mode: its start (StateRadicalModeStart), MainHUD's RadicalModeHUD (the cinematic holding the scene),
// OnRadicalModeStarted ----

const AnimSet* (*gPlayerSetLoader)(const char* path);

#define RADICAL_FLASH_SET "anim/FX/RadicalMode/RadicalMode.anm"

// CharacterInfo's radical mode flash: TintedFlashAnimation(Flash, its cycle / 10, the base color, then times 1 + its
// intensity * .2, .4, .6, .8, 1, .8, .6, .4, .2) (XNA's Color * float: each channel, alpha too, truncated, at most 255)
static void buildRadicalModeFlash(Player* p)
{
	const LvlPlayerFields* f = p->pf;
	static const float k[10] = { 0, 0.2f, 0.4f, 0.6f, 0.8f, 1.0f, 0.8f, 0.6f, 0.4f, 0.2f };
	for (int i = 0; i < 10; i++)
		for (int ch = 0; ch < 4; ch++) {
			float v = i == 0 ? (float)f->radicalModeFlashBaseColor[ch]
			                 : (float)f->radicalModeFlashBaseColor[ch] * (1.0f + f->radicalModeFlashIntensity * k[i]);
			p->radicalModeFlashColors[i][ch] = v >= 255.0f ? 255 : (uint8_t)(int)v;
		}
	p->radicalModeFlash = (FlashAnim){ f->radicalModeFlashCycleDuration / 10.0f, FLASH_MODE_FLASH, 10, p->radicalModeFlashColors };
	p->radicalModeFlashBuilt = true;
}

// Player.OnRadicalModeStarted (the cinematic over): its trail (kept on), its tinted flash looping, its time, and back
// to idle (or falling)
static void onRadicalModeStarted(Player* p)
{
	Ctx c = ctxOf(p);
	p->radicalModeTrailActive = true;
	if (!p->radicalModeFlashBuilt)
		buildRadicalModeFlash(p);
	charStartTintedFlash(&p->c, &p->radicalModeFlash, FLASH_LOOP);
	p->actionBuffers[BUFFER_TAUNT] = 0;
	p->radicalModeTimer = playerHasStatusEffect(p, PLAYER_STATUS_ULTRA_RAD) ? 9999.0f : gSettings.radicalModeTime;
	changeState(&c, isOnGround(p) ? PLAYER_STATE_IDLE : PLAYER_STATE_FALL);
}

// AnimatedObject2d.CurrentTimeInAnimation: its frames before this one, and this one's time gone
static float radicalTimeInAnimation(const Animator* a)
{
	if (!a->set || a->anim < 0)
		return 0;
	const TanmAnim* an = &a->set->anims[a->anim];
	float t = 0;
	for (int i = 0; i < a->frame; i++)
		t += a->set->frames[an->firstFrame + i].duration;
	if (a->cycleOnLastFrame && a->finished && a->paused) // (held on its last frame: that one counted whole too)
		t += a->set->frames[an->firstFrame + a->frame].duration;
	return t + a->set->frames[an->firstFrame + a->frame].duration - a->delay;
}

static void radicalHudChangeState(Player* p, Scene* s, int state);

// RadicalModeHUD.StopRadicalMode: the player's radical mode on, the scene going again
static void radicalHudStop(Player* p, Scene* s)
{
	onRadicalModeStarted(p);
	s->freezeFrameDuration = 0;
	radicalHudChangeState(p, s, 0);
}

static void radicalHudChangeState(Player* p, Scene* s, int state)
{
	__typeof__(p->radicalHud)* r = &p->radicalHud;
	r->state = state;
	if (state == 1) {
		// StateRadicalModeStart's constructor: the player drawn by the HUD (its RadicalModeStart on the ground, else its
		// frame held) at its place, the trails hidden, the first one 0.06 s away
		r->backgroundProgress = 0;
		animatorStop(&r->flash);
		animatorInit(&r->player, p->c.anim.set);
		if (r->instigatorOnGround) {
			int a = animFind(p->c.anim.set, "RadicalModeStart");
			if (a >= 0)
				animatorSetAnim(&r->player, a);
		} else {
			animatorSetAnim(&r->player, p->c.anim.anim);
			animatorSetFrame(&r->player, p->c.anim.frame);
			r->player.paused = true;
		}
		r->playerX = p->c.obj.pos.x + p->c.animOffset.x;
		r->playerY = (p->c.obj.pos.y + p->c.animOffset.y) - (p->c.obj.pos.z + p->c.animOffset.z);
		r->playerFlipped = p->c.obj.flipped;
		// (the underlay stopped, then with an UnderlayComponent, Mondo's: his RadicalModeStartUnderlayAnim on the ground,
		// else his skateboard's frame held)
		animatorInit(&r->underlay, p->c.anim.set);
		animatorStop(&r->underlay);
		if (isMondo(p) && r->instigatorOnGround) {
			int a = animFind(p->c.anim.set, "RadicalModeStartSkate");
			if (a >= 0)
				animatorSetAnim(&r->underlay, a);
		} else if (isMondo(p)) {
			animatorSetAnim(&r->underlay, p->underlay.anim);
			animatorSetFrame(&r->underlay, p->underlay.frame);
			r->underlay.paused = true;
		}
		for (int k = 0; k < 3; k++) {
			r->trailProgress[k] = 0;
			r->trailVisible[k] = false;
			animatorInit(&r->trails[k], p->c.anim.set);
		}
		r->trailStartDelay = 0.06f;
		r->trailIndexToStart = 0;
	} else if (state == 2) {
		// StateRadicalModeFlash's constructor: its RadicalModeEnd (on the ground), the flash (Fx<character>) from its start
		if (r->instigatorOnGround) {
			int a = animFind(p->c.anim.set, "RadicalModeEnd");
			if (a >= 0)
				animatorSetAnim(&r->player, a);
			if (isMondo(p) && (a = animFind(p->c.anim.set, "RadicalModeEndSkate")) >= 0) // (not drawn in the flash)
				animatorSetAnim(&r->underlay, a);
		}
		if (r->flashSet) {
			animatorReplay(&r->flash);
			char name[40];
			snprintf(name, sizeof(name), "Fx%s", p->pf->internalName);
			int a = animFind(r->flashSet, name);
			if (a >= 0)
				animatorSetAnim(&r->flash, a);
			r->flash.visible = true;
			r->flash.paused = false;
		}
		r->backgroundProgress = 0;
	}
}

// RadicalModeHUD.StartRadicalMode: its tints in the character's colors, the scene held (3 s at most), its start
static void radicalHudStart(Player* p, Scene* s)
{
	__typeof__(p->radicalHud)* r = &p->radicalHud;
	const LvlPlayerFields* f = p->pf;
	const uint8_t* starts[3] = { f->radicalModeStartColor1, f->radicalModeStartColor2, f->radicalModeStartColor3 };
	for (int k = 0; k < 3; k++) {
		flashStop(&r->trailFlash[k]);
		r->trailFlash[k].interruptible = true;
		flashStartColor(&r->trailFlash[k], FLASH_MODE_TRAIL, starts[k], 0, 0, 0);
	}
	flashStop(&r->flashFlash);
	r->flashFlash.interruptible = true;
	flashStartColor(&r->flashFlash, FLASH_MODE_TRAIL, f->radicalModeFlashBaseColor, 0, 0, 0);
	if (!r->flashSet && gPlayerSetLoader)
		r->flashSet = gPlayerSetLoader(RADICAL_FLASH_SET);
	if (r->flashSet && r->flash.set != r->flashSet)
		animatorInit(&r->flash, r->flashSet);
	r->instigatorOnGround = isOnGround(p);
	s->freezeFrameDuration = 3.0f;
	radicalHudChangeState(p, s, 1);
}

// RadicalModeHUD.Tick, its states' ticks
static void radicalHudTick(Player* p, Scene* s, float dt)
{
	__typeof__(p->radicalHud)* r = &p->radicalHud;
	if (r->state == 1) {
		if (r->backgroundProgress < 1) {
			r->backgroundProgress += dt / 0.12f;
			r->backgroundShown = r->backgroundProgress < 1 ? r->backgroundProgress : 1;
		}
		if (r->trailStartDelay > 0) {
			r->trailStartDelay -= dt;
			if (r->trailStartDelay <= 0) {
				int k = r->trailIndexToStart;
				r->trailProgress[k] = 1;
				r->trailVisible[k] = true;
				animatorSetAnim(&r->trails[k], r->player.anim);
				if (!r->instigatorOnGround) {
					animatorSetFrame(&r->trails[k], r->player.frame);
					r->trails[k].paused = true;
				}
				r->trailIndexToStart++;
				if (r->trailIndexToStart < 3)
					r->trailStartDelay = 0.06f;
			}
		}
		for (int k = 0; k < 3; k++) {
			flashTick(&r->trailFlash[k], dt);
			if (!(r->trailProgress[k] > 0))
				continue;
			r->trailProgress[k] -= dt / 0.39f;
			if (r->trailProgress[k] > 0) {
				if (r->instigatorOnGround)
					animatorTick(&r->trails[k], dt);
			} else {
				r->trailVisible[k] = false;
				if (k == 2) {
					radicalHudChangeState(p, s, 2);
					break;
				}
			}
		}
	} else if (r->state == 2) {
		flashTick(&r->flashFlash, dt);
		if (r->backgroundProgress > 0) {
			r->backgroundProgress -= dt / 0.3f;
			r->backgroundShown = r->backgroundProgress > 0 ? r->backgroundProgress : 0;
			if (r->backgroundProgress <= 0) {
				radicalHudStop(p, s);
				return;
			}
		}
		// (the background fades back out from 0.27 s before the flash's end; no flash: at once)
		if (r->backgroundProgress <= 0 &&
		    (!r->flashSet || radicalTimeInAnimation(&r->flash) > animCurrentDuration(&r->flash) - 0.3f + 0.03f))
			r->backgroundProgress = 1;
	}
}

// RadicalModeHUD.TickFromPlayerFreezeFrame: its tick, then its flash's, its player's and its underlay's animations
static void radicalHudTickFromPlayerFreezeFrame(Player* p, Scene* s, float dt)
{
	__typeof__(p->radicalHud)* r = &p->radicalHud;
	radicalHudTick(p, s, dt);
	if (r->flashSet)
		animatorTick(&r->flash, dt);
	if (r->player.set)
		animatorTick(&r->player, dt);
	if (r->underlay.set)
		animatorTick(&r->underlay, dt);
}

void playerRadicalHudTick(Player* p, float dt)
{
	if (p->radicalHud.state != 0 && S(p)->freezeFrameDuration <= 0)
		radicalHudTick(p, S(p), dt);
}

void playerRadicalHudMenuTick(Player* p, float dt)
{
	__typeof__(p->radicalHud)* r = &p->radicalHud;
	if (r->state == 0) // (the RadicalMode group hidden)
		return;
	if (r->player.set)
		animatorTick(&r->player, dt);
	if (r->underlay.set)
		animatorTick(&r->underlay, dt);
	if (r->flashSet)
		animatorTick(&r->flash, dt);
}

// State 74: radical mode's start. Once the scene isn't held: the ninja power spent, the player hidden (the HUD draws
// it), its sound, the HUD's cinematic.
static void stateRadicalModeStart(Ctx* c, int step, float dt)
{
	(void)dt;
	Player* p = c->p;
	Scene* s = S(p);
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->radicalModeWaitingToActivate = true;
		break;
	case STEP_TICK:
		if (p->radicalModeWaitingToActivate && s->freezeFrameDuration <= 0) {
			setNinjaPowerStacks(p, 0);
			p->c.anim.visible = false;
			p->c.shadowVisible = false;
			scenePlaySound(s, "VO\\RadicalModeActivate");
			radicalHudStart(p, s);
			p->radicalModeWaitingToActivate = false;
		}
		break;
	case STEP_DESTRUCTOR:
		p->c.anim.visible = true;
		p->c.shadowVisible = true;
		break;
	}
}

// Player.TickFreezeFrame: while the scene holds, the input still buffers; during its own special's activation
// the player keeps animating (holding its animation's last frame), shakes, and dims the screen.
static void playerTickFreezeFrame(Player* p, Scene* s, float dt)
{
	Ctx c = ctxOf(p);
	updateActionBackBuffers(&c, dt);
	bool radicalHud = p->radicalHud.state != 0; // (RadicalModeHUD.Instigator == this)
	if (radicalHud)
		p->actionBuffers[BUFFER_TAUNT] = 0;
	if (p->specialActivationFreezeFrameActive || radicalHud) {
		if (p->vfxLayer.visible)
			animatorTick(&p->vfxLayer, dt);
		if (p->lightmote.set) // (its overlay animator: survival's game over lightmote)
			animatorTick(&p->lightmote, dt);
		flashTick(&p->c.flash, dt);
		if (p->c.hasEquip)
			animatorTick(&p->c.equip, dt);
		animatorTick(&p->c.anim, dt);
	}
	if (p->specialActivationFreezeFrameActive) {
		if (p->c.anim.finished && !p->c.anim.paused)
			charSetPaused(&p->c, true);
		p->specialActivationFreezeFrameTimer += dt;
		float t = p->specialActivationFreezeFrameTimer, dim = gSettings.specialActivationScreenDimInOutDuration;
		if (dim > 0) {
			float k = t < gSettings.specialActivationFreezeFrameDuration / 2.0f ? t / dim
			                                                                     : (gSettings.specialActivationFreezeFrameDuration - t) / dim;
			k = k < 0 ? 0 : k > 1 ? 1 : k;
			// (Color.Black.WithAlpha)
			s->backgroundAmbient[0] = s->backgroundAmbient[1] = s->backgroundAmbient[2] = 0;
			s->backgroundAmbient[3] = (uint8_t)(k * gSettings.specialActivationScreenDimOpacity * 255.0f);
		}
		float delay = gSettings.specialActivationShakeDelay, duration = gSettings.specialActivationShakeDuration;
		if (t >= delay && t < delay + duration) {
			float a = (t - delay) * gSettings.specialActivationShakeSpeed * 3.14159274f * 2.0f;
			float x = (float)sin((double)a) * gSettings.specialActivationShakeIntensity;
			p->c.animOffset = (Vec3){ 1.0f * x, 0.0f * x, 0.0f * x };
		}
		if (p->specialSparkFX && p->specialSparkFX->obj.active)
			p->specialSparkFX->obj.vt->tick(&p->specialSparkFX->obj, s, dt);
	}
	if (radicalHud)
		radicalHudTickFromPlayerFreezeFrame(p, s, dt);
	if (s->freezeFrameDuration <= 0) {
		if (p->specialActivationFreezeFrameActive)
			stopSpecialActivation(p);
		if (p->specialActivationFreezeFramePending)
			startSpecialActivation(p);
	}
}

// Player.UpdateSpecialAttackMovement: some characters move during their special.
static void updateSpecialAttackMovement(Ctx* c)
{
	Player* p = c->p;
	const LvlPlayerFields* f = p->pf;
	if (!(f->specialAttackMoveSpeed > 0))
		return;
	Vec2 v = f->specialAttackMoveSpeedOnlyOnInput ? (Vec2){ 0, 0 } : (Vec2){ 1, 0 };
	float sh = f->specialAttackMoveSpeed * (float)hValue(p);
	p->c.maxSpeed = (Vec3){ v.x * sh, v.y * sh, charGravityMax(&p->c) };
	p->c.accel = (Vec3){ f->specialAttackMoveAcceleration, f->specialAttackMoveAcceleration, charGravityAccel(&p->c) };
	Vec2 d = getDirection(c);
	if (sqrtf(d.x * d.x + d.y * d.y) > 0)
		p->c.maxSpeed = (Vec3){ f->specialAttackMoveSpeed * d.x, f->specialAttackMoveSpeed * d.y, charGravityMax(&p->c) };
}

static void stopTrail(Player* p) { p->trailActive = false; }

// MotionTrail.Tick (Trail(3, 0.05, 1)): every interval, a snapshot of the animator while following (an empty
// one otherwise, so a stopped trail fades out).
static void tickTrail(Player* p, float dt)
{
	if (p->trailIntervalTimer <= 0) {
		p->trailIntervalTimer = 0.05f;
		int cap = (int)(sizeof(p->trailItems) / sizeof(p->trailItems[0]));
		int slot = p->trailItemCount < cap ? (p->trailItemFirst + p->trailItemCount++) % cap : p->trailItemFirst++ % cap;
		p->trailItemFirst %= cap;
		memset(&p->trailItems[slot], 0, sizeof(p->trailItems[slot]));
		if (p->trailActive || p->radicalModeTrailActive) {
			const Character* c = &p->c;
			p->trailItems[slot].visible = c->anim.visible;
			p->trailItems[slot].x = c->obj.pos.x + c->animOffset.x;
			p->trailItems[slot].y = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z);
			p->trailItems[slot].frame = animatorFrame(&c->anim);
			p->trailItems[slot].flipped = c->obj.flipped;
		}
	} else {
		p->trailIntervalTimer -= dt;
	}
}

int playerTrailGhosts(const Player* p, PlayerTrailGhost* out, int max)
{
	int cap = (int)(sizeof(p->trailItems) / sizeof(p->trailItems[0]));
	int count = 0, n = 0;
	for (int i = 0; i < p->trailItemCount; i++)
		count += p->trailItems[(p->trailItemFirst + i) % cap].visible;
	// TintedFlashMotionTrailFilter: its colors from the newest to the oldest (the special's: its trail color, then 60%
	// of it; radical mode's: its three)
	const uint8_t* c = p->pf->specialTrailColor;
	const uint8_t* radical[3] = { p->pf->radicalModeTrailColor1, p->pf->radicalModeTrailColor2, p->pf->radicalModeTrailColor3 };
	int colors = p->radicalModeTrailActive ? 3 : 2;
	for (int i = 0, k = 0; i < p->trailItemCount && n < max; i++) {
		const __typeof__(p->trailItems[0])* it = &p->trailItems[(p->trailItemFirst + i) % cap];
		if (!it->visible)
			continue;
		int idx = (int)((float)k / (float)count * (float)colors);
		idx = colors - 1 - (idx < 0 ? 0 : idx > colors - 1 ? colors - 1 : idx);
		PlayerTrailGhost g = { it->frame, it->x, it->y, it->flipped, { 0 } };
		if (p->radicalModeTrailActive) {
			memcpy(g.color, radical[idx], 4);
		} else {
			float f = idx ? 0.6f : 1.0f;
			for (int ch = 0; ch < 4; ch++)
				g.color[ch] = (uint8_t)(c[ch] * f);
		}
		out[n++] = g;
		k++;
	}
	return n;
}

// State 22: the special attack (ninja power).
static void stateSpecialAttack(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		setAttackSlot(p, TCHR_ATTACK_SPECIAL);
		p->specialActivationCanHoldFrame = true;
		startSpecialActivation(p);
		break;
	case STEP_TICK:
		updateSpecialAttackMovement(c);
		// The vacuum: enemies around are pulled in (not bosses).
		if (p->c.currentAttack && p->c.currentAttack->vacuumRadius > 0 && p->c.currentAttack->vacuumForce > 0) {
			float r2 = p->c.currentAttack->vacuumRadius * p->c.currentAttack->vacuumRadius;
			Scene* s = S(p);
			for (int i = 0; i < s->objectCount; i++) {
				SceneObject* o = s->objects[i];
				if (o->kind != OBJ_ENEMY || enemyIsBoss((Enemy*)o))
					continue;
				Enemy* e = (Enemy*)o;
				float dx = p->c.obj.pos.x - o->pos.x, dy = p->c.obj.pos.y - o->pos.y, dz = p->c.obj.pos.z - o->pos.z;
				float d2 = dx * dx + dy * dy + dz * dz;
				if (o->active && e->c.bodyEnabled && !charIsDead(&e->c) && enemyCanBeVacuumTarget(e) && d2 < r2) {
					// NormalizedOrZero (Vector3.Normalize: times 1 / its length)
					float inv = d2 != 0 ? 1.0f / (float)sqrt((double)d2) : 0;
					float f = p->c.currentAttack->vacuumForce;
					e->c.passiveSpeed = (Vec3){ dx * inv * f, dy * inv * f, dz * inv * f };
				}
			}
		}
		if (updateAttack(p, dt, HOMING_NORMAL))
			p->c.attackState = ATTACK_RECOVERY;
		break;
	case STEP_DESTRUCTOR:
		stopTrail(p);
		playerStopTintedFlash(p); // StopTintedFlashEffect
		break;
	}
	baseStateAttack(c, step, dt, false);
}

// HandleSuperDiveKickDunk: April's and Casey's landings (or their animations' "Dunk") add their own burst, once.
static void handleSuperDiveKickDunk(Player* p)
{
	const char* path = isCharacter(p, "April") ? gSettings.superDiveKickImpactAprilDunkFXPath
	                 : isCharacter(p, "Casey") ? gSettings.superDiveKickImpactCaseyDunkFXPath
	                                           : NULL;
	if (!path || p->superDiveKickDunked)
		return;
	SceneObject* o = sceneSpawnByPath(S(p), path, (Vec3){ p->c.obj.pos.x, p->c.obj.pos.y - 0.15f, p->c.obj.pos.z });
	if (o)
		sceneSetObjectFlipped(o, p->c.obj.flipped);
	p->superDiveKickDunked = true;
}

// Player.StartSuperDiveKickImpact: the landing's effects, and the player freezes a moment.
static void stopSuperDiveKickImpact(Player* p)
{
	p->superDiveKickImpactActive = false;
	p->superDiveKickImpactTimer = 0;
	FX* fxs[3] = { p->superDiveKickSpeedlines, p->superDiveKickImpact, p->superDiveKickImpact2 };
	for (int i = 0; i < 3; i++)
		if (fxs[i] && fxs[i]->obj.active)
			fxs[i]->obj.active = false; // Despawn
	p->superDiveKickSpeedlines = p->superDiveKickImpact = p->superDiveKickImpact2 = NULL;
}

static void startSuperDiveKickImpact(Player* p)
{
	stopSuperDiveKickImpact(p);
	p->superDiveKickImpactActive = true;
	spawnEnvFX(p, "SpecialdivekickGroundimpact", -0.1f, p->c.obj.flipped);
	Vec3 pos = p->c.obj.pos;
	FX* fx = p->superDiveKickSpeedlines = fxSpawn(S(p), gSettings.superDiveKickFX, (Vec3){ pos.x, pos.y - 0.2f, pos.z });
	if (fx) {
		fxPlay(fx, "Speedlines");
		fx->obj.flipped = p->c.obj.flipped;
	}
	fx = p->superDiveKickImpact = fxSpawn(S(p), gSettings.superDiveKickFX, (Vec3){ pos.x, pos.y - 0.3f, pos.z });
	if (fx) {
		fxPlay(fx, "Impact1");
		fx->obj.flipped = p->c.obj.flipped;
	}
	p->superDiveKickDunked = false;
	charStartFreeze(&p->c, gSettings.superDiveKickGroundImpactFreeze, false);
}

// Player.TickSuperDiveKickImpact: a second impact, and the lines and impacts fade out in steps.
static float stepOpacity(float a)
{
	float n = gSettings.superDiveKickSpeedLineFadeOpacityStepCount;
	return (float)round((double)(a * n)) / n;
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void tickSuperDiveKickImpact(Player* p, float dt)
{
	if (!p->superDiveKickImpactActive)
		return;
	bool done = true;
	float before = p->superDiveKickImpactTimer;
	p->superDiveKickImpactTimer += dt;
	float t = p->superDiveKickImpactTimer;
	const float impact2Delay = 0.12f; // (the game sets SuperDiveKickImpact2SpawnDelay to this here)
	if (t >= impact2Delay && before < impact2Delay) {
		Vec3 pos = p->c.obj.pos;
		FX* fx = p->superDiveKickImpact2 = fxSpawn(S(p), gSettings.superDiveKickFX, (Vec3){ pos.x, pos.y - 0.4f, pos.z });
		if (fx) {
			fxPlay(fx, "Impact2");
			fx->obj.flipped = p->c.obj.flipped;
		}
	}
	if (p->superDiveKickSpeedlines && p->superDiveKickSpeedlines->obj.active) {
		float in = gSettings.superDiveKickSpeedLineFadeInDuration, outDelay = gSettings.superDiveKickSpeedLineFadeOutDelay,
		      out = gSettings.superDiveKickSpeedLineFadeOutDuration;
		float a = t < in ? (in > 0 ? clamp01(t / in) : 1) : (out > 0 ? 1 - clamp01((t - in - outDelay) / out) : 1);
		p->superDiveKickSpeedlines->alpha = stepOpacity(a);
		done = false;
	}
	float out = gSettings.superDiveKickImpactFadeOutDuration, outDelay = gSettings.superDiveKickImpactFadeOutDelay;
	if (p->superDiveKickImpact && p->superDiveKickImpact->obj.active) {
		float a = out > 0 ? 1 - clamp01((t - outDelay) / out) : 0;
		p->superDiveKickImpact->alpha = stepOpacity(a);
		done = false;
	}
	if (p->superDiveKickImpact2 && p->superDiveKickImpact2->obj.active) {
		float a = out > 0 ? 1 - clamp01((t - impact2Delay - outDelay) / out) : 0;
		p->superDiveKickImpact2->alpha = stepOpacity(a);
		done = false;
	}
	if (done)
		stopSuperDiveKickImpact(p);
}

// Player.DoGroundImpact: the dive kick's landing hits the enemies around (an ellipse on the ground, below a
// height), knocking them away from the player.
static void doGroundImpact(Player* p, const float reach[2], float freezeDuration)
{
	Scene* s = S(p);
	p->c.canCurrentlyBeFrozen = false;
	float r = reach[0] > reach[1] ? reach[0] : reach[1];
	float rr = (float)pow((double)r, 2.0);
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind != OBJ_ENEMY)
			continue;
		Enemy* e = (Enemy*)o;
		Character* t = &e->c;
		bool already = false;
		for (int k = 0; k < p->groundImpactVictimCount; k++)
			already |= p->groundImpactVictims[k] == o;
		if (!enemyCanBeGroundHitByDiveKick(e) || already)
			continue;
		bool noBoxes = true, allShield = true;
		for (int k = 0; k < charVulnBoxCount(t); k++) {
			if (!charIsShieldBox(t, k))
				allShield = false;
			noBoxes = false;
		}
		if (noBoxes)
			continue;
		if (allShield) {
			AttackResult res = { 0 };
			res.valid = true;
			res.victim = o;
			res.damage = damageInfoGenerate(p->c.currentAttack, &p->c.obj);
			if (p->radicalModeTimer > 0)
				res.damage.damage *= gSettings.radicalModeDmgMultiplier;
			res.result = RESULT_UNAFFECTED;
			charBlockIncomingAttack(t, s, &res);
		} else {
			float dx = o->pos.x - p->c.obj.pos.x, dy = o->pos.y - p->c.obj.pos.y;
			if (dx * dx + dy * dy < rr && o->pos.z < p->c.obj.pos.z + gSettings.superDiveKickGroundImpactHeight &&
			    ellipseCollide(p->c.obj.pos.x, p->c.obj.pos.y, reach[0], reach[1], o->pos.x, o->pos.y, 1.0, 1.0)) {
				DamageInfo d = damageInfoGenerate(p->c.currentAttack, &p->c.obj);
				if (p->radicalModeTimer > 0)
					d.damage *= gSettings.radicalModeDmgMultiplier;
				// A shield breaker on a Zorax's or Triceraton Enforcer's shield: the shield takes the blow first
				if (p->c.currentAttack && p->c.currentAttack->isShieldBreaker && enemyIsShieldActive(e)) {
					AttackResult res = { 0 };
					res.valid = true;
					res.victim = o;
					res.damage = d;
					res.result = RESULT_UNAFFECTED;
					charOnAttackBlock(t, s, &res);
				}
				if (!charIsCurrentlyArmored(t) && enemyFaceInstigatorOnHit(e)) // (FaceInstigatorOnHit)
					charFaceObject(t, &p->c.obj);
				d.freezeDuration = freezeDuration;
				charApplyAttackDirect(t, s, p->c.obj.pos, &d, -1);
				if (p->c.currentAttack && p->c.currentAttack->isKnockdown && t->cls->canKnockdown) {
					// NormalizedOrZero (Vector2.Normalize: times 1 / its length)
					float kx = o->pos.x - p->c.obj.pos.x, ky = o->pos.y - p->c.obj.pos.y;
					float inv = (kx != 0 || ky != 0) ? 1.0f / (float)sqrt((double)(kx * kx + ky * ky)) : 0;
					t->knockdownDirection[0] = kx * inv;
					t->knockdownDirection[1] = ky * inv;
					t->knockdownHasDirection = true;
				}
			}
		}
	}
	p->c.canCurrentlyBeFrozen = true;
}

// Message 73 (the super dive kick landed): the impact; landing normally (1), the recovery and a camera shake.
static void superDiveKickLanded(Player* p, int value)
{
	startSuperDiveKickImpact(p);
	if (value != 1)
		return;
	if (!animIs(p, "SpecialdivekickRecovery") && !animIs(p, "FlyingguillotineRecovery")) {
		p->c.speed = (Vec3){ 0, 0, 0 };
		p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		playAnimation(p, charHasAnim(&p->c, "SpecialdivekickRecovery") ? "SpecialdivekickRecovery" : "FlyingguillotineRecovery",
		              false, 1);
	}
	sceneCameraShake(S(p), gSettings.superDiveKickGroundImpactShakeIntensity[0], gSettings.superDiveKickGroundImpactShakeIntensity[1],
	                 gSettings.superDiveKickGroundImpactShakeDuration);
}

// State 28: the super dive kick (the air special): a steep dive that hits everything around where it lands.
static void stateSuperDiveKick(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		setAttackSlot(p, TCHR_ATTACK_SUPER_DIVE_KICK);
		float sx = currentAttack(p)->displacement[0] * (float)hValue(p);
		p->c.speed = (Vec3){ sx, 0, gSettings.superDiveKickInitialVerticalSpeed };
		p->c.maxSpeed = (Vec3){ p->c.speed.x, p->c.speed.y, charGravityMax(&p->c) };
		p->c.accel.z = playerSuperDiveKickGravity(p);
		p->trailActive = true;
		setupCheckHeavyAttack(c);
		p->specialActivationCanHoldFrame = true;
		startAttack(p, p->currentAttack);
		startSpecialActivation(p);
		p->groundImpactVictimCount = 0;
		p->c.localTimer = 3;
		break;
	}
	case STEP_TICK: {
		p->timeInAir += dt;
		updateAttack(p, dt, HOMING_NORMAL);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		p->c.localTimer -= dt;
		if (p->pf->hasSuperDiveKickGroundImpact && (isOnGround(p) || p->c.localTimer <= 0)) {
			if (p->c.attackState != ATTACK_RECOVERY)
				doGroundImpact(p, gSettings.superDiveKickGroundImpactReach, gSettings.superDiveKickGroundImpactFreeze);
			p->c.attackState = ATTACK_RECOVERY;
			if (checkHeavyAttack(c, dt, false, false))
				superDiveKickLanded(p, 0);
			else if (!animIs(p, "SpecialdivekickRecovery") && !animIs(p, "FlyingguillotineRecovery"))
				superDiveKickLanded(p, 1);
			else if (!charIsFrozen(&p->c) && !doSprintCheck(c, moving))
				checkIdleInputs(c, dt, p->c.anim.finished);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, false);
		handleSuperDiveKickDunk(p);
		stopTrail(p);
		p->groundImpactVictimCount = 0;
		break;
	}
}

// State 55 for Leonardo and Casey (the same code): the super flying kick (the dodge special), a long homing dash.
static void stateSuperFlyingKickDash(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		if (p->c.previousState == PLAYER_STATE_ROUND_OFF)
			p->c.obj.flipped = !p->c.obj.flipped;
		Vec2 d = getDirection(c);
		if (d.x != 0)
			p->c.obj.flipped = d.x < 0;
		setupCheckHeavyAttack(c);
		setAttackSlot(p, TCHR_ATTACK_SUPER_FLYING_KICK);
		charResetSpeed(&p->c);
		p->specialActivationCanHoldFrame = true;
		playAnimation(p, "SpecialflyingkickStartup", false, 1);
		startSpecialActivation(p);
		p->trailActive = true;
		// (No vehicle sparks: no vehicle.)
		break;
	}
	case STEP_TICK: {
		p->timeInAir += dt;
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		bool finished = false;
		int attackStateBefore = p->c.attackState;
		if (p->c.attackState != ATTACK_NONE) {
			finished = updateAttack(p, dt, HOMING_NORMAL);
			bool hasHit = p->c.currentAttackDamage.valid && p->c.currentAttackDamage.hasHit;
			if (checkHeavyAttack(c, dt, false, false)) {
				p->forceHeavyAttackFullyCharged = hasHit;
				break;
			}
			if (checkSpecialAttack(c, false))
				break;
			const TchrAttack* a = currentAttack(p);
			bool cancelable = a && (a->flags & TCHR_ATTACK_CANCELABLE);
			bool canCancel = hasHit && !charIsFrozen(&p->c) && isOnGround(p);
			if (cancelable && (p->c.attackState == ATTACK_DELIVERY || p->c.attackState == ATTACK_RECOVERY) && canCancel &&
			    shouldAttack(p)) {
				bool dirX = getDirection(c).x != 0;
				if (tryStartAttack(p, dirX ? TCHR_ATTACK_STATIONARY1 : TCHR_ATTACK_MOVING1)) {
					checkChangeDirection(c);
					changeState(c, dirX ? PLAYER_STATE_MOVING_ATTACK : PLAYER_STATE_STATIONARY_ATTACK);
				}
				break;
			}
		}
		const AttackStats* atk = p->c.currentAttack;
		if (p->c.anim.finished && animIs(p, "SpecialflyingkickStartup")) {
			float speed = p->pf->superFlyingKickImpulse.speed, dec = p->pf->superFlyingKickImpulse.deceleration;
			Vec3 v = startAttackAndAim(p, HOMING_SUPER, speed, false);
			p->c.speed = (Vec3){ v.x * speed, v.y * speed, v.z * speed };
			p->c.maxSpeed = (Vec3){ 0, 0, 0 };
			p->c.accel = (Vec3){ 1.0f * dec, 1.0f * dec, 1.0f * dec };
			playAnimation(p, atk->animLoop, false, 1);
			animatorSetAnim(&p->vfxLayer, animFind(p->vfxLayer.set, "SpecialflyingkickvfxStartup"));
		}
		if (p->vfxLayer.finished && !strcmp(animatorName(&p->vfxLayer), "SpecialflyingkickvfxStartup"))
			animatorSetAnim(&p->vfxLayer, animFind(p->vfxLayer.set, "SpecialflyingkickvfxLoop"));
		if (animIs(p, atk->animLoop) && fabsf(p->c.speed.x) <= 100 && !charIsFrozen(&p->c)) {
			playAnimation(p, atk->animRecovery, false, 1);
			p->c.attackState = ATTACK_RECOVERY;
		}
		if (attackStateBefore != ATTACK_RECOVERY && p->c.attackState == ATTACK_RECOVERY) {
			animatorSetAnim(&p->vfxLayer, animFind(p->vfxLayer.set, "SpecialflyingkickvfxRecovery"));
			spawnEnvFX(p, "Sprintdustfx", 0.1f, p->c.speed.x < 0);
		}
		if (animIs(p, atk->animRecovery)) {
			// (WalkAcceleration: the class value, which CurrentWalkAcceleration equals)
			p->c.accel = (Vec3){ ch->walkAcceleration[0], ch->walkAcceleration[0], charGravityAccel(&p->c) };
			p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		}
		if (finished && isOnGround(p)) {
			if (!doSprintCheck(c, moving))
				selectMovementState(c, true);
			else
				changeState(c, PLAYER_STATE_FALL);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		animatorStop(&p->vfxLayer);
		stopTrail(p);
		break;
	}
}


// The opening every super flying kick shares: face the way it's pushed (turned around out of a round-off; Mona
// and April check the stick first), start the attack's activation and trail.
static void superFlyingKickFace(Ctx* c, bool stickFirst)
{
	Player* p = c->p;
	Vec2 d = getDirection(c);
	if (stickFirst) {
		if (d.x != 0)
			p->c.obj.flipped = d.x < 0;
		else if (p->c.previousState == PLAYER_STATE_ROUND_OFF)
			p->c.obj.flipped = !p->c.obj.flipped;
	} else {
		if (p->c.previousState == PLAYER_STATE_ROUND_OFF)
			p->c.obj.flipped = !p->c.obj.flipped;
		if (d.x != 0)
			p->c.obj.flipped = d.x < 0;
	}
}

// The checks while an attack runs, in every super flying kick: heavy attack, special, and (having hit, on the
// ground) attack cancelling into a combo. True when the state changed (the tick stops there).
static bool superFlyingKickAttackChecks(Ctx* c, float dt)
{
	Player* p = c->p;
	bool hasHit = p->c.currentAttackDamage.valid && p->c.currentAttackDamage.hasHit;
	if (checkHeavyAttack(c, dt, false, false)) {
		p->forceHeavyAttackFullyCharged = hasHit;
		return true;
	}
	if (checkSpecialAttack(c, false))
		return true;
	const TchrAttack* a = currentAttack(p);
	bool cancelable = a && (a->flags & TCHR_ATTACK_CANCELABLE);
	bool canCancel = hasHit && !charIsFrozen(&p->c) && isOnGround(p);
	if (cancelable && (p->c.attackState == ATTACK_DELIVERY || p->c.attackState == ATTACK_RECOVERY) && canCancel &&
	    shouldAttack(p)) {
		bool dirX = getDirection(c).x != 0;
		if (tryStartAttack(p, dirX ? TCHR_ATTACK_STATIONARY1 : TCHR_ATTACK_MOVING1)) {
			checkChangeDirection(c);
			changeState(c, dirX ? PLAYER_STATE_MOVING_ATTACK : PLAYER_STATE_STATIONARY_ATTACK);
		}
		return true;
	}
	return false;
}

// Back to moving when an attack ends on the ground: running on if sprinting, else falling (the game's choice).
static void superFlyingKickEnd(Ctx* c, bool moving)
{
	if (!doSprintCheck(c, moving))
		selectMovementState(c, true);
	else
		changeState(c, PLAYER_STATE_FALL);
}

// State 55 for Mona: an attack dash (its animations carry the attack).
static void stateSuperFlyingKickMona(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		superFlyingKickFace(c, true);
		setupCheckHeavyAttack(c);
		setAttackSlot(p, TCHR_ATTACK_SUPER_FLYING_KICK);
		const AttackStats* a = p->c.currentAttack;
		p->c.speed = (Vec3){ a->displacement.speed * (float)hValue(p), 0, p->c.speed.z };
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		p->c.accel = (Vec3){ a->displacement.deceleration, 0, charGravityAccel(&p->c) };
		p->specialActivationCanHoldFrame = true;
		startAttack(p, p->currentAttack);
		int loop = animFind(p->c.anim.set, a->animLoop);
		float loopDuration = 0;
		if (loop >= 0)
			for (int k = 0; k < p->c.anim.set->anims[loop].frameCount; k++)
				loopDuration += p->c.anim.set->frames[p->c.anim.set->anims[loop].firstFrame + k].duration;
		p->c.hasAttackLoopTimer = true;
		p->c.attackLoopTimer = loopDuration; // Animator.GetAnimationDuration(AnimLoop)
		startSpecialActivation(p);
		p->trailActive = true;
		break;
	}
	case STEP_TICK: {
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (p->c.attackState != ATTACK_NONE) {
			updateAttack(p, dt, HOMING_NORMAL);
			if (superFlyingKickAttackChecks(c, dt))
				break;
		}
		if (p->c.anim.finished && p->c.attackState == ATTACK_RECOVERY)
			superFlyingKickEnd(c, moving);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		stopTrail(p);
		break;
	}
}

// State 55 for Mondo: a charge-up while the special button is held (a moment at least, at most a while), then a
// long homing kick.
static void stateSuperFlyingKickMondo(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	const AttackStats* pre = p->superFlyingKickPreAttack;
	switch (step) {
	case STEP_CONSTRUCTOR:
		superFlyingKickFace(c, false);
		setupCheckHeavyAttack(c);
		p->currentAttack = -1;
		p->c.currentAttack = pre; // CurrentPlayerAttack = _superFlyingKickPreAttack
		charResetSpeed(&p->c);
		p->specialActivationCanHoldFrame = true;
		playerStartAttack(p, pre, HOMING_SUPER, false);
		startSpecialActivation(p);
		p->trailActive = true;
		p->superFlyingKickAttack1LoopedOnce = false;
		p->specialButtonForceReleaseHold = false;
		break;
	case STEP_TICK: {
		p->timeInAir += dt;
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		bool finished = false;
		int attackStateBefore = p->c.attackState;
		if (p->c.attackState != ATTACK_NONE) {
			finished = updateAttack(p, dt, HOMING_NORMAL);
			if (p->c.currentAttack != pre && superFlyingKickAttackChecks(c, dt))
				break;
		}
		const AttackStats* atk = p->c.currentAttack;
		if (p->c.anim.finished && atk != pre && atk && animIs(p, atk->anim)) {
			float speed = p->pf->superFlyingKickImpulse.speed, dec = p->pf->superFlyingKickImpulse.deceleration;
			Vec3 v = startAttackAndAim(p, HOMING_SUPER, speed, false);
			p->c.speed = (Vec3){ v.x * speed, v.y * speed, v.z * speed };
			p->c.maxSpeed = (Vec3){ 0, 0, 0 };
			p->c.accel = (Vec3){ 1.0f * dec, 1.0f * dec, 1.0f * dec };
			playAnimation(p, atk->animLoop, false, 1);
		}
		if (p->specialButtonHeldTimer > p->pf->superFlyingKickAttackButtonHoldDurationMax)
			p->specialButtonForceReleaseHold = true;
		if (atk == pre && atk && animIs(p, atk->animLoop)) {
			if (p->c.anim.finished)
				p->superFlyingKickAttack1LoopedOnce = true;
			if (p->superFlyingKickAttack1LoopedOnce && (p->specialButtonHeldTimer <= 0 || p->specialButtonForceReleaseHold)) {
				stopAttack(p, false);
				setAttackSlot(p, TCHR_ATTACK_SUPER_FLYING_KICK);
				playAnimation(p, p->c.currentAttack->anim, false, 1);
				p->specialButtonForceReleaseHold = true;
				p->specialButtonHeldTimer = 0;
			}
		}
		atk = p->c.currentAttack;
		if (atk != pre && atk && animIs(p, atk->animLoop) && fabsf(p->c.speed.x) <= 100 && !charIsFrozen(&p->c)) {
			playAnimation(p, atk->animRecovery, false, 1);
			p->c.attackState = ATTACK_RECOVERY;
		}
		if (atk != pre && attackStateBefore != ATTACK_RECOVERY && p->c.attackState == ATTACK_RECOVERY)
			spawnEnvFX(p, "Sprintdustfx", 0.1f, p->c.speed.x < 0);
		if (atk != pre && atk && animIs(p, atk->animRecovery)) {
			// (WalkAcceleration: the class value, which CurrentWalkAcceleration equals)
			p->c.accel = (Vec3){ ch->walkAcceleration[0], ch->walkAcceleration[0], charGravityAccel(&p->c) };
			p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		}
		if (finished && isOnGround(p))
			superFlyingKickEnd(c, moving);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		stopTrail(p);
		break;
	}
}


// ---- The catching super flying kicks: Michelangelo, April, Raphael, Donatello (and Usagi) ----

static bool isEnemyObject(const SceneObject* o) { return o && o->kind == OBJ_ENEMY; }
// FootBasic: every Foot soldier but the jetpack, motorcycle and blimp ones (EnemySpawns and an Enemy)
static bool isFootBasic(const Enemy* e)
{
	switch (e->data->e.kind) {
	case ENEMY_FOOT_SOLDIER: case ENEMY_FOOT_SHORT_MELEE: case ENEMY_FOOT_KATANA: case ENEMY_FOOT_THROWER:
	case ENEMY_FOOT_BLOCKING: case ENEMY_FOOT_AXE: case ENEMY_FOOT_BOOMERANG: case ENEMY_FOOT_MOTORCYCLE_RIDER:
	case ENEMY_FOOT_BOW: case ENEMY_FOOT_WHIP: case ENEMY_FOOT_KUNAI: case ENEMY_FOOT_BALL_AND_CHAIN: case ENEMY_FOOT_SPEAR:
	case ENEMY_FOOT_LIEUTENANT: case ENEMY_FOOT_GUANDAO: case ENEMY_FOOT_ARBALEST: case ENEMY_FOOT_ELITE:
	case ENEMY_FOOT_DYNAMITE:
		return true;
	default:
		return false;
	}
}

// The hit spark these kicks spawn on their victim, at a random point of: the player's attack box over the victim
// (0) or, when they don't touch, the point between them; the same overlap, as is (1); the victim's box (2).
static SceneObject* sfkSpark(Player* p, const char* site, Enemy* e, const LvlPathList* list, int mode)
{
	Scene* s = S(p);
	const Character* v = &e->c;
	Rect r;
	if (mode == 2) {
		r = charVulnBox(v, 0, true);
		r.y = (int)v->obj.pos.y - r.y - r.h;
	} else {
		r = rectIntersect(charAttackBox(&p->c, 0), charVulnBox(v, 0, true));
		if (mode == 0 && r.x == 0 && r.y == 0 && r.w == 0 && r.h == 0) {
			r.x = (int)((v->obj.pos.x + p->c.obj.pos.x) * 0.5f);
			r.y = (int)((v->obj.pos.z + p->c.obj.pos.z) * 0.5f);
		} else {
			r.y = (int)v->obj.pos.y - r.y - r.h;
		}
	}
	int rx = sceneRandomInt(s, site, r.x, r.x + r.w);
	int ry = sceneRandomInt(s, site, r.y, r.y + r.h);
	Vec3 pos = { (float)rx, v->obj.pos.y + 0.1f, (float)ry - 0.1f };
	return sceneSpawnByPath(s, sceneSelectRandomizedFX(s, list), pos);
}

static bool sfkCountsNP(const Player* p) { return p->superFlyingKickHitCount <= gSettings.maxHitsToGainNinjaPoints; }

static void sfkShake(Player* p, const float intensity[2], float duration)
{
	sceneCameraShake(S(p), intensity[0], intensity[1], duration);
}

// The victim checks the catching kicks share (Character's view of the enemy).
static bool sfkCanCatch(const Enemy* e)
{
	const Character* v = &e->c;
	return v->cls->canKnockdown && charIsOnGround(v) && !enemyIsInStateKO(e) && !charIsCurrentlyArmored(v);
}

static void sfkReleaseVictim(Enemy* e)
{
	if (e) {
		enemyResetKnockdownHit(e);
		e->c.canBeHurt = true;
	}
}

// Michelangelo.OnSuperFlyingKickImpact: he climbs up the enemy, carrying it along.
static void mikeImpact(Player* p, Enemy* e)
{
	const LvlPlayerFields* f = p->pf;
	p->sfkVictim = e;
	p->sfkVictimHitTimer = f->superFlyingKickHitDelay;
	enemyPauseKnockdownHit(e);
	e->c.canBeHurt = false;
	float h = (float)hValue(p);
	e->c.obj.pos = (Vec3){ p->c.obj.pos.x + f->superFlyingKickEnemyOffset[0] * h, p->c.obj.pos.y + 0.1f,
	                       p->c.obj.pos.z + f->superFlyingKickEnemyOffset[1] };
	p->c.speed = (Vec3){ f->superFlyingKickClimbHorizontalSpeed * h, 0, f->superFlyingKickClimbVerticalSpeed };
	p->c.maxSpeed = p->c.speed;
	p->c.accel = (Vec3){ 0, 0, 0 };
	e->c.speed = (Vec3){ p->c.speed.x * 0.25f, p->c.speed.y * 0.25f, p->c.speed.z * 0.25f };
	e->c.maxSpeed = (Vec3){ p->c.maxSpeed.x * 0.25f, p->c.maxSpeed.y * 0.25f, p->c.maxSpeed.z * 0.25f };
	e->c.accel = p->c.accel;
	p->superFlyingKickHasHit = true;
	p->superFlyingKickHitCount++;
}

// April.OnSuperFlyingKickImpact: she lands a combo on the enemy where it stands.
static void aprilImpact(Player* p, Enemy* e)
{
	p->sfkVictim = e;
	if (p->c.currentAttackDamage.valid)
		p->c.currentAttackDamage.damageType = DAMAGE_NORMAL;
	e->c.canBeHurt = false;
	p->c.speed = p->c.maxSpeed = p->c.accel = (Vec3){ 0, 0, 0 };
	p->c.obj.pos = (Vec3){ p->c.obj.pos.x, e->c.obj.pos.y + 0.1f, e->c.obj.pos.z };
	playAnimation(p, "SpecialflyingkickCombo", false, 1);
	p->superFlyingKickHasHit = true;
	p->superFlyingKickHitCount++;
}

// Raphael.OnSuperFlyingKickImpact: a Foot soldier is pulled in to be thrown; anything else, bounced off.
static void raphImpact(Player* p, Enemy* e)
{
	p->sfkVictim = NULL;
	if (isFootBasic(e) && e->c.cls->canBeGrabbed) {
		p->sfkVictim = e;
		p->sfkVictimRepositionTimer = p->pf->superFlyingKickRepositionDuration;
		p->sfkVictimRepositionStart = e->c.obj.pos;
		p->sfkVictimBounceCount = 0;
		p->sfkVictimHurtTimer = 0;
	} else if (p->c.currentAttack) {
		p->sfkVictim = e;
		p->sfkVictimRepositionTimer = 0;
		p->sfkVictimBounceCount = 0;
		p->sfkVictimHurtTimer = p->c.currentAttack->hurtDuration;
		e->c.obj.pos.y = p->c.obj.pos.y;
		// A boss takes the hit's share for its bounce: the rest healed back, dealt over the bounces
		int bounces = p->pf->superFlyingKickRollBounceCount;
		if (enemyIsBoss(e) && bounces > 1 && p->c.currentAttackDamage.valid) {
			int num = (int)charGetDamage(&p->c.currentAttackDamage, &e->c) / bounces;
			p->superFlyingKickHitDamageAccumulated += num;
			int heal = e->c.maxHP - num > 0 ? e->c.maxHP - num : 0;
			heal = heal < num * (bounces - 1) ? heal : num * (bounces - 1);
			int missing = e->c.maxHP - e->c.hp; // (DamageTaker.Heal)
			e->c.hp += heal > missing ? missing : heal;
		}
	}
	p->sfkVictimInFinisherFreeze = false;
	if (p->sfkVictim) {
		enemyPauseKnockdownHit(e);
		e->c.canBeHurt = false;
		e->c.canAutoScrollOverride = 0;
		charResetSpeed(&p->c);
		charResetSpeed(&e->c);
		enemyPlayAnimation(e, enemyHitstunAnim(e));
		charSetFlipped(&e->c, !p->c.obj.flipped);
		p->superFlyingKickRollHeight = p->c.obj.pos.z;
		p->superFlyingKickHasHit = true;
	}
}

// Donatello.OnSuperFlyingKickImpact: the enemy floats up, shaking, then takes his hits (see tickDonatelloVictims).
static void donImpact(Player* p, Enemy* e)
{
	const LvlPlayerFields* f = p->pf;
	if (p->sfkVictimCount < (int)(sizeof(p->sfkVictims) / sizeof(p->sfkVictims[0]))) {
		p->sfkVictims[p->sfkVictimCount].victim = e;
		p->sfkVictims[p->sfkVictimCount].timer = f->superFlyingKickEnemyFloatTime;
		p->sfkVictims[p->sfkVictimCount].isFloating = true;
		p->sfkVictims[p->sfkVictimCount].hitCount = f->superFlyingKickEnemyHitCount;
		p->sfkVictimCount++;
	}
	charStartShake(&e->c, f->superFlyingKickEnemyFloatTime, f->superFlyingKickEnemyShakeFrequency, f->superFlyingKickEnemyShakeAmplitude);
	charResetSpeed(&e->c);
	enemyPauseKnockdownHit(e);
	e->c.canBeHurt = false;
	if (e->c.obj.pos.z - p->c.obj.pos.z < f->superFlyingKickEnemyVerticalOffset)
		e->c.obj.pos.z = p->c.obj.pos.z + f->superFlyingKickEnemyVerticalOffset;
	p->superFlyingKickHasHit = true;
	p->superFlyingKickHitCount++;
}

static bool isDonatelloLike(const Player* p) { return isCharacter(p, "Donatello") || isCharacter(p, "Usagi"); }

// Each character's OnAttackOutcome additions (after Player's).
static void superFlyingKickOnAttackOutcome(Player* p, const AttackResult* r)
{
	if (!r || !r->valid || !isEnemyObject(r->victim))
		return;
	Enemy* e = (Enemy*)r->victim;
	bool landed = attackResultDidDamage(r) || r->result == RESULT_BLOCKED;
	bool inKick = p->c.state == PLAYER_STATE_SUPER_FLYING_KICK;
	if (isCharacter(p, "Michelangelo")) {
		if (landed && inKick && !p->sfkVictim && e->c.cls->canBeGrabbed && sfkCanCatch(e))
			mikeImpact(p, e);
	} else if (isCharacter(p, "April")) {
		if (!landed)
			return;
		if (inKick && !p->sfkVictim && e->c.cls->canBeGrabbed && sfkCanCatch(e))
			aprilImpact(p, e);
		else if (r->result != RESULT_KNOCKDOWN && charIsDead(&e->c) && !enemyIsInStateKnockdown(e) && e->c.cls->canKnockdown)
			enemyForceKnockdown(e, S(p)); // (any of her attacks)
	} else if (isCharacter(p, "Raphael")) {
		if (landed && inKick && !p->sfkVictim && sfkCanCatch(e) && enemyIsInStateKnockdown(e))
			raphImpact(p, e);
	} else if (isDonatelloLike(p)) {
		bool already = false;
		for (int i = 0; i < p->sfkVictimCount; i++)
			already |= p->sfkVictims[i].victim == e;
		if (landed && inKick && !already && e->c.cls->canBeGrabbed && sfkCanCatch(e))
			donImpact(p, e);
	}
}

// Each character's AnimationMessageReceived additions (after Player's).
static void superFlyingKickOnAnimationEvent(Player* p, const char* event)
{
	const LvlPlayerFields* f = p->pf;
	Enemy* v = p->sfkVictim;
	float h = (float)hValue(p);
	if (isCharacter(p, "Michelangelo") && !strcmp(event, "KickImpact") && v) {
		charResetSpeed(&p->c);
		v->c.obj.pos = (Vec3){ p->c.obj.pos.x + f->superFlyingKickEnemyOffset[0] * h, p->c.obj.pos.y,
		                       p->c.obj.pos.z + f->superFlyingKickEnemyOffset[1] };
		charStartFreeze(&p->c, f->superFlyingKickFinisherFreezeDuration, false);
		charStartFreeze(&v->c, f->superFlyingKickFinisherFreezeDuration, false);
		p->superFlyingKickHitCount++;
		enemyFakeHit(v, p, sfkCountsNP(p));
		sfkShake(p, f->superFlyingKickFinisherShakeIntensity, f->superFlyingKickFinisherShakeDuration);
		sfkSpark(p, "Michelangelo.AnimationMessageReceived", v, &gSettings.particleHitHeavyVFXPath, 0);
		sfkReleaseVictim(v);
		p->sfkVictim = NULL;
	} else if (isCharacter(p, "April") && v) {
		const char* site = "April.AnimationMessageReceived";
		if (!strcmp(event, "BigImpact")) {
			charResetSpeed(&p->c);
			charStartFreeze(&p->c, f->superFlyingKickFinisherFreezeDuration, false);
			if (!enemyIsInStateKO(v)) {
				charStartFreeze(&v->c, f->superFlyingKickFinisherFreezeDuration, false);
				enemyForceKnockdown(v, S(p));
				v->c.canBeHurt = true;
			}
			sfkShake(p, f->superFlyingKickFinisherShakeIntensity, f->superFlyingKickFinisherShakeDuration);
			sfkSpark(p, site, v, &gSettings.particleHitHeavyVFXPath, 0);
			p->sfkVictim = NULL;
		} else if (!strcmp(event, "DizzyImpact")) {
			charResetSpeed(&p->c);
			charStartFreeze(&p->c, f->superFlyingKickFinisherFreezeDuration, false);
			charStartFreeze(&v->c, f->superFlyingKickFinisherFreezeDuration, false);
			sfkShake(p, f->superFlyingKickFinisherShakeIntensity, f->superFlyingKickFinisherShakeDuration);
			sfkSpark(p, site, v, &gSettings.particleHitHeavyVFXPath, 0);
			p->c.speed = (Vec3){ f->superFlyingKickDizzyImpactImpulse.speed * h, 0, p->c.speed.z };
			p->c.maxSpeed = (Vec3){ 0, 0, 1.0f * charGravityMax(&p->c) };
			p->c.accel = (Vec3){ f->superFlyingKickDizzyImpactImpulse.deceleration, 0, charGravityAccel(&p->c) };
			v->c.speed = p->c.speed;
			v->c.maxSpeed = p->c.maxSpeed;
			v->c.accel = p->c.accel;
			p->superFlyingKickHitCount++;
			enemyFakeDizzy(v, p, 1.5f, sfkCountsNP(p));
		} else if (!strcmp(event, "Impact")) {
			sfkSpark(p, site, v, &gSettings.particleHitLightVFXPath, 0);
			sfkShake(p, f->superFlyingKickSmallHitShakeIntensity, f->superFlyingKickSmallHitShakeDuration);
			charStartFreeze(&p->c, p->c.currentAttack->freezeDuration, false);
			charStartFreeze(&v->c, p->c.currentAttack->freezeDuration, false);
			float sx = 1.0f * f->superFlyingKickComboMovementSpeed * h;
			p->c.speed = (Vec3){ sx, 0, 0 };
			p->c.maxSpeed = (Vec3){ p->c.speed.x, p->c.speed.y, charGravityMax(&p->c) };
			p->c.accel = (Vec3){ 0, 0, 1.0f * charGravityAccel(&p->c) };
			v->c.speed = p->c.speed;
			v->c.maxSpeed = p->c.maxSpeed;
			v->c.accel = p->c.accel;
			p->superFlyingKickHitCount++;
			enemyFakeHurt(v, p, 0.66f, sfkCountsNP(p));
		}
	}
}

// Donatello.Tick (before the rest of his tick): his victims stop floating, then take a hit every while.
static void tickDonatelloVictims(Player* p, float dt)
{
	if (!isDonatelloLike(p))
		return;
	const LvlPlayerFields* f = p->pf;
	for (int i = 0; i < p->sfkVictimCount; i++) {
		if (!p->sfkVictims[i].victim || !enemyIsInStateKnockdown(p->sfkVictims[i].victim)) {
			memmove(&p->sfkVictims[i], &p->sfkVictims[i + 1], (size_t)(p->sfkVictimCount - i - 1) * sizeof(p->sfkVictims[0]));
			p->sfkVictimCount--;
			break;
		}
	}
	for (int j = 0; j < p->sfkVictimCount; j++) {
		p->sfkVictims[j].timer -= dt;
		if (!(p->sfkVictims[j].timer <= 0))
			continue;
		if (p->sfkVictims[j].isFloating) {
			p->sfkVictims[j].isFloating = false;
			continue;
		}
		Enemy* v = p->sfkVictims[j].victim;
		sfkSpark(p, "Donatello.Tick", v, &gSettings.particleHitLightVFXPath, 2);
		p->superFlyingKickHitCount++;
		enemyFakeHit(v, p, sfkCountsNP(p));
		p->sfkVictims[j].timer = f->superFlyingKickEnemyHitDelay;
		p->sfkVictims[j].hitCount--;
		if (p->sfkVictims[j].hitCount <= 0) {
			sfkReleaseVictim(v);
			memmove(&p->sfkVictims[j], &p->sfkVictims[j + 1], (size_t)(p->sfkVictimCount - j - 1) * sizeof(p->sfkVictims[0]));
			p->sfkVictimCount--;
			break;
		}
	}
}

// The constructor the catching kicks share.
static void sfkStart(Ctx* c, bool stickFirst)
{
	Player* p = c->p;
	superFlyingKickFace(c, stickFirst);
	setupCheckHeavyAttack(c);
	setAttackSlot(p, TCHR_ATTACK_SUPER_FLYING_KICK);
	charResetSpeed(&p->c);
	p->specialActivationCanHoldFrame = true;
	playAnimation(p, "SpecialflyingkickStartup", false, 1);
	startSpecialActivation(p);
	p->trailActive = true;
}

// The homing dash out of the startup.
static void sfkLaunch(Player* p)
{
	float speed = p->pf->superFlyingKickImpulse.speed, dec = p->pf->superFlyingKickImpulse.deceleration;
	Vec3 v = startAttackAndAim(p, HOMING_SUPER, speed, false);
	p->c.speed = (Vec3){ v.x * speed, v.y * speed, v.z * speed };
	p->c.maxSpeed = (Vec3){ 0, 0, 0 };
	p->c.accel = (Vec3){ 1.0f * dec, 1.0f * dec, 1.0f * dec };
}

// The landing these end with (after the catch, or having missed: the roll's VFX).
static void sfkLanding(Player* p)
{
	playAnimation(p, "SpecialflyingkickLanding", false, 1);
	p->c.attackState = ATTACK_RECOVERY;
	spawnEnvFX(p, "DustJumpLanding", 0.1f, p->c.obj.flipped);
	if (!p->superFlyingKickHasHit)
		playVFXAnimationFor(p, "SpecialflyingkickRoll", false, 1);
}

// State 55 for Michelangelo: catch an enemy, climb it with quick hits, kick it off from the top.
static void stateSuperFlyingKickMichelangelo(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const LvlPlayerFields* f = p->pf;
	switch (step) {
	case STEP_CONSTRUCTOR:
		sfkStart(c, false);
		p->sfkVictim = NULL;
		p->superFlyingKickHasHit = false;
		p->superFlyingKickStartingZ = p->c.obj.pos.z;
		p->superFlyingKickHitCount = 0;
		break;
	case STEP_TICK: {
		p->timeInAir += dt;
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		bool finished = false;
		if (p->c.attackState != ATTACK_NONE) {
			finished = (p->c.attackState == ATTACK_RECOVERY && p->superFlyingKickHasHit) || updateAttack(p, dt, HOMING_NORMAL);
			if (finished && p->c.attackState != ATTACK_RECOVERY && p->superFlyingKickHasHit) {
				p->c.attackState = ATTACK_DELIVERY;
				finished = false;
			}
			if (superFlyingKickAttackChecks(c, dt))
				break;
		}
		if (p->c.anim.finished && animIs(p, "SpecialflyingkickStartup"))
			sfkLaunch(p);
		if (p->sfkVictim && p->sfkVictimHitTimer > 0) {
			p->sfkVictimHitTimer -= dt;
			if (p->sfkVictimHitTimer <= 0) {
				Enemy* v = p->sfkVictim;
				float h = (float)hValue(p);
				v->c.obj.pos = (Vec3){ p->c.obj.pos.x + f->superFlyingKickEnemyOffset[0] * h, p->c.obj.pos.y,
				                       p->c.obj.pos.z + f->superFlyingKickEnemyOffset[1] };
				if (p->c.obj.pos.z - p->superFlyingKickStartingZ >= f->superFlyingKickClimbHeight) {
					playAnimation(p, "SpecialflyingkickFinisherkick", false, 1);
				} else {
					sfkSpark(p, "Michelangelo.StateSuperFlyingKick", v, &gSettings.particleHitLightVFXPath, 0);
					sfkShake(p, f->superFlyingKickSmallHitShakeIntensity, f->superFlyingKickSmallHitShakeDuration);
					p->sfkVictimHitTimer = f->superFlyingKickHitDelay;
					charStartFreeze(&p->c, p->c.currentAttack->freezeDuration, false);
					charStartFreeze(&v->c, p->c.currentAttack->freezeDuration, false);
					p->superFlyingKickHitCount++;
					enemyFakeHit(v, p, sfkCountsNP(p));
				}
			}
		}
		if (p->c.anim.finished && animIs(p, "SpecialflyingkickFinisherkick")) {
			playAnimation(p, "SpecialflyingkickFall", false, 1);
			p->c.attackState = ATTACK_RECOVERY;
			p->c.maxSpeed.z = charGravityMax(&p->c);
			p->c.accel.z = charGravityAccel(&p->c);
		}
		if (finished && (isOnGround(p) || !p->superFlyingKickHasHit) && !animIs(p, "SpecialflyingkickLanding"))
			sfkLanding(p);
		if (p->c.anim.finished && animIs(p, "SpecialflyingkickLanding"))
			superFlyingKickEnd(c, moving);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		stopTrail(p);
		sfkReleaseVictim(p->sfkVictim);
		p->sfkVictim = NULL;
		break;
	}
}

// State 55 for April: a leap; caught, the enemy takes her combo (its animation's events do the hits).
static void stateSuperFlyingKickApril(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		sfkStart(c, true);
		p->sfkVictim = NULL;
		p->superFlyingKickHasHit = false;
		p->superFlyingKickHitCount = 0;
		p->isWaitingForCollisionUpdate = false;
		break;
	case STEP_TICK: {
		if (p->isWaitingForCollisionUpdate)
			p->isWaitingForCollisionUpdate = false;
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		bool finished = false;
		if (p->c.attackState != ATTACK_NONE) {
			finished = (p->c.attackState == ATTACK_RECOVERY && p->superFlyingKickHasHit) || updateAttack(p, dt, HOMING_NORMAL);
			if (finished && p->c.attackState != ATTACK_RECOVERY && p->superFlyingKickHasHit) {
				p->c.attackState = ATTACK_DELIVERY;
				finished = false;
			}
			if (superFlyingKickAttackChecks(c, dt))
				break;
		}
		if (p->c.anim.finished && animIs(p, "SpecialflyingkickStartup")) {
			float speed = p->pf->superFlyingKickImpulse.speed, dec = p->pf->superFlyingKickImpulse.deceleration;
			Vec3 v = startAttackAndAim(p, HOMING_SUPER, speed, false);
			p->c.speed = (Vec3){ v.x * speed, v.y * speed, p->pf->superFlyingKickStartupVerticalSpeed };
			p->c.maxSpeed = (Vec3){ 0, 0, 1.0f * charGravityMax(&p->c) };
			p->c.accel = (Vec3){ 1.0f * dec, 1.0f * dec, charGravityAccel(&p->c) };
			p->isWaitingForCollisionUpdate = true;
		}
		if (finished && isOnGround(p) && !p->isWaitingForCollisionUpdate && !p->superFlyingKickHasHit &&
		    !animIs(p, "SpecialflyingkickRecovery")) {
			playAnimation(p, "SpecialflyingkickRecovery", false, 1);
			p->c.attackState = ATTACK_RECOVERY;
			spawnEnvFX(p, "DustJumpLanding", 0.1f, p->c.obj.flipped);
		}
		if (p->c.anim.finished && (animIs(p, "SpecialflyingkickRecovery") || animIs(p, "SpecialflyingkickCombo")))
			superFlyingKickEnd(c, moving);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		stopTrail(p);
		sfkReleaseVictim(p->sfkVictim);
		p->sfkVictim = NULL;
		break;
	}
}

// Raphael.StateSuperFlyingKick's roll, kicking in again (SpecialflyingkickImpulse / Loop): the first time, or once
// its attack box meets the enemy's again, a bounce off it (a hit, then the finisher on the last: a boss takes its share
// of the hit each time); otherwise stopped short, the kick ends (true).
static bool raphBounce(Player* p, Enemy* v, const TchrCharacter* ch)
{
	Scene* s = S(p);
	const LvlPlayerFields* f = p->pf;
	Rect ab = charAttackBox(&p->c, 0), vb = charVulnBox(&v->c, 0, true);
	if (p->sfkVictimBounceCount == 0 || rectIntersects(ab, vb)) {
		bool first = p->sfkVictimBounceCount == 0;
		p->sfkVictimBounceCount++;
		bool last = p->sfkVictimBounceCount >= f->superFlyingKickRollBounceCount;
		if (!first) { // (a spark at a random point of the boxes' overlap)
			Rect range = rectIntersect(ab, vb);
			range.y = (int)v->c.obj.pos.y - range.y - range.h;
			int rx = sceneRandomInt(s, "Raphael.StateSuperFlyingKick", range.x, range.x + range.w);
			int ry = sceneRandomInt(s, "Raphael.StateSuperFlyingKick", range.y, range.y + range.h);
			Vec3 pos = { (float)rx, v->c.obj.pos.y + 0.1f, (float)ry - 0.1f };
			const char* path = last && charIsDead(&v->c) ? sceneSelectRandomizedFX(s, &gSettings.particleKOVFXPath)
			                                             : sceneSelectRandomizedFX(s, &gSettings.particleHitHeavyVFXPath);
			SceneObject* fx = sceneSpawnByPath(s, path, pos);
			if (fx)
				sceneSetObjectFlipped(fx, v->c.obj.flipped);
		}
		p->c.speed = (Vec3){ f->superFlyingKickRollBounceHorizontalImpulse.speed * (float)-hValue(p), 0,
		                     f->superFlyingKickRollBounceVerticalImpulse.speed };
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		p->c.accel = (Vec3){ f->superFlyingKickRollBounceHorizontalImpulse.deceleration, 0,
		                     f->superFlyingKickRollBounceVerticalImpulse.deceleration };
		const AttackStats* a = p->c.currentAttack;
		const DamageInfo* dmg = p->c.currentAttackDamage.valid ? &p->c.currentAttackDamage : NULL;
		if (last) {
			enemyPlayAnimation(v, enemyKnockdownAscendingAnim(v));
			v->c.customKnockdownHorizontal = f->superFlyingKickRollFinisherKnockdownHorizontalImpulse;
			v->c.customKnockdownVertical = f->superFlyingKickRollFinisherKnockdownVerticalImpulse;
			v->c.hasCustomKnockdownImpulses = true;
			enemyResetKnockdownHit(v);
			v->c.canBeHurt = true;
			v->c.canAutoScrollOverride = -1;
			charStartFreeze(&p->c, f->superFlyingKickRollFinisherFreezeDuration, false);
			charStartFreeze(&v->c, f->superFlyingKickRollFinisherFreezeDuration, false);
			p->superFlyingKickHitCount++;
			enemyFakeHit(v, p, sfkCountsNP(p));
			if (enemyIsBoss(v) && dmg) { // (the rest of the hit)
				int num = (int)charGetDamage(dmg, &v->c);
				if (num > p->superFlyingKickHitDamageAccumulated)
					enemyHurtDirect(v, num - p->superFlyingKickHitDamageAccumulated);
			}
			sfkShake(p, f->superFlyingKickRollFinisherShakeIntensity, f->superFlyingKickRollFinisherShakeDuration);
		} else if (!first) {
			enemyPlayAnimation(v, enemyHitstunAnim(v));
			p->sfkVictimHurtTimer = a->hurtDuration;
			charStartFreeze(&p->c, a->freezeDuration, false);
			charStartFreeze(&v->c, a->freezeDuration, false);
			p->superFlyingKickHitCount++;
			enemyFakeHit(v, p, sfkCountsNP(p));
			if (enemyIsBoss(v) && dmg) {
				int num2 = (int)charGetDamage(dmg, &v->c) / f->superFlyingKickRollBounceCount;
				p->superFlyingKickHitDamageAccumulated += num2;
				enemyHurtDirect(v, num2);
			}
			sceneCameraShake(s, a->cameraShakeIntensity[0], a->cameraShakeIntensity[1], a->cameraShakeDuration);
		}
		p->superFlyingRollWaitingForFreezeEnd = true;
	} else if (p->c.col.camera.x != 0 || fabsf(p->c.speed.x) < 5) {
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		enemyResetKnockdownHit(v);
		v->c.canBeHurt = true;
		v->c.canAutoScrollOverride = -1;
		return true;
	}
	return false;
}

// State 55 for Raphael: a Foot soldier caught is thrown down; anything else is bounced off a few times.
static void stateSuperFlyingKickRaphael(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const LvlPlayerFields* f = p->pf;
	const TchrCharacter* ch = p->chr;
	switch (step) {
	case STEP_CONSTRUCTOR:
		sfkStart(c, false);
		p->sfkVictim = NULL;
		p->superFlyingKickHasHit = false;
		p->superFlyingRollWaitingForFreezeEnd = false;
		p->superFlyingKickHitCount = 0;
		p->superFlyingKickHitDamageAccumulated = 0;
		break;
	case STEP_TICK: {
		p->timeInAir += dt;
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		bool finished = false;
		if (p->c.attackState != ATTACK_NONE) {
			finished = (p->c.attackState == ATTACK_RECOVERY && p->superFlyingKickHasHit) || updateAttack(p, dt, HOMING_NORMAL);
			if (finished && p->c.attackState != ATTACK_RECOVERY && p->superFlyingKickHasHit) {
				p->c.attackState = ATTACK_DELIVERY;
				finished = false;
			}
			if (superFlyingKickAttackChecks(c, dt))
				break;
		}
		if (p->c.anim.finished && animIs(p, "SpecialflyingkickStartup") && !p->sfkVictim) {
			sfkLaunch(p);
			spawnEnvFX(p, "Sprintdustfx", 0.1f, p->c.obj.flipped);
		}
		Enemy* v = p->sfkVictim;
		if (v) {
			if (isFootBasic(v) && p->sfkVictimRepositionTimer > 0 && !charIsFrozen(&v->c) && !charIsFrozen(&p->c)) {
				if (!charAnimIs(&v->c, "SpecialflyingkickThrownTransition")) {
					enemyPlayAnimation(v, "SpecialflyingkickThrownTransition");
					charSetFlipped(&v->c, !p->c.obj.flipped);
				}
				p->sfkVictimRepositionTimer -= dt;
				float k = 1.0f - p->sfkVictimRepositionTimer / f->superFlyingKickRepositionDuration;
				k = k < 0 ? 0 : k > 1 ? 1 : k;
				Vec3 a = p->sfkVictimRepositionStart, b = { p->c.obj.pos.x, p->c.obj.pos.y + 0.01f, p->c.obj.pos.z };
				v->c.obj.pos = (Vec3){ a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k }; // Vector3.Lerp
				if (p->sfkVictimRepositionTimer <= 0) {
					enemyPlayAnimation(v, "SpecialflyingkickThrown");
					playAnimation(p, "SpecialflyingkickThrow", false, 1);
				}
			} else if (enemyIsBoss(v) && !enemyIsInStateKnockdown(v) && !v->c.canBeHurt) {
				// (a boss out of its knockdown: let go)
				v->c.canBeHurt = true;
				v->c.canAutoScrollOverride = -1;
				finished = true;
			} else if (!isFootBasic(v) && !charIsFrozen(&v->c) && !charIsFrozen(&p->c)) {
				if (p->superFlyingRollWaitingForFreezeEnd && (animIs(p, "SpecialflyingkickImpulse") || animIs(p, "SpecialflyingkickLoop"))) {
					playAnimation(p, "SpecialflyingkickRoll", false, 1);
					p->superFlyingRollWaitingForFreezeEnd = false;
				} else if (animIs(p, "SpecialflyingkickRoll")) {
					if (p->sfkVictimBounceCount < f->superFlyingKickRollBounceCount) {
						if (p->c.speed.x == 0 && p->c.obj.pos.z <= p->superFlyingKickRollHeight) {
							playAnimation(p, "SpecialflyingkickStartup", false, 1);
							float speed = p->pf->superFlyingKickImpulse.speed;
							p->c.hasAttackLoopTimer = true;
							p->c.attackLoopTimer = p->c.currentAttack->homingLength / speed;
							p->c.speed = (Vec3){ 1.0f * speed * (float)hValue(p), 0, 0 };
							p->c.maxSpeed = (Vec3){ 0, 0, 0 };
							p->c.accel = (Vec3){ 1.0f * p->pf->superFlyingKickImpulse.deceleration, 0, 0 };
							spawnEnvFX(p, "Sprintdustfx", 0.1f, p->c.obj.flipped);
						}
					} else if (isOnGround(p)) {
						finished = true;
					}
				} else if (p->c.anim.finished && animIs(p, "SpecialflyingkickStartup")) {
					playAnimation(p, "SpecialflyingkickImpulse", false, 1);
				} else if (p->c.anim.finished && animIs(p, "SpecialflyingkickImpulse")) {
					playAnimation(p, "SpecialflyingkickLoop", false, 1);
				} else if (animIs(p, "SpecialflyingkickImpulse") || animIs(p, "SpecialflyingkickLoop")) {
					if (raphBounce(p, v, ch))
						finished = true;
				}
				if (p->sfkVictimHurtTimer > 0) {
					p->sfkVictimHurtTimer -= dt;
					if (p->sfkVictimHurtTimer <= 0)
						enemyPlayAnimation(v, enemyIdleAnim(v));
				}
			}
		}
		if (p->c.anim.finished && animIs(p, "SpecialflyingkickThrow")) {
			if (!p->sfkVictim || (p->sfkVictimInFinisherFreeze && !charIsFrozen(&p->c))) {
				Enemy* e2 = p->sfkVictim;
				if (e2) {
					enemyPlayAnimation(e2, enemyKnockdownAscendingAnim(e2));
					float eh = (float)(e2->c.obj.flipped ? -1 : 1);
					e2->c.obj.pos.x += f->superFlyingKickFinisherEnemyOffset[0] * -eh;
					e2->c.obj.pos.y += 0;
					e2->c.obj.pos.z += f->superFlyingKickFinisherEnemyOffset[1];
				}
				finished = true;
			} else if (!p->sfkVictimInFinisherFreeze) {
				Enemy* v2 = p->sfkVictim;
				charStartFreeze(&p->c, f->superFlyingKickFinisherFreezeDuration, false);
				charStartFreeze(&v2->c, f->superFlyingKickFinisherFreezeDuration, false);
				p->superFlyingKickHitCount++;
				enemyFakeHit(v2, p, sfkCountsNP(p));
				sfkShake(p, f->superFlyingKickFinisherShakeIntensity, f->superFlyingKickFinisherShakeDuration);
				// The victim's first anchor (local), mirrored when the player faces right (InvertFacing(!IsFacingRight)).
				const TanmFrame* fr = &v2->c.anim.set->frames[animatorFrame(&v2->c.anim)];
				float ax = 0, ay = 0;
				if (fr->anchorCount > 0) {
					ax = v2->c.anim.set->anchors[fr->anchorFirst].x;
					ay = v2->c.anim.set->anchors[fr->anchorFirst].y;
				}
				if (!p->c.obj.flipped)
					ax = -ax;
				Vec3 pos = { v2->c.obj.pos.x + ax, v2->c.obj.pos.y - 0.1f + 0, v2->c.obj.pos.z - ay };
				SceneObject* fx = sceneSpawnByPath(S(p), sceneSelectRandomizedFX(S(p), &gSettings.particleHitHeavyVFXPath), pos);
				if (fx)
					sceneSetObjectFlipped(fx, p->c.obj.flipped);
				sfkReleaseVictim(v2);
				p->sfkVictimInFinisherFreeze = true;
			}
		}
		if (finished && !animIs(p, "SpecialflyingkickLanding")) {
			p->sfkVictim = NULL;
			sfkLanding(p);
		}
		if (p->c.anim.finished && animIs(p, "SpecialflyingkickLanding"))
			superFlyingKickEnd(c, moving);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		stopTrail(p);
		sfkReleaseVictim(p->sfkVictim);
		p->sfkVictim = NULL;
		break;
	}
	(void)ch;
}

// State 55 for Donatello (and Usagi, his subclass): a zipping dash; enemies caught float while he glides on.
static void stateSuperFlyingKickDonatello(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const LvlPlayerFields* f = p->pf;
	const TchrCharacter* ch = p->chr;
	const char* fxPath = isCharacter(p, "Usagi") ? "FX\\UsagiFX" : "FX\\DonatelloFX"; // SuperFlyingKickFXPath
	switch (step) {
	case STEP_CONSTRUCTOR:
		sfkStart(c, false);
		p->c.localTimer = 0;
		p->sfkDustFXTimer = 0;
		p->sfkDustFXRemaining = 0;
		p->superFlyingKickHasHit = false;
		p->superFlyingKickHitCount = 0;
		break;
	case STEP_TICK: {
		p->timeInAir += dt;
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		bool finished = false;
		int attackStateBefore = p->c.attackState;
		if (p->c.attackState != ATTACK_NONE) {
			if (p->c.attackState != ATTACK_RECOVERY || !p->superFlyingKickHasHit)
				finished = updateAttack(p, dt, HOMING_NORMAL);
			if (superFlyingKickAttackChecks(c, dt))
				break;
		}
		if (p->c.anim.finished && animIs(p, "SpecialflyingkickStartup")) {
			sfkLaunch(p);
			Vec3 pos = { p->c.obj.pos.x, p->c.obj.pos.y + 0.01f, p->c.obj.pos.z };
			FX* fx = fxSpawn(S(p), fxPath, pos);
			if (fx) {
				fxPlay(fx, "SpecialflyingkickvfxZip");
				fx->obj.flipped = p->c.obj.flipped;
			}
			p->c.localTimer = 0.07f;
			p->sfkDustFXTimer = 0;
			p->sfkDustFXRemaining = 5;
		}
		if (!charIsFrozen(&p->c)) {
			if (p->c.localTimer > 0) {
				p->c.localTimer -= dt;
				if (p->c.localTimer <= 0) {
					FX* fx = fxSpawn(S(p), fxPath, (Vec3){ p->c.obj.pos.x, p->c.obj.pos.y + 0.01f, p->c.obj.pos.z });
					if (fx) {
						fxPlay(fx, "SpecialflyingkickvfxSonicboom");
						fx->obj.flipped = p->c.obj.flipped;
					}
				}
			}
			if (p->sfkDustFXRemaining > 0) {
				p->sfkDustFXTimer -= dt;
				if (p->sfkDustFXTimer <= 0) {
					spawnEnvFX(p, "Sprintdustfx", 0.1f, p->c.obj.flipped);
					p->sfkDustFXTimer += 0.05f;
					p->sfkDustFXRemaining--;
				}
			}
		}
		bool noneFloating = true;
		if (p->superFlyingKickHasHit) {
			for (int i = 0; i < p->sfkVictimCount; i++)
				if (p->sfkVictims[i].isFloating)
					noneFloating = false;
			if (noneFloating && p->c.currentAttack && animIs(p, p->c.currentAttack->animLoop)) {
				attackStateBefore = ATTACK_NONE;
				p->superFlyingKickHasHit = false;
			}
		}
		const AttackStats* atk = p->c.currentAttack;
		if (attackStateBefore != ATTACK_RECOVERY && p->c.attackState == ATTACK_RECOVERY) {
			if (!noneFloating) {
				p->c.speed = (Vec3){ 1.0f * f->superFlyingKickFloatSpeed * (float)hValue(p), 0, 0 };
				p->c.maxSpeed = p->c.speed;
				p->c.accel = (Vec3){ ch->walkAcceleration[0], ch->walkAcceleration[0], 0 };
				if (atk)
					playAnimation(p, atk->animLoop, false, 1);
			} else {
				spawnEnvFX(p, "DustJumpLanding", 0.1f, p->c.speed.x < 0);
			}
		}
		if (atk && animIs(p, atk->animRecovery) && noneFloating) {
			p->c.accel = (Vec3){ ch->walkAcceleration[0], ch->walkAcceleration[0], charGravityAccel(&p->c) };
			p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		}
		if (finished && isOnGround(p))
			superFlyingKickEnd(c, moving);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		stopTrail(p);
		break;
	}
}


// ---- The shooting super flying kicks: Splinter's clones, Karai's lightning ----

// Character.ShootProjectileAttack for them: from the attack's projectile pool, kept in the list.
static void sfkShoot(Player* p, Vec3 pos, Vec3 dir)
{
	const AttackStats* a = p->c.currentAttack && p->c.currentAttack->projectileAttack >= 0
	                           ? attackAt(S(p)->attacks, p->c.currentAttack->projectileAttack) : NULL;
	if (!a)
		return;
	Projectile* pr = projectileSpawn(S(p), &p->c.obj, a, pos, dir);
	if (pr && p->sfkProjectileCount < (int)(sizeof(p->sfkProjectiles) / sizeof(p->sfkProjectiles[0])))
		p->sfkProjectiles[p->sfkProjectileCount++] = pr;
}

// Message 25 from one of the player's projectiles that did damage: Splinter (and Karai during her super flying
// kick) freezes with all its clones.
void playerOnProjectileHit(Player* p, Projectile* proj, const AttackResult* r)
{
	if (!attackResultDidDamage(r) || !proj->currentAttack)
		return;
	bool splinter = isCharacter(p, "Splinter");
	bool karaiSpecial = p->chr->kind == TCHR_KIND_KARAI && p->c.currentAttack && p->c.currentAttack == p->attackStats[TCHR_ATTACK_SPECIAL];
	bool karai = p->chr->kind == TCHR_KIND_KARAI && p->c.currentAttack && p->c.currentAttack == p->attackStats[TCHR_ATTACK_SUPER_FLYING_KICK];
	float d = proj->currentAttack->freezeDuration;
	if (karaiSpecial) {
		for (int i = 0; i < p->karaiSpecialProjectileCount; i++)
			charStartFreeze(&p->karaiSpecialProjectiles[i]->c, d, false);
		charStartFreeze(&p->c, d, false);
		return;
	}
	if (!splinter && !karai)
		return;
	for (int i = 0; i < p->sfkProjectileCount; i++)
		charStartFreeze(&p->sfkProjectiles[i]->c, d, false);
	charStartFreeze(&p->c, d, false);
}

// State 55 for Splinter: a pose, then clones dash out ahead of him, one after another.
static void stateSuperFlyingKickSplinter(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const LvlPlayerFields* f = p->pf;
	switch (step) {
	case STEP_CONSTRUCTOR:
		superFlyingKickFace(c, false);
		setupCheckHeavyAttack(c);
		setAttackSlot(p, TCHR_ATTACK_SUPER_FLYING_KICK);
		charResetSpeed(&p->c);
		startSpecialActivation(p);
		p->specialActivationCanHoldFrame = true;
		playAnimation(p, "SpecialFlyingKickStartup", false, 1);
		animatorSetAnim(&p->vfxLayer, animFind(p->vfxLayer.set, "SpecialFlyingKickFxStartup"));
		break;
	case STEP_TICK: {
		p->timeInAir += dt;
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		bool finished = false;
		if (p->c.attackState != ATTACK_NONE) {
			updateAttack(p, dt, HOMING_NORMAL);
			finished = p->c.anim.finished && animIs(p, "SpecialFlyingKickEnd");
			if (superFlyingKickAttackChecks(c, dt))
				break;
		}
		if (p->c.anim.finished) {
			if (animIs(p, "SpecialFlyingKickStartup")) {
				playerStartAttack(p, p->c.currentAttack, HOMING_SUPER, false);
				playAnimation(p, "SpecialFlyingKickEnd", false, 1);
				animatorSetAnim(&p->vfxLayer, animFind(p->vfxLayer.set, "SpecialFlyingKickFxEnd"));
				charStartFreeze(&p->c, 0.1f, false);
				p->trailActive = true;
			} else if (animIs(p, "SpecialFlyingKickEnd")) {
				p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
				p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
			}
		}
		if (animIs(p, "SpecialFlyingKickEnd") && p->c.attackState == ATTACK_ANTIC && !charIsFrozen(&p->c)) {
			p->c.attackState = ATTACK_DELIVERY;
			p->sfkShotCount = 0;
			p->c.localTimer = 0;
		}
		if (p->c.attackState == ATTACK_DELIVERY && !charIsFrozen(&p->c) && p->sfkShotCount < f->superFlyingKickCloneCount) {
			p->c.localTimer -= dt;
			if (p->c.localTimer <= 0) {
				// Splinter.SpawnSuperFlyingKickClone: a clone running his way, and a zip where he stands
				if (p->c.currentAttack && p->c.currentAttack->projectileAttack >= 0) {
					sfkShoot(p, charProjectileSpawnPosition(&p->c), (Vec3){ 1.0f * (float)hValue(p), 0, 0 });
					int k = sceneRandomInt(S(p), "Splinter.SpawnSuperFlyingKickClone", -2, 2);
					Vec3 pos = { p->c.obj.pos.x, p->c.obj.pos.y + 0.01f, (float)(16 + k * 4) };
					FX* fx = fxSpawn(S(p), "FX\\SplinterFX", pos);
					if (fx) {
						fxPlay(fx, "SpecialFlyingKickvfxZip");
						fx->obj.flipped = p->c.obj.flipped;
					}
				}
				p->c.localTimer = f->superFlyingKickCloneDelay;
				p->sfkShotCount++;
			}
		}
		if (finished && isOnGround(p))
			superFlyingKickEnd(c, moving);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		animatorStop(&p->vfxLayer);
		stopTrail(p);
		break;
	}
}

// State 55 for Karai: a leap (her animation's events start the activation and the jump); landing, lightning
// strikes ahead of her, further each time.
static void stateSuperFlyingKickKarai(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const LvlPlayerFields* f = p->pf;
	switch (step) {
	case STEP_CONSTRUCTOR:
		superFlyingKickFace(c, false);
		setupCheckHeavyAttack(c);
		setAttackSlot(p, TCHR_ATTACK_SUPER_FLYING_KICK);
		charResetSpeed(&p->c);
		p->specialActivationCanHoldFrame = true;
		playAnimation(p, p->c.currentAttack->anim, false, 1);
		p->sfkShotCount = 0x7fffffff; // (int.MaxValue until she lands)
		playerStartAttack(p, p->c.currentAttack, HOMING_SUPER, false);
		p->trailActive = true;
		break;
	case STEP_TICK: {
		if (!isOnGround(p))
			p->timeInAir += dt;
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		bool finished = false;
		if (p->c.attackState != ATTACK_NONE) {
			updateAttack(p, dt, HOMING_NORMAL);
			finished = p->c.anim.finished && animIs(p, "SpecialFlyingKickEnd");
			if (superFlyingKickAttackChecks(c, dt))
				break;
		}
		if (p->c.anim.finished) {
			finished = true;
			p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
			p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		}
		if (p->c.attackState == ATTACK_DELIVERY && !charIsFrozen(&p->c) && p->sfkShotCount < f->superFlyingKickProjectileCount) {
			p->c.localTimer -= dt;
			if (p->c.localTimer <= 0) {
				// Karai.SpawnSuperFlyingKickProjectile, at GetProjectileSpawnPosition: ahead of her (kept on screen)
				if (p->c.currentAttack && p->c.currentAttack->projectileAttack >= 0) {
					float x = p->c.obj.pos.x + (f->superFlyingKickProjectileSpacingInitial +
					                            f->superFlyingKickProjectileSpacing * (float)p->sfkShotCount) * (float)hValue(p);
					Rect z = sceneScreenZone(S(p));
					if (x > (float)(z.x + z.w) - 8.0f)
						x = (float)(z.x + z.w) - 8.0f;
					else if (x < (float)z.x + 8.0f)
						x = (float)z.x + 8.0f;
					sfkShoot(p, (Vec3){ x, p->c.obj.pos.y, p->c.obj.pos.z }, (Vec3){ 1.0f * (float)hValue(p), 0, 0 });
				}
				p->c.localTimer = f->superFlyingKickProjectileDelay;
				p->sfkShotCount++;
			}
		}
		if (finished && isOnGround(p))
			superFlyingKickEnd(c, moving);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		animatorStop(&p->vfxLayer);
		stopTrail(p);
		break;
	}
}


// ---- Each character's own super dive kick and special ----

// Usagi.StateSuperDiveKick: an attack in the air first, then the dive (at her own speed), the impact and landing.
static void stateSuperDiveKickUsagi(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->currentAttack = -1;
		p->c.currentAttack = p->usagiAirSuperDiveKick; // CurrentPlayerAttack = _superDiveKickAirAttack
		charResetSpeed(&p->c);
		p->trailActive = true;
		p->specialActivationCanHoldFrame = true;
		playerStartAttack(p, p->c.currentAttack, HOMING_NORMAL, true);
		startSpecialActivation(p);
		p->groundImpactVictimCount = 0;
		p->c.localTimer = 5;
		break;
	case STEP_TICK: {
		p->timeInAir += dt;
		p->c.localTimer -= dt;
		if (p->c.currentAttack && p->c.currentAttack == p->usagiAirSuperDiveKick) {
			if (updateAttack(p, dt, HOMING_NORMAL)) {
				stopAttack(p, false);
				p->groundImpactVictimCount = 0;
				setAttackSlot(p, TCHR_ATTACK_SUPER_DIVE_KICK);
				float sx = currentAttack(p)->displacement[0] * (float)hValue(p);
				p->c.speed = (Vec3){ sx, 0, p->pf->superDiveKickInitialVerticalSpeed };
				p->c.maxSpeed = (Vec3){ p->c.speed.x, p->c.speed.y, charGravityMax(&p->c) };
				p->c.accel.z = playerSuperDiveKickGravity(p);
				setupCheckHeavyAttack(c);
				startAttack(p, p->currentAttack);
			}
			break;
		}
		updateAttack(p, dt, HOMING_NORMAL);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (isOnGround(p) || p->c.localTimer <= 0) {
			if (p->c.attackState != ATTACK_RECOVERY) // (her own reach and freeze)
				doGroundImpact(p, p->pf->superDiveKickGroundImpactReach, p->pf->superDiveKickGroundImpactFreeze);
			p->c.attackState = ATTACK_RECOVERY;
			if (checkHeavyAttack(c, dt, false, false))
				superDiveKickLanded(p, 0);
			else if (!animIs(p, "SpecialdivekickRecovery") && !animIs(p, "FlyingguillotineRecovery"))
				superDiveKickLanded(p, 1);
			else if (!charIsFrozen(&p->c) && !doSprintCheck(c, moving))
				checkIdleInputs(c, dt, p->c.anim.finished);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, false);
		stopTrail(p);
		p->groundImpactVictimCount = 0;
		break;
	}
}

// Mondo.StateSuperDiveKick: the dive starts once the attack delivers (keeping a backflip's horizontal speed), its
// loop cut short on the ground; no impact, and it ends into a fall.
static void stateSuperDiveKickMondo(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		setAttackSlot(p, TCHR_ATTACK_SUPER_DIVE_KICK);
		p->mondoSuperDiveKickHasSpeedOverride = p->c.previousState == PLAYER_STATE_BACKFLIP;
		p->mondoSuperDiveKickSpeedOverride = p->c.speed.x;
		charResetSpeed(&p->c);
		p->trailActive = true;
		p->specialActivationCanHoldFrame = true;
		startAttack(p, p->currentAttack);
		p->c.hasAttackLoopTimer = true;
		p->c.attackLoopTimer = p->pf->superDiveKickLoopDuration;
		startSpecialActivation(p);
		p->c.localTimer = 5;
		break;
	case STEP_TICK: {
		p->timeInAir += dt;
		p->c.localTimer -= dt;
		if (onGround(p))
			p->c.attackLoopTimer = 0;
		int before = p->c.attackState;
		if (updateAttack(p, dt, HOMING_NORMAL)) {
			changeState(c, PLAYER_STATE_FALL);
		} else if (p->c.attackState == ATTACK_DELIVERY && before != ATTACK_DELIVERY) {
			float x = p->mondoSuperDiveKickHasSpeedOverride ? p->mondoSuperDiveKickSpeedOverride
			                                                : currentAttack(p)->displacement[0] * (float)hValue(p);
			p->c.speed = (Vec3){ x, 0, p->pf->superDiveKickInitialVerticalSpeed };
			p->c.maxSpeed = (Vec3){ p->c.speed.x, p->c.speed.y, charGravityMax(&p->c) };
			p->c.accel.z = playerSuperDiveKickGravity(p);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, false);
		stopTrail(p);
		break;
	}
}

// Karai.StateSuperDiveKick: a hop forward once the startup ends, then a straight dive (no gravity change, no
// impact); landing plays the recovery.
static void stateSuperDiveKickKarai(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		setAttackSlot(p, TCHR_ATTACK_SUPER_DIVE_KICK);
		float sx = currentAttack(p)->displacement[0] * (float)hValue(p);
		p->c.speed = (Vec3){ sx, 0, p->pf->superDiveKickInitialVerticalSpeed };
		p->c.maxSpeed = p->c.speed;
		p->trailActive = true;
		setupCheckHeavyAttack(c);
		p->specialActivationCanHoldFrame = true;
		startAttack(p, p->currentAttack);
		startSpecialActivation(p);
		p->c.localTimer = 5;
		break;
	}
	case STEP_TICK: {
		p->timeInAir += dt;
		if (p->c.anim.finished && animIs(p, "SpecialdivekickStartup")) {
			p->c.obj.pos.x += (float)(20 * hValue(p));
			p->c.obj.pos.z += 31.0f;
		}
		updateAttack(p, dt, HOMING_NORMAL);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		p->c.localTimer -= dt;
		if (isOnGround(p) || p->c.localTimer <= 0) {
			if (p->c.attackState != ATTACK_RECOVERY) {
				p->c.attackState = ATTACK_RECOVERY;
				playAnimation(p, p->c.currentAttack->animRecovery, false, 1);
			}
			if (!checkHeavyAttack(c, dt, false, false) && !charIsFrozen(&p->c) && !doSprintCheck(c, moving))
				checkIdleInputs(c, dt, p->c.anim.finished);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, isNextStateAnAttackState(p));
		stopTrail(p);
		break;
	}
}

// Mona.UpdateSuperDiveKickGroundMovement: on the ground she keeps sliding ahead, steerable.
static void updateSuperDiveKickGroundMovement(Ctx* c)
{
	Player* p = c->p;
	const LvlPlayerFields* f = p->pf;
	if (f->superDiveKickMoveSpeed <= 0)
		return;
	float ux = f->superDiveKickMoveSpeedOnlyOnInput ? 0.0f : 1.0f;
	p->c.maxSpeed = (Vec3){ ux * f->superDiveKickMoveSpeed * (float)hValue(p), 0, charGravityMax(&p->c) };
	p->c.accel = (Vec3){ f->superDiveKickMoveAcceleration, f->superDiveKickMoveAcceleration, charGravityAccel(&p->c) };
	Vec2 d = getDirection(c);
	if (!isZero(d))
		p->c.maxSpeed = (Vec3){ f->superDiveKickMoveSpeed * d.x, f->superDiveKickMoveSpeed * d.y, charGravityMax(&p->c) };
}

// Mona.StateSuperDiveKick (after Player's, which has no impact for her): a dive that turns into a slide on the
// ground for a while; its recovery ends like any attack.
static void stateSuperDiveKickMona(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	stateSuperDiveKick(c, step, dt);
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->c.hasAttackLoopTimer = true;
		p->c.attackLoopTimer = p->pf->superDiveKickLoopDuration;
		break;
	case STEP_TICK:
		if (!isOnGround(p) && p->c.attackState == ATTACK_DELIVERY && animIs(p, "SpecialdivekickLoop"))
			playAnimation(p, "SpecialdivekickDive", false, 1);
		if (isOnGround(p)) {
			if (animIs(p, "SpecialdivekickDive"))
				playAnimation(p, "SpecialdivekickLoop", false, 1);
			updateSuperDiveKickGroundMovement(c);
		}
		break;
	}
	if (p->c.attackState == ATTACK_RECOVERY)
		baseStateAttack(c, step, dt, false);
}

static void stateSuperDiveKickFor(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	if (isCharacter(p, "Usagi"))
		stateSuperDiveKickUsagi(c, step, dt);
	else if (isMondo(p))
		stateSuperDiveKickMondo(c, step, dt);
	else if (p->chr->kind == TCHR_KIND_KARAI)
		stateSuperDiveKickKarai(c, step, dt);
	else if (isCharacter(p, "Mona"))
		stateSuperDiveKickMona(c, step, dt);
	else
		stateSuperDiveKick(c, step, dt);
}

// Karai.StateSpecialAttack (after Player's): during the loop, lightning bolts every so often, both ways in turn;
// after the last, the recovery.
static void stateSpecialAttackKarai(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		int max = (int)(sizeof(p->karaiSpecialAnims) / sizeof(p->karaiSpecialAnims[0]));
		for (int i = 1; i <= 9 && p->karaiSpecialAnimCount < max; i++) // ResetSpecialAttackProjectileAvailableAnims
			p->karaiSpecialAnims[p->karaiSpecialAnimCount++] = i;
		p->c.hasAttackLoopTimer = false;
		p->c.localTimer = p->pf->specialAttackProjectileSpawnDelay;
		p->karaiSpecialProjectileCount = 0;
		break;
	}
	case STEP_TICK:
		if (p->c.stateChanged || !p->c.currentAttack || !animIs(p, p->c.currentAttack->animLoop))
			break;
		p->c.localTimer -= dt;
		if (p->c.localTimer <= 0) {
			// SpawnSpecialAttackProjectile
			if (p->c.currentAttack->projectileAttack >= 0)
				shootProjectileAttack(p, attackAt(S(p)->attacks, p->c.currentAttack->projectileAttack), 0);
			if (p->karaiSpecialProjectileCount >= p->pf->specialAttackProjectileSpawnCount)
				playAnimation(p, p->c.currentAttack->animRecovery, false, 1);
			p->c.localTimer += p->pf->specialAttackProjectileSpawnDelay;
		}
		break;
	}
}

// State 55: each character's own super flying kick (Player's throws: every playable character has one).
static void stateSuperFlyingKick(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	if (isCharacter(p, "Leo") || isCharacter(p, "Casey"))
		stateSuperFlyingKickDash(c, step, dt);
	else if (isCharacter(p, "Mona"))
		stateSuperFlyingKickMona(c, step, dt);
	else if (isMondo(p))
		stateSuperFlyingKickMondo(c, step, dt);
	else if (isCharacter(p, "Michelangelo"))
		stateSuperFlyingKickMichelangelo(c, step, dt);
	else if (isCharacter(p, "April"))
		stateSuperFlyingKickApril(c, step, dt);
	else if (isCharacter(p, "Raphael"))
		stateSuperFlyingKickRaphael(c, step, dt);
	else if (isDonatelloLike(p))
		stateSuperFlyingKickDonatello(c, step, dt);
	else if (isCharacter(p, "Splinter"))
		stateSuperFlyingKickSplinter(c, step, dt);
	else if (p->chr->kind == TCHR_KIND_KARAI)
		stateSuperFlyingKickKarai(c, step, dt);
}

static void stateFlyingGuillotine(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		setAttackSlot(p, TCHR_ATTACK_FLYING_GUILLOTINE);
		startAttack(p, p->currentAttack);
		float s = currentAttack(p)->displacement[0];
		Vec3 v = { 1.0f * hValue(p), 0.0f * hValue(p), 0.0f * hValue(p) };
		if (p->c.homingTarget[0]) { // (toward its homing target's depth: NormalizedOrZero, times 1 / its length)
			float dx = currentAttack(p)->homingLength * (float)hValue(p), dy = p->c.homingTarget[0]->obj.pos.y - p->c.obj.pos.y;
			float d2 = dx * dx + dy * dy;
			float inv = d2 != 0 ? 1.0f / (float)sqrt((double)d2) : 0;
			v = (Vec3){ dx * inv, dy * inv, 0 };
		}
		p->c.speed = (Vec3){ s * v.x, s * v.y, s * v.z };
		p->c.maxSpeed = (Vec3){ p->c.speed.x, p->c.speed.y, charGravityMax(&p->c) };
		p->c.accel = (Vec3){ 0, 0, playerFlyingGuillotineGravity(p) };
		setupCheckHeavyAttack(c);
		break;
	}
	case STEP_TICK: {
		p->timeInAir += dt;
		updateAttack(p, dt, HOMING_NORMAL);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (isOnGround(p) && animIs(p, "FlyingguillotineLoop")) {
			p->c.maxSpeed = (Vec3){ 0.0f, 0.0f, 1.0f * charGravityMax(&p->c) };
			p->c.accel = (Vec3){ curWalkAccel(p).x, curWalkAccel(p).y, charGravityAccel(&p->c) };
			playAnimation(p, "FlyingguillotineRecovery", false, 1);
			p->c.attackState = ATTACK_RECOVERY;
			if (p->c.vehicleType == VEHICLE_NONE)
				spawnEnvFX(p, "DustJumpLanding", -0.1f, p->c.obj.flipped);
		} else if (p->c.anim.finished && animIs(p, "FlyingguillotineRecovery") && !doSprintCheck(c, moving)) {
			selectMovementState(c, true);
		}
		if (!checkHeavyAttack(c, dt, false, false) && !checkSpecialAttack(c, false))
			checkRadicalMode(c, false);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, false);
		break;
	}
}

static void doSomersaultAttack(Player* p)
{
	startAttack(p, p->currentAttack);
	p->somersaultAttackCount++;
	p->somersaultLoopFinishedOnce = false;
	p->c.speed.z = fmaxf(p->c.speed.z, p->settings->somersaultGravityMaxSpeed);
	p->c.maxSpeed.z = p->settings->somersaultGravityMaxSpeed;
	p->c.accel.z = p->settings->somersaultGravityAcceleration;
}

static void stateSomersault(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		setAttackSlot(p, TCHR_ATTACK_SOMERSAULT);
		startAttack(p, p->currentAttack);
		p->somersaultAttackCount = 1;
		p->somersaultLoopFinishedOnce = false;
		float s = currentAttack(p)->displacement[0];
		Vec3 v = { 1.0f * hValue(p), 0.0f * hValue(p), 0.0f * hValue(p) };
		const Character* target = p->c.homingTarget[HOMING_NORMAL];
		if (target) { // (towards its homing target: the attack's homing length ahead, the target's Y off; Vector3.Normalize)
			v = (Vec3){ p->c.currentAttack->homingLength * (float)hValue(p), target->obj.pos.y - p->c.obj.pos.y, 0 };
			float inv = 1.0f / (float)sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
			v = (Vec3){ v.x * inv, v.y * inv, v.z * inv };
		}
		p->c.speed = (Vec3){ s * v.x, s * v.y, s * v.z };
		p->c.maxSpeed = (Vec3){ p->c.speed.x, p->c.speed.y, charGravityMax(&p->c) };
		p->c.accel = (Vec3){ 120, 120, p->settings->somersaultGravityAcceleration };
		setupCheckHeavyAttack(c);
		break;
	}
	case STEP_TICK: {
		p->timeInAir += dt;
		updateAttack(p, dt, HOMING_NORMAL);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (checkHeavyAttack(c, dt, false, false) || checkSpecialAttack(c, false) || checkRadicalMode(c, false))
			break;
		if (isOnGround(p) && !animIs(p, "SommersaultLanding")) {
			p->c.maxSpeed = (Vec3){ 0.0f, 0.0f, 1.0f * charGravityMax(&p->c) };
			p->c.accel = (Vec3){ curWalkAccel(p).x, curWalkAccel(p).y, charGravityAccel(&p->c) };
			playAnimation(p, "SommersaultLanding", false, 1);
			p->somersaultLoopFinishedOnce = false;
			p->c.attackState = ATTACK_RECOVERY;
			if (p->c.vehicleType == VEHICLE_NONE)
				spawnEnvFX(p, "DustJumpLanding", -0.1f, p->c.obj.flipped);
		} else if (p->c.anim.finished) {
			if (animIs(p, "SommersaultLanding")) {
				if (!doSprintCheck(c, moving))
					selectMovementState(c, true);
			} else if (animIs(p, currentAttack(p)->anim)) {
				p->c.currentAttackDamage.valid = false;
				playAnimation(p, "SommersaultLoop", false, 1);
				p->somersaultLoopFinishedOnce = false;
				p->c.maxSpeed.z = charGravityMax(&p->c);
				p->c.accel.z = charGravityAccel(&p->c);
			} else if (animIs(p, "SommersaultLoop")) {
				p->somersaultLoopFinishedOnce = true;
			}
		}
		if (!isOnGround(p) && !p->c.stateChanged &&
		    ((p->c.anim.finished && p->c.attackState == ATTACK_RECOVERY) || p->somersaultLoopFinishedOnce) &&
		    p->somersaultAttackCount < p->settings->somersaultAttackMax && shouldAttack(p))
			doSomersaultAttack(p);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, false);
		break;
	}
}

// Player.StateWhirlwindAttack: with the Whirlwind status effect, any move spins into PlayerWhirlwind, walking
// about (still facing where it started) with its dust around it until the effect wears off.
static void stateWhirlwindAttack(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		setAttackSlot(p, TCHR_ATTACK_WHIRLWIND);
		startAttack(p, p->currentAttack);
		p->c.hasAttackLoopTimer = false;
		Vec3 pos = p->c.obj.pos;
		FX* fx = fxSpawn(S(p), gSettings.whirlwindAttackBurstStartFX, (Vec3){ pos.x, pos.y + 0.01f, pos.z });
		if (fx) {
			fxPlay(fx, "WhirlwindDustBurstStart");
			fx->obj.flipped = p->c.obj.flipped;
			fxSetLink(fx, &p->c.obj);
		}
		p->c.localTimer = gSettings.whirlwindAttackFXDelay;
		p->lastMovementFlip = p->c.obj.flipped;
		handleMovement(c, false);
		p->trailActive = true; // (not in radical mode: the special trail colors)
		break;
	}
	case STEP_TICK: {
		p->c.localTimer -= dt;
		if (p->c.localTimer <= 0 && (!p->whirlwindFX || !p->whirlwindFX->obj.active)) {
			Vec3 pos = p->c.obj.pos;
			p->whirlwindFX = fxSpawn(S(p), gSettings.whirlwindAttackFX, (Vec3){ pos.x, pos.y + 0.01f, pos.z });
			if (p->whirlwindFX) {
				fxPlay(p->whirlwindFX, "WhirlwindDustLoop");
				p->whirlwindFX->obj.flipped = p->c.obj.flipped;
				fxSetLink(p->whirlwindFX, &p->c.obj);
			}
		}
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (!playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND)) {
			p->c.hasAttackLoopTimer = true;
			p->c.attackLoopTimer = 0;
			if (p->whirlwindFX && p->whirlwindFX->obj.active && !whirlwindFXIs(p, "WhirlwindDustEnd"))
				fxPlay(p->whirlwindFX, "WhirlwindDustEnd");
		}
		if (updateAttack(p, dt, HOMING_NORMAL)) {
			if (!doSprintCheck(c, moving))
				selectMovementState(c, true);
		} else {
			handleMovement(c, false);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		stopAttack(p, false);
		p->c.obj.flipped = p->lastMovementFlip;
		if (p->whirlwindFX && p->whirlwindFX->obj.active && !whirlwindFXIs(p, "WhirlwindDustEnd"))
			fxPlay(p->whirlwindFX, "WhirlwindDustEnd");
		stopTrail(p);
		break;
	}
}

static void stateSlidingKick(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	const TchrCharacter* ch = p->chr;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		p->c.homingTarget[0] = NULL;
		setAttackSlot(p, TCHR_ATTACK_SLIDING_KICK);
		startAttack(p, p->currentAttack);
		p->c.hasAttackLoopTimer = true;
		p->c.attackLoopTimer = ch->slidingKickLoopDuration;
		Vec3 v = { 1.0f * hValue(p), 0.0f * hValue(p), 0.0f * hValue(p) };
		if (p->c.homingTarget[0]) { // (its homing target: straight at it, level)
			Character* t = p->c.homingTarget[0];
			float dx = t->obj.pos.x - p->c.obj.pos.x, dy = t->obj.pos.y - p->c.obj.pos.y;
			if (dx != 0 || dy != 0) { // (NormalizedOrZero: Vector3.Normalize, by the length's inverse)
				float inv = 1.0f / (float)sqrt((double)(dx * dx + dy * dy));
				v = (Vec3){ dx * inv, dy * inv, 0 };
			} else {
				v = (Vec3){ 0, 0, 0 };
			}
		}
		float s = p->settings->slidingKickImpulse[0];
		p->c.speed = (Vec3){ v.x * s, v.y * s, v.z * s };
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		p->c.accel = (Vec3){ p->settings->slidingKickImpulse[1], p->settings->slidingKickImpulse[1], charGravityAccel(&p->c) };
		dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_START);
		setupCheckHeavyAttack(c);
		break;
	}
	case STEP_TICK: {
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		int attackStateBefore = p->c.attackState;
		bool finished = updateAttack(p, dt, HOMING_NORMAL);
		if (attackStateBefore != ATTACK_DELIVERY && p->c.attackState == ATTACK_DELIVERY) {
			if (p->c.vehicleType == VEHICLE_NONE)
				spawnEnvFX(p, "Slideattackdust", 0.1f, p->c.obj.flipped);
			scenePlaySound(S(p), p->pf->slidingKickSound);
		}
		if (!isOnGround(p)) {
			changeState(c, PLAYER_STATE_FALL);
			break;
		}
		if (checkHeavyAttack(c, dt, false, true) || checkSpecialAttack(c, true) || checkRadicalMode(c, true))
			break;
		if (p->c.attackState == ATTACK_RECOVERY) {
			if (!doSprintCheck(c, moving))
				checkIdleInputs(c, dt, false);
			if (p->c.stateChanged)
				break;
		}
		if (finished)
			selectMovementState(c, true);
		if (!p->c.stateChanged)
			dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_LOOP);
		break;
	}
	case STEP_POSTTICK:
		preventPitFalloff(c);
		break;
	case STEP_DESTRUCTOR:
		dashSparks(p, p->c.obj.flipped, VEHICLE_SPARK_END);
		stopAttack(p, false);
		break;
	}
}

// Mondo kicks off a wall: he stops, plays the wall animation, then jumps away from it.
static void stateWallJump(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->c.accel = p->c.speed = p->c.maxSpeed = (Vec3){ 0, 0, 0 };
		p->c.hasOverrideDecel = false;
		playAnimation(p, "JumpWall", false, 1);
		break;
	case STEP_TICK:
		if (p->c.anim.finished) {
			p->c.obj.flipped = !p->c.obj.flipped;
			bool flipped = p->c.obj.flipped;
			changeState(c, PLAYER_STATE_JUMP);
			p->c.obj.flipped = flipped;
			p->c.speed.x = p->chr->wallJumpHorizontalImpulse * (float)hValue(p);
			p->c.speed.z = p->chr->wallJumpVerticalImpulse;
			p->c.maxSpeed.x = p->c.speed.x;
			p->hasWallJumped = true;
			p->wallJumpMovementDelayTimer = p->chr->wallJumpMovementDelay;
		}
		break;
	}
}

static void stateWaitForGameLoad(Ctx* c, int step, float dt)
{
	(void)dt;
	if (step == STEP_CONSTRUCTOR)
		charSetBodyEnabled(&c->p->c, c->p->c.scene, false);
	else if (step == STEP_DESTRUCTOR)
		charSetBodyEnabled(&c->p->c, c->p->c.scene, true);
}

// ---- Grabs ----

static void clearActionBackBuffers(Player* p);

// Character.GetGrabVictim: an enemy on the ground in front within grab reach (scene order).
static Character* getGrabVictim(Player* p)
{
	if (!p->c.cls->canGrab || mutApplied(p)) // (CanCurrentlyGrab: not while mutated)
		return NULL;
	Scene* s = S(p);
	for (int i = 0; i < s->objectCount; i++) {
		if (sceneKindAt(s, i) != OBJ_ENEMY)
			continue;
		SceneObject* o = s->objects[i];
		Character* e = (Character*)o;
		if (o->active && charCanCurrentlyBeGrabbed(e) && !charIsDead(e) && o->visibleOnScreen && charOnGround(e) &&
		    (charIsFacing(&p->c, o) || fabsf(p->c.obj.pos.x - o->pos.x) < gSettings.grabFacingDistanceThreshold) &&
		    charIsGrabVictimInRange(&p->c, e))
			return e;
	}
	return NULL;
}

// StateWalk's grab trigger: walking into a grabbable enemy for a moment grabs it.
static bool checkGrabTrigger(Ctx* c, float dt)
{
	Player* p = c->p;
	Character* victim = getGrabVictim(p);
	if (victim != p->grabTriggerPotentialTarget) {
		p->grabTriggerPotentialTarget = victim;
		p->grabTriggerTimer = 0;
	}
	if (victim && !p->htp.disallowGrabbingEnemies &&
	    parisAngleBetween(victim->obj.pos.x - p->c.obj.pos.x, victim->obj.pos.y - p->c.obj.pos.y, p->c.maxSpeed.x,
	                      p->c.maxSpeed.y) < 0.7853982f) {
		p->grabTriggerTimer += dt;
		if (p->grabTriggerTimer > gSettings.grabTriggerDelay) {
			p->c.grabTarget = victim;
			changeState(c, PLAYER_STATE_GRAB);
			return true;
		}
	}
	return false;
}

static void startGrabRecovery(Player* p)
{
	p->grabRecoveryTimer = p->pf->grabRecovery;
	p->isInGrabRecovery = true;
}

static void stopGrabRecovery(Player* p)
{
	p->grabRecoveryTimer = 0;
	p->isInGrabRecovery = false;
}

// Player.CanCurrentlyBeGrabbed
static bool cvtCanCurrentlyBeGrabbed(const Character* ch)
{
	const Player* p = (const Player*)ch;
	if (!charBaseCanCurrentlyBeGrabbed(ch) || mutApplied(p) || p->isInGrabRecovery || playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND))
		return false;
	if (ch->state == PLAYER_STATE_TAUNT && playerHasStatusEffect(p, PLAYER_STATUS_TRICKSTER))
		return false;
	switch (ch->state) {
	case 22: case 30: case 33: case 34: case 35: case 36: case 41: case 42: case 43: case 44: case 45: case 46: case 47:
	case 48: case 49: case 50: case 59: case 65: case 75: case 76: case 77: case 87: case 88:
		return false;
	default:
		return !charIsDead(ch);
	}
}

// Player.StopGrab
static void cvtStopGrab(Character* ch, Scene* s, int reason)
{
	Player* p = (Player*)ch;
	if (ch->state != PLAYER_STATE_GRAB)
		return;
	if ((reason == STOP_GRAB_VICTIM_INTERRUPTED || reason == STOP_GRAB_SIMULTANEOUS_ARBITRATION) && ch->grabTarget) {
		p->grabAbortTarget = ch->grabTarget;
		Ctx c = ctxOf(p);
		changeState(&c, PLAYER_STATE_GRAB_ABORT);
	}
	charStopGrab(ch, s, reason);
}

// Player.OnAttackOutcome: blocked in the air, it drops straight down; a landed aerial hit stops the rise.
static void cvtOnAttackOutcome(Character* ch, Scene* s, const AttackResult* r)
{
	(void)s;
	Player* p = (Player*)ch;
	// (thrown by an enemy into another player: it bounces back off them)
	if (r->victim && r->victim->kind == OBJ_PLAYER && r->damage.valid && r->damage.attack && ch->thrownAttack &&
	    !strcmp(r->damage.attack->name, ch->thrownAttack->name)) { // (GetAttackID: the attack's ID)
		ch->speed.x = -ch->speed.x;
		ch->maxSpeed.x = -ch->maxSpeed.x;
	}
	if (r->result == RESULT_BLOCKED && !isOnGround(p)) {
		ch->speed.x = 0;
		ch->maxSpeed.x = 0;
	}
	if (ch->state == PLAYER_STATE_SUPER_DIVE_KICK && attackResultDidDamage(r) &&
	    p->groundImpactVictimCount < (int)(sizeof(p->groundImpactVictims) / sizeof(p->groundImpactVictims[0])))
		p->groundImpactVictims[p->groundImpactVictimCount++] = r->victim;
	if (ch->currentAttackDamage.valid && ch->currentAttackDamage.hasHit && isInAerialAttack(p))
		ch->speed.z = 0;
	// Mondo.OnAttackOutcome: his dive kick's hit, a jump next tick
	if (isMondo(p) && ch->currentAttackDamage.valid && ch->currentAttackDamage.hasHit && ch->state == PLAYER_STATE_DIVE_KICK)
		p->wantsToJumpAfterDiveKick = true;
	superFlyingKickOnAttackOutcome(p, r); // (each character's override, after Player's)
}

// Player.StopGrabReaction: let go of (the grab reaction state isn't ported yet), the player can't be grabbed
// again for a moment.
static void cvtStopGrabReaction(Character* ch, Scene* s, int reason)
{
	Player* p = (Player*)ch;
	if (ch->state == PLAYER_STATE_GRAB_REACTION) {
		charStopGrabReaction(ch, s, reason);
		if (reason == STOP_GRAB_ATTACKER_INTERRUPTED || reason == STOP_GRAB_ATTACKER_DISAPPEARED) {
			Ctx c = ctxOf(p);
			changeState(&c, PLAYER_STATE_IDLE);
		}
	}
	startGrabRecovery(p);
}

// Player.StartGrabReaction: held by an enemy (message 39, PlayerGrabbed: the stage's challenges count it)
static void cvtStartGrabReaction(Character* ch, Scene* s, Character* attacker)
{
	if (((Player*)ch)->htp.invincibility)
		return;
	charStartGrabReaction(ch, s, attacker);
	challengesPlayerGrabbed(s);
	Ctx c = ctxOf((Player*)ch);
	changeState(&c, PLAYER_STATE_GRAB_REACTION);
}

static void stateGrabReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(ch);
		playAnimation(p, "Held", false, 1);
		p->showGrabReactionHUD = true;
		p->grabReactionDuration = ch->grabInstigator && ch->grabInstigator->obj.kind == OBJ_ENEMY
		                              ? ((const Enemy*)ch->grabInstigator)->data->e.grabDuration
		                              : 2.0f;
		ch->wasStateInterrupted = true;
		break;
	case STEP_TICK:
		charUpdateGrabReaction(ch, s, dt);
		if (!ch->grabInstigator || !ch->grabInstigator->obj.active) {
			charStopGrabReactionV(ch, s, STOP_GRAB_ATTACKER_DISAPPEARED);
		} else {
			p->grabReactionDuration -= dt;
			if (p->grabReactionDuration <= 0 || (p->in && (p->in->pressed & PLAYER_BUTTON_BACKFLIP)))
				changeState(c, PLAYER_STATE_ROLL);
			else if (shouldSpecialAttack(p, true)) {
				if (specialPorted(p, PLAYER_STATE_SPECIAL_ATTACK) && tryStartAttack(p, TCHR_ATTACK_SPECIAL))
					changeState(c, PLAYER_STATE_SPECIAL_ATTACK);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		if (ch->grabInstigator && ch->grabInstigator->obj.active)
			charStopGrabReactionV(ch, s, ch->nextState == 51 ? STOP_GRAB_VICTIM_NORMAL_REACTION : STOP_GRAB_VICTIM_INTERRUPTED);
		p->showGrabReactionHUD = false;
		break;
	}
}

bool gGrabEscapeMash = true;
bool gAutoBackAttack = false;          // (SettingsSaveGame.StaticAutoBackAttack: DefaultAutoBackAttack)
int  gSprintOnAnalogFlickOverride = -1; // (StaticSprintOnAnalogFlick from the options; -1: the settings' default)

// (SettingsSaveGame.StaticSprintOnAnalogFlick)
static bool sprintOnAnalogFlick(const Player* p)
{
	if (p->controls)
		return p->controls->sprintOnFlick != 0;
	return gSprintOnAnalogFlickOverride >= 0 ? gSprintOnAnalogFlickOverride != 0 : p->settings->sprintOnAnalogFlick != 0;
}

// (NonPlayerCharacter.CanBeTargeted, EnemySpawn's: active, shown, on screen, not KO'd or knocked down, not inactive)
static bool backKickTarget(const Enemy* e)
{
	const Character* c = &e->c;
	return c->obj.active && c->visible && c->obj.visibleOnScreen && !enemyIsInStateKO(e) && !enemyIsInStateKnockdown(e) &&
	       c->state != ENEMY_INACTIVE && !charIsDead(c);
}

// Player.ShouldDoBackKickAttack (the Automatic back attacks option): on the ground, unmutated, no enemy ahead within
// BackKickFrontDetectionLength (64) and BackKickFrontDetectionDepth (-16, 16) but one behind within the same
// (GameSettings' values, every level's)
static bool shouldDoBackKickAttack(Player* p)
{
	if (!autoBackAttack(p) || !onGround(p) || mutApplied(p))
		return false;
	const Scene* s = S(p);
	Vec3 P = p->c.obj.pos;
	bool flipped = p->c.obj.flipped;
	int fx = (int)(flipped ? P.x - 64.0f - 1.0f : P.x + 1.0f), bx = (int)(flipped ? P.x + 1.0f : P.x - 64.0f - 1.0f);
	int ry = (int)(P.y + -16.0f), rw = 64, rh = 32;
	for (int pass = 0; pass < 2; pass++) {
		int rx = pass == 0 ? fx : bx;
		for (int i = 0; i < s->objectCount; i++) {
			const SceneObject* o = s->objects[i];
			if (o->kind != OBJ_ENEMY || !backKickTarget((const Enemy*)o))
				continue;
			// (Rectangle.Contains of its Position2D: GameObject2d's X and Y, its height not in it)
			float x = o->pos.x, y = o->pos.y;
			if (x >= (float)rx && x < (float)(rx + rw) && y >= (float)ry && y < (float)(ry + rh))
				return pass == 1;
		}
	}
	return false;
}

// _buttonMashAnim.Play: the prompt over the player, Buttonmash (Buttonhold with the hold to escape option), from its start
void playerShowButtonMash(Player* p)
{
	p->buttonMashVisible = true;
	p->buttonMashHold = !grabEscapeMash(p);
	p->buttonMashSerial++;
}

// Player.IsInStateGrabReaction: held by something (a grab, a lasso, a whip, a bite...) or frozen, burnt, shocked
static bool isInStateGrabReaction(const Character* ch)
{
	int st = ch->state;
	return (st >= 40 && st <= 50) || (st >= 75 && st <= 77);
}

static bool cvtHurt(Character* ch, Scene* s, const DamageInfo* d);

static void startSpecialGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions,
                             uint8_t state);

void playerStartLassoGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions)
{
	startSpecialGrab(p, attacker, attack, delay, repetitions, PLAYER_STATE_LASSO_GRAB_REACTION);
}

void playerStartWhipGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions)
{
	startSpecialGrab(p, attacker, attack, delay, repetitions, PLAYER_STATE_WHIP_GRAB_REACTION);
}

static void startSpecialGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions,
                             uint8_t state)
{
	challengesPlayerGrabbed(S(p)); // (message 39)
	p->recurringDamage = damageInfoGenerate(attack, &((Character*)attacker)->obj);
	// (the hit a knockdown out of it starts from: new AttackResultEx(this, damage))
	p->c.pendingHit = (AttackResult){ .valid = true, .victim = &p->c.obj, .damage = p->recurringDamage, .result = RESULT_UNAFFECTED };
	p->c.grabInstigator = (Character*)attacker;
	p->recurringDamageDelay = delay;
	p->recurringDamageCount = repetitions;
	Ctx c = ctxOf(p);
	changeState(&c, state);
}

static void interruptSpecialGrab(Player* p, uint8_t state)
{
	if (p->c.state != state)
		return;
	p->c.wasStateInterrupted = false;
	Ctx c = ctxOf(p);
	selectMovementState(&c, true);
}

void playerInterruptLassoGrab(Player* p) { interruptSpecialGrab(p, PLAYER_STATE_LASSO_GRAB_REACTION); }

void playerStartGrabRecovery(Player* p) { startGrabRecovery(p); }

bool playerCanCurrentlyBeSmallBiteGrabbed(const Player* p)
{
	// (base.CanCurrentlyBeGrabbed: Character's, not Player's)
	return charBaseCanCurrentlyBeGrabbed(&p->c) && !mutApplied(p) && p->smallBiteGrabTimer <= 0 && p->c.state != PLAYER_STATE_ROLL;
}

void playerStartSmallBiteGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions,
                              bool immediateFromSpawn)
{
	charFaceObject(&p->c, &((Character*)attacker)->obj);
	p->smallBiteImmediateFromSpawn = immediateFromSpawn;
	startSpecialGrab(p, attacker, attack, delay, repetitions, PLAYER_STATE_SMALL_BITE_GRAB_REACTION);
}

void playerInterruptSmallBiteGrab(Player* p)
{
	if (p->c.state != PLAYER_STATE_SMALL_BITE_GRAB_REACTION)
		return;
	Ctx c = ctxOf(p);
	selectMovementState(&c, true);
}

void playerStartBigBiteGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions)
{
	startSpecialGrab(p, attacker, attack, delay, repetitions, PLAYER_STATE_BIG_BITE_GRAB_REACTION);
	scenePlaySound(S(p), p->pf->infoBittenSound);
}

void playerStartPizzaMonsterBiteGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, float delay, int repetitions)
{
	startSpecialGrab(p, attacker, attack, delay, repetitions, PLAYER_STATE_PIZZA_MONSTER_BITE_GRAB_REACTION);
}

void playerInterruptPizzaMonsterBiteGrab(Player* p)
{
	if (p->c.state != PLAYER_STATE_PIZZA_MONSTER_BITE_GRAB_REACTION)
		return;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_JUMP);
}

void playerInterruptBigBiteGrab(Player* p)
{
	if (p->c.state != PLAYER_STATE_BIG_BITE_GRAB_REACTION)
		return;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_JUMP);
}

// Player.StartGrabReactionRecurringDamage
static void startRecurringDamage(Player* p, bool removeGravity)
{
	Character* ch = &p->c;
	if (removeGravity) {
		charResetSpeed(ch);
	} else {
		ch->accel = (Vec3){ 0, 0, charGravityAccel(ch) };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(ch) };
	}
	p->grabReactionDuration = isinf(p->recurringDamageDelay) ? INFINITY : p->recurringDamageDelay * (float)p->recurringDamageCount;
	p->grabReactionDurationMaxTimeRemoved = p->grabReactionDuration * (1.0f - gSettings.grabReactionMinimumLengthFactor);
	p->recurringDamageTimer = p->recurringDamageDelay;
	p->grabReactionDurationTimeRemoved = 0;
	p->grabReactionAlternateAnimTimer = 9999;
}

// Player.UpdateGrabReactionRecurringDamage: 0 none, 1 KO, 2 ended (out of it)
static int updateRecurringDamage(Ctx* c, float dt, bool doDamage)
{
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	if (doDamage) {
		p->recurringDamageTimer -= dt;
		if (p->recurringDamageTimer <= 0) {
			p->recurringDamageTimer += p->recurringDamageDelay;
			bool alive = !charIsDead(ch);
			if ((!p->recurringDamageHitsLimited || p->recurringDamageHitsBeforeCleared > 0) && p->recurringDamage.valid) {
				bool canBeHurt = ch->canBeHurt;
				ch->canBeHurt = true;
				cvtHurt(ch, s, &p->recurringDamage);
				ch->canBeHurt = canBeHurt;
				if (p->recurringDamageHitsLimited)
					p->recurringDamageHitsBeforeCleared--;
			}
			if (charIsDead(ch) && alive)
				return 1;
		}
	}
	p->grabReactionDuration -= dt;
	Character* gi = ch->grabInstigator;
	if (p->grabReactionDuration <= 0 || (!p->grabReactionFrozen && (!gi || charIsDead(gi) || !gi->obj.active))) // (IsKO: dead)
		return 2;
	if (!isinf(p->grabReactionDuration) &&
	    (pressed(c, PLAYER_BUTTON_ATTACK) || pressed(c, PLAYER_BUTTON_JUMP) || pressed(c, PLAYER_BUTTON_SPECIAL) ||
	     pressed(c, PLAYER_BUTTON_BACKFLIP))) {
		p->grabReactionAlternateAnimTimer = 0.5f;
		if (animIs(p, "GrabbedMauser")) {
			charPlayAnimation(gi, "GrabMash", true, 1);
			playAnimation(p, "GrabbedMauserMash", true, 1);
		} else if (animIs(p, "GrabbedMothermauserLoop")) {
			playAnimation(p, "GrabbedMothermauserMash", true, 1);
		} else if (animIs(p, "HeldLasso")) {
			playAnimation(p, "HeldLassoMash", true, 1);
		} else if (!animIs(p, "GrabbedMauserMash") && !animIs(p, "GrabbedMothermauserStart") &&
		           !animIs(p, "GrabbedMothermauserMash") && !animIs(p, "HeldLassoMash")) {
			charStartShake(ch, gSettings.grabReactionShakeDuration, gSettings.grabReactionShakeFrequency,
			               gSettings.grabReactionShakeAmplitude);
		}
		if (p->grabReactionDurationTimeRemoved < p->grabReactionDurationMaxTimeRemoved) {
			p->grabReactionDurationTimeRemoved += gSettings.grabReactionLengthReductionPerInput;
			p->grabReactionDuration -= gSettings.grabReactionLengthReductionPerInput;
		}
	}
	if (!grabEscapeMash(p) && !isinf(p->grabReactionDuration) && p->grabReactionAlternateAnimTimer < 9999 &&
	    (held(c, PLAYER_BUTTON_ATTACK) || held(c, PLAYER_BUTTON_JUMP) || held(c, PLAYER_BUTTON_SPECIAL) ||
	     held(c, PLAYER_BUTTON_BACKFLIP))) {
		p->grabReactionAlternateAnimTimer += dt;
		if (p->grabReactionDurationTimeRemoved < p->grabReactionDurationMaxTimeRemoved) {
			p->grabReactionDurationTimeRemoved += dt;
			p->grabReactionDuration -= dt;
		}
	}
	p->grabReactionAlternateAnimTimer -= dt;
	if (p->grabReactionAlternateAnimTimer <= 0) {
		if (animIs(p, "GrabbedMauserMash")) {
			charPlayAnimation(gi, "Grab", true, 1);
			playAnimation(p, "GrabbedMauser", true, 1);
		} else if (animIs(p, "GrabbedMothermauserMash")) {
			playAnimation(p, "GrabbedMothermauserLoop", true, 1);
		} else if (animIs(p, "HeldLassoMash")) {
			playAnimation(p, "HeldLasso", true, 1);
		}
	}
	return 0;
}

static void updateHowToPlayHurtReactionDelay(Player* p, float dt);
static bool shouldEscapeRoll(Player* p);
static bool shouldWakeUpRoll(Player* p);
static void startEscapeRoll(Ctx* c);
static void startWakeUpRoll(Ctx* c);

bool playerCanCurrentlyBeGrabbedForBigGrab(const Player* p)
{
	// (base.CanCurrentlyBeGrabbed: Character's, not Player's)
	return charBaseCanCurrentlyBeGrabbed(&p->c) && !mutApplied(p) && p->c.state != 22 && p->c.state != PLAYER_STATE_ROLL;
}

void playerStartRatKingGrab(Player* p, struct Enemy* attacker, const AttackStats* attack, int swingCount)
{
	p->ratKingSwingCount = swingCount;
	challengesPlayerGrabbed(S(p)); // (message 39; its recurring damage never ends by time)
	p->recurringDamage = damageInfoGenerate(attack, &((Character*)attacker)->obj);
	p->c.pendingHit = (AttackResult){ .valid = true, .victim = &p->c.obj, .damage = p->recurringDamage, .result = RESULT_UNAFFECTED };
	p->c.grabInstigator = (Character*)attacker;
	p->recurringDamageDelay = INFINITY;
	p->recurringDamageCount = 0x7FFFFFFF;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_RAT_KING_GRAB_REACTION);
	scenePlaySound(S(p), p->pf->infoSwangAroundSound);
}

void playerPreEndRatKingGrab(Player* p)
{
	p->c.wasStateInterrupted = false;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_RAT_KING_GRAB_REACTION_END);
}

void playerEndRatKingGrab(Player* p, const DamageInfo* dmg)
{
	p->damageOnLand = true;
	p->landDamage = charGetDamage(dmg, &p->c);
	// (its current hit: this one)
}

void playerStartMouserModel3Grab(Player* p, struct Enemy* attacker, const AttackStats* attack, int swingCount)
{
	p->ratKingSwingCount = swingCount; // (_ratKingSwingCount)
	challengesPlayerGrabbed(S(p)); // (message 39; its recurring damage never ends by time)
	p->recurringDamage = damageInfoGenerate(attack, &((Character*)attacker)->obj);
	p->c.pendingHit = (AttackResult){ .valid = true, .victim = &p->c.obj, .damage = p->recurringDamage, .result = RESULT_UNAFFECTED };
	p->c.grabInstigator = (Character*)attacker;
	p->recurringDamageDelay = INFINITY;
	p->recurringDamageCount = 0x7FFFFFFF;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_MOUSER_MODEL3_GRAB_REACTION);
	scenePlaySound(S(p), p->pf->infoSwangAroundSound);
}

void playerStartMouserModel3Swing(Player* p)
{
	Character* ch = &p->c;
	if (!ch->grabInstigator || ch->state != PLAYER_STATE_MOUSER_MODEL3_GRAB_REACTION)
		return;
	Vec3 g = ch->grabInstigator->obj.pos;
	ch->obj.pos = (Vec3){ g.x, g.y - 0.1f, g.z };
	playAnimation(p, "SwingingChargeGrabAntic", false, 1);
}

void playerInterruptMouserModel3Grab(Player* p)
{
	if (p->c.state != PLAYER_STATE_MOUSER_MODEL3_GRAB_REACTION)
		return;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_IDLE);
}

void playerPreEndMouserModel3Grab(Player* p)
{
	p->c.wasStateInterrupted = false;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_MOUSER_MODEL3_GRAB_REACTION_END);
}

void playerEndMouserModel3Grab(Player* p, const DamageInfo* dmg)
{
	p->damageOnLand = true;
	p->landDamage = charGetDamage(dmg, &p->c);
}

void playerStartSuperShredderGrab(Player* p, struct Enemy* attacker, const AttackStats* attack)
{
	challengesPlayerGrabbed(S(p)); // (message 39; its recurring damage never ends by time)
	p->recurringDamage = damageInfoGenerate(attack, &((Character*)attacker)->obj);
	p->c.pendingHit = (AttackResult){ .valid = true, .victim = &p->c.obj, .damage = p->recurringDamage, .result = RESULT_UNAFFECTED };
	p->c.grabInstigator = (Character*)attacker;
	p->recurringDamageDelay = INFINITY;
	p->recurringDamageCount = 0x7FFFFFFF;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_SUPER_SHREDDER_GRAB_REACTION);
	scenePlaySound(S(p), p->pf->infoSwangAroundSound);
}

void playerInterruptSuperShredderGrab(Player* p)
{
	if (p->c.state != PLAYER_STATE_SUPER_SHREDDER_GRAB_REACTION)
		return;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_IDLE);
}

void playerEndSuperShredderGrab(Player* p, const DamageInfo* dmg)
{
	p->damageOnLand = true;
	p->landDamage = charGetDamage(dmg, &p->c);
	if (p->c.state == PLAYER_STATE_FROZEN_REACTION) { // (_currentHitReceivedResult: the throw's, for the crystal)
		p->recurringDamage = *dmg;
		p->c.currentHit = (AttackResult){ .valid = true, .victim = &p->c.obj, .damage = *dmg, .result = RESULT_UNAFFECTED };
	}
}

void playerSetGrabReactionPosition(Player* p, Vec3 pos)
{
	if (!isInStateGrabReaction(&p->c))
		return;
	p->c.localTimer = 5;
	p->c.obj.pos = (Vec3){ pos.x, pos.y + 0.001f, pos.z };
}

void playerStartThrown(Player* p, Character* instigator, Vec3 startPosition, float dir, Impulse horizontal, Impulse vertical,
                       const float impulseFactors[2], Impulse depth, const DamageInfo* throwDamage)
{
	charStartThrown(&p->c, S(p), instigator, startPosition, dir, horizontal, vertical, impulseFactors, depth, throwDamage);
	Ctx c = ctxOf(p);
	extern bool enemyIsParadoxShredder(const SceneObject* o);
	if (instigator && enemyIsParadoxShredder(&instigator->obj)) { // (Player.StartThrown: his crystal)
		p->recurringDamageDelay = gSettings.frozenDamageDelay;
		p->recurringDamageCount = gSettings.frozenDamageParadoxShredderRepetitions;
		p->recurringDamageHitsLimited = true;
		p->recurringDamageHitsBeforeCleared = 1;
		p->frozenCanBeHurtFromOutside = true;
		p->frozenParadoxCrystal = true;
		changeState(&c, PLAYER_STATE_FROZEN_REACTION);
		return;
	}
	changeState(&c, PLAYER_STATE_THROWN);
}

// Where the MouserModel3's claw holds the player: at its arms' end and so far ahead
static Vec3 mouserModel3HoldPosition(const Character* g, float ahead)
{
	const struct Enemy* e = (const struct Enemy*)g;
	float h = g->obj.flipped ? -1.0f : 1.0f;
	return (Vec3){ g->obj.pos.x + enemyMouserModel3ArmsTileLength(e) + ahead * h, g->obj.pos.y - 0.1f, g->obj.pos.z };
}

// Player.StateMouserModel3GrabReaction: pulled in by the claw, then swung round (the grabber places it)
static void stateMouserModel3GrabReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	bool mm3 = ch->grabInstigator && ch->grabInstigator->obj.kind == OBJ_ENEMY &&
	           enemyIsMouserModel3((const struct Enemy*)ch->grabInstigator);
	switch (step) {
	case STEP_CONSTRUCTOR:
		startRecurringDamage(p, true);
		if (mm3) {
			charFaceObject(ch, &ch->grabInstigator->obj);
			playAnimation(p, "Grabbedm3", false, 1);
			ch->obj.pos = mouserModel3HoldPosition(ch->grabInstigator, 64);
			enemyMouserModel3OnGrabbedPlayer((struct Enemy*)ch->grabInstigator);
			charResetSpeed(ch);
		}
		charStartSyncedAnimSync(ch);
		ch->canBeHurt = false;
		p->specialGrabInstigator = ch->grabInstigator && ch->grabInstigator->obj.kind == OBJ_ENEMY ? (struct Enemy*)ch->grabInstigator : NULL;
		ch->wasStateInterrupted = true;
		ch->localTimer = 5;
		break;
	case STEP_TICK:
		charUpdateGrabReaction(ch, s, dt);
		if (animIs(p, "SwingingChargeGrabAntic"))
			charUpdateSyncedAnimSync(ch, ch->grabInstigator, dt);
		ch->localTimer -= dt;
		if (ch->localTimer <= 0) {
			selectMovementState(c, true);
			break;
		}
		if (updateRecurringDamage(c, 0, false) == 2) {
			selectMovementState(c, true);
			break;
		}
		if (animIs(p, "Grabbedm3") && mm3)
			ch->obj.pos = mouserModel3HoldPosition(ch->grabInstigator, 61);
		if (ch->anim.finished && animIs(p, "SwingingChargeGrabAntic")) {
			playAnimation(p, "SwingingChargeGrab", false, 1);
			Vec3 g = ch->grabInstigator->obj.pos;
			ch->obj.pos = (Vec3){ g.x, g.y + 0.001f, g.z };
		}
		break;
	case STEP_DESTRUCTOR:
		ch->canBeHurt = true;
		if (ch->wasStateInterrupted && p->specialGrabInstigator && p->specialGrabInstigator->c.obj.active)
			enemyOnSpecialGrabVictimInterrupt(p->specialGrabInstigator, s, p);
		p->specialGrabInstigator = NULL;
		ch->grabInstigator = NULL; // (EndGrabReactionRecurringDamage)
		p->recurringDamage.valid = false;
		p->recurringDamageHitsLimited = false;
		break;
	}
}

// Player.StateSuperShredderGrabReaction: held by the face in Super Shredder's hand (where he is), until he throws
static void stateSuperShredderGrabReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		startRecurringDamage(p, true);
		if (ch->grabInstigator) {
			extern bool enemyIsParadoxShredder(const SceneObject* o);
			charSetFlipped(ch, !ch->grabInstigator->obj.flipped);
			playAnimation(p, enemyIsParadoxShredder(&ch->grabInstigator->obj) ? "FacegrabbedCrystal" : "Facegrabbed", false, 1);
			Vec3 g = ch->grabInstigator->obj.pos;
			ch->obj.pos = (Vec3){ g.x, g.y - 0.001f, g.z };
			charResetSpeed(ch);
		}
		ch->canBeHurt = false;
		p->specialGrabInstigator = ch->grabInstigator && ch->grabInstigator->obj.kind == OBJ_ENEMY ? (struct Enemy*)ch->grabInstigator : NULL;
		ch->wasStateInterrupted = true;
		ch->localTimer = 5;
		break;
	case STEP_TICK:
		charUpdateGrabReaction(ch, s, dt);
		if (ch->grabInstigator) {
			Vec3 g = ch->grabInstigator->obj.pos;
			ch->obj.pos = (Vec3){ g.x, g.y - 0.001f, g.z };
		}
		ch->localTimer -= dt;
		if (ch->localTimer <= 0)
			selectMovementState(c, true);
		else if (updateRecurringDamage(c, 0, false) == 2)
			selectMovementState(c, true);
		break;
	case STEP_DESTRUCTOR:
		ch->canBeHurt = true;
		if (ch->wasStateInterrupted && p->specialGrabInstigator && p->specialGrabInstigator->c.obj.active)
			enemyOnSpecialGrabVictimInterrupt(p->specialGrabInstigator, s, p);
		p->specialGrabInstigator = NULL;
		if (ch->nextState != 75) {
			ch->grabInstigator = NULL; // (EndGrabReactionRecurringDamage)
			p->recurringDamage.valid = false;
			p->recurringDamageHitsLimited = false;
		}
		break;
	}
}

// Player.StateRatKingGrabReaction: in the Rat King's grip, swung round (it holds the player where it wants)
static void stateRatKingGrabReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		startRecurringDamage(p, true);
		// (its body isn't moved by its tick: the grabber places it)
		if (ch->grabInstigator) {
			charFaceObject(ch, &ch->grabInstigator->obj);
			playAnimation(p, "SwingingChargeGrabAntic", false, 1);
			ch->obj.pos = (Vec3){ ch->grabInstigator->obj.pos.x, ch->grabInstigator->obj.pos.y + 0.001f, ch->grabInstigator->obj.pos.z };
			charResetSpeed(ch);
		}
		ch->canBeHurt = false;
		p->specialGrabInstigator = ch->grabInstigator && ch->grabInstigator->obj.kind == OBJ_ENEMY ? (struct Enemy*)ch->grabInstigator : NULL;
		ch->wasStateInterrupted = true;
		ch->localTimer = (float)p->ratKingSwingCount;
		break;
	case STEP_TICK:
		charUpdateGrabReaction(ch, s, dt);
		ch->localTimer -= dt;
		if (ch->localTimer <= 0)
			selectMovementState(c, true);
		else if (updateRecurringDamage(c, 0, false) == 2)
			selectMovementState(c, true);
		else if (ch->anim.finished && animIs(p, "SwingingChargeGrabAntic"))
			playAnimation(p, "SwingingChargeGrab", false, 1);
		break;
	case STEP_DESTRUCTOR:
		ch->canBeHurt = true;
		if (ch->wasStateInterrupted && p->specialGrabInstigator && p->specialGrabInstigator->c.obj.active)
			enemyOnSpecialGrabVictimInterrupt(p->specialGrabInstigator, s, p);
		p->specialGrabInstigator = NULL;
		ch->grabInstigator = NULL; // (EndGrabReactionRecurringDamage)
		p->recurringDamage.valid = false;
		p->recurringDamageHitsLimited = false;
		break;
	}
}

// Player.StateRatKingGrabReactionEnd: swung out of its grip, waiting to be thrown
static void stateRatKingGrabReactionEnd(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		ch->canBeHurt = false;
		playAnimation(p, "SwingingChargeGrabEnd", false, 1);
		ch->obj.pos.y -= 0.1f;
		ch->localTimer = 5;
		break;
	case STEP_TICK:
		ch->localTimer -= dt;
		if (ch->localTimer <= 0)
			selectMovementState(c, true);
		break;
	case STEP_DESTRUCTOR:
		ch->canBeHurt = true;
		break;
	}
}

// Player.StateThrown: thrown by an enemy (the Rat King): its flight, hurt on landing, the bounce, then up or down
static void stateThrown(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		extern bool enemyIsSuperShredder(const SceneObject* o);
		if (ch->syncedReactionInstigator && enemyIsSuperShredder(&ch->syncedReactionInstigator->obj))
			playAnimation(p, "FacegrabbedKnockdownUp", false, 1);
		else
			playAnimation(p, ch->speed.z > 0 ? "KnockdownUp" : "KnockdownFall", false, 1);
		ch->isWaitingForCollisionUpdate = true;
		charApplyThrownImpulse(ch);
		ch->hasBounced = false;
		break;
	}
	case STEP_TICK: {
		charUpdateThrown(ch, s, dt);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (ch->isWaitingForCollisionUpdate) {
			ch->isWaitingForCollisionUpdate = false;
		} else if (isOnGround(p)) {
			updateHowToPlayHurtReactionDelay(p, dt);
			if (p->damageOnLand) {
				charHurtDirect(ch, (int)p->landDamage);
				p->damageOnLand = false;
				p->landDamage = 0;
			}
			if (!ch->hasBounced) { // (ShouldThrownBounce)
				charStartThrownBounce(ch, s);
				playAnimation(p, charIsDead(ch) && !hasOtherPlayerToReviveMe(p) ? "KnockdownKoBounce" : "KnockdownBounce", false, 1);
			} else if (shouldWakeUpRoll(p)) {
				startWakeUpRoll(c);
			} else if (ch->anim.finished) {
				changeState(c, charIsDead(ch) ? koState(p) : PLAYER_STATE_GET_UP);
			}
		} else if (ch->speed.z <= 0 && animIs(p, "FacegrabbedKnockdownUp")) {
			playAnimation(p, "FacegrabbedKnockdownFall", false, 1);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		charStopThrown(ch);
		break;
	}
}

// Its animation's first anchor, unflipped (Animator.GetAnchorPoint(0, global: false)), as a 3D offset facing
// `right` (To3D: up the screen is up in z)
static Vec3 anchorOffset3D(const Character* ch, bool right)
{
	const AnimSet* set = ch->anim.set;
	float ax = 0, ay = 0;
	if (set) {
		const TanmFrame* fr = &set->frames[animatorFrame(&ch->anim)];
		if (fr->anchorCount > 0) {
			ax = (float)set->anchors[fr->anchorFirst].x;
			ay = (float)set->anchors[fr->anchorFirst].y;
		}
	}
	return (Vec3){ right ? ax : -ax, 0, -ay };
}

// Player.StateSmallBiteGrabReaction: a mouser hangs on, biting now and then, until it's over or struggled off;
// it lets go at the player's hand
static void stateSmallBiteGrabReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		startRecurringDamage(p, false);
		playAnimation(p, "GrabbedMauser", false, 1);
		p->specialGrabInstigator = ch->grabInstigator && ch->grabInstigator->obj.kind == OBJ_ENEMY ? (struct Enemy*)ch->grabInstigator : NULL;
		ch->wasStateInterrupted = true;
		playerShowButtonMash(p); // (_buttonMashAnim.Play: Buttonmash, or Buttonhold to hold)
		break;
	case STEP_TICK: {
		charUpdateGrabReactionEx(ch, s, dt, true); // (keepOwnPlayfieldPassiveSpeed: a conveyor takes the mouser along)
		int result = updateRecurringDamage(c, dt, true);
		if (result == 2)
			selectMovementState(c, true);
		else if (result == 1)
			changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
		break;
	}
	case STEP_DESTRUCTOR: {
		p->buttonMashVisible = false;
		Vec3 a = anchorOffset3D(ch, !ch->obj.flipped);
		p->smallBiteEndGrabPosition = (Vec3){ ch->obj.pos.x + a.x, ch->obj.pos.y + a.y, ch->obj.pos.z + a.z };
		if (p->specialGrabInstigator && p->specialGrabInstigator->c.obj.active)
			enemyOnSpecialGrabVictimInterrupt(p->specialGrabInstigator, s, p);
		p->specialGrabInstigator = NULL;
		ch->grabInstigator = NULL; // (EndGrabReactionRecurringDamage)
		p->recurringDamage.valid = false;
		p->recurringDamageHitsLimited = false;
		p->smallBiteImmediateFromSpawn = false;
		p->smallBiteGrabTimer = gSettings.playerSmallBiteGrabCooldown;
		break;
	}
	}
}

// Player.StatePizzaMonsterBiteGrabReaction: in the pizza monster's jaws, bitten every so often until it's over or
// struggled out of (it jumps out)
static void statePizzaMonsterBiteGrabReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		startRecurringDamage(p, true);
		playAnimation(p, "GrabbedPizzamonster", false, 1);
		ch->canBeHurt = false;
		p->specialGrabInstigator = ch->grabInstigator && ch->grabInstigator->obj.kind == OBJ_ENEMY ? (struct Enemy*)ch->grabInstigator : NULL;
		if (ch->grabInstigator)
			charSetFlipped(ch, !ch->grabInstigator->obj.flipped);
		ch->wasStateInterrupted = true;
		playerShowButtonMash(p); // (_buttonMashAnim.Play: Buttonmash, or Buttonhold to hold)
		ch->localTimer = 5;
		break;
	case STEP_TICK: {
		charUpdateGrabReaction(ch, s, dt);
		ch->localTimer -= dt;
		if (ch->localTimer <= 0) {
			selectMovementState(c, true);
			break;
		}
		p->recurringDamageTimer -= dt;
		if (p->recurringDamageTimer <= 0) {
			p->recurringDamageTimer += p->recurringDamageDelay;
			ch->canBeHurt = true;
			bool alive = !charIsDead(ch);
			if (p->recurringDamage.valid)
				cvtHurt(ch, s, &p->recurringDamage);
			ch->canBeHurt = false;
			if (charIsDead(ch) && alive) {
				changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
				break;
			}
		}
		int result = updateRecurringDamage(c, dt, false);
		if (result == 2)
			playerInterruptPizzaMonsterBiteGrab(p);
		else if (result == 1)
			changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
		break;
	}
	case STEP_DESTRUCTOR:
		p->buttonMashVisible = false;
		ch->canBeHurt = true;
		if (ch->wasStateInterrupted && p->specialGrabInstigator && p->specialGrabInstigator->c.obj.active)
			enemyOnSpecialGrabVictimInterrupt(p->specialGrabInstigator, s, p);
		p->specialGrabInstigator = NULL;
		ch->grabInstigator = NULL; // (EndGrabReactionRecurringDamage)
		p->recurringDamage.valid = false;
		p->recurringDamageHitsLimited = false;
		break;
	}
}

// Player.StateBigBiteGrabReaction: in the mother mouser's mouth (out of the fight, its body off), bitten every so
// often until it's over or struggled out of (it jumps out)
static void stateBigBiteGrabReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		startRecurringDamage(p, true);
		playAnimation(p, "GrabbedMothermauserStart", false, 1);
		ch->canBeHurt = false;
		p->specialGrabInstigator = ch->grabInstigator && ch->grabInstigator->obj.kind == OBJ_ENEMY ? (struct Enemy*)ch->grabInstigator : NULL;
		if (ch->grabInstigator) {
			const Character* gi = ch->grabInstigator;
			Vec3 a = anchorOffset3D(gi, !ch->obj.flipped);
			ch->obj.pos = (Vec3){ gi->obj.pos.x + a.x, gi->obj.pos.y + a.y + 0.001f, gi->obj.pos.z + a.z };
			charSetFlipped(ch, !gi->obj.flipped);
		}
		ch->wasStateInterrupted = true;
		playerShowButtonMash(p); // (_buttonMashAnim.Play: Buttonmash, or Buttonhold to hold)
		ch->localTimer = 5;
		charSetBodyEnabled(ch, s, false);
		break;
	}
	case STEP_TICK: {
		if (ch->bodyEnabled)
			charSetBodyEnabled(ch, s, false);
		charUpdateGrabReaction(ch, s, dt);
		ch->localTimer -= dt;
		if (ch->localTimer <= 0) {
			selectMovementState(c, true);
			break;
		}
		if (ch->grabInstigator) {
			const Character* gi = ch->grabInstigator;
			Vec3 a = anchorOffset3D(gi, !ch->obj.flipped);
			ch->obj.pos = (Vec3){ gi->obj.pos.x + a.x, gi->obj.pos.y + a.y + 0.001f, gi->obj.pos.z + a.z };
		}
		if (ch->anim.finished && animIs(p, "GrabbedMothermauserStart"))
			playAnimation(p, "GrabbedMothermauserLoop", false, 1);
		p->recurringDamageTimer -= dt;
		if (p->recurringDamageTimer <= 0) {
			p->recurringDamageTimer += p->recurringDamageDelay;
			ch->canBeHurt = true;
			bool alive = !charIsDead(ch);
			if (p->recurringDamage.valid)
				cvtHurt(ch, s, &p->recurringDamage);
			ch->canBeHurt = false;
			if (charIsDead(ch) && alive) {
				changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
				break;
			}
		}
		int result = updateRecurringDamage(c, dt, false);
		if (result == 2)
			playerInterruptBigBiteGrab(p);
		else if (result == 1)
			changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
		break;
	}
	case STEP_DESTRUCTOR:
		p->buttonMashVisible = false;
		ch->canBeHurt = true;
		charSetBodyEnabled(ch, s, true);
		charRepositionOutsideWalls(ch, s);
		if (ch->wasStateInterrupted && p->specialGrabInstigator && p->specialGrabInstigator->c.obj.active)
			enemyOnSpecialGrabVictimInterrupt(p->specialGrabInstigator, s, p);
		p->specialGrabInstigator = NULL;
		ch->grabInstigator = NULL; // (EndGrabReactionRecurringDamage)
		p->recurringDamage.valid = false;
		p->recurringDamageHitsLimited = false;
		break;
	}
}
void playerInterruptWhipGrab(Player* p) { interruptSpecialGrab(p, PLAYER_STATE_WHIP_GRAB_REACTION); }

// Player.StateLassoGrabReaction (and StateWhipGrabReaction, the same but level with the whip's Foot): held by the lasso, hurt every so often (StartGrabReactionRecurringDamage /
// UpdateGrabReactionRecurringDamage) until it's over or struggled out of; let go early, Rodney recovers.
static void stateLassoGrabReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(ch);
		p->grabReactionDuration = p->recurringDamageDelay * (float)p->recurringDamageCount;
		p->grabReactionDurationMaxTimeRemoved = p->grabReactionDuration * (1.0f - gSettings.grabReactionMinimumLengthFactor);
		p->recurringDamageTimer = p->recurringDamageDelay;
		p->grabReactionDurationTimeRemoved = 0;
		p->grabReactionAlternateAnimTimer = 9999;
		playAnimation(p, "HeldLasso", false, 1);
		scenePlaySound(s, p->pf->startLassoGrabSound);
		p->specialGrabInstigator = ch->grabInstigator && ch->grabInstigator->obj.kind == OBJ_ENEMY ? (struct Enemy*)ch->grabInstigator : NULL;
		if (ch->state == PLAYER_STATE_WHIP_GRAB_REACTION && ch->grabInstigator)
			ch->obj.pos.y = ch->grabInstigator->obj.pos.y + 0.001f;
		ch->wasStateInterrupted = true;
		playerShowButtonMash(p); // (_buttonMashAnim.Play: Buttonmash, or Buttonhold to hold)
		break;
	case STEP_TICK: {
		charUpdateGrabReaction(ch, s, dt);
		int result = 0; // GrabReactionRecurringDamageResult: none, KO, ended
		p->recurringDamageTimer -= dt;
		if (p->recurringDamageTimer <= 0) {
			p->recurringDamageTimer += p->recurringDamageDelay;
			bool alive = !charIsDead(ch);
			if (p->recurringDamage.valid) {
				bool canBeHurt = ch->canBeHurt;
				ch->canBeHurt = true;
				cvtHurt(ch, s, &p->recurringDamage);
				ch->canBeHurt = canBeHurt;
			}
			if (charIsDead(ch) && alive)
				result = 1;
		}
		if (!result) {
			p->grabReactionDuration -= dt;
			const Character* gi = ch->grabInstigator;
			if (p->grabReactionDuration <= 0 || !gi || charIsDead(gi) || !gi->obj.active) {
				result = 2;
			} else {
				if (pressed(c, PLAYER_BUTTON_ATTACK) || pressed(c, PLAYER_BUTTON_JUMP) || pressed(c, PLAYER_BUTTON_SPECIAL) ||
				    pressed(c, PLAYER_BUTTON_BACKFLIP)) {
					p->grabReactionAlternateAnimTimer = 0.5f;
					if (animIs(p, "HeldLasso"))
						playAnimation(p, "HeldLassoMash", true, 1);
					if (p->grabReactionDurationTimeRemoved < p->grabReactionDurationMaxTimeRemoved) {
						p->grabReactionDurationTimeRemoved += gSettings.grabReactionLengthReductionPerInput;
						p->grabReactionDuration -= gSettings.grabReactionLengthReductionPerInput;
					}
				}
				if (!grabEscapeMash(p) && p->grabReactionAlternateAnimTimer < 9999 &&
				    (held(c, PLAYER_BUTTON_ATTACK) || held(c, PLAYER_BUTTON_JUMP) || held(c, PLAYER_BUTTON_SPECIAL) ||
				     held(c, PLAYER_BUTTON_BACKFLIP))) {
					p->grabReactionAlternateAnimTimer += dt;
					if (p->grabReactionDurationTimeRemoved < p->grabReactionDurationMaxTimeRemoved) {
						p->grabReactionDurationTimeRemoved += dt;
						p->grabReactionDuration -= dt;
					}
				}
				p->grabReactionAlternateAnimTimer -= dt;
				if (p->grabReactionAlternateAnimTimer <= 0 && animIs(p, "HeldLassoMash"))
					playAnimation(p, "HeldLasso", true, 1);
			}
		}
		if (result == 2)
			selectMovementState(c, true);
		else if (result == 1)
			changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
		break;
	}
	case STEP_DESTRUCTOR:
		p->buttonMashVisible = false;
		if (ch->wasStateInterrupted && p->specialGrabInstigator && p->specialGrabInstigator->c.obj.active)
			enemyOnSpecialGrabVictimInterrupt(p->specialGrabInstigator, s, p);
		p->specialGrabInstigator = NULL;
		ch->grabInstigator = NULL; // (EndGrabReactionRecurringDamage)
		p->recurringDamage.valid = false;
		p->recurringDamageHitsLimited = false;
		break;
	}
}

// Player.StateBurntReaction: set alight (an explosion, a flame), knocked back burning until the hurt is over,
// then briefly invulnerable.
static void stateBurntReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		charStartKnockdownHit(ch, ch->scene);
		const DamageInfo* d = &ch->currentHit.damage;
		charInitializePushback(ch, ch->currentHit.valid ? d->pushbackImpulse : (Impulse){ 0, 0 }, ch->currentHit.normal);
		p->actionBuffers[BUFFER_BACKFLIP] = 0;
		ch->accel = (Vec3){ 0, 0, charGravityAccel(ch) };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(ch) };
		playAnimation(p, "HitstunBurntStart", false, 1);
		int fx = p->vfxLayer.set ? animFind(p->vfxLayer.set, "HitstunBurntFlamefx") : -1; // (its flames)
		if (fx >= 0) {
			animatorSetAnim(&p->vfxLayer, fx);
			animatorReplay(&p->vfxLayer);
		}
		// (their priority the player's + 0.0001: under the depth buffer, beneath him. Their frames are his silhouette
		// filled with flame, around him as an outline)
		p->vfxBehind = true;
		if (charIsFrozen(ch))
			charSetPaused(ch, true);
		scenePlaySound(S(p), p->pf->startBurntReactionSound);
		p->burntHurtDuration = ch->currentHit.valid ? d->hurtDuration * ch->cls->hurtDurationFactor : 0;
		ch->localTimer = p->burntHurtDuration;
		ch->canBeHurt = false;
		break;
	}
	case STEP_TICK:
		charUpdateNormalHit(ch, ch->scene, dt);
		updateHowToPlayHurtReactionDelay(p, dt);
		if (animIs(p, "HitstunBurntEnd") && shouldEscapeRoll(p)) {
			startEscapeRoll(c);
			break;
		}
		if (ch->anim.finished) {
			if (p->burntHurtDuration <= 0 && !animIs(p, "HitstunBurntEnd")) {
				if (charIsDead(ch)) {
					changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
					break;
				}
				playAnimation(p, "HitstunBurntEnd", false, 1);
				ch->canBeHurt = true;
			} else if (animIs(p, "HitstunBurntStart")) {
				playAnimation(p, "HitstunBurntLoop", false, 1);
				p->vfxLayer.visible = true;
			} else if (animIs(p, "HitstunBurntEnd")) {
				selectMovementState(c, true);
				break;
			}
		}
		if (charIsFrozen(ch) || !(ch->localTimer > 0))
			break;
		ch->localTimer -= dt;
		if (ch->localTimer <= 0) {
			if (charIsDead(ch)) {
				changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
			} else if (!animIs(p, "HitstunBurntEnd")) {
				playAnimation(p, "HitstunBurntEnd", false, 1);
				ch->canBeHurt = true;
			}
		}
		break;
	case STEP_DESTRUCTOR:
		ch->canBeHurt = true;
		ch->isInvulnerable = true;
		p->invulnerabilityTimer = gSettings.playerBurntInvulnerabilityDuration;
		p->vfxBehind = false; // (_vfxLayerAnimatorPriorityOverride = -1)
		break;
	}
}

// Player.StartFrozenReaction (the paradox crystal: hurt once, and hittable inside it)
static void startFrozenReaction(Player* p, SceneObject* attacker, const AttackStats* attack, float delay, int repetitions,
                                bool paradoxCrystalFreeze)
{
	p->recurringDamage = damageInfoGenerate(attack, attacker);
	p->recurringDamage.damageProperties &= ~DAMAGE_FLAG_NO_IMMEDIATE_DAMAGE;
	p->c.pendingHit = (AttackResult){ .valid = true, .victim = &p->c.obj, .damage = p->recurringDamage, .result = RESULT_UNAFFECTED };
	p->recurringDamageDelay = delay;
	p->recurringDamageCount = repetitions;
	if (paradoxCrystalFreeze) {
		p->recurringDamageHitsLimited = true;
		p->recurringDamageHitsBeforeCleared = 1;
		p->frozenCanBeHurtFromOutside = true;
		p->frozenParadoxCrystal = true;
	}
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_FROZEN_REACTION);
}

// The ice breaking off (HitstunFrozenVFXPath)
static void spawnFrozenEndFX(Player* p)
{
	Character* ch = &p->c;
	FX* fx = fxSpawn(S(p), gSettings.hitstunFrozenVFXPath, (Vec3){ ch->obj.pos.x, ch->obj.pos.y + 0.1f, ch->obj.pos.z });
	if (fx) {
		fxPlay(fx, p->frozenParadoxCrystal ? "HitstunFrozenCrystalEndVfx" : "HitstunFrozenEndVfx");
		fx->obj.flipped = ch->obj.flipped;
	}
}

// Player.StateFrozenReaction: iced in place, hurt now and then, until it's over or struggled out of
static void stateFrozenReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		ch->currentHit = ch->pendingHit; // (StartGrabReactionRecurringDamage(GrabType.Frozen))
		{ SceneObject* in = ch->currentHit.valid ? attackResultInstigator(&ch->currentHit) : NULL;
		  ch->grabInstigator = in && (in->kind == OBJ_PLAYER || in->kind == OBJ_ENEMY || in->kind == OBJ_PROJECTILE || in->kind == OBJ_BREAKABLE) ? (Character*)in : NULL; }
		p->grabReactionFrozen = true;
		startRecurringDamage(p, true);
		if (!onGround(p)) {
			ch->accel = (Vec3){ 0, 0, charGravityAccel(ch) };
			ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(ch) };
		}
		playAnimation(p, p->frozenParadoxCrystal ? "HitstunFrozenCrystalStart" : "HitstunFrozenStart", false, 1);
		scenePlaySound(S(p), p->pf->startFrozenReactionSound);
		ch->wasStateInterrupted = true;
		playerShowButtonMash(p);
		if (!p->frozenCanBeHurtFromOutside)
			ch->canBeHurt = false;
		p->frozenBrokeFree = false;
		break;
	case STEP_TICK:
		if (ch->anim.finished) {
			if (animIs(p, p->frozenParadoxCrystal ? "HitstunFrozenCrystalStart" : "HitstunFrozenStart")) {
				playAnimation(p, p->frozenParadoxCrystal ? "HitstunFrozenCrystalLoop" : "HitstunFrozenLoop", false, 1);
			} else if (animIs(p, "HitstunFrozenEnd")) {
				selectMovementState(c, true);
				break;
			}
		}
		if (!p->frozenBrokeFree) {
			int result = updateRecurringDamage(c, dt, true);
			if (result == 2 || p->currentCutscene) {
				playAnimation(p, "HitstunFrozenEnd", false, 1);
				spawnFrozenEndFX(p);
				p->buttonMashVisible = false;
				ch->canBeHurt = true;
				p->frozenBrokeFree = true;
			} else if (result == 1) {
				spawnFrozenEndFX(p);
				changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		if (!p->frozenBrokeFree)
			spawnFrozenEndFX(p);
		ch->grabInstigator = NULL; // (EndGrabReactionRecurringDamage)
		p->recurringDamage.valid = false;
		p->recurringDamageHitsLimited = false;
		p->grabReactionFrozen = false;
		ch->canBeHurt = true;
		p->buttonMashVisible = false;
		p->frozenCanBeHurtFromOutside = false;
		p->frozenParadoxCrystal = false;
		break;
	}
}

// Player.StateElectrocutedReaction: shocked in place (an electric hazard) for its hurt, then the shock's end
static void stateElectrocutedReaction(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		if (onGround(p) || isInStateGrabReaction(ch))
			ch->speed = (Vec3){ 0, 0, 0 };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(ch) };
		ch->accel.z = charGravityAccel(ch);
		charStartNormalHit(ch, ch->scene, false);
		if (ch->currentHit.valid)
			charFaceObject(ch, attackResultInstigator(&ch->currentHit));
		playAnimation(p, "HitstunElectrifiedLoop", false, 1);
		scenePlaySound(S(p), p->pf->startElectrifiedReactionSound);
		if (!charIsDead(ch)) {
			int ai = animFind(ch->anim.set, "HitstunElectrifiedEnd");
			float end = 0;
			if (ai >= 0) { // (GetAnimationDuration)
				const TanmAnim* an = &ch->anim.set->anims[ai];
				for (int k = 0; k < an->frameCount; k++)
					end += ch->anim.set->frames[an->firstFrame + k].duration;
			}
			ch->localTimer = ch->hurtDuration - end;
		}
		if (charIsFrozen(ch))
			charSetPaused(ch, true);
		p->actionBuffers[BUFFER_BACKFLIP] = 0;
		p->actionBuffers[BUFFER_SPECIAL] = 0;
		p->isSprintJump = false;
		p->isSuperJump = false;
		break;
	}
	case STEP_TICK: {
		if (isOnGround(p))
			ch->speed.z = 0;
		charUpdateNormalHit(ch, ch->scene, dt);
		bool moving = !isZero(getDirection(c));
		if (!charIsDead(ch)) {
			startSprintCheck(c);
			updateSprintCheck(p, dt, moving);
		}
		updateHowToPlayHurtReactionDelay(p, dt);
		if (charIsFrozen(ch))
			break;
		ch->localTimer -= dt;
		if (!(ch->localTimer <= 0))
			break;
		if (!animIs(p, "HitstunElectrifiedEnd")) {
			if (charIsDead(ch))
				changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
			else
				playAnimation(p, "HitstunElectrifiedEnd", false, 1);
		} else if (ch->anim.finished) {
			if (!doSprintCheck(c, moving))
				selectMovementState(c, true);
		} else if (!charIsDead(ch)) {
			if (shouldEscapeRoll(p)) {
				startEscapeRoll(c);
			} else if (shouldSpecialAttack(p, true)) {
				if (specialPorted(p, PLAYER_STATE_SPECIAL_ATTACK) && tryStartAttack(p, TCHR_ATTACK_SPECIAL))
					changeState(c, PLAYER_STATE_SPECIAL_ATTACK);
			} else if (shouldTaunt(p)) {
				if (canUseRadicalMode(p))
					changeState(c, PLAYER_STATE_RADICAL_MODE_START);
			}
		}
		break;
	}
	case STEP_DESTRUCTOR:
		charStopNormalHit(ch, false);
		break;
	}
}

// Player.StateSquished: flattened (a car), lying flat until the hurt is over, then getting up.
static void stateSquished(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		charStartKnockdownHit(ch, ch->scene);
		ch->accel = (Vec3){ 0, 0, charGravityAccel(ch) };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(ch) };
		ch->speed = (Vec3){ 0, 0, 0 };
		playAnimation(p, "KnockdownSquishedStartup", false, 1);
		if (charIsFrozen(ch))
			charSetPaused(ch, true);
		scenePlaySound(S(p), p->pf->startSquishedSound);
		ch->shadowVisible = false;
		p->burntHurtDuration = ch->currentHit.valid ? ch->currentHit.damage.hurtDuration * ch->cls->hurtDurationFactor : 0;
		ch->localTimer = p->burntHurtDuration;
		ch->canBeHurt = false;
		p->drawFlat = true; // (AnimatorOrientation: Flat)
		break;
	case STEP_TICK:
		if (ch->anim.finished) {
			if (p->burntHurtDuration <= 0 && !animIs(p, "KnockdownGetup")) {
				playAnimation(p, "KnockdownGetup", false, 1);
			} else if (animIs(p, "KnockdownSquishedStartup")) {
				playAnimation(p, "KnockdownSquishedLoop", false, 1);
			} else if (animIs(p, "KnockdownGetup")) {
				selectMovementState(c, true);
				break;
			}
		}
		if (!charIsFrozen(ch) && ch->localTimer > 0) {
			ch->localTimer -= dt;
			if (ch->localTimer <= 0) {
				playAnimation(p, "KnockdownGetup", false, 1);
				ch->canBeHurt = true;
				ch->shadowVisible = true;
			}
		}
		break;
	case STEP_DESTRUCTOR:
		ch->canBeHurt = true;
		ch->shadowVisible = true;
		p->drawFlat = false;
		break;
	}
}

// Player.StateFallInHole: down a manhole or a pit, then back up at the climb-out position (a pit's damage taken
// then). (Message 37 to everyone: the stage's challenges.)
static void stateFallInHole(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	Scene* s = S(p);
	switch (step) {
	case STEP_CONSTRUCTOR:
		challengesPlayerFellInPit(s);
		ch->canBeHurt = false;
		charResetSpeed(ch);
		ch->collideWithBoundaryX = false;
		ch->localTimer = gSettings.fallInHoleDuration;
		playAnimation(p, "Dropinhole", false, 1);
		scenePlaySound(s, p->pf->infoFallInManholeSound);
		if (ch->vehicle.hasAnim && ch->vehicleType != VEHICLE_NONE) // (its ride hidden down there)
			ch->vehicle.anim.visible = false;
		break;
	case STEP_TICK:
		if (ch->vehicle.hasAnim && ch->vehicleType != VEHICLE_NONE)
			ch->vehicle.anim.visible = false;
		if (ch->anim.finished) {
			charStopAnimation(ch);
			ch->shadowVisible = false;
		}
		ch->localTimer -= dt;
		if (!(ch->localTimer <= 0))
			break;
		if (p->fallInHoleDamage > 0) {
			charHurtDirect(ch, p->fallInHoleDamage);
			p->fallInHoleDamage = 0;
		}
		ch->isInvulnerable = true; // DamageTaker.StartInvulnerability
		ch->invulnerabilityTimer = gSettings.damageTakerInvulnerabilityDuration;
		ch->blinkAccumulatedTime = 0;
		teleportToClimbOutPosition(c, false, 0);
		if (charIsDead(ch)) {
			playerKill(c);
			break;
		}
		{
			float bottom = s->camera->y + (float)CAMERA_FRAME_H;
			if (ch->obj.pos.y + (float)ch->box.y + (float)ch->box.h > bottom)
				ch->obj.pos.y = bottom;
		}
		charRepositionOutsideWalls(ch, s);
		p->hudSpawnIDShowTimer = 0;
		changeState(c, PLAYER_STATE_IDLE);
		break;
	case STEP_DESTRUCTOR:
		p->fallInHoleDamage = 0;
		p->hudSpawnIDShowTimer = 0;
		ch->canBeHurt = true;
		animatorResume(&ch->anim); // (Animator.Resume: the Animator alone)
		ch->shadowVisible = true;
		ch->collideWithBoundaryX = true;
		if (ch->vehicle.hasAnim && ch->vehicleType != VEHICLE_NONE)
			ch->vehicle.anim.visible = true;
		break;
	}
}

static void abortGrab(Ctx* c)
{
	c->p->grabAbortTarget = c->p->c.grabTarget;
	changeState(c, PLAYER_STATE_GRAB_ABORT);
}

static void stateGrab(Ctx* c, int step, float dt)
{
	(void)dt;
	Player* p = c->p;
	Scene* s = S(p);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charStartGrab(&p->c, s);
		p->c.speed = (Vec3){ 0, 0, 0 };
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		playAnimation(p, "Grab", false, 1);
		break;
	case STEP_TICK: {
		Character* t = p->c.grabTarget;
		Enemy* e = t && t->obj.kind == OBJ_ENEMY ? (Enemy*)t : NULL;
		if (shouldAttack(p) && e) {
			Vec2 d = getDirection(c);
			if (isZero(d) || (d.x != 0 && fabsf(d.x) >= fabsf(d.y))) {
				if (!enemyIsWeakEnoughToBeGrabbed(e)) {
					abortGrab(c);
					break;
				}
				bool suplex = p->pf->hasSuplex;
				if (d.x != 0)
					charSetFlipped(&p->c, suplex ? d.x > 0 : d.x < 0);
				t->obj.pos = (Vec3){ p->c.obj.pos.x, p->c.obj.pos.y - 1.0f, p->c.obj.pos.z };
				DamageInfo dmg = damageInfoGenerate(suplex ? p->suplexAttack : p->shoulderThrowAttack, &p->c.obj);
				dmg.depth = charVulnBoxDepth(t);
				if (p->radicalModeTimer > 0)
					dmg.damage *= gSettings.radicalModeDmgMultiplier;
				if (suplex) {
					enemyStartSuplexed(e, s, p->c.obj.flipped ? -1.0f : 1.0f, &dmg);
					challengesThrown(s, p->shoulderThrowAttack->name); // (message 28, CharacterThrown)
					p->c.syncedReactionTarget = t;
					changeState(c, PLAYER_STATE_SUPLEX);
				} else {
					float dir = d.x == 0 ? (float)hValue(p) : d.x;
					const AttackStats* a = p->shoulderThrowAttack;
					enemyStartThrown(e, s, &p->c, (Vec3){ p->c.obj.pos.x, p->c.obj.pos.y - 0.1f, p->c.obj.pos.z }, dir,
					                 a->knockdownHorizontalImpulse, a->knockdownVerticalImpulse, p->pf->impulseFactors,
					                 (Impulse){ 0, 0 }, &dmg);
					challengesThrown(s, a->name); // (message 28, CharacterThrown: the stage's challenges)
					changeState(c, PLAYER_STATE_THROW);
				}
				break;
			}
			if (fabsf(d.y) > fabsf(d.x)) {
				if (!enemyIsWeakEnoughToBeGrabbed(e)) {
					abortGrab(c);
					break;
				}
				if (d.y < 0) {
					DamageInfo dmg = damageInfoGenerate(p->flingSlamAttack, &p->c.obj);
					dmg.depth = charVulnBoxDepth(t);
					if (p->radicalModeTimer > 0)
						dmg.damage *= gSettings.radicalModeDmgMultiplier;
					if (hasCustomSlam(p)) // (Player.HasCustomSlam: Mona and Karai)
						enemyStartCustomSlammed(e, s, &dmg,
						                        p->chr->kind == TCHR_KIND_KARAI ? p->pf->isSlamVictimHittingOthers : true);
					else
						enemyStartSlammed(e, s, &dmg);
					p->c.syncedReactionTarget = t;
					changeState(c, PLAYER_STATE_SLAM);
				} else {
					enemyStartTossed(e, s);
					changeState(c, PLAYER_STATE_TOSS);
				}
				break;
			}
		} else {
			if (shouldSpecialAttack(p, true)) {
				if (specialPorted(p, PLAYER_STATE_SPECIAL_ATTACK) && tryStartAttack(p, TCHR_ATTACK_SPECIAL))
					changeState(c, PLAYER_STATE_SPECIAL_ATTACK);
				break;
			}
			if (shouldBackflip(p)) {
				doBackflipOrRoundoff(c, getDirection(c));
				break;
			}
		}
		if (p->c.grabTarget && !p->c.grabTarget->obj.active)
			changeState(c, PLAYER_STATE_IDLE);
		break;
	}
	case STEP_DESTRUCTOR: {
		uint8_t n = p->c.nextState;
		bool thrown = n == PLAYER_STATE_THROW || n == PLAYER_STATE_SLAM || n == PLAYER_STATE_TOSS || n == PLAYER_STATE_SUPLEX;
		charStopGrabV(&p->c, s, thrown ? STOP_GRAB_VICTIM_NORMAL_REACTION : STOP_GRAB_ATTACKER_INTERRUPTED);
		clearActionBackBuffers(p);
		break;
	}
	}
}

static void stateGrabAbort(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		playAnimation(p, "HitstunDizzyEnd", false, 1);
		charResetSpeed(&p->c);
		charInitializePushback(&p->c, gSettings.weakGrabAbortPushbackImpulse, (Vec3){ -(float)hValue(p), 0, 0 });
		charApplyPushback(&p->c, p->grabAbortTarget);
		Rect box = charAnimVulnBox(&p->c, "Grab", 0, 0);
		AttackResult r = { .valid = true, .result = RESULT_BLOCKED, .victim = p->grabAbortTarget ? &p->grabAbortTarget->obj : NULL };
		r.overlap = p->c.obj.flipped ? (Rect){ box.x, box.y + box.h / 2, 1, 1 } : (Rect){ box.x + box.w, box.y + box.h / 2, 1, 1 };
		r.normal = (Vec3){ (float)hValue(p), 0, 0 };
		if (p->grabAbortTarget) {
			charInitializePushback(p->grabAbortTarget, gSettings.weakGrabAbortPushbackImpulse, r.normal);
			charApplyPushback(p->grabAbortTarget, &p->c);
		}
		attackResultSpawnHitFX(S(p), &r);
		scenePlaySound(S(p), p->c.cls->blockSound);
		p->grabTriggerTimer = 0;
		setupCheckHeavyAttack(c);
		break;
	}
	case STEP_TICK: {
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (p->c.anim.finished && !checkHeavyAttack(c, dt, false, false) && !doSprintCheck(c, moving))
			selectMovementState(c, true);
		break;
	}
	case STEP_DESTRUCTOR:
		p->grabAbortTarget = NULL;
		break;
	}
}

// Throw, Slam, Toss and Suplex: the grab attack's animation, then back to moving.
static void stateGrabAttack(Ctx* c, int step, float dt, const AttackStats* attack)
{
	Player* p = c->p;
	uint8_t st = p->c.state;
	switch (step) {
	case STEP_CONSTRUCTOR:
		setAttackSlot(p, -1);
		p->c.currentAttack = attack;
		playAnimation(p, attack->anim, false, 1);
		if (st == PLAYER_STATE_SLAM) // (Player.StateSlam / StateToss: message 31)
			challengesPlayerAction(S(p), "FlingSlam");
		else if (st == PLAYER_STATE_TOSS)
			challengesPlayerAction(S(p), "FlingToss");
		if (st == PLAYER_STATE_THROW)
			p->enemiesThrown++;
		if (st == PLAYER_STATE_THROW || st == PLAYER_STATE_SUPLEX)
			scenePlaySound(S(p), p->pf->infoShoulderThrowSound);
		// (The fling messages for the HUD aren't ported.)
		break;
	case STEP_TICK: {
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (p->c.anim.finished) {
			if (st == PLAYER_STATE_SLAM)
				charSetFlipped(&p->c, !p->c.obj.flipped);
			if (!checkHeavyAttack(c, dt, false, false) && !doSprintCheck(c, moving))
				selectMovementState(c, true);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		p->c.currentAttack = NULL;
		if (st == PLAYER_STATE_SLAM || st == PLAYER_STATE_SUPLEX)
			p->c.syncedReactionTarget = NULL;
		break;
	}
}

static bool hasCustomSlam(const Player* p) { return isCharacter(p, "Mona") || p->chr->kind == TCHR_KIND_KARAI; }

static Enemy* slamVictim(Player* p)
{
	Character* t = p->c.syncedReactionTarget;
	return t && t->obj.kind == OBJ_ENEMY ? (Enemy*)t : NULL;
}

// Mona.StateSlam: her flip throw (the victim is thrown on its FlingslamThrow event).
static void stateSlamMona(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Enemy* v = slamVictim(p);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (v) {
			charResetSpeed(&p->c);
			charResetSpeed(&v->c);
		}
		setAttackSlot(p, -1);
		p->c.currentAttack = p->flingSlamAttack;
		playAnimation(p, p->flingSlamAttack->anim, false, 1);
		challengesPlayerAction(S(p), "FlingSlam"); // (Mona.StateSlam: message 31)
		break;
	case STEP_TICK: {
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (p->c.anim.finished) {
			if (v)
				v->isCustomSlammedDone = true;
			if (!checkHeavyAttack(c, dt, false, false) && !doSprintCheck(c, moving))
				selectMovementState(c, true);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		p->c.currentAttack = NULL;
		if (v)
			v->isCustomSlammedDone = true;
		p->c.syncedReactionTarget = NULL;
		break;
	}
}

// Karai.RepositionFlingSlamSyncTarget: the victim held overhead, by her animation's frame.
static void repositionFlingSlamSyncTarget(Player* p)
{
	Enemy* v = slamVictim(p);
	if (!v)
		return;
	Vec3 q = p->c.obj.pos;
	switch (p->c.anim.frame) {
	case 0:  charSetPosition(&v->c, (Vec3){ q.x - 10, q.y - 0.1f, q.z + 44 }); charSetFlipped(&v->c, false); break;
	case 1:  charSetPosition(&v->c, (Vec3){ q.x - 34, q.y + 0.1f, q.z + 44 }); charSetFlipped(&v->c, false); break;
	case 2:  charSetPosition(&v->c, (Vec3){ q.x + 0, q.y - 0.1f, q.z + 44 }); charSetFlipped(&v->c, true); break;
	default: charSetPosition(&v->c, (Vec3){ q.x + 26, q.y - 0.1f, q.z + 44 }); charSetFlipped(&v->c, true); break;
	}
}

// Karai.StateSlam: she leaps up with the victim overhead, then drives it into the ground (her Slam event).
static void stateSlamKarai(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Enemy* v = slamVictim(p);
	const LvlPlayerFields* f = p->pf;
	switch (step) {
	case STEP_CONSTRUCTOR:
		charSetFlipped(&p->c, false);
		p->groundImpactVictimCount = 0;
		if (v) {
			charResetSpeed(&p->c);
			charResetSpeed(&v->c);
			enemyPlayAnimation(v, enemyKnockdownDescendingAnim(v));
			if (v->c.hasEquip)
				animatorStop(&v->c.equip); // StopEquipmentAnimation
			v->c.animRotation = 3.14159265358979323846f / 180.0f * 90.0f;
			charSetFlipped(&v->c, p->c.obj.flipped);
			p->groundImpactVictims[p->groundImpactVictimCount++] = &v->c.obj;
		}
		p->c.maxSpeed = (Vec3){ 0, 0, f->slamUpwardMaxSpeed };
		p->c.accel = (Vec3){ 0, 0, f->slamUpwardAcceleration };
		p->c.collideWithCameraTop = false;
		p->karaiSlamInitialZ = p->c.obj.pos.z;
		p->karaiHasSlammedOnGround = false;
		p->c.localTimer = f->slamUpwardDuration;
		setAttackSlot(p, -1);
		p->c.currentAttack = p->flingSlamAttack;
		playAnimation(p, p->flingSlamAttack->anim, false, 1);
		scenePlaySound(S(p), "Karai_Rising"); // (IzunaDropStartSound, IzunaDropVOSound)
		scenePlaySound(S(p), "VO\\Karai\\IzunaDrop");
		repositionFlingSlamSyncTarget(p);
		challengesPlayerAction(S(p), "FlingSlam"); // (Karai.StateSlam: message 31)
		break;
	case STEP_TICK:
		if (animIs(p, p->flingSlamAttack->anim)) {
			p->c.localTimer -= dt;
			if (p->c.localTimer <= 0) {
				playAnimation(p, p->flingSlamAttack->animRecovery, false, 1);
				charSetPosition(&p->c, (Vec3){ p->c.obj.pos.x, p->c.obj.pos.y, p->karaiSlamInitialZ });
				charResetSpeed(&p->c);
				if (p->c.syncedReactionTarget)
					animatorStop(&p->c.syncedReactionTarget->anim);
			}
		} else {
			if (!p->karaiHasSlammedOnGround || charIsFrozen(&p->c))
				break;
			if (!p->karaiIsSlammedVictimThawed && !charIsFrozen(&p->c)) {
				if (v) {
					const char* bounce = enemyKnockdownBounceAnim(v);
					enemyPlayAnimation(v, bounce);
					animatorSetFrame(&v->c.anim, 1);
					charPlayAnimation(&v->c, bounce, true, 1);
				}
				p->karaiIsSlammedVictimThawed = true;
				break;
			}
			startSprintCheck(c);
			bool moving = !isZero(getDirection(c));
			updateSprintCheck(p, dt, moving);
			if (p->c.anim.finished) {
				if (v)
					v->isCustomSlammedDone = true;
				if (!checkHeavyAttack(c, dt, false, false) && !doSprintCheck(c, moving))
					selectMovementState(c, true);
			}
		}
		break;
	case STEP_POSTTICK:
		if (animIs(p, p->flingSlamAttack->anim))
			repositionFlingSlamSyncTarget(p);
		break;
	case STEP_DESTRUCTOR:
		p->c.collideWithCameraTop = true;
		p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		p->groundImpactVictimCount = 0;
		p->c.currentAttack = NULL;
		if (v)
			v->isCustomSlammedDone = true;
		p->c.syncedReactionTarget = NULL;
		break;
	}
}

// Player.StateKO: down; after a moment (with lives left) back on safe ground, dropping in.
static void stateKO(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	Scene* s = S(p);
	switch (step) {
	case STEP_CONSTRUCTOR:
		ch->canBeHurt = false;
		playerClearStatusEffects(p);
		if (s->difficulty != 0) // (kept on easy)
			setNinjaPowerStacks(p, 0);
		p->radicalModeTimer = 0;
		p->radicalModeTrailActive = false;
		p->radicalModeWaitingToActivate = false;
		if (ch->flash.active && (ch->flash.anim == &p->radicalModeFlash || ch->flash.anim == &p->infiniteNinjaPowerFlash))
			flashStop(&ch->flash);
		// (off a hover board: falling away)
		playAnimation(p, charHasFlyingVehicle(ch) ? "KnockdownFall" : ch->previousState == 63 ? "KnockdownKoBounce" : "KnockdownKo",
		              false, 1);
		ch->maxSpeed = (Vec3){ 0, 0, ch->maxSpeed.z };
		ch->localTimer = gSettings.koDurationSingle; // (KODurationMulti with another player standing)
		p->lifeCount--;
		if (gSurvival && p->lifeCount <= 0) // (survival out of lives: the game over's wait)
			ch->localTimer = gSurvival->data->koSurvivalGameOver;
		scenePlaySound(s, p->pf->koSound);
		scenePlaySound(s, p->pf->infoKOSound);
		charEnableFallOffBottomIfKO(ch);
		p->isKOAtRest = false;
		break;
	case STEP_TICK:
		if (ch->anim.finished && animIs(p, "KnockdownKoBounce"))
			playAnimation(p, "KnockdownKo", false, 1);
		ch->localTimer -= dt;
		if (charHasFlyingVehicle(ch)) {
			// (off a hover board: once it's fallen out of sight and its board has blinked away)
			if (!(ch->obj.pos.z <= -128) || !(ch->vehicle.deathTimer >= gSettings.deathBlinkVehicleDuration + 0.5f))
				break;
		} else if (!(ch->localTimer <= 0)) {
			break;
		}
		if (p->survivalGameOverActive)
			break;
		if (p->lifeCount <= 0 && ch->obj.active) {
			// Out of lives: message 150 (game over) to everyone, once (only players take it: every one of them at rest,
			// a co-op partner still standing too). MainHUD takes the game over from here (game.c).
			if (!p->isKOAtRest) {
				Scene* sc = S(p);
				for (int i = 0; i < sc->playerCount; i++)
					((Player*)sc->players[i])->isKOAtRest = true;
			}
			break;
		}
		// A cutscene running or the level won: it stands up into that instead (a hover board's rider back on it)
		if (p->currentCutscene) {
			if (charHasFlyingVehicle(ch))
				teleportToClimbOutPosition(c, true, 0);
			changeState(c, PLAYER_STATE_CUTSCENE);
			break;
		}
		if (p->shouldCelebrate) {
			if (charHasFlyingVehicle(ch))
				teleportToClimbOutPosition(c, true, 0);
			changeState(c, PLAYER_STATE_LEVEL_CELEBRATION);
			break;
		}
		ch->isInvulnerable = true; // DamageTaker.StartInvulnerability
		ch->invulnerabilityTimer = gSettings.damageTakerInvulnerabilityDuration;
		ch->blinkAccumulatedTime = 0;
		teleportToClimbOutPosition(c, true, (float)CAMERA_FRAME_H);
		{
			float bottom = s->camera->y + (float)CAMERA_FRAME_H;
			if (ch->obj.pos.y + (float)ch->box.y + (float)ch->box.h > bottom)
				ch->obj.pos.y = bottom;
		}
		charRepositionOutsideWalls(ch, s);
		ch->speed = (Vec3){ 0, 0, 0 };
		ch->accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		p->hudSpawnIDShowTimer = 0;
		scenePlaySound(s, p->pf->infoSpawnSound);
		changeState(c, PLAYER_STATE_FALL);
		break;
	case STEP_DESTRUCTOR:
		if (!gSurvival || gSurvival->info->kidsMode || ch->hp == 0)
			ch->hp = ch->maxHP;
		if (gSurvival) // (message 46: the survival manager puts the perks back on)
			survivalMessage(gSurvival, 46, (intptr_t)p);
		ch->canBeHurt = true;
		ch->collideWithCameraBottom = true;
		p->isKOAtRest = false;
		p->survivalGameOverActive = false;
		break;
	}
}

static void stateHurt(Ctx* c, int step, float dt);
static void stateKnockdownFall(Ctx* c, int step, float dt);
static void stateDizzy(Ctx* c, int step, float dt);
static void stateGetUp(Ctx* c, int step, float dt);
static void stateRoll(Ctx* c, int step, float dt);

static void stateSuckedInSurvivalPortal(Ctx* c, int step, float dt);
static void stateTeleportRandom(Ctx* c, int step, float dt);

static void runState(Ctx* c, uint8_t state, int step, float dt)
{
	switch (state) {
	case PLAYER_STATE_IDLE:               stateIdle(c, step, dt); break;
	case PLAYER_STATE_WALK:               stateWalk(c, step, dt); break;
	case PLAYER_STATE_SPRINT:             stateSprint(c, step, dt); break;
	case PLAYER_STATE_JUMP:               stateJump(c, step, dt); break;
	case PLAYER_STATE_FALL:               stateFall(c, step, dt); break;
	case PLAYER_STATE_LAND:               stateLand(c, step, dt); break;
	case 6: case 7: case 8: case 9: case 10: case 11: case 12: case 13: case 14: case 15: case 16: case 17:
	case 18: case 19: case 20:
		stateComboAttack(c, step, dt);
		break;
	case PLAYER_STATE_SHOULDER_BASH:        stateShoulderBash(c, step, dt); break;
	case PLAYER_STATE_HOMERUN_ATTACK:       stateHomerunAttack(c, step, dt); break;
	case PLAYER_STATE_SANDWICH_ATTACK:      stateSandwichAttack(c, step, dt); break;
	case PLAYER_STATE_TUBULAR_SPIN_THROWER: stateTubularSpinThrower(c, step, dt); break;
	case PLAYER_STATE_TUBULAR_SPIN_THROWN:  stateTubularSpinThrown(c, step, dt); break;
	case PLAYER_STATE_HEAVY_SWING_CHARGING: stateHeavySwingCharging(c, step, dt); break;
	case PLAYER_STATE_HEAVY_SWING:
		stateHeavySwing(c, step, dt);
		if (step == STEP_DESTRUCTOR && c->p->c.hasEquip)
			animatorStop(&c->p->c.equip); // (Karai.StateHeavySwingAttack)
		break;
	case PLAYER_STATE_HEAVY_SWING_SECOND:   stateHeavySwingSecond(c, step, dt); break;
	case PLAYER_STATE_DIVE_KICK:            stateDiveKick(c, step, dt); break;
	case PLAYER_STATE_RISING_KICK:          stateRisingKick(c, step, dt); break;
	case PLAYER_STATE_BACKFLIP:             stateBackflip(c, step, dt); break;
	case PLAYER_STATE_FLYING_KICK:          stateFlyingKick(c, step, dt); break;
	case PLAYER_STATE_SPECIAL_ATTACK:
		stateSpecialAttack(c, step, dt);
		if (c->p->chr->kind == TCHR_KIND_KARAI)
			stateSpecialAttackKarai(c, step, dt);
		break;
	case PLAYER_STATE_TAUNT:                stateTaunt(c, step, dt); break;
	case PLAYER_STATE_RADICAL_MODE_START:   stateRadicalModeStart(c, step, dt); break;
	case PLAYER_STATE_CUTSCENE:             stateCutscene(c, step, dt); break;
	case PLAYER_STATE_LEVEL_CELEBRATION:    stateLevelCelebration(c, step, dt); break;
	case PLAYER_STATE_HOWTOPLAY_HOP:        stateHowToPlayHop(c, step, dt); break;
	case PLAYER_STATE_HOWTOPLAY_DRAMATIC_PAUSE: stateHowToPlayDramaticPause(c, step, dt); break;
	case PLAYER_STATE_SUPER_DIVE_KICK:      stateSuperDiveKickFor(c, step, dt); break;
	case PLAYER_STATE_SUPER_FLYING_KICK:    stateSuperFlyingKick(c, step, dt); break;
	case PLAYER_STATE_FLYING_GUILLOTINE:    stateFlyingGuillotine(c, step, dt); break;
	case PLAYER_STATE_SOMERSAULT:           stateSomersault(c, step, dt); break;
	case PLAYER_STATE_ROUND_OFF:            stateRoundOff(c, step, dt); break;
	case PLAYER_STATE_SLIDING_KICK:         stateSlidingKick(c, step, dt); break;
	case PLAYER_STATE_WHIRLWIND_ATTACK:     stateWhirlwindAttack(c, step, dt); break;
	case PLAYER_STATE_DIZZY:                stateDizzy(c, step, dt); break;
	case PLAYER_STATE_LASSO_GRAB_REACTION:  stateLassoGrabReaction(c, step, dt); break;
	case PLAYER_STATE_WHIP_GRAB_REACTION:   stateLassoGrabReaction(c, step, dt); break;
	case PLAYER_STATE_SMALL_BITE_GRAB_REACTION: stateSmallBiteGrabReaction(c, step, dt); break;
	case PLAYER_STATE_BIG_BITE_GRAB_REACTION:   stateBigBiteGrabReaction(c, step, dt); break;
	case PLAYER_STATE_PIZZA_MONSTER_BITE_GRAB_REACTION: statePizzaMonsterBiteGrabReaction(c, step, dt); break;
	case PLAYER_STATE_RAT_KING_GRAB_REACTION:   stateRatKingGrabReaction(c, step, dt); break;
	case PLAYER_STATE_RAT_KING_GRAB_REACTION_END: stateRatKingGrabReactionEnd(c, step, dt); break;
	case PLAYER_STATE_MOUSER_MODEL3_GRAB_REACTION: stateMouserModel3GrabReaction(c, step, dt); break;
	case PLAYER_STATE_SUPER_SHREDDER_GRAB_REACTION: stateSuperShredderGrabReaction(c, step, dt); break;
	case PLAYER_STATE_MOUSER_MODEL3_GRAB_REACTION_END: stateRatKingGrabReactionEnd(c, step, dt); break; // (the same)
	case PLAYER_STATE_THROWN:                   stateThrown(c, step, dt); break;
	case PLAYER_STATE_BURNT_REACTION:       stateBurntReaction(c, step, dt); break;
	case PLAYER_STATE_FROZEN_REACTION:      stateFrozenReaction(c, step, dt); break;
	case PLAYER_STATE_ELECTROCUTED_REACTION: stateElectrocutedReaction(c, step, dt); break;
	case PLAYER_STATE_SQUISHED:             stateSquished(c, step, dt); break;
	case PLAYER_STATE_FALL_IN_HOLE:         stateFallInHole(c, step, dt); break;
	case 83:                                stateMutationAttack(c, step, dt); break;
	case 84:                                stateMutationHitWall(c, step, dt); break;
	case 85:                                stateMutationPose(c, step, dt); break;
	case 86:                                stateMutationMorph(c, step, dt); break;
	case PLAYER_STATE_WAIT_FOR_GAME_LOAD:   stateWaitForGameLoad(c, step, dt); break;
	case PLAYER_STATE_GRAB:                 stateGrab(c, step, dt); break;
	case PLAYER_STATE_GRAB_ABORT:           stateGrabAbort(c, step, dt); break;
	case PLAYER_STATE_THROW:                stateGrabAttack(c, step, dt, c->p->shoulderThrowAttack); break;
	case PLAYER_STATE_SLAM:
		if (c->p->chr->kind == TCHR_KIND_KARAI)
			stateSlamKarai(c, step, dt);
		else if (isCharacter(c->p, "Mona"))
			stateSlamMona(c, step, dt);
		else
			stateGrabAttack(c, step, dt, c->p->flingSlamAttack);
		break;
	case PLAYER_STATE_TOSS:                 stateGrabAttack(c, step, dt, c->p->flingTossAttack); break;
	case PLAYER_STATE_SUPLEX:               stateGrabAttack(c, step, dt, c->p->suplexAttack); break;
	case PLAYER_STATE_GRAB_REACTION:        stateGrabReaction(c, step, dt); break;
	case PLAYER_STATE_KO:                   stateKO(c, step, dt); break;
	case PLAYER_STATE_KO_BNO:               stateKOBNO(c, step, dt); break;
	case PLAYER_STATE_CHEER_UP:             stateCheerUp(c, step, dt); break;
	case PLAYER_STATE_CHEERED_UP:
	case PLAYER_STATE_CHEERED_UP_NO_EFFECT: stateCheeredUp(c, step, dt); break;
	case PLAYER_STATE_REVIVE:               stateRevive(c, step, dt); break;
	case PLAYER_STATE_REVIVE_RECOVERY:      stateReviveRecovery(c, step, dt); break;
	case PLAYER_STATE_REVIVE_REACTION:      stateReviveReaction(c, step, dt); break;
	case PLAYER_STATE_HURT:                 stateHurt(c, step, dt); break;
	case PLAYER_STATE_KNOCKDOWN_FALL:       stateKnockdownFall(c, step, dt); break;
	case PLAYER_STATE_GET_UP:               stateGetUp(c, step, dt); break;
	case PLAYER_STATE_ROLL:                 stateRoll(c, step, dt); break;
	case PLAYER_STATE_WALL_JUMP:            if (isMondo(c->p)) stateWallJump(c, step, dt); break;
	case PLAYER_STATE_SUCKED_IN_SURVIVAL_PORTAL: stateSuckedInSurvivalPortal(c, step, dt); break;
	case PLAYER_STATE_TELEPORT_RANDOM:      stateTeleportRandom(c, step, dt); break;
	}
}


// ---- Getting hit ----

static void clearActionBackBuffers(Player* p)
{
	for (int i = 0; i < 6; i++)
		p->actionBuffers[i] = 0;
	p->attackButtonHeldTimer = 0;
	p->specialButtonHeldTimer = 0;
	p->attackButtonForceReleaseHold = true;
	p->specialButtonForceReleaseHold = true;
}

// Player.UpdateHowToPlayHurtReactionDelay: hurt, a How To Play player with a scripted reaction counts to it
static void updateHowToPlayHurtReactionDelay(Player* p, float dt)
{
	if (p->htp.hasBeenHurt && (p->htp.escapeRollOnHit || p->htp.wakeUpRollOnHit || p->htp.quickStandOnHit))
		p->htp.hurtReactionDelayTimer += dt;
}

// Player.ShouldStartRollReaction (ShouldEscapeRoll, ShouldWakeUpRoll) / ShouldQuickStand: the button, or How To Play's
// scripted reaction a moment after the hit
#define HOWTOPLAY_REACTION_DELAY 0.15f
static bool shouldRollReaction(Player* p, bool howToPlayFlag)
{
	return !charIsDead(&p->c) && (shouldBackflip(p) || (howToPlayFlag && p->htp.hurtReactionDelayTimer >= HOWTOPLAY_REACTION_DELAY));
}
static bool shouldEscapeRoll(Player* p) { return shouldRollReaction(p, p->htp.escapeRollOnHit); }
static bool shouldWakeUpRoll(Player* p) { return shouldRollReaction(p, p->htp.wakeUpRollOnHit); }
static bool shouldQuickStand(Player* p)
{
	return !charIsDead(&p->c) && !mutApplied(p) && !p->isDoingQuickStand &&
	       (shouldJump(p) || (p->htp.quickStandOnHit && p->htp.hurtReactionDelayTimer >= HOWTOPLAY_REACTION_DELAY));
}

// Player.StartRollReaction (StartEscapeRoll and StartWakeUpRoll): message 31, then the roll (How To Play's scripted
// one: invincible, after a dramatic pause)
static void startRollReaction(Ctx* c, bool howToPlayFlag)
{
	Player* p = c->p;
	if (howToPlayFlag)
		p->htp.invincibility = true;
	challengesPlayerAction(S(p), "EscapeRoll");
	if (howToPlayFlag) {
		p->htp.dramaticPauseNextState = PLAYER_STATE_ROLL;
		changeState(c, PLAYER_STATE_HOWTOPLAY_DRAMATIC_PAUSE);
	} else {
		changeState(c, PLAYER_STATE_ROLL);
	}
}
static void startEscapeRoll(Ctx* c) { startRollReaction(c, c->p->htp.escapeRollOnHit); }
static void startWakeUpRoll(Ctx* c) { startRollReaction(c, c->p->htp.wakeUpRollOnHit); }

static void startQuickStand(Ctx* c)
{
	Player* p = c->p;
	if (p->htp.quickStandOnHit)
		p->htp.invincibility = true;
	challengesPlayerAction(S(p), "QuickStand"); // (message 31)
	if (animIs(p, "KnockdownDown"))
		playAnimation(p, "KnockdownGetup", false, gSettings.quickStandAnimationSpeedMultiplier);
	else
		charSetAnimationSpeed(&p->c, gSettings.quickStandAnimationSpeedMultiplier);
	clearActionBackBuffers(p);
	p->isDoingQuickStand = true;
	if (p->htp.quickStandOnHit) {
		p->htp.dramaticPauseNextState = PLAYER_STATE_GET_UP;
		changeState(c, PLAYER_STATE_HOWTOPLAY_DRAMATIC_PAUSE);
	} else {
		changeState(c, PLAYER_STATE_GET_UP);
	}
}

// Player.PlayRandomHitstunAnim
static void playRandomHitstunAnim(Player* p)
{
	int n = sceneRandomInt(p->c.scene, "Player.PlayRandomHitstunAnim", 1, 3);
	if ((double)p->c.hurtDuration < 0.4)
		playAnimation(p, n == 2 ? "Hitstun2" : n == 3 ? "HitstunStomachLight" : "Hitstun1", false, 1);
	else
		playAnimation(p, n == 2 ? "Hitstun2Heavy" : n == 3 ? "HitstunStomach" : "Hitstun1Heavy", false, 1);
}

static void stateHurt(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		ch->speed = (Vec3){ 0, 0, 0 };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(ch) };
		charStartNormalHit(ch, ch->scene, false);
		p->actionBuffers[BUFFER_BACKFLIP] = 0;
		p->actionBuffers[BUFFER_SPECIAL] = 0;
		SceneObject* inst = attackResultInstigator(&ch->currentHit);
		if (ch->previousState == 40) {
			charFaceObject(ch, inst);
		} else if (ch->currentHit.valid && inst) {
			const DamageInfo* d = &ch->currentHit.damage;
			int reaction = d->attack ? d->attack->hitDirectionType : HIT_DIR_RELATIVE_TO_PIVOT;
			int n = -charHitDirection(reaction, inst, &ch->obj, (int)signf(ch->currentHit.normal.x));
			ch->localTimer = ch->hurtDuration;
			if (n == hValue(p)) {
				if (ch->currentHit.result == RESULT_POKE_HURT)
					playAnimation(p, "HitstunStomachLight", false, 1);
				if (d->valid && d->damageType == DAMAGE_STOMACH)
					playAnimation(p, "HitstunStomach", false, 1);
				else
					playRandomHitstunAnim(p);
			} else {
				playAnimation(p, "HitstunHitfrombehind", false, 1);
			}
			if (charIsFrozen(ch))
				charSetPaused(ch, true);
		}
		break;
	}
	case STEP_TICK: {
		charUpdateNormalHit(ch, ch->scene, dt);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		updateHowToPlayHurtReactionDelay(p, dt);
		if (charIsFrozen(ch))
			break;
		ch->localTimer -= dt;
		if (ch->localTimer <= 0) {
			if (!doSprintCheck(c, moving))
				selectMovementState(c, true);
		} else if (shouldEscapeRoll(p)) {
			startEscapeRoll(c);
		} else if (shouldSpecialAttack(p, true)) {
			if (specialPorted(p, PLAYER_STATE_SPECIAL_ATTACK) && tryStartAttack(p, TCHR_ATTACK_SPECIAL))
				changeState(c, PLAYER_STATE_SPECIAL_ATTACK);
		} else if (shouldTaunt(p)) {
			if (canUseRadicalMode(p))
				changeState(c, PLAYER_STATE_RADICAL_MODE_START);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		charStopNormalHit(ch, false);
		break;
	}
	if (mutApplied(p)) // (PlayerMutation.OnStateHurt)
		mutOnStateHurt(p, step);
}

// Player.StateDizzy: stunned (a blinding flash); stars until the time's up, then back to it
static void stateDizzy(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		playAnimation(p, "HitstunDizzyStart", false, 1);
		int ai = animFind(ch->anim.set, "HitstunDizzyEnd");
		float end = 0;
		if (ai >= 0) { // (GetAnimationDuration)
			const TanmAnim* an = &ch->anim.set->anims[ai];
			for (int k = 0; k < an->frameCount; k++)
				end += ch->anim.set->frames[an->firstFrame + k].duration;
		}
		ch->localTimer = p->dizzyDuration - end;
		charStartNormalHit(ch, ch->scene, false);
		if (!isOnGround(p)) {
			ch->speed = (Vec3){ 0, 0, 0 };
			ch->accel = (Vec3){ 0, 0, charGravityAccel(ch) };
			ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(ch) };
		}
		p->isSprintJump = false;
		p->isSuperJump = false;
		break;
	}
	case STEP_TICK:
		scenePlaySound(ch->scene, "Player_KnockdownStun_Loop");
		if (isOnGround(p)) {
			ch->speed = (Vec3){ 0, 0, 0 };
			ch->accel = (Vec3){ 0, 0, charGravityAccel(ch) };
			ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(ch) };
		}
		charUpdateNormalHit(ch, ch->scene, dt);
		if (ch->anim.finished && animIs(p, "HitstunDizzyStart"))
			playAnimation(p, "HitstunDizzyLoop", false, 1);
		ch->localTimer -= dt;
		if (!(ch->localTimer <= 0))
			break;
		if (!animIs(p, "HitstunDizzyEnd")) {
			if (charIsDead(ch))
				changeState(c, PLAYER_STATE_KNOCKDOWN_FALL);
			else
				playAnimation(p, "HitstunDizzyEnd", false, 1);
		} else if (ch->anim.finished) {
			selectMovementState(c, true);
		}
		break;
	case STEP_DESTRUCTOR:
		charStopNormalHit(ch, false);
		break;
	}
}

static void stateKnockdownFall(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		playAnimation(p, "KnockdownUp", false, 1);
		charStartKnockdownHit(ch, ch->scene);
		ch->canBeHurt = false;
		ch->isWaitingForCollisionUpdate = true;
		p->isDoingQuickStand = false;
		ch->hasSpawnedLandingDust = false;
		p->knockdownEscapeRollWindowTimer = gSettings.rollFromKnockdownDuration;
		charEnableFallOffBottomIfKO(ch);
		scenePlaySound(S(p), p->pf->infoKnockDownSound);
		break;
	case STEP_TICK: {
		charUpdateKnockdownHit(ch, ch->scene, dt);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (!ch->hasStartedHitReaction)
			return;
		if (ch->isWaitingForCollisionUpdate) {
			ch->isWaitingForCollisionUpdate = false;
			return;
		}
		updateHowToPlayHurtReactionDelay(p, dt);
		if (p->knockdownEscapeRollWindowTimer > 0 && shouldEscapeRoll(p))
			startEscapeRoll(c);
		p->knockdownEscapeRollWindowTimer -= dt;
		if (isOnGround(p)) {
			if (!ch->hasSpawnedLandingDust) {
				spawnEnvFX(p, "Dustjumplanding", -0.1f, ch->obj.flipped);
				ch->hasSpawnedLandingDust = true;
			}
			if (p->damageOnLand) { // (a throw's damage, on landing)
				charHurtDirect(ch, (int)p->landDamage);
				p->damageOnLand = false;
				p->landDamage = 0;
			}
			updateHowToPlayHurtReactionDelay(p, dt); // (again)
			if (shouldQuickStand(p)) {
				startQuickStand(c);
				return;
			}
			if (!ch->hasBounced && !p->isDoingQuickStand && !mutApplied(p)) {
				charStartKnockdownBounce(ch, ch->scene, true);
				playAnimation(p, charIsDead(ch) && !hasOtherPlayerToReviveMe(p) ? "KnockdownKoBounce" : "KnockdownBounce", false, 1);
				break;
			}
			if (shouldWakeUpRoll(p)) {
				startWakeUpRoll(c);
				return;
			}
			if (!ch->anim.finished && !mutApplied(p))
				break;
			if (charIsDead(ch) && mutApplied(p)) {
				notifyDeactivateMutation(p, true);
				return;
			}
			changeState(c, charIsDead(ch) ? koState(p) : PLAYER_STATE_GET_UP);
			return;
		}
		if (ch->speed.z <= 0 && animIs(p, "KnockdownUp"))
			playAnimation(p, "KnockdownFall", false, 1);
		break;
	}
	case STEP_POSTTICK:
		charPostUpdateKnockdownHit(ch, ch->scene, dt);
		break;
	case STEP_DESTRUCTOR:
		charStopKnockdownHit(ch);
		charSetAnimationSpeed(ch, 1);
		ch->canBeHurt = true;
		break;
	}
	if (mutApplied(p))
		mutOnStateKnockdownFall(p, step);
}

static void stateGetUp(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		charStartIdleMovement(ch);
		if (mutApplied(p)) { // (the mutation's animator)
			Animator* ma = &p->mutation.anim;
			if (p->isDoingQuickStand) {
				animatorSetAnim(ma, animFind(ma->set, p->mutation.info->getUpAnim));
				ma->playSpeed = gSettings.quickStandAnimationSpeedMultiplier;
			} else {
				animatorSetAnim(ma, animFind(ma->set, p->mutation.info->downAnim));
			}
		} else if (p->isDoingQuickStand) {
			playAnimation(p, "KnockdownGetup", false, gSettings.quickStandAnimationSpeedMultiplier);
		} else {
			playAnimation(p, "KnockdownDown", false, 1);
		}
		setupCheckHeavyAttack(c);
		break;
	case STEP_TICK: {
		Animator* an = mutApplied(p) ? &p->mutation.anim : &ch->anim;
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		updateHowToPlayHurtReactionDelay(p, dt);
		if (shouldWakeUpRoll(p)) {
			startWakeUpRoll(c);
			return;
		}
		if (shouldQuickStand(p)) {
			startQuickStand(c);
		} else if (an->finished) {
			extern int strcasecmp(const char*, const char*);
			if (!strcasecmp(animatorName(an), mutApplied(p) ? p->mutation.info->downAnim : "KnockdownDown")) {
				if (mutApplied(p)) {
					animatorSetAnim(an, animFind(an->set, p->mutation.info->getUpAnim));
					an->playSpeed = p->isDoingQuickStand ? gSettings.quickStandAnimationSpeedMultiplier : 1;
				} else {
					playAnimation(p, "KnockdownGetup", false, p->isDoingQuickStand ? gSettings.quickStandAnimationSpeedMultiplier : 1);
				}
			} else if (!checkHeavyAttack(c, dt, false, false) && !doSprintCheck(c, moving)) {
				selectMovementState(c, true);
			}
		}
		break;
	}
	case STEP_DESTRUCTOR:
		ch->isInvulnerable = true;
		p->invulnerabilityTimer = gSettings.playerGetUpInvulnerabilityDuration;
		break;
	}
	if (mutApplied(p))
		mutOnStateGetUp(p, step);
}

static void stateRoll(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		float n = (float)-hValue(p);
		Vec2 d = getDirection(c);
		if (d.x != 0)
			n = d.x;
		ch->speed = (Vec3){ 0, 0, 0 };
		ch->accel = (Vec3){ gSettings.rollAcceleration, 0, charGravityAccel(ch) };
		ch->maxSpeed = (Vec3){ gSettings.rollSpeed * n, 0, charGravityMax(ch) };
		playAnimation(p, (float)hValue(p) == n ? "Rollforward" : "Rollbackward", false, 1);
		ch->canBeHurt = false;
		setupCheckHeavyAttack(c);
		dashSparks(p, ch->obj.flipped, VEHICLE_SPARK_START);
		break;
	}
	case STEP_TICK: {
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (ch->anim.finished) {
			if (onGround(p)) {
				if (!checkHeavyAttack(c, dt, false, false) && !doSprintCheck(c, moving))
					selectMovementState(c, true);
			} else {
				changeState(c, PLAYER_STATE_FALL);
			}
		}
		if (!ch->stateChanged)
			dashSparks(p, ch->obj.flipped, VEHICLE_SPARK_LOOP);
		break;
	}
	case STEP_DESTRUCTOR:
		dashSparks(p, ch->obj.flipped, VEHICLE_SPARK_END);
		ch->canBeHurt = true;
		break;
	}
}

// FSM.ChangeState (Character's FSM runs the player's states through cvtRunState).
static void changeState(Ctx* c, uint8_t state) { charChangeState(&c->p->c, c->p->c.scene, state); }

static void cvtRunState(Character* ch, Scene* s, uint8_t state, int step, float dt)
{
	(void)s;
	Ctx c = ctxOf((Player*)ch);
	runState(&c, state, step, dt);
}

// ---- Character hooks ----

static void cvtPlayAnimation(Character* ch, const char* name, bool keepFrame, float speed)
{
	playAnimation((Player*)ch, name, keepFrame, speed);
}

static void cvtTickComponents(Character* ch, float dt)
{
	Player* p = (Player*)ch;
	// OverlayComponent.Tick: Mondo's skateboard runs while he's visible (and it isn't paused, even hidden); Karai's
	// lightning mode overlay the same
	if ((isMondo(p) || p->chr->kind == TCHR_KIND_KARAI) && ch->visible)
		animatorTick(&p->underlay, dt);
}

// Karai's _overlay (OverlayComponent "LightningMode overlay": her own set, drawn just behind her; the player's underlay
// animator, which Mondo's skateboard uses): Play (shown, from its start) and Stop (hidden)
static void karaiOverlayPlay(Player* p, const char* name)
{
	int a = p->underlay.set ? animFind(p->underlay.set, name) : -1;
	if (a < 0)
		return;
	animatorSetAnim(&p->underlay, a);
	animatorReplay(&p->underlay);
	p->underlay.paused = false;
	p->underlayVisible = true;
	p->underlayOver = false;
}

static void karaiOverlayStop(Player* p)
{
	animatorStop(&p->underlay);
	p->underlayVisible = false;
}

// Player.Paused: the VFX layer pauses with the player while it shows.
static void cvtSetPaused(Character* ch, bool paused)
{
	Player* p = (Player*)ch;
	if (mutApplied(p))
		p->mutation.anim.paused = paused;
	if (p->vfxLayer.visible)
		p->vfxLayer.paused = paused;
	if (isMondo(p))
		p->underlay.paused = paused; // (Character.Paused: every component, Mondo's skateboard too)
}

static void underlayEvent(void* ctx, const Animator* a, const char* event)
{
	Player* p = ctx;
	// (AnimatedGameObject.AnimationMessageReceived with the underlay's animator: its SpawnFX at its anchors,
	// such as Mondo's skateboard fumes)
	fxSpawnFromMessage(p->c.scene, event, p->c.obj.pos, a, p->c.obj.flipped, p->c.obj.flipped);
	onAnimationEvent(&p->c, p->c.scene, event);
}

static const char* cvtIdleAnim(const Character* ch) { return ((const Player*)ch)->chr->idleAnim; }
static bool cvtIsInStateKO(const Character* ch) { return ch->state == 62 || ch->state == 63; }
static bool cvtIsInStateKnockdown(const Character* ch) { return ch->state == 38; }
static bool cvtIsInStateHurt(const Character* ch) { return ch->state == 37; }
static bool cvtFalse(const Character* ch) { (void)ch; return false; }
static bool cvtCanBeFrozen(const Character* ch) { return ch->canCurrentlyBeFrozen; }
static bool cvtCanCurrentlyDoDamage(const Character* ch)
{
	const Player* p = (const Player*)ch;
	bool can;
	if (cvtIsInStateKO(ch) || charIsDead(ch))
		can = ch->isThrownByOpponent; // (Character)
	else if (ch->state == PLAYER_STATE_DIVE_KICK || ch->state == PLAYER_STATE_SUPER_DIVE_KICK)
		can = ch->speed.z < 0; // (Player: the dive kicks hurt on the way down)
	else
		can = true;
	if (!can && isCharacter(p, "Usagi")) // (Usagi: her super dive kick's opening attack does too)
		return ch->currentAttack && ch->currentAttack == p->usagiAirSuperDiveKick;
	return can;
}
static void cvtOnAttackAnticEnd(Character* ch, Scene* s) { charOnAttackAnticEnd(ch, s); }
static void cvtOnAttackRecoveryStart(Character* ch, Scene* s) { charOnAttackRecoveryStart(ch, s); }
static void cvtStopAttack(Character* ch, Scene* s, bool cont) { stopAttack((Player*)ch, cont); (void)s; }
static void cvtWallSplat(Character* ch, Scene* s) { (void)ch; (void)s; }
// Player.ProcessAttackResult
static void cvtProcessAttackResult(Character* ch, Scene* s, const AttackResult* r, bool local)
{
	Player* p = (Player*)ch;
	charProcessAttackResult(ch, s, r, local);
	if (attackResultDidDamage(r))
		enemyPlayerDamaged(s);
	Ctx c = ctxOf(p);
	switch (r->result) {
	case RESULT_HURT:
	case RESULT_POKE_HURT:
		changeState(&c, onGround(p) || isInStateGrabReaction(ch) ? PLAYER_STATE_HURT : PLAYER_STATE_KNOCKDOWN_FALL);
		break;
	case RESULT_ARMORED:
		charStartNormalHit(ch, s, true);
		charStartTintedFlash(ch, &gFlashHurt, FLASH_PLAY_ONCE); // (TintedFlashAnimation.HURT)
		charStopNormalHit(ch, true);
		break;
	case RESULT_BLOCKED:
		charStartNormalHit(ch, s, true);
		charStopNormalHit(ch, true);
		break;
	case RESULT_KNOCKDOWN:
		changeState(&c, PLAYER_STATE_KNOCKDOWN_FALL);
		break;
	case RESULT_BURNT:
		changeState(&c, PLAYER_STATE_BURNT_REACTION);
		break;
	case RESULT_ELECTROCUTED:
		changeState(&c, PLAYER_STATE_ELECTROCUTED_REACTION);
		break;
	case RESULT_FROZEN:
	case RESULT_PARADOX_CRYSTAL_FROZEN:
		if (ch->state != PLAYER_STATE_FROZEN_REACTION) // (StartFrozenReaction)
			startFrozenReaction(p, attackResultInstigator(r), r->damage.attack, gSettings.frozenDamageDelay,
			                    gSettings.frozenDamageRepetitions, r->result == RESULT_PARADOX_CRYSTAL_FROZEN);
		break;
	case RESULT_SQUISHED:
		changeState(&c, PLAYER_STATE_SQUISHED);
		break;
	case RESULT_FALL_IN_HOLE:
		changeState(&c, PLAYER_STATE_FALL_IN_HOLE);
		break;
	case RESULT_DIZZY:
		if (mutApplied(p)) { // (a mutation isn't dizzied: just hurt)
			changeState(&c, PLAYER_STATE_HURT);
			break;
		}
		p->dizzyDuration = r->damage.valid ? r->damage.dizzyDuration : gSettings.defaultDizzyDuration;
		changeState(&c, PLAYER_STATE_DIZZY);
		break;
	default:
		break; // (dizziness and the other elemental reactions aren't ported yet)
	}
}

// Player.ComputeMovementSpeedMultiplier (the survival rush aside), and Karai's: her lightning mode's speed.
static void computeMovementSpeedMultiplier(Player* p)
{
	p->movementSpeedMultiplier = 1;
	if (gSurvival && playerHasStatusEffect(p, PLAYER_STATUS_RUSH)) { // (survival's Rush perk: faster with the combo)
		float k = (float)p->comboPoints * gSurvival->data->rushComboPointsFactor, max = gSurvival->data->rushSpeedMultiplierMax;
		p->movementSpeedMultiplier += k < max ? k : max;
	}
	if (p->chr->kind == TCHR_KIND_KARAI && p->lightningModeActive) {
		float k = 1.0f + p->lightningModeValue;
		if (p->movementSpeedMultiplier < k)
			p->movementSpeedMultiplier = k;
	}
}

// Karai.OnComboPointsChanged: a long enough combo starts (or feeds) her lightning mode.
static void karaiOnComboPointsChanged(Player* p, int prev, int now)
{
	if (playerIsMutationApplied(p)) // (none while mutated)
		return;
	int gain = now - prev;
	bool changed = false;
	if (p->lightningModeActive && gain > 0 && (float)now < p->lightningModeComboPointsHigh) {
		float h = p->lightningModeComboPointsHigh + (float)gain;
		p->lightningModeComboPointsHigh = h < (float)gSettings.karaiLightningModeComboPointsMax ? h : (float)gSettings.karaiLightningModeComboPointsMax;
		changed = true;
	} else if (now >= gSettings.karaiLightningModeComboPointsMin) {
		float h = (float)now > p->lightningModeComboPointsHigh ? (float)now : p->lightningModeComboPointsHigh;
		p->lightningModeComboPointsHigh = h < (float)gSettings.karaiLightningModeComboPointsMax ? h : (float)gSettings.karaiLightningModeComboPointsMax;
		changed = true;
	}
	if (changed) {
		p->lightningModeActive = true;
		p->lightningModeValue = p->lightningModeComboPointsHigh * 0.01f * gSettings.karaiLightningModeComboPointsFactor;
		charSetAnimationSpeed(&p->c, 1.0f + p->lightningModeValue);
		computeMovementSpeedMultiplier(p);
	}
}

// The ComboPoints setter: the count restarts its expiry, and the speed follows (Karai's lightning too).
static void setComboPoints(Player* p, int value)
{
	int prev = p->comboPoints;
	// (GamePlayerInfo.ComboPoints: the stage's hit tally and longest streak follow it)
	if (value > prev)
		p->totalHitCount += value - prev;
	if (value > p->longestStreak)
		p->longestStreak = value;
	p->comboPoints = value;
	if (gSurvival) // (the survival context's manager: the Chef perk)
		survivalOnComboPointsChanged(gSurvival, p, p->comboPoints);
	if (p->comboPoints >= 250)
		localAchievement(p, ACH_COWABUNGA);
	p->comboPointsExpirationTimer = gSettings.comboExpirationTime;
	computeMovementSpeedMultiplier(p);
	if (p->chr->kind == TCHR_KIND_KARAI)
		karaiOnComboPointsChanged(p, prev, p->comboPoints);
}

// Player.Hurt: a hit also ends the combo count and empties the ninja power gauge (outside easy).
static bool cvtHurt(Character* ch, Scene* s, const DamageInfo* d)
{
	if (d && d->valid && mutApplied((Player*)ch) && !mutBeforeHurt((Player*)ch)) // (PlayerMutation.BeforeHurt: a counter)
		return false;
	Player* p = (Player*)ch;
	if (p->htp.invincibility || p->postBossInvincibility)
		return false;
	if (playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND) || ch->state == 30 || ch->state == 87 || ch->state == 88)
		return false;
	bool hurt = charHurt(ch, s, d);
	if (hurt) {
		setComboPoints(p, 0);
		if (s->difficulty != 0) // (kept on easy)
			setNP(p, 0);
		p->htp.hasBeenHurt = true;
		if (d && d->valid) { // (a DamageInfoEx's: GetDamage, the setter clamping the total to 0..999999)
			int total = p->totalDamageTaken + (int)charGetDamage(d, ch);
			p->totalDamageTaken = total < 0 ? 0 : total > 999999 ? 999999 : total;
		}
		if (ch->state == PLAYER_STATE_TAUNT) // (still in it: the hurt state comes next)
			localAchievement(p, ACH_COME_ON);
		if (playerHasStatusEffect(p, PLAYER_STATUS_ULTRA_RAD)) { // (message 143: hurt, the Ultra Rad perk is lost)
			removeStatusEffect(p, PLAYER_STATUS_ULTRA_RAD);
			p->radicalModeTimer = 0.0001f;
			if (gSurvival)
				survivalRemoveUltraRadFrom(gSurvival, p);
		}
	}
	return hurt;
}

// Player.GetAttackAnimator / GetAttackBox's: the mutation's animator in its states
static Animator* cvtAttackAnimator(Character* ch, const AttackStats* a)
{
	(void)a;
	Player* p = (Player*)ch;
	return mutShowsAnimator(p) ? &p->mutation.anim : &ch->anim;
}

static const Animator* cvtOwnBoxAnimator(const Character* ch)
{
	const Player* p = (const Player*)ch;
	return mutShowsAnimator(p) ? &p->mutation.anim : NULL;
}

static const CharacterVT playerVT = {
	.runState = cvtRunState,
	.processAttackResult = cvtProcessAttackResult,
	.onAttackAnticEnd = cvtOnAttackAnticEnd,
	.onAttackRecoveryStart = cvtOnAttackRecoveryStart,
	.stopAttack = cvtStopAttack,
	.hurt = cvtHurt,
	.onAnimationEvent = onAnimationEvent,
	.wallSplat = cvtWallSplat,
	.idleAnim = cvtIdleAnim,
	.isInStateKO = cvtIsInStateKO,
	.isInStateKnockdown = cvtIsInStateKnockdown,
	.isInStateHurt = cvtIsInStateHurt,
	.canWallSplat = cvtFalse,
	.canBeFrozen = cvtCanBeFrozen,
	.canCurrentlyDoDamage = cvtCanCurrentlyDoDamage,
	.isInSynchronizedAttackAsVictim = cvtFalse,
	.playAnimation = cvtPlayAnimation,
	.tickComponents = cvtTickComponents,
	.setPaused = cvtSetPaused,
	.canCurrentlyBeGrabbed = cvtCanCurrentlyBeGrabbed,
	.stopGrab = cvtStopGrab,
	.stopGrabReaction = cvtStopGrabReaction,
	.startGrabReaction = cvtStartGrabReaction,
	.onAttackOutcome = cvtOnAttackOutcome,
	.attackAnimator = cvtAttackAnimator,
	.ownBoxAnimator = cvtOwnBoxAnimator,
	.ownBoxFlipped = cvtOwnBoxFlipped,
};

// ---- Setup ----

static float sceneRandom(void* ctx, float min, float max)
{
	Player* p = ctx;
	return sceneRandomFloat(p->c.scene, "Player.StateIdle", min, max);
}

static void objPreTick(SceneObject* o, Scene* s);
static void objTick(SceneObject* o, Scene* s, float dt);
static void objPostTick(SceneObject* o, Scene* s, float dt);
static void objVisibility(SceneObject* o, Scene* s);
static void objTickFreezeFrame(SceneObject* o, Scene* s, float dt);

// ---- The level complete's award (GameInfo) ----

void (*gLevelCompleteInfoHook)(const Scene* s);

// GameInfo.AWARD_RANK_INFO: the stat each award ranks players by (an int, a float or a bool), the greatest's (the
// pacifist teammate's: the least's)
typedef struct {
	enum { RANK_INT, RANK_FLOAT, RANK_BOOL } kind;
	int   i;
	float f;
} AwardRank;

static AwardRank awardRank(const Player* p, int type)
{
	switch (type) {
	case AWARD_MOST_ENEMIES_DEFEATED:
	case AWARD_MOST_PACIFIST_TEAMMATE:     return (AwardRank){ RANK_INT, p->enemiesDefeated, 0 };
	case AWARD_FINAL_HIT_ON_BOSS:          return (AwardRank){ RANK_BOOL, p->finalHitOnBoss, 0 };
	case AWARD_MOST_TIME_IN_AIR:           return (AwardRank){ RANK_FLOAT, 0, p->timeInAir };
	case AWARD_MOST_TIME_SPRINTING:        return (AwardRank){ RANK_FLOAT, 0, p->timeSprinting };
	case AWARD_MOST_TIME_DODGING:          return (AwardRank){ RANK_FLOAT, 0, 0 }; // (TimeDodging: nothing adds to it)
	case AWARD_MOST_ENEMIES_THROWN:        return (AwardRank){ RANK_INT, p->enemiesThrown, 0 };
	case AWARD_MOST_DAMAGE_TAKEN:          return (AwardRank){ RANK_INT, p->totalDamageTaken, 0 };
	case AWARD_MOST_PICKUPS_COLLECTED:     return (AwardRank){ RANK_INT, p->totalPickupsCollected, 0 };
	case AWARD_MOST_TIME_SPENT_MEDITATING: return (AwardRank){ RANK_FLOAT, 0, p->totalTimeIdle };
	default:                               return (AwardRank){ RANK_INT, p->totalDestroyedObjects, 0 };
	}
}

// GameInfo.IsValidAwardRank: the greatest's needs more than 0 (true); the least's, any
static bool awardRankValid(int type, const Player* p)
{
	if (!p)
		return false;
	if (type == AWARD_MOST_PACIFIST_TEAMMATE)
		return true;
	AwardRank r = awardRank(p, type);
	return r.kind == RANK_FLOAT ? r.f > 0 : r.i > 0;
}

// IComparable.CompareTo (int's, bool's, float's: NaN below everything)
static int rankCompareTo(AwardRank a, AwardRank b)
{
	if (a.kind == RANK_FLOAT) {
		if (a.f < b.f)
			return -1;
		if (a.f > b.f)
			return 1;
		if (a.f == b.f)
			return 0;
		return isnan(a.f) ? (isnan(b.f) ? 0 : -1) : 1;
	}
	return a.i < b.i ? -1 : a.i > b.i ? 1 : 0;
}

// GameInfo.CompareAwardRank
static int compareAwardRank(int type, const Player* a, const Player* b)
{
	if (!a || !b)
		return -1;
	int c = rankCompareTo(awardRank(a, type), awardRank(b, type));
	return type == AWARD_MOST_PACIFIST_TEAMMATE ? -c : c;
}

// GameInfo.IsValidAwardType: some player in the scene can have it
static bool awardTypeValid(const Scene* s, int type)
{
	for (int i = 0; i < sceneSessionPlayers(s); i++) // (PlayerManager's players)
		if (awardRankValid(type, scenePlayerById(s, sceneSessionId(s, i))))
			return true;
	return false;
}

void playersCreateLevelCompleteInfo(Scene* s)
{
	int n = sceneSessionPlayers(s);
	// PickAward: the valid award nearest a random number (an earlier one on a tie)
	int random = sceneRandomInt(s, "GameInfo.PickAward", 0, 10);
	int award = AWARD_COUNT;
	for (int t = 0; t < AWARD_COUNT; t++)
		if (awardTypeValid(s, t) && (award == AWARD_COUNT || abs(t - random) < abs(award - random)))
			award = t;
	// PickAwardWinner: the best rank; a tie goes against the winner so far when it's nearer the tie-breaker's index
	int winner = -1;
	if (award != AWARD_COUNT) {
		int tieBreaker = sceneRandomInt(s, "GameInfo.PickAwardWinner", 0, n - 1);
		const Player* best = NULL;
		int bestIndex = -1;
		for (int i = 0; i < n; i++) {
			const Player* p = scenePlayerById(s, sceneSessionId(s, i));
			if (!p || !awardRankValid(award, p))
				continue;
			bool take = true;
			if (best) {
				int c = compareAwardRank(award, best, p);
				if (c == 0) {
					int a = abs(bestIndex - tieBreaker), b = abs(i - tieBreaker);
					c = a < b ? -1 : a > b ? 1 : 0;
				}
				take = c < 0;
			}
			if (take) {
				best = p;
				bestIndex = i;
			}
		}
		winner = best ? best->playerId : -1;
	}
	// GetTotalHitCount, GetLongestHitStreakInfo, and each player's KOs
	s->levelCompleteInfo = true;
	s->levelCompleteTime = s->timeInStage;
	s->levelCompleteAward = award;
	s->levelCompleteAwardWinner = winner;
	s->levelCompleteHits = 0;
	s->levelCompleteStreak = 0;
	s->levelCompleteStreakWinners = 0;
	for (int i = 0; i < SCENE_MAX_PLAYERS; i++)
		s->levelCompleteKOs[i] = -1;
	for (int i = 0; i < n; i++) {
		int id = sceneSessionId(s, i);
		const Player* p = scenePlayerById(s, id);
		if (!p)
			continue;
		s->levelCompleteHits += p->totalHitCount;
		if (p->longestStreak > s->levelCompleteStreak) {
			s->levelCompleteStreak = p->longestStreak;
			s->levelCompleteStreakWinners = (uint8_t)(1u << id);
		} else if (p->longestStreak == s->levelCompleteStreak && s->levelCompleteStreak > 0) {
			s->levelCompleteStreakWinners |= (uint8_t)(1u << id);
		}
		if (id < SCENE_MAX_PLAYERS)
			s->levelCompleteKOs[id] = p->enemiesDefeated;
	}
	if (gLevelCompleteInfoHook)
		gLevelCompleteInfoHook(s);
}

// Player.OnLevelCompleted: the level's reward (story: for each life left; arcade: the difficulty's), the award's bonus
// to its winner, then celebrate (with the voice: the award's winner; no award, the local host player).
static void onLevelCompleted(Player* p, Scene* s)
{
	s->levelCompleted = true;
	if (!s->levelCompleteInfo) // (survival's message: none made)
		s->levelCompleteTime = s->timeInStage;
	int difficulty = s->difficulty < 0 ? 0 : s->difficulty > 2 ? 2 : s->difficulty;
	// (survival: GameMode.Survival has no level reward, and SurvivalManager sends message 74 without the info, so no
	// award either: an arena's clear scores nothing)
	if (!gSurvival) {
		if (s->story) // (a point reward for each life left)
			playerIncrementScore(p, gSettings.levelCompleteScorePerLifeReward * p->lifeCount);
		else
			playerIncrementScore(p, gSettings.arcadeLevelCompleteScoreReward[difficulty]);
	}
	if (s->levelCompleteInfo && s->levelCompleteAward != AWARD_COUNT && s->levelCompleteAwardWinner == p->playerId)
		playerIncrementScore(p, gSettings.specialRewardScoreBonus);
	p->shouldCelebrate = true;
	if (s->levelCompleteInfo && s->levelCompleteAwardWinner >= 0)
		p->shouldCelebrateWithVO = p->playerId == s->levelCompleteAwardWinner;
	else
		p->shouldCelebrateWithVO = p->playerId == 0; // (PlayerManager.LocalHostPlayer: P1's, on both systems)
}

// The HUD over the player, as Player.Tick keeps it: the 1-UP's time, the special attack reminder (stage 1 and 2's:
// after a while with a stack, blinking in and out), the spawn ID bubble's time while in control, and the score popups.
static void tickHUD(Player* p, float dt)
{
	// (NinjaPowerStackCount's setter: losing a stack, or having one, starts the reminder's wait over)
	if (p->ninjaPowerStacks < p->hudLastNinjaPowerStacks ||
	    (p->ninjaPowerStacks != p->hudLastNinjaPowerStacks && p->ninjaPowerStacks == 1))
		p->specialAttackReminderDelayTimer = gSettings.specialAttackReminderInitialDelay;
	p->hudLastNinjaPowerStacks = p->ninjaPowerStacks;
	if (p->hudOneUpTimer > 0)
		p->hudOneUpTimer -= dt;
	// (_showReviveInstigatorHUD: standing or walking with a downed player in reach to revive, or reviving one)
	p->showReviveInstigatorHUD = ((p->c.state == PLAYER_STATE_IDLE || p->c.state == PLAYER_STATE_WALK) && findPlayerToRevive(p)) ||
	                             (p->c.state == PLAYER_STATE_REVIVE && p->reviveTarget);
	// UpdateSpecialAttackReminder (none with the button mash, the revive's bubble or button over it)
	p->showSpecialAttackReminderHUD = false;
	if (playerNinjaPowerStackCount(p) > 0 && !charIsDead(&p->c) && !p->buttonMashVisible && !p->reviveAnimVisible &&
	    !p->showReviveInstigatorHUD) {
		p->specialAttackReminderDelayTimer -= dt;
		if (p->specialAttackReminderDelayTimer <= 0) {
			p->specialAttackReminderShowTimer += dt;
			float duration = gSettings.specialAttackReminderDuration, interval = gSettings.specialAttackReminderBlinkInterval;
			if (p->specialAttackReminderShowTimer >= duration) {
				p->specialAttackReminderShowTimer = 0;
				p->specialAttackReminderDelayTimer = gSettings.specialAttackReminderRepeatDelay;
			}
			float t = p->specialAttackReminderShowTimer;
			bool on = false;
			if (t >= gSettings.specialAttackReminderBlinkInDuration) {
				if (t < duration - gSettings.specialAttackReminderBlinkOutDuration)
					on = true;
				else if (interval > 0 && fmodf(duration - t, interval * 2) < interval)
					on = true;
			} else if (interval > 0 && fmodf(t, interval * 2) < interval) {
				on = true;
			}
			// (only on the first two stages)
			if (on && p->c.scene->stageNumber >= 1 && p->c.scene->stageNumber <= 2)
				p->showSpecialAttackReminderHUD = playerHasControl(p) && p->c.state != PLAYER_STATE_GRAB_REACTION &&
				                                  playerCanBeAttacked(p);
		}
	}
	if (playerHasControl(p))
		p->hudSpawnIDShowTimer += dt;
	for (int i = p->scorePopupCount - 1; i >= 0; i--) {
		p->scorePopups[i].timer -= dt;
		if ((p->scorePopups[i].type == 1 && !playerHasStatusEffect(p, PLAYER_STATUS_INFINITE_NINJA_POWER)) ||
		    p->scorePopups[i].timer <= 0) {
			memmove(&p->scorePopups[i], &p->scorePopups[i + 1], (size_t)(p->scorePopupCount - i - 1) * sizeof(p->scorePopups[0]));
			p->scorePopupCount--;
		}
	}
}

// HealthBlinkPlayer.Tick: at low health (and in control) the player pulses red, looping, unless another flash is
// showing; back above it (or out of control), the pulse stops.
static void tickHealthBlink(Player* p)
{
	uint8_t st = p->c.state;
	bool hasControl = p->c.obj.active && p->c.hp > 0 && st != PLAYER_STATE_WAIT_FOR_GAME_LOAD && st != 64 && st != 88 &&
	                  st != PLAYER_STATE_LEVEL_CELEBRATION;
	float hpRatio = p->c.maxHP == 0 ? 0 : (float)p->c.hp / (float)p->c.maxHP;
	bool low = hasControl && hpRatio <= gSettings.playerHealthBlinkHPRatio && gPlayerHealthBlink.count > 0;
	TintedFlash* f = &p->c.flash;
	bool blinking = f->active && f->anim == &gPlayerHealthBlink;
	if (low && !f->active)
		charStartTintedFlash(&p->c, &gPlayerHealthBlink, FLASH_LOOP);
	else if (!low && blinking)
		playerStopTintedFlash(p); // StopTintedFlashEffect
}

// Player.ProcessMessage: a cutscene that locks the players started (find it), or the lock ended; its own killing
// blow on a breakable that shoots on its death (a trap set off).
static void objMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	Player* p = (Player*)o;
	if (message == MSG_ATTACK_RESULT) { // (27: AttackResultExtraInfo, KillingBlow the victim dead)
		const AttackResult* r = param;
		if (r && r->damage.valid && r->damage.owner == &p->c.obj && r->victim && r->victim->kind == OBJ_BREAKABLE &&
		    sender == r->victim && charIsDead((const Character*)r->victim)) {
			const Breakable* b = (const Breakable*)r->victim;
			if (b->attackOnDeath && b->attackOnDeath->cls == ATTACK_CLASS_PROJECTILE) // (ShootsProjectileOnDeath)
				scenePlaySound(s, p->pf->infoActivateTrapSound);
		}
		return;
	}
	if (message == MSG_CUTSCENE_LOCK)
		detectCutsceneLock(p);
	else if (message == MSG_CUTSCENE_UNLOCK)
		p->currentCutscene = NULL;
	else if (message == MSG_LEVEL_COMPLETE) {
		// (survival: a player waiting for a revive is back up at once, Player.InstantRevive: the revive's effect, its HP
		// up by RevivedHP, idle)
		if (gSurvival && p->c.state == PLAYER_STATE_KO_BNO) {
			spawnFXAt(p, gSettings.reviveFXPath, p->pf->reviveFXOffset[0], p->pf->reviveFXOffset[1], p->pf->reviveFXOffset[2]);
			setPlayerHP(p, p->c.hp + gSettings.revivedHP);
			Ctx c = ctxOf(p);
			changeState(&c, PLAYER_STATE_IDLE);
		}
		onLevelCompleted(p, s);
	}
	else if (message == MSG_BOSS_STARTED)
		p->postBossInvincibility = false;
	else if (message == MSG_BOSS_DEFEATED)
		p->postBossInvincibility = true;
}

void playerCutscenePlayAnimation(Player* p, const char* anim) { playAnimation(p, anim, false, 1); }

void playerLinkMessages(Player* p)
{
	sceneLink(p->c.scene, MSG_CUTSCENE_LOCK, &p->c.obj);
	sceneLink(p->c.scene, MSG_CUTSCENE_UNLOCK, &p->c.obj);
	sceneLink(p->c.scene, MSG_LEVEL_COMPLETE, &p->c.obj);
	sceneLink(p->c.scene, MSG_BOSS_STARTED, &p->c.obj);
	sceneLink(p->c.scene, MSG_BOSS_DEFEATED, &p->c.obj);
	sceneLink(p->c.scene, MSG_ATTACK_RESULT, &p->c.obj);
}

static const ObjectVT playerObjVT = {
	.message = objMessage,
	.preTick = objPreTick,
	.tick = objTick,
	.postTick = objPostTick,
	.updateVisibility = objVisibility,
	.tickFreezeFrame = objTickFreezeFrame,
};

// The class settings Character needs, from the character data.
static void fillClass(CharClass* cls, const TchrCharacter* chr)
{
	memset(cls, 0, sizeof(*cls));
	cls->gravityAcceleration = chr->gravityAcceleration;
	cls->gravityMaxSpeed = chr->gravityMaxSpeed;
	cls->jumpGravityAcceleration = chr->jumpGravityAcceleration;
	cls->walkSpeed = chr->walkSpeed;
	strncpy(cls->idleAnim, chr->idleAnim, sizeof(cls->idleAnim) - 1);
	strncpy(cls->turnAnim, chr->turnAnim, sizeof(cls->turnAnim) - 1);
	cls->collisionBox = (BodyBox){ chr->collisionRect[0], chr->collisionRect[1], chr->collisionRect[2], chr->collisionRect[3] };
	cls->cameraMarginX = chr->cameraMarginX;
	cls->cameraMarginY = chr->cameraMarginY;
	cls->vulnerabilityBoxDepth = (Range){ -8, 8 };
	cls->maxHP = 1;
	cls->knockdownImpulseScale = 1;
	cls->pushbackSpeedFactor = 1;
	cls->hurtDurationFactor = 1;
	cls->canKnockdown = true;
	cls->shakeOnHurt = true;
	cls->canCollideWithCamera = true;
	cls->knockdownThreshold = -1;
	cls->juggleHitLimit = -1;
}

void playerInit(Player* p, const TchrCharacter* chr, const TchrSettings* settings, const AnimSet* set,
                const AttackList* attacks, Scene* s, PlayerRandomFn random, void* randomCtx)
{
	memset(p, 0, sizeof(*p));
	p->loadedMutationIndex = p->activeMutationIndex = 255;
	p->chr = chr;
	p->settings = settings;
	p->random = random ? random : sceneRandom;
	p->randomCtx = random ? randomCtx : p;
	gSettings.maxHopStepSize = settings->maxHopStepSize;
	for (int i = 0; i < TCHR_ATTACK_COUNT; i++)
		p->attackStats[i] = (chr->attacks[i].flags & TCHR_ATTACK_PRESENT) && attacks ? attackFind(attacks, chr->attacks[i].name) : NULL;
	fillClass(&p->cls, chr);
	// Player's grab settings until a class is set (the game's defaults).
	p->defaultPf.shoulderThrowAttack = -1;
	p->defaultPf.impulseFactors[0] = p->defaultPf.impulseFactors[1] = 1;
	p->defaultPf.grabRecovery = 0.5f;
	p->pf = &p->defaultPf;
	if (attacks) {
		p->shoulderThrowAttack = attackFind(attacks, "PlayerShoulderThrow");
		p->c.thrownAttack = attackFind(attacks, "PlayerThrownOnOthers"); // (Player.Init: _thrownAttack)
		p->flingSlamAttack = attackFind(attacks, "PlayerFlingSlam");
		// Mona.Init / Karai.Init: their own slams
		if (!strcmp(chr->name, "Mona"))
			p->flingSlamAttack = attackFind(attacks, "MonaFlingSlam");
		else if (chr->kind == TCHR_KIND_KARAI) {
			p->flingSlamAttack = attackFind(attacks, "KaraiFlingSlam");
			p->karaiSlamGroundImpactAttack = attackFind(attacks, "KaraiFlingSlamGroundImpact");
		}
		p->flingTossAttack = attackFind(attacks, "PlayerFlingToss");
		p->suplexAttack = attackFind(attacks, "PlayerSuplex");
	}
	p->c.obj.vt = &playerObjVT;
	p->c.obj.kind = OBJ_PLAYER;
	p->c.obj.name = chr->name;
	p->c.obj.active = p->c.obj.startActive = true;
	charInit(&p->c, &playerVT, &p->cls, set, s);
	p->c.blinkWhenInvulnerable = true; // (Player.Init: it blinks while invulnerable, as after respawning)
	if (chr->kind == TCHR_KIND_KARAI) {
		// Karai's chain: an equipment animator on her own set, with no animation pairs
		charInitEquipment(&p->c, set, NULL, 0);
		animatorStop(&p->c.equip);
	}
	p->c.canStepHop = true;
	p->c.faceRightOnStart = true;
	animatorInit(&p->underlay, set);
	p->underlay.audible = NULL; // (never told its audibility: always audible)
	p->underlay.onEvent = underlayEvent;
	p->underlay.eventCtx = p;
	if (attacks)
		p->superFlyingKickPreAttack = attackFind(attacks, "MondoPreSuperFlyingKick");
	if (attacks)
		p->usagiAirSuperDiveKick = attackFind(attacks, "UsagiAirSuperDiveKick");
	// Player.Init/Reset: the VFX layer uses the player's set, hidden until an animation has an "Fx" one.
	animatorInit(&p->vfxLayer, set);
	p->vfxLayer.audible = NULL; // (never told its audibility: always audible)
	animatorReset(&p->vfxLayer);
	p->vfxLayer.visible = false;
	p->vfxBehind = false;
	ringInit(&p->ring, p);
	sceneAdd(s, &p->c.obj);
	// Player.Reset and what it inherits: the body stops, facing right, with only playfield collision,
	// no buffered input, and the player waits for its player info.
	p->c.accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
	p->c.maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
	p->c.bodyEnabled = true;
	p->c.collisionType = COL_PLAYER;
	p->c.collisionMask = COL_PLAYFIELD;
	p->c.collideWithCameraTop = p->c.collideWithCameraBottom = true;
	p->c.collideWithBoundaryX = p->c.collideWithBoundaryY = true;
	p->c.affectedByPassiveSpeed = true; // (RigidBody.Reset)
	charVehicleReset(&p->c); // (Character.Reset: its starting ride, and its effects allowed)
	// (Character.Reset: _tintedFlashFX.Reset, its Stop: none showing, and interruptible, so the next one starts: the
	// low health blink, the special's flash...)
	flashStop(&p->c.flash);
	// The player's health lives in its player info: an arcade game starts with the game's starting HP.
	p->c.maxHP = gSettings.startingMaxHP > 0 ? gSettings.startingMaxHP : 1;
	p->maxNPStacks = 1; // (an arcade game's: GamePlayerInfo.StartGame)
	p->powerLevel = 0;
	p->unlockedSpecialAir = p->unlockedSpecialDodge = true; // (Player.LoadPlayerInfo in Arcade)
	p->unlockedRadicalMode = false;
	p->powerLevelUps = 0;
	{
		// (an arcade game's: CharacterSelectionPanel sets the lives for the difficulty)
		int difficulty = s->difficulty < 0 ? 0 : s->difficulty > 2 ? 2 : s->difficulty;
		p->lifeCount = gSettings.arcadeStartingLifeCount[difficulty];
	}
	p->c.hp = p->c.maxHP;
	p->c.canBeHurt = true;
	p->c.canDoDamage = true;
	p->c.canCurrentlyBeFrozen = true;
	p->c.visible = true;
	p->attackButtonForceReleaseHold = p->specialButtonForceReleaseHold = true;
	p->smallBiteGrabTimer = 0; // (Player.Reset)
	p->radicalModeTimer = 0;
	p->radicalModeTrailActive = p->radicalModeWaitingToActivate = false;
	memset(&p->radicalHud, 0, sizeof(p->radicalHud)); // (MainHUD's RadicalModeHUD.Reset: hidden)
	p->radicalHud.backgroundShown = 1; // (its box as the menu has it: its color)
	p->damageOnLand = false;
	p->landDamage = 0;
	p->smallBiteImmediateFromSpawn = false;
	setAttackSlot(p, -1);
	ringReset(&p->ring, s);
	p->sfkVictimCount = 0; // (Donatello.Reset: nobody caught)
	p->sfkProjectileCount = 0; // (Splinter.Reset, Karai.Reset)
	p->superDiveKickDunked = false;
	p->underlayVisible = false; // (OverlayComponent.Reset: stopped)
	p->underlay.paused = true;
	p->karaiSpecialProjectileCount = 0;
	p->monaShotFlyingKickLoopProjectile = false; // (Mona.Reset)
	p->movementSpeedMultiplier = 1;
	p->lightningModeActive = false; // (Karai.Reset)
	p->lightningModeComboPointsHigh = 0;
	// (the HUD over it)
	p->hudSpawnIDShowTimer = p->hudOneUpTimer = 0;
	p->scorePopupCount = 0;
	p->showGrabReactionHUD = p->showSpecialAttackReminderHUD = p->showReviveInstigatorHUD = false;
	p->buttonMashVisible = false; // (_buttonMashAnim.Reset, hidden)
	p->specialAttackReminderDelayTimer = gSettings.specialAttackReminderInitialDelay;
	p->specialAttackReminderShowTimer = 0;
	p->hudLastNinjaPowerStacks = p->ninjaPowerStacks;
	p->statusEffectCount = 0; // (ClearStatusEffects)
	p->lastMovementFlip = p->c.obj.flipped;
	if (p->whirlwindFX) {
		p->whirlwindFX->obj.active = false;
		p->whirlwindFX = NULL;
	}
	sceneInvalidate(s, &p->c.obj);
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_WAIT_FOR_GAME_LOAD);
}

void playerSpawn(Player* p, float x, float y, float z, bool forced)
{
	mutSelectStartState(p); // (SelectStartState: a mutation its info has back on)
	p->c.obj.pos = p->c.previousPos = p->climbOutPos = (Vec3){ x, y, z };
	p->climbOutRepositionDelay = 0;
	p->hudSpawnIDShowTimer = 0; // (Player.JustSpawned)
	// Player.SpawnIn at the start of a stage, then SelectStartState.
	float ground = (float)physicsHeightAt(p->c.scene->map, x, y, NULL);
	bool notAtStart = p->c.scene->spawningNotAtStart; // (a player joining or coming back mid-scene)
	p->spawnDroppingIn = (notAtStart || z > ground) && !forced;
	p->cutsceneCollisionsEnabled = true; // (Player.Reset)
	p->hasSandwich = false;
	p->otherSandwich = NULL;
	p->tubularSpinPlayerToThrow = p->tubularSpinThrownPartner = NULL;
	p->canDoTubularSpin = false;
	p->delayedMessageCount = 0;
	detectCutsceneLock(p);
	if (notAtStart && !forced && !p->htp.active && p->pf) // (CharacterCommonInfo.SpawnSound)
		scenePlaySound(p->c.scene, p->pf->infoSpawnSound);
	Ctx c = ctxOf(p);
	if (p->currentCutscene)
		changeState(&c, PLAYER_STATE_CUTSCENE);
	else
		changeState(&c, z > ground ? PLAYER_STATE_FALL : PLAYER_STATE_IDLE);
}

void playerSetInput(Player* p, const PlayerInput* in) { p->in = in; }

bool playerHasControl(const Player* p)
{
	uint8_t st = p->c.state;
	return p->c.obj.active && p->c.hp > 0 && st != PLAYER_STATE_WAIT_FOR_GAME_LOAD && st != 64 && st != 88 && st != 73;
}

bool playerShouldCameraTarget(const Player* p)
{
	if (charIsDead(&p->c) && p->c.state != PLAYER_STATE_KNOCKDOWN_FALL)
		return p->c.state == 63; // CanBeRevived
	return true;
}

bool playerCameraPoint(const Player* p, float* x, float* y)
{
	if (!p->c.obj.active || !playerShouldCameraTarget(p))
		return false;
	*x = p->c.obj.pos.x + (float)(p->c.box.x + p->c.box.w / 2); // (Rectangle.Center)
	*y = p->c.obj.pos.y + (float)(p->c.box.y + p->c.box.h / 2) - p->c.floorHeight;
	return true;
}

void playerSetClass(Player* p, const LvlPlayerClass* pc)
{
	charClassFromLevel(&p->cls, &pc->cls);
	p->pf = &pc->p;
	p->reviveFlash = (FlashAnim){ pc->p.reviveFlash.delay, (uint8_t)pc->p.reviveFlash.mode, pc->p.reviveFlash.count,
	                              (uint8_t(*)[4])pc->p.reviveFlash.colors };
	p->superJumpFlash = (FlashAnim){ pc->p.superJumpFlash.delay, (uint8_t)pc->p.superJumpFlash.mode,
	                                 pc->p.superJumpFlash.count, (uint8_t(*)[4])pc->p.superJumpFlash.colors };
	p->whirlwindFlash = (FlashAnim){ pc->p.whirlwindFlash.delay, (uint8_t)pc->p.whirlwindFlash.mode,
	                                 pc->p.whirlwindFlash.count, (uint8_t(*)[4])pc->p.whirlwindFlash.colors };
	p->infiniteNinjaPowerFlash = (FlashAnim){ pc->p.infiniteNinjaPowerFlash.delay, (uint8_t)pc->p.infiniteNinjaPowerFlash.mode,
	                                          pc->p.infiniteNinjaPowerFlash.count,
	                                          (uint8_t(*)[4])pc->p.infiniteNinjaPowerFlash.colors };
	p->ninjaPowerGainFlash = (FlashAnim){ pc->p.ninjaPowerGainFlash.delay, (uint8_t)pc->p.ninjaPowerGainFlash.mode,
	                                      pc->p.ninjaPowerGainFlash.count, (uint8_t(*)[4])pc->p.ninjaPowerGainFlash.colors };
	if (pc->p.shoulderThrowAttack >= 0 && p->c.scene->attacks)
		p->shoulderThrowAttack = attackAt(p->c.scene->attacks, pc->p.shoulderThrowAttack);
	p->c.box = p->cls.collisionBox;
	// (Character.Init's SetupPushback, at the pool's creation in survival: no modifier then; SetActiveModifier sets it
	// on the players in the scene, and a pooled player spawned again keeps it: PlayerCarry.keepsPushback)
	p->c.pbSpeedFactor = p->cls.pushbackSpeedFactor;
}

// ---- Frame ----

static void playerTick(Player* p, float dt)
{
	tickDonatelloVictims(p, dt);
	Ctx c = ctxOf(p);
	if (isDoingRoomExit(p)) { // (on its way out: through the walls, past the camera's edge)
		if (p->roomExitStartTimer > 0)
			p->roomExitStartTimer -= dt;
		p->c.collideWithBoundaryX = false;
		p->c.ignoreWalls = true;
	}
	// Player.Tick: pushed into a wall by the camera's edge (or far outside it) for over a second, the
	// player is put back on safe ground and drops in.
	Vec3 cc = p->c.col.camera, pf = p->c.col.correction;
	if (!charIsDead(&p->c) && ((fabsf(cc.x) > 4 && fabsf(pf.x) > 4 && (cc.x > 0) == (pf.x < 0)) ||
	    (fabsf(cc.y) > 4 && fabsf(pf.y) > 4 && (cc.y > 0) == (pf.y < 0)) ||
	    (!p->spawnDroppingIn && fabsf(cc.x) > (float)CAMERA_FRAME_W * 0.5f))) {
		p->crushedTimer += dt;
		if (p->crushedTimer > 1) {
			float dx = p->c.obj.pos.x - p->climbOutPos.x, dy = p->c.obj.pos.y - p->climbOutPos.y;
			if (sqrtf(dx * dx + dy * dy) < 5)
				p->climbOutPos = (Vec3){ -FLT_MAX, -FLT_MAX, 0 };
			teleportToClimbOutPosition(&c, true, (float)CAMERA_FRAME_H);
			p->c.col.camera = p->c.col.correction = (Vec3){ 0, 0, 0 };
			p->c.colIsStill = false;
			changeState(&c, PLAYER_STATE_FALL);
			p->crushedTimer = 0;
		}
	} else {
		p->crushedTimer = 0;
	}
	// (the VFX layer here, before the state machine: an animation it starts this frame isn't ticked till the next, like
	// its character's)
	if (p->vfxLayer.visible)
		animatorTick(&p->vfxLayer, dt);
	// (StartCoopAttack's partner reply, once this one's call has stopped)
	if (p->coopAttackReplySound && !(gAudioHooks && gAudioHooks->isPlaying(gAudioHooks->find(p->pf->infoCoopAttackSound)))) {
		scenePlaySound(S(p), p->coopAttackReplySound);
		p->coopAttackReplySound = NULL;
	}
	uint8_t st = p->c.state;
	const Vec3 ps = p->c.passiveSpeed; // (or down waiting for a revive and carried by a conveyor: BodyComponent's
	                                   // PlayfieldPassiveSpeed, as the last move left it)
	if ((playerHasControl(p) && st != 65) || (st == PLAYER_STATE_KO_BNO && (ps.x != 0 || ps.y != 0 || ps.z != 0)))
		updateClimbOutPosition(&c, dt);
	// The camera holds the player on screen, except while down, in a cutscene, or falling into a pit (a BeatEmUpCamera
	// only).
	if (!S(p)->plainCamera)
		setCollideWithCamera(p, !(st == PLAYER_STATE_KO || st == 64 || st == 65 ||
		                          ((st == PLAYER_STATE_FALL || st == PLAYER_STATE_KNOCKDOWN_FALL) && p->c.obj.pos.z < 0 && p->c.speed.z < 0) ||
		                          isDoingRoomExit(p)));
	updateActionBackBuffers(&c, dt);
	updateStatusEffects(p, dt);
	ringTick(&p->ring, p->c.scene, dt);
	if (p->whirlwindFX && whirlwindFXIs(p, "WhirlwindDustEnd") && p->whirlwindFX->anim.finished) {
		p->whirlwindFX->obj.active = false;
		p->whirlwindFX = NULL;
	}
	mutPlayerTick(p, dt);
	sendDelayedMessages(p); // (Character.Tick: the messages it held back)
	charTick(&p->c, p->c.scene, dt);
	if (!charIsFrozen(&p->c))
		tickTrail(p, dt); // (Character.Tick)
	if (p->lightmote.set) // (Character.Tick: its overlay animator, survival's game over lightmote)
		animatorTick(&p->lightmote, dt);
	// The status effects' looping flashes (the trail's hue follows infinite ninja power's: drawing only)
	if (!charIsDead(&p->c) && !p->currentCutscene) {
		if (playerHasStatusEffect(p, PLAYER_STATUS_INFINITE_NINJA_POWER) && p->infiniteNinjaPowerFlash.count > 0 &&
		    (!p->c.flash.active || p->c.flash.anim != &p->infiniteNinjaPowerFlash))
			charStartTintedFlash(&p->c, &p->infiniteNinjaPowerFlash, FLASH_LOOP);
		if (playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND) && p->whirlwindFlash.count > 0 &&
		    (!p->c.flash.active || p->c.flash.anim != &p->whirlwindFlash))
			charStartTintedFlash(&p->c, &p->whirlwindFlash, FLASH_LOOP);
		// (survival's Vampire perk: a point of health drained now and then while in control, never the last one)
		if (playerHasStatusEffect(p, PLAYER_STATUS_VAMPIRE) && playerHasControl(p) && gSurvival) {
			p->vampireHPLossTimer -= dt;
			if (p->vampireHPLossTimer <= 0) {
				p->vampireHPLossTimer += 1.0f / gSurvival->data->vampireHPLossPerSec;
				if (p->c.hp > 1)
					charHurtDirect(&p->c, 1);
			}
		}
	}
	if (!charIsDead(&p->c) && p->isInGrabRecovery) {
		p->grabRecoveryTimer -= dt;
		if (p->grabRecoveryTimer < 0)
			stopGrabRecovery(p);
	}
	// The combo count expires a while after the last hit (not in cutscenes).
	if (p->comboPointsExpirationTimer > 0 && !p->currentCutscene && (!gSurvival || gSurvival->info->canComboPointsExpire)) {
		p->comboPointsExpirationTimer -= dt;
		if (p->comboPointsExpirationTimer <= 0)
			setComboPoints(p, 0);
	}
	if (p->radicalModeTimer > 0) { // (its end: the trail and the flash stop; meanwhile the flash kept going)
		p->radicalModeTimer -= dt;
		if (p->radicalModeTimer <= 0) {
			p->radicalModeTrailActive = false;
			playerStopTintedFlash(p);
		} else if (!p->c.flash.active && p->radicalModeFlashBuilt) {
			charStartTintedFlash(&p->c, &p->radicalModeFlash, FLASH_LOOP);
		}
	}
	if (p->smallBiteGrabTimer > 0)
		p->smallBiteGrabTimer -= dt;

	if (isOnGround(p) && !charIsDead(&p->c) && !(p->c.state == 62 || p->c.state == 63)) {
		// A cutscene started: the player stands in it once on the ground; the level done, it celebrates.
		if (p->currentCutscene && p->c.state != PLAYER_STATE_CUTSCENE)
			changeState(&c, PLAYER_STATE_CUTSCENE);
		else if (p->shouldCelebrate)
			changeState(&c, PLAYER_STATE_LEVEL_CELEBRATION);
	}
	if (isOnGround(p)) {
		p->hasDoneAerialRisingKick = false;
		p->isFullJump = false;
		p->isDoubleJump = false;
	}
	if (isOnGround(p) && onGround(p) && fabsf(p->c.obj.pos.z - p->c.previousPos.z) < 16 && p->c.obj.visibleOnScreen &&
	    p->spawnDroppingIn)
		p->spawnDroppingIn = false;
	tickHealthBlink(p);
	// (after the state machine: a get-up's invulnerability starts counting down the frame it ends)
	if (p->invulnerabilityTimer > 0) {
		p->invulnerabilityTimer -= dt;
		if (p->invulnerabilityTimer <= 0 && !(p->c.invulnerabilityTimer > 0)) // !IsInvulnerableByInternalTimer
			p->c.isInvulnerable = false;
	}

	tickHUD(p, dt);
	if (isMondo(p) && isOnGround(p)) {
		p->hasWallJumped = false;
		p->hasAirDodged = false;
	}
	tickSuperDiveKickImpact(p, dt);
	mutPlayerTickEnd(p, dt);
	// Karai.Tick (after Player's; nothing while mutated): her lightning mode wears off once the combo has ended, and keeps
	// her animations sped up while she's in control; its overlay ("LightningMode overlay", her own set behind her)
	// activates, loops, decays (its sound), and stops when it's over or she's out of control
	bool hasControl = playerHasControl(p); // (as it is now)
	if (p->chr->kind == TCHR_KIND_KARAI && p->lightningModeActive && !mutApplied(p)) {
		if (hasControl) {
			if (!p->underlayVisible)
				karaiOverlayPlay(p, "LightningmodeActivate");
			else if (p->underlay.finished && !strcmp(animatorName(&p->underlay), "LightningmodeActivate"))
				karaiOverlayPlay(p, "Lightningmode");
			if (p->comboPoints == 0) {
				p->lightningModeComboPointsHigh -= gSettings.karaiLightningModeDecay * dt;
				if (strcmp(animatorName(&p->underlay), "LightningmodeDecay") != 0) {
					karaiOverlayPlay(p, "LightningmodeDecay");
					scenePlaySound(S(p), "Karai_ElectricDecay"); // (LightningDecaySound)
				}
				if (p->lightningModeComboPointsHigh > (float)gSettings.karaiLightningModeComboPointsMin) {
					p->lightningModeValue = p->lightningModeComboPointsHigh * 0.01f * gSettings.karaiLightningModeComboPointsFactor;
				} else {
					p->lightningModeActive = false;
					p->lightningModeComboPointsHigh = 0;
					karaiOverlayStop(p);
				}
				computeMovementSpeedMultiplier(p);
			} else if (strcmp(animatorName(&p->underlay), "Lightningmode") != 0 &&
			           strcmp(animatorName(&p->underlay), "LightningmodeActivate") != 0) {
				karaiOverlayPlay(p, "Lightningmode");
			}
			charSetAnimationSpeed(&p->c, 1.0f + (p->lightningModeActive ? p->lightningModeValue : 0.0f));
		} else if (p->underlayVisible) {
			karaiOverlayStop(p);
		}
	}
}

static void playerPostTick(Player* p, float dt)
{
	charPostTick(&p->c, p->c.scene, dt);
	if (mutApplied(p)) { // (PlayerMutation.PostTick: its sub-states')
		mutSubRun(p, p->mutation.subState, STEP_POSTTICK, dt);
		return;
	}
	// Player.CheckAttackInterrupted: an attack whose animation was replaced by the idle one is over.
	if (isAttackState(p->c.state) && animIs(p, p->chr->idleAnim)) {
		Ctx c = ctxOf(p);
		changeState(&c, PLAYER_STATE_IDLE);
	}
}

static void objPreTick(SceneObject* o, Scene* s)
{
	charPreTick((Character*)o, s);
	Player* p = (Player*)o;
	if (mutApplied(p))
		p->mutation.subChanged = false; // (PlayerMutation.PreTick: its sub-state machine's)
}
static void objTick(SceneObject* o, Scene* s, float dt)
{
	(void)s;
	Player* p = (Player*)o;
	if (p->inputRefresh)
		p->inputRefresh(p->inputRefreshCtx);
	playerTick(p, dt);
}
static void objPostTick(SceneObject* o, Scene* s, float dt) { (void)s; playerPostTick((Player*)o, dt); }
// Player.OnMovedOutsideScene: fallen into a pit, down the hole (hurting, unless the stage scrolls by itself)
static void playerOnMovedOutsideScene(Player* p, Scene* s)
{
	Character* ch = &p->c;
	if (ch->state == PLAYER_STATE_CUTSCENE || ch->state == PLAYER_STATE_SUCKED_IN_SURVIVAL_PORTAL ||
	    ch->state == PLAYER_STATE_FALL_IN_HOLE || isDoingRoomExit(p) || ch->obj.pos.z > -128)
		return;
	// (survival: no hurt while voting for a portal, GamePlayerInfo.CanVote)
	if (!sceneAutoScroll(s) && !charIsDead(ch) && !(gSurvival && gPlayerCanVote[p->playerId]))
		p->fallInHoleDamage = gSettings.fallInHoleDamage;
	Ctx c = ctxOf(p);
	if (ch->state == PLAYER_STATE_KO_BNO) { // (down, waiting on a revive: back up out of the hole)
		teleportToClimbOutPosition(&c, true, 0);
		charResetSpeed(ch);
		return;
	}
	changeState(&c, PLAYER_STATE_FALL_IN_HOLE);
}

static void objVisibility(SceneObject* o, Scene* s)
{
	charUpdateVisibility((Character*)o, s);
	if (!s->justSpawning)
		playerOnMovedOutsideScene((Player*)o, s);
}
static void objTickFreezeFrame(SceneObject* o, Scene* s, float dt)
{
	Player* p = (Player*)o;
	if (p->inputRefresh)
		p->inputRefresh(p->inputRefreshCtx);
	playerTickFreezeFrame(p, s, dt);
}

void playerUpdate(Player* p, const PlayerInput* in, float dt)
{
	Scene* s = p->c.scene;
	p->in = in;
	charPreTick(&p->c, s);
	playerTick(p, dt);
	charCollide(&p->c, s, dt);
	playerPostTick(p, dt);
	objVisibility(&p->c.obj, s);
}

// ---- What enemies ask ----

CombatRing* playerCombatRing(Player* p) { return &p->ring; }

bool playerCanBeAttacked(const Player* p)
{
	const Character* c = &p->c;
	return !cvtIsInStateKO(c) && !cvtIsInStateKnockdown(c) && c->state != 52 &&
	       !playerHasStatusEffect(p, PLAYER_STATUS_WHIRLWIND) && c->state != 30 && c->state != 87 && c->state != 88;
}

// Player.IsInDiveKick (a mutation's: its dive kick sub-state)
bool playerIsInDiveKick(const Player* p)
{
	return p->c.state == PLAYER_STATE_DIVE_KICK || (playerIsMutationApplied(p) && p->mutation.subState == 3);
}

Vec3 playerGroundPosition(const Player* p, const Scene* s)
{
	uint16_t flags;
	int16_t h = physicsHeightAt(s->map, p->c.obj.pos.x, p->c.obj.pos.y, &flags);
	if (flags == TSTG_HM_FLOOR || (charHasFlyingVehicle(&p->c) && (flags & TSTG_HM_PIT)))
		return (Vec3){ p->c.obj.pos.x, p->c.obj.pos.y, (float)(h > 0 ? h : 0) };
	return p->c.obj.pos;
}

// Player.StartNinjaPowerGainFX: a flash over the player as a stack fills.
static void startNinjaPowerGainFX(Player* p)
{
	// (no rumble on the 3DS)
	scenePlaySound(S(p), p->ninjaPowerStacks == 1 ? p->pf->ninjaPowerBar1FilledSound
	                     : p->ninjaPowerStacks == 2 ? p->pf->ninjaPowerBar2FilledSound : p->pf->ninjaPowerBar3FilledSound);
	scenePlaySound(S(p), p->pf->ninjaPowerBar1FilledSound);
	const TanmFrame* f = &p->c.anim.set->frames[animatorFrame(&p->c.anim)];
	Vec3 pos = p->c.obj.pos;
	pos.z += (float)(f->rectH / 4); // GetVisibilityZone().Height / 4
	pos.y += 0.01f;
	FX* fx = p->ninjaPowerFlashFX = fxSpawn(S(p), gSettings.ninjaPowerFlashFXPath, pos);
	if (fx) {
		fx->obj.flipped = p->c.obj.flipped;
		fxSetLink(fx, &p->c.obj);
		char anim[64];
		snprintf(anim, sizeof(anim), "Ninjapowerflash%s", p->pf->internalName);
		fxPlay(fx, anim);
	}
	if (p->ninjaPowerGainFlash.count > 0) // (CharacterInfo.NinjaPowerGainFlash, once: drawing only)
		charStartTintedFlash(&p->c, &p->ninjaPowerGainFlash, FLASH_PLAY_ONCE);
}

// The NP setter: Player.UpdateNinjaPowerStacks (Arcade: one stack at most).
static void setNP(Player* p, int np)
{
	if (mutApplied(p)) // (mutated: the NP setter does nothing)
		return;
	const int maxNP = gSettings.maxNP, maxStacks = p->maxNPStacks; // (GamePlayerInfo.MaxNPStacks)
	p->np = np;
	if (p->ninjaPowerStacks == maxStacks) {
		p->np = 0;
	} else if (p->np >= maxNP) {
		p->ninjaPowerStacks++;
		if (p->ninjaPowerStacks == maxStacks)
			p->np = 0;
		else
			p->np -= maxNP;
		startNinjaPowerGainFX(p);
	}
}

void playerIncreaseCombo(Player* p, bool increaseNP)
{
	setComboPoints(p, p->comboPoints + 1);
	if (increaseNP && p->radicalModeTimer <= 0)
		setNP(p, p->np + 1);
}

void playerStartReviveFlashFX(Player* p)
{
	if (p->reviveFlash.count > 0)
		charStartTintedFlash(&p->c, &p->reviveFlash, FLASH_PLAY_ONCE);
}

// Player.IncrementScore and the Score setter (arcade mode): kept within 0 to 999999, and a life for every
// ArcadeScoreForLife points crossed (IncreaseLifeCount; lives stay within 99).
// Player.IncreaseLifeCount (the LifeCount setter keeps it within 99)
static void increaseLifeCount(Player* p)
{
	if (p->lifeCount < 99)
		p->lifeCount++;
	p->hudOneUpTimer = 0.8f;
}

// Player.UpdatePowerLevel (story mode): each power level the score has reached, in turn, its reward and unlock
static void updatePowerLevel(Player* p)
{
	while (p->powerLevel < gSettings.powerLevelCount) {
		const LvlPowerLevel* pl = &gSettings.powerLevels[p->powerLevel];
		if (pl->scoreCost > p->score)
			break;
		switch (pl->type) {
		case POWER_LEVEL_EXTRA_H_P: // (GamePInfo.MaxHP and HP, neither clamped)
			p->c.maxHP += pl->amount;
			p->c.hp += pl->amount;
			break;
		case POWER_LEVEL_EXTRA_N_P:
			if (p->maxNPStacks < gSettings.maxNinjaPowerStacks)
				p->maxNPStacks++;
			break;
		case POWER_LEVEL_EXTRA_LIFE:
			increaseLifeCount(p);
			break;
		}
		// (SendMessageAll(34, PowerLevelUpMessageExtraInfo): the HUD's popup)
		if (p->powerLevelUps < (int)(sizeof(p->powerLevelUpTypes) / sizeof(p->powerLevelUpTypes[0]))) {
			p->powerLevelUpTypes[p->powerLevelUps][0] = (uint8_t)pl->type;
			p->powerLevelUpTypes[p->powerLevelUps][1] = (uint8_t)pl->bonusType;
			p->powerLevelUps++;
		}
		switch (pl->bonusType) {
		case POWER_BONUS_SPECIAL_ATTACK_AIR:   p->unlockedSpecialAir = true; break;
		case POWER_BONUS_SPECIAL_ATTACK_DODGE: p->unlockedSpecialDodge = true; break;
		case POWER_BONUS_RADICAL_MODE:         p->unlockedRadicalMode = true; break;
		}
		p->powerLevel++;
	}
}

// GamePlayerInfo.GetPowerLevelBonuses and ApplyStoryStats: what its power level (the save hero's) gives
static void applyStoryStats(Player* p)
{
	int extraHP = 0, extraNPStacks = 0, extraLives = 0;
	for (int i = 1; i <= p->powerLevel && i <= gSettings.powerLevelCount; i++) {
		const LvlPowerLevel* pl = &gSettings.powerLevels[i - 1];
		if (pl->type == POWER_LEVEL_EXTRA_LIFE)
			extraLives += pl->amount;
		else if (pl->type == POWER_LEVEL_EXTRA_N_P)
			extraNPStacks++;
		else if (pl->type == POWER_LEVEL_EXTRA_H_P)
			extraHP += pl->amount;
	}
	p->c.maxHP = gSettings.startingMaxHP + extraHP;
	int stacks = extraNPStacks + 1, maxStacks = gSettings.maxNinjaPowerStacks;
	p->maxNPStacks = stacks < 1 ? 1 : stacks > maxStacks ? maxStacks : stacks;
	p->lifeCount = gSettings.startingLifeCount + extraLives;
}

void playerSetStoryProgress(Player* p, int powerLevel, int score)
{
	p->powerLevel = powerLevel;
	p->score = score;
	loadPowerLevelUnlocks(p); // (Player.LoadPlayerInfo: the unlocks of the power levels it has)
	applyStoryStats(p);
	p->c.hp = p->c.maxHP; // (StartLevel)
}

// GamePlayerInfo.GetSurvivalPowerLevelBonuses and ApplySurvivalStats (survival's start): what the hero's crystal total
// unlocks (kids mode: every power level's), then StartLevel's full health
void playerSetSurvivalStats(Player* p, const LvlSurvival* d, int crystalTotal, bool kidsMode)
{
	int num = crystalTotal;
	if (kidsMode && d->powerLevelCount > 0)
		num = d->powerLevels[d->powerLevelCount - 1].crystalRequirement;
	int extraHP = 0, extraNPStacks = 0, extraLives = 0;
	for (int i = 1; i <= num; i++)
		for (int k = 0; k < d->powerLevelCount; k++) { // (GetSurvivalPowerLevel(i): the one needing that total)
			const LvlSurvivalPowerLevel* pl = &d->powerLevels[k];
			if (pl->crystalRequirement != i)
				continue;
			if (pl->type == SURVIVAL_UNLOCK_EXTRA_LIFE)
				extraLives += pl->amount;
			else if (pl->type == SURVIVAL_UNLOCK_EXTRA_NP)
				extraNPStacks++;
			else if (pl->type == SURVIVAL_UNLOCK_EXTRA_HP)
				extraHP += pl->amount;
			break;
		}
	p->c.maxHP = gSettings.startingMaxHP + extraHP;
	int stacks = extraNPStacks + 1, maxStacks = gSettings.maxNinjaPowerStacks;
	p->maxNPStacks = stacks < 1 ? 1 : stacks > maxStacks ? maxStacks : stacks;
	p->lifeCount = d->startingLifeCount + extraLives;
	p->c.hp = p->c.maxHP; // (StartLevel)
}

void playerIncrementScore(Player* p, int value)
{
	if (p->htp.active) // (the Score setter: not a How To Play's player)
		return;
	int old = p->score;
	int now = old + value;
	p->score = now < 0 ? 0 : now > 999999 ? 999999 : now;
	if (S(p)->story) { // (the Score setter: the hero's power level, story mode's only reward)
		updatePowerLevel(p);
		return;
	}
	float per = (float)gSettings.arcadeScoreForLife;
	if (per > 0 && (int)((float)now / per) > (int)((float)old / per) && p->lifeCount < 99) {
		p->lifeCount++;
		p->hudOneUpTimer = 0.8f; // (IncreaseLifeCount)
	}
}

// Player.SpawnScorePopup (the HUD wraps its text to 65 pixels)
static void addScorePopupText(Player* p, int type, const char* text)
{
	if (p->scorePopupCount >= (int)(sizeof(p->scorePopups) / sizeof(p->scorePopups[0])))
		return;
	int i = p->scorePopupCount++;
	p->scorePopups[i].type = type;
	snprintf(p->scorePopups[i].text, sizeof(p->scorePopups[i].text), "%.47s", text);
	p->scorePopups[i].timer = 0.8f;
}

void playerIncrementScoreWithPopup(Player* p, int value, const char* format)
{
	playerIncrementScore(p, value);
	// SpawnScorePopup: the text wrapped to 65 pixels (one line here: the score popups' are short)
	char text[64];
	const char* at = strstr(format, "{0}");
	if (at)
		snprintf(text, sizeof(text), "%.*s%d%s", (int)(at - format), format, value, at + 3);
	else
		snprintf(text, sizeof(text), "%s", format);
	addScorePopupText(p, 0, text);
}

const char* playerStateName(int state)
{
	switch (state) {
	case PLAYER_STATE_IDLE:                 return "Idle";
	case PLAYER_STATE_WALK:                 return "Walk";
	case PLAYER_STATE_SPRINT:               return "Sprint";
	case PLAYER_STATE_JUMP:                 return "Jump";
	case PLAYER_STATE_FALL:                 return "Fall";
	case PLAYER_STATE_LAND:                 return "Land";
	case 6:                                 return "StationaryAttack";
	case 7:                                 return "StationaryAttack2";
	case 8:                                 return "StationaryAttack3";
	case 9:                                 return "StationaryAttack4";
	case 10:                                return "StationaryAttackFinisher";
	case 11:                                return "MovingAttack";
	case 12:                                return "MovingAttack2";
	case 13:                                return "MovingAttack3";
	case 14:                                return "MovingAttack4";
	case 15:                                return "MovingAttackFinisher";
	case 16:                                return "AerialAttack";
	case 17:                                return "AerialAttack2";
	case 18:                                return "AerialAttack3";
	case 19:                                return "AerialAttackFinisher";
	case 20:                                return "BackKickAttack";
	case PLAYER_STATE_SPECIAL_ATTACK:       return "SpecialAttack";
	case PLAYER_STATE_HOMERUN_ATTACK:       return "HomerunAttack";
	case PLAYER_STATE_SANDWICH_ATTACK:      return "SandwichAttack";
	case PLAYER_STATE_TUBULAR_SPIN_THROWER: return "TubularSpinThrower";
	case PLAYER_STATE_TUBULAR_SPIN_THROWN:  return "TubularSpinThrown";
	case PLAYER_STATE_TAUNT:                return "Taunt";
	case PLAYER_STATE_RADICAL_MODE_START:   return "RadicalModeStart";
	case PLAYER_STATE_SUPER_DIVE_KICK:      return "SuperDiveKick";
	case PLAYER_STATE_SUPER_FLYING_KICK:    return "SuperFlyingKick";
	case PLAYER_STATE_SHOULDER_BASH:        return "ShoulderBashAttack";
	case PLAYER_STATE_HEAVY_SWING_CHARGING: return "HeavySwingCharging";
	case PLAYER_STATE_HEAVY_SWING:          return "HeavySwingAttack";
	case PLAYER_STATE_HEAVY_SWING_SECOND:   return "HeavySwingSecondAttack";
	case PLAYER_STATE_DIVE_KICK:            return "DiveKick";
	case PLAYER_STATE_RISING_KICK:          return "RisingKick";
	case PLAYER_STATE_GRAB:                 return "Grab";
	case PLAYER_STATE_GRAB_ABORT:           return "GrabAbort";
	case PLAYER_STATE_THROW:                return "Throw";
	case PLAYER_STATE_SLAM:                 return "Slam";
	case PLAYER_STATE_TOSS:                 return "Toss";
	case PLAYER_STATE_SUPLEX:               return "Suplex";
	case PLAYER_STATE_HURT:                 return "Hurt";
	case PLAYER_STATE_KNOCKDOWN_FALL:       return "KnockdownFall";
	case PLAYER_STATE_GRAB_REACTION:        return "GrabReaction";
	case PLAYER_STATE_GET_UP:               return "GetUp";
	case PLAYER_STATE_ROLL:                 return "Roll";
	case PLAYER_STATE_KO:                   return "KO";
	case PLAYER_STATE_KO_BNO:               return "KO_BNO";
	case PLAYER_STATE_CHEER_UP:             return "CheerUp";
	case PLAYER_STATE_CHEERED_UP:           return "CheeredUp";
	case PLAYER_STATE_CHEERED_UP_NO_EFFECT: return "CheeredUpNoEffect";
	case PLAYER_STATE_REVIVE:               return "Revive";
	case PLAYER_STATE_REVIVE_RECOVERY:      return "ReviveRecovery";
	case PLAYER_STATE_REVIVE_REACTION:      return "ReviveReaction";
	case PLAYER_STATE_CUTSCENE:             return "Cutscene";
	case PLAYER_STATE_LEVEL_CELEBRATION:    return "LevelCelebration";
	case PLAYER_STATE_HOWTOPLAY_HOP:        return "HowToPlayHop";
	case PLAYER_STATE_HOWTOPLAY_DRAMATIC_PAUSE: return "HowToPlayDramaticPause";
	case PLAYER_STATE_BACKFLIP:             return "Backflip";
	case PLAYER_STATE_FLYING_KICK:          return "FlyingKick";
	case PLAYER_STATE_FLYING_GUILLOTINE:    return "FlyingGuillotine";
	case PLAYER_STATE_SOMERSAULT:           return "SomersaultAttack";
	case PLAYER_STATE_ROUND_OFF:            return "RoundOff";
	case PLAYER_STATE_SLIDING_KICK:         return "SlidingKick";
	case PLAYER_STATE_WHIRLWIND_ATTACK:     return "WhirlwindAttack";
	case PLAYER_STATE_LASSO_GRAB_REACTION:  return "LassoGrabReaction";
	case PLAYER_STATE_WHIP_GRAB_REACTION:   return "WhipGrabReaction";
	case PLAYER_STATE_BURNT_REACTION:       return "BurntReaction";
	case PLAYER_STATE_FROZEN_REACTION:      return "FrozenReaction";
	case PLAYER_STATE_TELEPORT_RANDOM:      return "TeleportRandom";
	case PLAYER_STATE_ELECTROCUTED_REACTION: return "ElectrocutedReaction";
	case PLAYER_STATE_DIZZY:                return "Dizzy";
	case PLAYER_STATE_SQUISHED:             return "Squished";
	case PLAYER_STATE_FALL_IN_HOLE:         return "FallInHole";
	case PLAYER_STATE_WAIT_FOR_GAME_LOAD:   return "WaitForGameToLoad";
	case PLAYER_STATE_WALL_JUMP:            return "WallJumpTransition";
	default:                                return "?";
	}
}

// ---- Survival ----

void (*gSurvivalCrystalHook)(int playerId, int dimension);

void playerSetupPushback(Player* p)
{
	float k = gSurvival && gSurvival->info->modifierBouncingEnemies ? gSurvival->data->bouncingEnemiesPushbackFactor : 1.0f;
	p->c.pbSpeedFactor = p->cls.pushbackSpeedFactor * k;
}

void playerRemoveFromScene(Player* p, Scene* s)
{
	sceneSetActive(s, &p->c.obj, false);
	sceneRemovePlayer(s, p);
}

// Player.OnMessage 4 (JoinLeaveGame) for a player whose 3DS left the game, as the host takes it (IsHost, the player not
// its own): IsLeavingGame, every special grab it's in let go (its grabber told), and an attack it's in stopped
void playerLeaveGame(Player* p)
{
	playerInterruptLassoGrab(p);
	playerInterruptBigBiteGrab(p);
	playerInterruptPizzaMonsterBiteGrab(p);
	playerInterruptSmallBiteGrab(p);
	playerInterruptWhipGrab(p);
	if (p->c.state == PLAYER_STATE_RAT_KING_GRAB_REACTION) { // (InterruptRatKingGrab)
		Ctx c = ctxOf(p);
		changeState(&c, PLAYER_STATE_IDLE);
	}
	playerInterruptMouserModel3Grab(p);
	playerInterruptSuperShredderGrab(p);
	if (!p->c.stateChanged && p->c.attackState != ATTACK_STATE_NONE) {
		Ctx c = ctxOf(p);
		changeState(&c, PLAYER_STATE_IDLE);
	}
}

// Scene2d.CleanupRemovedPlayers for it: out of the scene (the camera's targets are the players in it), its heavy swing's
// charge glow gone with it (Player.Removed)
void playerRemoveLeft(Player* p, Scene* s)
{
	if (p->heavySwingChargeFX)
		p->heavySwingChargeFX->obj.active = false;
	p->heavySwingChargeFX = NULL;
	playerRemoveFromScene(p, s);
	// (the game's Player goes with it: one joining the game again, or continuing, is a new object. The port's is the same
	// one used again, so it leaves the list too: its old entry, inactive, would be active again beside the new one, the
	// player in the list twice and ticked twice a frame)
	sceneRemoveEntries(s, &p->c.obj);
}


void playerSurvivalFullHeal(Player* p) { p->c.hp = p->c.maxHP; }

void playerHeal(Player* p, int amount)
{
	int hp = p->c.hp + amount;
	p->c.hp = hp < p->c.maxHP ? hp : p->c.maxHP;
}

void playerSetHP(Player* p, int hp) { p->c.hp = hp < p->c.maxHP ? hp : p->c.maxHP; }

void playerSpawnHealFX(Player* p)
{
	const Character* c = &p->c;
	const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
	FX* fx = fxSpawn(c->scene, gSettings.healFXPath, (Vec3){ c->obj.pos.x, c->obj.pos.y + 0.1f, c->obj.pos.z + (float)(f->rectH / 2) });
	if (fx)
		fxSetLink(fx, (SceneObject*)&p->c.obj);
}

void playerStartPerk(Player* p, int perk)
{
#ifdef SURVIVAL_DEBUG
	extern int gSurvivalDebugFrame;
	if (getenv("SCNPERK"))
		printf("  f%d start perk %d (effects %d, state %d)\n", gSurvivalDebugFrame, perk, p->statusEffectCount, p->c.state);
#endif
	playerAddStatusEffect(p, perk, false, 0);
	switch (perk) {
	case PLAYER_STATUS_VAMPIRE:
		p->vampireHPLossTimer = 1.0f / gSurvival->data->vampireHPLossPerSec;
		break;
	case PLAYER_STATUS_ULTRA_RAD:
		scenePlaySound(S(p), "VO\\RadicalModeActivate");
		onRadicalModeStarted(p);
		break;
	case PLAYER_STATUS_RUSH:
		computeMovementSpeedMultiplier(p);
		break;
	}
}

void playerStopPerk(Player* p, int perk)
{
	switch (perk) {
	case PLAYER_STATUS_ULTRA_RAD:
		p->radicalModeTimer = 0.0001f;
		break;
	case PLAYER_STATUS_RUSH:
		p->movementSpeedMultiplier = 1;
		break;
	}
	removeStatusEffect(p, perk);
}

bool playerIsInStateKO(const Player* p) { return p->c.state == PLAYER_STATE_KO || p->c.state == PLAYER_STATE_KO_BNO; }
bool playerIsInStateKO_BNO(const Player* p) { return p->c.state == PLAYER_STATE_KO_BNO; }
void playerReviveReaction(Player* p, bool instant) { (void)p; (void)instant; }
bool playerIsActivePlayerObject(const Player* p) { return p->c.obj.active && p->c.obj.index >= 0; }

void playerRequestSuckedInSurvivalPortal(Player* p, struct SurvivalPortal* portal)
{
	// CanBeSuckedInSurvivalPortal: in control, not KO
	if (!portal || !playerHasControl(p) || playerIsInStateKO(p))
		return;
	Vec3 sp = survivalPortalSpawnPosition(portal);
	p->portalSuckEnd = (Vec3){ sp.x, sp.y + 16, 0 };
	p->portalSucker = portal;
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_SUCKED_IN_SURVIVAL_PORTAL);
}

static float splineAxis(float v1, float v2, float v3, float v4, float amount) // (Vector3.CatmullRom)
{
	double sq = (double)(amount * amount);
	double cu = sq * (double)amount;
	return (float)(0.5 * (2.0 * (double)v2 + (double)((v3 - v1) * amount) +
	                      (2.0 * (double)v1 - 5.0 * (double)v2 + 4.0 * (double)v3 - (double)v4) * sq +
	                      (3.0 * (double)v2 - (double)v1 - 3.0 * (double)v3 + (double)v4) * cu));
}

static void suckTweenTick(Player* p, float dt) // (SplinePositionTween.Tick)
{
	p->portalSuckTimer += dt;
	float t = p->portalSuckDuration != 0 ? p->portalSuckTimer / p->portalSuckDuration : 1;
	p->portalSuckProgress = t < 0 ? 0 : t > 1 ? 1 : t;
	Vec3 c = p->portalSuckControl, s0 = p->portalSuckStart, e = p->portalSuckEnd;
	p->portalSuckPos = (Vec3){ splineAxis(c.x, s0.x, e.x, c.x, p->portalSuckProgress),
	                           splineAxis(c.y, s0.y, e.y, c.y, p->portalSuckProgress),
	                           splineAxis(c.z, s0.z, e.z, c.z, p->portalSuckProgress) };
}

extern const FlashAnim gFlashSuckInSurvivalPortal, gFlashSpitOutSurvivalPortal;

// Player.StateTeleportRandom (the Trickster perk's taunt): out ("Teleport"), then in again ("Teleport" reversed) at the
// furthest of 20 random spots on screen with ground under it (or where it was)
static void stateTeleportRandom(Ctx* c, int step, float dt)
{
	(void)dt;
	Player* p = c->p;
	Scene* s = S(p);
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR:
		playAnimation(p, "Teleport", false, 1);
		ch->canBeHurt = false;
		break;
	case STEP_TICK:
		if (!ch->anim.finished)
			break;
		if (!ch->anim.reversed && animIs(p, "Teleport")) {
			Vec3 position = ch->obj.pos;
			float best = -FLT_MAX;
			const BodyBox b = ch->box;
			int left = b.w + (int)s->camera->x, top = b.h + (int)s->camera->y; // (offset by the camera's Position2D.ToPoint)
			int width = (int)((float)CAMERA_FRAME_W - (float)(b.w * 2)), height = (int)((float)CAMERA_FRAME_H - (float)(b.h * 2));
			for (int i = 0; i < 20; i++) {
				float rx = (float)sceneRandomInt(s, "Player.StateTeleportRandom", left, left + width); // (Rectangle.GetRandom)
				float ry = (float)sceneRandomInt(s, "Player.StateTeleportRandom", top, top + height);
				uint16_t flags;
				bool empty;
				int16_t h = findFloor(c->map, b, rx, ry, &flags, &empty);
				if ((flags & (s->allowSpawningOverPits ? TSTG_HM_FLOOR | TSTG_HM_PIT : TSTG_HM_FLOOR)) && h < 32767) {
					float dx = rx - ch->obj.pos.x, dy = ry - ch->obj.pos.y;
					float d = dx * dx + dy * dy;
					if (d > best) {
						position = (Vec3){ rx, ry, (float)h };
						best = d;
					}
				}
			}
			ch->obj.pos = position;
			sceneInvalidate(s, &ch->obj);
			playAnimation(p, "Teleport", false, 1);
			animatorPlayReversed(&ch->anim);
		} else {
			changeState(c, PLAYER_STATE_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		ch->canBeHurt = true;
		break;
	}
}

static void stateSuckedInSurvivalPortal(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	Scene* s = S(p);
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->portalSuckStart = ch->obj.pos;
		p->portalSuckControl = (Vec3){ p->portalSuckEnd.x, p->portalSuckEnd.y, p->portalSuckEnd.z - gSurvival->data->rewardPortalSuckInIntensity };
		p->portalSuckTimer = 0;
		p->portalSuckDuration = gSurvival->data->rewardPortalSuckInDuration;
		suckTweenTick(p, 0);
		playAnimation(p, "JumpRoll", false, 1);
		charSetBodyEnabled(ch, s, false);
		sceneInvalidate(s, &ch->obj);
		ch->accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		ch->speed = ch->maxSpeed;
		ch->canBeHurt = false;
		ch->localTimer = gSurvival->data->rewardPortalSuckInDuration;
		break;
	case STEP_TICK: {
		suckTweenTick(p, dt);
		ch->obj.pos = p->portalSuckPos;
		float before = ch->localTimer;
		ch->localTimer -= dt;
		if (before > 0.1f && ch->localTimer <= 0.1f)
			charStartTintedFlash(ch, &gFlashSuckInSurvivalPortal, FLASH_PLAY_ONCE);
		if (p->portalSuckProgress >= 1 && ch->visible) {
			p->portalSuckTimer = p->portalSuckDuration; // (Stop)
			if (p->portalSucker)
				survivalPortalFlash(p->portalSucker);
			ch->visible = false;
			ch->shadowVisible = false; // (ToggleShadow(false))
		}
		break;
	}
	case STEP_DESTRUCTOR:
		p->portalSuckTimer = p->portalSuckDuration;
		p->portalSucker = NULL;
		charSetBodyEnabled(ch, s, true);
		sceneInvalidate(s, &ch->obj);
		ch->canBeHurt = true;
		break;
	}
}

void playerStartSpitOutFlash(Player* p) { charStartTintedFlash(&p->c, &gFlashSpitOutSurvivalPortal, FLASH_PLAY_ONCE); }

// Character.PlayOverlayAnimation for the game over's lightmote (its overlay animator: the player's own set)
static void lightmotePlay(Player* p, const char* name)
{
	if (p->lightmote.set != p->c.anim.set)
		animatorInit(&p->lightmote, p->c.anim.set);
	int a = animFind(p->lightmote.set, name);
	if (a >= 0) {
		animatorSetAnim(&p->lightmote, a);
		animatorReplay(&p->lightmote);
		p->lightmote.visible = true;
	}
}

void playerStartSurvivalGameOver(Player* p)
{
	p->hudSpawnIDShowTimer = 4;
	animatorStop(&p->c.anim); // (StopAnimation)
	lightmotePlay(p, "LightmoteStart");
	charResetSpeed(&p->c);
	p->lightmotePos = p->c.obj.pos;
	p->lightmoteSpeed = (Vec3){ 0, 0, 0 };
	p->survivalGameOverActive = true;
	scenePlaySound(S(p), "SurvivalGameOver_EnergyBall");
	p->lightmoteFailsafeTimer = 2;
}

#define PI_D 3.14159265358979323846 // (Math.PI)
// ParisMath's Vector2.Angle (in [0, 2pi)) and AngleBetween (b's less a's, each normalized; zero for a zero one)
static float vec2Angle(float x, float y)
{
	float num = (float)atan2((double)y, (double)x);
	if (fabsf(num - (float)PI_D * 2.0f) < 1.401298e-45f)
		num = 0;
	if (num < 0)
		num = (float)PI_D * 2.0f + num;
	return num;
}

static float vec2AngleBetween(float ax, float ay, float bx, float by)
{
	if ((ax == 0 && ay == 0) || (bx == 0 && by == 0))
		return 0;
	float ia = 1.0f / (float)sqrt((double)(ax * ax + ay * ay)), ib = 1.0f / (float)sqrt((double)(bx * bx + by * by));
	float num = vec2Angle(bx * ib, by * ib) - vec2Angle(ax * ia, ay * ia);
	if (num > (float)PI_D)
		num -= (float)PI_D * 2.0f;
	else if (num < -(float)PI_D)
		num += (float)PI_D * 2.0f;
	return num;
}

// Vector3.NormalizedOrZero (Normalize: times one over its length)
static Vec3 vec3NormalizedOrZero(Vec3 v)
{
	if (v.x == 0 && v.y == 0 && v.z == 0)
		return v;
	float f = 1.0f / (float)sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
	return (Vec3){ v.x * f, v.y * f, v.z * f };
}

bool playerUpdateSurvivalGameOver(Player* p, float dt, struct SurvivalPortal* portal, Vec3 portalPos)
{
	p->lightmoteFailsafeTimer -= dt;
	Animator* ov = &p->lightmote;
#ifdef SURVIVAL_DEBUG
	extern int gSurvivalDebugFrame;
	if (getenv("SCNMOTE"))
		printf("  f%d mote set %d vis %d anim %s fin %d pos (%.3f %.3f %.3f)\n", gSurvivalDebugFrame, ov->set != NULL, ov->visible,
		       ov->set ? animatorName(ov) : "-", ov->finished, p->lightmotePos.x, p->lightmotePos.y, p->lightmotePos.z);
#endif
	if (!ov->set || !ov->visible)
		return false;
	const char* name = animatorName(ov);
	if (ov->finished && name && !strcmp(name, "LightmoteStart")) {
		lightmotePlay(p, "LightmoteLoop");
		p->lightmoteSpeed = (Vec3){ 0, 0, 55 };
		SceneObject* fx = gSurvival ? sceneSpawnPooled(S(p), gSurvival->data->lightmoteTrailPool, p->lightmotePos) : NULL;
		p->lightmoteFX = fx && fx->kind == OBJ_PARTICLEFX ? (ParticleFX*)fx : NULL;
	} else if (name && !strcmp(name, "LightmoteLoop")) {
		Vec3 d = vec3NormalizedOrZero((Vec3){ portalPos.x - p->lightmotePos.x, portalPos.y - p->lightmotePos.y,
		                                      portalPos.z - p->lightmotePos.z });
		d = (Vec3){ d.x * 0.5f, d.y * 0.5f, d.z * 0.5f };
		Vec3 sn = vec3NormalizedOrZero(p->lightmoteSpeed);
		float angle = vec2AngleBetween(d.x, d.y, sn.x, sn.y);
		p->lightmoteSpeed.x += d.x * 20;
		p->lightmoteSpeed.y += d.y * 20;
		p->lightmoteSpeed.z += d.z * 20;
		if (fabsf(angle) > (float)PI_D * 9.0f / 10.0f || p->lightmoteFailsafeTimer <= 0) {
			if (portal)
				survivalPortalFlash(portal);
			playerStopSurvivalGameOver(p);
			return false;
		}
	}
	p->lightmotePos.x += p->lightmoteSpeed.x * dt;
	p->lightmotePos.y += p->lightmoteSpeed.y * dt;
	p->lightmotePos.z += p->lightmoteSpeed.z * dt;
	if (p->lightmoteFX) { // (its trail goes with it)
		p->lightmoteFX->obj.pos = p->lightmotePos;
		sceneInvalidate(S(p), &p->lightmoteFX->obj);
	}
	return true;
}

void playerStopSurvivalGameOver(Player* p)
{
	if (p->lightmote.set)
		animatorStop(&p->lightmote); // (its overlay animator: Stop)
	p->c.shadowVisible = false;
	if (p->lightmoteFX)
		particleFXStopEmitters(p->lightmoteFX);
	p->lightmoteFX = NULL;
}

bool playerIsSurvivalGameOverActive(const Player* p) { return p->survivalGameOverActive; }

void playerAddSurvivalCrystal(int playerId, int dimension)
{
	if (gSurvivalCrystalHook)
		gSurvivalCrystalHook(playerId, dimension);
}

#include "mutation.inl"

static float curWalkSpeed(const Player* p) { return mutApplied(p) ? mutWalkSpeed(p) : p->chr->walkSpeed * p->movementSpeedMultiplier; }
static float curRunSpeed(const Player* p) { return mutApplied(p) ? mutRunSpeed(p) : p->chr->runSpeed * p->movementSpeedMultiplier; }
static Vec2 curWalkAccel(const Player* p)
{
	if (mutApplied(p))
		return (Vec2){ p->mutation.info->walkAcceleration, p->mutation.info->walkAcceleration };
	return (Vec2){ p->chr->walkAcceleration[0], p->chr->walkAcceleration[1] };
}

// Player.NP / NinjaPowerStackCount getters: mutated, the special's recharge (rounded, to even) and whether it's full
int playerNP(const Player* p)
{
	if (!mutApplied(p))
		return p->np;
	double v = rint((double)p->mutation.specialRechargeTimer);
	return (int)(v < 0 ? 0 : v > gSettings.maxNP ? gSettings.maxNP : v);
}

int playerNinjaPowerStackCount(const Player* p)
{
	if (!mutApplied(p))
		return p->ninjaPowerStacks;
	return playerNP(p) < gSettings.maxNP ? 0 : 1;
}

// Player.DiveKickGravity / SuperDiveKickGravity / FlyingGuillotineGravityAcceleration / RisingKickVerticalAcceleration:
// survival's low gravity has its own
static float playerDiveKickGravity(const Player* p) { return gLowGravity.active ? gSurvival->data->lowGravityDiveKick : p->chr->diveKickGravity; }
static float playerSuperDiveKickGravity(const Player* p)
{
	(void)p;
	return gLowGravity.active ? gSurvival->data->lowGravitySuperDiveKick : gSettings.superDiveKickGravity;
}
static float playerFlyingGuillotineGravity(const Player* p)
{
	return gLowGravity.active ? gSurvival->data->lowGravityFlyingGuillotine : p->chr->flyingGuillotineGravityAcceleration;
}
static float playerRisingKickAccel(const Player* p)
{
	return gLowGravity.active ? gSurvival->data->lowGravityRisingKick : p->chr->risingKickVerticalAcceleration;
}
