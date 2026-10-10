// Bosses: Boss, BossHenchman and Bebop, with the LargeRoamer that moves a henchman around while it waits to attack.
// Included at the end of enemy.c (bosses are Enemies, not EnemySpawns: they use Enemy's states and helpers).

#define BOSS_MAX_SUMMONS 16

enum { BOSS_INTRO = 18, BOSS_OUTRO, HENCH_ROAMING, HENCH_TAUNT, HENCH_HOP, HENCH_STANDARD_ATTACK, HENCH_CHARGE,
       HENCH_CHARGE_BOUNCE, HENCH_CHARGE_BACKFIRE, HENCH_FRIENDLY_FIRE, BEBOP_BLAST, BEBOP_LASER_FRENZY };
enum { BOSS_DEATH_NOT_DEAD, BOSS_DEATH_STAGGERING, BOSS_DEATH_FALLING, BOSS_DEATH_POST_WAIT };
enum { PATTERN_ROAM, PATTERN_SPECIAL_ATTACK, PATTERN_SUPER_SPECIAL_ATTACK };
enum { ACTION_NONE, ACTION_TAUNT, ACTION_CHARGE, ACTION_STANDARD_ATTACK, ACTION_BLAST, ACTION_LASER_FRENZY,
       ACTION_BEBOP_ROCKSTEADY_CHARGE };

#define FAR_HOP_DISTANCE_SQUARED       57600.0f
#define FAR_HOP_DURATION_SCALE_FACTOR  1.25f
#define FAR_HOP_INTENSITY_SCALE_FACTOR 1.5f
#define GRUDGE_ATTACK_COOLDOWN         0.3f
#define PLAYFIELD_FLAG_AI              0x0002
#define PLAYFIELD_FLAG_FALLTHRU        0x0008
#define PLAYFIELD_FLAG_MODIFY_SPEED    0x0010
#define PLAYFIELD_FLAG_QUICKSAND       0x0040
#define PLAYFIELD_FLAG_FLOOR           0x0100

// LargeRoamer: where a henchman paces while it waits, and the combat ring slots it heads for.
typedef struct {
	float           retargetPlayerTimer, retargetSlotTimer, retargetPositionTimer;
	float           retargetPlayerDelay, retargetSlotDelay, retargetPositionDelay;
	Rect            pacingArea;
	bool            facePlayer;
	CombatRingSlot* previousValidSlot, *standstillSlot;
	float           standstillPos[2];
	float           standstillPositionRefreshTimer, standstillDetectionTimer, standstillActiveTimer;
	bool            attackReady;
	float           timer;
	int             slotsToAcquire;
} LargeRoamer;

// SplinePositionTween
typedef struct {
	Vec3  start, end, control, pos;
	float timer, duration, progress;
} SplineTween;

struct BossState {
	const LvlBoss*     d;
	const AttackStats* standardAttack, *chargeAttack, *blastAttack, *laserFrenzyAttack;

	// Boss
	uint8_t      deathState;
	bool         deathLanded;
	int          deathBounceCounter;
	float        deathShakeTimer, deathWaitTimer;
	bool         cleanupApplied, postDeathApplied;
	bool         shouldPlayKOVO;
	bool         hudStarted; // (StopIntro has sent the HUD its boss bar: drawing only)
	int          summonOptions[8], summonOptionCount, summonIndex;
	float        summonHPRatio, summonCooldownTimer;
	bool         summonOnceCompleted;
	SceneObject* activeSummons[BOSS_MAX_SUMMONS];
	int          activeSummonCount;
	bool         sentCompletionScreenRequest;

	// BossHenchman
	int         currentPattern;
	bool        isHop3D, hopFinished;
	uint8_t     hopNextAction;
	SplineTween hop;
	int         grudgeHitReceivedCount;
	float       grudgeTimer;
	bool        grudgeReactionActive, lastIsGrudgeReactionAvailable;
	float       reactionCooldownTimer, proximityActivateTimer, proximityClearTimer;
	bool        proximityReactionReady;
	Player*     proximityNearby[SCENE_MAX_PLAYERS];
	int         proximityNearbyCount;
	float       tauntCooldownTimer, tauntReadyTimer, friendlyDamageInvulnerabilityTimer;
	bool        chargePreventUpdateTarget;
	bool        teamUpPreparing;
	int         standardAttackCount, specialAttacksCompleted, specialAttackRepeatCounter;
	uint8_t     specialCurrent, specialRandomPrevious;
	int         specialRandomDuplicateCounter;
	float       stateTimeElapsed;
	LargeRoamer roamer;

	// Bebop
	Animator blastFX;
	bool     hasBlastFX;
	int      blastFXCharging;
	float    laserFrenzyShotDirection;
	float    blastStartPosition[2];
};

static bool isBoss(const Enemy* e) { return e->boss != NULL; }
static struct BossState* B(Enemy* e) { return e->boss; }
static const LvlBoss* BD(const Enemy* e) { return e->boss->d; }

// ParisMath.Clamp (a reversed range collapses onto its first bound)
static float parisClamp(float v, float min, float max)
{
	if (max < min)
		max = min;
	return v < min ? min : v > max ? max : v;
}

static float hpRatio(const Enemy* e) { return e->c.maxHP > 0 ? (float)e->c.hp / (float)e->c.maxHP : 0; }
static bool isEnraged(const Enemy* e) { return hpRatio(e) <= BD(e)->enragedHPRatio; }
static float enragedFactor(const Enemy* e) { return isEnraged(e) ? BD(e)->enragedMovementSpeedFactor : 1.0f; }

// Bebop.SetAnimationSpeed: its blast effect follows.
static void bossSetAnimationSpeed(Enemy* e, float speed)
{
	if (B(e)->hasBlastFX)
		B(e)->blastFX.playSpeed = speed;
	charSetAnimationSpeed(&e->c, speed);
}

// Enemy.UpdateTarget
static void bossUpdateTarget(Enemy* e, Scene* s) { setTarget(e, s, findClosestTarget(e, s)); }

static float animDurationByName(const Enemy* e, const char* name)
{
	if (!name[0])
		return 0;
	int ai = animFind(e->c.anim.set, name);
	if (ai < 0)
		return 0;
	const TanmAnim* an = &e->c.anim.set->anims[ai];
	float t = 0;
	for (int k = 0; k < an->frameCount; k++)
		t += e->c.anim.set->frames[an->firstFrame + k].duration;
	return t;
}

static void attackPositionCenter(const Enemy* e, float* x, float* y)
{
	const LvlBoss* d = BD(e);
	float a = (d->attackPositionTopLeft[0] + d->attackPositionTopRight[0]) / 2.0f;
	float b = (d->attackPositionBottomLeft[0] + d->attackPositionBottomRight[0]) / 2.0f;
	float c = (d->attackPositionTopLeft[1] + d->attackPositionTopRight[1]) / 2.0f;
	*y = (c + (d->attackPositionBottomLeft[1] + d->attackPositionBottomRight[1]) / 2.0f) / 2.0f;
	*x = (a + b) / 2.0f;
}

// ---- Slots (Enemy.IsSlotValid, GetClosestSlot, IsTargetInAttackRange) ----

// ParisMath.GetMinimumIntersectionDepth on one axis: zero unless the spans overlap.
static bool spansOverlap(float a, float wa, float b, float wb)
{
	float ha = wa / 2.0f, hb = wb / 2.0f;
	float d = (a + ha) - (b + hb);
	float m = fabsf(ha) + fabsf(hb);
	if (fabsf(d) >= m)
		return false;
	return (d > 0 ? m - d : -m - d) != 0;
}

// CollisionManager.IsRectCollidingWithPlayfield (the collision tiles; the scene's playfield bodies aren't ported).
static bool rectCollidesWithPlayfield(const Scene* s, Rect r, uint16_t mask)
{
	const CollisionMap* m = s->map;
	int ts = m->tileSize;
	float bottom = (float)(r.y + r.h > r.y ? r.y + r.h : r.y);
	int x0 = (int)((float)r.x / (float)ts);
	int y0 = (int)((bottom - (float)abs(r.h)) / (float)ts);
	x0 = x0 < 0 ? 0 : x0;
	y0 = y0 < 0 ? 0 : y0;
	int x1 = (int)ceilf((float)(r.x + r.w) / (float)ts) - 1, y1 = (int)ceilf(bottom / (float)ts) - 1;
	int mx = m->width > 0 ? m->width - 1 : 0, my = m->height > 0 ? m->height - 1 : 0;
	x1 = x1 < mx ? x1 : mx;
	y1 = y1 < my ? y1 : my;
	for (int i = y0; i <= y1; i++)
		for (int j = x0; j <= x1; j++) {
			uint16_t t = m->tileMasks[i * m->width + j];
			if (!(t & mask) || (t & PLAYFIELD_FLAG_QUICKSAND) || (t & PLAYFIELD_FLAG_MODIFY_SPEED))
				continue;
			if (spansOverlap((float)r.x, (float)r.w, (float)(j * ts), (float)ts) &&
			    spansOverlap((float)r.y, (float)r.h, (float)(i * ts), (float)ts))
				return true;
		}
	return false;
}

static bool isSlotValid(Enemy* e, Scene* s, const CombatRingSlot* slot)
{
	if (!slot)
		return false;
	if (slot->occupant && slot->occupant != e)
		return false;
	Vec3 p = slotPosition(slot, s, e);
	BodyBox b = e->c.box;
	Rect r = { b.x + (int)p.x, b.y + (int)(p.y - p.z), b.w, b.h };
	bool free = !rectCollidesWithPlayfield(s, r, PLAYFIELD_FLAG_AI);
	Rect layer = { 0, 0, s->map->width * s->map->tileSize, s->map->height * s->map->tileSize };
	bool inLayer = rectContainsRect(layer, r);
	Rect zone = rectInflate(sceneScreenZone(s), 0, 4);
	bool onScreen = rectContainsRect(zone, r);
	if (!onScreen && isBoss(e) && r.y + r.h > zone.y + zone.h)
		onScreen = true;
	return free && inLayer && onScreen;
}

static CombatRingSlot* getClosestSlot(Enemy* e, Scene* s, int types, const CombatRingSlot* exclude)
{
	if (!e->target)
		return NULL;
	CombatRing* r = ring(e->target);
	float best = FLT_MAX;
	CombatRingSlot* result = NULL;
	for (int i = 0; i < 7; i++) {
		CombatRingSlot* slot = &r->slots[i];
		if (!(slot->type & types))
			continue;
		Vec3 p = slotPosition(slot, s, e);
		float d = dist2(p.x, p.y, pos(e).x, pos(e).y);
		if (d < best && slot != exclude && isSlotValid(e, s, slot) && !slotIsBlockedFor(slot, s, e)) {
			best = d;
			result = slot;
		}
	}
	return result;
}

static bool isTargetInAttackRange(Enemy* e, float rx, float ry)
{
	if (!e->target)
		return false;
	Vec3 p = pos(e), t = e->target->c.obj.pos;
	float n = dist2(p.x, p.y, rx, ry);
	float dx = fabsf(p.x - t.x), dy = fabsf(p.y - t.y);
	float reach = 8.0f + enemyCurrentAttackReachX(e); // (Player.VulnerabilityReachX)
	if (!(n < 25))
		return dx < reach && dy < 12;
	return true;
}

// ---- LargeRoamer ----

static void roamerSetup(Enemy* e)
{
	LargeRoamer* r = &B(e)->roamer;
	const LvlBoss* d = BD(e);
	float cx, cy;
	attackPositionCenter(e, &cx, &cy);
	r->retargetPlayerDelay = d->roamRetargetPlayerDelay;
	r->retargetSlotDelay = d->roamRetargetSlotDelay;
	r->retargetPositionDelay = d->roamRetargetPositionDelay;
	r->pacingArea = rectOffset(d->roamPacingArea, (int)cx, (int)cy);
	r->facePlayer = d->shouldFacePlayerWhileRoaming;
}

static void roamerReset(LargeRoamer* r)
{
	r->retargetPlayerTimer = 0;
	r->retargetPositionTimer = 0;
	r->timer = 0;
	r->attackReady = false;
}

static bool roamerIsStandstillActive(const LargeRoamer* r) { return r->standstillActiveTimer >= 0; }

static bool roamerUpdateTargetPlayer(Enemy* e, Scene* s, float dt)
{
	LargeRoamer* r = &B(e)->roamer;
	if (r->attackReady || e->c.turningAround)
		return true;
	Player* before = e->target;
	r->retargetPlayerTimer -= dt;
	if (r->retargetPlayerTimer <= 0) {
		bossUpdateTarget(e, s);
		if (e->target != before && e->target) {
			r->retargetPlayerTimer = r->retargetPlayerDelay;
			enemyReleaseCurrentSlot(e, s);
		} else if (!e->target) {
			if (e->slot)
				enemyReleaseCurrentSlot(e, s);
			r->retargetPlayerTimer = sceneRandomFloat(s, "LargeRoamer.UpdateRoamingTargetPlayer", r->retargetPlayerDelay,
			                                          r->retargetPlayerDelay * 2.0f);
			Rect a = r->pacingArea;
			float x = (float)sceneRandomInt(s, "LargeRoamer.UpdateRoamingTargetPlayer", a.x, a.x + a.w);
			float y = (float)sceneRandomInt(s, "LargeRoamer.UpdateRoamingTargetPlayer", a.y, a.y + a.h);
			if (dist2(pos(e).x, pos(e).y, x, y) > 25)
				setSeekDestination(e, true, x, y);
			r->timer = 0;
			return false;
		}
	}
	return true;
}

static void roamerChangeSlot(Enemy* e, Scene* s)
{
	LargeRoamer* r = &B(e)->roamer;
	CombatRingSlot* exclude = roamerIsStandstillActive(r) ? r->standstillSlot : NULL;
	CombatRingSlot* slot = getClosestSlot(e, s, r->slotsToAcquire, exclude);
	if (!slot)
		enemyReleaseCurrentSlot(e, s);
	else
		enemyAcquireSlot(e, s, slot);
	if (slot && slot->occupant == e)
		r->previousValidSlot = slot;
}

static bool roamerShouldChangeSlot(Enemy* e, Scene* s)
{
	LargeRoamer* r = &B(e)->roamer;
	if (!e->slot)
		return true;
	if (slotIsBlockedFor(e->slot, s, e))
		return true;
	if (r->attackReady) {
		if (charIsDead(&e->target->c) || e->target->c.cvt->isInStateKO(&e->target->c))
			return true;
	} else if (r->retargetSlotTimer <= 0) {
		return true;
	}
	return false;
}

static void roamerUpdateTargetSlot(Enemy* e, Scene* s, float dt)
{
	LargeRoamer* r = &B(e)->roamer;
	if (!e->target)
		return;
	r->retargetSlotTimer -= dt;
	if (roamerShouldChangeSlot(e, s)) {
		r->retargetSlotTimer = r->retargetSlotDelay;
		roamerChangeSlot(e, s);
		r->attackReady = false;
	}
}

static void roamerUpdateTargetPosition(Enemy* e, Scene* s, float dt)
{
	LargeRoamer* r = &B(e)->roamer;
	if (!e->target || !e->slot)
		return;
	r->retargetPositionTimer -= dt;
	if (!(r->retargetPositionTimer <= 0))
		return;
	r->retargetPositionTimer = r->retargetPositionDelay;
	if (slotIsBlockedFor(e->slot, s, e))
		roamerChangeSlot(e, s);
	if (!e->slot) {
		setSeekDestination(e, false, 0, 0);
		return;
	}
	Vec3 v = slotPosition(e->slot, s, e);
	if (dist2(pos(e).x, pos(e).y, v.x, v.y) > 25)
		setSeekDestination(e, true, v.x, v.y);
}

static void roamerUpdateStandstill(Enemy* e, float dt)
{
	LargeRoamer* r = &B(e)->roamer;
	if (roamerIsStandstillActive(r)) {
		r->standstillActiveTimer -= dt;
	} else if (dist2(r->standstillPos[0], r->standstillPos[1], pos(e).x, pos(e).y) <= 4.0f * 4.0f) {
		r->standstillDetectionTimer += dt;
		if (r->standstillDetectionTimer >= 0.25f && e->target) {
			r->standstillActiveTimer = 3.0f;
			r->standstillSlot = r->previousValidSlot;
			r->retargetPlayerTimer = 0;
			r->retargetSlotTimer = 0;
			r->retargetPositionTimer = 0;
		}
	} else {
		r->standstillDetectionTimer = 0;
	}
	if (!roamerIsStandstillActive(r)) {
		r->standstillPositionRefreshTimer += dt;
		if (r->standstillPositionRefreshTimer >= 0.5f) {
			r->standstillPos[0] = pos(e).x;
			r->standstillPos[1] = pos(e).y;
			r->standstillPositionRefreshTimer = 0;
		}
	}
}

static void roamerStartRoaming(Enemy* e, Scene* s)
{
	LargeRoamer* r = &B(e)->roamer;
	bossUpdateTarget(e, s);
	play(e, getIdleAnim(&e->c));
	if (e->hasSeekDestination)
		return;
	if (!e->target) {
		r->retargetPlayerTimer = 0;
		roamerUpdateTargetPlayer(e, s, 0);
	} else if (r->facePlayer) {
		charTurnToFace(&e->c, &e->target->c.obj);
	}
	if (!e->slot)
		r->retargetSlotTimer = 0;
	roamerUpdateTargetSlot(e, s, 0);
	if (!e->hasSeekDestination) {
		r->retargetPositionTimer = 0;
		roamerUpdateTargetPosition(e, s, 0);
	}
}

static void roamerUpdateRoaming(Enemy* e, Scene* s, float dt, float speed, float accel)
{
	LargeRoamer* r = &B(e)->roamer;
	Character* c = C(e);
	roamerUpdateTargetPlayer(e, s, dt);
	roamerUpdateTargetSlot(e, s, dt);
	roamerUpdateTargetPosition(e, s, dt);
	roamerUpdateStandstill(e, dt);
	Vec3 pc = c->col.correction, cc = c->col.camera;
	if (e->hasSeekDestination && (pc.x != 0 || pc.y != 0 || cc.x != 0 || cc.y != 0)) {
		Player* t = e->target;
		if (t) {
			Vec3 tp = t->c.obj.pos;
			float vx = e->seekDestination[0], vy = e->seekDestination[1];
			if (pc.x != 0)
				vx = pc.x > 0 ? fmaxf(vx, tp.x) : fminf(vx, tp.x);
			else if (cc.x != 0)
				vx = cc.x > 0 ? fmaxf(vx, tp.x) : fminf(vx, tp.x);
			if (pc.y != 0)
				vy = pc.y > 0 ? fmaxf(vy, tp.y) : fminf(vy, tp.y);
			else if (cc.y != 0)
				vx = cc.x > 0 ? fmaxf(vx, tp.x) : fminf(vx, tp.x); // (the game's: X again)
			if ((vx != e->seekDestination[0] || vy != e->seekDestination[1]) && dist2(pos(e).x, pos(e).y, vx, vy) > 25)
				setSeekDestination(e, true, vx, vy);
		} else {
			r->retargetPlayerTimer = 0;
		}
	}
	if (c->turningAround)
		return;
	if (e->hasSeekDestination) {
		float dx = e->seekDestination[0] - pos(e).x, dy = e->seekDestination[1] - pos(e).y;
		normalize(&dx, &dy); // (NormalizedOrZero)
		walkInDirection(e, dx, dy, speed, accel, !r->facePlayer && !c->cls->turnAnim[0]);
		if (hasReachedSeekDestination(e))
			setSeekDestination(e, false, 0, 0);
		return;
	}
	if (!animIs(e, getIdleAnim(c))) {
		play(e, getIdleAnim(c));
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
	}
}

// ---- Boss ----

// A summon's fields (LvlBoss repeats hpRatio, cooldown (2 floats), once and group: five words each).
static float summonHPRatio(const LvlBoss* d, int i) { return (&d->summonHPRatio0)[i * 5]; }
static Range summonCooldown(const LvlBoss* d, int i) { return (Range){ (&d->summonHPRatio0)[i * 5 + 1], (&d->summonHPRatio0)[i * 5 + 2] }; }
static bool summonOnce(const LvlBoss* d, int i) { return ((const int32_t*)&d->summonHPRatio0)[i * 5 + 3] != 0; }
static int summonGroup(const LvlBoss* d, int i) { return ((const int32_t*)&d->summonHPRatio0)[i * 5 + 4]; }

static float findClosestSummonHPRatio(Enemy* e)
{
	const LvlBoss* d = BD(e);
	float r = hpRatio(e), best = 1;
	for (int i = 0; i < d->summonCount; i++) {
		float h = summonHPRatio(d, i);
		if (r <= h && h <= best)
			best = h;
	}
	return best;
}

static void shuffleInts(Scene* s, const char* site, int* list, int count)
{
	for (int n = count - 1; n > 0; n--) {
		int k = sceneRandomInt(s, site, 0, n);
		int v = list[k];
		list[k] = list[n];
		list[n] = v;
	}
}

static const LevelGroups* gBossGroups;

void enemySetBossGroups(const LevelGroups* groups) { gBossGroups = groups; }

static int poolFor(const Scene* s, int levelIndex)
{
	for (int k = 0; k < s->poolCount; k++)
		if (s->pools[k].sceneObject == levelIndex)
			return k;
	return -1;
}

// Boss.TrySpawnSummon
static bool trySpawnSummon(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	int gi = summonGroup(d, b->summonOptions[b->summonIndex]);
	if (!gBossGroups || gi < 0 || gi >= gBossGroups->groupCount || b->activeSummonCount >= d->summonMaxCount)
		return false;
	const LvlGroup* g = &gBossGroups->groups[gi];
	int valid = 0;
	for (int i = 0; i < g->memberCount; i++)
		if (sceneLevelObject(s, gBossGroups->members[g->firstMember + i]))
			valid++;
	if (b->activeSummonCount + valid <= d->summonMaxCount) {
		// GameObjectPoolManager.SpawnInstancedGroup: a pooled copy of each member, where it was placed.
		for (int i = 0; i < g->memberCount; i++) {
			int idx = gBossGroups->members[g->firstMember + i];
			SceneObject* src = sceneLevelObject(s, idx);
			if (!src)
				continue;
			SceneObject* o = sceneSpawnPooled(s, poolFor(s, idx), src->initialPos);
			if (o && b->activeSummonCount < BOSS_MAX_SUMMONS)
				b->activeSummons[b->activeSummonCount++] = o;
		}
		return true;
	}
	int members[32], n = 0;
	for (int i = 0; i < g->memberCount && n < 32; i++)
		if (sceneLevelObject(s, gBossGroups->members[g->firstMember + i]))
			members[n++] = gBossGroups->members[g->firstMember + i];
	shuffleInts(s, "Helpers.Shuffle", members, n);
	int room = d->summonMaxCount - b->activeSummonCount;
	for (int i = 0; i < room && i < n; i++) {
		SceneObject* src = sceneLevelObject(s, members[i]);
		SceneObject* o = sceneSpawnPooled(s, poolFor(s, members[i]), src->initialPos);
		if (o && b->activeSummonCount < BOSS_MAX_SUMMONS)
			b->activeSummons[b->activeSummonCount++] = o;
	}
	return true;
}

// Boss.UpdateSummons
static void updateSummons(Enemy* e, Scene* s, float dt)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	for (int i = b->activeSummonCount - 1; i >= 0; i--)
		if (!b->activeSummons[i]->active) {
			memmove(&b->activeSummons[i], &b->activeSummons[i + 1], (size_t)(b->activeSummonCount - i - 1) * sizeof(SceneObject*));
			b->activeSummonCount--;
		}
	float before = b->summonHPRatio;
	b->summonHPRatio = findClosestSummonHPRatio(e);
	if (b->summonHPRatio != before) {
		b->summonOptionCount = 0;
		for (int i = 0; i < d->summonCount; i++)
			if (summonHPRatio(d, i) == b->summonHPRatio)
				b->summonOptions[b->summonOptionCount++] = i;
		b->summonOnceCompleted = false;
		if (b->summonOptionCount > 0) {
			shuffleInts(s, "Boss.UpdateSummons", b->summonOptions, b->summonOptionCount);
			b->summonIndex = 0;
		}
	}
	if (b->summonOptionCount <= 0)
		return;
	b->summonCooldownTimer -= dt;
	if (!(b->summonCooldownTimer <= 0) || b->summonOnceCompleted)
		return;
	int option = b->summonOptions[b->summonIndex];
	if (!trySpawnSummon(e, s))
		return;
	if (summonOnce(d, option)) {
		b->summonOnceCompleted = true;
		b->summonCooldownTimer = sceneRandomFloat(s, "Boss.UpdateSummons", d->initialSummonCooldown.min,
		                                          d->initialSummonCooldown.max);
		return;
	}
	Range cd = summonCooldown(d, option);
	b->summonCooldownTimer = sceneRandomFloat(s, "Boss.UpdateSummons", cd.min, cd.max);
	if (++b->summonIndex >= b->summonOptionCount) {
		shuffleInts(s, "Boss.UpdateSummons", b->summonOptions, b->summonOptionCount);
		b->summonIndex = 0;
	}
}

// Boss.CleanupSpawnedObjects
static void cleanupSpawnedObjects(Enemy* e, Scene* s, bool kill)
{
	struct BossState* b = B(e);
	for (int i = b->activeSummonCount - 1; i >= 0; i--) {
		SceneObject* o = b->activeSummons[i];
		if (!o->active)
			continue;
		if (kill && o->kind == OBJ_ENEMY && o->visibleOnScreen) {
			Enemy* se = (Enemy*)o;
			if (!isKO(se) && !isInStateKO(&se->c))
				changeState(se, s, KO_STATE); // Enemy.Kill
		} else if (o->kind == OBJ_ENEMY) {
			despawn((Enemy*)o, s);
		}
	}
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind == OBJ_PROJECTILE && o->active && ((Projectile*)o)->owner == &e->c.obj)
			projectileKillOrDespawn((Projectile*)o, s, kill && o->visibleOnScreen); // (Kill / Despawn)
	}
	b->activeSummonCount = 0;
}

static bool canUpdateSummons(const Enemy* e)
{
	return e->c.state != BOSS_INTRO && e->c.state != BOSS_OUTRO && !charIsDead(&e->c);
}

static bool isBossDeathCompleted(const Enemy* e)
{
	return e->boss->deathState == BOSS_DEATH_POST_WAIT && e->boss->deathWaitTimer >= BD(e)->bossPostDeathWaitDuration;
}

static bool allBossesKO(const Scene* s)
{
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		if (o->kind == OBJ_ENEMY && ((const Enemy*)o)->boss && o->active && !charIsDead(&((const Enemy*)o)->c))
			return false;
	}
	return true;
}

// Boss.GetAverageBossHPRatio: the counted bosses' still standing (0 if none). (IsBossDeathCounted: every boss's
// outside survival.)
static float averageBossHPRatio(const Scene* s)
{
	float sum = 0;
	int n = 0;
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		const Enemy* e = (const Enemy*)o;
		if (o->kind == OBJ_ENEMY && e->boss && o->active && !charIsDead(&e->c)) {
			sum += e->c.maxHP == 0 ? 0 : (float)e->c.hp / (float)e->c.maxHP;
			n++;
		}
	}
	return n == 0 ? 0 : sum / (float)n;
}

static bool allBossesDeathCompleted(const Scene* s)
{
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		if (o->kind == OBJ_ENEMY && ((const Enemy*)o)->boss && o->active && !isBossDeathCompleted((const Enemy*)o))
			return false;
	}
	return true;
}

// Boss.StopIntro: the cutscene's stand-in goes away and the boss comes alive.
static void stopIntro(Enemy* e, Scene* s)
{
	SceneObject* o = sceneFindByName(s, BD(e)->introCutsceneObjectName);
	if (o && o->kind == OBJ_BASICANIM)
		sceneSetActive(s, o, false);
	charResumeAnimation(&e->c);
	// ComputeBossMaxHP: nothing more for one player on normal difficulty (MaxHPGainPerAdditionalPlayer per extra
	// player, and one more on hard, aren't ported). (The boss bar's message is the HUD's.)
	e->c.hp = e->c.maxHP;
	B(e)->hudStarted = true; // (HasBossBar: message 80, Started, for the HUD)
	sceneBroadcast(s, &e->c.obj, MSG_BOSS_STARTED, &e->c.obj);
}

bool enemyBossHUDStarted(const Enemy* e) { return e->boss && e->boss->hudStarted; }
const char* enemyBossHUDName(const Enemy* e) { return e->boss ? e->boss->d->hudName : ""; }

// ---- BossHenchman: patterns and reactions ----

static int grudgeHitCount(const Enemy* e) { return isEnraged(e) ? BD(e)->grudgeHitCountEnraged : BD(e)->grudgeHitCountNormal; }

static bool isGrudgeReactionAvailable(const Enemy* e)
{
	const struct BossState* b = e->boss;
	if (b->grudgeHitReceivedCount >= grudgeHitCount(e) && b->grudgeTimer > 0)
		return b->reactionCooldownTimer <= 0;
	return false;
}

static bool isProximityReactionAvailable(const Enemy* e)
{
	const struct BossState* b = e->boss;
	return b->proximityReactionReady && b->proximityNearbyCount > 0 && b->reactionCooldownTimer <= 0;
}

static float roamMaxDuration(const Enemy* e) { return isEnraged(e) ? BD(e)->roamMaxDurationEnraged : BD(e)->roamMaxDurationNormal; }

static bool isRoamTimedOut(const Enemy* e)
{
	float m = roamMaxDuration(e);
	return m > 0 && e->boss->roamer.timer >= m;
}

static int specialAttackRepeatCount(const Enemy* e)
{
	return isEnraged(e) ? BD(e)->specialAttackRepeatCountEnraged : BD(e)->specialAttackRepeatCountNormal;
}

static bool isGrudgeAgainstMultiplePlayers(const Enemy* e, const Scene* s)
{
	return s->playerCount >= BD(e)->grudgeReactionSuperSpecialMinPlayers;
}

static void changePattern(Enemy* e, int pattern)
{
	struct BossState* b = B(e);
	bool changed = b->currentPattern != pattern;
	b->currentPattern = pattern;
	switch (pattern) {
	case PATTERN_ROAM:
		b->reactionCooldownTimer = 0;
		b->roamer.timer = 0; // LargeRoamer.PreStart
		b->roamer.attackReady = false;
		b->teamUpPreparing = false;
		break;
	case PATTERN_SPECIAL_ATTACK:
		if (changed)
			b->specialAttackRepeatCounter = 0;
		b->specialCurrent = 0;
		break;
	}
}

static void startAction(Enemy* e, Scene* s, uint8_t action);
static void startSuperSpecial(Enemy* e, Scene* s);

// Bebop.IsChargeReady: no Rocksteady on this stage.
static bool isChargeReady(const Enemy* e)
{
	(void)e;
	return true;
}

// Bebop.SelectSpecial
static void selectSpecial(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	double r = sceneRandomDouble(s, "Bebop.SelectSpecial");
	int total = d->specialBlastRandomWeight + d->specialChargeRandomWeight;
	float k = (float)d->specialBlastRandomWeight / (float)(total > 1 ? total : 1);
	b->specialCurrent = r < (double)k ? ACTION_BLAST : ACTION_CHARGE;
	if (b->specialRandomPrevious == b->specialCurrent && b->specialRandomDuplicateCounter >= d->specialMaxRandomDuplicates)
		b->specialCurrent = b->specialCurrent == ACTION_CHARGE ? ACTION_BLAST : ACTION_CHARGE;
	if (b->specialCurrent == ACTION_CHARGE && !isChargeReady(e))
		b->specialCurrent = ACTION_BLAST;
}

static void startSpecial(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	if (b->specialCurrent != 0) {
		startAction(e, s, b->specialCurrent);
		b->specialAttackRepeatCounter++;
	} else {
		changePattern(e, PATTERN_ROAM);
	}
}

static void startProximityReaction(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	b->reactionCooldownTimer = BD(e)->reactionCooldown;
	int k = sceneRandomInt(s, "BossHenchman.StartProximityReaction", 0, b->proximityNearbyCount - 1);
	setTarget(e, s, b->proximityNearby[k]);
	startAction(e, s, ACTION_STANDARD_ATTACK);
}

static void onStartedGrudgeReaction(Enemy* e)
{
	struct BossState* b = B(e);
	b->grudgeReactionActive = true;
	b->reactionCooldownTimer = BD(e)->reactionCooldown;
	b->grudgeHitReceivedCount = 0;
	b->grudgeTimer = 0;
}

static void startGrudgeReaction(Enemy* e, Scene* s)
{
	onStartedGrudgeReaction(e);
	if (isGrudgeAgainstMultiplePlayers(e, s) && BD(e)->canDoSuperSpecialAttackAsGrudgeReaction)
		startSuperSpecial(e, s);
	else
		startAction(e, s, ACTION_STANDARD_ATTACK);
}

static void startPostGrudgeReaction(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	if (isGrudgeAgainstMultiplePlayers(e, s) && BD(e)->canDoSuperSpecialAttackAsPostGrudgeReaction) {
		startSuperSpecial(e, s);
	} else if (b->currentPattern != PATTERN_SUPER_SPECIAL_ATTACK || BD(e)->canPostGrudgeSpecialOverrideSuperSpecial) {
		changePattern(e, PATTERN_SPECIAL_ATTACK);
		selectSpecial(e, s);
		startSpecial(e, s);
	}
}

// Bebop.StartSuperSpecial
static void startSuperSpecial(Enemy* e, Scene* s)
{
	startAction(e, s, BD(e)->disableLaserFrenzy ? ACTION_BLAST : ACTION_LASER_FRENZY);
}

// BossHenchman.TryStartAttack
static bool bossTryStartAttack(Enemy* e)
{
	struct BossState* b = B(e);
	if (!isReadyToAttack(e))
		return false;
	switch (b->currentPattern) {
	case PATTERN_ROAM:
		if (!b->roamer.attackReady) {
			if (!isRoamTimedOut(e) && !isGrudgeReactionAvailable(e))
				return isProximityReactionAvailable(e);
			return true;
		}
		return false;
	default:
		return true;
	}
}

// Enemy.CanDoBehavior
static bool canDoBehavior(const Enemy* e) { return !charIsDead(&e->c) && !charIsFrozen(&e->c); }

// BossHenchman.SelectAttack
static void bossSelectAttack(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	if (!canDoBehavior(e))
		return;
	switch (b->currentPattern) {
	case PATTERN_ROAM:
		if (isProximityReactionAvailable(e))
			startProximityReaction(e, s);
		else if (isGrudgeReactionAvailable(e))
			startGrudgeReaction(e, s);
		break;
	case PATTERN_SPECIAL_ATTACK:
		if (b->specialCurrent == 0) {
			selectSpecial(e, s);
			b->specialRandomPrevious = b->specialCurrent; // (then always counted as a duplicate)
			if (b->specialRandomPrevious == b->specialCurrent)
				b->specialRandomDuplicateCounter++;
			else
				b->specialRandomDuplicateCounter = 0;
		}
		startSpecial(e, s);
		break;
	case PATTERN_SUPER_SPECIAL_ATTACK:
		startSuperSpecial(e, s);
		break;
	}
}

static void detectPlayersInProximity(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	b->proximityNearbyCount = 0;
	Rect zone = rectOffset(BD(e)->proximityReactionZone, (int)pos(e).x, (int)pos(e).y);
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		const Character* pc = &p->c;
		Rect r = { pc->box.x + (int)pc->obj.pos.x, pc->box.y + (int)pc->obj.pos.y, pc->box.w, pc->box.h };
		if (!charIsDead(pc) && !pc->cvt->isInStateKO(pc) && pc->obj.visibleOnScreen && rectIntersects(r, zone))
			b->proximityNearby[b->proximityNearbyCount++] = p;
	}
}

static void updateProximity(Enemy* e, Scene* s, float dt)
{
	struct BossState* b = B(e);
	detectPlayersInProximity(e, s);
	if (b->proximityNearbyCount > 0) {
		b->proximityActivateTimer += dt;
		b->proximityClearTimer = 0;
		if (b->proximityActivateTimer > BD(e)->proximityReactionActivateDelay)
			b->proximityReactionReady = true;
	} else {
		b->proximityClearTimer += dt;
		if (b->proximityClearTimer >= BD(e)->proximityClearDelay) {
			b->proximityActivateTimer = 0;
			b->proximityReactionReady = false;
		}
	}
}

// ---- Hops ----

static float hopDuration(const Enemy* e, bool far)
{
	float n = BD(e)->hopDuration;
	if (isEnraged(e))
		n /= fmaxf(BD(e)->enragedMovementSpeedFactor, 0.01f);
	if (far)
		n *= FAR_HOP_DURATION_SCALE_FACTOR;
	return n;
}

static float hopIntensity(const Enemy* e, bool far) { return BD(e)->hopIntensity * (far ? FAR_HOP_INTENSITY_SCALE_FACTOR : 1.0f); }

// MathHelper.CatmullRom (FNA)
static float catmullRom(float v1, float v2, float v3, float v4, float amount)
{
	double sq = (double)(amount * amount);
	double cu = sq * (double)amount;
	return (float)(0.5 * (2.0 * (double)v2 + (double)((v3 - v1) * amount) +
	                      (2.0 * (double)v1 - 5.0 * (double)v2 + 4.0 * (double)v3 - (double)v4) * sq +
	                      (3.0 * (double)v2 - (double)v1 - 3.0 * (double)v3 + (double)v4) * cu));
}

static void tweenTick(SplineTween* t, float dt)
{
	t->timer += dt;
	if (t->duration != 0) {
		float k = t->timer / t->duration;
		t->progress = k < 0 ? 0 : k > 1 ? 1 : k;
	} else {
		t->progress = 1;
	}
	t->pos = (Vec3){ catmullRom(t->control.x, t->start.x, t->end.x, t->control.x, t->progress),
	                 catmullRom(t->control.y, t->start.y, t->end.y, t->control.y, t->progress),
	                 catmullRom(t->control.z, t->start.z, t->end.z, t->control.z, t->progress) };
}

static void tweenStart(SplineTween* t, Vec3 start, Vec3 end, Vec3 control, float duration)
{
	t->start = start;
	t->end = end;
	t->control = control;
	t->timer = 0;
	t->duration = duration;
	tweenTick(t, 0);
}

static bool tweenFinished(const SplineTween* t) { return t->progress >= 1; }

// BossHenchman.FindValidHopDestination: down toward the attack area's center until there's floor (keeping the
// first spot's X and Y, as the game does).
static Vec3 findValidHopDestination(Enemy* e, Scene* s, float x, float y)
{
	Vec3 v = { x, y, 0 };
	float cx, cy;
	attackPositionCenter(e, &cx, &cy);
	float dx = (float)signi(cx - x), dy = (float)signi(cy - y);
	const LvlBoss* d = BD(e);
	for (int n = 50; n > 0; n--) {
		uint16_t flags;
		bool empty;
		int16_t h = physicsFindFloor(s->map, e->c.box, x, y, &flags, &empty);
		if (empty) {
			h = 0;
			flags = PLAYFIELD_FLAG_FLOOR;
		}
		if ((flags & PLAYFIELD_FLAG_FLOOR) && h < 32767) {
			v.z = h;
			return v;
		}
		x += dx * 8.0f;
		y += dy * 8.0f;
		if (y < fminf(d->attackPositionTopLeft[1], d->attackPositionTopRight[1]) &&
		    y > fmaxf(d->attackPositionBottomLeft[1], d->attackPositionBottomRight[1]))
			return pos(e);
	}
	return pos(e);
}

static void startHopState(Enemy* e, Scene* s, uint8_t nextAction)
{
	B(e)->hopNextAction = nextAction;
	changeState(e, s, HENCH_HOP);
}

static void startHop2D(Enemy* e, Scene* s, uint8_t nextAction, float x, float y)
{
	struct BossState* b = B(e);
	b->isHop3D = false;
	Vec3 v = findValidHopDestination(e, s, x, y);
	Vec3 p = pos(e);
	float dx = p.x - v.x, dy = p.y - v.y, dz = p.z - v.z;
	bool far = dx * dx + dy * dy + dz * dz >= FAR_HOP_DISTANCE_SQUARED;
	tweenStart(&b->hop, p, v, (Vec3){ v.x, v.y, p.z - hopIntensity(e, far) }, hopDuration(e, far));
	startHopState(e, s, nextAction);
}

static void chargeAttackPosition(Enemy* e, bool preventCornering, float* outX, float* outY);
static void onHopEnd(Enemy* e, Scene* s);

static void startHopToCharge(Enemy* e, Scene* s, bool preventCornering)
{
	float x, y;
	chargeAttackPosition(e, preventCornering, &x, &y);
	if (sqrtf(dist2(x, y, pos(e).x, pos(e).y)) <= 32) {
		B(e)->hopNextAction = ACTION_CHARGE;
		onHopEnd(e, s);
	} else {
		startHop2D(e, s, ACTION_CHARGE, x, y);
	}
}

// Bebop.StartHopToBlast
static void startHopToBlast(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	float x, y;
	chargeAttackPosition(e, false, &x, &y);
	if (sqrtf(dist2(x, y, pos(e).x, pos(e).y)) <= 32) {
		b->blastStartPosition[0] = pos(e).x;
		b->blastStartPosition[1] = pos(e).y;
		b->hopNextAction = isChargeReady(e) ? ACTION_CHARGE : ACTION_STANDARD_ATTACK;
		onHopEnd(e, s);
	} else {
		b->blastStartPosition[0] = x;
		b->blastStartPosition[1] = y;
		startHop2D(e, s, ACTION_BLAST, x, y);
	}
}

static void stopHop(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	if (b->hopFinished)
		return;
	scenePlaySound(s, F(e)->landSound);
	c->canBePushedBack = true;
	c->canPushbackBeMirrored = true;
	c->collisionMask |= COL_PLAYFIELD;
	c->displacementEnabled = true;
	c->speed.x = 0;
	c->maxSpeed.x = 0;
	sceneInvalidate(s, &c->obj);
	spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
	b->hopFinished = true;
}

// Bebop.OnHopEnd, then BossHenchman's
static void onHopEnd(Enemy* e, Scene* s)
{
	uint8_t next = B(e)->hopNextAction;
	if (next == ACTION_BLAST)
		changeState(e, s, BEBOP_BLAST);
	if (next == ACTION_CHARGE)
		changeState(e, s, HENCH_CHARGE);
	else if (!e->c.stateChanged)
		changeState(e, s, ENEMY_IDLE);
}

static bool chargeAttackSide(Enemy* e, float left, float right, bool preventCornering)
{
	Vec3 p = pos(e);
	bool flag = fabsf(p.x - left) < fabsf(p.x - right);
	if (preventCornering && e->target && fabsf((flag ? left : right) - e->target->c.obj.pos.x) < 96)
		flag = !flag;
	return flag;
}

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }

static void chargeAttackPosition(Enemy* e, bool preventCornering, float* outX, float* outY)
{
	const LvlBoss* d = BD(e);
	Vec3 p = pos(e);
	float y = parisClamp(e->target ? e->target->c.obj.pos.y : p.y, fminf(d->attackPositionTopLeft[1], d->attackPositionTopRight[1]),
	                     fmaxf(d->attackPositionBottomLeft[1], d->attackPositionBottomRight[1]));
	float kl = parisClamp((y - d->attackPositionTopLeft[1]) / fmaxf(d->attackPositionBottomLeft[1] - d->attackPositionTopLeft[1], 1), 0, 1);
	float kr = parisClamp((y - d->attackPositionTopRight[1]) / fmaxf(d->attackPositionBottomRight[1] - d->attackPositionTopRight[1], 1), 0, 1);
	float l = lerpf(d->attackPositionTopLeft[0], d->attackPositionBottomLeft[0], kl);
	float r = lerpf(d->attackPositionTopRight[0], d->attackPositionBottomRight[0], kr);
	*outX = chargeAttackSide(e, l, r, preventCornering) ? l : r;
	*outY = y;
}

// ---- Actions ----

static void applyInterruptedAttackCooldown(Enemy* e, const Scene* s)
{
	e->attackCooldownTimer = fminf(e->attackCooldownTimer, BD(e)->actionInterruptCooldown[s->difficulty]);
}

// Bebop.StartAction, then BossHenchman's
static void startAction(Enemy* e, Scene* s, uint8_t action)
{
	struct BossState* b = B(e);
	enemyReleaseCurrentSlot(e, s);
	switch (action) {
	case ACTION_LASER_FRENZY:
		changeState(e, s, BEBOP_LASER_FRENZY);
		return;
	case ACTION_BLAST:
		startHopToBlast(e, s);
		return;
	case ACTION_STANDARD_ATTACK:
		bossUpdateTarget(e, s);
		if (!b->roamer.attackReady && e->target) {
			enemyAcquireSlot(e, s, getClosestSlot(e, s, SLOT_ATTACK, NULL));
			b->roamer.retargetPositionTimer = 0;
			e->currentAttackReach = charGetAttackReach(&e->c, b->standardAttack);
			b->roamer.attackReady = true;
			Vec3 v = e->slot ? slotPosition(e->slot, s, e) : (Vec3){ 0, 0, 0 };
			if (e->target && e->slot && isTargetInAttackRange(e, v.x, v.y))
				changeState(e, s, HENCH_STANDARD_ATTACK);
			else if (e->c.state != HENCH_ROAMING)
				changeState(e, s, HENCH_ROAMING);
		} else {
			changeState(e, s, HENCH_STANDARD_ATTACK);
		}
		break;
	case ACTION_CHARGE:
		bossUpdateTarget(e, s);
		startHopToCharge(e, s, b->grudgeReactionActive);
		break;
	case ACTION_TAUNT:
		changeState(e, s, HENCH_TAUNT);
		break;
	}
}

static void stopAction(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	if (!isGrudgeReactionAvailable(e))
		applyNormalAttackCooldown(e, s);
	switch (b->currentPattern) {
	case PATTERN_ROAM:
		b->standardAttackCount++;
		if (b->standardAttackCount >= d->roamAttackCountBeforeSpecial && d->roamAttackCountBeforeSpecial > 0) {
			changePattern(e, PATTERN_SPECIAL_ATTACK);
			b->standardAttackCount = 0;
		} else if (b->standardAttackCount >= d->superSpecialAttackNormalRequirement && d->superSpecialAttackNormalRequirement > 0) {
			changePattern(e, PATTERN_SUPER_SPECIAL_ATTACK);
			b->standardAttackCount = 0;
		} else {
			changePattern(e, PATTERN_ROAM);
		}
		break;
	case PATTERN_SPECIAL_ATTACK: {
		int repeat = specialAttackRepeatCount(e);
		if (b->specialAttackRepeatCounter < repeat && repeat > 0 && !isGrudgeReactionAvailable(e)) {
			e->attackCooldownTimer = d->specialActionRepeatCooldown[s->difficulty];
			break;
		}
		b->specialCurrent = 0;
		b->specialAttackRepeatCounter = 0;
		b->specialAttacksCompleted++;
		int req = d->superSpecialAttackRequirement; // (no random requirement on this boss)
		if (b->specialAttacksCompleted >= req && req > 0) {
			b->specialAttacksCompleted = 0;
			changePattern(e, PATTERN_SUPER_SPECIAL_ATTACK);
		} else {
			changePattern(e, PATTERN_ROAM);
		}
		break;
	}
	case PATTERN_SUPER_SPECIAL_ATTACK:
		changePattern(e, PATTERN_ROAM);
		break;
	}
}

static bool handleTaunt(Enemy* e, Scene* s)
{
	if (B(e)->tauntReadyTimer > 0) {
		startAction(e, s, ACTION_TAUNT);
		return true;
	}
	return false;
}

// ---- States ----

static void bossStateIntro(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		charStopAnimation(&e->c);
		break;
	case STEP_TICK:
		changeState(e, s, ENEMY_IDLE); // OnIntroDone (BossHenchman: then back to roaming)
		changePattern(e, PATTERN_ROAM);
		break;
	case STEP_DESTRUCTOR:
		stopIntro(e, s);
		e->c.canBeHurt = true;
		break;
	}
}

// Boss.StateOutro
static void bossStateOutro(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		e->c.canBeHurt = false;
		e->c.canDoDamage = false;
		SceneObject* o = sceneFindByName(s, BD(e)->outroCutsceneObjectName);
		if (o)
			sceneSetActive(s, o, true);
		break;
	}
	case STEP_TICK: {
		if (b->sentCompletionScreenRequest)
			break;
		SceneObject* o = sceneFindByName(s, BD(e)->outroCutsceneObjectName);
		bool playing = o && o->kind == OBJ_CUTSCENE && o->active && ((CutscenePlayer*)o)->state != 2;
		if (!playing) {
			b->sentCompletionScreenRequest = true;
			// ShowLevelCompletion: the HUD's completion screen, then the post-credit cutscene.
			s->levelCompletionRequested = true;
			s->postCreditCutscene = BD(e)->postCreditCutsceneObjectName;
		}
		break;
	}
	}
}

// BossHenchman.StateIdle around Boss's, around Enemy's
static void bossStateIdle(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_TICK: {
		const char* idle = getIdleAnim(c);
		if (!c->turningAround && (!animIs(e, idle) || (isEnraged(e) && c->anim.playSpeed != BD(e)->enragedMovementSpeedFactor)))
			charPlayAnimation(c, idle, false, enragedFactor(e));
		if (b->currentPattern == PATTERN_ROAM) {
			changeState(e, s, HENCH_ROAMING);
			return;
		}
		if (handleTaunt(e, s))
			return;
		break;
	}
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		break;
	}
	baseStateIdle(e, s, step, dt);
	// Boss.StateIdle
	if (step == STEP_TICK) {
		if (!c->turningAround)
			bossUpdateTarget(e, s);
		charTurnToFace(c, e->target ? &e->target->c.obj : NULL); // (ShouldFaceTargetOnIdle)
		if (bossTryStartAttack(e))
			bossSelectAttack(e, s);
	}
}

static void henchStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		roamerStartRoaming(e, s);
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_TICK: {
		if (isRoamTimedOut(e) && b->currentPattern == PATTERN_ROAM)
			changePattern(e, PATTERN_SPECIAL_ATTACK);
		if (isGrudgeReactionAvailable(e)) {
			startGrudgeReaction(e, s);
			break;
		}
		if (handleTaunt(e, s))
			break;
		if (bossTryStartAttack(e)) {
			bossSelectAttack(e, s);
			break;
		}
		if (b->roamer.attackReady && e->target && e->slot) {
			Vec3 v = slotPosition(e->slot, s, e);
			if (isTargetInAttackRange(e, v.x, v.y)) {
				setSeekDestination(e, false, 0, 0);
				changeState(e, s, HENCH_STANDARD_ATTACK);
				break;
			}
		}
		float f = enragedFactor(e);
		roamerUpdateRoaming(e, s, dt, c->cls->walkSpeed * f * 1.0f, c->cls->walkAcceleration * f * 1.0f);
		if (e->hasSeekDestination) {
			if (isEnraged(e))
				bossSetAnimationSpeed(e, c->anim.playSpeed * BD(e)->enragedMovementSpeedFactor);
			if (e->target) {
				float n = dist2(pos(e).x, pos(e).y, e->target->c.obj.pos.x, e->target->c.obj.pos.y);
				if (F(e)->alwaysFaceTargetDist < 0 || n < e->alwaysFaceTargetDistSqr)
					charTurnToFace(c, &e->target->c.obj);
			}
		} else {
			bossSetAnimationSpeed(e, f);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		stopWalk(e);
		break;
	}
}

static void henchStateTaunt(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->speed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		play(e, BD(e)->tauntAnim);
		b->stateTimeElapsed = 0;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		if (c->anim.finished)
			changeState(e, s, ENEMY_IDLE);
		else if (isGrudgeReactionAvailable(e))
			startGrudgeReaction(e, s);
		break;
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		b->tauntCooldownTimer = BD(e)->tauntCooldown;
		b->tauntReadyTimer = 0;
		break;
	}
}

static void spawnDustJump(Enemy* e, Scene* s)
{
	FX* fx = fxSpawn(s, gSettings.environmentalVFXPath, (Vec3){ pos(e).x, pos(e).y + 0.1f, pos(e).z });
	if (fx) {
		fxPlay(fx, "DustJump");
		fx->obj.flipped = e->c.speed.x < 0;
	}
}

static void henchStateHop(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		c->canBePushedBack = false;
		c->canPushbackBeMirrored = false;
		b->hopFinished = false;
		c->localTimer = 0;
		if (fabsf(b->hop.start.x - b->hop.end.x) > 32)
			charSetFlipped(c, b->hop.end.x < b->hop.start.x);
		if (has(e, f->jumpAnticAnim)) {
			play(e, f->jumpAnticAnim);
		} else {
			spawnDustJump(e, s);
			play(e, f->jumpUpAnim);
		}
		c->hasArmor = true;
		break;
	case STEP_TICK:
		if (tweenFinished(&b->hop)) {
			if (f->landAnim[0] && animIs(e, f->landAnim)) {
				onHopEnd(e, s);
			} else if (has(e, f->landAnim)) {
				stopHop(e, s);
				play(e, f->landAnim);
			} else {
				onHopEnd(e, s);
			}
			break;
		}
		if (!(f->jumpAnticAnim[0] && animIs(e, f->jumpAnticAnim)))
			tweenTick(&b->hop, dt);
		if (b->hop.progress >= 0.5f && animIs(e, f->jumpUpAnim)) {
			if (has(e, f->jumpPeakAnim))
				play(e, f->jumpPeakAnim);
			else if (has(e, f->jumpFallAnim))
				play(e, f->jumpFallAnim);
		} else if (c->anim.finished) {
			if (f->jumpAnticAnim[0] && animIs(e, f->jumpAnticAnim)) {
				play(e, f->jumpUpAnim);
				spawnDustJump(e, s);
			} else if (f->jumpPeakAnim[0] && animIs(e, f->jumpPeakAnim)) {
				play(e, f->jumpFallAnim);
			}
		}
		charSetPosition(c, b->hop.pos);
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		c->canBeMovedByClientAttack = true;
		stopHop(e, s);
		break;
	}
}

static void henchStateStandardAttack(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (b->grudgeReactionActive)
			c->hasArmor = true;
		c->currentAttack = b->standardAttack;
		b->stateTimeElapsed = 0;
		b->roamer.attackReady = false;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		break;
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		c->hasArmor = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void henchStateCharge(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		c->affectedByPassiveSpeed = false;
		c->currentAttack = b->chargeAttack;
		if (b->chargePreventUpdateTarget) {
			bossUpdateTarget(e, s);
			b->chargePreventUpdateTarget = false;
		}
		charTurnToFace(c, e->target ? &e->target->c.obj : NULL);
		c->hasAttackLoopTimer = false;
		c->accel = (Vec3){ 0, 0, c->accel.z };
		c->speed = (Vec3){ 0, 0, c->speed.z };
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		c->collisionMask |= COL_CAMERA;
		b->stateTimeElapsed = 0;
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		bossSetAnimationSpeed(e, enragedFactor(e));
		if ((charHasCollidedWithPlayfieldOnX(c) || c->col.camera.x != 0) && c->attackState == ATTACK_STATE_DELIVERY) {
			changeState(e, s, HENCH_CHARGE_BOUNCE); // OnChargeHitWall
			return;
		}
		break;
	case STEP_DESTRUCTOR:
		c->affectedByPassiveSpeed = true; // (CanBeAffectedByPlayfieldPassiveSpeed)
		c->canBeMovedByClientAttack = true;
		bossSetAnimationSpeed(e, 1);
		if (c->nextState != HENCH_CHARGE_BOUNCE)
			stopAction(e, s);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void henchStateChargeBounce(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		charSetFlipped(c, pos(e).x < cx);
		c->speed = (Vec3){ c->cls->groundHorizontalBounce.speed * (float)(-charHValue(c)), 0, c->cls->groundVerticalBounce.speed };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ c->cls->groundHorizontalBounce.deceleration, 0, c->cls->gravityAcceleration };
		play(e, BD(e)->chargeImpactAnim);
		scenePlaySound(s, BD(e)->chargeImpactSound);
		sceneCameraShake(s, 3, 3, 0.15f);
		Rect r = { c->box.x + (int)pos(e).x, c->box.y + (int)pos(e).y, c->box.w, c->box.h };
		FX* fx = fxSpawn(s, gSettings.hitVFXPath, (Vec3){ (float)(isFacingRight(e) ? r.x + r.w : r.x), pos(e).y - 0.1f,
		                                                 pos(e).z + c->cls->hitSparkWallOffsetZ });
		if (fx) {
			fxPlay(fx, "Hitsparkwall");
			fx->obj.flipped = c->speed.x < 0;
		}
		b->stateTimeElapsed = 0;
		c->localTimer = 0;
		break;
	}
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		if (onGround(e) && !animIs(e, BD(e)->chargeRecoveryAnim))
			play(e, BD(e)->chargeRecoveryAnim);
		if (animIs(e, BD(e)->chargeRecoveryAnim)) {
			c->localTimer += dt;
			if (c->localTimer >= BD(e)->chargeRecoveryLoopDuration && c->anim.finished)
				changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		break;
	}
}

static void henchStateChargeBackfire(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, c->speed.z };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		b->stateTimeElapsed = 0;
		c->localTimer = 0;
		play(e, BD(e)->chargeRecoveryAnim);
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		c->localTimer += dt;
		if (c->localTimer >= BD(e)->chargeBackfireStunDuration)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

static void bebopStateBlast(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = b->blastAttack;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = animDurationByName(e, b->blastAttack->animLoop);
		charSetFlipped(c, fabsf(b->blastStartPosition[0] - d->attackPositionTopRight[0]) < 32 ||
		                      fabsf(b->blastStartPosition[0] - d->attackPositionBottomRight[0]) < 32);
		if (b->hasBlastFX)
			animatorStop(&b->blastFX);
		b->stateTimeElapsed = 0;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		if (b->hasBlastFX && b->blastFX.finished)
			animatorStop(&b->blastFX);
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		stopAction(e, s);
		if (b->hasBlastFX)
			animatorStop(&b->blastFX);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static int laserFrenzyWaveCount(const Enemy* e)
{
	return isEnraged(e) ? BD(e)->laserFrenzyWaveCountEnraged : BD(e)->laserFrenzyWaveCountNormal;
}

static void bebopStateLaserFrenzy(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = b->laserFrenzyAttack;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = animDurationByName(e, b->laserFrenzyAttack->animLoop) * (float)laserFrenzyWaveCount(e);
		bossUpdateTarget(e, s);
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		bossSetAnimationSpeed(e, enragedFactor(e));
		b->stateTimeElapsed = 0;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		stopAction(e, s);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

// Boss.StateGetUp
static void bossStateGetUp(Enemy* e, Scene* s, int step, float dt)
{
	stateGetUp(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR)
		e->c.hasArmor = true;
	else if (step == STEP_DESTRUCTOR)
		e->c.hasArmor = false;
}

// ---- Death (Boss._bossDeathFSM) ----

static void bossDeathRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);

static void bossDeathChangeState(Enemy* e, Scene* s, uint8_t st)
{
	bossDeathRunState(e, s, B(e)->deathState, STEP_DESTRUCTOR, 0);
	B(e)->deathState = st;
	bossDeathRunState(e, s, st, STEP_CONSTRUCTOR, 0);
}

static void bossDeathStaggering(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ 0, 0, c->cls->jumpGravityAcceleration };
		c->speed = (Vec3){ 0, 0, parisClamp(c->speed.z, 0, c->cls->gravityMaxSpeed) };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->collisionMask |= COL_CAMERA;
		b->deathLanded = false;
		if (!isOnGround(e) && BD(e)->koFallAnim[0] && has(e, BD(e)->koFallAnim))
			play(e, BD(e)->koFallAnim);
		else
			play(e, F(e)->hitstunAnim);
		b->deathShakeTimer = 0;
		break;
	case STEP_TICK:
		if (isOnGround(e) && !b->deathLanded) {
			scenePlaySound(s, BD(e)->bossDeathStaggerStartSound);
			if (F(e)->hitstunAnim[0] && !animIs(e, F(e)->hitstunAnim))
				play(e, F(e)->hitstunAnim);
			float d = BD(e)->bossDeathShakeDuration;
			charStartShake(c, d, BD(e)->bossDeathShakeFrequency, BD(e)->bossDeathShakeAmplitude);
			b->deathShakeTimer = d;
			b->deathLanded = true;
		}
		if (pos(e).z <= -128 && !b->deathLanded) { // (CanDieInPits)
			b->deathShakeTimer = 0;
			b->deathLanded = true;
		}
		if (b->deathLanded) {
			b->deathShakeTimer -= dt;
			if (b->deathShakeTimer <= 0)
				bossDeathChangeState(e, s, BOSS_DEATH_FALLING);
		}
		break;
	case STEP_DESTRUCTOR:
		charStopShake(c);
		break;
	}
}

static void bossDeathFalling(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ d->bossDeathBounceDecelX, 0, c->cls->gravityAcceleration };
		c->speed = (Vec3){ (float)(-charHValue(c)) * d->bossDeathFallImpulseX, 0, d->bossDeathFallImpulseZ };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed * 1.2f };
		if (d->koFallAnim[0] && has(e, d->koFallAnim))
			play(e, d->koFallAnim);
		b->deathBounceCounter = 0;
		break;
	case STEP_POSTTICK:
		if (c->col.correction.z != 0) { // (HasCollidedWithPlayfieldOnZ)
			if (b->deathBounceCounter == 0) {
				s->freezeFrameDuration = 0.1f;
				spawnDustFX(e, s, "Dustjumplanding", "DustjumpfallingBigcharacters", -0.1f);
				scenePlaySound(s, d->koSound);
				play(e, F(e)->koAnim);
				b->shouldPlayKOVO = true;
			}
			sceneCameraShake(s, 3, 3, 0.5f);
			b->deathBounceCounter++;
			if (b->deathBounceCounter >= d->bossDeathBounceCount) {
				bossDeathChangeState(e, s, BOSS_DEATH_POST_WAIT);
			} else {
				float sx = c->speed.x;
				c->speed = (Vec3){ signf(sx) * fminf(fabsf(sx) * fabsf(d->bossDeathBounceVerticalReboundMultiplierX), d->bossDeathFallImpulseX * 3.0f),
				                   0, d->bossDeathBounceVerticalReboundZ / fmaxf((float)b->deathBounceCounter * d->bossDeathBounceVerticalReboundExtraFactor, 1) };
				if (fabsf(c->speed.x) < d->bossDeathBounceVerticalReboundMinSpeedX) {
					int n = signi(c->speed.x);
					if (n == 0)
						n = !(sceneRandomDouble(s, "Boss.BossDeathStateFalling") < 0.5) ? 1 : -1;
					c->speed.x = (float)n * d->bossDeathBounceVerticalReboundMinSpeedX;
				}
			}
		}
		if (pos(e).z <= -128)
			bossDeathChangeState(e, s, BOSS_DEATH_POST_WAIT);
		break;
	}
}

static void bossDeathRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case BOSS_DEATH_STAGGERING: bossDeathStaggering(e, s, step, dt); break;
	case BOSS_DEATH_FALLING:    bossDeathFalling(e, s, step, dt); break;
	default: break;
	}
}

// Boss.StateKO around Enemy.StateKO
static void bossStateKO(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		// Enemy.StateKO
		e->wantsToReleaseCurrentSlot = true;
		charDie(c);
		endEnemyDeathFlash(e);
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		c->accel = (Vec3){ 0, 0, c->accel.z };
		c->speed = (Vec3){ 0, 0, fminf(c->speed.z, 0) };
		c->maxSpeed = (Vec3){ 0, 0, fminf(c->maxSpeed.z, 0) };
		c->hasOverrideDecel = false;
		charEnableFallOffBottomIfKO(c);
		play(e, F(e)->koAnim);
		// Boss
		b->deathWaitTimer = 0;
		b->cleanupApplied = false;
		b->postDeathApplied = false;
		bossDeathChangeState(e, s, BOSS_DEATH_STAGGERING);
		break;
	case STEP_TICK:
		bossDeathRunState(e, s, b->deathState, STEP_TICK, dt);
		if (!b->cleanupApplied && allBossesKO(s)) {
			c->cameraMarginOverrideX = BD(e)->bossDeathCameraBoundsOffsetHorizontal;
			cleanupSpawnedObjects(e, s, true);
			sceneBroadcast(s, &e->c.obj, MSG_BOSS_DEFEATED, &e->c.obj);
			if (gAudioHooks)
				gAudioHooks->stopMusic(1.5f);
			b->cleanupApplied = true;
		}
		if (b->deathState == BOSS_DEATH_POST_WAIT)
			b->deathWaitTimer += dt;
		if (!isBossDeathCompleted(e) || b->postDeathApplied)
			break;
		b->postDeathApplied = true;
		if (BD(e)->midBoss)
			e->isActiveInWave = false;
		if (allBossesDeathCompleted(s) && !BD(e)->midBoss) {
			// GameInfo.CreateLevelCompleteInfo picks the award (and its winner) for the level complete message.
			sceneRandomInt(s, "GameInfo.PickAward", 0, 10);
			sceneRandomInt(s, "GameInfo.PickAwardWinner", 0, s->playerCount - 1);
			sceneBroadcast(s, &e->c.obj, MSG_LEVEL_COMPLETE, NULL);
			changeState(e, s, BOSS_OUTRO);
		}
		break;
	case STEP_POSTTICK:
		bossDeathRunState(e, s, b->deathState, STEP_POSTTICK, dt);
		break;
	case STEP_DESTRUCTOR:
		c->cameraMarginOverrideX = 0;
		// Enemy.StateKO (Revive: bosses can't)
		e->deathFlashState = DEATH_FLASH_NOT_STARTED;
		break;
	}
}

// Enemy.StateKnockdownFall for bosses: no despawning, and the wave keeps them.
static void bossStateKnockdownFall(Enemy* e, Scene* s, int step, float dt)
{
	stateKnockdownFall(e, s, step, dt);
}

static bool bossRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case ENEMY_IDLE:              bossStateIdle(e, s, step, dt); return true;
	case ENEMY_GET_UP:            bossStateGetUp(e, s, step, dt); return true;
	case ENEMY_KO:                bossStateKO(e, s, step, dt); return true;
	case ENEMY_KNOCKDOWN_FALL:    bossStateKnockdownFall(e, s, step, dt); return true;
	case BOSS_INTRO:              bossStateIntro(e, s, step, dt); return true;
	case BOSS_OUTRO:              bossStateOutro(e, s, step, dt); return true;
	case HENCH_ROAMING:           henchStateRoaming(e, s, step, dt); return true;
	case HENCH_TAUNT:             henchStateTaunt(e, s, step, dt); return true;
	case HENCH_HOP:               henchStateHop(e, s, step, dt); return true;
	case HENCH_STANDARD_ATTACK:   henchStateStandardAttack(e, s, step, dt); return true;
	case HENCH_CHARGE:            henchStateCharge(e, s, step, dt); return true;
	case HENCH_CHARGE_BOUNCE:     henchStateChargeBounce(e, s, step, dt); return true;
	case HENCH_CHARGE_BACKFIRE:   henchStateChargeBackfire(e, s, step, dt); return true;
	case HENCH_FRIENDLY_FIRE:
		if (step == STEP_TICK && e->c.anim.finished)
			changeState(e, s, ENEMY_IDLE);
		else if (step == STEP_DESTRUCTOR)
			stopAction(e, s);
		return true;
	case BEBOP_BLAST:             bebopStateBlast(e, s, step, dt); return true;
	case BEBOP_LASER_FRENZY:      bebopStateLaserFrenzy(e, s, step, dt); return true;
	default:
		return false; // Enemy's own
	}
}

// ---- Hooks from Enemy ----

// BossHenchman.OnHurtEnd
static void bossOnHurtEnd(Enemy* e, Scene* s)
{
	B(e)->specialCurrent = 0;
	if (isGrudgeReactionAvailable(e)) {
		B(e)->roamer.attackReady = false;
		startGrudgeReaction(e, s);
	} else {
		changeState(e, s, ENEMY_IDLE);
	}
	applyInterruptedAttackCooldown(e, s);
}

// BossHenchman.OnAttackEnd (Enemy's: back to idle)
static void bossOnAttackEnd(Enemy* e, Scene* s)
{
	if (e->c.stateChanged)
		return;
	changeState(e, s, ENEMY_IDLE);
	if (B(e)->grudgeReactionActive) {
		e->attackCooldownTimer = GRUDGE_ATTACK_COOLDOWN;
		startPostGrudgeReaction(e, s);
		B(e)->grudgeReactionActive = false;
	}
}

// BossHenchman.OnAttackAnticEnd: the charge aims at its target (within ChargeMaxAngle of straight ahead).
static void bossOnAttackAnticEnd(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	if (c->currentAttack == b->chargeAttack) {
		charTurnToFace(c, e->target ? &e->target->c.obj : NULL);
		float vx, vy;
		if (e->target && (e->target->c.obj.pos.x != pos(e).x || e->target->c.obj.pos.y != pos(e).y)) {
			vx = e->target->c.obj.pos.x - pos(e).x;
			vy = e->target->c.obj.pos.y - pos(e).y;
			float inv = 1.0f / (float)sqrt((double)(vx * vx + vy * vy));
			vx *= inv;
			vy *= inv;
		} else {
			vx = isFacingRight(e) ? 1.0f : -1.0f;
			vy = 0;
		}
		const float pi = 3.14159265358979323846f;
		float a = (float)atan2((double)vy, (double)vx); // Vector2.Angle
		if (fabsf(a - pi * 2.0f) < 1.401298e-45f)
			a = 0;
		if (a < 0)
			a = pi * 2.0f + a;
		float m = pi / 180.0f * BD(e)->chargeMaxAngle;
		if (isFacingRight(e)) {
			if (a > m && a < pi)
				a = m;
			else if (a < pi * 2.0f - m && a > pi)
				a = pi * 2.0f - m;
		} else {
			a = parisClamp(a, pi - m, pi + m);
		}
		float dx = (float)cos((double)a), dy = (float)sin((double)a);
		if (fabsf(dx) < 1e-07f)
			dx = 0;
		if (fabsf(dy) < 1e-07f)
			dy = 0;
		float sp = c->currentAttack->displacement.speed * enragedFactor(e);
		c->speed = (Vec3){ sp * dx, sp * dy, 0 };
		c->maxSpeed = c->speed;
	}
	charOnAttackAnticEnd(c, s);
}

// Boss and BossHenchman's parts of ProcessAttackResult (after Enemy's).
static void bossProcessAttackResult(Enemy* e, const AttackResult* r)
{
	struct BossState* b = B(e);
	if (attackResultDidDamage(r)) {
		b->grudgeHitReceivedCount++;
		b->tauntReadyTimer = 0;
		b->grudgeTimer = isEnraged(e) ? BD(e)->grudgeRememberDurationEnraged : BD(e)->grudgeRememberDurationNormal;
	}
}

// BossHenchman.IsCurrentlyArmored's addition
static bool bossIsArmoredExtra(const Character* c)
{
	const Enemy* e = (const Enemy*)c;
	return e->boss && isGrudgeReactionAvailable(e);
}

// HealthBlinkBoss.Tick: the boss pulses red as its health drops (faster lower down, fastest while staggering to
// its death, none once it falls), unless another flash is showing.
static void tickHealthBlink(Enemy* e)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	int rate; // 0 off, then standard, faster, fastest
	float hpRatio = c->maxHP == 0 ? 0 : (float)c->hp / (float)c->maxHP;
	if (b->deathState == BOSS_DEATH_STAGGERING)
		rate = 3;
	else if (b->deathState == BOSS_DEATH_FALLING || b->deathState == BOSS_DEATH_POST_WAIT)
		rate = 0;
	else if (hpRatio <= gSettings.bossHealthBlinkFastestHPRatio)
		rate = 3;
	else if (hpRatio <= gSettings.bossHealthBlinkFasterHPRatio)
		rate = 2;
	else if (hpRatio <= gSettings.bossHealthBlinkStandardHPRatio)
		rate = 1;
	else
		rate = 0;
	const FlashAnim* anim = rate && gBossHealthBlink[rate - 1].count > 0 ? &gBossHealthBlink[rate - 1] : NULL;
	TintedFlash* f = &c->flash;
	bool blinking = f->active && f->anim && (f->anim == &gBossHealthBlink[0] || f->anim == &gBossHealthBlink[1] ||
	                                         f->anim == &gBossHealthBlink[2]);
	if (anim && (!f->active || (blinking && f->anim != anim)))
		charStartTintedFlash(c, anim, FLASH_LOOP);
	else if (!anim && f->active && blinking)
		flashStop(f); // StopTintedFlashEffect
}

// Boss.Tick, BossHenchman.Tick and Bebop.Tick's parts (after Enemy.Tick).
static void bossTick(Enemy* e, Scene* s, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	// Boss
	tickHealthBlink(e);
	const LvlBoss* bd = BD(e);
	if (gAudioHooks && strcmp(bd->musicLow, bd->music) != 0 && !strcmp(gAudioHooks->currentMusic(), bd->music) &&
	    averageBossHPRatio(s) <= gSettings.bossHealthBlinkStandardHPRatio && bd->shouldChangeMusic && !charIsDead(c)) {
		gAudioHooks->stopMusic(0);
		gAudioHooks->playMusic(bd->musicLow, bd->musicLowIntro, true, false, 1);
	}
	if (b->shouldPlayKOVO && !(gAudioHooks && gAudioHooks->isPlaying(gAudioHooks->find(bd->bossDeathStaggerStartSound)))) {
		scenePlaySound(s, bd->koVOSound);
		b->shouldPlayKOVO = false;
	}
	if (canUpdateSummons(e))
		updateSummons(e, s, dt);
	// BossHenchman
	if (b->friendlyDamageInvulnerabilityTimer > 0)
		b->friendlyDamageInvulnerabilityTimer -= dt;
	if (!isInStateKO(c)) {
		if (!isInStateHurt(c) && !isInStateKnockdown(c))
			updateProximity(e, s, dt);
		if (b->currentPattern == PATTERN_ROAM)
			b->roamer.timer += dt;
		b->reactionCooldownTimer -= dt;
		b->tauntReadyTimer -= dt;
		b->tauntCooldownTimer -= dt;
		if (c->state != ENEMY_GET_UP && c->state != ENEMY_HURT && c->state != ENEMY_KNOCKDOWN_FALL)
			b->grudgeTimer -= dt;
		b->lastIsGrudgeReactionAvailable = isGrudgeReactionAvailable(e);
	}
	// Bebop
	if (b->hasBlastFX)
		animatorTick(&b->blastFX, dt);
}

// Boss.Reset, BossHenchman.Reset and Bebop.Reset (after Enemy's).
static void bossReset(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	// Boss
	c->collisionMask |= COL_CAMERA;
	b->deathState = BOSS_DEATH_NOT_DEAD; // (SetState: no constructor)
	cleanupSpawnedObjects(e, s, false);
	b->summonOptionCount = 0;
	b->summonIndex = 0;
	b->summonHPRatio = -1;
	b->summonCooldownTimer = sceneRandomFloat(s, "Boss.Reset", d->initialSummonCooldown.min, d->initialSummonCooldown.max);
	b->summonOnceCompleted = false;
	b->activeSummonCount = 0;
	b->shouldPlayKOVO = false;
	b->hudStarted = false;
	for (int i = 0; gBossGroups && i < d->summonCount; i++) {
		int gi = summonGroup(d, i);
		if (gi < 0 || gi >= gBossGroups->groupCount)
			continue;
		const LvlGroup* g = &gBossGroups->groups[gi];
		for (int k = 0; k < g->memberCount; k++) {
			SceneObject* o = sceneLevelObject(s, gBossGroups->members[g->firstMember + k]);
			if (o) {
				o->startActive = false;
				sceneSetActive(s, o, false);
			}
		}
	}
	charSetState(c, s, BOSS_INTRO);
	b->sentCompletionScreenRequest = false;
	// BossHenchman
	b->currentPattern = PATTERN_ROAM;
	e->currentAttackReach = charGetAttackReach(c, b->standardAttack);
	b->grudgeReactionActive = false;
	b->lastIsGrudgeReactionAvailable = false;
	b->grudgeHitReceivedCount = 0;
	b->reactionCooldownTimer = 0;
	b->proximityActivateTimer = 0;
	b->proximityClearTimer = 0;
	b->proximityReactionReady = false;
	b->proximityNearbyCount = 0;
	b->tauntCooldownTimer = 0;
	b->tauntReadyTimer = 0;
	b->friendlyDamageInvulnerabilityTimer = 0;
	b->grudgeTimer = 0;
	b->specialAttacksCompleted = 0;
	b->specialAttackRepeatCounter = 0;
	b->specialCurrent = 0;
	b->specialRandomPrevious = 0;
	b->specialRandomDuplicateCounter = 0;
	b->standardAttackCount = 0;
	roamerReset(&b->roamer);
	b->roamer.slotsToAcquire = SLOT_ATTACK | SLOT_WAIT;
	b->teamUpPreparing = false;
	// Bebop
	if (b->hasBlastFX) {
		animatorReset(&b->blastFX);
		animatorStop(&b->blastFX);
	}
}

// Bebop.AnimationMessageReceived: the laser frenzy's shot directions and the blast's charging effect.
static bool bossOnAnimationEvent(Enemy* e, const char* event, const char** forward)
{
	static const struct { const char* name; float dir; } shots[] = {
		{ "ShootR", 0.0f }, { "ShootDR", 3.14159265358979323846f / 4.0f }, { "ShootD", 3.14159265358979323846f / 2.0f },
		{ "ShootDL", 3.14159265358979323846f * 3.0f / 4.0f }, { "ShootL", 3.14159265358979323846f },
		{ "ShootUL", 3.926991f }, { "ShootU", 4.712389f }, { "ShootUR", 5.4977875f },
	};
	for (unsigned i = 0; i < sizeof(shots) / sizeof(shots[0]); i++)
		if (!strcmp(event, shots[i].name)) {
			B(e)->laserFrenzyShotDirection = shots[i].dir;
			*forward = "Shoot";
			return false;
		}
	if (!strcmp(event, "ShowChargeFX")) {
		struct BossState* b = B(e);
		if (b->hasBlastFX) {
			animatorSetAnim(&b->blastFX, b->blastFXCharging);
			animatorReplay(&b->blastFX);
		}
		return true;
	}
	return false;
}

// Character.ShootProjectileAttack with Bebop.GetProjectileSpawnDirection.
static void bossShoot(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const AttackStats* cur = c->currentAttack;
	if (!cur || cur->projectileAttack < 0)
		return;
	const AttackStats* pa = attackAt(s->attacks, cur->projectileAttack);
	Vec3 dir = { isFacingRight(e) ? 1.0f : -1.0f, 0, 1 };
	if (b->laserFrenzyAttack && pa == attackAt(s->attacks, b->laserFrenzyAttack->projectileAttack)) {
		float dx = (float)cos((double)b->laserFrenzyShotDirection), dy = (float)sin((double)b->laserFrenzyShotDirection);
		if (fabsf(dx) < 1e-07f)
			dx = 0;
		if (fabsf(dy) < 1e-07f)
			dy = 0;
		dir = (Vec3){ isFacingRight(e) ? dx : -dx, dy, 0 };
	}
	projectileSpawn(s, &c->obj, pa, charProjectileSpawnPosition(c), dir);
}

void enemyInitBoss(Enemy* e, const LvlBoss* data, const AnimSet* blastFXSet, const AttackList* attacks)
{
	struct BossState* b = calloc(1, sizeof(*b));
	if (!b)
		return;
	e->boss = b;
	b->d = data;
	b->standardAttack = attackAt(attacks, data->standardAttack);
	b->chargeAttack = attackAt(attacks, data->chargeAttack);
	b->blastAttack = attackAt(attacks, data->blastAttack);
	b->laserFrenzyAttack = attackAt(attacks, data->laserFrenzyAttack);
	roamerSetup(e);
	if (blastFXSet) {
		animatorInit(&b->blastFX, blastFXSet);
		b->hasBlastFX = true;
		b->blastFXCharging = animFind(blastFXSet, data->blastFXChargingAnimation);
	}
	e->c.cls = &e->cls; // (KnockdownThreshold and the rest come with the class)
}

void enemyFreeBoss(Enemy* e)
{
	free(e->boss);
	e->boss = NULL;
}

const Animator* enemyBossOverlay(const Enemy* e)
{
	if (!e->boss || !e->boss->hasBlastFX || !e->boss->blastFX.visible)
		return NULL;
	return &e->boss->blastFX;
}

bool enemyIsBoss(const Enemy* e) { return e->boss != NULL; }
