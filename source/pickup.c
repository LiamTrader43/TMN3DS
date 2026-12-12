#include "pickup.h"

#include <math.h>
#include <string.h>

#include "achievements.h"

#include "fx.h"
#include "player.h"
#include "settings.h"
#include "survival.h"

enum { PICKUP_IDLE, PICKUP_COLLECTED, PICKUP_HELD_BY_NPC, PARTY_WAIT_FOR_GAME_LOAD, PARTY_MORPH };

#define FLASH_IDLE_DELAY        4.0f
#define FLASH_IDLE_DURATION     0.016f
#define FLASH_IDLE_REPEAT_DELAY 0.1f
#define FLASH_COLLECT_DURATION  0.1f
#define SHAKE_DURATION          0.5f
#define SHAKE_SPEED             30.0f
#define SHAKE_INTENSITY         3.0f
#define STEAM_VISIBLE_DURATION  15.0f
#define STEAM_BLINK_DURATION    0.5f
#define STEAM_BLINK_INTERVAL    0.05f

static const LvlPickup* D(const Pickup* p) { return p->data; }
static bool isCameo(const Pickup* p) { return D(p)->kind == PICKUP_CAMEO_PICKUP; }
static bool isCollectible(const Pickup* p) { return D(p)->kind == PICKUP_SIDE_MISSION_COLLECTIBLE; }

bool (*gPickupStoryFound)(int kind, const uint8_t guid[16]);
void (*gPickupStoryFind)(int kind, const uint8_t guid[16]);
static bool isBox(const Pickup* p) { return D(p)->kind <= PICKUP_BOX_PICKUP && D(p)->kind != PICKUP_CAMEO_PICKUP &&
                                            D(p)->kind != PICKUP_SIDE_MISSION_COLLECTIBLE; }
static bool isParty(const Pickup* p) { return D(p)->kind == PICKUP_PARTY_PIZZA; }
static bool isFlying(const Pickup* p) { return D(p)->kind == PICKUP_FLYING_PIZZA; }
static bool isCrystal(const Pickup* p) { return D(p)->kind == PICKUP_CRYSTAL_SHARD_PICKUP; }

static void setAnim(Animator* a, const char* name) { animatorSetAnim(a, animFind(a->set, name)); }
static bool animValid(const Pickup* p, const char* name) { return name[0] && animFind(p->anim.set, name) >= 0; } // (AnimationID.IsValid)

static void runState(Pickup* p, uint8_t st, int step, float dt);

static void changeState(Pickup* p, uint8_t st)
{
	runState(p, p->state, STEP_DESTRUCTOR, 0);
	p->state = st;
	runState(p, st, STEP_CONSTRUCTOR, 0);
	p->stateChanged = true;
}

static void setState(Pickup* p, uint8_t st)
{
	p->state = st;
	runState(p, st, STEP_CONSTRUCTOR, 0);
	p->stateChanged = true;
}

static Rect pickupZone(const Pickup* p) { return p->isPartyForm ? D(p)->partyPickupZone : D(p)->classPickupZone; }
static Range pickupDepth(const Pickup* p) { return p->isPartyForm ? D(p)->partyPickupDepth : D(p)->classPickupDepth; }

static bool playerCanBeHealed(const Player* pl) { return !charIsDead(&pl->c) && pl->c.hp < pl->c.maxHP; }

static bool canPickup(const Pickup* p, const Player* pl)
{
	switch (D(p)->kind) {
	case PICKUP_PARTY_PIZZA:
		if (p->isPartyForm) {
			for (int i = 0; i < p->scene->playerCount; i++)
				if (playerCanBeHealed(p->scene->players[i]))
					return true;
			return false;
		}
		return pl && playerCanBeHealed(pl);
	case PICKUP_PIZZA:
	case PICKUP_FLYING_PIZZA:
		return pl && playerCanBeHealed(pl);
	case PICKUP_SCORE_PICKUP:
	case PICKUP_STATUS_EFFECT_PIZZA:
	case PICKUP_SIDE_MISSION_COLLECTIBLE:
	case PICKUP_CRYSTAL_SHARD_PICKUP:
		return pl && !charIsDead(&pl->c);
	default:
		return true;
	}
}

// Player.Heal(amount, maxHealIfNegativeRequested: true)
static void healPlayer(Player* pl, int amount)
{
	int missing = pl->c.maxHP - pl->c.hp;
	pl->c.hp += amount > 0 ? (amount < missing ? amount : missing) : missing;
}

// Pizza.ApplyPickupEffect's heal (its effect over the player, following it)
static void healEffect(Pickup* p, Player* pl, int amount)
{
	Scene* s = p->scene;
	const Character* c = &pl->c;
	const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
	FX* fx = fxSpawn(s, gSettings.healFXPath, (Vec3){ c->obj.pos.x, c->obj.pos.y + 0.1f, c->obj.pos.z + (float)(f->rectH / 2) });
	if (fx)
		fxSetLink(fx, (SceneObject*)&pl->c.obj);
	playerStartReviveFlashFX(pl);
	healPlayer(pl, amount);
}

static void applyPickupEffect(Pickup* p)
{
	Player* pl = p->targetPlayer;
	switch (D(p)->kind) {
	case PICKUP_PARTY_PIZZA:
		if (p->isPartyForm) {
			bool eaten = false;
			for (int i = 0; i < p->scene->playerCount; i++)
				if (!charIsDead(&p->scene->players[i]->c)) {
					healEffect(p, p->scene->players[i], D(p)->partyHealAmount);
					eaten = true;
				}
			if (eaten) // (once for each player's save: the one)
				statIncrement(STAT_PIZZAS_EATEN, 1);
			break;
		}
		// fallthrough
	case PICKUP_PIZZA:
	case PICKUP_FLYING_PIZZA:
		if (canPickup(p, pl)) {
			healEffect(p, pl, D(p)->healAmount);
			if (D(p)->kind != PICKUP_FLYING_PIZZA) // (Pizza's: FlyingPizza counts none)
				statIncrement(STAT_PIZZAS_EATEN, 1);
		}
		break;
	case PICKUP_SCORE_PICKUP:
		if (canPickup(p, pl))
			playerIncrementScoreWithPopup(pl, D(p)->scoreReward, gSettings.scorePopupFormat); // (ScorePickup)
		break;
	case PICKUP_STATUS_EFFECT_PIZZA:
		if (canPickup(p, pl))
			playerAddStatusEffect(pl, D(p)->statusEffectType, true, D(p)->statusEffectDuration);
		break;
	case PICKUP_CAMEO_PICKUP: // (CameoPickup: freed, in the save, and its points)
		if (gPickupStoryFind)
			gPickupStoryFind(D(p)->kind, D(p)->storyId);
		for (int i = 0; i < p->scene->playerCount; i++) {
			Player* q = p->scene->players[i];
			if (q->c.obj.active)
				playerIncrementScoreWithPopup(q, gSettings.cameoFoundScoreReward, gSettings.scorePopupFormat);
			else // (GamePlayerInfo.Score)
				playerIncrementScore(q, gSettings.cameoFoundScoreReward);
		}
		break;
	case PICKUP_SIDE_MISSION_COLLECTIBLE: // (SideMissionCollectible: picked up, in the save)
		if (gPickupStoryFind)
			gPickupStoryFind(D(p)->kind, D(p)->storyId);
		break;
	case PICKUP_CRYSTAL_SHARD_PICKUP: // (CrystalShardPickup: its shards counted in; its effect)
		if (gSurvival && (canPickup(p, pl) || p->isAnonymous))
			survivalAddCrystalShards(gSurvival, p->reward, true);
		fxSpawn(p->scene, D(p)->pickupFXPath, (Vec3){ p->obj.pos.x + p->animOffset.x, p->obj.pos.y + p->animOffset.y,
		                                             p->obj.pos.z + p->animOffset.z });
		break;
	default:
		break;
	}
}

static void despawn(Pickup* p)
{
	sceneInvalidate(p->scene, &p->obj);
	p->obj.active = false;
}

static void completePickup(Pickup* p, bool canDespawn)
{
	if (!p->hasApplied) {
		if (p->targetPlayer)
			p->targetPlayer->totalPickupsCollected++;
		if (p->targetPlayer || p->isAnonymous)
			applyPickupEffect(p);
		p->hasApplied = true;
	}
	if (D(p)->killOnPickup && canDespawn)
		despawn(p);
}

// ---- BoxPickup ----

static void startOpening(Pickup* p)
{
	p->isOpening = true;
	p->timeOpened = 0;
	if (animValid(p, D(p)->openingAnim))
		setAnim(&p->anim, D(p)->openingAnim);
	if (isParty(p) && p->isPartyForm)
		setAnim(&p->anim, "PartypizzaOpen");
}

static bool isOpeningFinished(const Pickup* p)
{
	int open = animFind(p->anim.set, D(p)->openingAnim);
	bool base = open < 0 || (p->anim.anim == open && p->anim.finished);
	if (base)
		return true;
	if (isParty(p)) {
		int po = animFind(p->anim.set, "PartypizzaOpen");
		return po >= 0 && p->anim.anim == po && p->anim.finished;
	}
	return false;
}

static void finishOpening(Pickup* p)
{
	p->isOpened = true;
	p->isOpening = false;
	if (animValid(p, D(p)->openedIdleAnim))
		setAnim(&p->anim, D(p)->openedIdleAnim);
	if (animValid(p, D(p)->openingSteamAnim)) {
		setAnim(&p->steam, D(p)->openingSteamAnim);
		p->steam.visible = true;
		p->steamActive = true;
	}
	if (isParty(p) && p->isPartyForm) {
		setAnim(&p->anim, "PartypizzaLoop");
		setAnim(&p->steam, "PartypizzaStartSteam");
	}
}

// ---- States ----

// RigidBody.HasCollidedWithPlayfieldOnZ
static bool collidedOnZ(const Pickup* p)
{
	Vec3 corr = p->col.correction;
	return corr.z != 0 && (((corr.z > 0) != (p->maxSpeed.z < 0)) ? p->speed.z != p->obj.pos.z - p->previousPos.z : true);
}

static void pickupStateIdle(Pickup* p, int step, float dt)
{
	Scene* s = p->scene;
	switch (step) {
	case STEP_TICK: {
		p->flashIdleTimer += dt;
		if (collidedOnZ(p) && p->disablePickupUntilLanding) { // (thrown: landed, it can be picked up)
			p->pickupDisabled = false;
			p->disablePickupUntilLanding = false;
		}
		if (p->pickupDisabled)
			break;
		if (p->shakeTimer > 0) {
			p->shakeTimer -= dt;
			float k = (float)(0.0 + (3.0 - 0.0) * (double)(p->shakeTimer / SHAKE_DURATION));
			float a = (float)sin((double)(p->shakeTimer * SHAKE_SPEED)) * k;
			float cx = (float)cos((double)p->shakeDirection), sy = (float)sin((double)p->shakeDirection);
			if (fabsf(cx) < 1e-07f)
				cx = 0;
			if (fabsf(sy) < 1e-07f)
				sy = 0;
			p->animOffset = (Vec3){ cx * a, sy * a, p->animOffset.z };
			if (p->shakeTimer <= 0) {
				p->shakeTimer = 0;
				p->animOffset = (Vec3){ 0, 0, p->animOffset.z };
			}
		}
		bool clear = true;
		for (int i = 0; i < s->playerCount; i++) {
			Player* pl = s->players[i];
			const Character* c = &pl->c;
			float px = c->obj.pos.x, py = c->obj.pos.y - c->obj.pos.z;
			Rect a = { c->box.x + (int)px, c->box.y + (int)py, c->box.w, c->box.h };
			float ya = c->obj.pos.y;
			Range da = rangeOffset(gSettings.playerPickupCollectionDepth, ya);
			Rect zone = pickupZone(p);
			Rect b = { zone.x + (int)p->obj.pos.x, zone.y + (int)(p->obj.pos.y - p->obj.pos.z), zone.w, zone.h };
			float yb = p->obj.pos.y;
			Range db = rangeOffset(pickupDepth(p), yb);
			// ParisMath.IntersectHitboxes
			bool hit = false;
			if (a.x < b.x + b.w && b.x < a.x + a.w) {
				float na = ya - (float)a.y, nb = yb - (float)b.y;
				hit = na > nb - (float)b.h && nb > na - (float)a.h && rangeIntersects(da, db);
			}
			if (!hit)
				continue;
			clear = false;
			if (canPickup(p, pl)) {
				p->targetPlayer = pl;
				changeState(p, PICKUP_COLLECTED);
				return;
			}
			if (!p->shook) {
				float vx = c->speed.x, vy = c->speed.y;
				if (vx != 0 || vy != 0) {
					const float pi = 3.14159265358979323846f;
					float ang = (float)atan2((double)vy, (double)vx); // Vector2.Angle
					if (fabsf(ang - pi * 2.0f) < 1.401298e-45f)
						ang = 0;
					if (ang < 0)
						ang = pi * 2.0f + ang;
					float sign = !(sceneRandomDouble(s, "Pickup.StateIdle") < 0.5) ? 1.0f : -1.0f;
					p->shakeDirection = ang + sign * ((float)sceneRandomDouble(s, "Pickup.StateIdle") * pi / 4.0f + pi / 2.0f);
				} else {
					p->shakeDirection = (float)sceneRandomDouble(s, "Pickup.StateIdle") * 3.14159265358979323846f * 2.0f;
				}
				p->shakeTimer = SHAKE_DURATION;
				p->shook = true;
			} else if (c->speed.x != 0 || c->speed.y != 0) {
				clear = true;
			}
		}
		if (clear && p->shakeTimer <= 0)
			p->shook = false;
		break;
	}
	case STEP_DESTRUCTOR:
		p->flashIdleTimer = 0;
		p->animOffset = (Vec3){ 0, 0, 0 };
		break;
	}
}

// BoxPickup.StateIdle (after Pickup's)
static void boxStateIdle(Pickup* p, int step, float dt)
{
	Scene* s = p->scene;
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (animValid(p, D(p)->unopenedIdleAnim))
			setAnim(&p->anim, D(p)->unopenedIdleAnim);
		p->steam.visible = false;
		p->isOpening = p->isOpened = false;
		p->timeOpened = 0;
		break;
	case STEP_TICK:
		if (p->isOpened) {
			p->timeOpened += dt;
			if (p->steamActive) {
				if (p->steam.anim == animFind(p->steam.set, D(p)->openingSteamAnim) && animValid(p, D(p)->openedIdleSteamAnim) &&
				    p->steam.finished)
					setAnim(&p->steam, D(p)->openedIdleSteamAnim);
				if (p->timeOpened >= STEAM_VISIBLE_DURATION + STEAM_BLINK_DURATION) {
					p->steam.visible = false;
					p->steamActive = false;
				} else if (p->timeOpened >= STEAM_VISIBLE_DURATION) {
					p->steam.visible = fmodf(p->timeOpened - STEAM_VISIBLE_DURATION, 0.1f) >= STEAM_BLINK_INTERVAL;
				}
			}
		} else if (p->isOpening) {
			if (isOpeningFinished(p))
				finishOpening(p);
		} else {
			float r = D(p)->openBoxDetectionRadius;
			for (int i = 0; i < s->playerCount; i++) {
				const Character* c = &s->players[i]->c;
				float dx = c->obj.pos.x - p->obj.pos.x, dy = c->obj.pos.y - p->obj.pos.y, dz = c->obj.pos.z - p->obj.pos.z;
				if (c->obj.active && !charIsDead(c) && dx * dx + dy * dy + dz * dz <= r * r)
					startOpening(p); // (the body never moves: MaxSpeed.Z is 0)
			}
		}
		break;
	case STEP_DESTRUCTOR:
		p->steam.visible = false;
		break;
	}
}

// CrystalShardPickup.StateIdle (after Pickup's): it jumps up, bounces a couple of times, then settles; once it has
// been on screen and isn't anymore, it's gone
static void crystalStateIdle(Pickup* p, int step)
{
	switch (step) {
	case STEP_CONSTRUCTOR: {
		bool low = gSurvival && gSurvival->info->modifierLowGravity; // (GameInfo.IsLowGravity)
		float accel = low ? gSurvival->data->lowGravityAcceleration : gSettings.gravityAcceleration;
		float maxSpeed = low ? gSurvival->data->lowGravityMaxSpeed : gSettings.gravityMaxSpeed;
		p->speed = (Vec3){ 0, 0, D(p)->initialUpwardSpeed };
		p->maxSpeed = (Vec3){ 0, 0, maxSpeed };
		p->accel = (Vec3){ 0, 0, accel };
		fxSpawn(p->scene, D(p)->pickupFXPath, p->obj.pos);
		scenePlaySound(p->scene, D(p)->spawnSound);
		p->animOffset = (Vec3){ 0, -8, 0 };
		break;
	}
	case STEP_TICK:
		if (p->wasVisibleOnScreen && !p->obj.visibleOnScreen) {
			despawn(p); // (Active = false)
			break;
		}
		if (collidedOnZ(p)) {
			if ((float)p->bounceCount < D(p)->bounceCountMax) {
				p->bounceCount++;
				p->speed.z = D(p)->initialUpwardSpeed * (1.0f / (float)(p->bounceCount + 1));
			} else {
				p->accel = (Vec3){ 0, 0, gSettings.gravityAcceleration * 0.05f };
				p->maxSpeed = (Vec3){ 0, 0, gSettings.gravityMaxSpeed * 0.01f };
				p->speed.z = D(p)->initialUpwardSpeed * (1.0f / (float)(p->bounceCount + 1)) * 0.2f;
			}
		}
		p->wasVisibleOnScreen = p->obj.visibleOnScreen;
		p->animOffset = (Vec3){ 0, -8, 0 };
		break;
	}
}

// FlyingPizza.StateIdle (after Pickup's): once it has been on screen and isn't anymore, it's gone
static void flyingStateIdle(Pickup* p, int step)
{
	switch (step) {
	case STEP_CONSTRUCTOR:
		setAnim(&p->anim, D(p)->unopenedIdleAnim);
		break;
	case STEP_TICK:
		if (p->wasVisibleOnScreen && !p->obj.visibleOnScreen)
			despawn(p);
		else
			p->wasVisibleOnScreen = p->obj.visibleOnScreen;
		break;
	}
}

// PartyPizza.StateIdle (after BoxPickup's)
static void partyStateIdle(Pickup* p, int step, float dt)
{
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->previousPlayerCount = sceneSessionPlayers(p->scene); // (PlayerManager's players)
		p->isPartyForm = sceneSessionPlayers(p->scene) > 1;
		if (p->isPartyForm)
			setAnim(&p->anim, "PartypizzaIdle");
		break;
	case STEP_TICK:
		if (p->isOpened && p->steamActive && p->steam.anim == animFind(p->steam.set, "PartypizzaStartSteam") && p->steam.finished)
			setAnim(&p->steam, "PartypizzaLoopSteam");
		break;
	}
}

static void stateCollected(Pickup* p, int step, float dt)
{
	switch (step) {
	case STEP_CONSTRUCTOR:
		p->localTimer = 0;
		scenePlaySound(p->scene, D(p)->pickupSound);
		if (p->targetPlayer) {
			// CharacterCommonInfo.PlayPickupVO
			const LvlPlayerFields* pf = p->targetPlayer->pf;
			const char* vo[] = { "", pf->infoPizzaPickupSound, pf->infoNinjaPowerPizzaPickupSound,
			                     pf->infoSuperPizzaPickupSound, pf->infoSushiPickupSound };
			if (D(p)->pickupVO > 0 && D(p)->pickupVO < 5)
				scenePlaySound(p->scene, vo[D(p)->pickupVO]);
		}
		break;
	case STEP_TICK:
		if (p->localTimer < FLASH_COLLECT_DURATION) {
			p->localTimer += dt;
			if (p->localTimer >= FLASH_COLLECT_DURATION)
				completePickup(p, true); // (message 111 to itself)
		}
		break;
	}
}

// CameoPickup.StateCollected: its pickup animation, the voice-over, collected at once (not killed: it stays, turning to
// face a player nearby, its celebration message showing)
static void cameoStateCollected(Pickup* p, int step, float dt)
{
	switch (step) {
	case STEP_CONSTRUCTOR:
		setAnim(&p->anim, D(p)->storyPickupAnim);
		p->postPickupStarted = false;
		p->postPickupTimer = 0;
		p->localTimer = -0.5f;
		stateCollected(p, step, dt); // (Pickup's: _localTimer 0 again)
		scenePlaySound(p->scene, D(p)->voiceOverOnPickup);
		completePickup(p, true);
		break;
	case STEP_TICK:
		p->localTimer += dt;
		if (p->postPickupStarted) {
			// (the first player active, not KO (IsDead), within 128 px: faced when more than 32 px away along X)
			int count = 0;
			float zx = 0;
			for (int i = 0; i < p->scene->playerCount; i++) {
				const Character* c = &p->scene->players[i]->c;
				float dx = c->obj.pos.x - p->obj.pos.x, dy = c->obj.pos.y - p->obj.pos.y;
				if (c->obj.active && !charIsDead(c) && sqrtf(dx * dx + dy * dy) < 128.0f) {
					zx += c->obj.pos.x;
					count++;
					break;
				}
			}
			zx /= (float)count;
			if (zx - p->obj.pos.x < -32.0f || zx - p->obj.pos.x > 32.0f)
				p->obj.flipped = zx < p->obj.pos.x;
		} else {
			int pick = animFind(p->anim.set, D(p)->storyPickupAnim);
			if (pick < 0 || (p->anim.anim == pick && p->anim.finished)) {
				p->postPickupStarted = true;
				int post = animFind(p->anim.set, D(p)->storyPostPickupAnim);
				if (post >= 0 && p->anim.anim != post)
					animatorSetAnim(&p->anim, post);
			}
		}
		break;
	}
}

// SideMissionCollectible.StateCollected: over the player that took it, its pickup animation, then the post-pickup
// one for PostPickupDuration (blinking out at the end), then collected (and gone: KillOnPickup)
static void collectibleStateCollected(Pickup* p, int step, float dt)
{
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (D(p)->storyPickupAnim[0])
			setAnim(&p->anim, D(p)->storyPickupAnim);
		p->postPickupStarted = false;
		p->postPickupTimer = 0;
		p->localTimer = -0.5f;
		stateCollected(p, step, dt); // (Pickup's: _localTimer 0 again)
		if (p->targetPlayer)
			scenePlaySound(p->scene, D(p)->voiceOverOnPickup);
		p->foreground = true; // (OverrideRenderPriority.ID = "Foreground": over the scenery in front of the player)
		break;
	case STEP_TICK:
		if (p->postPickupStarted) {
			p->localTimer += dt;
			float dur = D(p)->postPickupDuration;
			if (p->postPickupTimer - (dur - 0.15f) > 0)
				p->visible = fmod((double)p->postPickupTimer, 0.03999999910593033) < 0.019999999552965164;
			if (p->postPickupTimer <= dur) {
				p->postPickupTimer += dt;
				if (p->postPickupTimer > dur) {
					completePickup(p, true);
					break;
				}
			}
		} else {
			int pick = D(p)->storyPickupAnim[0] ? animFind(p->anim.set, D(p)->storyPickupAnim) : -1;
			if (pick < 0 || (p->anim.anim == pick && p->anim.finished)) {
				p->postPickupStarted = true;
				int post = D(p)->storyPostPickupAnim[0] ? animFind(p->anim.set, D(p)->storyPostPickupAnim) : -1;
				if (post >= 0)
					animatorSetAnim(&p->anim, post);
			}
		}
		if (p->targetPlayer) { // (CELEBRATION_Y_RENDER_OFFSET: 72 px over the player)
			p->obj.pos = p->targetPlayer->c.obj.pos;
			p->obj.pos.z += 72.0f;
			sceneInvalidate(p->scene, &p->obj);
		}
		break;
	case STEP_DESTRUCTOR:
		p->foreground = false; // (OverrideRenderPriority.Clear)
		break;
	}
}

bool pickupCelebration(const Pickup* p, float camX, float camY, float textW, float textH, const char** text,
                       float* alpha, float* x, float* y)
{
	if ((!isCameo(p) && !isCollectible(p)) || p->state != PICKUP_COLLECTED || !p->obj.active || !D(p)->celebrationMessage[0])
		return false;
	// (in over 0.3 s, out over 0.3 s after 4 s, cubed)
	float lo = p->localTimer / 0.3f, hi = (p->localTimer - 4.0f) / 0.3f;
	float num = (lo < 0 ? 0 : lo > 1 ? 1 : lo) - (hi < 0 ? 0 : hi > 1 ? 1 : hi);
	num = num * num * num;
	// (the animation's first frame's rect top, where the object is drawn: 4 px over it, sliding 8 px in)
	int anim = p->anim.anim < 0 ? 0 : p->anim.anim;
	const TanmFrame* f = &p->anim.set->frames[p->anim.set->anims[anim].firstFrame];
	float top = (float)f->rectY + (p->obj.pos.y - p->obj.pos.z);
	float px = floorf(p->obj.pos.x), py = floorf(top - 4.0f + 8.0f * (1.0f - num));
	// (Vector2.Clamp: within the camera's frame, 8 px in)
	float minX = textW / 2 + 8 + camX, minY = textH + 8 + camY, maxX = 480.0f + textW / 2 + 8 + camX,
	      maxY = 270.0f - 8 + camY;
	*x = px < minX ? minX : px > maxX ? maxX : px;
	*y = py < minY ? minY : py > maxY ? maxY : py;
	*text = D(p)->celebrationMessage;
	*alpha = num;
	return true;
}

static void runState(Pickup* p, uint8_t st, int step, float dt)
{
	switch (st) {
	case PICKUP_IDLE:
		pickupStateIdle(p, step, dt);
		// CameoPickup.StateIdle (after Pickup's): once it can be picked up, the local player's at once
		if (isCameo(p) && step == STEP_TICK && !p->pickupDisabled) {
			if (!p->targetPlayer && p->scene->playerCount > 0)
				p->targetPlayer = p->scene->players[0];
			if (p->targetPlayer)
				changeState(p, PICKUP_COLLECTED);
		}
		if (isBox(p))
			boxStateIdle(p, step, dt);
		if (isParty(p))
			partyStateIdle(p, step, dt);
		if (isFlying(p))
			flyingStateIdle(p, step);
		if (isCrystal(p))
			crystalStateIdle(p, step);
		break;
	case PICKUP_COLLECTED:
		if (isCameo(p))
			cameoStateCollected(p, step, dt);
		else if (isCollectible(p))
			collectibleStateCollected(p, step, dt);
		else
			stateCollected(p, step, dt);
		if (isCrystal(p) && (step == STEP_CONSTRUCTOR || step == STEP_TICK))
			p->animOffset = (Vec3){ 0, -8, 0 };
		break;
	case PARTY_WAIT_FOR_GAME_LOAD:
		if (step == STEP_CONSTRUCTOR) {
			p->visible = false;
			p->steam.visible = false;
		} else if (step == STEP_TICK) { // (PlayerManager is synched, with its players)
			p->previousPlayerCount = sceneSessionPlayers(p->scene);
			p->isPartyForm = sceneSessionPlayers(p->scene) > 1;
			changeState(p, PICKUP_IDLE);
		} else if (step == STEP_DESTRUCTOR) {
			p->visible = true;
		}
		break;
	default:
		break;
	}
}

bool pickupShouldRenderFlash(const Pickup* p)
{
	if (p->state == PICKUP_COLLECTED)
		return D(p)->canFlashDuringCollect;
	if (!D(p)->canFlashDuringIdle)
		return false;
	float n = fmodf(p->flashIdleTimer, FLASH_IDLE_DELAY);
	if (!(0 <= n) || !(n < FLASH_IDLE_DURATION))
		return FLASH_IDLE_REPEAT_DELAY <= n && n < FLASH_IDLE_REPEAT_DELAY + FLASH_IDLE_DURATION;
	return true;
}

// ---- Object ----

static void pickupReset(SceneObject* o, Scene* s)
{
	Pickup* p = (Pickup*)o;
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = o->initialPos;
	animatorReset(&p->anim);
	p->visible = D(p)->visible;
	p->foreground = false;
	p->animOffset = (Vec3){ 0, 0, 0 };
	p->isPartyForm = true; // (PartyPizza, before the rest)
	// Pickup.Reset
	p->pickupDisabled = false;
	p->isAnonymous = false;
	p->flashIdleTimer = 0;
	p->shook = false;
	p->shakeTimer = p->shakeDirection = 0;
	p->targetPlayer = NULL;
	p->hasApplied = false;
	p->state = PICKUP_IDLE;
	// (Actor2d.Reset: its body enabled and still; Pickup.Reset: gravity if it uses it)
	p->bodyEnabled = true;
	p->speed = (Vec3){ 0, 0, 0 };
	p->accel = (Vec3){ 0, 0, D(p)->useGravity ? gSettings.gravityAcceleration : 0.0f };
	p->maxSpeed = (Vec3){ 0, 0, D(p)->useGravity ? gSettings.gravityMaxSpeed : 0.0f };
	p->col = (CollisionResult){ 0 };
	p->previousPos = o->pos;
	p->disablePickupUntilLanding = false;
	setState(p, PICKUP_IDLE);
	if (isBox(p)) {
		// BoxPickup.Reset
		animatorReset(&p->steam);
		animatorStop(&p->steam);
		if (animValid(p, D(p)->unopenedIdleAnim))
			setAnim(&p->anim, D(p)->unopenedIdleAnim);
		p->isOpening = p->isOpened = false;
		p->timeOpened = 0;
	}
	if (isParty(p))
		setState(p, PARTY_WAIT_FOR_GAME_LOAD);
	p->passiveSpeed = (Vec3){ 0, 0, 0 };
	if (isFlying(p)) { // FlyingPizza.Reset
		setAnim(&p->anim, D(p)->unopenedIdleAnim);
		p->wasVisibleOnScreen = false;
	}
	if (isCrystal(p)) { // CrystalShardPickup.Reset (its palette the dimension's: drawing)
		p->reward = 1;
		p->crystalPalette = gSurvival ? survivalCrystalPalette(gSurvival->info) : p->data->shaderPaletteIndex;
		if (gSurvival) {
			int lv = gSurvival->info->level - 1; // (SurvivalCrystalShardDropAmount: 1 at every level)
			(void)lv;
		}
		setAnim(&p->anim, "ShardPickup");
		p->wasVisibleOnScreen = false;
		p->bounceCount = 0;
	}
	// CameoPickup.Reset and SideMissionCollectible.Reset: their idle animation; gone in an arcade game, and in story
	// mode once found (the save's)
	if (isCameo(p) || isCollectible(p)) {
		if (isCameo(p) || D(p)->storyIdleAnim[0])
			setAnim(&p->anim, D(p)->storyIdleAnim);
		p->postPickupStarted = false;
		p->postPickupTimer = 0;
		if (!s->story || (gPickupStoryFound && gPickupStoryFound(D(p)->kind, D(p)->storyId))) {
			o->active = false;
			sceneInvalidate(s, o);
		}
	}
}

static void pickupPreTick(SceneObject* o, Scene* s)
{
	(void)s;
	((Pickup*)o)->stateChanged = false;
}

static void pickupTick(SceneObject* o, Scene* s, float dt)
{
	(void)s;
	Pickup* p = (Pickup*)o;
	runState(p, p->state, STEP_TICK, dt);
	animatorTick(&p->anim, dt);
	if (isBox(p) && p->steam.visible)
		animatorTick(&p->steam, dt);
}

static void pickupVisibility(SceneObject* o, Scene* s)
{
	Pickup* p = (Pickup*)o;
	const TanmFrame* f = &p->anim.set->frames[animatorFrame(&p->anim)];
	float ax = o->pos.x + p->animOffset.x, ay = (o->pos.y + p->animOffset.y) - (o->pos.z + p->animOffset.z);
	int x = f->rectX, w = f->rectW;
	if (o->flipped && w > 0)
		x = -w - x;
	Rect r = { x + (int)ax, f->rectY + (int)ay, w, f->rectH };
	Rect z = sceneScreenZone(s);
	o->visibleOnScreen = rectIntersects(r, z);
	// CrystalShardPickup.OnMovedOutsideScene (GameObjectLayer: an active one that moved, off the stage or down a pit):
	// it's gone. (Not on the frame it spawns: JustSpawned only recomputes visibility.)
	bool dirty = !p->hasDirtyRef || o->pos.x != p->dirtyRef.x || o->pos.y != p->dirtyRef.y || o->pos.z != p->dirtyRef.z;
	p->dirtyRef = o->pos;
	p->hasDirtyRef = true;
	if (!isCrystal(p) || !o->active || !dirty || s->justSpawning)
		return;
	int lw = s->map->width * s->map->tileSize, lh = s->map->height * s->map->tileSize;
	bool outside = r.w > 0 && r.h > 0 && !rectIntersects(r, (Rect){ 0, 0, lw, lh });
	if (outside || o->pos.z <= -128)
		despawn(p);
}

// Pickup.LoseFocus: one on its way to a player is theirs now
static void pickupLoseFocus(SceneObject* o, Scene* s)
{
	(void)s;
	Pickup* p = (Pickup*)o;
	if (o->active && p->targetPlayer)
		completePickup(p, true);
}

static const ObjectVT pickupVT = {
	.loseFocus = pickupLoseFocus,
	.reset = pickupReset,
	.preTick = pickupPreTick,
	.tick = pickupTick,
	.updateVisibility = pickupVisibility,
};

void pickupMove(Pickup* p, float dt)
{
	bool displaced = p->bodyEnabled && (p->speed.x != 0 || p->speed.y != 0 || p->speed.z != 0 || p->accel.x != 0 ||
	                                    p->accel.y != 0 || p->accel.z != 0 || p->maxSpeed.x != 0 || p->maxSpeed.y != 0 ||
	                                    p->maxSpeed.z != 0);
	if (displaced) {
		// RigidBody.Tick and the playfield passes (CollideWithTiles PLAYER | WALL; no camera, no other bodies)
		p->previousPos = p->obj.pos;
		Vec3 moved = p->obj.pos;
		p->speed.x = charUpdateSpeed(dt, p->speed.x, p->accel.x, p->accel.x, p->maxSpeed.x);
		p->speed.y = charUpdateSpeed(dt, p->speed.y, p->accel.y, p->accel.y, p->maxSpeed.y);
		p->speed.z = charUpdateSpeed(dt, p->speed.z, p->accel.z, p->accel.z, p->maxSpeed.z);
		moved.x += p->speed.x * dt;
		moved.y += p->speed.y * dt;
		moved.z += p->speed.z * dt;
		moved.x += p->passiveSpeed.x * dt;
		moved.y += p->passiveSpeed.y * dt;
		moved.z += p->passiveSpeed.z * dt;
		p->passiveSpeed = (Vec3){ 0, 0, 0 };
		BodyBox box = { D(p)->collisionBox.x, D(p)->collisionBox.y, D(p)->collisionBox.w, D(p)->collisionBox.h };
		p->col = (CollisionResult){ 0 };
		// (CrystalShardPickup.Reset adds CAMERA: held within the camera's screen zone first)
		const StageCamera* cam = p->scene->camera;
		if (isCrystal(p) && cam) {
			CameraBounds cb = { .x = (int)cam->x, .y = (int)cam->y, .w = CAMERA_FRAME_W, .h = CAMERA_FRAME_H };
#ifdef SURVIVAL_DEBUG
			if (getenv("SCNSHARDCAM")) {
				extern int gSurvivalDebugFrame;
				if (gSurvivalDebugFrame == atoi(getenv("SCNSHARDCAM")))
					printf("  f%d shardcam %s pos (%.9g %.9g %.9g) moved (%.9g %.9g %.9g) floor %.9g cam (%d %d) box (%d %d %d %d)\n",
					       gSurvivalDebugFrame, p->obj.name, (double)p->obj.pos.x, (double)p->obj.pos.y, (double)p->obj.pos.z,
					       (double)moved.x, (double)moved.y, (double)moved.z, (double)p->floorHeight, cb.x, cb.y, box.x, box.y, box.w, box.h);
			}
#endif
			// (RigidBody.DoCameraCollision: the body's moved position, the owner's still where it was: its Z the offset)
			moved = physicsCameraCollision(box, moved, p->floorHeight, p->obj.pos.z, &cb, &p->col);
		}
		physicsSetBodySpeed(p->speed);
		Vec3 pos = physicsCollideEx(p->scene->map, box, p->obj.pos, moved, true, true, &p->col);
		// (TestBodyCollisions between the two playfield passes: its body (mask ALL) out of the static PLAYFIELD bodies,
		// from where it was before the tick)
		pos = charBodyStaticCollisions(p->scene, box, 0xFFFF, p->obj.pos, pos, &p->col);
		p->obj.pos = physicsCollideEx(p->scene->map, box, pos, pos, true, true, &p->col);
		physicsSetBodySpeed((Vec3){ 0, 0, 0 });
#ifdef SURVIVAL_DEBUG
		if (isCrystal(p) && getenv("SCNSHARDCAM")) {
			extern int gSurvivalDebugFrame;
			if (gSurvivalDebugFrame == atoi(getenv("SCNSHARDCAM")))
				printf("  f%d shardcol %s pos1 (%.9g %.9g %.9g) final (%.9g %.9g %.9g) corr (%.9g %.9g %.9g) map %dx%d tile %d\n",
				       gSurvivalDebugFrame, p->obj.name, (double)pos.x, (double)pos.y, (double)pos.z, (double)p->obj.pos.x,
				       (double)p->obj.pos.y, (double)p->obj.pos.z, (double)p->col.correction.x, (double)p->col.correction.y,
				       (double)p->col.correction.z, p->scene->map->width, p->scene->map->height, p->scene->map->tileSize);
		}
#endif
		p->floorHeight = physicsBodyFloorHeight(p->scene->map, box, p->obj.pos);
		if (p->col.hasPassiveSpeed)
			p->passiveSpeed = p->col.passiveSpeed;
		sceneInvalidate(p->scene, &p->obj);
		// Pickup.PostTick: landed, it stops falling
		if (p->col.correction.z < 0 && p->speed.z < 0)
			p->speed.z = 0;
		return;
	}
	if (p->passiveSpeed.x != 0 || p->passiveSpeed.y != 0 || p->passiveSpeed.z != 0) {
		p->obj.pos.x += p->passiveSpeed.x * dt;
		p->obj.pos.y += p->passiveSpeed.y * dt;
		p->obj.pos.z += p->passiveSpeed.z * dt;
		p->passiveSpeed = (Vec3){ 0, 0, 0 };
		sceneInvalidate(p->scene, &p->obj);
	}
}

void pickupHold(Pickup* p)
{
	p->bodyEnabled = false;
	changeState(p, PICKUP_HELD_BY_NPC);
}

void pickupThrow(Pickup* p, Vec3 accel, Vec3 speed, Vec3 maxSpeed)
{
	p->bodyEnabled = true;
	p->accel = accel;
	p->speed = speed;
	p->maxSpeed = maxSpeed;
	p->pickupDisabled = true;
	p->disablePickupUntilLanding = true;
	changeState(p, PICKUP_IDLE);
}

void pickupInit(Pickup* p, const LvlPickup* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(p, 0, sizeof(*p));
	p->data = data;
	p->scene = s;
	p->obj.vt = &pickupVT;
	p->obj.kind = OBJ_PICKUP;
	p->obj.name = obj->name;
	p->obj.startActive = p->obj.active = obj->startActive;
	p->obj.initialPos = p->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	animatorInit(&p->anim, set);
	animatorInit(&p->steam, set);
	p->anim.audible = &p->obj.animAudible;
	p->steam.audible = NULL; // (never told its audibility: always audible)
	p->steam.visible = false;
	if (obj->flags & LVL_OBJ_POOLED) { // (a frog coaster's drops, a minigame's prize)
		p->obj.pooled = p->obj.disposed = true;
		p->obj.active = false;
	} else {
		sceneAdd(s, &p->obj);
	}
}

bool pickupIsCrystalShard(const Pickup* p) { return isCrystal(p); }

void pickupForcePickup(Pickup* p, Scene* s)
{
	(void)s;
	p->targetPlayer = NULL;
	p->isAnonymous = true;
	changeState(p, PICKUP_COLLECTED);
}

void pickupDespawn(Pickup* p, Scene* s)
{
	(void)s;
	despawn(p);
}
