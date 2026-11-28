#include "statichazard.h"

#include <math.h>
#include <string.h>

#include "character.h"
#include "player.h"
#include "projectile.h"

static bool hasAnim(const StaticHazard* h, const char* name) { return name[0] && animFind(h->anim.set, name) >= 0; }

static void runState(StaticHazard* h, uint8_t st, int step, float dt);

static void changeState(StaticHazard* h, uint8_t st)
{
	runState(h, h->state, STEP_DESTRUCTOR, 0);
	h->state = st;
	h->stateChanged = true;
	runState(h, st, STEP_CONSTRUCTOR, 0);
}

// The overlay's animation for a state: replayed if it's on it already, else switched to; none stops it
static void overlayPlay(StaticHazard* h, const char* name)
{
	int i = name[0] ? animFind(h->overlay.set, name) : -1;
	if (i < 0) {
		animatorStop(&h->overlay);
		return;
	}
	if (h->overlay.anim == i)
		animatorReplay(&h->overlay);
	else
		animatorSetAnim(&h->overlay, i);
	h->overlay.visible = true;
	h->overlay.paused = false;
}

// GameObject2d.IsVisibleOnScreen for a character, and its body at its position (RigidBody.GetCollisionAtWorldPos)
static bool rectsIntersect(Rect a, Rect b) { return b.x < a.x + a.w && a.x < b.x + b.w && b.y < a.y + a.h && a.y < b.y + b.h; }

static bool isTargetable(const StaticHazard* h, const Character* c)
{
	if (!c || !c->obj.active || !c->obj.visibleOnScreen || charIsDead(c))
		return false;
	Rect body = { (int)c->obj.pos.x + c->box.x, (int)c->obj.pos.y + c->box.y, c->box.w, c->box.h };
	const Rect* z = &h->data->targetZone;
	Rect zone = { z->x + (int)h->obj.pos.x, z->y + (int)h->obj.pos.y, z->w, z->h }; // (Rectangle.OffsetExt(Vector3))
	return rectsIntersect(body, zone);
}

// Thrower.TryAttack: a target in its zone (the nearest, or one at random)
static bool tryAttack(StaticHazard* h)
{
	if (!h->data->isThrower)
		return true;
	Scene* s = h->scene;
	h->target = NULL;
	static Character* list[SCENE_MAX_OBJECTS]; // (static: off the stack)
	int n = 0;
	int types = h->data->attackTargets;
	if (types == ATTACK_TARGET_PLAYERS_AND_ENEMIES || types == ATTACK_TARGET_PLAYERS)
		for (int i = 0; i < s->playerCount; i++)
			list[n++] = &s->players[i]->c;
	if (types == ATTACK_TARGET_PLAYERS_AND_ENEMIES || types == ATTACK_TARGET_ENEMIES)
		for (int i = 0; i < s->objectCount && n < SCENE_MAX_OBJECTS; i++)
			if (sceneKindAt(s, i) == OBJ_ENEMY)
				list[n++] = (Character*)s->objects[i];
	int k = 0;
	for (int i = 0; i < n; i++)
		if (isTargetable(h, list[i]))
			list[k++] = list[i];
	n = k;
	if (n <= 0)
		return false;
	if (h->data->targetSelection == 0) { // Random
		h->target = list[sceneRandomInt(s, "Thrower.TryAttack", 0, n - 1)];
	} else { // Nearest
		float best = 3.4028235e38f;
		for (int i = 0; i < n; i++) {
			Vec3 a = list[i]->obj.pos, b = h->obj.pos;
			float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
			float d = dx * dx + dy * dy + dz * dz;
			if (d < best) {
				best = d;
				h->target = list[i];
			}
		}
	}
	return h->target != NULL;
}

// Thrower.GetProjectileSpawnPosition: its first anchor (where it is now)
static Vec3 spawnPosition(const StaticHazard* h)
{
	const Vec3 p = h->obj.pos;
	float vx = p.x, vy = p.y - p.z; // (no anchor: the animator's position)
	const TanmFrame* f = &h->anim.set->frames[animatorFrame(&h->anim)];
	if (f->anchorCount > 0) {
		const TanmAnchor* an = &h->anim.set->anchors[f->anchorFirst];
		vx += h->obj.flipped ? -(float)an->x : (float)an->x;
		vy += (float)an->y;
	}
	vy += p.z;
	return (Vec3){ vx, p.y, p.z - (vy - p.y) };
}

// Thrower.ShootProjectileAttack: at its target, its speed set to land on them
static void throwAtTarget(StaticHazard* h)
{
	if (!h->target || !h->attack)
		return;
	Scene* s = h->scene;
	Vec3 sp = spawnPosition(h);
	float dx = h->target->obj.pos.x - sp.x, dy = h->target->obj.pos.y - sp.y;
	if (dx != 0 || dy != 0) { // (NormalizedOrZero)
		float k = 1.0f / (float)sqrt((double)(dx * dx + dy * dy));
		dx *= k;
		dy *= k;
	}
	Projectile* pr = projectileSpawn(s, &h->obj, h->attack, sp, (Vec3){ dx, dy, 1.0f });
	if (!pr)
		return;
	Character* pc = &pr->c;
	int num = pc->box.h + 1;
	pc->obj.pos = (Vec3){ pc->obj.pos.x, pc->obj.pos.y + (float)num, pc->obj.pos.z + (float)num };
	sceneInvalidate(s, &pc->obj);
	if (h->data->adjustHorizontalSpeedToHitTarget) {
		float num2 = 2.0f * pc->speed.z / pc->accel.z;
		float ex = h->target->obj.pos.x - pc->obj.pos.x, ey = h->target->obj.pos.y - pc->obj.pos.y;
		float num3 = (float)sqrt((double)(ex * ex + ey * ey)) / num2;
		pc->speed = (Vec3){ num3 * dx, num3 * dy, pc->speed.z };
		pc->maxSpeed = (Vec3){ pc->speed.x, pc->speed.y, pc->maxSpeed.z };
	}
}

// FNA's Ray.Intersects(BoundingBox): the distance along the ray to the box (false: none)
static bool rayIntersectsBox(const float p[3], const float dir[3], const float mn[3], const float mx[3], float* out)
{
	bool hasMin = false, hasMax = false;
	float tMin = 0, tMax = 0;
	for (int k = 0; k < 3; k++) {
		if (dir[k] == 0) { // (MathHelper.WithinEpsilon)
			if (p[k] < mn[k] || p[k] > mx[k])
				return false;
			continue;
		}
		float a = (mn[k] - p[k]) / dir[k], b = (mx[k] - p[k]) / dir[k];
		if (a > b) {
			float t = a;
			a = b;
			b = t;
		}
		if ((hasMin && tMin > b) || (hasMax && a > tMax))
			return false;
		if (!hasMin || a > tMin) {
			tMin = a;
			hasMin = true;
		}
		if (!hasMax || b < tMax) {
			tMax = b;
			hasMax = true;
		}
	}
	if (hasMin && tMin < 0 && hasMax && tMax > 0) {
		*out = 0;
		return true;
	}
	if (hasMin && tMin < 0)
		return false;
	*out = tMin;
	return hasMin;
}

static bool laserDamaged(const StaticHazard* h, const Character* c)
{
	for (int i = 0; i < h->damagedCount; i++)
		if (h->damaged[i] == c)
			return true;
	return false;
}

static void laserRemoveDamaged(StaticHazard* h, const Character* c)
{
	for (int i = 0; i < h->damagedCount; i++)
		if (h->damaged[i] == c) {
			memmove(&h->damaged[i], &h->damaged[i + 1], (size_t)(h->damagedCount - i - 1) * sizeof(h->damaged[0]));
			h->damagedCount--;
			return;
		}
}

// Laser.StateAttack's tick: its beam (a ray from it at its angle) hurts each target it crosses (their first
// vulnerability box, widened by its radius) once, again only after they're out of their hurt
static void laserTick(StaticHazard* h)
{
	Scene* s = h->scene;
	const LvlStaticHazard* d = h->data;
	int types = d->attackTargets;
	float dir[3] = { (float)cos((double)d->beamAngle), (float)sin((double)d->beamAngle), 0 }; // (Vector2FromAngle)
	if (fabsf(dir[0]) < 1e-7f)
		dir[0] = 0;
	if (fabsf(dir[1]) < 1e-7f)
		dir[1] = 0;
	float p[3] = { h->obj.pos.x, h->obj.pos.y, h->obj.pos.z };
	for (int i = 0; i < s->objectCount; i++) {
		ObjectKind kind = sceneKindAt(s, i);
		if (kind != OBJ_PLAYER && kind != OBJ_ENEMY)
			continue;
		SceneObject* o = s->objects[i];
		if (!o->active)
			continue;
		bool player = kind == OBJ_PLAYER, enemy = kind == OBJ_ENEMY;
		if (!((player && (types == ATTACK_TARGET_PLAYERS || types == ATTACK_TARGET_PLAYERS_AND_ENEMIES)) ||
		      (enemy && (types == ATTACK_TARGET_ENEMIES || types == ATTACK_TARGET_PLAYERS_AND_ENEMIES))))
			continue;
		Character* c = (Character*)o;
		Rect r = charVulnBox(c, 0, false);
		r.x += (int)o->pos.x; // (OffsetExt(Position2D))
		r.y += (int)(o->pos.y - o->pos.z);
		Range depth = charVulnBoxDepth(c);
		float r_ = d->beamRadius;
		float mn[3] = { (float)r.x - r_, depth.min, o->pos.z - r_ };
		float mx[3] = { (float)(r.x + r.w) + r_, depth.max, (float)r.h + o->pos.z + r_ };
		float t;
		if (rayIntersectsBox(p, dir, mn, mx, &t)) {
			if (laserDamaged(h, c)) {
				if (!c->cvt->isInStateHurt(c))
					laserRemoveDamaged(h, c);
			} else {
				float x = h->obj.pos.x + t * dir[0];
				charApplyAttackDirect(c, s, (Vec3){ x, o->pos.y, o->pos.z }, &h->damage, -1);
				if (h->damagedCount < 8)
					h->damaged[h->damagedCount++] = c;
			}
		} else {
			laserRemoveDamaged(h, c);
		}
	}
}

static void runState(StaticHazard* h, uint8_t st, int step, float dt)
{
	const LvlStaticHazard* d = h->data;
	switch (st) {
	case STATIC_HAZARD_WAITING_FOR_TRIGGER:
		if (step == STEP_CONSTRUCTOR) {
			if (hasAnim(h, d->waitingAnimation))
				animatorPlay(&h->anim, d->waitingAnimation, false, 1);
			else if (hasAnim(h, d->idleAnimation))
				animatorPlay(&h->anim, d->idleAnimation, false, 1);
			else
				animatorStop(&h->anim);
			if (d->isLaser)
				h->anim.paused = true;
		}
		break;
	case STATIC_HAZARD_IDLE:
		if (step == STEP_CONSTRUCTOR) {
			if (d->idleAnimation[0]) {
				if (strcmp(animatorName(&h->anim), d->idleAnimation) != 0)
					animatorPlay(&h->anim, d->idleAnimation, false, 1);
			} else {
				animatorStop(&h->anim);
			}
			overlayPlay(h, d->overlayIdleAnimation);
			h->timer = d->attackDelay;
			if (d->isLaser)
				animatorReplay(&h->anim);
		} else if (step == STEP_TICK) {
			if (d->isLaser)
				h->anim.paused = !h->obj.visibleOnScreen; // (after StaticHazard's tick)
			if (!h->obj.visibleOnScreen)
				break;
			h->timer -= dt;
			if (h->timer <= 0 && tryAttack(h))
				changeState(h, hasAnim(h, d->preAttackAnimation) ? STATIC_HAZARD_PRE_ATTACK : STATIC_HAZARD_ATTACK);
		}
		break;
	case STATIC_HAZARD_PRE_ATTACK:
		if (step == STEP_CONSTRUCTOR) {
			animatorPlay(&h->anim, d->preAttackAnimation, false, 1);
			overlayPlay(h, d->overlayPreAttackAnimation);
		} else if (step == STEP_TICK && h->anim.finished) {
			changeState(h, STATIC_HAZARD_ATTACK);
		}
		break;
	case STATIC_HAZARD_ATTACK:
		if (step == STEP_CONSTRUCTOR) {
			if (d->attackAnimation[0])
				animatorPlay(&h->anim, d->attackAnimation, false, 1);
			if (d->overlayAttackAnimation[0] && animFind(h->overlay.set, d->overlayAttackAnimation) >= 0)
				overlayPlay(h, d->overlayAttackAnimation);
			if (h->damage.valid)
				damageInfoRefresh(&h->damage, false);
			h->timer = d->attackDuration;
			// Thrower.StateAttack (after StaticHazard's): it faces its target
			if (d->isThrower && h->target)
				h->obj.flipped = h->target->obj.pos.x < h->obj.pos.x; // (GetFlipToTarget)
		} else if (step == STEP_TICK) {
			if (d->isLaser)
				laserTick(h);
			bool done = false;
			if (d->attackDuration > 0) {
				h->timer -= dt;
				done = h->timer <= 0;
			} else {
				done = h->anim.finished;
			}
			if (h->obj.visibleOnScreen)
				scenePlaySound(h->scene, d->attackSoundLoop);
			if (done)
				changeState(h, hasAnim(h, d->postAttackAnimation) ? STATIC_HAZARD_POST_ATTACK : STATIC_HAZARD_IDLE);
		} else if (step == STEP_DESTRUCTOR) {
			h->damagedCount = 0; // (Laser's)
			h->overlay.visible = false;
		}
		break;
	case STATIC_HAZARD_POST_ATTACK:
		if (step == STEP_CONSTRUCTOR) {
			animatorPlay(&h->anim, d->postAttackAnimation, false, 1);
			overlayPlay(h, d->overlayPostAttackAnimation);
		} else if (step == STEP_TICK && h->anim.finished) {
			changeState(h, STATIC_HAZARD_IDLE);
		}
		break;
	}
}

// Thrower.AnimationMessageReceived: "Throw"
static void onEvent(void* ctx, const Animator* a, const char* event)
{
	(void)a;
	StaticHazard* h = ctx;
	if (h->data->isThrower && !strcmp(event, "Throw"))
		throwAtTarget(h);
}

static void shReset(SceneObject* o, Scene* s)
{
	(void)s;
	StaticHazard* h = (StaticHazard*)o;
	// AnimatedGameObject.Reset
	o->active = o->startActive;
	o->pos = o->initialPos;
	animatorReset(&h->anim);
	o->flipped = !h->data->faceRightOnStart;
	// StaticHazard.Reset
	if (h->data->alwaysHurt && h->attack) {
		h->damage = damageInfoGenerate(h->attack, &h->obj);
		h->damage.faceInstigatorOnHit = false;
	}
	animatorReset(&h->overlay);
	animatorStop(&h->overlay);
	h->target = NULL; // (Thrower.Reset, after: no difference)
	h->damagedCount = 0; // (Laser.Reset)
	h->state = STATIC_HAZARD_IDLE; // FSM.SetState
	runState(h, STATIC_HAZARD_IDLE, STEP_CONSTRUCTOR, 0);
}

static void shPreTick(SceneObject* o, Scene* s)
{
	(void)s;
	((StaticHazard*)o)->stateChanged = false;
}

static void shTick(SceneObject* o, Scene* s, float dt)
{
	(void)s;
	StaticHazard* h = (StaticHazard*)o;
	animatorTick(&h->overlay, dt);
	animatorTick(&h->anim, dt);
	runState(h, h->state, STEP_TICK, dt);
}

// GetVisibilityZone: its frame, with the overlay's (unflipped until drawn, at its position)
static void shVisibility(SceneObject* o, Scene* s)
{
	StaticHazard* h = (StaticHazard*)o;
	if (!h->anim.set || !s->camera)
		return;
	float ax = o->pos.x, ay = o->pos.y - o->pos.z;
	const TanmFrame* f = &h->anim.set->frames[animatorFrame(&h->anim)];
	Rect r = { f->rectX, f->rectY, f->rectW, f->rectH };
	if (r.w > 0) {
		if (o->flipped)
			r.x = -r.w - r.x;
		r.x += (int)ax;
		r.y += (int)ay;
	} else {
		r = (Rect){ (int)ax, (int)ay, 20, 20 };
	}
	if (h->overlay.visible) {
		const TanmFrame* g = &h->overlay.set->frames[animatorFrame(&h->overlay)];
		Rect q = { g->rectX, g->rectY, g->rectW, g->rectH };
		if (q.w > 0) {
			if (h->overlayFlipped)
				q.x = -q.w - q.x;
			q.x += (int)ax;
			q.y += (int)ay;
			int x0 = r.x < q.x ? r.x : q.x, y0 = r.y < q.y ? r.y : q.y;
			int x1 = r.x + r.w > q.x + q.w ? r.x + r.w : q.x + q.w, y1 = r.y + r.h > q.y + q.h ? r.y + r.h : q.y + q.h;
			r = (Rect){ x0, y0, x1 - x0, y1 - y0 };
		}
	}
	int cx = (int)s->camera->x, cy = (int)s->camera->y;
	o->visibleOnScreen = !s->camera->forceReset && r.x < cx + CAMERA_FRAME_W && cx < r.x + r.w && r.y < cy + CAMERA_FRAME_H &&
	                     cy < r.y + r.h;
}

static const ObjectVT shVT = {
	.loseFocus = shReset, // (StaticHazard.LoseFocus: Reset)
	.reset = shReset, .preTick = shPreTick, .tick = shTick, .updateVisibility = shVisibility,
};

void staticHazardInit(StaticHazard* h, const LvlStaticHazard* data, const LvlObject* obj, const AnimSet* set,
                      const AttackList* attacks, Scene* s)
{
	memset(h, 0, sizeof(*h));
	h->obj.vt = &shVT;
	h->obj.kind = OBJ_STATIC_HAZARD;
	h->obj.name = obj->name;
	h->obj.startActive = h->obj.active = obj->startActive;
	h->obj.initialPos = h->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	h->obj.initialized = true;
	h->data = data;
	h->scene = s;
	animatorInit(&h->anim, set);
	h->anim.audible = &h->obj.animAudible;
	h->anim.onEvent = onEvent;
	h->anim.eventCtx = h;
	animatorInit(&h->overlay, set);
	h->overlay.audible = NULL; // (never told its audibility: always audible)
	h->attack = data->attack >= 0 ? attackAt(attacks, data->attack) : NULL;
	sceneAdd(s, &h->obj);
}

// ---- BaxterLaser ----

static BaxterLaser* BL(const void* o) { return (BaxterLaser*)o; }

static bool blHasAnim(const BaxterLaser* l, const char* name) { return name[0] && animFind(l->c.anim.set, name) >= 0; }

// The overlay's animation for a state (StaticHazard's: replayed if it's on it already; none stops it)
static void blOverlayPlay(BaxterLaser* l, const char* name)
{
	int i = name[0] ? animFind(l->overlay.set, name) : -1;
	if (i < 0) {
		animatorStop(&l->overlay);
		return;
	}
	if (l->overlay.anim == i)
		animatorReplay(&l->overlay);
	else
		animatorSetAnim(&l->overlay, i);
	l->overlay.visible = true;
	l->overlay.paused = false;
}

// BaxterLaser.StopAnimation: its overlay stops too
static void blStopAnimation(BaxterLaser* l)
{
	animatorStop(&l->c.anim);
	animatorStop(&l->overlay);
}

// Easing.EaseIn(start, end, linearStep, Sine)
float easeInSine(double start, double end, double p)
{
	float k = (float)sin(p * 1.5707963705062866 - 1.5707963705062866) + 1.0f;
	return (float)(start + (end - start) * (double)k);
}

static void blRunState(Character* c, Scene* s, uint8_t st, int step, float dt)
{
	BaxterLaser* l = BL(c);
	const LvlStaticHazard* d = l->data;
	switch (st) {
	case STATIC_HAZARD_IDLE:
		if (step == STEP_TICK && !l->canFire) // (BaxterLaser: it waits to be told to fire)
			break;
		if (step == STEP_CONSTRUCTOR) {
			if (d->idleAnimation[0]) {
				if (strcmp(animatorName(&c->anim), d->idleAnimation) != 0)
					animatorPlay(&c->anim, d->idleAnimation, false, 1);
			} else {
				animatorStop(&c->anim);
			}
			blOverlayPlay(l, d->overlayIdleAnimation);
			l->timer = d->attackDelay;
			// BaxterLaser's
			blStopAnimation(l);
			animatorResume(&l->overlay);
			l->overlay.paused = true;
		} else if (step == STEP_TICK) {
			if (!c->obj.visibleOnScreen)
				break;
			l->timer -= dt;
			if (l->timer <= 0) // (TryAttack: always)
				charChangeState(c, s, blHasAnim(l, d->preAttackAnimation) ? STATIC_HAZARD_PRE_ATTACK : STATIC_HAZARD_ATTACK);
		}
		break;
	case STATIC_HAZARD_PRE_ATTACK:
		if (step == STEP_CONSTRUCTOR) {
			animatorPlay(&c->anim, d->preAttackAnimation, false, 1);
			blOverlayPlay(l, d->overlayPreAttackAnimation);
		} else if (step == STEP_TICK && c->anim.finished) {
			charChangeState(c, s, STATIC_HAZARD_ATTACK);
		}
		break;
	case STATIC_HAZARD_ATTACK:
		if (step == STEP_CONSTRUCTOR) {
			if (d->attackAnimation[0])
				animatorPlay(&c->anim, d->attackAnimation, false, 1);
			if (d->overlayAttackAnimation[0] && animFind(l->overlay.set, d->overlayAttackAnimation) >= 0)
				blOverlayPlay(l, d->overlayAttackAnimation);
			if (c->currentAttackDamage.valid)
				damageInfoRefresh(&c->currentAttackDamage, false);
			l->timer = d->attackDuration;
		} else if (step == STEP_TICK) {
			bool done;
			if (d->attackDuration > 0) {
				l->timer -= dt;
				done = l->timer <= 0;
			} else {
				done = c->anim.finished;
			}
			if (c->obj.visibleOnScreen)
				scenePlaySound(s, d->attackSoundLoop);
			if (done)
				charChangeState(c, s, blHasAnim(l, d->postAttackAnimation) ? STATIC_HAZARD_POST_ATTACK : STATIC_HAZARD_IDLE);
		} else if (step == STEP_DESTRUCTOR) {
			l->canFire = false; // (BaxterLaser's)
			l->overlay.visible = false;
		}
		break;
	case STATIC_HAZARD_POST_ATTACK:
		if (step == STEP_CONSTRUCTOR) {
			animatorPlay(&c->anim, d->postAttackAnimation, false, 1);
			blOverlayPlay(l, d->overlayPostAttackAnimation);
		} else if (step == STEP_TICK && c->anim.finished) {
			charChangeState(c, s, STATIC_HAZARD_IDLE);
		}
		break;
	case BAXTER_LASER_HIDDEN:
		if (step == STEP_CONSTRUCTOR) {
			blStopAnimation(l);
			c->obj.pos = (Vec3){ l->hiddenPositionX, c->obj.initialPos.y, c->obj.initialPos.z };
			sceneInvalidate(s, &c->obj);
		}
		break;
	case BAXTER_LASER_MOVE_TO_SHOW:
		if (step == STEP_CONSTRUCTOR) {
			l->moveToShowAccumulatedTime = 0;
			animatorPlay(&c->anim, d->idleAnimation, false, 1);
			blStopAnimation(l);
			l->overlay.visible = true;
			sceneInvalidate(s, &c->obj);
		} else if (step == STEP_TICK) {
			float k = l->moveToShowAccumulatedTime += dt / d->moveToShowDuration;
			c->obj.pos.x = easeInSine(l->hiddenPositionX, c->obj.initialPos.x, k < 0 ? 0 : k > 1 ? 1 : k);
			if (k >= 1)
				charChangeState(c, s, STATIC_HAZARD_IDLE);
		}
		break;
	case BAXTER_LASER_MOVE_TO_HIDE:
		if (step == STEP_CONSTRUCTOR) {
			l->moveToShowAccumulatedTime = 0;
		} else if (step == STEP_TICK) {
			float k = l->moveToShowAccumulatedTime += dt / d->moveToShowDuration;
			c->obj.pos.x = easeInSine(c->obj.initialPos.x, l->hiddenPositionX, k < 0 ? 0 : k > 1 ? 1 : k);
			if (k >= 1)
				charChangeState(c, s, BAXTER_LASER_HIDDEN);
		}
		break;
	}
}

void baxterLaserHide(BaxterLaser* l)
{
	if (l->c.state != BAXTER_LASER_HIDDEN)
		charChangeState(&l->c, l->c.scene, BAXTER_LASER_MOVE_TO_HIDE);
}

void baxterLaserShow(BaxterLaser* l) { charChangeState(&l->c, l->c.scene, BAXTER_LASER_MOVE_TO_SHOW); }

static bool blFalse(const Character* c)
{
	(void)c;
	return false;
}

static bool blTrue(const Character* c)
{
	(void)c;
	return true;
}

static const char* blIdleAnim(const Character* c) { return BL(c)->data->idleAnimation; }

static const CharacterVT blVT = {
	.runState = blRunState,
	.idleAnim = blIdleAnim,
	.isInStateKO = blFalse,
	.isInStateKnockdown = blFalse,
	.isInStateHurt = blFalse,
	.canWallSplat = blFalse,
	.canBeFrozen = blFalse,
	.canCurrentlyDoDamage = blTrue,
	.isInSynchronizedAttackAsVictim = blFalse,
	.canCurrentlyBeGrabbed = blFalse,
};

static void blReset(SceneObject* o, Scene* s)
{
	BaxterLaser* l = BL(o);
	Character* c = &l->c;
	// AnimatedGameObject.Reset
	o->active = o->startActive;
	sceneInvalidate(s, o);
	o->pos = c->previousPos = o->initialPos;
	animatorReset(&c->anim);
	o->flipped = !l->data->faceRightOnStart;
	// StaticHazard.Reset
	if (l->data->alwaysHurt && l->data->attack >= 0) {
		c->currentAttackDamage = damageInfoGenerate(attackAt(s->attacks, l->data->attack), o);
		c->currentAttackDamage.faceInstigatorOnHit = false;
	}
	animatorReset(&l->overlay);
	animatorStop(&l->overlay);
	charSetState(c, s, STATIC_HAZARD_IDLE);
	// BaxterLaser.Reset: its body on, colliding with nothing
	charResetSpeed(c);
	c->col = (CollisionResult){ 0 };
	c->colIsStill = false;
	charSetBodyEnabled(c, s, true);
	c->collisionMask = 0;
	c->displacementEnabled = false;
	l->hiddenPositionX = o->initialPos.x + l->data->hiddenPositionOffsetX * (o->flipped ? 1.0f : -1.0f);
	l->canFire = false;
	charSetState(c, s, BAXTER_LASER_HIDDEN);
}

static void blTick(SceneObject* o, Scene* s, float dt)
{
	BaxterLaser* l = BL(o);
	animatorTick(&l->overlay, dt);
	animatorTick(&l->c.anim, dt);
	charRunState(&l->c, s, STEP_TICK, dt);
}

static void blPreTick(SceneObject* o, Scene* s)
{
	(void)s;
	BL(o)->c.stateChanged = false;
}

// GetVisibilityZone: its frame, with the overlay's (StaticHazard's)
static void blVisibility(SceneObject* o, Scene* s)
{
	BaxterLaser* l = BL(o);
	Character* c = &l->c;
	if (!s->camera)
		return;
	float ax = o->pos.x, ay = o->pos.y - o->pos.z;
	const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
	Rect r = { f->rectX, f->rectY, f->rectW, f->rectH };
	if (r.w > 0) {
		if (o->flipped)
			r.x = -r.w - r.x;
		r.x += (int)ax;
		r.y += (int)ay;
	} else {
		r = (Rect){ (int)ax, (int)ay, 20, 20 };
	}
	if (l->overlay.visible) {
		const TanmFrame* g = &l->overlay.set->frames[animatorFrame(&l->overlay)];
		Rect q = { g->rectX, g->rectY, g->rectW, g->rectH };
		if (q.w > 0) {
			if (o->flipped)
				q.x = -q.w - q.x;
			q.x += (int)ax;
			q.y += (int)ay;
			int x0 = r.x < q.x ? r.x : q.x, y0 = r.y < q.y ? r.y : q.y;
			int x1 = r.x + r.w > q.x + q.w ? r.x + r.w : q.x + q.w, y1 = r.y + r.h > q.y + q.h ? r.y + r.h : q.y + q.h;
			r = (Rect){ x0, y0, x1 - x0, y1 - y0 };
		}
	}
	int cx = (int)s->camera->x, cy = (int)s->camera->y;
	o->visibleOnScreen = !s->camera->forceReset && r.x < cx + CAMERA_FRAME_W && cx < r.x + r.w && r.y < cy + CAMERA_FRAME_H &&
	                     cy < r.y + r.h;
}

static const ObjectVT blObjVT = {
	.loseFocus = blReset, // (StaticHazard.LoseFocus: Reset)
	.reset = blReset, .preTick = blPreTick, .tick = blTick, .updateVisibility = blVisibility,
};

void baxterLaserInit(BaxterLaser* l, const LvlStaticHazard* data, const LvlObject* obj, const AnimSet* set, Scene* s)
{
	memset(l, 0, sizeof(*l));
	l->data = data;
	l->cls.maxHP = 1;
	l->cls.pushbackSpeedFactor = 1;
	Character* c = &l->c;
	c->obj.vt = &blObjVT;
	c->obj.kind = OBJ_BAXTER_LASER;
	c->obj.name = obj->name;
	c->obj.startActive = obj->startActive;
	c->obj.initialPos = c->obj.pos = (Vec3){ obj->pos[0], obj->pos[1], obj->pos[2] };
	charInit(c, &blVT, &l->cls, set, s);
	c->box = (BodyBox){ -1, -1, 2, 2 }; // (CollisionBox)
	c->canDoDamage = true; // (not a Character: its boxes always hurt)
	c->canBeHurt = false;
	animatorInit(&l->overlay, set);
	l->overlay.audible = NULL; // (never told its audibility: always audible)
	sceneAdd(s, &c->obj);
}
