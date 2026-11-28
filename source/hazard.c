#include "hazard.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "autoscroll.h"
#include "camblock.h"
#include "combat.h"
#include "fx.h"
#include "particles.h"
#include "player.h"
#include "projectile.h"
#include "settings.h"

#define CHARACTER_HIT_GRACE_PERIOD 1.0f

static Hazard* H(const void* o) { return (Hazard*)o; }
static const LvlHazard* D(const Hazard* h) { return h->data; }
static bool isBoulder(const Hazard* h) { return h->isBoulder; }
static bool isLavaPit(const Hazard* h) { return h->isLavaPit; }
enum { LAVA_PIT_OPENING = 7 };
static void changeState(Hazard* h, Scene* s, uint8_t st) { charChangeState(&h->c, s, st); }

static void play(Hazard* h, const char* name)
{
	if (name[0])
		charPlayAnimation(&h->c, name, false, 1);
}

// GameObject2d.Despawn (Actor2d's Active setter takes the body along)
static void despawn(Hazard* h, Scene* s)
{
	charSetBodyEnabled(&h->c, s, false);
	sceneInvalidate(s, &h->c.obj);
	h->c.obj.active = false;
}

// The radius attack: ExplodeOnCharacters with its damage, sparing whoever it hit in the last second
static void explode(Hazard* h, Scene* s)
{
	const LvlHazard* d = D(h);
	Character* c = &h->c;
	const SceneObject* exclude[HAZARD_MAX_RECENT_VICTIMS];
	for (int i = 0; i < h->recentCount; i++)
		exclude[i] = h->recent[i].victim;
	Vec3 o = { c->obj.pos.x + d->attackRadiusOffset[0], c->obj.pos.y + d->attackRadiusOffset[1], c->obj.pos.z + d->attackRadiusOffset[2] };
	const DamageInfo* dmg = c->currentAttackDamage.valid ? &c->currentAttackDamage : NULL;
	SceneObject* hit[8];
	int n = 0, t = d->attackTargets;
	if (d->attackRadiusPlayer > 0) {
		if (t == ATTACK_TARGET_PLAYERS_AND_ENEMIES || t == ATTACK_TARGET_PLAYERS)
			n += charExplodeOnCharactersEx(s, &c->obj, h->attack, o, d->attackRadiusPlayer, ATTACK_TARGET_PLAYERS, exclude,
			                               h->recentCount, dmg, hit + n, 8 - n);
		if (t == ATTACK_TARGET_PLAYERS_AND_ENEMIES || t == ATTACK_TARGET_ENEMIES)
			n += charExplodeOnCharactersEx(s, &c->obj, h->attack, o, d->attackRadius, ATTACK_TARGET_ENEMIES, exclude,
			                               h->recentCount, dmg, hit + n, 8 - n);
	} else {
		n = charExplodeOnCharactersEx(s, &c->obj, h->attack, o, d->attackRadius, t, exclude, h->recentCount, dmg, hit, 8);
	}
	for (int i = 0; i < n && h->recentCount < HAZARD_MAX_RECENT_VICTIMS; i++) {
		h->recent[h->recentCount].victim = hit[i];
		h->recent[h->recentCount].gracePeriodTimer = CHARACTER_HIT_GRACE_PERIOD;
		h->recentCount++;
	}
}

// ---- States ----

static void stateWaitingForTrigger(Hazard* h, int step)
{
	if (step == STEP_CONSTRUCTOR) {
		play(h, D(h)->waitingAnimation[0] ? D(h)->waitingAnimation : D(h)->activeAnimation);
		h->timeAlive = 0;
	}
}

static const AnimSet* gWarningSet;

void hazardSetWarningSet(const AnimSet* set) { gWarningSet = set; }

// WarningIcon.Reset: stopped (and so hidden)
static void warningReset(Hazard* h)
{
	if (!h->warning.set)
		return;
	animatorReset(&h->warning);
	h->warning.visible = false;
	h->warning.paused = true;
}

// Hazard.TrySetupWarning: once it'll get to the camera's middle within the threshold (as its body goes, with the
// scroll), its warning plays on its side. (CalculateTimeToReachPosition's steps, only as far as the threshold: the
// same answer, and none of its endless loop for a body that never gets there.)
static bool trySetupWarning(Hazard* h, Scene* s)
{
	Character* c = &h->c;
	if (!c->obj.active || !s->camera)
		return false;
	float centerX = s->camera->x + CAMERA_FRAME_W / 2.0f;
	const AutoScroll* a = sceneAutoScroll(s);
	float accel = c->accel.x, speed = c->speed.x;
	if (a && a->data->canApplyPassiveSpeed)
		speed += autoScrollEffectiveSpeed(a, gSettings.autoScrollGroundHazardSpeedFactor).x; // (Hazard.AutoScrollSpeedFactor)
	float maxSpeed = c->maxSpeed.x == 0 ? speed : c->maxSpeed.x;
	const float step = 1.0f / 60.0f;
	float pos = c->obj.pos.x, t = 0;
	bool up = pos < centerX, reached = false;
	while (!reached) {
		t += step;
		if (t > gSettings.autoScrollHazardWarningTimeThreshold)
			return false;
		speed = charUpdateSpeed(step, speed, accel, accel, maxSpeed);
		pos += speed * step;
		reached = up ? (pos >= centerX || maxSpeed < 0) : (pos <= centerX || maxSpeed > 0);
	}
	if (h->warning.set) { // (PlayRight / PlayLeft)
		int i = animFind(h->warning.set, c->obj.pos.x > centerX ? "Right" : "Left");
		if (i >= 0) {
			animatorSetAnim(&h->warning, i);
			animatorReplay(&h->warning);
			h->warning.playSpeed = 1;
		}
		h->warning.visible = true;
	}
	return true;
}

static void stateIdle(Hazard* h, Scene* s, int step, float dt)
{
	Character* c = &h->c;
	const LvlHazard* d = D(h);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (d->playWarningInAutoscroll && h->isAutoScrollLevel) {
			h->warning.visible = false;
			h->warningWaitingForSetup = true;
		}
		c->localTimer = d->onTimer;
		if (h->attack) {
			c->currentAttackDamage = damageInfoGenerate(h->attack, &c->obj);
			if (d->isMultihit)
				c->currentAttackDamage.attackId = ATTACK_ID_MULTIHIT;
		} else {
			c->currentAttackDamage.valid = false;
		}
		play(h, d->activeAnimation);
		if (d->activeFXPool >= 0) { // (ActiveFXPath: its particles, from its pool, at it)
			if (h->activeFX)
				sceneSetActive(s, &((SceneObject*)h->activeFX)[0], false);
			h->activeFX = (ParticleFX*)sceneSpawnPooled(s, d->activeFXPool, c->obj.pos);
			if (h->activeFX)
				((SceneObject*)h->activeFX)->flipped = c->obj.flipped;
		}
		if (isBoulder(h)) {
			// Boulder.StateIdle: it rolls off its way
			c->speed = (Vec3){ 0, 0, 0 };
			c->maxSpeed = (Vec3){ d->movementSpeed * h->moveDir[0], d->movementSpeed * h->moveDir[1],
			                      d->useGravity ? gSettings.gravityMaxSpeed : 0.0f };
			c->accel = (Vec3){ d->movementAcceleration * fabsf(h->moveDir[0]), d->movementAcceleration * fabsf(h->moveDir[1]),
			                   d->useGravity ? gSettings.gravityAcceleration : 0.0f };
		}
		break;
	case STEP_TICK: {
		// (an ExpandableHazard's own explosion, copy 0's, made with its row's (below): one radius for all)
		bool rowFirst = false;
		// (Hazard.StateIdle's: none of it until its warning's set up; Boulder's and ExpandableHazard's own after it)
		if (h->warningWaitingForSetup) {
			if (!trySetupWarning(h, s))
				goto subclasses;
			h->warningWaitingForSetup = false;
		}
		if (h->warning.set) {
			animatorTick(&h->warning, dt);
			if (!h->warningWaitingForSetup && h->warning.finished)
				h->warning.visible = false;
		}
		h->timeAlive += dt;
		if (h->timeAlive >= h->timeLimit && h->timeLimit > 0 && h->hitTargetDeathDelayTimer <= 0)
			changeState(h, s, HAZARD_DEAD);
		if (h->onTimer > 0) {
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				changeState(h, s, d->spinOffAnimation[0] ? HAZARD_SPIN_OFF : HAZARD_OFF);
		}
		if (h->hitTargetDeathDelayTimer > 0) {
			h->hitTargetDeathDelayTimer -= dt;
			if (h->hitTargetDeathDelayTimer <= 0)
				changeState(h, s, HAZARD_DEAD);
		}
		if (c->obj.visibleOnScreen && h->attackRadius > 0) {
			// (explode's, with one radius: the same as the row's first explosion, its exclusions as they are now)
			rowFirst = h->isExpandable && d->attackRadiusPlayer <= 0;
			if (!rowFirst)
				explode(h, s);
		}
	subclasses:
		if (h->isExpandable && c->obj.visibleOnScreen && h->attackRadius > 0) { // (ExpandableHazard.StateIdle, after)
			// (each extra copy with the exclusions as they were after the hazard's own explosion, copy 0's)
			const SceneObject* exclude[HAZARD_MAX_RECENT_VICTIMS];
			int ne = h->recentCount;
			for (int i = 0; i < ne; i++)
				exclude[i] = h->recent[i].victim;
			const DamageInfo* dmg = c->currentAttackDamage.valid ? &c->currentAttackDamage : NULL;
			CharExplodeRow row = { 0 }; // (the copies' explosions: the targets' own checks made once, until a hit)
			for (int k = rowFirst ? 0 : 1; k < h->expandSize; k++) {
				Vec3 o = { k ? c->obj.pos.x + (float)(k * h->expandSpacing) + d->attackRadiusOffset[0]
				             : c->obj.pos.x + d->attackRadiusOffset[0],
				           c->obj.pos.y + d->attackRadiusOffset[1], c->obj.pos.z + d->attackRadiusOffset[2] };
				SceneObject* hit[8];
				int n = charExplodeRowOnCharacters(&row, s, &c->obj, h->attack, o, d->attackRadius, d->attackTargets, exclude, ne,
				                                   dmg, hit, 8);
				for (int i = 0; i < n && h->recentCount < HAZARD_MAX_RECENT_VICTIMS; i++) {
					h->recent[h->recentCount].victim = hit[i];
					h->recent[h->recentCount].gracePeriodTimer = CHARACTER_HIT_GRACE_PERIOD;
					h->recentCount++;
				}
				if (k == 0 && n) { // (copy 0 hit: the others' exclusions as they are after it; its row goes on plainly)
					ne = h->recentCount;
					for (int i = 0; i < ne; i++)
						exclude[i] = h->recent[i].victim;
				}
			}
			charExplodeRowEnd(&row);
		}
		if (isBoulder(h)) {
			// (Its rolling sound is played by its owner game's audio: drawing only here.)
			if (d->rollSoundLoop[0] && (charIsOnGround(c) || !d->rollSoundRequireOnGround) && c->obj.visibleOnScreen &&
			    (c->speed.x != 0 || c->speed.y - c->speed.z != 0))
				scenePlaySound(s, d->rollSoundLoop);
			float cx = s->camera->x + CAMERA_FRAME_W / 2.0f;
			if (!c->obj.visibleOnScreen && c->speed.x != 0 && (c->speed.x < 0) == (c->obj.pos.x < cx))
				despawn(h, s);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		h->warning.visible = false;
		c->currentAttackDamage.valid = false;
		if (isBoulder(h))
			charResetSpeed(c);
		if (h->activeFX)
			particleFXStopEmitters(h->activeFX);
		h->activeFX = NULL;
		break;
	}
}

// Hazard.Active's setter: its particles start or stop with it
void hazardOnSetActive(Hazard* h, bool active)
{
	if (!h->activeFX)
		return;
	if (active)
		particleFXStartEmitters(h->activeFX);
	else
		particleFXStopEmitters(h->activeFX);
}

static void stateDead(Hazard* h, Scene* s, int step, float dt)
{
	Character* c = &h->c;
	const LvlHazard* d = D(h);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(h, d->deathAnimation);
		if (d->stopAnimationForBlinkOnDeath && d->blinkOnDeath)
			charSetPaused(c, true);
		if (d->deathFXPath[0]) {
			// (at its body's collision box's centre)
			BodyBox b = c->box;
			Vec3 at = { c->obj.pos.x + (float)(b.x + b.w / 2), c->obj.pos.y + (float)(b.y + b.h / 2), 0 };
			sceneSpawnByPath(s, d->deathFXPath, at);
		}
		h->deathTimer = 0;
		break;
	case STEP_TICK:
		if (d->blinkOnDeath) {
			if (!d->waitForAnimationFinishForBlinkOnDeath || c->anim.finished) {
				c->visible = fmod((double)h->deathTimer, (double)gSettings.deathBlinkInterval * 2.0) < (double)gSettings.deathBlinkInterval;
				h->deathTimer += dt;
				if (h->deathTimer > gSettings.deathBlinkDuration)
					despawn(h, s);
			}
		} else if (d->despawnAfterDeath && (c->anim.finished || !d->deathAnimation[0])) {
			despawn(h, s);
		}
		break;
	}
}

// LavaPit.StateOpening: open, its cover shatters (flinging a shard from each of its anchors named
// "<name>:<horizontal angle>,<vertical angle>"); the shards gone, it's an open pit
static void lavaPitStateOpening(Hazard* h, Scene* s, int step)
{
	const LvlHazard* d = D(h);
	Character* c = &h->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		h->isOpen = true;
		int a = animFind(c->anim.set, d->activeAnimation);
		if (a >= 0)
			animatorSetAnim(&c->anim, a); // (Animator.CurrentAnimationID)
		if (!h->hasOverlay)
			break;
		animatorPlay(&h->overlay, d->overlayOpeningAnimation, false, 1);
		const AttackStats* attack = attackAt(s->attacks, d->openAttack);
		if (!attack)
			break;
		const AnimSet* set = h->overlay.set;
		const TanmFrame* f = &set->frames[animatorFrame(&h->overlay)];
		for (int i = 0; i < f->anchorCount; i++) {
			const TanmAnchor* an = &set->anchors[f->anchorFirst + i];
			// GetAnchorPoint (global: at the cover's position, facing its way), back up by the pit's height
			float ax = h->overlayPos.x + (c->obj.flipped ? -an->x : an->x);
			float ay = an->y + (h->overlayPos.y - h->overlayPos.z) + c->obj.pos.z;
			Vec3 p = { ax, c->obj.pos.y + (ay - c->obj.pos.y), c->obj.pos.z + d->projectileSpawnOffsetZ };
			const char* name = animString(set, an->name);
			const char* colon = strchr(name, ':');
			float h0, v0;
			if (!colon || sscanf(colon + 1, "%f,%f", &h0, &v0) != 2)
				continue;
			float hr = 3.14159265f / 180.0f * h0, vr = 3.14159265f / 180.0f * v0;
			float hx = (float)cos(hr), hy = (float)sin(hr), vx = (float)cos(vr), vy = (float)sin(vr);
			hx = fabsf(hx) < 1e-7f ? 0 : hx;
			hy = fabsf(hy) < 1e-7f ? 0 : hy;
			vx = fabsf(vx) < 1e-7f ? 0 : vx;
			vy = fabsf(vy) < 1e-7f ? 0 : vy;
			projectileSpawn(s, &c->obj, attack, p, (Vec3){ vx * hx, vx * hy, vy });
		}
		break;
	}
	case STEP_TICK:
		if (h->hasOverlay && h->overlay.finished)
			changeState(h, s, HAZARD_IDLE);
		break;
	case STEP_DESTRUCTOR:
		if (h->hasOverlay)
			animatorStop(&h->overlay);
		break;
	}
}

static void runState(Character* ch, Scene* s, uint8_t st, int step, float dt)
{
	Hazard* h = H(ch);
	const LvlHazard* d = D(h);
	switch (st) {
	case HAZARD_WAITING_FOR_TRIGGER:
		stateWaitingForTrigger(h, step);
		break;
	case HAZARD_IDLE:
		stateIdle(h, s, step, dt);
		break;
	case HAZARD_DEAD:
		stateDead(h, s, step, dt);
		break;
	case HAZARD_SPIN_ON:
		if (step == STEP_CONSTRUCTOR)
			play(h, d->spinOnAnimation);
		else if (step == STEP_TICK && ch->anim.finished)
			changeState(h, s, HAZARD_IDLE);
		break;
	case HAZARD_SPIN_OFF:
		if (step == STEP_CONSTRUCTOR)
			play(h, d->spinOffAnimation);
		else if (step == STEP_TICK && ch->anim.finished)
			changeState(h, s, HAZARD_OFF);
		break;
	case HAZARD_OFF:
		if (step == STEP_CONSTRUCTOR) {
			ch->localTimer = d->offTimerInitial > 0 && !h->offDidInitialDelay ? d->offTimerInitial : d->offTimer;
			h->offDidInitialDelay = true;
			play(h, d->offAnimation);
		} else if (step == STEP_TICK && h->offTimer > 0) {
			ch->localTimer -= dt;
			if (ch->localTimer <= 0)
				changeState(h, s, d->spinOnAnimation[0] ? HAZARD_SPIN_ON : HAZARD_IDLE);
		}
		break;
	case BOULDER_WAITING_TO_SPAWN: // (LAVA_PIT_OPENING)
		if (isLavaPit(h)) {
			lavaPitStateOpening(h, s, step);
			break;
		}
		// Boulder.StateWaitingToSpawn: still until its wave starts or it comes into view
		if (step == STEP_CONSTRUCTOR) {
			play(h, d->waitingAnimation[0] ? d->waitingAnimation : d->activeAnimation);
			charResetSpeed(ch);
		} else if (step == STEP_TICK) {
			if (h->trigger) {
				h->trigger = false;
				changeState(h, s, HAZARD_IDLE);
			} else if (ch->obj.visibleOnScreen) {
				changeState(h, s, HAZARD_IDLE);
			}
		}
		break;
	default:
		break;
	}
}

void hazardOnTriggerSetup(Hazard* h, Scene* s) { charSetState(&h->c, s, HAZARD_WAITING_FOR_TRIGGER); }

void hazardOnTriggered(Hazard* h, Scene* s)
{
	if (h->c.state == HAZARD_WAITING_FOR_TRIGGER)
		changeState(h, s, D(h)->spinOnAnimation[0] ? HAZARD_SPIN_ON : HAZARD_IDLE);
}

// ---- Manhole ----

#define PLAYFIELD_PHYSICALS 0x0083 // PlayfieldFlag.PHYSICALS: PLAYER | AI | WALL

static void reachOrigin(const Hazard* h, float* x, float* y)
{
	*x = h->c.obj.pos.x + D(h)->reachOffset[0];
	*y = h->c.obj.pos.y + D(h)->reachOffset[1];
}

bool hazardIsNearManhole(const Hazard* h, float x, float y)
{
	const LvlHazard* d = D(h);
	float ox, oy;
	reachOrigin(h, &ox, &oy);
	float r = fmaxf(d->reach[0], d->reach[1]);
	float dx = x - ox, dy = y - oy;
	return dx * dx + dy * dy < r * r;
}

// The player's body at a spot runs into a wall
static bool playerBlockedAt(const Player* p, const Scene* s, Vec3 v)
{
	BodyBox b = p->c.box;
	return sceneRectCollidesWithPlayfield(s, (Rect){ b.x + (int)v.x, b.y + (int)v.y, b.w, b.h }, PLAYFIELD_PHYSICALS);
}

// Manhole.OnHitTarget(Player): down into it, to climb back out a little behind where they came from.
static void manholeOnHitTarget(Hazard* h, Scene* s, Player* p)
{
	const LvlHazard* d = D(h);
	Vec3 pos = h->c.obj.pos;
	if (d->teleportTargetOnHit) {
		Vec3 v = { pos.x + d->teleportOffset[0], pos.y + d->teleportOffset[1], pos.z + d->teleportOffset[2] };
		if (!playerBlockedAt(p, s, v)) {
			p->c.obj.pos = v; // (Actor2d.TeleportTo)
			sceneInvalidate(s, &p->c.obj);
		}
	}
	// (the climb-out spot behind the hole: not in an autoscrolling level, where the player keeps the one it had)
	if (!h->isAutoScrollLevel) {
		Vec3 v = { pos.x - (p->c.obj.flipped ? -64.0f : 64.0f), pos.y, pos.z };
		if (!playerBlockedAt(p, s, v))
			playerSetClimbOutPosition(p, v);
	}
	p->climbOutRepositionDelay = 0.1f;
	// (the fallen player's line in a speech bubble, after FallInHoleMessageDelay)
	if (d->showBubble && h->bubbleMessageCount < SCENE_MAX_PLAYERS) {
		h->bubbleMessages[h->bubbleMessageCount].delayTimer = 0;
		snprintf(h->bubbleMessages[h->bubbleMessageCount].locId, sizeof(h->bubbleMessages[0].locId), "%s%s",
		         d->speechBubbleLocPrefix, p->pf->internalName);
		h->bubbleMessageCount++;
	}
}

// Manhole.Tick's end: each line due spawns its bubble at the manhole
static void manholeTickBubbles(Hazard* h, Scene* s, float dt)
{
	float delay = gSettings.fallInHoleMessageDelay;
	for (int i = h->bubbleMessageCount - 1; i >= 0; i--) {
		float before = h->bubbleMessages[i].delayTimer;
		h->bubbleMessages[i].delayTimer += dt;
		if (h->bubbleMessages[i].delayTimer >= delay && before < delay) {
			sceneSpawnSpeechBubble(s, h->c.obj.pos.x, h->c.obj.pos.y, h->bubbleMessages[i].locId, true);
			memmove(&h->bubbleMessages[i], &h->bubbleMessages[i + 1],
			        (size_t)(h->bubbleMessageCount - i - 1) * sizeof(h->bubbleMessages[0]));
			h->bubbleMessageCount--;
		}
	}
}

// Manhole.Tick: open, it swallows the players who step onto it.
static void manholeSwallow(Hazard* h, Scene* s)
{
	Character* c = &h->c;
	const LvlHazard* d = D(h);
	if (!c->obj.visibleOnScreen || !h->isOpen)
		return;
	float ox, oy;
	reachOrigin(h, &ox, &oy);
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		Character* pc = &p->c;
		if (charCanCurrentlyBeGrabbed(pc) && !charIsDead(pc) && pc->obj.visibleOnScreen && charOnGround(pc) &&
		    pc->obj.pos.z == c->obj.pos.z && hazardIsNearManhole(h, pc->obj.pos.x, pc->obj.pos.y) &&
		    ellipseCollide(ox, oy, d->reach[0], d->reach[1], pc->obj.pos.x, pc->obj.pos.y, 0.10000000149011612, 0.10000000149011612) &&
		    charApplyAttackDirect(pc, s, (Vec3){ c->obj.pos.x + d->reachOffset[0], c->obj.pos.y + d->reachOffset[1], c->obj.pos.z },
		                          &c->currentAttackDamage, -1))
			manholeOnHitTarget(h, s, p);
	}
}

// Hazard.OnHitTarget: one that dies on a hit does (or after its delay)
static void onHitTarget(Hazard* h, Scene* s, const AttackResult* r)
{
	if (h->c.obj.active && h->c.state != HAZARD_SURVIVAL_HIDDEN && h->c.state != HAZARD_DEAD && D(h)->dieOnHitTarget &&
	    (attackResultDidDamage(r) || r->result == RESULT_BLOCKED)) {
		if (D(h)->dieOnHitTargetDelay > 0)
			h->hitTargetDeathDelayTimer = D(h)->dieOnHitTargetDelay;
		else
			changeState(h, s, HAZARD_DEAD);
	}
}

void hazardOnAttackOutcome(Character* c, Scene* s, const AttackResult* r)
{
	Hazard* h = H(c);
	if (attackResultDidDamage(r)) {
		onHitTarget(h, s, r);
		if (D(h)->isManhole && r->victim && r->victim->kind == OBJ_PLAYER) // (Manhole.OnHitTarget)
			manholeOnHitTarget(h, s, (Player*)r->victim);
		scenePlaySound(s, D(h)->hitTargetSound);
	}
	if (r->result != RESULT_UNAFFECTED)
		attackResultSpawnHitFX(s, r);
}

uint16_t hazardAttackBoxType(const Character* c)
{
	// (never any attack box: not an attacker, which the attack box pass would only count none of, every frame)
	if (H(c)->noAttackBoxes)
		return 0;
	int t = H(c)->data->attackTargets;
	return t == ATTACK_TARGET_PLAYERS_AND_ENEMIES ? (COL_PLAYER | COL_ENEMY) : t == ATTACK_TARGET_PLAYERS ? COL_PLAYER : COL_ENEMY;
}

static bool canCurrentlyDoDamage(const Character* c) { (void)c; return true; }

// ExpandableHazard.GetVisibilityZone: its row's frame as of its reset (another hazard's: Character's)
static bool hzFixedVisibilityZone(const Character* c, Rect* out)
{
	const Hazard* h = (const Hazard*)c;
	if (!h->isExpandable)
		return false;
	*out = h->selectionBox;
	return true;
}

static const CharacterVT hazardVT = {
	.runState = runState,
	.fixedVisibilityZone = hzFixedVisibilityZone,
	.canCurrentlyDoDamage = canCurrentlyDoDamage,
};

// ---- The object ----

static void hzReset(SceneObject* o, Scene* s)
{
	Hazard* h = H(o);
	Character* c = &h->c;
	const LvlHazard* d = D(h);
	// Boulder.Reset: its way, normalized (Vector2.NormalizedOrZero)
	float mx = d->movementDir[0], my = d->movementDir[1];
	if (mx != 0 || my != 0) {
		float inv = 1.0f / (float)sqrt((double)(mx * mx + my * my));
		mx *= inv;
		my *= inv;
	}
	h->moveDir[0] = mx;
	h->moveDir[1] = my;
	// GameObject2d, AnimatedGameObject, Actor2d
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = c->previousPos = o->initialPos;
	animatorReset(&c->anim);
	c->visible = true;
	o->flipped = !d->faceRightOnStart;
	charResetSpeed(c);
	c->col = (CollisionResult){ 0 };
	c->colIsStill = false;
	c->pushedAgainst = NULL;
	charSetBodyEnabled(c, s, o->startActive);
	c->displacementEnabled = true;
	// Hazard.Reset (on an autoscroll stage, it goes along with the scroll)
	h->isAutoScrollLevel = sceneAutoScroll(s) != NULL;
	c->collisionMask = COL_PLAYFIELD;
	c->collideWithBoundaryX = c->collideWithBoundaryY = false;
	c->affectedByPassiveSpeed = h->isAutoScrollLevel;
	c->currentAttackDamage.valid = false;
	h->recentCount = 0;
	h->timeAlive = 0;
	h->hitTargetDeathDelayTimer = 0;
	warningReset(h);
	h->warningWaitingForSetup = false;
	h->deathTimer = 0;
	// (Boulder.InitialState: waiting to be triggered, except pooled or on an autoscroll stage: rolling at once;
	// SelfTriggerHazard's: waiting for its trigger)
	charSetState(c, s, isBoulder(h) ? (!o->pooled && !h->isAutoScrollLevel ? BOULDER_WAITING_TO_SPAWN : HAZARD_IDLE)
	                   : d->isSelfTrigger ? HAZARD_WAITING_FOR_TRIGGER
	                   : d->offTimerInitial > 0 ? HAZARD_OFF : d->spinOnAnimation[0] ? HAZARD_SPIN_ON : HAZARD_IDLE);
	// Boulder.Reset
	h->trigger = false;
	if (isBoulder(h) && d->ignorePlayfieldCollisions)
		c->collisionMask = 0;
	// Manhole.Reset
	h->isOpen = true;
	h->bubbleMessageCount = 0;
	if (d->isManhole)
		play(h, d->activeAnimation);
	// ExpandableHazard.Reset: its row's frame (the current frame's, as wide as the row)
	if (d->isExpandable) {
		const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
		if (c->anim.set->anims[c->anim.anim].frameCount > 0 && d->expandSize > 0) {
			int x = f->rectX, w = f->rectW;
			if (c->obj.flipped)
				x = -w - x;
			h->selectionBox = (Rect){ x + (int)(c->obj.pos.x + c->animOffset.x),
			                          f->rectY + (int)((c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z)),
			                          (d->expandSize - 1) * d->expandSpacing + w, f->rectH };
		}
	}
	// LavaPit.Reset: closed under its cover (or open, without), its embers glowing
	if (isLavaPit(h)) {
		h->isOpen = d->startOpen;
		if (h->hasOverlay) {
			animatorReset(&h->overlay);
			if (h->isOpen)
				animatorStop(&h->overlay);
			else
				animatorPlay(&h->overlay, d->overlayIdleAnimation, false, 1);
		}
		if (h->hasEmbers) {
			animatorReset(&h->embers);
			animatorPlay(&h->embers, d->embersIdleAnimation, false, 1);
		}
	}
	// Billboard.Reset: no collisions, still, waiting to fall
	if (d->isBillboard) {
		c->collisionMask = 0;
		charResetSpeed(c);
		changeState(h, s, HAZARD_WAITING_FOR_TRIGGER);
	}
	// SelfTriggerHazard.Reset: its trigger made anew
	if (d->isSelfTrigger)
		trigger3DInitSelf(&h->selfTrigger, o, d->selfTriggerZone, d->selfTriggerDepth, s);
}

// SelfTriggerHazard.RegainFocus: its trigger made anew
static void hzRegainFocus(SceneObject* o, Scene* s)
{
	Hazard* h = H(o);
	if (D(h)->isSelfTrigger)
		trigger3DInitSelf(&h->selfTrigger, o, D(h)->selfTriggerZone, D(h)->selfTriggerDepth, s);
}

// Billboard.CanFall and Fall
bool hazardBillboardCanFall(const Hazard* h) { return h->data->isBillboard && h->c.state == HAZARD_WAITING_FOR_TRIGGER; }
void hazardBillboardFall(Hazard* h, Scene* s) { changeState(h, s, HAZARD_IDLE); }

static void hzTick(SceneObject* o, Scene* s, float dt)
{
	Hazard* h = H(o);
	Character* c = &h->c;
	for (int i = h->recentCount - 1; i >= 0; i--) {
		h->recent[i].gracePeriodTimer -= dt;
		if (h->recent[i].gracePeriodTimer <= 0) {
			memmove(&h->recent[i], &h->recent[i + 1], (size_t)(h->recentCount - i - 1) * sizeof(h->recent[0]));
			h->recentCount--;
		}
	}
	if (h->hasOverlay) // (LavaPit.Tick: its cover and embers first)
		animatorTick(&h->overlay, dt);
	if (h->hasEmbers)
		animatorTick(&h->embers, dt);
	// AnimatedGameObject.Tick, then Actor2d's state
	animatorTick(&c->anim, dt);
	charRunState(c, s, STEP_TICK, dt);
	if (h->isManhole && c->state != HAZARD_SURVIVAL_HIDDEN) { // (Manhole.Tick)
		manholeSwallow(h, s);
		manholeTickBubbles(h, s, dt);
	}
}

static void hzPostTick(SceneObject* o, Scene* s, float dt)
{
	(void)s;
	(void)dt;
	Hazard* h = H(o);
	Character* c = &h->c;
	// (Actor2d.PostTick's FSM step first: none of its states has one)
	charSyncBodyPosition(c);
	// Hazard.PostTick: landed, it stops falling
	if (c->col.correction.z < 0 && c->speed.z < 0)
		c->speed.z = 0;
	// LavaPit.PostTick: its cover and embers where it is (only a lava pit's read: its drawing and opening)
	if (h->isLavaPit || h->hasOverlay || h->hasEmbers)
		h->overlayPos = (Vec3){ c->obj.pos.x + c->animOffset.x, c->obj.pos.y + c->animOffset.y, c->obj.pos.z + c->animOffset.z };
}

static void hzVisibility(SceneObject* o, Scene* s)
{
	Hazard* h = H(o);
	charUpdateVisibility(&h->c, s);
	if (!isBoulder(h) || s->justSpawning)
		return;
	// Boulder.OnMovedOutsideScene: entirely off the stage, it's gone
	const TanmFrame* f = &h->c.anim.set->frames[animatorFrame(&h->c.anim)];
	if (f->rectW <= 0 || !o->active)
		return;
	int x = f->rectX, w = f->rectW;
	if (o->flipped)
		x = -w - x;
	x += (int)o->pos.x;
	int y = f->rectY + (int)(o->pos.y - o->pos.z), hh = f->rectH;
	int lw = s->map->width * s->map->tileSize, lh = s->map->height * s->map->tileSize;
	if (!(x < lw && 0 < x + w && y < lh && 0 < y + hh))
		despawn(h, s);
}

static void hzMessage(SceneObject* o, Scene* s, SceneObject* sender, int message, const void* param)
{
	(void)sender;
	(void)param;
	Hazard* h = H(o);
	// Boulder.ProcessMessage: a trigger (a breakable's death trigger) activates it; its wave starting sets it off.
	// (InitTrigger, 9, sent at its trigger's Init: the exported StartActive already has it.)
	if (isBoulder(h) && message == MSG_TRIGGER)
		sceneSetActive(s, o, true);
	if (isBoulder(h) && message == MSG_WAVE_START && h->c.state == BOULDER_WAITING_TO_SPAWN)
		h->trigger = true;
	// Manhole.ProcessMessage: closed until its wave starts (its cover taken off)
	if (D(h)->isManhole && (message == MSG_WAVE_RESET || message == MSG_WAVE_START)) {
		h->isOpen = message == MSG_WAVE_START;
		play(h, h->isOpen ? D(h)->activeAnimation : D(h)->waitingAnimation);
	}
}

// Hazard.LoseFocus: done and meant to go, gone; otherwise it starts over
static void hzLoseFocus(SceneObject* o, Scene* s)
{
	Hazard* h = H(o);
	if (!o->active)
		return;
	if (h->c.state == HAZARD_DEAD && D(h)->despawnAfterDeath)
		despawn(h, s);
	else
		hzReset(o, s);
}

static const ObjectVT hazardObjVT = {
	.loseFocus = hzLoseFocus,
	.regainFocus = hzRegainFocus,
	.reset = hzReset,
	.tick = hzTick,
	.postTick = hzPostTick,
	.updateVisibility = hzVisibility,
	.message = hzMessage,
};

void hazardInitLavaPit(Hazard* h, const AnimSet* overlay, const AnimSet* embers)
{
	if (overlay) {
		animatorInit(&h->overlay, overlay);
		h->overlay.audible = NULL; // (never told its audibility: always audible)
		h->hasOverlay = true;
	}
	if (embers) {
		animatorInit(&h->embers, embers);
		h->embers.audible = NULL; // (never told its audibility: always audible)
		h->hasEmbers = true;
	}
}

bool hazardLavaPitIsOpen(const Hazard* h) { return h->isOpen; }

void hazardLavaPitOpen(Hazard* h, Scene* s)
{
	if (!h->isOpen)
		changeState(h, s, LAVA_PIT_OPENING);
}

void hazardInit(Hazard* h, const LvlHazard* data, const LvlObject* obj, const AnimSet* set, const AttackList* attacks,
                Scene* s)
{
	memset(h, 0, sizeof(*h));
	h->data = data;
	h->isExpandable = data->isExpandable;
	h->isBoulder = data->isBoulder;
	h->isManhole = data->isManhole;
	h->isLavaPit = data->isLavaPit;
	h->attackRadius = data->attackRadius;
	h->timeLimit = data->timeLimit;
	h->onTimer = data->onTimer;
	h->offTimer = data->offTimer;
	h->expandSize = data->expandSize;
	h->expandSpacing = data->expandSpacing;
	// (no attack box in any of its set's frames: its own animator's are its only ones, a hazard having no weapon, box
	// animator or box layers, so its attack box count is always 0)
	h->noAttackBoxes = true;
	for (uint32_t i = 0; set && i < set->hdr->frameCount; i++)
		if (set->frames[i].attackCount) {
			h->noAttackBoxes = false;
			break;
		}
	h->cls.collisionBox = (BodyBox){ data->collisionBox.x, data->collisionBox.y, data->collisionBox.w, data->collisionBox.h };
	h->cls.vulnerabilityBoxDepth = data->vulnerabilityBoxDepth;
	h->cls.maxHP = 1;
	h->cls.pushbackSpeedFactor = 1;
	h->cls.gravityAcceleration = gSettings.gravityAcceleration;
	h->cls.gravityMaxSpeed = gSettings.gravityMaxSpeed;
	Character* c = &h->c;
	c->obj.vt = &hazardObjVT;
	c->obj.kind = OBJ_HAZARD;
	c->obj.name = obj->name;
	c->obj.startActive = obj->startActive;
	c->obj.initialPos = c->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	charInit(c, &hazardVT, &h->cls, set, s);
	c->still = &h->still;
	if (gWarningSet) // (Hazard.Init: its WarningIcon)
		animatorInit(&h->warning, gWarningSet);
	c->canPushbackBeMirrored = false;
	c->canDoDamage = true;
	c->visible = true;
	c->canBeHurt = false;
	h->attack = attackAt(attacks, data->attack);
	if (obj->flags & LVL_OBJ_POOLED) { // (Dirtbag's hole traps)
		c->obj.pooled = c->obj.disposed = true;
		c->obj.active = false;
	} else {
		sceneAdd(s, &c->obj);
	}
}

// Hazard.SurvivalEnabledOutsideArena (CleanupAfterArena leaves it on)
bool hazardSurvivalEnabledOutsideArena(const Hazard* h) { return h->data->survivalEnabledOutsideArena; }
