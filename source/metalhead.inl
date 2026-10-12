// Metalhead: the tenth stage's boss (a BossHenchman). Its standard attack is a jumping savate kick; its special
// hops to a corner (or level with its target) for an extended punch (diagonal: a ray along its arm); its super
// special hops to its spot for a missile rain, shielded, the missiles coming down on the players (one a dud that
// lands as a ground dud the players can knock back at it). Included at the end of enemy.c (after boss.inl).

enum { MH_EXTENDED_PUNCH = 28, MH_MISSILE_RAIN };
enum { MH_ACTION_EXTENDED_PUNCH = 4, MH_ACTION_MISSILE_RAIN = 5 };

#define MH_MAX_MISSILES 16
#define MH_MAX_PUNCHED 4

typedef struct MetalheadState {
	bool        extendedPunchDiagonal, extendedPunchActive;
	int         missileRainCount, missileRainDudIndex;
	float       missileRainTimer, missileRainFailsafeTimer;
	FX*         shieldFX;
	Projectile* missiles[MH_MAX_MISSILES];
	int         missileCount;
	Character*  punchDamaged[MH_MAX_PUNCHED];
	int         punchDamagedCount;
} MetalheadState;

static bool isMetalhead(const Enemy* e) { return e->boss && e->boss->mh; }
bool enemyIsMetalhead(const Enemy* e) { return isMetalhead(e); }
static void metalheadInit(Enemy* e) { e->boss->mh = calloc(1, sizeof(MetalheadState)); }
static MetalheadState* MH(Enemy* e) { return e->boss->mh; }

// Metalhead.Reset (after BossHenchman's)
static void metalheadReset(Enemy* e)
{
	MetalheadState* m = MH(e);
	m->extendedPunchDiagonal = m->extendedPunchActive = false;
	m->missileRainCount = m->missileRainDudIndex = 0;
	m->missileRainTimer = 0;
	m->shieldFX = NULL;
	m->missileCount = 0;
	m->punchDamagedCount = 0;
}

// Metalhead.Tick (after the rest): its shield gone once it's played out
static void metalheadTick(Enemy* e)
{
	MetalheadState* m = MH(e);
	if (m->shieldFX && m->shieldFX->anim.finished && !strcmp(animatorName(&m->shieldFX->anim), "Shielddisappear")) {
		fxStopFX(m->shieldFX);
		m->shieldFX = NULL;
	}
}

// Metalhead.StartHopToExtendedPunch: diagonal (from one of its corners) or level with its target
static void metalheadStartHopToExtendedPunch(Enemy* e, Scene* s)
{
	MetalheadState* m = MH(e);
	const LvlBoss* d = BD(e);
	if (!isEnraged(e) || B(e)->specialAttackRepeatCounter == 0)
		m->extendedPunchDiagonal = sceneRandomDouble(s, "Metalhead.StartHopToExtendedPunch") > 0.5;
	else
		m->extendedPunchDiagonal = !m->extendedPunchDiagonal;
	if (m->extendedPunchDiagonal) {
		const float* corner = sceneRandomDouble(s, "Metalhead.StartHopToExtendedPunch") > 0.5 ? d->extendedPunchTopLeft
		                                                                                     : d->extendedPunchTopRight;
		startHop2D(e, s, MH_ACTION_EXTENDED_PUNCH, corner[0], corner[1]);
		return;
	}
	bossUpdateTarget(e, s);
	float x, y;
	chargeAttackPosition(e, false, &x, &y);
	startHop2D(e, s, MH_ACTION_EXTENDED_PUNCH, x, y);
}

// Metalhead.StartAction (true: its own)
static bool metalheadStartAction(Enemy* e, Scene* s, uint8_t action)
{
	const LvlBoss* d = BD(e);
	if (action != MH_ACTION_EXTENDED_PUNCH && action != MH_ACTION_MISSILE_RAIN)
		return false;
	enemyReleaseCurrentSlot(e, s);
	if (action == MH_ACTION_EXTENDED_PUNCH) {
		metalheadStartHopToExtendedPunch(e, s);
	} else {
		float rx = sceneRandomFloat(s, "Metalhead.StartAction", -1, 1);
		float ry = sceneRandomFloat(s, "Metalhead.StartAction", -1, 1);
		startHop2D(e, s, MH_ACTION_MISSILE_RAIN, d->missileRainPosition[0] + rx * 16, d->missileRainPosition[1] + ry * 16);
	}
	return true;
}

// Metalhead.OnHopEnd (true: its own)
static bool metalheadOnHopEnd(Enemy* e, Scene* s)
{
	uint8_t next = B(e)->hopNextAction;
	if (next == MH_ACTION_EXTENDED_PUNCH) {
		changeState(e, s, MH_EXTENDED_PUNCH);
		return true;
	}
	if (next == MH_ACTION_MISSILE_RAIN) {
		changeState(e, s, MH_MISSILE_RAIN);
		return true;
	}
	return false;
}

// Metalhead.ApplyAttack: while raining missiles it blocks everything but a knocked back dud
static bool metalheadBlocksAttack(const Enemy* e, const DamageInfo* d)
{
	return isMetalhead(e) && e->c.state == MH_MISSILE_RAIN &&
	       !(d->attack && !strcmp(d->attack->name, "MetalheadDeflectedDudProjectile"));
}

// Metalhead.ProcessAttackResult (before the rest): a knocked back dud knocks it down
static bool metalheadDeflectedDud(const Enemy* e, const AttackResult* r)
{
	return isMetalhead(e) && r->damage.attack && !strcmp(r->damage.attack->name, "MetalheadDeflectedDudProjectile");
}

// Metalhead.ShootProjectileAttack: the rain's missiles (one of the first two a dud), each with a puff of dust
static bool metalheadShoot(Enemy* e, Scene* s, const AttackStats* pa)
{
	MetalheadState* m = MH(e);
	const LvlBoss* d = BD(e);
	Character* c = C(e);
	const AttackStats* rain = B(e)->laserFrenzyAttack;
	if (!rain || pa != attackAt(s->attacks, rain->projectileAttack))
		return false;
	m->missileRainDudIndex--;
	if (m->missileRainDudIndex == 0) {
		const AttackStats* dud = attackAt(s->attacks, d->mhMissileDudAttack);
		if (dud)
			pa = dud;
	}
	Vec3 dir = { isFacingRight(e) ? 1.0f : -1.0f, 0, 1 };
	Projectile* p = projectileSpawn(s, &c->obj, pa, charProjectileSpawnPosition(c), dir);
	if (p && p->data->projClass == PROJ_CLASS_METALHEAD_MISSILE) {
		fxSpawn(s, d->missileRainShootDustFXPath, p->c.obj.pos);
		if (m->missileCount < MH_MAX_MISSILES)
			m->missiles[m->missileCount++] = p;
	}
	return true;
}

// Metalhead.CleanupSpawnedObjects (before Boss's): its ground duds go off harmlessly, or just go
static void metalheadCleanupSpawnedObjects(Enemy* e, Scene* s, bool kill)
{
	(void)e;
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (!o->active || !breakableIsGroundDud(o))
			continue;
		Breakable* b = (Breakable*)o;
		if (kill) {
			if (!charIsDead(&b->c))
				breakableDetonate(b, s, false);
		} else {
			charSetBodyEnabled(&b->c, s, false); // (Despawn)
			o->active = false;
			sceneInvalidate(s, o);
		}
	}
}

// Its animation's named anchor (local), if it has it
static bool metalheadAnchor(const Enemy* e, const char* name, float* x, float* y)
{
	const Character* c = &e->c;
	const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
	for (uint32_t k = 0; k < fr->anchorCount; k++) {
		const TanmAnchor* an = &c->anim.set->anchors[fr->anchorFirst + k];
		if (!strcmp(animString(c->anim.set, an->name), name)) {
			*x = (float)an->x;
			*y = (float)an->y;
			return true;
		}
	}
	*x = *y = 0;
	return false;
}

// Ray.Intersects(BoundingBox) (FNA's slab test): the distance along the ray, or false
static bool rayHitsBox(Vec3 o, Vec3 dir, Vec3 lo, Vec3 hi, float* dist)
{
	const float* po = &o.x, *pd = &dir.x, *pl = &lo.x, *ph = &hi.x;
	float tmin = 0, tmax = 0;
	bool hasMin = false, hasMax = false;
	for (int i = 0; i < 3; i++) {
		if (fabsf(pd[i]) < 1e-06f) {
			if (po[i] < pl[i] || po[i] > ph[i])
				return false;
			continue;
		}
		float t1 = (pl[i] - po[i]) / pd[i], t2 = (ph[i] - po[i]) / pd[i];
		if (t1 > t2) {
			float t = t1;
			t1 = t2;
			t2 = t;
		}
		if (i > 0 && ((hasMin && tmin > t2) || (hasMax && t1 > tmax)))
			return false;
		if (!hasMin || t1 > tmin) {
			tmin = t1;
			hasMin = true;
		}
		if (!hasMax || t2 < tmax) {
			tmax = t2;
			hasMax = true;
		}
	}
	if (hasMin && tmin < 0 && hasMax && tmax > 0) {
		*dist = 0;
		return true;
	}
	if (!hasMin || tmin < 0)
		return false;
	*dist = tmin;
	return true;
}

static int punchedIndex(const MetalheadState* m, const Character* c)
{
	for (int i = 0; i < m->punchDamagedCount; i++)
		if (m->punchDamaged[i] == c)
			return i;
	return -1;
}

static void punchedRemove(MetalheadState* m, int i)
{
	if (i < 0)
		return;
	memmove(&m->punchDamaged[i], &m->punchDamaged[i + 1], (size_t)(m->punchDamagedCount - i - 1) * sizeof(m->punchDamaged[0]));
	m->punchDamagedCount--;
}

// Metalhead.RaycastExtendedPunch: whoever its diagonal punch's arm (a ray from PunchStart to PunchEnd) runs into
static void metalheadRaycastExtendedPunch(Enemy* e, Scene* s)
{
	MetalheadState* m = MH(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	float sx, sy, ex, ey;
	metalheadAnchor(e, "PunchStart", &sx, &sy);
	metalheadAnchor(e, "PunchEnd", &ex, &ey);
	float h = fabsf(sy);
	Vec3 a = { pos(e).x + (c->obj.flipped ? -sx : sx), pos(e).y, pos(e).z + h };
	Vec3 b = { pos(e).x + (c->obj.flipped ? -ex : ex), pos(e).y + ey + h, pos(e).z + h };
	Vec3 dir = { b.x - a.x, b.y - a.y, b.z - a.z };
	float len = (float)sqrt((double)(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z));
	if (len > 0)
		dir = (Vec3){ dir.x / len, dir.y / len, dir.z / len };
	c->canCurrentlyBeFrozen = false;
	for (int k = 0; k < s->playerCount; k++) {
		Player* p = s->players[k];
		Character* pc = &p->c;
		if (!pc->obj.active || pc->cvt->isInStateKnockdown(pc))
			continue;
		Rect r = charVulnBox(pc, 0, false);
		r.x += (int)pc->obj.pos.x;
		r.y += (int)pc->obj.pos.y; // (OffsetExt(Position2D))
		Range depth = charVulnBoxDepth(pc);
		float rad = d->extendedPunchRadius;
		Vec3 lo = { (float)r.x - rad, depth.min, pc->obj.pos.z - rad };
		Vec3 hi = { (float)(r.x + r.w) + rad, depth.max, (float)r.h + pc->obj.pos.z + rad };
		float t;
		int i = punchedIndex(m, pc);
		if (rayHitsBox(a, dir, lo, hi, &t) && t < len) {
			const AttackStats* punch = attackAt(s->attacks, d->mhPunchDiagonalAttack);
			DamageInfo dmg = damageInfoGenerate(punch, &c->obj);
			if (i >= 0) {
				if (!pc->cvt->isInStateHurt(pc) && !charIsCurrentlyArmored(pc))
					punchedRemove(m, i);
			} else if (charApplyAttackDirect(pc, s, pos(e), &dmg, -1)) {
				AttackResult res = { .valid = true, .victim = &pc->obj, .damage = dmg, .result = RESULT_HURT };
				res.overlap = (Rect){ (int)(a.x + t * dir.x), (int)(a.y + t * dir.y - a.z), 1, 1 };
				attackResultSpawnHitFX(s, &res);
				if (m->punchDamagedCount < MH_MAX_PUNCHED)
					m->punchDamaged[m->punchDamagedCount++] = pc;
			}
		} else {
			punchedRemove(m, i);
		}
	}
	c->canCurrentlyBeFrozen = true;
}

// Metalhead.StateStandardAttack (around BossHenchman's): the savate kick jumps in, its delivery leaping forward
static void metalheadStateStandardAttack(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	int before = c->attackState;
	float roamTimer = B(e)->roamer.timer;
	henchStateStandardAttack(e, s, step, dt);
	if (B(e)->roamer.timer == 0)
		B(e)->roamer.timer = roamTimer;
	float h = (float)charHValue(c);
	if (step == STEP_CONSTRUCTOR) {
		Impulse imp = d->savateKickAnticHorizontalImpulse;
		c->speed = (Vec3){ h * imp.speed, 0, d->savateKickAnticVerticalSpeed };
		if (imp.deceleration == 0)
			c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, c->cls->gravityMaxSpeed };
		else
			c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ imp.deceleration, imp.deceleration, c->cls->gravityAcceleration };
		FX* fx = fxSpawn(s, gSettings.environmentalVFXPath, (Vec3){ pos(e).x, pos(e).y - 0.1f, pos(e).z });
		if (fx) {
			fxPlay(fx, "DustJump");
			fx->obj.flipped = c->obj.flipped;
		}
		c->hasAttackLoopTimer = false;
	} else if (step == STEP_TICK) {
		if (before == ATTACK_STATE_ANTIC && c->attackState == ATTACK_STATE_DELIVERY) {
			Impulse imp = d->savateKickHorizontalImpulse;
			c->speed = (Vec3){ h * imp.speed, 0, d->savateKickVerticalSpeed };
			if (imp.deceleration == 0)
				c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, c->cls->gravityMaxSpeed };
			else
				c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
			c->accel = (Vec3){ imp.deceleration, imp.deceleration, c->cls->gravityAcceleration };
		}
		if (isOnGround(e) && c->attackState == ATTACK_STATE_DELIVERY && c->speed.z <= 0) {
			c->hasAttackLoopTimer = true;
			c->attackLoopTimer = 0;
			c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
			FX* fx = fxSpawn(s, gSettings.environmentalVFXPath, (Vec3){ pos(e).x, pos(e).y - 0.1f, pos(e).z });
			if (fx) {
				fxPlay(fx, "DustImpactGround");
				fx->obj.flipped = c->obj.flipped;
			}
		}
	}
}

static void metalheadStateExtendedPunch(Enemy* e, Scene* s, int step, float dt)
{
	MetalheadState* m = MH(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		bossUpdateTarget(e, s);
		c->currentAttack = attackAt(s->attacks, m->extendedPunchDiagonal ? BD(e)->mhPunchDiagonalAttack
		                                                                 : BD(e)->mhPunchHorizontalAttack);
		m->extendedPunchActive = false;
		break;
	case STEP_TICK:
		if (m->extendedPunchDiagonal && m->extendedPunchActive)
			metalheadRaycastExtendedPunch(e, s);
		break;
	case STEP_DESTRUCTOR:
		m->extendedPunchActive = false;
		stopAction(e, s);
		m->punchDamagedCount = 0;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void metalheadStateMissileRain(Enemy* e, Scene* s, int step, float dt)
{
	MetalheadState* m = MH(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		m->missileRainCount = sceneRandomInt(s, "Metalhead.StateMissileRain", d->missileRainCountMin, d->missileRainCountMax);
		m->missileRainDudIndex = sceneRandomInt(s, "Metalhead.StateMissileRain", 1, 2);
		c->currentAttack = B(e)->laserFrenzyAttack;
		m->missileRainTimer = animDurationByName(e, animName(e)); // (the animation it's on now)
		m->missileRainFailsafeTimer = 18;
		if (m->shieldFX)
			fxStopFX(m->shieldFX);
		m->shieldFX = fxSpawn(s, d->missileShieldFXPath, (Vec3){ pos(e).x, pos(e).y + 0.01f, pos(e).z });
		c->canBePushedBack = false;
		c->canPushbackBeMirrored = false;
		c->canBeMovedByClientAttack = false;
		break;
	case STEP_TICK: {
		if (c->anim.finished && animIs(e, "Missilerainshoot"))
			play(e, c->currentAttack->animLoop);
		m->missileRainFailsafeTimer -= dt;
		if (m->missileRainFailsafeTimer <= 0) {
			for (int i = 0; i < m->missileCount; i++)
				projectileKillOrDespawn(m->missiles[i], s, false);
			m->missileCount = 0;
			m->missileRainCount = 0;
			m->missileRainTimer = 0;
		}
		m->missileRainTimer -= dt;
		if (m->missileRainTimer <= 0 && m->missileRainCount > 0) {
			play(e, "Missilerainshoot");
			m->missileRainCount--;
			m->missileRainTimer = d->missileRainFrequency;
		} else if (m->missileRainCount <= 0) {
			bool live = false;
			for (int i = 0; i < m->missileCount; i++)
				if (m->missiles[i] && m->missiles[i]->c.obj.active && !m->missiles[i]->data->mhIsDud)
					live = true;
			if (!live) {
				changePattern(e, PATTERN_ROAM);
				changeState(e, s, ENEMY_IDLE);
			}
		}
		// Its shield hurts the players close by
		c->canCurrentlyBeFrozen = false;
		for (int k = 0; k < s->playerCount; k++) {
			Character* pc = &s->players[k]->c;
			if (charIsDead(pc) || pc->cvt->isInStateKnockdown(pc))
				continue;
			Vec3 v = { pc->obj.pos.x - pos(e).x, (pc->obj.pos.y - pos(e).y) * 5.0f, pc->obj.pos.z - pos(e).z };
			if (v.x * v.x + v.y * v.y + v.z * v.z < d->missileShieldRadius * d->missileShieldRadius) {
				DamageInfo dmg = damageInfoGenerate(attackAt(s->attacks, d->mhShieldAttack), &c->obj);
				charApplyAttackDirect(pc, s, pos(e), &dmg, -1);
			}
		}
		c->canCurrentlyBeFrozen = true;
		break;
	}
	case STEP_DESTRUCTOR:
		c->canBePushedBack = true;
		c->canPushbackBeMirrored = true;
		c->canBeMovedByClientAttack = true;
		m->missileCount = 0;
		if (m->shieldFX)
			fxPlay(m->shieldFX, "Shielddisappear");
		stopAction(e, s);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

// Metalhead's states and overrides of BossHenchman's (true: handled)
static bool metalheadRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case HENCH_STANDARD_ATTACK: metalheadStateStandardAttack(e, s, step, dt); return true;
	case HENCH_HOP:
		henchStateHop(e, s, step, dt);
		if (step == STEP_TICK && animIs(e, "Jumpup") && e->c.speed.z < 0) // (Metalhead.StateHop)
			play(e, "Jumpdown");
		return true;
	case MH_EXTENDED_PUNCH: metalheadStateExtendedPunch(e, s, step, dt); return true;
	case MH_MISSILE_RAIN:   metalheadStateMissileRain(e, s, step, dt); return true;
	}
	return false;
}

// Metalhead.AnimationMessageReceived: its punch's arm out (PunchBegin) and back (PunchStop) (true: handled)
static bool metalheadOnAnimationEvent(Enemy* e, const char* event)
{
	if (!strcmp(event, "PunchBegin")) {
		MH(e)->extendedPunchActive = true;
		return true;
	}
	if (!strcmp(event, "PunchStop")) {
		MH(e)->extendedPunchActive = false;
		return true;
	}
	return false;
}
